#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "core/fs.h"
#include "core/text.h"
#include "net/http.h"
#include "store/catalog.h"
#include "store/disc_image.h"
#include "store/zip_archive.h"
#include "miniz.h"
#include "test.h"

namespace {

std::string range_header(const lib::RequestHeaders& headers) {
    for (const auto& h : headers)
        if (lib::iequals(h.first, "Range")) return h.second;
    return "";
}

void serve_file(const std::string& origin, const std::string& file, std::atomic<int>* requests = nullptr,
                std::atomic<uint64_t>* slow_from = nullptr) {
    lib::http_register_local_request(origin, [file, requests, slow_from](const std::string&, const lib::RequestHeaders& headers,
                                                                         lib::HttpRawResult& head, std::string& body) {
        if (requests) ++*requests;
        unsigned long long from = 0, to = 0;
        const std::string range = range_header(headers);
        if (slow_from && sscanf(range.c_str(), "bytes=%llu-", &from) == 1 && from >= slow_from->load())
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        if (sscanf(range.c_str(), "bytes=%llu-%llu", &from, &to) == 2 && from <= to && from < file.size()) {
            if (to >= file.size()) to = file.size() - 1;
            head.status = 206;
            head.content_range = "bytes " + std::to_string(from) + "-" + std::to_string(to) + "/" + std::to_string(file.size());
            body = file.substr(from, to - from + 1);
        } else {
            head.status = 200;
            body = file;
        }
        head.content_length = body.size();
        head.etag = "\"same\"";
        head.content_type = "application/octet-stream";
    });
}

std::string pattern(size_t size) {
    std::string out;
    for (size_t i = 0; i < size; ++i) out.push_back((char)('a' + (i * 7 + i / 13) % 26));
    return out;
}

std::string joined(const std::vector<std::string>& parts) {
    std::string all, one;
    for (const auto& p : parts) {
        if (!lib::read_file(p, one, 1 << 20)) return "";
        all += one;
    }
    return all;
}

std::string fake_ps3_image(const std::string& title_id) {
    std::string image(20 * 2048, '\0');
    memcpy(&image[2048], "PlayStation3\0\0\0\0", 16);
    memcpy(&image[2048 + 16], title_id.data(), title_id.size());
    image[16 * 2048] = 1;
    memcpy(&image[16 * 2048 + 1], "CD001", 5);
    return image;
}

}

TEST(disc_image_links_are_classified) {
    CHECK(store::link_kind("http://x.test/a/My%20Game.iso") == store::LinkKind::Iso);
    CHECK(store::link_kind("http://x.test/a/GAME.ISO?token=1") == store::LinkKind::Iso);
    CHECK(store::link_kind("http://x.test/a/game.zip#part") == store::LinkKind::Zip);
    CHECK(store::link_kind("http://x.test/a/game.7z") == store::LinkKind::OtherArchive);
    CHECK(store::link_kind("http://x.test/a/game.rar") == store::LinkKind::OtherArchive);
    CHECK(store::link_kind("http://x.test/a/game.pkg") == store::LinkKind::Package);
    CHECK(store::link_kind("http://x.test/get.php?file=game.iso") == store::LinkKind::Package);
    CHECK(store::valid_disc_key("0123456789abcdef0123456789ABCDEF"));
    CHECK(!store::valid_disc_key("0123456789abcdef0123456789ABCDE"));
    CHECK(!store::valid_disc_key("0123456789abcdef0123456789ABCDEG"));
}

