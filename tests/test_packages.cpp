#include <stdlib.h>
#include <string.h>

#include <vector>

#include "content/api/backend.h"
#include "store/installer.h"
#include "content/ps3/ps3_pkg.h"
#include "test.h"

namespace {
void put_be64(uint8_t* p, uint64_t v) {
    for (int i = 7; i >= 0; --i) { p[i] = (uint8_t)(v & 0xFF); v >>= 8; }
}
bool header_is_damaged(uint64_t offset, uint64_t size) {
    std::vector<uint8_t> f(4096, 0);
    memcpy(f.data(), "\x7FPKG", 4);
    put_be64(&f[0x20], offset);
    put_be64(&f[0x28], size);
    memcpy(&f[0x30], "UP0001-BLUS30000_00-TESTTESTTESTTEST", 36);
    store::ps3pkg::Reader read = [&](uint64_t at, size_t n, uint8_t* out) {
        if (at > f.size() || n > f.size() - at) return false;
        memcpy(out, &f[at], n);
        return true;
    };
    store::ps3pkg::Info info;
    std::string problem;
    return !store::ps3pkg::read_info(read, f.size(), info, problem) && problem.find("damaged") != std::string::npos;
}
}

TEST(pkg_header_sizes_are_checked_without_overflow) {
    CHECK(header_is_damaged(0x100, 0xFFFFFFFFFFFFFF80ull));
    CHECK(header_is_damaged(0x2000, 0x10));
    CHECK(!header_is_damaged(0x100, 4096 - 0x100));
}

TEST(package_names_are_safe_on_every_drive) {
    using namespace store;
    const std::string usb = test::temp_dir() + "/usb0/";
    setenv("PKGM_USB_ROOT", usb.c_str(), 1);
    setenv("PKGM_USB_FAT32", "1", 1);
    Item it;
    it.title_id = "NPUB31842";
    it.name = "Ratchet & Clank: Quest for Booty? <Deluxe> \"PS3\"";
    const std::string on_usb = package_file_name(it, usb);
    CHECK(package_file_name(it, console_download_path()) == package_file_name(it));
    CHECK(on_usb.find_first_of(":?<>\"") == std::string::npos);
    Item hostile = it;
    hostile.title_id = "x/../../game/ABCD12345";
    CHECK(package_file_name(hostile).find('/') == std::string::npos);
    CHECK(content::backend().on_fat32_drive(usb + "x.pkg") && !content::backend().on_fat32_drive(console_download_path() + "x.pkg"));
    CHECK(5000000000ull > kFat32MaxFile && 4294967295ull <= kFat32MaxFile);
    unsetenv("PKGM_USB_FAT32");
    unsetenv("PKGM_USB_ROOT");
}

TEST(downloads_list_only_own_package_names) {
    using store::own_package_file_name;
    store::Item it;
    it.title_id = "NPUZ00300";
    it.name = "Knight Fortix 2 (US)";
    const std::string ours = store::package_file_name(it);
    CHECK(own_package_file_name(ours));
    CHECK(own_package_file_name(ours + ".part"));
    CHECK(own_package_file_name("[NPUB30001] Name.pkg"));
    CHECK(!own_package_file_name("PKGManager.pkg"));
    CHECK(!own_package_file_name("UP0001-PKG228000_00-PKGMANAGERPS3001.pkg"));
    CHECK(!own_package_file_name("IV0002-NPIA00010_00-PS3HEN.pkg"));
    CHECK(!own_package_file_name("[] Name.pkg"));
    CHECK(!own_package_file_name("[NPUB30001].pkg"));
    CHECK(!own_package_file_name("[NPUB30001]Name.pkg"));
    CHECK(!own_package_file_name("[NPUB/30001] Name.pkg"));
    CHECK(!own_package_file_name("[NPUB30001] Name.zip"));
    CHECK(!own_package_file_name("[NPUB30001] Name.pkg.tmp"));
}

namespace {

void put_be32(uint8_t* p, uint32_t v) {
    for (int i = 3; i >= 0; --i) { p[i] = (uint8_t)(v & 0xFF); v >>= 8; }
}

std::vector<uint8_t> package_header(uint32_t count, uint64_t data_offset, uint64_t data_size) {
    std::vector<uint8_t> h(data_offset, 0);
    memcpy(h.data(), "\x7FPKG", 4);
    h[7] = 1;
    put_be32(&h[0x14], count);
    put_be64(&h[0x20], data_offset);
    put_be64(&h[0x28], data_size);
    memcpy(&h[0x30], "UP0001-BLUS30000_00-TESTTESTTESTTEST", 36);
    for (int i = 0; i < 16; ++i) h[0x60 + i] = (uint8_t)(0x31 + i);
    return h;
}

store::ps3pkg::Reader reader_of(const std::vector<uint8_t>& file) {
    return [&file](uint64_t at, size_t n, uint8_t* out) {
        if (at > file.size() || n > file.size() - at) return false;
        memcpy(out, &file[at], n);
        return true;
    };
}

}

TEST(package_file_table_past_the_cap_is_refused) {
    const uint64_t data_offset = 0x100;
    for (const uint32_t count : {100001u, 100000u}) {
        std::vector<uint8_t> file = package_header(count, data_offset, (uint64_t)count * 32);
        file.resize(data_offset + (size_t)count * 32, 0);
        store::ps3pkg::Info info;
        std::string problem;
        CHECK(!store::ps3pkg::read_info(reader_of(file), file.size(), info, problem));
        const bool too_large = problem.find("too large") != std::string::npos;
        CHECK(count > 100000 ? too_large : !too_large);
    }
}

TEST(package_file_table_is_read_in_chunks) {
    const uint32_t count = 5000;
    const uint64_t data_offset = 0x100, table = (uint64_t)count * 32, name_size = 16;
    const uint64_t data_size = table + count * name_size;
    std::vector<uint8_t> plain(data_size, 0);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t* e = &plain[(size_t)i * 32];
        put_be32(e, (uint32_t)(table + i * name_size));
        put_be32(e + 4, (uint32_t)name_size);
        put_be64(e + 8, 0);
        put_be64(e + 16, 0);
        const std::string name = "f/" + std::to_string(10000 + i) + ".bin";
        memcpy(&plain[table + i * name_size], name.data(), name.size());
    }
    std::vector<uint8_t> file = package_header(count, data_offset, data_size);
    std::vector<uint8_t> zeros(data_offset + data_size, 0);
    store::ps3pkg::Info stream_info;
    stream_info.debug = true;
    memcpy(stream_info.digest, &file[0x60], 16);
    stream_info.data_offset = data_offset;
    store::ps3pkg::Entry whole;
    whole.size = data_size;
    std::string stream;
    CHECK(store::ps3pkg::read_entry_part(reader_of(zeros), stream_info, whole, 0, data_size, stream));
    CHECK(stream.size() == data_size);
    file.resize(data_offset + data_size);
    for (uint64_t i = 0; i < data_size && i < stream.size(); ++i)
        file[data_offset + i] = plain[i] ^ (uint8_t)stream[i];
    store::ps3pkg::Info info;
    std::string problem;
    CHECK(store::ps3pkg::read_info(reader_of(file), file.size(), info, problem));
    CHECK(info.entries.size() == count);
    if (info.entries.size() == count) {
        CHECK(info.entries[0].name == "f/10000.bin");
        CHECK(info.entries[4095].name == "f/14095.bin");
        CHECK(info.entries[4096].name == "f/14096.bin");
        CHECK(info.entries[count - 1].name == "f/14999.bin");
    }
}
