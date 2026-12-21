#include "core/usb_ext.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "core/log.h"
#include "core/worker.h"
#include "core/text.h"
#include "ff.h"
#include "ntfs.h"
#include "pal/services.h"

extern "C" {
uint32_t ps3_usb_sector_size(int port);
bool ps3_usb_read_only(int port);
void ps3_fatfs_disk_forget(BYTE pdrv);
}

namespace lib::usb_ext {

namespace {

enum class Kind { Ntfs, Exfat };

struct Mounted {
    Volume info;
    Kind kind = Kind::Ntfs;
    std::string name;
    std::unique_ptr<FATFS> fat;
};

struct Stream {
    Mounted* volume = nullptr;
    int fd = -1;
    FIL fil;
    bool writing = false;
    FILE* file = nullptr;
};

std::recursive_mutex g_io;
std::vector<std::unique_ptr<Mounted>> g_mounted;
std::set<Stream*> g_streams;
bool g_tried[8];

std::mutex g_list;
std::vector<Volume> g_published;

std::atomic<bool> g_stop{false};
bool g_thread_started = false;
bool g_started = false;

const DISC_INTERFACE* const kPorts[8] = {&__io_ntfs_usb000, &__io_ntfs_usb001, &__io_ntfs_usb002, &__io_ntfs_usb003,
                                         &__io_ntfs_usb004, &__io_ntfs_usb005, &__io_ntfs_usb006, &__io_ntfs_usb007};

void publish() {
    std::vector<Volume> list;
    for (const auto& m : g_mounted) list.push_back(m->info);
    std::lock_guard<std::mutex> l(g_list);
    g_published = std::move(list);
}

bool split(const std::string& path, std::string& root, std::string& rest) {
    if (path.size() < 4 || path[0] != '/') return false;
    const size_t colon = path.find(':');
    if (colon == std::string::npos || colon > 12) return false;
    root = path.substr(0, colon + 1);
    rest = path.substr(colon + 1);
    return lib::starts_with(root, "/ntfs") || lib::starts_with(root, "/exfat");
}

Mounted* find(const std::string& path, std::string& native) {
    std::string root, rest;
    if (!split(path, root, rest)) return nullptr;
    for (auto& m : g_mounted) {
        if (m->info.root != root) continue;
        native = m->name + ":" + (rest.empty() ? "/" : rest);
        return m.get();
    }
    return nullptr;
}

bool is_root(const std::string& native) {
    const size_t colon = native.find(':');
    return colon != std::string::npos && native.size() <= colon + 2;
}

int64_t fat_time(WORD date, WORD time_) {
    struct tm t = {};
    t.tm_year = (date >> 9) + 80;
    t.tm_mon = ((date >> 5) & 15) - 1;
    t.tm_mday = date & 31;
    t.tm_hour = time_ >> 11;
    t.tm_min = (time_ >> 5) & 63;
    t.tm_sec = (time_ & 31) * 2;
    t.tm_isdst = -1;
    return (int64_t)mktime(&t);
}

void close_native(Stream* s) {
    if (!s->volume) return;
    if (s->volume->kind == Kind::Ntfs) {
        if (s->writing) ps3ntfs_fsync(s->fd);
        ps3ntfs_close(s->fd);
    } else {
        f_close(&s->fil);
    }
    s->volume = nullptr;
}

ssize_t stream_read(void* cookie, char* buf, size_t n) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    Stream* s = (Stream*)cookie;
    if (!s->volume) { errno = EIO; return -1; }
    if (s->volume->kind == Kind::Ntfs) {
        const int r = ps3ntfs_read(s->fd, buf, n);
        if (r < 0) errno = EIO;
        return r < 0 ? -1 : r;
    }
    UINT got = 0;
    if (f_read(&s->fil, buf, (UINT)n, &got) != FR_OK) { errno = EIO; return -1; }
    return (ssize_t)got;
}

ssize_t stream_write(void* cookie, const char* buf, size_t n) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    Stream* s = (Stream*)cookie;
    if (!s->volume) { errno = EIO; return -1; }
    if (s->volume->kind == Kind::Ntfs) {
        const int r = ps3ntfs_write(s->fd, buf, n);
        if (r < 0) errno = EIO;
        return r < 0 ? -1 : r;
    }
    UINT put = 0;
    if (f_write(&s->fil, buf, (UINT)n, &put) != FR_OK) { errno = EIO; return -1; }
    if (put == 0 && n > 0) { errno = ENOSPC; return -1; }
    return (ssize_t)put;
}

