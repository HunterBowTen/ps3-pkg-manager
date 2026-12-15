#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_package_backend.h"
#include "content/api/backend.h"
#include "content/ps3/rules_ps3.h"
#include "content/ps3/discs_ps3.h"
#include "core/usb_ext.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "content/ps3/installer_ps3.h"
#include "content/ps3/ps3_install_task.h"
#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_psn_art.h"

#ifndef PS3_APPID
#define PS3_APPID "PKG228000"
#endif
#ifndef PKGM_UPDATE_REPO
#define PKGM_UPDATE_REPO "HunterBowTen/ps3-pkg-manager"
#endif

namespace content {

namespace {

using store::Category;
using store::InstallResult;
using store::Item;

class Ps3Backend final : public Ps3PackageBackend {
public:
    Ps3Backend() {
        caps_.pending_tasks = true;
        caps_.background_download = true;
        caps_.licenses = true;
        caps_.delete_in_app = false;
        caps_.copy_from_ext_drives = true;
        caps_.github_releases = false;
        caps_.title_id_covers = true;
        caps_.app_icon = true;
    }

    const Capabilities& caps() const override { return caps_; }
    const Strings& strings() const override { return strings_; }
    const char* self_title_id() const override { return PS3_APPID; }
    const UpdateSource& update_source() const override { return update_; }

    std::string about(const std::string& version) const override {
        return lib::Tf("PKG Manager {1} for PS3 - a catalogue and downloader for your own content lists. No games or PKGs are "
                       "included: add your content sources in Settings.", {version}) + "\n" +
               lib::Tf("Packages are saved to /dev_hdd0/packages (or a USB drive). Send to XMB hands one to the console's own "
                       "installer: install it from the XMB, {1}.", {lib::T(store::ps3::kXmbInstallPlace)}) + "\n" +
               lib::Tf("Its settings, content lists and metadata live in {1}.", {"/dev_hdd0/game/" PS3_APPID "/USRDIR/data"}) + "\n" +
               lib::T("Free software under the GNU GPL v3; see USRDIR/licenses in the package.") + "\n" +
               store::ps3keys::about_text();
    }
    std::string credits() const override {
        return std::string("- ") + lib::T("Cover art from GameTDB. Game details from the PlayStation Store. Screenshots and box art from "
                      "libretro-thumbnails - https://github.com/libretro-thumbnails.") + "\n- " +
               lib::T("Built with PSL1GHT.");
    }

    const std::vector<Category>& tab_order() const override { return ps3::tab_order(); }
    Category classify_game(const Item& item) const override { return ps3::classify_game(item); }
    Box box(const Item& item) const override { return ps3::box(item); }
    void first_start(store::Config& config, const std::function<void()>& save_config) override {
        if (store::offer_homebrew_catalog(config)) {
            LOG("catalog: the Homebrew tab uses the built-in homebrew catalog (Settings > Content sources changes it)");
            save_config();
        }
        ps3::import_pkgi_lists(config, save_config);
    }
    std::string download_root() const override { return "/dev_hdd0/packages/"; }
    std::string system_root() const override { return "/dev_hdd0"; }

    bool on_fat32_drive(const std::string& path) const override { return lib::starts_with(path, "/dev_usb"); }

    bool license_missing(const std::string& rap) const override { return store::license::rap_missing(rap); }
    const char* license_label(const std::string& rap) const override { return ps3::license_label(rap); }
    LicenseResult prepare_license(const Item& item) override {
        const store::license::Result r = store::license::prepare(item);
        LicenseResult out;
        out.ok = r.ok;
        out.message = r.message;
        return out;
    }

    Installed scan_installed() override { return ps3::scan_installed(system_root()); }
    uint64_t rescan_interval_ms() const override { return 15000; }
    std::string installed_sfo(const Item& item) override { return ps3::installed_sfo(system_root(), item); }
    std::string delete_problem(const Item& item) override { return ps3::delete_problem(system_root(), item, self_title_id()); }

