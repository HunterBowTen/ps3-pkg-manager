#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_package_backend.h"
#include "content/desktop/backend_desktop.h"

#include <utility>

#include "content/ps3/ps3_license.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_psn_art.h"
#include "content/ps3/rules_ps3.h"
#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "store/catalog.h"
#include "store/installer.h"

namespace content::desktop {

namespace {

using store::Category;
using store::InstallResult;
using store::Item;

constexpr const char* kNoInstalls = "PKG Manager only downloads on this computer: copy the PKG to a PS3 to install it.";

class DesktopBackend final : public Ps3PackageBackend {
public:
    explicit DesktopBackend(Desktop desktop) : desktop_(std::move(desktop)) {
        if (desktop_.downloads.empty()) desktop_.downloads = "Downloads/";
        if (!lib::ends_with(desktop_.downloads, "/")) desktop_.downloads += "/";
        update_folder_ = desktop_.downloads;
        update_file_ = desktop_.downloads + "PKGManager-update.pkg";
        update_ = {"HunterBowTen/ps3-pkg-manager", update_folder_.c_str(), update_file_.c_str()};

        caps_.installs = false;
        caps_.pending_tasks = false;
        caps_.background_download = false;
        caps_.licenses = false;
        caps_.copy_from_ext_drives = false;
        caps_.github_releases = true;
        caps_.title_id_covers = true;
        caps_.usb_destination = false;
        caps_.self_update = false;
    }

    const Capabilities& caps() const override { return caps_; }

    // A title's licence from its list goes beside its download as exdata/<content ID>.rap, so a USB drive made from the
    // download folder carries it: PKG Manager on the PS3 finds it there (Install from USB, or any install).
    LicenseResult prepare_license(const store::Item& item) override {
        store::license::Key rap{};
        if (store::license::rap_absent(item.rap) || !store::license::decode_rap(item.rap, rap) ||
            !store::license::valid_content_id(item.content_id))
            return {};
        const std::string package = store::package_path(item);
        if (package.empty()) return {};
        const std::string folder = lib::join_path(lib::parent_dir(package), "exdata");
        const std::string file = lib::join_path(folder, item.content_id + ".rap");
        if (lib::make_dirs(folder) && lib::write_file_atomic(file, std::string((const char*)rap.data(), rap.size())))
            LOG("licence: %s saved beside the download", file.c_str());
        else
            LOG("licence: could not save %s", file.c_str());
        return {};
    }
    const Strings& strings() const override { return strings_; }
    const char* self_title_id() const override { return "PKG228000"; }
    const UpdateSource& update_source() const override { return update_; }

    std::string about(const std::string& version) const override {
        return lib::Tf("PKG Manager {1} on this computer - a catalogue and downloader for your own PS3 content lists. No games "
                       "or PKGs are included: add your content sources in Settings.", {version}) + "\n" +
               lib::Tf("Packages are saved to {1}. Nothing is installed here: copy a PKG to a PS3 (a USB drive's "
                       "packages folder, or /dev_hdd0/packages) and install it there.", {desktop_.downloads}) + "\n" +
               lib::T("Free software under the GNU GPL v3; see the licenses folder beside the program.") + "\n" +
               store::ps3keys::about_text();
    }
    std::string credits() const override {
        return std::string("- ") + lib::T("Cover art from GameTDB. Game details from the PlayStation Store. Screenshots and box art from "
                      "libretro-thumbnails - https://github.com/libretro-thumbnails.") + "\n- " +
               lib::T("Built with SDL2 and libcurl.");
    }

    const std::vector<Category>& tab_order() const override { return ps3::tab_order(); }
    Category classify_game(const Item& item) const override { return ps3::classify_game(item); }
    Box box(const Item& item) const override { return ps3::box(item); }
    void first_start(store::Config& config, const std::function<void()>& save_config) override {
        if (store::offer_homebrew_catalog(config)) {
            LOG("catalog: the Homebrew tab uses the built-in homebrew catalog (Settings > Content sources changes it)");
            save_config();
        }
    }
    std::string download_root() const override { return desktop_.downloads; }
    std::string system_root() const override { return ""; }

    bool on_fat32_drive(const std::string& path) const override { return false; }

    Installed scan_installed() override { return {}; }
    uint64_t rescan_interval_ms() const override { return 60000; }
    std::string installed_sfo(const Item&) override { return ""; }
    std::string delete_problem(const Item&) override { return kNoInstalls; }

    InstallResult install_local(const std::string&, const Item&) override { return {false, kNoInstalls}; }
    store::InstallTaskProgress query_task(int32_t) override {
        return {store::InstallTaskState::Failed, kNoInstalls, -1, 0, 0};
    }
    bool release_task(int32_t, bool, std::string& problem) override {
        problem.clear();
        return true;
    }
    const char* start_place(const Item&) override { return nullptr; }
    std::string installed_content_id(const Item&) override { return ""; }
    InstallResult remove(const Item&) override { return {false, kNoInstalls}; }

    bool show_in_folder(const std::string& path, std::string& problem) override {
        if (!desktop_.show_in_folder) {
            problem = "This computer offers no file manager to open.";
            return false;
        }
        std::string target = path.empty() ? desktop_.downloads : path;
        if (!lib::file_exists(target) && !lib::dir_exists(target)) {
            target = lib::ends_with(target, "/") ? target : lib::parent_dir(target);
            if (target.empty()) target = desktop_.downloads;
            lib::make_dirs(target);
        }
        LOG("desktop: show in folder %s", target.c_str());
        return desktop_.show_in_folder(target, problem);
    }

private:
    Desktop desktop_;
    std::string update_folder_, update_file_;
    Capabilities caps_;
    Strings strings_{
        "PS3",
        "PS3",
        N_("Show in folder"),
        "a PS3: Package Manager > Install Package Files",
        "",
        "",
    };
    UpdateSource update_{};
};

}

std::unique_ptr<Backend> make_backend(Desktop desktop) { return std::make_unique<DesktopBackend>(std::move(desktop)); }

}