#ifdef __LARGE64_FILES
using SeekOffset = _off64_t;
#else
using SeekOffset = off_t;
#endif

int stream_seek(void* cookie, SeekOffset* offset, int whence) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    Stream* s = (Stream*)cookie;
    if (!s->volume) { errno = EIO; return -1; }
    if (s->volume->kind == Kind::Ntfs) {
        const s64 at = ps3ntfs_seek64(s->fd, (s64)*offset, whence);
        if (at < 0) { errno = EINVAL; return -1; }
        *offset = (SeekOffset)at;
        return 0;
    }
    int64_t target = (int64_t)*offset;
    if (whence == SEEK_CUR) target += (int64_t)f_tell(&s->fil);
    else if (whence == SEEK_END) target += (int64_t)f_size(&s->fil);
    if (target < 0 || f_lseek(&s->fil, (FSIZE_t)target) != FR_OK) { errno = EINVAL; return -1; }
    *offset = (SeekOffset)f_tell(&s->fil);
    return 0;
}

uint64_t ntfs_size(const std::string& native, uint64_t reported) {
    const int fd = ps3ntfs_open(native.c_str(), O_RDONLY, 0);
    if (fd < 0) return reported;
    const s64 end = ps3ntfs_seek64(fd, 0, SEEK_END);
    ps3ntfs_close(fd);
    return end < 0 ? reported : (uint64_t)end;
}

int stream_close(void* cookie) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    Stream* s = (Stream*)cookie;
    int result = 0;
    if (s->volume) {
        if (s->volume->kind == Kind::Ntfs) {
            if (s->writing && ps3ntfs_fsync(s->fd) < 0) result = -1;
            if (ps3ntfs_close(s->fd) < 0) result = -1;
        } else if (f_close(&s->fil) != FR_OK) {
            result = -1;
        }
        s->volume = nullptr;
    }
    g_streams.erase(s);
    delete s;
    return result;
}

FILE* open_stream(const std::string& path, bool write, bool append) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m || (write && !m->info.writable)) return nullptr;
    std::unique_ptr<Stream> s(new Stream());
    s->writing = write;
    if (m->kind == Kind::Ntfs) {
        const int flags = write ? (O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC)) : O_RDONLY;
        s->fd = ps3ntfs_open(native.c_str(), flags, 0777);
        if (s->fd < 0) return nullptr;
    } else {
        const BYTE mode = write ? (append ? (FA_WRITE | FA_OPEN_APPEND) : (FA_WRITE | FA_CREATE_ALWAYS)) : FA_READ;
        if (f_open(&s->fil, native.c_str(), mode) != FR_OK) return nullptr;
    }
    s->volume = m;
    cookie_io_functions_t io;
    io.read = write ? nullptr : stream_read;
    io.write = write ? stream_write : nullptr;
    io.seek = stream_seek;
    io.close = stream_close;
    Stream* raw = s.release();
    FILE* f = fopencookie(raw, write ? (append ? "ab" : "wb") : "rb", io);
    if (!f) {
        close_native(raw);
        delete raw;
        return nullptr;
    }
    raw->file = f;
    g_streams.insert(raw);
    if (write) setvbuf(f, nullptr, _IOFBF, 256 * 1024);
    return f;
}

uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }

