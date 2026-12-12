#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace lib {

struct LogPolicy {
    bool buffered_writer = false;
    bool narrow_length_modifiers = false;
    bool echo_stderr = false;
    bool force_debug = false;
    void (*writer_thread_start)() = nullptr;
};
void log_configure(const LogPolicy& policy);

void log_open(const std::string& path);
void log_line(const char* format, ...) __attribute__((format(printf, 1, 2)));

void log_crash(const char* crash_path, int signal, const char* name, uintptr_t fault, uintptr_t pc,
               uintptr_t main_at);
void log_flush();
bool log_previous_crash(const std::string& crash_path);

using LogSink = void (*)(const char* line, size_t length);
void log_set_sink(LogSink sink);

void log_set_debug(bool on);
bool log_debug();

}

#define LOG(...) ::lib::log_line(__VA_ARGS__)
#define LOGD(...)                                              \
    do {                                                       \
        if (::lib::log_debug()) ::lib::log_line(__VA_ARGS__); \
    } while (0)
