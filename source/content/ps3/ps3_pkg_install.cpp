#include "content/ps3/ps3_pkg_install.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "core/fs.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/log.h"
#include "core/text.h"

namespace store::ps3pkg::direct {

namespace {

constexpr const char* kJournal = "pkgm-install.json";
constexpr const char* kFiles = "files";
constexpr size_t kPiece = 1 << 20;
constexpr uint32_t kOverwrite = 0x80000000u;

// Entry types the console's installer writes as files (RPCS3's list); 0x04 and 0x12 are folders.
bool file_type(uint8_t type) {
    switch (type) {
        case 0x01: case 0x02: case 0x03: case 0x05: case 0x06: case 0x09: case 0x0E: case 0x10: case 0x11:
        case 0x13: case 0x14: case 0x15: case 0x16: case 0x18: case 0x19:
            return true;
        default:
            return false;
    }
}

bool name_ok(const std::string& name, size_t longest) {
    if (name.empty() || name.size() > longest) return false;
    for (char c : name)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

bool folder_name_ok(const std::string& name) { return name_ok(name, 32); }

// The content ID comes from the package's header and names the staging folder and the registration package:
// only letters, digits, _ and - may reach a path.
bool content_id_ok(const std::string& id) { return name_ok(id, 0x30); }

std::string game_folder(const Info& info) {
    if (folder_name_ok(info.install_dir)) return info.install_dir;
    const std::string from_id = info.content_id.size() >= 16 ? info.content_id.substr(7, 9) : std::string();
    return folder_name_ok(from_id) ? from_id : std::string();
}

struct Journal {
    std::string content_id, folder, state;
    bool fresh = false;  // the game folder did not exist: commit is one rename of the staged folder
    struct File {
        std::string name;
        bool overwrite = false;
    };
    std::vector<File> files;
};

bool save(const std::string& dir, const Journal& j) {
    lib::Json root = lib::Json::object();
    root.set("content_id", lib::Json(j.content_id));
    root.set("folder", lib::Json(j.folder));
    root.set("state", lib::Json(j.state));
    root.set("fresh", lib::Json(j.fresh));
    lib::Json files = lib::Json::array();
    for (const auto& f : j.files) {
        lib::Json e = lib::Json::object();
        e.set("name", lib::Json(f.name));
        e.set("overwrite", lib::Json(f.overwrite));
        files.push(std::move(e));
    }
    root.set("files", std::move(files));
    return lib::write_file_atomic(lib::join_path(dir, kJournal), root.dump());
}

bool load(const std::string& dir, Journal& j) {
    std::string text;
    if (!lib::read_file(lib::join_path(dir, kJournal), text, 16 << 20)) return false;
    bool ok = false;
    const lib::Json root = lib::Json::parse(text, &ok);
    if (!ok || !root.is_object()) return false;
    j.content_id = root["content_id"].str();
    j.folder = root["folder"].str();
    j.state = root["state"].str();
    j.fresh = root["fresh"].boolean();
    for (const auto& e : root["files"].items()) j.files.push_back({e["name"].str(), e["overwrite"].boolean()});
    return folder_name_ok(j.folder);
}

// Moves the staged files into the game folder. Safe to run again on a partly moved folder: a staged file that is
// gone was moved already.
bool commit(const std::string& dir, const Journal& j, const std::string& game_root, std::string& problem) {
    const std::string staged = lib::join_path(dir, kFiles);
    const std::string target = lib::join_path(game_root, j.folder);
    if (j.fresh) {
        if (lib::dir_exists(staged)) {
            if (lib::dir_exists(target) && !lib::remove_tree(target)) {
                problem = "the half-installed game folder could not be replaced";
                return false;
            }
            if (!lib::make_dirs(game_root) || !lib::rename_file(staged, target)) {
                problem = "the game folder could not be created";
                return false;
            }
        }
        return true;
    }
    for (const auto& f : j.files) {
        const std::string from = lib::join_path(staged, f.name), to = lib::join_path(target, f.name);
        if (!lib::file_exists(from)) continue;
        if (lib::file_exists(to)) {
            if (!f.overwrite) {
                lib::remove_file(from);
                continue;
            }
            if (!lib::remove_file(to)) {
                problem = "a file of the installed game could not be replaced: " + f.name;
                return false;
            }
        }
        if (!lib::make_dirs(lib::parent_dir(to)) || !lib::rename_file(from, to)) {
            problem = "a file could not be moved into the game folder: " + f.name;
            return false;
        }
    }
    return true;
}

}

bool supported_type(uint32_t content_type) {
    switch (content_type) {
        case 0x04: case 0x05: case 0x06: case 0x07: case 0x0F: case 0x10: case 0x14:
            return true;
        default:
            return false;
    }
}

bool plan(const Info& info, Plan& out, std::string& problem) {
    out = Plan();
    problem.clear();
    if (info.platform == 2) problem = N_("it is a PSP package");
    else if (info.platform != 1) problem = N_("not a PS3 package");
    else if (!supported_type(info.content_type)) problem = N_("this kind of package installs through the XMB");
    else if (!info.files_known) problem = N_("it is a retail package and the console has no package keys");
    else if (!content_id_ok(info.content_id)) problem = N_("its content ID is not valid");
    else if (info.outside_entries) problem = N_("it has files outside its folder");
    else if ((out.folder = game_folder(info)).empty()) problem = N_("its game folder is not known");
    if (!problem.empty()) return false;
    for (const auto& e : info.entries)
        if (file_type((uint8_t)(e.flags & 0xFF))) {
            out.bytes += e.size;
            ++out.files;
        }
    if (!out.files) {
        problem = N_("it has no files");
        return false;
    }
    return true;
}

bool install(const Reader& read, const Info& info, const std::string& staging_root, const std::string& game_root,
             const Progress& progress, std::string& problem) {
    Plan p;
    if (!plan(info, p, problem)) return false;
    const std::string dir = lib::join_path(staging_root, info.content_id);
    const std::string staged = lib::join_path(dir, kFiles);
    if (lib::dir_exists(dir) && !lib::remove_tree(dir)) {
        problem = "an earlier unpacking could not be removed";
        return false;
    }
    Journal j;
    j.content_id = info.content_id;
    j.folder = p.folder;
    j.state = "unpacking";
    j.fresh = !lib::dir_exists(lib::join_path(game_root, p.folder));
    std::vector<const Entry*> files;
    for (const auto& e : info.entries) {
        const uint8_t type = (uint8_t)(e.flags & 0xFF);
        if (e.folder()) {
            if (!lib::make_dirs(lib::join_path(staged, e.name))) {
                problem = "the console's drive could not be written";
                break;
            }
        } else if (file_type(type)) {
            files.push_back(&e);
            j.files.push_back({e.name, (e.flags & kOverwrite) != 0});
        } else {
            LOG("direct install: %s: entry %s of type 0x%x skipped", info.content_id.c_str(), e.name.c_str(), type);
        }
    }
    if (problem.empty() && (!lib::make_dirs(staged) || !save(dir, j))) problem = "the console's drive could not be written";
    std::sort(files.begin(), files.end(), [](const Entry* a, const Entry* b) { return a->offset < b->offset; });
    std::unique_ptr<uint8_t[]> buffer(problem.empty() ? new (std::nothrow) uint8_t[kPiece] : nullptr);
    if (problem.empty() && !buffer) problem = "not enough memory";
    uint64_t done = 0;
    for (size_t i = 0; problem.empty() && i < files.size(); ++i) {
        const Entry& e = *files[i];
        const std::string path = lib::join_path(staged, e.name);
        if (!lib::make_dirs(lib::parent_dir(path))) {
            problem = "the console's drive could not be written";
            break;
        }
        FILE* out = fopen(path.c_str(), "wb");
        if (!out) {
            problem = "the console's drive could not be written";
            break;
        }
        for (uint64_t at = 0; at < e.size;) {
            if (progress.cancel && progress.cancel->load()) {
                problem = "stopped";
                break;
            }
            const size_t n = (size_t)std::min<uint64_t>(kPiece, e.size - at);
            if (!read(info.data_offset + e.offset + at, n, buffer.get())) {
                problem = "the package could not be read (drive removed or damaged?)";
                break;
            }
            crypt(info, e.psp_key(), e.offset + at, buffer.get(), n);
            if (fwrite(buffer.get(), 1, n, out) != n) {
                problem = "writing to the console's drive failed (full?)";
                break;
            }
            at += n;
            done += n;
            if (progress.step) progress.step(done, p.bytes);
        }
        if (fclose(out) != 0 && problem.empty()) problem = "writing to the console's drive failed (full?)";
    }
    if (!problem.empty()) {
        lib::remove_tree(dir);
        LOG("direct install: %s: %s", info.content_id.c_str(), problem.c_str());
        return false;
    }
    j.state = "moving";
    if (!save(dir, j)) {
        lib::remove_tree(dir);
        problem = "the console's drive could not be written";
        return false;
    }
    if (!commit(dir, j, game_root, problem)) {
        LOG("direct install: %s: %s (finished at the next start)", info.content_id.c_str(), problem.c_str());
        return false;
    }
    lib::remove_tree(dir);
    LOG("direct install: %s: %zu files, %llu bytes into %s/%s%s", info.content_id.c_str(), files.size(),
        (unsigned long long)p.bytes, game_root.c_str(), p.folder.c_str(), j.fresh ? "" : " (over the installed game)");
    return true;
}

namespace {
void put32(std::string& s, size_t at, uint32_t v) {
    for (int i = 3; i >= 0; --i) { s[at + i] = (char)(v & 0xFF); v >>= 8; }
}
void put64(std::string& s, size_t at, uint64_t v) {
    for (int i = 7; i >= 0; --i) { s[at + i] = (char)(v & 0xFF); v >>= 8; }
}
void put16(std::string& s, size_t at, uint16_t v) {
    s[at] = (char)(v >> 8);
    s[at + 1] = (char)(v & 0xFF);
}

// The package stream cipher keyed by 16 bytes, from block counter `first` (as the tool's key_to_context and
// pkg_crypt).
std::string key_stream_xor(const uint8_t key[16], uint64_t first, const std::string& in) {
    uint8_t ctx[64] = {};
    memcpy(ctx, key, 8);
    memcpy(ctx + 8, key, 8);
    memcpy(ctx + 16, key + 8, 8);
    memcpy(ctx + 24, key + 8, 8);
    std::string out = in;
    uint64_t n = first;
    for (size_t at = 0; at < out.size(); at += 16, ++n) {
        for (int i = 0; i < 8; ++i) ctx[0x38 + i] = (uint8_t)(n >> (56 - 8 * i));
        uint8_t h[20];
        sha1(ctx, sizeof ctx, h);
        for (size_t i = 0; i < 16 && at + i < out.size(); ++i) out[at + i] = (char)(out[at + i] ^ h[i]);
    }
    return out;
}

std::string sha1_of(const std::string& s) {
    uint8_t h[20];
    sha1((const uint8_t*)s.data(), s.size(), h);
    return std::string((const char*)h, 20);
}
}

std::string write_package(const std::string& content_id, uint32_t content_type, const std::vector<PackageFile>& files) {
    struct Item {
        std::string name, data;
        uint32_t flags;
    };
    std::vector<Item> items;
    std::vector<std::string> folders;
    for (const auto& f : files) {
        for (size_t slash = f.name.find('/'); slash != std::string::npos; slash = f.name.find('/', slash + 1)) {
            const std::string dir = f.name.substr(0, slash);
            if (std::find(folders.begin(), folders.end(), dir) == folders.end()) folders.push_back(dir);
        }
        items.push_back({f.name, f.data, 0x80000003u});
    }
    for (const auto& d : folders) items.push_back({d, "", 0x80000004u});
    const auto pad16 = [](uint64_t n) { return (n + 15) & ~15ull; };
    std::string data(items.size() * 32, '\0');
    uint64_t at = data.size();
    std::vector<uint64_t> name_at(items.size()), body_at(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        name_at[i] = at;
        at += pad16(items[i].name.size());
    }
    for (size_t i = 0; i < items.size(); ++i) {
        body_at[i] = at;
        if ((items[i].flags & 0xFF) != 4) at += pad16(items[i].data.size());
    }
    for (size_t i = 0; i < items.size(); ++i) {
        put32(data, i * 32, (uint32_t)name_at[i]);
        put32(data, i * 32 + 4, (uint32_t)items[i].name.size());
        put64(data, i * 32 + 8, body_at[i]);
        put64(data, i * 32 + 16, items[i].data.size());
        put32(data, i * 32 + 24, items[i].flags);
    }
    for (const auto& it : items) {
        data += it.name;
        data.resize(pad16(data.size()), '\0');
    }
    const size_t table_size = data.size();
    std::string bodies;
    for (const auto& it : items) {
        if ((it.flags & 0xFF) == 4) continue;
        data += it.data;
        data.resize(pad16(data.size()), '\0');
        bodies += it.data;
    }
    std::string hdr(0x80, '\0');
    put32(hdr, 0, 0x7F504B47);
    put32(hdr, 4, 0x01);  // debug, PS3
    put32(hdr, 8, 0xC0);
    put32(hdr, 12, 0x05);
    put32(hdr, 16, 0x80);
    put32(hdr, 20, (uint32_t)items.size());
    put64(hdr, 24, data.size() + 0x1A0);
    put64(hdr, 32, 0x140);
    put64(hdr, 40, data.size());
    memcpy(&hdr[48], content_id.data(), std::min<size_t>(content_id.size(), 0x30));
    // QA digest: the files' bytes, then parts of the header with its digest fields still zero, then the table
    std::string qa_input = bodies + hdr.substr(0, 0x30) + hdr.substr(0x60, 0x20) + hdr.substr(0x60, 0x20) +
                           hdr.substr(0x60, 0x10) + data.substr(0, table_size);
    const std::string qa = sha1_of(qa_input);
    memcpy(&hdr[0x60], qa.data(), 16);
    const uint8_t* key = (const uint8_t*)&hdr[0x60];
    const std::string licensee = key_stream_xor(key, UINT64_MAX, std::string(16, '\0'));
    memcpy(&hdr[0x70], licensee.data(), 16);
    std::string meta(0x40, '\0');
    const uint32_t m[] = {1, 4, 3, 2, 4, content_type ? content_type : 5, 3, 4, 0x0E, 4, 8};
    for (size_t i = 0; i < sizeof m / sizeof m[0]; ++i) put32(meta, i * 4, m[i]);
    put32(meta, 48, (uint32_t)data.size());
    put32(meta, 52, 5);
    put32(meta, 56, 4);
    put16(meta, 60, 0x1061);
    const std::string hdr_sha = sha1_of(hdr).substr(3, 16), meta_sha = sha1_of(meta).substr(3, 16);
    const std::string enc1 = key_stream_xor((const uint8_t*)meta_sha.data(), 0, std::string(0x30, '\0'));
    const std::string enc2 = key_stream_xor((const uint8_t*)hdr_sha.data(), 0, enc1);
    std::string out = hdr + hdr_sha + enc2 + meta + meta_sha + enc1;
    out += key_stream_xor(key, 0, data);
    out.append(0x60, '\0');
    return out;
}

bool needs_registration(const Info& info) {
    for (const auto& e : info.entries)
        if (!e.folder() && e.name == "PARAM.SFO") return true;
    return false;
}

bool registration_package(const Info& info, const std::string& game_folder, std::string& out, std::string& problem) {
    std::vector<PackageFile> files(1);
    files[0].name = "PARAM.SFO";
    if (!lib::read_file(lib::join_path(game_folder, "PARAM.SFO"), files[0].data, 1 << 20) || files[0].data.empty()) {
        problem = "the game's PARAM.SFO could not be read";
        return false;
    }
    PackageFile icon;
    icon.name = "ICON0.PNG";
    if (lib::read_file(lib::join_path(game_folder, "ICON0.PNG"), icon.data, 4 << 20) && !icon.data.empty())
        files.push_back(std::move(icon));
    std::sort(files.begin(), files.end(), [](const PackageFile& a, const PackageFile& b) { return a.name < b.name; });
    out = write_package(info.content_id, info.content_type, files);
    return true;
}

int recover(const std::string& staging_root, const std::string& game_root) {
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(staging_root, entries, false)) return 0;
    int handled = 0;
    for (const auto& e : entries) {
        if (!e.is_dir) continue;
        const std::string dir = lib::join_path(staging_root, e.name);
        Journal j;
        std::string problem;
        if (load(dir, j) && j.state == "moving") {
            if (commit(dir, j, game_root, problem)) LOG("direct install: finished moving %s into %s", e.name.c_str(), j.folder.c_str());
            else {
                LOG("direct install: %s: %s", e.name.c_str(), problem.c_str());
                continue;
            }
        } else {
            LOG("direct install: removed the unfinished unpacking of %s", e.name.c_str());
        }
        lib::remove_tree(dir);
        ++handled;
    }
    return handled;
}

}
