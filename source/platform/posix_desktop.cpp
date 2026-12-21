#include "platform/posix_desktop.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/statvfs.h>
#ifndef __APPLE__
#include <ucontext.h>
#endif
#endif

#include "core/log.h"

namespace platform {

namespace {

char g_crash_path[512];

#ifdef _WIN32
void on_signal(int sig) {
    const char* name = sig == SIGSEGV ? "Segmentation fault" : sig == SIGILL ? "Illegal instruction"
                     : sig == SIGFPE ? "Floating point exception" : sig == SIGABRT ? "Aborted" : "Signal";
    lib::log_crash(g_crash_path, sig, name, 0, 0, (uintptr_t)&install_posix_crash_handler);
    signal(sig, SIG_DFL);
    raise(sig);
}
#else
void on_crash(int sig, siginfo_t* info, void* context) {
    const uintptr_t fault = info ? (uintptr_t)info->si_addr : 0;
#if defined(__APPLE__)
    (void)context;
    const uintptr_t pc = 0;
#elif defined(__x86_64__)
    const uintptr_t pc = context ? (uintptr_t)((ucontext_t*)context)->uc_mcontext.gregs[REG_RIP] : 0;
#elif defined(__aarch64__)
    const uintptr_t pc = context ? (uintptr_t)((ucontext_t*)context)->uc_mcontext.pc : 0;
#else
    (void)context;
    const uintptr_t pc = 0;
#endif
    lib::log_crash(g_crash_path, sig, strsignal(sig), fault, pc, (uintptr_t)&install_posix_crash_handler);
}
#endif

}

void install_posix_crash_handler(const std::string& data_root) {
    snprintf(g_crash_path, sizeof g_crash_path, "%s/crash.log", data_root.c_str());
#ifdef _WIN32
    for (int sig : {SIGILL, SIGABRT, SIGFPE, SIGSEGV}) signal(sig, on_signal);
#else
    for (int sig : {SIGILL, SIGABRT, SIGFPE, SIGBUS, SIGSEGV}) {
        struct sigaction act {};
        act.sa_sigaction = on_crash;
        act.sa_flags = SA_SIGINFO | SA_RESETHAND;
        sigaction(sig, &act, nullptr);
    }
#endif
}

bool posix_free_space(const std::string& path, uint64_t& bytes) {
    bytes = 0;
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 0) return false;
    std::wstring wide((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &wide[0], n);
    ULARGE_INTEGER available;
    if (!GetDiskFreeSpaceExW(wide.c_str(), &available, nullptr, nullptr)) return false;
    bytes = (uint64_t)available.QuadPart;
    return true;
#else
    struct statvfs st;
    if (statvfs(path.c_str(), &st) != 0 || st.f_frsize == 0) return false;
    bytes = (uint64_t)st.f_bavail * st.f_frsize;
    return true;
#endif
}

}