std::vector<sec_t> gpt_ntfs_partitions(const DISC_INTERFACE* disc, int port, bool& gpt) {
    std::vector<sec_t> found;
    gpt = false;
    const uint32_t ss = ps3_usb_sector_size(port);
    if (ss < 512 || ss > 4096) return found;
    std::unique_ptr<uint8_t[]> header(new uint8_t[ss]), entries(new uint8_t[ss]), boot(new uint8_t[ss]);
    if (!disc->readSectors(1, 1, header.get()) || memcmp(header.get(), "EFI PART", 8) != 0) return found;
    gpt = true;
    const uint64_t table = le64(header.get() + 72);
    const uint32_t count = le32(header.get() + 80), entry_size = le32(header.get() + 84);
    if (entry_size < 128 || entry_size > ss || ss % entry_size || count > 256 || table > 0xFFFFFFFFull) return found;
    const uint32_t per_sector = ss / entry_size;
    for (uint32_t i = 0; i < count; ++i) {
        if (i % per_sector == 0 && !disc->readSectors((sec_t)(table + i / per_sector), 1, entries.get())) break;
        const uint8_t* e = entries.get() + (i % per_sector) * entry_size;
        static const uint8_t kUnused[16] = {0};
        if (memcmp(e, kUnused, 16) == 0) continue;
        const uint64_t first = le64(e + 32);
        if (first == 0 || first > 0xFFFFFFFFull) continue;
        if (disc->readSectors((sec_t)first, 1, boot.get()) && memcmp(boot.get() + 3, "NTFS    ", 8) == 0)
            found.push_back((sec_t)first);
    }
    return found;
}

void probe(int port) {
    const uint32_t sector = ps3_usb_sector_size(port);
    if (sector < 512 || sector > 4096 || (sector & (sector - 1))) {
        LOG("usb: USB %d reports %u-byte sectors: not read", port, (unsigned)sector);
        return;
    }
    const DISC_INTERFACE* disc = kPorts[port];
    if (!disc->startup() || !disc->isInserted()) return;
    bool gpt = false;
    std::vector<sec_t> starts = gpt_ntfs_partitions(disc, port, gpt);
    if (!gpt) {
        sec_t* partitions = nullptr;
        const int n = ntfsFindPartitions(disc, &partitions);
        for (int i = 0; i < n && partitions; ++i) starts.push_back(partitions[i]);
        free(partitions);
    }
    int mounted = 0;
    for (sec_t start : starts) {
        if (mounted >= 26) break;
        const std::string name = "ntfs" + std::to_string(port) + (char)('a' + mounted);
        bool writable = true;
        bool ok = ntfsMount(name.c_str(), disc, start, CACHE_DEFAULT_PAGE_COUNT, CACHE_DEFAULT_PAGE_SIZE,
                            NTFS_DEFAULT | NTFS_RECOVER);
        if (!ok) {
            writable = false;
            ok = ntfsMount(name.c_str(), disc, start, CACHE_DEFAULT_PAGE_COUNT, CACHE_DEFAULT_PAGE_SIZE,
                           NTFS_READ_ONLY | NTFS_IGNORE_HIBERFILE);
        }
        if (!ok) continue;
        std::unique_ptr<Mounted> m(new Mounted());
        m->kind = Kind::Ntfs;
        m->name = name;
        m->info.root = "/" + name + ":";
        m->info.port = port;
        m->info.kind = "NTFS";
        const char* label = ntfsGetVolumeName(name.c_str());
        m->info.label = label ? label : "";
        m->info.writable = writable;
        LOG("usb: %s mounted (USB %d, NTFS%s, \"%s\")", m->info.root.c_str(), port, writable ? "" : ", read-only",
            m->info.label.c_str());
        g_mounted.push_back(std::move(m));
        ++mounted;
    }
    if (mounted) return;

    std::unique_ptr<FATFS> fs(new FATFS());
    const std::string drive = std::to_string(port) + ":";
    const FRESULT r = f_mount(fs.get(), drive.c_str(), 1);
    if (r == FR_OK && fs->fs_type == FS_EXFAT) {
        std::unique_ptr<Mounted> m(new Mounted());
        m->kind = Kind::Exfat;
        m->name = std::to_string(port);
        m->fat = std::move(fs);
        m->info.root = "/exfat" + std::to_string(port) + ":";
        m->info.port = port;
        m->info.kind = "exFAT";
        char label[64] = {0};
        if (f_getlabel(drive.c_str(), label, nullptr) == FR_OK) m->info.label = label;
        m->info.writable = !ps3_usb_read_only(port);
        LOG("usb: %s mounted (USB %d, exFAT%s, \"%s\")", m->info.root.c_str(), port,
            m->info.writable ? "" : ", read-only: larger than 2 TB", m->info.label.c_str());
        g_mounted.push_back(std::move(m));
        return;
    }
    f_mount(nullptr, drive.c_str(), 0);
    ps3_fatfs_disk_forget((BYTE)port);
    PS3_NTFS_Shutdown(port);
    LOG("usb: USB %d is not NTFS or exFAT (FatFs %d)", port, (int)r);
}

