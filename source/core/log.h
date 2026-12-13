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
    // When this run's log grows past this, it starts over with a note, keeping the newest lines.
    size_t max_bytes = 4 * 1024 * 1024;
};
void log_configure(const LogPolicy& policy);

void log_open(const std::string& path);
void log_close();
// With the buffered writer, write each line to the file as it is logged (the default; the file stays open
// and each line is flushed) or leave it to the writer thread, every half second. The app writes right away until its first frame, so a freeze during
// startup still leaves the last lines on disk.
void log_set_immediate(bool on);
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
