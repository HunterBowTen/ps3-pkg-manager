#pragma once
#include <functional>
#include <string>

#include "store/catalog.h"

namespace store {

struct InstallResult {
    bool ok = false;
    std::string message;
    int32_t task_id = -1;
    std::string note;
    bool by_hand = false;
};
enum class InstallTaskState { Pending, Complete, Failed, Unknown };
enum class InstallAttention { None, VerificationStalled, ReleaseStalled, FailedTaskHeld };
struct InstallTaskProgress {
    InstallTaskState state = InstallTaskState::Unknown;
    std::string message;
    int percent = -1;
    uint64_t done = 0, total = 0;
    InstallAttention attention = InstallAttention::None;
};
bool installation_uses_file(const std::string& path);
bool installations_pending();
InstallTaskProgress installation_progress(const std::string& path);
std::vector<std::string> installer_tick(bool force = false);
constexpr uint64_t kInstallVerifyTimeoutMs = 5 * 60 * 1000;
bool recheck_installation(const std::string& path, std::string& message);
bool abandon_installation(const std::string& path, bool forget_unreleased, std::string& message);
bool delete_downloaded_package(const std::string& path, std::string& problem);
std::string installed_app_sfo(const Item& item);
std::string package_file_name(const Item& item);
std::string package_file_name(const Item& item, const std::string& folder);
bool own_package_file_name(const std::string& name);
constexpr uint64_t kFat32MaxFile = 0xFFFFFFFFull;
InstallResult install_local(const std::string& file, const Item& item);
struct UsbCopy {
    std::string path, name;
};
void remember_usb_copy(const std::string& path, const Item& item);
std::vector<UsbCopy> take_installed_usb_copies();

bool is_installed(const Item& item);
std::string app_delete_problem(const Item& item);
bool is_installed_version(const Item& item);
void refresh_installed(bool force = false);
uint32_t installed_generation();
std::string installed_package_version(const Item& item);
bool update_available(const Item& item);
bool install_detectable(Category category);

std::string package_path(const Item& item);
bool is_package_file(const std::string& path);

struct PackageHeader {
    std::string content_id, package_type;
    std::string final_url;
    uint32_t content_type = 0;
};
std::string self_install_problem(const std::string& source, const Item& item);
std::string install_problem(const std::string& file, const Item& item);
bool read_package_header(const std::string& source, PackageHeader& out);

// A package found on a USB drive by find_usb_packages (Install from USB).
struct UsbPackage {
    std::string path;
    // The list's title when a list has the package's content ID; otherwise made from the package itself.
    Item item;
    bool from_list = false;
    // A licence for it in a USB drive's exdata folder (<content ID>.rap or .RAP).
    bool licence_on_usb = false;
};
// The PS3 packages in the root and the packages folder of each connected USB drive, by name; titles that are in
// the list keep its name, category and licence.
std::vector<UsbPackage> find_usb_packages(const std::shared_ptr<Catalog>& list);

}