void unmount(Mounted* m, bool pulled) {
    for (Stream* s : g_streams)
        if (s->volume == m) close_native(s);
    if (m->kind == Kind::Ntfs) {
        ntfsUnmount(m->name.c_str(), pulled);
    } else {
        f_mount(nullptr, (m->name + ":").c_str(), 0);
        ps3_fatfs_disk_forget((BYTE)m->info.port);
    }
    LOG("usb: %s %s", m->info.root.c_str(), pulled ? "was pulled out" : "unmounted");
}

void unmount_port(int port, bool pulled) {
    bool any = false;
    for (auto it = g_mounted.begin(); it != g_mounted.end();) {
        if ((*it)->info.port == port) {
            unmount(it->get(), pulled);
            it = g_mounted.erase(it);
            any = true;
        } else {
            ++it;
        }
    }
    if (any) PS3_NTFS_Shutdown(port);
}

std::atomic<int> g_poll_port{-1};
std::atomic<uint64_t> g_poll_since{0};
std::atomic<bool> g_thread_done{false};

void poll() {
    for (int port = 0; port < 8; ++port) {
        g_poll_port = port;
        char native_path[16];
        snprintf(native_path, sizeof native_path, "/dev_usb%03d", port);
        uint64_t started = pal::clock().now_ms();
        const bool native = lib::dir_exists(native_path);
        if (const uint64_t took = pal::clock().now_ms() - started; took >= 100)
            LOG("usb: looking for %s took %llu ms", native_path, (unsigned long long)took);
        std::lock_guard<std::recursive_mutex> l(g_io);
        const bool ours = std::any_of(g_mounted.begin(), g_mounted.end(),
                                      [port](const std::unique_ptr<Mounted>& m) { return m->info.port == port; });
        started = pal::clock().now_ms();
        const bool inserted = !native && PS3_NTFS_IsInserted(port);
        if (const uint64_t took = pal::clock().now_ms() - started; took >= 100)
            LOG("usb: asking the system about USB %d took %llu ms", port, (unsigned long long)took);
        if (ours && !inserted) unmount_port(port, true);
        else if (!ours && inserted && !g_tried[port]) {
            g_tried[port] = true;
            probe(port);
        }
        if (!inserted) g_tried[port] = false;
    }
    std::lock_guard<std::recursive_mutex> l(g_io);
    publish();
}

}

void start() {
    if (g_started) return;
    g_started = true;
    if (g_thread_done) {  // started again after shutdown(), whose port check has ended
        g_stop = false;
        g_thread_done = false;
    }
    poll();
    g_thread_started = lib::start_thread([] {
        pal::threads().set_background_priority();
        struct Done {
            ~Done() { g_thread_done = true; }
        } done;
        while (!g_stop) {
            for (int i = 0; i < 12 && !g_stop; ++i) pal::clock().sleep_ms(250);
            if (g_stop) break;
            g_poll_since = pal::clock().now_ms();
            poll();
            g_poll_since = 0;
        }
    });
}

