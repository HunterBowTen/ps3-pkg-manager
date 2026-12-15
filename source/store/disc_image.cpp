#include "store/disc_image.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <memory>

#include "content/api/backend.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/text.h"
#include "net/http.h"

namespace store {

using lib::T;
using lib::Tf;

namespace {

std::string link_path(const std::string& url) {
    std::string path = url.substr(0, url.find_first_of("?#"));
    return lib::lower(path);
}

std::string clean_name(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (c == '/' || c == '\0') continue;
        if (c == ':') out += " -";
        else if (c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ||
                 (unsigned char)c < 32)
            out += '_';
        else out += c;
    }
    out.resize(lib::utf8_prefix(out, 120));
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    return out;
}

std::string without_slash(std::string path) {
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    return path;
}

bool is_digits(const std::string& s) {
    return !s.empty() && s.find_first_not_of("0123456789") == std::string::npos;
}

class PartsReader {
public:
    explicit PartsReader(std::vector<std::string> parts) : parts_(std::move(parts)) {
        uint64_t at = 0;
        for (const auto& p : parts_) {
            starts_.push_back(at);
            at += lib::file_size(p);
        }
        total_ = at;
    }
    ~PartsReader() {
        if (file_) fclose(file_);
    }
    bool read(uint64_t offset, size_t size, uint8_t* out) {
        while (size > 0) {
            if (offset >= total_) return false;
            size_t index = parts_.size() - 1;
            while (index > 0 && starts_[index] > offset) --index;
            const uint64_t end = index + 1 < parts_.size() ? starts_[index + 1] : total_;
            const size_t n = (size_t)std::min<uint64_t>(size, end - offset);
            if (!open(index)) return false;
            const uint64_t local = offset - starts_[index];
            if (local != position_ && !lib::seek_file(file_, local)) return false;
            if (fread(out, 1, n, file_) != n) {
                position_ = UINT64_MAX;
                return false;
            }
            position_ = local + n;
            offset += n;
            out += n;
            size -= n;
        }
        return true;
    }

private:
    bool open(size_t index) {
        if (file_ && index == current_) return true;
        if (file_) fclose(file_);
        file_ = lib::open_file(parts_[index], "rb");
        current_ = index;
        position_ = 0;
        if (file_) setvbuf(file_, nullptr, _IOFBF, 1 << 20);
        return file_ != nullptr;
    }
    std::vector<std::string> parts_;
    std::vector<uint64_t> starts_;
    uint64_t total_ = 0;
    FILE* file_ = nullptr;
    size_t current_ = 0;
    uint64_t position_ = 0;
};

std::string title_id_in(const uint8_t* data, size_t size) {
    for (size_t i = 0; i + 9 <= size; ++i) {
        size_t letters = 0;
        while (letters < 4 && i + letters < size && data[i + letters] >= 'A' && data[i + letters] <= 'Z') ++letters;
        if (letters != 4) continue;
        size_t at = i + 4;
        if (at < size && data[at] == '-') ++at;
        size_t digits = 0;
        while (digits < 5 && at + digits < size && data[at + digits] >= '0' && data[at + digits] <= '9') ++digits;
        if (digits != 5) continue;
        return std::string((const char*)data + i, 4) + std::string((const char*)data + at, 5);
    }
    return "";
}

std::string plain_id(const std::string& id) {
    std::string out;
    for (char c : id)
        if (c != '-' && c != '_' && c != ' ') out += (char)toupper((unsigned char)c);
    return out;
}

}

LinkKind link_kind(const std::string& url) {
    const std::string path = link_path(url);
    if (lib::ends_with(path, ".iso")) return LinkKind::Iso;
    if (lib::ends_with(path, ".zip")) return LinkKind::Zip;
    if (lib::ends_with(path, ".7z") || lib::ends_with(path, ".rar")) return LinkKind::OtherArchive;
    return LinkKind::Package;
}

bool disc_images_allowed(Category c) { return c == Category::Games; }

