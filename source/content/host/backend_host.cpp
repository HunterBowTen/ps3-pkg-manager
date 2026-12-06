#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_package_backend.h"
#include "content/host/backend_host.h"

#include <stdlib.h>

#include <map>
#include <vector>

#include "content/ps3/installer_ps3.h"
#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_psn_art.h"
#include "content/ps3/rules_ps3.h"
#include "content/ps3/xmb_tasks.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "pal/services.h"

namespace content {

namespace {

using store::Category;
using store::InstallResult;
using store::InstallTaskProgress;
using store::InstallTaskState;
using store::Item;

constexpr const char* kSelfTitleId = "PKG228000";

struct TaskResult {
    InstallTaskState state;
    bool releasable;
    int percent;
};
std::map<int32_t, TaskResult> g_task_results;

std::string task_key(const Item& item) { return item.content_id.size() == 36 ? item.content_id : item.title_id; }

class HostBackend final : public Ps3PackageBackend {
public:
    HostBackend() {
        caps_.delete_in_app = false;
        caps_.github_releases = false;
        caps_.title_id_covers = getenv("PKGM_PS3_COVERS") != nullptr;
        caps_.self_update = false;
    }

    const Capabilities& caps() const override { return caps_; }
    const Strings& strings() const override { return strings_; }
    const char* self_title_id() const override { return kSelfTitleId; }
    const UpdateSource& update_source() const override { return update_; }

    std::string about(const std::string& version) const override {
        return lib::Tf("PKG Manager {1} for PS3 - a catalogue and downloader for your own content lists. No games or PKGs are "
                       "included: add your content sources in Settings.", {version}) + "\n" +
               lib::T("Free software under the GNU GPL v3; see USRDIR/licenses in the package.") + "\n" +
               store::ps3keys::about_text();
    }
    std::string credits() const override {
        return std::string("- ") + lib::T("Built with PSL1GHT.");
    }

    const std::vector<Category>& tab_order() const override { return ps3::tab_order(); }
    Category classify_game(const Item& item) const override { return ps3::classify_game(item); }
    Box box(const Item& item) const override { return ps3::box(item); }
    std::string download_root() const override { return lib::join_path(pal::storage().data_root(), "Downloads/"); }
    std::string system_root() const override { return lib::join_path(pal::storage().data_root(), "system"); }

    bool on_fat32_drive(const std::string& path) const override {
        const char* root = getenv("PKGM_USB_ROOT");
        return getenv("PKGM_USB_FAT32") && root && lib::starts_with(path, root);
    }
    bool license_missing(const std::string& rap) const override { return store::license::rap_missing(rap); }
    const char* license_label(const std::string& rap) const override { return ps3::license_label(rap); }

    Installed scan_installed() override { return ps3::scan_installed(system_root()); }
    uint64_t rescan_interval_ms() const override { return 4000; }
    std::string installed_sfo(const Item& item) override { return ps3::installed_sfo(system_root(), item); }
    std::string delete_problem(const Item& item) override {
        return ps3::delete_problem(system_root(), item, self_title_id());
    }

    InstallResult install_local(const std::string& file, const Item& item) override {
        if (!store::is_package_file(file)) return {false, N_("This file is not a PS3 package.")};
        const std::string dir = lib::join_path(system_root(), "game/" + item.title_id);
        lib::make_dirs(dir);
        std::string sfo;
        if (store::ps3pkg::read_sfo(file, sfo)) lib::write_file_atomic(lib::join_path(dir, "PARAM.SFO"), sfo);
        std::string log;
        lib::read_file(lib::join_path(system_root(), "installs.txt"), log);
        log += item.title_id + " " + file + "\n";
        lib::write_file_atomic(lib::join_path(system_root(), "installs.txt"), log);
        LOG("installer (host): %s %s", item.title_id.c_str(), file.c_str());
        store::refresh_installed(true);
        InstallResult r;
        r.ok = true;
        r.message = "Installing " + item.name + " (host test).";
        r.task_id = next_task_++;
        return r;
    }

    InstallTaskProgress query_task(int32_t task) override {
        const auto found = g_task_results.find(task);
        const auto state = found == g_task_results.end() ? InstallTaskState::Complete : found->second.state;
        const int percent = state == InstallTaskState::Complete ? 100 : found->second.percent;
        return {state, "Simulated install result", percent, percent >= 0 ? (uint64_t)percent : 0, percent >= 0 ? 100u : 0u};
    }
    bool release_task(int32_t task, bool, std::string& problem) override {
        const auto found = g_task_results.find(task);
        if (found != g_task_results.end() && !found->second.releasable) { problem = "Simulated task still in use"; return false; }
        g_task_results.erase(task);
        problem.clear();
        return true;
    }

    bool launchable(const Item& item) override {
        return item.category != Category::Updates && item.category != Category::DLC && item.category != Category::Themes &&
               item.category != Category::Avatars;
    }
    InstallResult launch(const Item& item) override {
        LOG("launch (host): %s", item.title_id.c_str());
        return {true, "Starting " + item.name + " (host test)."};
    }
    InstallResult remove(const Item& item) override {
        store::refresh_installed(true);
        InstallResult r;
        r.message = store::app_delete_problem(item);
        if (!r.message.empty()) return r;
        r.ok = lib::remove_tree(lib::join_path(system_root(), "game/" + item.title_id));
        r.message = r.ok ? "Deleted " + item.name + " (host test)." : "Could not remove the simulated title.";
        store::refresh_installed(true);
        return r;
    }

    bool waiting_install(const Item& item) override { return in_xmb_tasks(store::xmb_tasks::Kind::Install, item); }
    bool in_downloads(const Item& item) override { return in_xmb_tasks(store::xmb_tasks::Kind::Download, item); }

private:
    std::string vsh_root(const char* sub) const { return lib::join_path(lib::join_path(system_root(), "vsh"), sub); }
    bool in_xmb_tasks(store::xmb_tasks::Kind kind, const Item& item) {
        store::xmb_tasks::set_roots(vsh_root("game_pkg"), vsh_root("task"));
        return store::xmb_tasks::has(kind, task_key(item));
    }

    Capabilities caps_;
    Strings strings_{
        "PS3",
        "PS3",
        N_("Send to XMB"),
        "Package Manager > Install Package Files > Standard",
        "Game > Package Manager > Install Package Files",
        store::ps3::kXmbInstallPlace,
        "Delete it from the XMB: under Game, select {1}, press Triangle and choose Delete.",
    };
    UpdateSource update_{" HunterBowTen/ps3-pkg-manager", "", ""};
    int32_t next_task_ = 1;
};

HostBackend g_host;

}

Backend& platform_backend() { return g_host; }

namespace host {
void set_install_task_result(int32_t task, InstallTaskState state, bool releasable, int percent) {
    g_task_results[task] = {state, releasable, percent};
}
}

}
