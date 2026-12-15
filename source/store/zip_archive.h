#pragma once
#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "store/catalog.h"
#include "store/disc_image.h"

namespace store::zip {

constexpr uint64_t kTailBytes = 64 * 1024;

struct Entry {
    std::string name;
    uint16_t method = 0, flags = 0;
    uint32_t crc = 0;
    uint64_t packed = 0, size = 0, header = 0;
};

struct Directory {
    std::vector<Entry> entries;
};

enum class Read { Done, NeedMore, Bad };
Read read_directory(const std::string& tail, uint64_t total, Directory& out, uint64_t& need_from, std::string& problem);

struct Choice {
    const Entry* image = nullptr;
    const Entry* key = nullptr;
};
Choice choose_image(const Directory& dir, Category c, std::string& problem);
uint64_t unpacked_size(const Choice& choice);

using Sink = std::function<bool(const uint8_t* data, size_t size)>;
using Progress = std::function<bool(uint64_t done)>;
bool unpack(const ImageReader& read, const Entry& entry, const Sink& sink, const Progress& progress, std::string& problem);

}