bool valid_disc_key(const std::string& hex) {
    return hex.size() == 32 && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

void sort_out_disc_images(std::vector<Item>& items, size_t from, Category c, std::string& problem) {
    size_t elsewhere = 0, archives = 0, bad_keys = 0, kept = from;
    for (size_t i = from; i < items.size(); ++i) {
        Item& item = items[i];
        if (item.format == Format::Pkg) {
            const LinkKind kind = link_kind(item.url);
            if (kind == LinkKind::OtherArchive) {
                ++archives;
                continue;
            }
            if (kind == LinkKind::Iso) item.format = Format::Iso;
            else if (kind == LinkKind::Zip) item.format = Format::Zip;
        } else if (item.format == Format::Iso && link_kind(item.url) == LinkKind::Zip) {
            item.format = Format::Zip;
        }
        if (item.disc_image()) {
            if (!disc_images_allowed(c)) {
                ++elsewhere;
                continue;
            }
            if (item.has_details() && !item.details().dkey.empty() && !valid_disc_key(item.details().dkey)) {
                item.edit_details().dkey.clear();
                ++bad_keys;
            }
            if (item.has_details() && !item.details().dkey.empty())
                item.edit_details().dkey = plain_id(item.details().dkey);
        }
        if (kept != i) items[kept] = std::move(item);
        ++kept;
    }
    items.resize(kept);
    const auto note = [&problem](const std::string& text) { problem += (problem.empty() ? "" : "; ") + text; };
    if (elsewhere)
        note(std::to_string(elsewhere) + " disc images in this tab were skipped: PKG Manager does not download them here yet");
    if (archives) note(std::to_string(archives) + " entries link to .7z or .rar archives: PKG Manager unpacks .zip only");
    if (bad_keys) note(std::to_string(bad_keys) + " disc keys are not 32 hexadecimal characters and were left out");
}

const char* image_folder(Category c) {
    switch (c) {
        case Category::PS1: return "PSXISO";
        case Category::PS2: return "PS2ISO";
        case Category::PSP: return "PSPISO";
        default: return "PS3ISO";
    }
}

std::string image_root(const std::string& download_folder) {
    const std::string folder = without_slash(download_folder);
    const std::string system = without_slash(content::backend().system_root());
    if (!system.empty() && folder == without_slash(console_download_path())) return system;
    return folder;
}

std::string image_dir(const Item& item, const std::string& download_folder) {
    return lib::join_path(image_root(download_folder), image_folder(item.category)) + "/";
}

std::string image_file_name(const Item& item, const std::string& folder) {
    std::string id = item.title_id;
    for (char& c : id)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    return clean_name(item.name) + " [" + id + "].iso";
}

std::string image_path(const Item& item) {
    const std::string dir = catalog()->config().download_path;
    if (dir.empty()) return "";
    const std::string folder = image_dir(item, dir);
    return folder + image_file_name(item, folder);
}

std::vector<std::string> image_places(const Item& item, const std::vector<std::string>& drives) {
    std::vector<std::string> out;
    const auto add = [&out](const std::string& path) {
        if (!path.empty() && std::find(out.begin(), out.end(), path) == out.end()) out.push_back(path);
    };
    add(image_path(item));
    std::vector<std::string> roots{console_download_path()};
    roots.insert(roots.end(), drives.begin(), drives.end());
    for (const auto& root : roots) {
        const std::string folder = image_dir(item, root);
        add(folder + image_file_name(item, folder));
    }
    return out;
}

std::string located_image(const Item& item) {
    const std::vector<std::string> places = image_places(item, connected_usb_drives());
    for (const auto& path : places)
        if (image_exists(path)) return path;
    return places.empty() ? "" : places.front();
}

std::string image_base(const std::string& path) {
    if (path.size() > 4 && lib::iequals(path.substr(path.size() - 4), ".iso")) return path.substr(0, path.size() - 4);
    return path;
}

std::string image_zip_path(const std::string& path) { return image_base(path) + ".zip"; }
std::string image_key_path(const std::string& path) { return image_base(path) + ".dkey"; }
std::string image_cover_path(const std::string& path, const std::string& extension) {
    return image_base(path) + extension;
}

std::string part_name(const std::string& path, size_t index) { return path + "." + std::to_string(index); }

std::vector<std::string> image_parts(const std::string& path) {
    if (lib::file_exists(path)) return {path};
    std::vector<std::string> parts;
    for (size_t i = 0; i < kMaxImageParts; ++i) {
        const std::string part = part_name(path, i);
        if (!lib::file_exists(part)) break;
        parts.push_back(part);
    }
    return parts;
}

uint64_t image_size(const std::string& path) {
    uint64_t total = 0;
    for (const auto& part : image_parts(path)) total += lib::file_size(part);
    return total;
}

bool image_exists(const std::string& path) {
    return lib::file_exists(path) || lib::file_exists(part_name(path, 0));
}

std::vector<std::string> image_files(const std::string& path) {
    std::vector<std::string> out;
    const std::string dir = lib::parent_dir(path), base = lib::file_name(image_base(path));
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(dir, entries, false)) return out;
    for (const auto& e : entries) {
        if (e.is_dir || e.name.size() <= base.size() || e.name.compare(0, base.size(), base) != 0) continue;
        std::string rest = lib::lower(e.name.substr(base.size()));
        bool ours = rest == ".dkey" || rest == ".jpg" || rest == ".png";
        for (const char* stem : {".iso", ".zip"}) {
            if (ours || rest.compare(0, 4, stem) != 0) continue;
            std::string tail = rest.substr(4);
            if (lib::ends_with(tail, ".part.chunks.tmp")) tail.resize(tail.size() - 16);
            for (const char* end : {".part.chunks", ".part.sparse", ".part.meta", ".part"})
                if (lib::ends_with(tail, end)) {
                    tail.resize(tail.size() - strlen(end));
                    break;
                }
            ours = tail.empty() || (tail[0] == '.' && is_digits(tail.substr(1)));
        }
        if (ours) out.push_back(lib::join_path(dir, e.name));
    }
    return out;
}