void shutdown() {
    if (!g_started) return;
    g_stop = true;
    for (int waited = 0; !g_thread_done && waited < 300; waited += 10) pal::clock().sleep_ms(10);
    if (!g_thread_done) {
        const uint64_t since = g_poll_since;
        LOG("usb: the port check is still running (USB %d, for %llu ms): not waited for", g_poll_port.load(),
            since ? (unsigned long long)(pal::clock().now_ms() - since) : 0ull);
    }
    g_thread_started = false;
    LOG("usb: %d drive(s) to unmount", (int)g_mounted.size());
    bool locked = false;
    for (int waited = 0; !(locked = g_io.try_lock()) && waited < 1000; waited += 10) pal::clock().sleep_ms(10);
    if (!locked) {
        LOG("usb: the drives are busy; not unmounted");
        return;
    }
    for (int port = 0; port < 8; ++port) unmount_port(port, false);
    publish();
    g_io.unlock();
    g_started = false;
}

std::vector<Volume> volumes() {
    std::lock_guard<std::mutex> l(g_list);
    return g_published;
}

bool handles(const std::string& path) {
    std::string root, rest;
    if (!split(path, root, rest)) return false;
    const size_t prefix = lib::starts_with(root, "/ntfs") ? 5 : 6;
    return root.size() > prefix + 1 && root[prefix] >= '0' && root[prefix] <= '7';
}

std::string describe(const std::string& path) {
    std::string root, rest;
    if (!split(path, root, rest)) return "";
    for (const auto& v : volumes())
        if (v.root == root) return "USB drive " + std::to_string(v.port) + " (" + v.kind + (v.writable ? "" : ", read-only") + ")";
    return "";
}

bool list(const std::string& dir, std::vector<DirEntry>& out) {
    out.clear();
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(dir, native);
    if (!m) return false;
    if (m->kind == Kind::Ntfs) {
        DIR_ITER* d = ps3ntfs_diropen(native.c_str());
        if (!d) return false;
        std::unique_ptr<char[]> name(new char[2048]);
        struct stat st;
        while (ps3ntfs_dirnext(d, name.get(), &st) == 0) {
            DirEntry e;
            e.name = name.get();
            if (e.name == "." || e.name == "..") continue;
            e.is_dir = S_ISDIR(st.st_mode);
            e.size = e.is_dir ? 0 : (uint64_t)st.st_size;
            e.modified = (int64_t)st.st_mtime;
            e.inode = (uint64_t)st.st_ino;
            out.push_back(std::move(e));
        }
        ps3ntfs_dirclose(d);
        for (DirEntry& e : out)
            if (!e.is_dir) e.size = ntfs_size(native + (native.empty() || native.back() == '/' ? "" : "/") + e.name, e.size);
        return true;
    }
    DIR d;
    if (f_opendir(&d, native.c_str()) != FR_OK) return false;
    FILINFO info;
    while (f_readdir(&d, &info) == FR_OK && info.fname[0]) {
        DirEntry e;
        e.name = info.fname;
        e.is_dir = (info.fattrib & AM_DIR) != 0;
        e.size = e.is_dir ? 0 : (uint64_t)info.fsize;
        e.modified = fat_time(info.fdate, info.ftime);
        out.push_back(std::move(e));
    }
    f_closedir(&d);
    return true;
}

bool is_dir(const std::string& path) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m) return false;
    if (is_root(native)) return true;
    if (m->kind == Kind::Ntfs) {
        struct stat st;
        return ps3ntfs_stat(native.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    }
    FILINFO info;
    return f_stat(native.c_str(), &info) == FR_OK && (info.fattrib & AM_DIR);
}