TEST(disc_image_entries_are_read_from_lists) {
    const std::string json = R"({"DATA":{
        "http://x.test/My%20Game.iso":{"title_id":"BLUS30443","name":"My Game","size":23571234816,
                                       "dkey":"0123456789abcdef0123456789abcdef"},
        "http://x.test/get?id=7":{"title_id":"BLES00001","name":"By Format","size":100,"format":"iso",
                                  "dkey":"not a key","sha256_decrypted":"AB"},
        "http://x.test/zipped.zip":{"title_id":"BCUS98174","name":"Zipped","size":1000,
                                    "dkey_url":"http://x.test/zipped.dkey"},
        "http://x.test/packed.7z":{"title_id":"BLUS00002","name":"Packed","size":100},
        "http://x.test/game.pkg":{"title_id":"NPUB00001","name":"Package","size":100}}})";
    std::vector<store::Item> items;
    std::string problem;
    CHECK(store::parse_content(json, store::Category::Games, items, problem));
    CHECK(items.size() == 4);
    int images = 0;
    for (const auto& item : items) {
        if (item.title_id == "BLUS30443") {
            CHECK(item.format == store::Format::Iso);
            CHECK(item.details().dkey == "0123456789ABCDEF0123456789ABCDEF");
            ++images;
        } else if (item.title_id == "BLES00001") {
            CHECK(item.format == store::Format::Iso);
            CHECK(item.details().dkey.empty());
            ++images;
        } else if (item.title_id == "BCUS98174") {
            CHECK(item.format == store::Format::Zip);
            CHECK(item.details().dkey_url == "http://x.test/zipped.dkey");
            ++images;
        } else {
            CHECK(item.format == store::Format::Pkg);
        }
    }
    CHECK(images == 3);
    CHECK(lib::icontains(problem, "1 entries link to .7z or .rar"));
    CHECK(lib::icontains(problem, "1 disc keys are not 32 hexadecimal"));

    std::vector<store::Item> ps2;
    problem.clear();
    CHECK(store::parse_content(json, store::Category::PS2, ps2, problem));
    CHECK(ps2.size() == 1 && ps2[0].format == store::Format::Pkg);
    CHECK(lib::icontains(problem, "3 disc images in this tab were skipped"));

    const std::string csv = "Title ID\tRegion\tName\tPKG direct link\tdkey\tFile Size\n"
                            "BLUS30443\tUS\tCsv Game\thttp://x.test/csv.iso\t00112233445566778899AABBCCDDEEFF\t5000000000\n";
    std::vector<store::Item> rows;
    problem.clear();
    CHECK(store::parse_content(csv, store::Category::Games, rows, problem));
    CHECK(rows.size() == 1 && rows[0].format == store::Format::Iso);
    CHECK(rows[0].details().dkey == "00112233445566778899AABBCCDDEEFF");
}

TEST(disc_image_names_and_files) {
    store::Item item;
    item.title_id = "BLUS30443";
    item.name = "Game: The \"Sequel\"?. ";
    item.category = store::Category::Games;
    item.format = store::Format::Iso;
    CHECK(store::image_file_name(item, "/dev_usb000/PS3ISO/") == "Game - The _Sequel__ [BLUS30443].iso");
    CHECK(std::string(store::image_folder(store::Category::Games)) == "PS3ISO");
    CHECK(store::image_base("/a/G [X].iso") == "/a/G [X]");
    CHECK(store::image_key_path("/a/G [X].iso") == "/a/G [X].dkey");
    CHECK(store::image_zip_path("/a/G [X].iso") == "/a/G [X].zip");

    const std::string dir = test::temp_dir() + "/image-files";
    lib::make_dirs(dir);
    const std::string path = dir + "/G [X].iso";
    for (const char* name : {"G [X].iso.0", "G [X].iso.1", "G [X].dkey", "G [X].jpg", "G [X].zip.part",
                             "G [X].zip.part.chunks", "G [X].iso.2.part", "G [X].iso.part.sparse", "G [X].txt",
                             "G [X]2.iso", "Other [Y].iso"})
        lib::write_file_atomic(dir + "/" + name, "x");
    std::vector<std::string> files = store::image_files(path);
    CHECK(files.size() == 8);
    for (const auto& f : files) CHECK(!lib::ends_with(f, ".txt") && !lib::ends_with(f, "2.iso") && !lib::ends_with(f, "[Y].iso"));
    CHECK(store::image_exists(path));
    CHECK(store::image_parts(path).size() == 2);
    CHECK(store::image_size(path) == 2);
    CHECK(store::image_partial(path));
}

TEST(disc_image_header_is_checked) {
    const std::string dir = test::temp_dir() + "/image-header";
    lib::make_dirs(dir);
    const std::string image = fake_ps3_image("BLUS-30443");
    lib::write_file_atomic(dir + "/a.iso.0", image.substr(0, 3000));
    lib::write_file_atomic(dir + "/a.iso.1", image.substr(3000));
    const auto header = store::read_image_header(store::read_image_parts(store::image_parts(dir + "/a.iso")));
    CHECK(header.iso9660 && header.ps3 && header.title_id == "BLUS30443");

    store::Item item;
    item.title_id = "BLUS30443";
    item.category = store::Category::Games;
    CHECK(store::image_header_problem(header, item).empty());
    item.title_id = "BLES00001";
    CHECK(lib::icontains(store::image_header_problem(header, item), "BLUS30443"));
    store::ImageHeader plain;
    plain.iso9660 = true;
    CHECK(!store::image_header_problem(plain, item).empty());
}

