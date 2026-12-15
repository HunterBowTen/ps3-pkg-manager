#include "store/image_jobs.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/sha256.h"
#include "core/text.h"
#include "net/client.h"
#include "net/url.h"
#include "store/covers.h"
#include "store/disc_image.h"

namespace store::image_jobs {

using lib::T;
using lib::Tf;

namespace {

constexpr uint64_t kMostDirectoryBytes = 32ull * 1024 * 1024;
const char kStopped[] = "stopped";

void choose(const zip::Directory& dir, const Item& item, ZipPlan& plan) {
    std::string problem;
    const zip::Choice choice = zip::choose_image(dir, item.category, problem);
    if (!choice.image) {
        plan.problem = problem;
        return;
    }
    plan.known = true;
    plan.image = *choice.image;
    plan.unpacked = choice.image->size;
    if (choice.key) {
        plan.key = *choice.key;
        plan.has_key = true;
    }
}

bool ranged_total(const std::string& content_range, uint64_t& total) {
    unsigned long long a = 0, b = 0, full = 0;
    if (sscanf(content_range.c_str(), "bytes %llu-%llu/%llu", &a, &b, &full) != 3 || full == 0) return false;
    total = full;
    return true;
}

std::string trimmed_key(const std::string& text) {
    std::string key = lib::trim(text);
    if (key.size() >= 32) key.resize(32);
    return valid_disc_key(key) ? key : "";
}

}

ZipPlan probe_zip(const Item& item, const std::vector<lib::ScopedHeader>& headers, const std::function<bool()>& stop) {
    ZipPlan plan;
    lib::HttpRequest request = lib::make_request(lib::Fetch::Probe, item.url);
    request.scoped_headers = headers;
    request.stop = stop;
    request.headers.emplace_back("Range", "bytes=-" + std::to_string(zip::kTailBytes));
    request.max_bytes = zip::kTailBytes + 1024;
    const lib::HttpResponse tail = lib::http_request(request);
    if (tail.status != 206 || !ranged_total(tail.content_range, plan.total)) {
        LOG("downloads: %s: the zip's contents cannot be read before the download (HTTP %d); checking them after",
            item.title_id.c_str(), tail.status);
        return plan;
    }
    zip::Directory dir;
    uint64_t need = 0;
    std::string problem;
    zip::Read read = zip::read_directory(tail.body, plan.total, dir, need, problem);
    if (read == zip::Read::NeedMore && plan.total - need <= kMostDirectoryBytes) {
        lib::HttpRequest more = lib::make_request(lib::Fetch::Probe, item.url);
        more.scoped_headers = headers;
        more.stop = stop;
        more.headers.emplace_back("Range", "bytes=" + std::to_string(need) + "-" + std::to_string(plan.total - 1));
        more.max_bytes = kMostDirectoryBytes + 1024;
        const lib::HttpResponse body = lib::http_request(more);
        if (body.status != 206) return plan;
        read = zip::read_directory(body.body, plan.total, dir, need, problem);
    }
    if (read == zip::Read::Bad) plan.problem = problem;
    else if (read == zip::Read::Done) choose(dir, item, plan);
    return plan;
}

ZipPlan read_zip(const std::string& zip_path, const Item& item) {
    ZipPlan plan;
    const std::vector<std::string> parts = image_parts(zip_path);
    plan.total = image_size(zip_path);
    const ImageReader read = read_image_parts(parts);
    const uint64_t take = std::min<uint64_t>(plan.total, zip::kTailBytes);
    std::string tail((size_t)take, '\0');
    if (parts.empty() || !read(plan.total - take, (size_t)take, (uint8_t*)&tail[0])) {
        plan.problem = T("The file is not a zip archive, or it is damaged.");
        return plan;
    }
    zip::Directory dir;
    uint64_t need = 0;
    std::string problem;
    zip::Read result = zip::read_directory(tail, plan.total, dir, need, problem);
    if (result == zip::Read::NeedMore && plan.total - need <= kMostDirectoryBytes) {
        std::string more((size_t)(plan.total - need), '\0');
        if (read(need, more.size(), (uint8_t*)&more[0]))
            result = zip::read_directory(more, plan.total, dir, need, problem);
    }
    if (result == zip::Read::Done) choose(dir, item, plan);
    else plan.problem = problem.empty() ? T("The file is not a zip archive, or it is damaged.") : problem;
    return plan;
}

UnpackResult unpack_zip(const std::string& zip_path, const std::string& path, uint64_t split, const ZipPlan& plan,
                        const std::function<bool(uint64_t done, uint64_t total)>& progress) {
    UnpackResult result;
    const ImageReader read = read_image_parts(image_parts(zip_path));
    if (plan.has_key) {
        std::string key;
        std::string problem;
        if (zip::unpack(read, plan.key, [&key](const uint8_t* d, size_t n) { key.append((const char*)d, n); return true; },
                        nullptr, problem))
            result.key = trimmed_key(key);
    }
    ImageWriter writer;
    if (!writer.open(path, plan.unpacked, split)) {
        result.problem = T("Could not write the file (is the storage full?).");
        return result;
    }
    bool disk_failed = false;
    std::string problem;
    const bool ok = zip::unpack(
        read, plan.image,
        [&](const uint8_t* data, size_t size) {
            if (writer.write(data, size)) return true;
            disk_failed = true;
            return false;
        },
        [&](uint64_t done) { return !progress || progress(done, plan.unpacked); }, problem);
    if (!ok) {
        writer.abandon();
        if (problem == kStopped) {
            result.state = Unpacked::Stopped;
            return result;
        }
        result.problem = disk_failed ? T("Could not write the file (is the storage full?).") : problem;
        return result;
    }
    if (!writer.finish()) {
        result.problem = T("Could not write the file (is the storage full?).");
        return result;
    }
    result.state = Unpacked::Done;
    return result;
}

std::string header_problem(const std::string& path, const Item& item) {
    const std::vector<std::string> parts = image_parts(path);
    if (parts.empty()) return T("The disc image is missing.");
    return image_header_problem(read_image_header(read_image_parts(parts)), item);
}

std::string sha256_of(const std::string& path) {
    const std::vector<std::string> parts = image_parts(path);
    if (parts.empty()) return "";
    lib::Sha256 hash;
    std::vector<char> buffer(1 << 20);
    for (const auto& part : parts) {
        FILE* f = lib::open_file(part, "rb");
        if (!f) return "";
        size_t n = 0;
        while ((n = fread(buffer.data(), 1, buffer.size(), f)) > 0) hash.update(buffer.data(), n);
        const bool failed = ferror(f) != 0;
        fclose(f);
        if (failed) return "";
    }
    return hash.hex();
}

std::string write_extras(const std::string& path, const Item& item, const std::string& zip_key,
                         const std::vector<lib::ScopedHeader>& headers) {
    std::string note;
    const ItemDetails& d = item.details();
    std::string key = valid_disc_key(d.dkey) ? d.dkey : zip_key;
    if (key.empty() && lib::is_web_url(d.dkey_url)) {
        lib::HttpRequest request = lib::make_request(lib::Fetch::Probe, d.dkey_url);
        request.scoped_headers = headers;
        request.max_bytes = 4096;
        const lib::HttpResponse r = lib::http_request(request);
        key = r.ok() && r.body.size() <= 64 ? trimmed_key(r.body) : "";
        if (key.empty()) {
            LOG("downloads: %s: no disc key at %s (HTTP %d, %zu bytes)", item.title_id.c_str(), d.dkey_url.c_str(),
                r.status, r.body.size());
            note = T("The disc key could not be downloaded.");
        }
    }
    if (!key.empty() && !lib::write_file_atomic(image_key_path(path), key + "\n"))
        note = T("The disc key could not be saved.");
    const std::string cover = cached_cover_file(item);
    std::string bytes;
    if (!cover.empty() && lib::read_file(cover, bytes, 4 << 20) && bytes.size() > 8) {
        const char* extension = memcmp(bytes.data(), "\x89PNG", 4) == 0 ? ".png"
                                : (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xD8 ? ".jpg"
                                                                                                      : nullptr;
        if (extension && !lib::write_file_atomic(image_cover_path(path, extension), bytes))
            LOG("downloads: %s: could not save the cover next to the image", item.title_id.c_str());
    }
    return note;
}

void remove_zip(const std::string& path) {
    const std::string zip_path = image_zip_path(path);
    lib::remove_file(zip_path);
    for (size_t i = 0; i < kMaxImageParts && lib::file_exists(part_name(zip_path, i)); ++i)
        lib::remove_file(part_name(zip_path, i));
    for (const auto& partial : lib::http_partial_files(zip_path)) lib::remove_file(partial);
}

}
