#pragma once
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

#include "core/fs.h"

namespace lib::usb_ext {

struct Volume {
    std::string root;
    int port = 0;
    std::string kind;
    std::string label;
    bool writable = false;
};

void start();
void shutdown();
std::vector<Volume> volumes();
bool handles(const std::string& path);
std::string describe(const std::string& path);

bool list(const std::string& dir, std::vector<DirEntry>& out);
bool is_dir(const std::string& path);
uint64_t size(const std::string& path, bool* found = nullptr);
bool read_all(const std::string& path, std::string& out, uint64_t max_bytes);
bool write_all(const std::string& path, const std::string& data);
bool make_dir(const std::string& path);
bool remove_file(const std::string& path);
bool remove_dir(const std::string& path);
bool rename(const std::string& from, const std::string& to);
FILE* open_read(const std::string& path);
FILE* open_write(const std::string& path, bool append = false);
bool seek(FILE* file, uint64_t at, bool& handled);
bool free_space(const std::string& path, uint64_t& bytes);

}