TEST(disc_image_downloads_split_into_parts) {
    const std::string file = pattern(10000);
    serve_file("http://split.test", file);
    lib::http_set_parallel_chunk(1024);
    lib::HttpRequest request;
    request.url = "http://split.test/game.iso";
    const std::string path = test::temp_dir() + "/split/game.iso";
    lib::make_dirs(lib::parent_dir(path));
    const auto r = lib::http_download_parallel(request, path, nullptr, 3, false, nullptr, 3072);
    CHECK(r.ok());
    CHECK(!lib::file_exists(path));
    const auto parts = store::image_parts(path);
    CHECK(parts.size() == 4);
    CHECK(lib::file_size(parts[0]) == 3072 && lib::file_size(parts[3]) == 10000 - 3 * 3072);
    CHECK(joined(parts) == file);

    const std::string small = test::temp_dir() + "/split/small.iso";
    const auto s = lib::http_download_parallel(request, small, nullptr, 3, false, nullptr, 20000);
    CHECK(s.ok() && lib::file_exists(small) && lib::file_size(small) == 10000);
    lib::http_set_parallel_chunk(64ull << 20);
}

TEST(disc_image_split_download_resumes) {
    const std::string file = pattern(20000);
    std::atomic<int> requests{0};
    std::atomic<uint64_t> slow_from{6144};
    serve_file("http://resume.test", file, &requests, &slow_from);
    lib::http_set_parallel_chunk(1024);
    lib::HttpRequest request;
    request.url = "http://resume.test/game.iso";
    const std::string path = test::temp_dir() + "/resume/game.iso";
    lib::make_dirs(lib::parent_dir(path));
    const auto first = lib::http_download_parallel(
        request, path, [](uint64_t done, uint64_t) { return done < 6000; }, 2, false, nullptr, 4096);
    CHECK(!first.ok());
    CHECK(lib::file_exists(path + ".0.part"));
    CHECK(lib::http_partial_bytes(path) > 0);
    requests = 0;
    slow_from = UINT64_MAX;
    const auto second = lib::http_download_parallel(request, path, nullptr, 2, false, nullptr, 4096);
    CHECK(second.ok());
    CHECK(joined(store::image_parts(path)) == file);
    CHECK(!lib::file_exists(path + ".0.part") && !lib::file_exists(path + ".part.chunks"));
    CHECK(requests < 21);
    lib::http_set_parallel_chunk(64ull << 20);
}

TEST(disc_image_split_needs_ranges) {
    const std::string file = pattern(5000);
    lib::http_register_local_request("http://noranges.test", [file](const std::string&, const lib::RequestHeaders&,
                                                                     lib::HttpRawResult& head, std::string& body) {
        head.status = 200;
        body = file;
        head.content_length = 0;
    });
    lib::HttpRequest request;
    request.url = "http://noranges.test/game.iso";
    const std::string path = test::temp_dir() + "/noranges/game.iso";
    lib::make_dirs(lib::parent_dir(path));
    const auto r = lib::http_download_parallel(request, path, nullptr, 2, false, nullptr, 4096);
    CHECK(!r.ok() && r.insufficient_space);
    CHECK(lib::icontains(r.error, "FAT32"));
}

