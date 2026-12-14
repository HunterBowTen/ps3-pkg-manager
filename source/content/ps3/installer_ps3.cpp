#include <lv2/process.h>
#include <ppu-lv2.h>
#include <sys/process.h>
#include <sysmodule/sysmodule.h>
#include <cell/np/drm.h>
#include <cell/np/init.h>

#include <stdlib.h>

#include <map>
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
    Item licensed = item;
    if (!license::rap_absent(licensed.rap)) {
        if (!license::valid_content_id(info.content_id)) {
            r.message = Tf("{1}: the package's content ID ({2}) is not valid.", {item.name, info.content_id});
            return r;
        }
        if (!licensed.content_id.empty() && licensed.content_id != info.content_id) {
            r.message = N_("The package's content ID differs from its list's licence.");
            return r;
        }
        licensed.content_id = info.content_id;
        licensed.title_id = info.content_id.substr(7, 9);
    }
    const license::Result licence = license::prepare(licensed);
    if (!licence.ok) { r.message = licence.message; return r; }
    if (!lib::starts_with(file, "/dev_hdd0/")) {
        r.message = Tf("{1} is on a USB drive: install it from Package Manager > Install Package Files.", {item.name});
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

std::string launch_path(const Item& item) {
    if (item.title_id.size() != 9 || !lib::starts_with(item.title_id, "NP")) return "";
    static std::map<std::string, std::pair<uint32_t, std::string>> known;
    const uint32_t generation = store::installed_generation();
    auto at = known.find(item.title_id);
    if (at != known.end() && at->second.first == generation) return at->second.second;
    const std::string eboot = "/dev_hdd0/game/" + item.title_id + "/USRDIR/EBOOT.BIN";
    std::string path = lib::file_exists(eboot) ? eboot : "";
    known[item.title_id] = {generation, path};
    return path;
}

InstallResult launch_title(const Item& item) {
    InstallResult r;
    const std::string eboot = launch_path(item);
    if (eboot.empty()) {
        r.message = Tf("Start {1} from the XMB (Game).", {item.name});
        return r;
    }
    static uint8_t np_pool[128 * 1024];
    const int module = sysModuleLoad(SYSMODULE_SYSUTIL_NP);
    int np = -1, licensed = -1;
    if (module == 0) {
        np = sceNpInit(sizeof(np_pool), np_pool);
        if (np == 0 || np == (int)SCE_NP_ERROR_ALREADY_INITIALIZED)
            licensed = sceNpDrmIsAvailable2(nullptr, eboot.c_str());
    }
    LOG("launch: %s (%s); NP module 0x%x, init 0x%x, licence check 0x%x", item.title_id.c_str(), eboot.c_str(),
        (unsigned)module, (unsigned)np, (unsigned)licensed);
    downloads().stop();
    pal::system().shutdown();
    if (licensed == 0)
        sceNpDrmProcessExitSpawn2(nullptr, eboot.c_str(), nullptr, nullptr, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    sysProcessExitSpawn2(eboot.c_str(), nullptr, nullptr, nullptr, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    r.message = Tf("Could not start {1}.", {item.name});
    return r;
}

InstallResult delete_app(const Item& item) {
    InstallResult r;
    r.message = Tf("Delete {1} from the XMB: under Game, select it, press Triangle and choose Delete.", {item.name});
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
