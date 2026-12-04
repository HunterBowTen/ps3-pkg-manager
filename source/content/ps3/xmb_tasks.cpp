#include "content/ps3/xmb_tasks.h"

#include <memory>
#include <set>

#include "core/fs.h"
#include "core/log.h"
#include "core/worker.h"
#include "pal/services.h"
#include "core/redraw.h"

namespace store::xmb_tasks {

namespace {

constexpr uint64_t kRefreshMs = 5000;

struct Folder {
    std::set<std::string> names;
    std::set<std::string> titles;
};

struct Index {
    Folder install, download;
};

Folder read_root(const std::string& root) {
    Folder out;
    if (root.empty()) return out;
    std::vector<lib::DirEntry> tasks;
    if (!lib::list_dir(root, tasks, false)) return out;
    for (const auto& task : tasks) {
        if (!task.is_dir || task.name == "." || task.name == "..") continue;
        std::vector<lib::DirEntry> files;
        if (!lib::list_dir(root + "/" + task.name, files, false)) continue;
        for (const auto& f : files) {
            if (f.is_dir || f.name.size() < 4 || f.name.compare(f.name.size() - 4, 4, ".pkg") != 0) continue;
            const std::string name = f.name.substr(0, f.name.size() - 4);
            out.names.insert(name);
            const size_t dash = name.find('-'), under = dash == std::string::npos ? dash : name.find('_', dash);
            if (under != std::string::npos && under > dash + 1) out.titles.insert(name.substr(dash + 1, under - dash - 1));
        }
    }
    return out;
}

std::string g_install_root, g_download_root;
std::shared_ptr<const Index> g_index;
uint64_t g_read_at = 0;
bool g_reading = false, g_stale = true;

void refresh_if_due() {
    if (g_reading) return;
    const uint64_t now = pal::clock().now_ms();
    if (!g_stale && g_index && now - g_read_at < kRefreshMs) return;
    g_reading = true;
    g_stale = false;
    const std::string install = g_install_root, download = g_download_root;
    lib::run_async(
        [install, download]() {
            auto index = std::make_shared<Index>();
            index->install = read_root(install);
            index->download = read_root(download);
            lib::post([index]() {
                g_index = index;
                g_read_at = pal::clock().now_ms();
                g_reading = false;
                lib::request_redraw();
            });
        },
        0);
}

}

void set_roots(const std::string& install_root, const std::string& download_root) {
    if (install_root == g_install_root && download_root == g_download_root) return;
    g_install_root = install_root;
    g_download_root = download_root;
    g_stale = true;
}

bool has(Kind kind, const std::string& key) {
    refresh_if_due();
    if (!g_index || key.empty()) return false;
    const Folder& folder = kind == Kind::Install ? g_index->install : g_index->download;
    return key.size() == 36 ? folder.names.count(key) > 0 : folder.titles.count(key) > 0;
}

void invalidate() { g_stale = true; }

}