namespace {

void put16(std::string& s, uint16_t v) { s.push_back((char)(v & 0xFF)); s.push_back((char)(v >> 8)); }
void put32(std::string& s, uint32_t v) { put16(s, (uint16_t)(v & 0xFFFF)); put16(s, (uint16_t)(v >> 16)); }
void put64(std::string& s, uint64_t v) { put32(s, (uint32_t)v); put32(s, (uint32_t)(v >> 32)); }

struct ZipFile {
    std::string name, data;
    bool deflate = true;
};

std::string raw_deflate(const std::string& data) {
    mz_stream z;
    memset(&z, 0, sizeof z);
    mz_deflateInit2(&z, 6, MZ_DEFLATED, -MZ_DEFAULT_WINDOW_BITS, 8, MZ_DEFAULT_STRATEGY);
    std::string out(mz_deflateBound(&z, (mz_ulong)data.size()) + 64, '\0');
    z.next_in = (const unsigned char*)data.data();
    z.avail_in = (unsigned)data.size();
    z.next_out = (unsigned char*)&out[0];
    z.avail_out = (unsigned)out.size();
    mz_deflate(&z, MZ_FINISH);
    out.resize(out.size() - z.avail_out);
    mz_deflateEnd(&z);
    return out;
}

std::string make_zip(const std::vector<ZipFile>& files, bool zip64, size_t padding = 0) {
    std::string zip(padding, 'p'), central;
    for (const auto& f : files) {
        const std::string packed = f.deflate ? raw_deflate(f.data) : f.data;
        const uint32_t crc = (uint32_t)mz_crc32(mz_crc32(0, nullptr, 0), (const unsigned char*)f.data.data(), f.data.size());
        const uint64_t offset = zip.size();
        put32(zip, 0x04034b50);
        put16(zip, 20); put16(zip, 0); put16(zip, f.deflate ? 8 : 0); put16(zip, 0); put16(zip, 0);
        put32(zip, crc); put32(zip, (uint32_t)packed.size()); put32(zip, (uint32_t)f.data.size());
        put16(zip, (uint16_t)f.name.size()); put16(zip, 0);
        zip += f.name + packed;
        put32(central, 0x02014b50);
        put16(central, 45); put16(central, 45); put16(central, 0); put16(central, f.deflate ? 8 : 0);
        put16(central, 0); put16(central, 0); put32(central, crc);
        put32(central, zip64 ? 0xFFFFFFFFu : (uint32_t)packed.size());
        put32(central, zip64 ? 0xFFFFFFFFu : (uint32_t)f.data.size());
        put16(central, (uint16_t)f.name.size()); put16(central, zip64 ? 28 : 0); put16(central, 0);
        put16(central, 0); put16(central, 0); put32(central, 0);
        put32(central, zip64 ? 0xFFFFFFFFu : (uint32_t)offset);
        central += f.name;
        if (zip64) {
            put16(central, 1); put16(central, 24);
            put64(central, f.data.size()); put64(central, packed.size()); put64(central, offset);
        }
    }
    const uint64_t cd_offset = zip.size();
    zip += central;
    if (zip64) {
        const uint64_t end64 = zip.size();
        put32(zip, 0x06064b50); put64(zip, 44); put16(zip, 45); put16(zip, 45); put32(zip, 0); put32(zip, 0);
        put64(zip, files.size()); put64(zip, files.size()); put64(zip, central.size()); put64(zip, cd_offset);
        put32(zip, 0x07064b50); put32(zip, 0); put64(zip, end64); put32(zip, 1);
    }
    put32(zip, 0x06054b50); put16(zip, 0); put16(zip, 0);
    put16(zip, zip64 ? 0xFFFF : (uint16_t)files.size()); put16(zip, zip64 ? 0xFFFF : (uint16_t)files.size());
    put32(zip, zip64 ? 0xFFFFFFFFu : (uint32_t)central.size()); put32(zip, zip64 ? 0xFFFFFFFFu : (uint32_t)cd_offset);
    put16(zip, 0);
    return zip;
}

store::zip::Directory directory_of(const std::string& zip, std::string& problem) {
    store::zip::Directory dir;
    uint64_t need = 0;
    const size_t tail = (size_t)std::min<uint64_t>(zip.size(), store::zip::kTailBytes);
    auto r = store::zip::read_directory(zip.substr(zip.size() - tail), zip.size(), dir, need, problem);
    if (r == store::zip::Read::NeedMore) r = store::zip::read_directory(zip.substr(need), zip.size(), dir, need, problem);
    CHECK(r == store::zip::Read::Done);
    return dir;
}

store::ImageReader memory_reader(const std::string& data) {
    return [data](uint64_t offset, size_t size, uint8_t* out) {
        if (offset + size > data.size()) return false;
        memcpy(out, data.data() + offset, size);
        return true;
    };
}

}

TEST(disc_image_zip_directory_and_unpack) {
    const std::string image = fake_ps3_image("BLUS-30443") + pattern(300000);
    for (bool zip64 : {false, true})
        for (bool deflate : {true, false}) {
            const std::string zip = make_zip({{"readme.txt", "hello", true},
                                              {"Game/My Game.ISO", image, deflate},
                                              {"My Game.dkey", "0123456789ABCDEF0123456789ABCDEF", false}},
                                             zip64);
            std::string problem;
            const auto dir = directory_of(zip, problem);
            CHECK(dir.entries.size() == 3);
            const auto choice = store::zip::choose_image(dir, store::Category::Games, problem);
            CHECK(choice.image && choice.image->name == "Game/My Game.ISO");
            CHECK(choice.key && choice.key->name == "My Game.dkey");
            CHECK(store::zip::unpacked_size(choice) == image.size());
            std::string out;
            CHECK(store::zip::unpack(memory_reader(zip), *choice.image,
                                     [&out](const uint8_t* d, size_t n) { out.append((const char*)d, n); return true; },
                                     nullptr, problem));
            CHECK(out == image);
            std::string key;
            CHECK(store::zip::unpack(memory_reader(zip), *choice.key,
                                     [&key](const uint8_t* d, size_t n) { key.append((const char*)d, n); return true; },
                                     nullptr, problem));
            CHECK(key == "0123456789ABCDEF0123456789ABCDEF");
        }
}

