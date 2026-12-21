#include <ppu-lv2.h>

#include <stdlib.h>

#include <map>
#include <mutex>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "net/http.h"
#include "net/url.h"
#include "pal/services.h"
#include "store/downloads.h"
#include "store/installer.h"
#include "content/ps3/installer_ps3.h"
#include "content/ps3/ps3_install_task.h"
#include "content/ps3/ps3_pkg.h"
#include "content/ps3/ps3_pkg_install.h"
#include "content/ps3/ps3_license.h"
#include "content/ps3/xmb_tasks.h"
#include "core/i18n.h"

#ifndef PS3_APPID
#define PS3_APPID "PKG228000"
#endif

namespace store::ps3 {

using lib::T;
using lib::Tf;

void forget_waiting();

namespace {
// The licence for a package: the list's RAP (checked against the package's content ID) or one found on the console
// or a USB drive, made into a RIF when the console has an activated account.
bool prepare_licence(const Item& item, const ps3pkg::Info& info, license::Result& licence, std::string& message) {
    Item licensed = item;
    if (!license::rap_absent(licensed.rap)) {
        if (!license::valid_content_id(info.content_id)) {
            message = Tf("{1}: the package's content ID ({2}) is not valid.", {item.name, info.content_id});
            return false;
        }
        if (!licensed.content_id.empty() && licensed.content_id != info.content_id) {
            message = N_("The package's content ID differs from its list's licence.");
            return false;
        }
    }
    if (license::valid_content_id(info.content_id)) {
        licensed.content_id = info.content_id;
        licensed.title_id = info.content_id.substr(7, 9);
    }
    licence = license::prepare(licensed);
    if (!licence.ok) message = licence.message;
    return licence.ok;
}

constexpr const char* kGameRoot = "/dev_hdd0/game";

std::string staging_root() { return lib::join_path(pal::storage().data_root(), "install-staging"); }
}

InstallResult platform_install_local(const std::string& file, const Item& item) {
    InstallResult r;
    if (!is_package_file(file)) {
        r.message = N_("This file is not a PS3 package.");
        return r;
    }
    ps3pkg::Info info;
    std::string problem;
    if (!ps3pkg::read_info(file, info, problem)) {
        r.message = item.name + ": " + T(problem);
        LOG("installer: %s: %s", file.c_str(), problem.c_str());
        return r;
    }
    LOG("installer: %s (%s, type 0x%x) goes to the console's installer", file.c_str(), info.content_id.c_str(),
        (unsigned)info.content_type);
    license::Result licence;
    if (!prepare_licence(item, info, licence, r.message)) return r;
    if (!lib::starts_with(file, "/dev_hdd0/")) {
        r.message = Tf("{1} is on the USB drive. On the XMB go to Game > Package Manager > Install Package Files > Standard, "
                       "select it and press X. It installs straight from the USB drive.", {item.name});
        r.by_hand = true;
        return r;
    }
    std::string icon;
    lib::read_file("/dev_hdd0/game/" PS3_APPID "/ICON0.PNG", icon, 1 << 20);
    const std::string task = ps3task::create(file, item.name.empty() ? item.title_id : item.name, icon, problem);
    if (task.empty()) {
        LOG("installer: could not queue %s for installing: %s", item.name.c_str(), problem.c_str());
        r.message = Tf("Could not queue {1} for installing: {2}", {item.name, T(problem)});
        return r;
    }
    r.ok = true;
    r.message = Tf("{1} is ready to install from the XMB: {2}.", {item.name, T(kXmbInstallPlace)});
    if (!licence.message.empty()) r.message += " " + T(licence.message);
    r.note = T(licence.message);
    forget_waiting();
    return r;
}

std::string direct_install_problem(const std::string& file, const Item& item) {
    ps3pkg::Info info;
    std::string problem;
    if (!ps3pkg::read_info(file, info, problem)) return problem;
    ps3pkg::direct::Plan plan;
    if (!ps3pkg::direct::plan(info, plan, problem)) return problem;
    uint64_t free_bytes = 0;
    if (lib::free_space(kGameRoot, free_bytes) && free_bytes < plan.bytes + kStorageReserve)
        return Tf("not enough free space on the console: it needs {1}, {2} is free",
                  {lib::format_bytes(plan.bytes), lib::format_bytes(free_bytes)});
    return "";
}

InstallResult install_direct(const std::string& file, const Item& item,
                             const std::function<void(uint64_t, uint64_t)>& progress, const std::atomic<bool>& cancel) {
    InstallResult r;
    ps3pkg::Info info;
    std::string problem;
    if (!ps3pkg::read_info(file, info, problem)) {
        r.message = item.name + ": " + T(problem);
        return r;
    }
    recover_direct_installs();
    license::Result licence;
    if (!prepare_licence(item, info, licence, r.message)) return r;
    FILE* in = lib::open_file(file, "rb");
    if (!in) {
        r.message = Tf("Could not read {1}.", {lib::file_name(file)});
        return r;
    }
    setvbuf(in, nullptr, _IOFBF, 1 << 20);
    uint64_t next = 0;
    const ps3pkg::Reader read = [in, &next](uint64_t at, size_t size, uint8_t* out) {
        if (at != next && !lib::seek_file(in, at)) return false;
        if (fread(out, 1, size, in) != size) return false;
        next = at + size;
        return true;
    };
    ps3pkg::direct::Progress p;
    p.step = progress;
    p.cancel = &cancel;
    LOG("installer: %s (%s, type 0x%x) installs directly", file.c_str(), info.content_id.c_str(),
        (unsigned)info.content_type);
    const bool ok = ps3pkg::direct::install(read, info, staging_root(), kGameRoot, p, problem);
    fclose(in);
    if (!ok) {
        r.message = problem == "stopped" ? Tf("Installing {1} stopped.", {item.name})
                                         : Tf("Could not install {1}: {2}.", {item.name, T(problem)});
        return r;
    }
    r.ok = true;
    r.message = Tf("{1} is installed.", {item.name});
    if (ps3pkg::direct::needs_registration(info)) {
        // The XMB shows the game only once its installer has seen it: a second-long install of its PARAM.SFO and icon.
        ps3pkg::direct::Plan plan;
        ps3pkg::direct::plan(info, plan, problem);
        const std::string folder = lib::join_path(kGameRoot, plan.folder);
        std::string reg, icon;
        const std::string file = lib::join_path("/dev_hdd0/packages", info.content_id + ".xmb.pkg");
        lib::read_file(lib::join_path(folder, "ICON0.PNG"), icon, 4 << 20);
        if (!ps3pkg::direct::registration_package(info, folder, reg, problem) || !lib::make_dirs("/dev_hdd0/packages") ||
            !lib::write_file_atomic(file, reg) ||
            ps3task::create(file, item.name.empty() ? info.content_id.substr(7, 9) : item.name, icon, problem).empty()) {
            lib::remove_file(file);
            LOG("installer: %s: no XMB registration: %s", info.content_id.c_str(), problem.c_str());
            r.message = Tf("{1} is installed, but the XMB will not list it: {2}", {item.name, T(problem)});
        } else {
            LOG("installer: %s: XMB registration queued (%zu bytes)", info.content_id.c_str(), reg.size());
            r.message = Tf("{1} is installed. To show it in the XMB, install it in {2} (it takes a second).",
                           {item.name, T(kXmbInstallPlace)});
            forget_waiting();
        }
        r.note = r.message;
    }
    if (!licence.message.empty()) {
        r.message += " " + T(licence.message);
        r.note = r.note.empty() ? T(licence.message) : r.note + " " + T(licence.message);
    }
    return r;
}

void recover_direct_installs() {
    // Once per run, and before the first direct install (which calls this too): call_once holds a second caller
    // until it is done, so recovery never meets an install's own staging folder.
    static std::once_flag once;
    std::call_once(once, [] {
        if (const int n = ps3pkg::direct::recover(staging_root(), kGameRoot))
            LOG("installer: %d interrupted direct install(s) handled", n);
    });
}

namespace {
const std::string& task_key(const Item& item) { return item.content_id.size() == 36 ? item.content_id : item.title_id; }

const std::string g_install_root = ps3task::kInstallRoot, g_download_root = ps3task::kDownloadRoot;

bool in_xmb_tasks(xmb_tasks::Kind kind, const Item& item) {
    xmb_tasks::set_roots(g_install_root, g_download_root);
    return xmb_tasks::has(kind, task_key(item));
}
}

void forget_waiting() { xmb_tasks::invalidate(); }

bool waiting_for_xmb(const Item& item) { return in_xmb_tasks(xmb_tasks::Kind::Install, item); }

bool remove_waiting_for_xmb(const Item& item, std::string& message) {
    const std::vector<std::string> tasks = ps3task::tasks_for(task_key(item));
    bool all = true;
    for (const auto& folder : tasks) all = ps3task::remove(folder) && all;
    forget_waiting();
    message = tasks.empty() ? Tf("No PKG of {1} is waiting in the XMB.", {item.name})
              : all         ? Tf("Deleted the PKG of {1} waiting in the XMB.", {item.name})
                            : std::string(T("Could not delete all of the PKG waiting in the XMB."));
    return all && !tasks.empty();
}

namespace {
uint64_t remote_size(const std::string& url) {
    std::string at = url;
    for (int hop = 0; hop < 5; ++hop) {
        lib::HttpRawResult seen;
        lib::http_perform("GET", at, "", {{"Range", "bytes=0-0"}}, 20, [](const char*, size_t) { return true; },
                          [&seen](const lib::HttpRawResult& head) {
                              seen = head;
                              return false;
                          });
        if (seen.status >= 300 && seen.status < 400 && !seen.location.empty()) {
            at = lib::resolve_url(at, seen.location);
            continue;
        }
        if (seen.status == 206) {
            const size_t slash = seen.content_range.rfind('/');
            if (slash != std::string::npos) return strtoull(seen.content_range.c_str() + slash + 1, nullptr, 10);
        }
        if (seen.status == 200) return seen.content_length;
        LOG("downloads: size of %s: HTTP %d %s", at.c_str(), seen.status, seen.error.c_str());
        return 0;
    }
    return 0;
}
}

std::string background_download_problem(const Item& item) {
    if (item.content_id.size() != 36) return N_("its list gives no content ID, which the XMB needs to name the package.");
    if (!lib::starts_with(item.url, "http://")) return N_("the XMB's Download Manager only takes http:// links.");
    if (!request_headers(item.url).empty())
        return N_("config.json gives custom HTTP headers for its server, which the XMB's Download Manager cannot send.");
    return "";
}

InstallResult download_in_background(const Item& item) {
    InstallResult r;
    if (const std::string problem = background_download_problem(item); !problem.empty()) {
        r.message = Tf("{1} cannot be downloaded in the background: {2}", {item.name, T(problem)});
        return r;
    }
    if (!ps3task::downloads_for(task_key(item)).empty()) {
        r.message = Tf("{1} is already in the XMB's downloads.", {item.name});
        return r;
    }
    const uint64_t size = remote_size(item.url);
    if (size == 0) {
        r.message = Tf("Could not reach the server for {1}. Check the network and try again.", {item.name});
        return r;
    }
    uint64_t free_bytes = 0;
    if (lib::free_space("/dev_hdd0", free_bytes) && free_bytes < size + kStorageReserve) {
        r.message = Tf("Not enough free space for {1}: it needs {2}, {3} is free.",
                       {item.name, lib::format_bytes(size), lib::format_bytes(free_bytes)});
        return r;
    }
    std::string icon, problem;
    const license::Result licence = license::prepare(item);
    if (!licence.ok) { r.message = T(licence.message); return r; }
    lib::read_file("/dev_hdd0/game/" PS3_APPID "/ICON0.PNG", icon, 1 << 20);
    const std::string task = ps3task::queue_download(item.url, item.name.empty() ? item.title_id : item.name,
                                                     item.content_id, size, icon, problem);
    xmb_tasks::invalidate();
    if (task.empty()) {
        r.message = Tf("Could not add {1} to the XMB's downloads: {2}", {item.name, T(problem)});
        return r;
    }
    r.ok = true;
    r.message = Tf("{1} was added to the XMB's downloads. Restart the PS3 to start it (the console only picks up new "
                   "background downloads when it starts); once downloaded it is listed to install in {2}.",
                   {item.name, T(kXmbInstallPlace)});
    if (!licence.message.empty()) r.message += " " + T(licence.message);
    return r;
}

bool in_xmb_downloads(const Item& item) { return in_xmb_tasks(xmb_tasks::Kind::Download, item); }

bool remove_from_xmb_downloads(const Item& item, std::string& message) {
    const std::vector<std::string> tasks = ps3task::downloads_for(task_key(item));
    bool all = true;
    for (const auto& folder : tasks) all = ps3task::remove(folder) && all;
    xmb_tasks::invalidate();
    message = tasks.empty() ? Tf("{1} is not in the XMB's downloads.", {item.name})
              : all         ? Tf("Removed {1} from the XMB's downloads.", {item.name})
                            : Tf("Could not remove all of {1} from the XMB's downloads.", {item.name});
    return all && !tasks.empty();
}

InstallTaskProgress query_install_task(int32_t) {
    return {InstallTaskState::Failed, N_("The install was handed to the XMB.")};
}

bool release_install_task(int32_t, bool, std::string& problem) {
    problem.clear();
    return true;
}

InstallResult delete_app(const Item& item) {
    InstallResult r;
    r.message = store::app_delete_problem(item);
    if (!r.message.empty()) return r;
    const std::string folder = "/dev_hdd0/game/" + item.title_id;
    r.ok = lib::remove_tree(folder);
    LOG("delete: %s %s", folder.c_str(), r.ok ? "removed" : "not fully removed");
    r.message = r.ok ? Tf("Deleted {1}.", {item.name}) : Tf("Could not delete {1}.", {item.name});
    return r;
}

}

namespace store::license {

namespace {
int console_id(Key& idps) {
    lv2syscall2(867, (uint64_t)0x19003, (uint64_t)idps.data());
    return_to_user_prog(int);
}
}

Result prepare(const Item& item) {
    std::vector<std::string> folders{"/dev_hdd0/game/PS3XPLOIT/USRDIR"};
    for (const auto& drive : pal::storage().removable_roots()) folders.push_back(lib::join_path(drive,"exdata"));
    return prepare_at(item,"/dev_hdd0/exdata","/dev_hdd0/home",[](Key& idps) {
        return console_id(idps)==0;
    },folders);
}

}
