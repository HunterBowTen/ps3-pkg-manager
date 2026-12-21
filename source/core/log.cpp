#include "core/log.h"

#include <atomic>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "pal/services.h"

namespace lib {

static FILE* g_log = nullptr;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static LogPolicy g_policy;

void log_configure(const LogPolicy& policy) { g_policy = policy; }

static std::string g_log_path, g_log_path_direct;
static std::string g_pending;
static pthread_mutex_t g_write_lock = PTHREAD_MUTEX_INITIALIZER;
constexpr size_t kPendingMax = 512 * 1024;
static bool g_pending_dropped = false;
static size_t g_written = 0;
static FILE* g_open_file = nullptr;
static std::atomic<bool> g_immediate{true};
static const char kStartedOver[] = "[log: this log reached its size limit and started over; earlier lines are gone]\n";

static void write_pending() {
    pthread_mutex_lock(&g_write_lock);
    std::string lines;
    pthread_mutex_lock(&g_log_lock);
    lines.swap(g_pending);
    const bool dropped = g_pending_dropped;
    g_pending_dropped = false;
    const std::string path = g_log_path;
    pthread_mutex_unlock(&g_log_lock);
    if (dropped) lines += "[log: lines were dropped: too many at once]\n";
    const bool keep_open = g_immediate;
    if (!lines.empty() && !path.empty()) {
        const bool over = g_written + lines.size() > g_policy.max_bytes;
        if (over && g_open_file) {
            fclose(g_open_file);
            g_open_file = nullptr;
        }
        FILE* file = g_open_file ? g_open_file : fopen(path.c_str(), over ? "w" : "a");
        if (file) {
            if (over) {
                fputs(kStartedOver, file);
                g_written = sizeof kStartedOver - 1;
            }
            fwrite(lines.data(), 1, lines.size(), file);
            g_written += lines.size();
            fflush(file);
            g_open_file = file;
        }
    }
    if (g_open_file && !keep_open) {
        fclose(g_open_file);
        g_open_file = nullptr;
    }
    pthread_mutex_unlock(&g_write_lock);
}

static void* log_writer(void*) {
    if (g_policy.writer_thread_start) g_policy.writer_thread_start();
    for (;;) {
        usleep(500 * 1000);
        write_pending();
    }
    return nullptr;
}

constexpr int kRecentLines = 40, kRecentWidth = 240;
static char g_recent[kRecentLines][kRecentWidth];
static int g_recent_next = 0;

void log_open(const std::string& path) {
    pthread_mutex_lock(&g_write_lock);
    if (g_open_file) {
        fclose(g_open_file);
        g_open_file = nullptr;
    }
    pthread_mutex_lock(&g_log_lock);
    g_written = 0;
    if (g_log) fclose(g_log);
    const std::string previous = path.substr(0, path.rfind('.')) + ".prev.log";
    if (g_policy.buffered_writer) {
        unlink(previous.c_str());
        rename(path.c_str(), previous.c_str());
        g_log_path = path;
        if (FILE* created = fopen(path.c_str(), "w")) fclose(created);
        static bool writer_started = false;
        if (!writer_started) {
            pthread_t writer;
            writer_started = pthread_create(&writer, nullptr, log_writer, nullptr) == 0;
            if (writer_started) pthread_detach(writer);
        }
    } else {
        unlink(previous.c_str());  // Windows' rename() does not replace
        rename(path.c_str(), previous.c_str());
        g_log = fopen(path.c_str(), "w");
        g_log_path_direct = path;
    }
    pthread_mutex_unlock(&g_log_lock);
    pthread_mutex_unlock(&g_write_lock);
}

void log_close() {
    if (g_policy.buffered_writer) write_pending();
    pthread_mutex_lock(&g_write_lock);
    if (g_open_file) {
        fclose(g_open_file);
        g_open_file = nullptr;
    }
    pthread_mutex_unlock(&g_write_lock);
    pthread_mutex_lock(&g_log_lock);
    if (g_log) fclose(g_log);
    g_log = nullptr;
    g_log_path.clear();
    g_log_path_direct.clear();
    pthread_mutex_unlock(&g_log_lock);
}

void log_set_immediate(bool on) {
    g_immediate = on;
    if (g_policy.buffered_writer) write_pending();
}

namespace {
std::atomic<bool> g_debug{false};
std::atomic<LogSink> g_sink{nullptr};
}

void log_set_debug(bool on) { g_debug = on || g_policy.force_debug; }
bool log_debug() { return g_debug; }

static void ps3_format(const char* in, char* out, size_t size) {
    size_t n = 0;
    for (; *in && n + 3 < size; ++in) {
        out[n++] = *in;
        if (*in != '%') continue;
        if (in[1] == '%') {
            out[n++] = *++in;
            continue;
        }
        while (in[1] && strchr("-+ #0123456789.*", in[1]) && n + 3 < size) out[n++] = *++in;
        if (in[1] == 'z' || in[1] == 'j') {
            out[n++] = 'l';
            ++in;
        } else if (in[1] == 'l' && in[2] == 'l') {
            out[n++] = 'l';
            in += 2;
        }
    }
    out[n] = 0;
}

void log_line(const char* format, ...) {
    char message[1024];
    const char* layout = format;
    char fixed[512];
    if (g_policy.narrow_length_modifiers) {
        ps3_format(format, fixed, sizeof fixed);
        layout = fixed;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, layout, args);
    va_end(args);

    const unsigned long long ms = (pal::installed() ? pal::clock().now_ms() : 0);
    pthread_mutex_lock(&g_log_lock);
    if (g_log) {
        const int written = fprintf(g_log, "[%7llu.%03llu] %s\n", ms / 1000, ms % 1000, message);
        fflush(g_log);
        if (written > 0) g_written += (size_t)written;
        if (g_written > g_policy.max_bytes && !g_log_path_direct.empty()) {
            if (FILE* fresh = freopen(g_log_path_direct.c_str(), "w", g_log)) {
                g_log = fresh;
                fputs(kStartedOver, g_log);
                fflush(g_log);
                g_written = sizeof kStartedOver - 1;
            } else {
                g_log = nullptr;
            }
        }
    }
    if (!g_log_path.empty()) {
        if (g_pending.size() < kPendingMax) {
            char stamp[32];
            snprintf(stamp, sizeof stamp, "[%7llu.%03llu] ", ms / 1000, ms % 1000);
            g_pending += stamp;
            g_pending += message;
            g_pending += '\n';
        } else {
            g_pending_dropped = true;
        }
    }
    snprintf(g_recent[g_recent_next], kRecentWidth, "[%7llu.%03llu] %.200s", ms / 1000, ms % 1000, message);
    g_recent_next = (g_recent_next + 1) % kRecentLines;
    if (g_policy.echo_stderr) fprintf(stderr, "[%7llu.%03llu] %s\n", ms / 1000, ms % 1000, message);
    const bool write_now = g_policy.buffered_writer && g_immediate && !g_log_path.empty();
    pthread_mutex_unlock(&g_log_lock);
    if (write_now) write_pending();
    if (const LogSink sink = g_sink.load()) {
        char line[1100];
        const int length = snprintf(line, sizeof line, "[%7llu.%03llu] %s\n", ms / 1000, ms % 1000, message);
        if (length > 0) sink(line, (size_t)length < sizeof line ? (size_t)length : sizeof line - 1);
    }
}

void log_set_sink(LogSink sink) {
    if (sink) {
        char recent[kRecentLines][kRecentWidth];
        int next = 0;
        pthread_mutex_lock(&g_log_lock);
        memcpy(recent, g_recent, sizeof recent);
        next = g_recent_next;
        pthread_mutex_unlock(&g_log_lock);
        for (int i = 0; i < kRecentLines; ++i) {
            const char* line = recent[(next + i) % kRecentLines];
            if (!line[0]) continue;
            char with_end[kRecentWidth + 2];
            const int length = snprintf(with_end, sizeof with_end, "%s\n", line);
            if (length > 0) sink(with_end, (size_t)length);
        }
    }
    g_sink = sink;
}

namespace {

void put(int fd, const char* text) {
    size_t left = strlen(text);
    while (left) {
        const ssize_t n = write(fd, text, left);
        if (n <= 0) return;
        text += n;
        left -= (size_t)n;
    }
}

void put_hex(int fd, uintptr_t value) {
    char out[19] = "0x";
    for (int i = 0; i < 16; ++i) out[2 + i] = "0123456789abcdef"[(value >> (60 - 4 * i)) & 15];
    out[18] = 0;
    put(fd, out);
}

void put_number(int fd, unsigned long value) {
    char digits[24];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < 22);
    char text[24];
    for (int i = 0; i < n; ++i) text[i] = digits[n - 1 - i];
    text[n] = 0;
    put(fd, text);
}

void put_report(int fd, int signal, const char* name, uintptr_t fault, uintptr_t pc, uintptr_t main_at) {
    put(fd, "PKG Manager crashed: signal ");
    put_number(fd, (unsigned long)signal);
    put(fd, " (");
    put(fd, name);
    put(fd, ")\nfault address ");
    put_hex(fd, fault);
    put(fd, "\ninstruction   ");
    put_hex(fd, pc);
    put(fd, "\nreference at  ");
    put_hex(fd, main_at);
    put(fd, "\n(reference = platform::install_crash_handler; the instruction's place in the\n"
            " program = instruction - reference + that function's address in the ELF)\n");
}

}