uint64_t size(const std::string& path, bool* found) {
    if (found) *found = false;
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m || is_root(native)) return 0;
    if (m->kind == Kind::Ntfs) {
        struct stat st;
        if (ps3ntfs_stat(native.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return 0;
        if (found) *found = true;
        return ntfs_size(native, (uint64_t)st.st_size);
    }
    FILINFO info;
    if (f_stat(native.c_str(), &info) != FR_OK || (info.fattrib & AM_DIR)) return 0;
    if (found) *found = true;
    return (uint64_t)info.fsize;
}

bool read_all(const std::string& path, std::string& out, uint64_t max_bytes) {
    out.clear();
    FILE* f = open_read(path);
    if (!f) return false;
    constexpr size_t kChunk = 64 * 1024;
    std::unique_ptr<char[]> buffer(new char[kChunk]);
    size_t n;
    bool ok = true;
    while ((n = fread(buffer.get(), 1, kChunk, f)) > 0) {
        out.append(buffer.get(), n);
        if (out.size() > max_bytes) { ok = false; break; }
    }
    ok = ok && !ferror(f);
    fclose(f);
    if (!ok) out.clear();
    return ok;
}

bool write_all(const std::string& path, const std::string& data) {
    FILE* f = open_write(path, false);
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fclose(f) == 0 && ok;
    return ok;
}

bool make_dir(const std::string& path) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m || !m->info.writable) return false;
    if (is_root(native)) return true;
    if (m->kind == Kind::Ntfs) return ps3ntfs_mkdir(native.c_str(), 0777) == 0;
    const FRESULT r = f_mkdir(native.c_str());
    return r == FR_OK || r == FR_EXIST;
}

bool remove_file(const std::string& path) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m || !m->info.writable || is_root(native)) return false;
    if (m->kind == Kind::Ntfs) return ps3ntfs_unlink(native.c_str()) == 0;
    return f_unlink(native.c_str()) == FR_OK;
}

bool remove_dir(const std::string& path) { return remove_file(path); }

bool rename(const std::string& from, const std::string& to) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native_from, native_to;
    Mounted* a = find(from, native_from);
    Mounted* b = find(to, native_to);
    if (!a || a != b || !a->info.writable) return false;
    bool exists = false;
    size(to, &exists);
    if (exists && !remove_file(to)) return false;
    if (a->kind == Kind::Ntfs) return ps3ntfs_rename(native_from.c_str(), native_to.c_str()) == 0;
    return f_rename(native_from.c_str(), native_to.c_str()) == FR_OK;
}

FILE* open_read(const std::string& path) { return open_stream(path, false, false); }
FILE* open_write(const std::string& path, bool append) { return open_stream(path, true, append); }

bool seek(FILE* file, uint64_t at, bool& handled) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    handled = false;
    Stream* s = nullptr;
    for (Stream* candidate : g_streams)
        if (candidate->file == file) { s = candidate; break; }
    if (!s) return false;
    handled = true;
    if (s->writing && fflush(file) != 0) return false;
    fpurge(file);
    file->_flags &= ~(__SOFF | __SEOF);
    SeekOffset offset = (SeekOffset)at;
    return stream_seek(s, &offset, SEEK_SET) == 0 && (uint64_t)offset == at;
}

bool free_space(const std::string& path, uint64_t& bytes) {
    std::lock_guard<std::recursive_mutex> l(g_io);
    std::string native;
    Mounted* m = find(path, native);
    if (!m) return false;
    if (m->kind == Kind::Ntfs) {
        struct statvfs s;
        if (ps3ntfs_statvfs((m->name + ":/").c_str(), &s) != 0) return false;
        bytes = (uint64_t)s.f_bavail * s.f_frsize;
        return true;
    }
    DWORD clusters = 0;
    FATFS* fs = nullptr;
    if (f_getfree((m->name + ":").c_str(), &clusters, &fs) != FR_OK || !fs) return false;
    bytes = (uint64_t)clusters * fs->csize * fs->ssize;
    return true;
}

}
