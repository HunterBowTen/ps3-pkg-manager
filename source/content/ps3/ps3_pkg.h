#pragma once
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace store::ps3pkg {

struct Entry {
    std::string name;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint32_t flags = 0;
    bool folder() const { return (flags & 0xFF) == 0x04 || (flags & 0xFF) == 0x12; }
    bool psp_key() const { return (flags & 0x10000000) != 0; }
};

struct Info {
    std::string content_id;
    std::string install_dir;
    bool debug = false;
    uint16_t platform = 0;
    uint32_t content_type = 0;
    uint64_t data_offset = 0, data_size = 0;
    uint8_t iv[16] = {};
    uint8_t digest[16] = {};
    std::vector<Entry> entries;
    size_t outside_entries = 0;
    bool files_known = true;

};

using Reader = std::function<bool(uint64_t offset, size_t size, uint8_t* out)>;

bool read_info(const std::string& path, Info& info, std::string& problem);
bool read_info(const Reader& read, uint64_t package_size, Info& info, std::string& problem);

bool read_entry(const std::string& path, const Info& info, const std::string& name, std::string& out,
                uint64_t max_bytes = 1 << 20);
bool read_entry_part(const Reader& read, const Info& info, const Entry& entry, uint64_t offset, uint64_t length,
                     std::string& out);

bool read_sfo(const std::string& path, std::string& out);

void aes128_encrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
void aes128_decrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
void sha1(const uint8_t* data, size_t size, uint8_t out[20]);
void crypt(const Info& info, bool psp_key, uint64_t offset, uint8_t* data, size_t size);

}
