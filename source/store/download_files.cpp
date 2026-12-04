#include "store/download_files.h"

#include <map>
#include <memory>
#include <set>

#include "core/fs.h"
#include "core/worker.h"
#include "pal/services.h"
#include "store/installer.h"
#include "core/redraw.h"

namespace store::download_files {

namespace {

struct Package {
    uint64_t size = 0;
    bool is_package = false;
};
struct Folder {
    std::set<std::string> files;
    std::map<std::string, Package> packages;
};

struct Entry {
    std::shared_ptr<const Folder> folder;
    bool reading = false, stale = false;
};

std::map<std::string, Entry> g_folders;
uint64_t g_generation = 1;

std::shared_ptr<Folder> read_folder(const std::string& dir) {
    auto out = std::make_shared<Folder>();
    std::vector<lib::DirEntry> entries;
    if (!lib::list_dir(dir, entries, false)) return out;
    for (const auto& e : entries) {
        if (e.is_dir) continue;
        out->files.insert(e.name);
        if (e.name.size() > 4 && e.name.compare(e.name.size() - 4, 4, ".pkg") == 0) {
            const std::string path = lib::join_path(dir, e.name);
            out->packages[e.name] = {lib::file_size(path), is_package_file(path)};
        }
    }
    return out;
}

void read_async(const std::string& dir, Entry& entry) {
    entry.reading = true;
    entry.stale = false;
    lib::run_async(
        [dir]() {
            std::shared_ptr<const Folder> folder = read_folder(dir);
            lib::post([dir, folder]() {
                Entry& e = g_folders[dir];
                e.folder = folder;
                e.reading = false;
                ++g_generation;
                lib::request_redraw();
            });
        },
        0);
}

}

bool lookup(const Item& item, Downloads::FileState& state) {
    state = Downloads::FileState::None;
    const std::string path = package_path(item);
    if (path.empty()) return true;
    const std::string dir = lib::parent_dir(path), name = lib::file_name(path);
    Entry& entry = g_folders[dir];
    if (!entry.reading && (!entry.folder || entry.stale)) read_async(dir, entry);
    if (!entry.folder) return false;
    const Folder& f = *entry.folder;
    if (f.files.count(name)) {
        const auto pkg = f.packages.find(name);
        const bool complete = pkg != f.packages.end() && pkg->second.is_package &&
                              (!item.size || !item.size_exact || pkg->second.size == item.size);
        state = complete ? Downloads::FileState::Complete : Downloads::FileState::Partial;
    } else if (f.files.count(name + ".part")) {
        state = Downloads::FileState::Partial;
    }
    return true;
}

void invalidate() {
    for (auto& folder : g_folders) folder.second.stale = true;
}

uint64_t generation() { return g_generation; }

}