bool image_partial(const std::string& path) {
    for (const auto& file : image_files(path)) {
        const std::string name = lib::lower(lib::file_name(file));
        if (lib::ends_with(name, ".part") || lib::ends_with(name, ".part.chunks") || name.find(".zip") != std::string::npos)
            return true;
    }
    return false;
}

ImageReader read_image_parts(const std::vector<std::string>& parts) {
    auto reader = std::make_shared<PartsReader>(parts);
    return [reader](uint64_t offset, size_t size, uint8_t* out) { return reader->read(offset, size, out); };
}

ImageWriter::~ImageWriter() {
    if (file_) fclose(file_);
}

std::string ImageWriter::temp(size_t index) const {
    return split_ ? part_name(path_, index) + ".part" : path_ + ".part";
}

bool ImageWriter::open(const std::string& path, uint64_t total, uint64_t split) {
    path_ = path;
    total_ = total;
    split_ = split && total > split ? split : 0;
    at_ = 0;
    index_ = 0;
    remove_unpacked(path);
    file_ = lib::open_file(temp(0), "wb");
    if (file_) setvbuf(file_, nullptr, _IOFBF, 1 << 20);
    return file_ != nullptr;
}

bool ImageWriter::next() {
    if (fclose(file_) != 0) {
        file_ = nullptr;
        return false;
    }
    file_ = lib::open_file(temp(++index_), "wb");
    if (file_) setvbuf(file_, nullptr, _IOFBF, 1 << 20);
    return file_ != nullptr;
}

bool ImageWriter::write(const uint8_t* data, size_t size) {
    while (size > 0) {
        if (!file_) return false;
        size_t n = size;
        if (split_) {
            if (at_ > 0 && at_ % split_ == 0 && at_ / split_ != index_ && !next()) return false;
            n = (size_t)std::min<uint64_t>(size, split_ - at_ % split_);
        }
        if (fwrite(data, 1, n, file_) != n) return false;
        at_ += n;
        data += n;
        size -= n;
    }
    return true;
}

bool ImageWriter::finish() {
    const bool closed = file_ && fclose(file_) == 0;
    file_ = nullptr;
    if (!closed || at_ != total_) {
        abandon();
        return false;
    }
    bool ok = true;
    for (size_t i = 0; ok && i <= index_; ++i) ok = lib::rename_file(temp(i), split_ ? part_name(path_, i) : path_);
    return ok;
}

void ImageWriter::abandon() {
    if (file_) fclose(file_);
    file_ = nullptr;
    remove_unpacked(path_);
}

void remove_unpacked(const std::string& path) {
    lib::remove_file(path + ".part");
    for (size_t i = 0; i < kMaxImageParts && lib::file_exists(part_name(path, i) + ".part"); ++i)
        lib::remove_file(part_name(path, i) + ".part");
}

ImageHeader read_image_header(const ImageReader& read) {
    ImageHeader header;
    uint8_t descriptor[8] = {};
    header.iso9660 = read(16 * kSectorSize, sizeof descriptor, descriptor) && memcmp(descriptor + 1, "CD001", 5) == 0;
    std::vector<uint8_t> sector(kSectorSize);
    if (!read(kSectorSize, sector.size(), sector.data())) return header;
    static const char kMark[] = "PlayStation3";
    const auto at = std::search(sector.begin(), sector.end(), kMark, kMark + strlen(kMark));
    if (at == sector.end()) return header;
    header.ps3 = true;
    const size_t from = (size_t)(at - sector.begin()) + strlen(kMark);
    header.title_id = title_id_in(sector.data() + from, sector.size() - from);
    return header;
}

std::string image_header_problem(const ImageHeader& header, const Item& item) {
    if (!header.iso9660 || (item.category == Category::Games && !header.ps3))
        return T("The server did not send a PS3 disc image.");
    if (!header.title_id.empty() && !item.title_id.empty() && plain_id(header.title_id) != plain_id(item.title_id))
        return Tf("The disc image is {1}, but the list says {2}.", {header.title_id, item.title_id});
    return "";
}

}