void log_crash(const char* crash_path, int signal, const char* name, uintptr_t fault, uintptr_t pc,
               uintptr_t main_at) {
    const unsigned long long ms = (pal::installed() ? pal::clock().now_ms() : 0);
    const bool locked = pthread_mutex_trylock(&g_log_lock) == 0;
    const int fd = open(crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        put_report(fd, signal, name, fault, pc, main_at);
        put(fd, "time          ");
        put_number(fd, (unsigned long)(ms / 1000));
        put(fd, " s after start\n\nLast log lines:\n");
        for (int i = 0; i < kRecentLines; ++i) {
            const char* line = g_recent[(g_recent_next + i) % kRecentLines];
            if (!line[0]) continue;
            put(fd, line);
            put(fd, "\n");
        }
        close(fd);
    }
    if (g_log) {
        fflush(g_log);
        const int log_fd = fileno(g_log);
        if (log_fd >= 0) put_report(log_fd, signal, name, fault, pc, main_at);
    }
    if (!g_log_path.empty()) {
        const int log_fd = open(g_log_path.c_str(), O_WRONLY | O_APPEND);
        if (log_fd >= 0) {
            if (locked && !g_pending.empty()) {
                put(log_fd, g_pending.c_str());
                g_pending.clear();
            }
            put_report(log_fd, signal, name, fault, pc, main_at);
            close(log_fd);
        }
    }
    if (locked) pthread_mutex_unlock(&g_log_lock);
}

void log_flush() {
    if (g_policy.buffered_writer) {
        write_pending();
        return;
    }
    pthread_mutex_lock(&g_log_lock);
    if (g_log) fflush(g_log);
    pthread_mutex_unlock(&g_log_lock);
}

bool log_previous_crash(const std::string& crash_path) {
    FILE* f = fopen(crash_path.c_str(), "rb");
    if (!f) return false;
    char line[256];
    int n = 0;
    while (n < 4 && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        log_line("previous run: %s", line);
        ++n;
    }
    fclose(f);
    const std::string previous = crash_path.substr(0, crash_path.rfind('.')) + ".prev.log";
    unlink(previous.c_str());
    rename(crash_path.c_str(), previous.c_str());
    return true;
}

}
