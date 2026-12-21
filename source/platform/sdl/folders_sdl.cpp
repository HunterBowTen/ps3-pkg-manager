#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#endif

#include <string>
#include <thread>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "platform/sdl/sdl.h"

#ifndef _WIN32
extern char** environ;
#endif

namespace platform::sdl {

namespace {
const char* env(const char* name) {
    const char* v = getenv(name);
    return v && *v ? v : nullptr;
}
}

std::string downloads_folder() {
    if (const char* dir = env("PKGM_DOWNLOADS")) return dir;
    if (const char* data = env("PKGM_DATA")) return lib::join_path(data, "Downloads");
    if (const char* xdg = env("XDG_DOWNLOAD_DIR")) return lib::join_path(xdg, "PKG Manager");
#ifdef _WIN32
    if (const char* profile = env("USERPROFILE")) {
        std::string dir = lib::join_path(lib::join_path(profile, "Downloads"), "PKG Manager");
        for (char& c : dir)
            if (c == '\\') c = '/';
        return dir;
    }
#endif
    if (const char* home = env("HOME")) return lib::join_path(lib::join_path(home, "Downloads"), "PKG Manager");
    return "Downloads";
}

#ifdef _WIN32
bool show_in_folder(const std::string& path, std::string& problem) {
    std::string target = lib::dir_exists(path) ? path : lib::parent_dir(path);
    for (char& c : target)
        if (c == '/') c = '\\';
    const int n = MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, nullptr, 0);
    std::wstring wide(n > 0 ? (size_t)n : 1, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, target.c_str(), -1, &wide[0], n);
    const INT_PTR code = (INT_PTR)ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (code <= 32) {
        problem = "Could not open " + target + " (error " + std::to_string((long long)code) + ")";
        LOG("desktop: %s", problem.c_str());
        return false;
    }
    LOG("desktop: opened %s", target.c_str());
    return true;
}
#else
bool show_in_folder(const std::string& path, std::string& problem) {
    std::vector<std::string> args;
#if defined(__APPLE__)
    args = {"open"};
    if (!lib::dir_exists(path)) args.push_back("-R");
    args.push_back(path);
#else
    args = {"xdg-open", lib::dir_exists(path) ? path : lib::parent_dir(path)};
#endif
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int err = posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ);
    if (err != 0) {
        problem = std::string("Could not start ") + argv[0] + ": " + strerror(err);
        LOG("desktop: %s", problem.c_str());
        return false;
    }
    LOG("desktop: %s %s (pid %d)", args.front().c_str(), args.back().c_str(), (int)pid);
    std::thread([pid] {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) LOG("desktop: show in folder ended with status %d", status);
    }).detach();
    return true;
}
#endif

}
