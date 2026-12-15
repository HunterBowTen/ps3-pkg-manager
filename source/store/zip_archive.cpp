#include "store/zip_archive.h"

#include <string.h>

#include <algorithm>
#include <vector>

#include "core/i18n.h"
#include "core/text.h"
#include "miniz.h"

namespace store::zip {

using lib::T;

namespace {

constexpr uint32_t kEndRecord = 0x06054b50, kZip64Locator = 0x07064b50, kZip64End = 0x06064b50;
constexpr uint32_t kCentralHeader = 0x02014b50, kLocalHeader = 0x04034b50;
constexpr size_t kBuffer = 1 << 20;

uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }

bool ends_with_any(const std::string& name, std::initializer_list<const char*> suffixes) {
    const std::string lower = lib::lower(name);
    for (const char* s : suffixes)
        if (lib::ends_with(lower, s)) return true;
    return false;
}

bool apply_zip64(const uint8_t* extra, size_t size, Entry& e, bool need_size, bool need_packed, bool need_header) {
    for (size_t at = 0; at + 4 <= size;) {
        const uint16_t id = le16(extra + at), length = le16(extra + at + 2);
        if (at + 4 + length > size) return false;
        if (id == 0x0001) {
            const uint8_t* p = extra + at + 4;
            size_t left = length;
            const auto take = [&](uint64_t& out) {
                if (left < 8) return false;
                out = le64(p);
                p += 8;
                left -= 8;
                return true;
            };
            if (need_size && !take(e.size)) return false;
            if (need_packed && !take(e.packed)) return false;
            if (need_header && !take(e.header)) return false;
            return true;
        }
        at += 4 + length;
    }
    return !need_size && !need_packed && !need_header;
}

}

Read read_directory(const std::string& tail, uint64_t total, Directory& out, uint64_t& need_from, std::string& problem) {
    const uint8_t* data = (const uint8_t*)tail.data();
    const size_t n = tail.size();
    const uint64_t base = total - n;
    out.entries.clear();
    need_from = 0;
    size_t end = SIZE_MAX;
    for (size_t i = n >= 22 ? n - 22 : 0; n >= 22; --i) {
        if (le32(data + i) == kEndRecord && i + 22 + le16(data + i + 20) <= n) {
            end = i;
            break;
        }
        if (i == 0 || n - i > 22 + 65535) break;
    }
    if (end == SIZE_MAX) {
        problem = T("The file is not a zip archive, or it is damaged.");
        return Read::Bad;
    }
    uint64_t count = le16(data + end + 10), cd_size = le32(data + end + 12), cd_offset = le32(data + end + 16);
    if (le16(data + end + 4) != 0 || le16(data + end + 6) != 0) {
        problem = T("Zip archives split into several files are not supported.");
        return Read::Bad;
    }
    if (end >= 20 && le32(data + end - 20) == kZip64Locator) {
        const uint64_t at = le64(data + end - 12);
        if (at < base || at - base + 56 > n || le32(data + (at - base)) != kZip64End) {
            if (at < base) {
                need_from = at;
                return Read::NeedMore;
            }
            problem = T("The file is not a zip archive, or it is damaged.");
            return Read::Bad;
        }
        const uint8_t* z = data + (at - base);
        count = le64(z + 32);
        cd_size = le64(z + 40);
        cd_offset = le64(z + 48);
    }
    if (cd_offset + cd_size > total || count > 100000) {
        problem = T("The file is not a zip archive, or it is damaged.");
        return Read::Bad;
    }
    if (cd_offset < base) {
        need_from = cd_offset;
        return Read::NeedMore;
    }
    size_t at = (size_t)(cd_offset - base);
    const size_t stop = at + (size_t)cd_size;
    for (uint64_t k = 0; k < count; ++k) {
        if (at + 46 > stop || le32(data + at) != kCentralHeader) {
            problem = T("The file is not a zip archive, or it is damaged.");
            return Read::Bad;
        }
        const uint8_t* h = data + at;
        Entry e;
        e.flags = le16(h + 8);
        e.method = le16(h + 10);
        e.crc = le32(h + 16);
        e.packed = le32(h + 20);
        e.size = le32(h + 24);
        e.header = le32(h + 42);
        const size_t name = le16(h + 28), extra = le16(h + 30), comment = le16(h + 32);
        if (at + 46 + name + extra + comment > stop) {
            problem = T("The file is not a zip archive, or it is damaged.");
            return Read::Bad;
        }
        e.name.assign((const char*)h + 46, name);
        if (!apply_zip64(h + 46 + name, extra, e, e.size == 0xFFFFFFFFu, e.packed == 0xFFFFFFFFu, e.header == 0xFFFFFFFFu)) {
            problem = T("The file is not a zip archive, or it is damaged.");
            return Read::Bad;
        }
        out.entries.push_back(std::move(e));
        at += 46 + name + extra + comment;
    }
    return Read::Done;
}

