#pragma once
#include <stdint.h>
#include <stdio.h>

#include <functional>
#include <string>
#include <vector>

namespace lib {

struct DirEntry {
    std::string name;
    bool is_dir = false;
    uint64_t size = 0;
    int64_t modified = 0;
    uint64_t inode = 0;
};

bool read_file(const std::string& path, std::string& out, uint64_t max_bytes = 512ull * 1024 * 1024);
bool write_file_atomic(const std::string& path, const std::string& data);
bool file_exists(const std::string& path);
bool dir_exists(const std::string& path);
uint64_t file_size(const std::string& path);
bool make_dirs(const std::string& path);
bool remove_file(const std::string& path);
bool remove_dir(const std::string& path);
bool remove_tree(const std::string& path);
bool rename_file(const std::string& from, const std::string& to);
FILE* open_file(const std::string& path, const char* mode = "rb");
bool seek_file(FILE* file, uint64_t at);
bool file_position(FILE* file, uint64_t& at);
bool resize_file(const std::string& path, uint64_t size);
bool list_dir(const std::string& path, std::vector<DirEntry>& out, bool sizes = true);
std::string join_path(const std::string& a, const std::string& b);
std::string file_name(const std::string& path);
std::string parent_dir(const std::string& path);
std::string safe_file_name(const std::string& name);
bool free_space(const std::string& path, uint64_t& bytes);
uint64_t fs_calls_take();

struct FsPolicy {
    bool rename_replaces = true;
    bool fsync_reliable = true;
    bool stat_reliable = true;
    std::function<bool(const std::string& path, uint64_t& bytes)> file_size;
    std::function<bool(const std::string& path, uint64_t& bytes)> free_space;
    std::function<bool(FILE* file, uint64_t at)> seek;
    std::function<bool(FILE* file, uint64_t& at)> tell;
    std::function<bool(const std::string& path, uint64_t size)> resize;
    void (*on_call)(const std::string& path, bool ui_thread) = nullptr;
};
void fs_configure(const FsPolicy& policy);

}