TEST(disc_image_zip_directory_past_the_tail) {
    std::vector<ZipFile> files;
    for (int i = 0; i < 1500; ++i) files.push_back({"folder/a-rather-long-file-name-number-" + std::to_string(i) + ".txt", "x", false});
    files.push_back({"disc.iso", pattern(5000), true});
    const std::string zip = make_zip(files, false);
    store::zip::Directory dir;
    uint64_t need = 0;
    std::string problem;
    const auto first = store::zip::read_directory(zip.substr(zip.size() - store::zip::kTailBytes), zip.size(), dir, need, problem);
    CHECK(first == store::zip::Read::NeedMore && need > 0 && need < zip.size() - store::zip::kTailBytes);
    CHECK(directory_of(zip, problem).entries.size() == 1501);
}

TEST(disc_image_zip_refusals) {
    std::string problem;
    auto dir = directory_of(make_zip({{"a.iso", "1", false}, {"b.iso", "2", false}}, false), problem);
    CHECK(!store::zip::choose_image(dir, store::Category::Games, problem).image);
    CHECK(lib::icontains(problem, "several discs"));
    dir = directory_of(make_zip({{"a.bin", "1", false}}, false), problem);
    CHECK(!store::zip::choose_image(dir, store::Category::Games, problem).image);
    CHECK(lib::icontains(problem, "no .iso"));
    dir.entries.clear();
    store::zip::Entry odd;
    odd.name = "c.iso";
    odd.method = 14;
    dir.entries.push_back(odd);
    CHECK(!store::zip::choose_image(dir, store::Category::Games, problem).image);
    CHECK(lib::icontains(problem, "compression method"));
    dir.entries[0].method = 8;
    dir.entries[0].flags = 1;
    CHECK(!store::zip::choose_image(dir, store::Category::Games, problem).image);
    CHECK(lib::icontains(problem, "password"));

    store::zip::Directory none;
    uint64_t need = 0;
    CHECK(store::zip::read_directory(std::string(100, 'x'), 100, none, need, problem) == store::zip::Read::Bad);

    std::string zip = make_zip({{"d.iso", pattern(20000), true}}, false);
    zip[100] ^= 0x55;
    dir = directory_of(zip, problem);
    const auto choice = store::zip::choose_image(dir, store::Category::Games, problem);
    problem.clear();
    CHECK(!store::zip::unpack(memory_reader(zip), *choice.image, [](const uint8_t*, size_t) { return true; }, nullptr, problem));
    CHECK(lib::icontains(problem, "damaged"));
}

TEST(disc_image_writer_splits_output) {
    const std::string dir = test::temp_dir() + "/writer";
    lib::make_dirs(dir);
    const std::string data = pattern(10000), path = dir + "/out.iso";
    store::ImageWriter writer;
    CHECK(writer.open(path, data.size(), 4000));
    for (size_t at = 0; at < data.size(); at += 777)
        CHECK(writer.write((const uint8_t*)data.data() + at, std::min<size_t>(777, data.size() - at)));
    CHECK(writer.finish());
    CHECK(store::image_parts(path).size() == 3 && joined(store::image_parts(path)) == data);
    CHECK(!lib::file_exists(path + ".0.part"));

    const std::string single = dir + "/single.iso";
    store::ImageWriter one;
    CHECK(one.open(single, 5, 4000) && one.write((const uint8_t*)"abcde", 5) && one.finish());
    CHECK(lib::file_size(single) == 5);

    const std::string cut = dir + "/cut.iso";
    store::ImageWriter short_write;
    CHECK(short_write.open(cut, 9000, 4000) && short_write.write((const uint8_t*)data.data(), 5000));
    CHECK(!short_write.finish());
    CHECK(!lib::file_exists(cut + ".0.part") && !lib::file_exists(cut + ".1.part") && !store::image_exists(cut));
}