    InstallResult install_local(const std::string& file, const Item& item) override {
        return store::ps3::platform_install_local(file, item);
    }
    store::InstallTaskProgress query_task(int32_t task) override { return store::ps3::query_install_task(task); }
    bool release_task(int32_t task, bool stop, std::string& problem) override {
        return store::ps3::release_install_task(task, stop, problem);
    }
    bool launchable(const Item& item) override {
        return !store::ps3::launch_path(item).empty() && item.category != Category::DLC && item.category != Category::Themes &&
               item.category != Category::Avatars && item.category != Category::Updates;
    }
    InstallResult launch(const Item& item) override { return store::ps3::launch_title(item); }
    InstallResult remove(const Item& item) override { return store::ps3::delete_app(item); }

    bool waiting_install(const Item& item) override { return store::ps3::waiting_for_xmb(item); }
    bool in_downloads(const Item& item) override { return store::ps3::in_xmb_downloads(item); }
    std::vector<PendingInstall> pending_installs() override {
        std::vector<PendingInstall> out;
        for (const auto& pending : store::ps3task::pending_installs()) out.push_back({pending.content_id, pending.path});
        return out;
    }
    bool remove_waiting(const Item& item, std::string& message) override {
        return store::ps3::remove_waiting_for_xmb(item, message);
    }
    std::string background_download_problem(const Item& item) override {
        return store::ps3::background_download_problem(item);
    }
    InstallResult download_in_background(const Item& item) override { return store::ps3::download_in_background(item); }
    bool remove_from_downloads(const Item& item, std::string& message) override {
        return store::ps3::remove_from_xmb_downloads(item, message);
    }

    DiscState disc_state() override { return store::ps3::discs::state(store::ps3::discs::console_cobra()); }
    InstallResult play_disc(const std::string& path, const Item& item) override {
        return store::ps3::discs::play(store::ps3::discs::console_cobra(), store::ps3::discs::console_webman(), path,
                                       item, lib::usb_ext::handles(path));
    }
    InstallResult unmount_disc() override { return store::ps3::discs::unmount(store::ps3::discs::console_cobra()); }
    void webman_refresh() override {
        store::ps3::discs::refresh(store::ps3::discs::console_cobra(), store::ps3::discs::console_webman());
    }

    bool set_app_icon(const std::string& png, std::string& problem) override {
        const std::string path = "/dev_hdd0/game/" PS3_APPID "/ICON0.PNG";
        std::string current;
        if (lib::read_file(path, current, 1 << 20) && current == png) return true;
        if (lib::write_file_atomic(path, png)) return true;
        problem = N_("Could not change the app icon.");
        return false;
    }

private:
    Capabilities caps_;
    Strings strings_{
        "PS3",
        "PS3",
        N_("Send to XMB"),
        "Package Manager > Install Package Files > Standard",
        "Game > Package Manager > Install Package Files",
        store::ps3::kXmbInstallPlace,
        N_("Delete it from the XMB: under Game, select {1}, press Triangle and choose Delete. That removes "
        "the game, its updates and add-ons, and its entry on the XMB. (Deleting only its files from "
        "PKG Manager would leave the XMB entry behind.)"),
        N_("In RPCS3: quit PKG Manager, choose File > Boot VSH/XMB and press the PS button once. In the Game column, "
           "select \xE2\x98\x85 Install with this title and press X, then leave with Emulation > Stop."),
        N_("Waiting in XMB - in RPCS3: File > Boot VSH/XMB, then Game > \xE2\x98\x85 Install"),
    };
    UpdateSource update_{PKGM_UPDATE_REPO, "/dev_hdd0/packages", "/dev_hdd0/packages/PKGManager-update.pkg"};
};

Ps3Backend g_ps3;

}

Backend& platform_backend() {
    store::license::use_console_paths(true);
    return g_ps3;
}

}
