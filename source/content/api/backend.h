#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "store/catalog.h"
#include "store/installer.h"

namespace content {

struct Capabilities {
    bool installs = true;
    bool pending_tasks = false;
    bool background_download = false;
    bool licenses = false;
    bool copy_from_ext_drives = false;
    bool github_releases = true;
    bool title_id_covers = false;
    bool usb_destination = true;
    bool self_update = true;
    bool app_icon = false;
};

struct Strings {
    const char* console_name = "";
    const char* games_tab = nullptr;
    const char* install_label = nullptr;
    const char* installer_menu = "";
    const char* update_installer = "";
    const char* pending_place = "";
    const char* emulator_install_steps = nullptr;
    const char* emulator_waiting = nullptr;
};

struct UpdateSource {
    const char* repo;
    const char* folder;
    const char* file;
};

enum class Box { PS1, PS2, PSP, PS3 };

struct Installed {
    std::set<std::string> apps, patches, addcont;
};

struct PendingInstall {
    std::string content_id;
    std::string path;
};

struct LicenseResult {
    bool ok = true;
    std::string message;
};

using ByteReader = std::function<bool(uint64_t offset, size_t size, uint8_t* out)>;

class Backend {
public:
    virtual ~Backend() = default;

    virtual const Capabilities& caps() const = 0;
    virtual const Strings& strings() const = 0;
    virtual const char* self_title_id() const = 0;
    virtual const UpdateSource& update_source() const = 0;
    virtual std::string about(const std::string& version) const = 0;
    virtual std::string credits() const = 0;

    virtual const std::vector<store::Category>& tab_order() const = 0;
    virtual store::Category classify_game(const store::Item& item) const { return store::Category::Games; }
    virtual Box box(const store::Item& item) const = 0;
    virtual void first_start(store::Config& config, const std::function<void()>& save_config) {}
    virtual std::string download_root() const = 0;
    virtual std::string system_root() const = 0;

    virtual const char* package_magic() const = 0;
    virtual bool parse_package_header(const std::string& head, store::PackageHeader& out) const = 0;
    virtual bool read_package_sfo(const std::string& path, std::string& bytes) const = 0;
    virtual bool on_fat32_drive(const std::string& path) const = 0;
    virtual bool package_icon(const ByteReader& read, uint64_t size, std::string* png, std::string& problem) const = 0;
    virtual bool package_background(const ByteReader& read, uint64_t size, std::string* png, std::string& problem) const = 0;
    virtual bool package_art(const ByteReader& read, uint64_t size, const std::string& rap, std::string& out,
                             std::string& problem) const = 0;
    virtual std::string package_art_problem() const { return ""; }

    virtual bool license_absent(const std::string& rap) const { return true; }
    virtual bool license_missing(const std::string& rap) const { return false; }
    virtual const char* license_label(const std::string& rap) const { return ""; }
    virtual LicenseResult prepare_license(const store::Item& item) { return {}; }

    virtual Installed scan_installed() = 0;
    virtual uint64_t rescan_interval_ms() const = 0;
    virtual std::string installed_sfo(const store::Item& item) = 0;
    virtual std::string delete_problem(const store::Item& item) = 0;

    virtual store::InstallResult install_local(const std::string& file, const store::Item& item) = 0;
    virtual store::InstallTaskProgress query_task(int32_t task) = 0;
    virtual bool release_task(int32_t task, bool stop, std::string& problem) = 0;
    virtual const char* start_place(const store::Item& item) = 0;
    virtual std::string installed_content_id(const store::Item& item) = 0;
    virtual store::InstallResult remove(const store::Item& item) = 0;

    // Installing a package from where it lies (a USB drive, NTFS and exFAT included) without the console's
    // installer. direct_install_problem: empty when install_direct can take it, else why not (untranslated); it reads
    // the package, so call it off the UI thread. progress gets bytes done and total; cancel stops it.
    virtual std::string direct_install_problem(const std::string& file, const store::Item& item) { return "not supported"; }
    virtual store::InstallResult install_direct(const std::string& file, const store::Item& item,
                                                const std::function<void(uint64_t, uint64_t)>& progress,
                                                const std::atomic<bool>& cancel) {
        return {};
    }
    // Removes or finishes what an interrupted direct install left behind. Run once at start, off the UI thread.
    virtual void recover_direct_installs() {}

    virtual bool waiting_install(const store::Item& item) { return false; }
    virtual bool in_downloads(const store::Item& item) { return false; }
    virtual std::vector<PendingInstall> pending_installs() { return {}; }
    virtual bool remove_waiting(const store::Item& item, std::string& message) { return false; }
    virtual std::string background_download_problem(const store::Item& item) { return "not supported"; }
    virtual store::InstallResult download_in_background(const store::Item& item) { return {}; }
    virtual bool remove_from_downloads(const store::Item& item, std::string& message) { return false; }

    virtual bool set_app_icon(const std::string& png, std::string& problem) {
        problem = "Not supported here.";
        return false;
    }

    virtual bool show_in_folder(const std::string& path, std::string& problem) {
        problem = "Not supported here.";
        return false;
    }
};

void install(Backend& backend);
Backend& backend();
bool installed();

Backend& platform_backend();

}
