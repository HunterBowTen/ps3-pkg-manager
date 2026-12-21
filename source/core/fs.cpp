#include "core/fs.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <limits>
#include <memory>
#include <mutex>
#include <new>

#include "core/text.h"
#include "core/usb_ext.h"

#if !defined(LIB_HOST) && defined(d_fileno)
#undef d_fileno
#endif

namespace lib {

namespace {
FsPolicy g_fs;
}
void fs_configure(const FsPolicy& policy) { g_fs = policy; }

namespace {
thread_local uint64_t t_fs_calls = 0;
thread_local bool t_ui_thread = false;
inline void fs_call(const std::string& path) {
    ++t_fs_calls;
    if (g_fs.on_call) g_fs.on_call(path, t_ui_thread);
}
}

uint64_t fs_calls_take() {
    t_ui_thread = true;
    const uint64_t n = t_fs_calls;
    t_fs_calls = 0;
    return n;
}

FILE* open_file(const std::string& path, const char* mode) {
    fs_call(path);
    if (usb_ext::handles(path))
        return mode[0] == 'w' || mode[0] == 'a' ? usb_ext::open_write(path, mode[0] == 'a') : usb_ext::open_read(path);
    return fopen(path.c_str(), mode);
}

bool seek_file(FILE* file, uint64_t at) {
    if (!file) return false;
    if (g_fs.seek) return g_fs.seek(file, at);
    if (at > (uint64_t)std::numeric_limits<off_t>::max()) return false;
    return fseeko(file, (off_t)at, SEEK_SET) == 0;
}

bool file_position(FILE* file, uint64_t& at) {
    at = 0;
    if (!file) return false;
    if (g_fs.tell) return g_fs.tell(file, at);
    const off_t here = ftello(file);
    if (here < 0) return false;
    at = (uint64_t)here;
    return true;
}

bool resize_file(const std::string& path, uint64_t size) {
    fs_call(path);
    if (usb_ext::handles(path)) return false;
    if (g_fs.resize) return g_fs.resize(path, size);
    if (size > (uint64_t)std::numeric_limits<off_t>::max()) return false;
    return truncate(path.c_str(), (off_t)size) == 0;
}

#ifdef _WIN32
static int flush_to_disk(int fd) { return _commit(fd); }
static int make_dir(const char* path) { return _mkdir(path); }
#else
static int flush_to_disk(int fd) { return fsync(fd); }
static int make_dir(const char* path) { return mkdir(path, 0777); }
#endif

static bool replace_file(const char* from, const char* to) {
#ifdef _WIN32
    // Windows' rename() never replaces an existing file; MoveFileEx does, in one step. The app's manifest makes
    // the ANSI code page UTF-8, so the -A call takes the UTF-8 paths as they are.
    if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
#endif
    if (rename(from, to) == 0) return true;
    if (!g_fs.rename_replaces && unlink(to) == 0 && rename(from, to) == 0) return true;
    return false;
}

bool rename_file(const std::string& from, const std::string& to) {
    fs_call(from);
    if (usb_ext::handles(from)) return usb_ext::rename(from, to);
    return replace_file(from.c_str(), to.c_str());
}

bool read_file(const std::string& path, std::string& out, uint64_t max_bytes) {
    out.clear();
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::read_all(path, out, max_bytes);
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const long length = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    if (length > 0 && (uint64_t)length <= max_bytes) out.reserve((size_t)length);
    constexpr size_t capacity = 64 * 1024;
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[capacity]);
    if (!buffer) { fclose(f); return false; }
    size_t n;
    while ((n = fread(buffer.get(), 1, capacity, f)) > 0) {
        out.append(buffer.get(), n);
        if (out.size() > max_bytes) {
            fclose(f);
            out.clear();
            return false;
        }
    }
    const bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool write_file_atomic(const std::string& path, const std::string& data) {
    fs_call(path);
    const std::string temp = path + ".tmp";
    if (usb_ext::handles(path)) return usb_ext::write_all(temp, data) && usb_ext::rename(temp, path);
    FILE* f = fopen(temp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fflush(f) == 0 && ok;
    if (g_fs.fsync_reliable) ok = flush_to_disk(fileno(f)) == 0 && ok;
    else flush_to_disk(fileno(f));
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        unlink(temp.c_str());
        return false;
    }
    if (replace_file(temp.c_str(), path.c_str())) return true;
    unlink(temp.c_str());
    return false;
}

bool dir_exists(const std::string& path) {
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::is_dir(path);
    if (g_fs.stat_reliable) {
        struct stat st;
        return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    }
    DIR* dir = opendir(path.c_str());
    if (!dir) return false;
    closedir(dir);
    return true;
}

bool file_exists(const std::string& path) {
    fs_call(path);
    if (usb_ext::handles(path)) {
        bool found = false;
        usb_ext::size(path, &found);
        return found;
    }
    if (g_fs.stat_reliable) {
        struct stat st;
        return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    }
    if (dir_exists(path)) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

uint64_t file_size(const std::string& path) {
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::size(path);
    if (g_fs.stat_reliable) {
        struct stat st;
        return stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
    }
    if (g_fs.file_size) {
        uint64_t bytes = 0;
        if (g_fs.file_size(path, bytes)) return bytes;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    const bool ok = fseeko(f, 0, SEEK_END) == 0;
    const off_t size = ok ? ftello(f) : 0;
    fclose(f);
    return size > 0 ? (uint64_t)size : 0;
}

bool make_dirs(const std::string& path) {
    if (path.empty() || dir_exists(path)) return true;
    const std::string parent = parent_dir(path);
    if (!parent.empty() && parent != path && !make_dirs(parent)) return false;
    if (usb_ext::handles(path)) return usb_ext::make_dir(path) || usb_ext::is_dir(path);
    return make_dir(path.c_str()) == 0 || errno == EEXIST;
}

bool remove_file(const std::string& path) {
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::remove_file(path);
    return unlink(path.c_str()) == 0;
}

bool remove_dir(const std::string& path) {
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::remove_dir(path);
    return rmdir(path.c_str()) == 0;
}

bool remove_tree(const std::string& path) {
    std::vector<DirEntry> entries;
    if (list_dir(path, entries, false)) {
        for (const auto& e : entries) {
            if (e.name == "." || e.name == "..") continue;
            const std::string child = join_path(path, e.name);
            if (e.is_dir) remove_tree(child);
            else remove_file(child);
        }
    }
    remove_dir(path);
    return !dir_exists(path);
}

bool list_dir(const std::string& path, std::vector<DirEntry>& out, bool sizes) {
    out.clear();
    fs_call(path);
    if (usb_ext::handles(path)) return usb_ext::list(path, out);
    DIR* dir = opendir(path.c_str());
    if (!dir) return false;
    while (dirent* e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        DirEntry entry;
        entry.name = name;
        const std::string full = join_path(path, name);
#ifdef _WIN32
        const bool listed_dir = dir_exists(full), type_known = true;
#else
        entry.inode = (uint64_t)e->d_fileno;
        const bool listed_dir = e->d_type == DT_DIR, type_known = e->d_type != DT_UNKNOWN;
#endif
        struct stat st;
        if (g_fs.stat_reliable) {
            if (stat(full.c_str(), &st) == 0) {
                entry.is_dir = S_ISDIR(st.st_mode);
                entry.size = (uint64_t)st.st_size;
                entry.modified = (int64_t)st.st_mtime;
            } else {
                entry.is_dir = listed_dir;
            }
        } else {
            entry.is_dir = listed_dir || (!type_known && dir_exists(full));
            if (!entry.is_dir && sizes) entry.size = file_size(full);
        }
        out.push_back(std::move(entry));
    }
    closedir(dir);
    return true;
}

std::string join_path(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return a.back() == '/' ? a + b : a + "/" + b;
}

std::string file_name(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string parent_dir(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return std::string();
    return slash == 0 ? "/" : path.substr(0, slash);
}

std::string safe_file_name(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|' || (unsigned char)c < 32)
            out += '_';
        else
            out += c;
    }
    out = trim(out);
    while (!out.empty() && out.back() == '.') out.pop_back();
    if (out.size() > 120) out.resize(utf8_prefix(out, 100));
    return out.empty() ? "untitled" : out;
}

bool free_space(const std::string& path, uint64_t& bytes) {
    fs_call(path);
    bytes = 0;
    if (usb_ext::handles(path)) return usb_ext::free_space(path, bytes);
    return g_fs.free_space && g_fs.free_space(path, bytes);
}

}