Choice choose_image(const Directory& dir, Category c, std::string& problem) {
    Choice choice;
    size_t images = 0;
    for (const auto& e : dir.entries) {
        if (e.name.empty() || e.name.back() == '/') continue;
        if (ends_with_any(e.name, {".iso"})) {
            ++images;
            if (!choice.image) choice.image = &e;
        } else if (ends_with_any(e.name, {".dkey"}) && !choice.key && e.size <= 64) {
            choice.key = &e;
        }
    }
    if (images == 0) {
        problem = T("The zip holds no .iso disc image.");
        return {};
    }
    if (images > 1) {
        problem = T("This zip holds several discs; list each disc on its own.");
        return {};
    }
    for (const Entry* e : {choice.image, choice.key}) {
        if (!e) continue;
        if (e->flags & 1) {
            problem = T("The zip is password-protected.");
            return {};
        }
        if (e->method != 0 && e->method != 8) {
            problem = T("The zip uses a compression method PKG Manager cannot unpack (it unpacks stored and deflate).");
            return {};
        }
    }
    return choice;
}

uint64_t unpacked_size(const Choice& choice) { return choice.image ? choice.image->size : 0; }

bool unpack(const ImageReader& read, const Entry& entry, const Sink& sink, const Progress& progress, std::string& problem) {
    const std::string damaged = T("The zip is damaged.");
    uint8_t local[30];
    if (!read(entry.header, sizeof local, local) || le32(local) != kLocalHeader) {
        problem = damaged;
        return false;
    }
    uint64_t at = entry.header + 30 + le16(local + 26) + le16(local + 28);
    const uint64_t end = at + entry.packed;
    std::vector<uint8_t> in(kBuffer), out(entry.method == 8 ? kBuffer : 0);
    mz_ulong crc = mz_crc32(0, nullptr, 0);
    uint64_t written = 0;
    mz_stream z;
    memset(&z, 0, sizeof z);
    if (entry.method == 8 && mz_inflateInit2(&z, -MZ_DEFAULT_WINDOW_BITS) != MZ_OK) {
        problem = damaged;
        return false;
    }
    bool ok = true, finished = entry.method != 8;
    const auto emit = [&](const uint8_t* data, size_t size) {
        if (!size) return true;
        if (written + size > entry.size) return false;
        crc = mz_crc32(crc, data, size);
        written += size;
        return sink(data, size);
    };
    std::string stopped;
    while (ok && at < end) {
        const size_t n = (size_t)std::min<uint64_t>(in.size(), end - at);
        if (!read(at, n, in.data())) {
            ok = false;
            break;
        }
        at += n;
        if (entry.method == 0) {
            ok = emit(in.data(), n);
        } else {
            z.next_in = in.data();
            z.avail_in = (unsigned)n;
            while (ok && z.avail_in > 0 && !finished) {
                z.next_out = out.data();
                z.avail_out = (unsigned)out.size();
                const int status = mz_inflate(&z, MZ_NO_FLUSH);
                if (status != MZ_OK && status != MZ_STREAM_END && status != MZ_BUF_ERROR) ok = false;
                else ok = emit(out.data(), out.size() - z.avail_out);
                if (status == MZ_STREAM_END) finished = true;
                if (status == MZ_BUF_ERROR && z.avail_out == out.size()) ok = false;
            }
        }
        if (ok && progress && !progress(written)) {
            stopped = "stopped";
            ok = false;
        }
    }
    while (ok && entry.method == 8 && !finished) {
        z.next_out = out.data();
        z.avail_out = (unsigned)out.size();
        const int status = mz_inflate(&z, MZ_FINISH);
        ok = (status == MZ_OK || status == MZ_STREAM_END) && emit(out.data(), out.size() - z.avail_out);
        if (status == MZ_STREAM_END) finished = true;
        else if (z.avail_out == out.size()) ok = false;
    }
    if (entry.method == 8) mz_inflateEnd(&z);
    if (!stopped.empty()) {
        problem = stopped;
        return false;
    }
    if (!ok || written != entry.size || (uint32_t)crc != entry.crc) {
        if (problem.empty()) problem = damaged;
        return false;
    }
    return true;
}

}
