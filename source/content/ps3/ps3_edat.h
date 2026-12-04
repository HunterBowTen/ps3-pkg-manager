#pragma once
#include <stdint.h>

#include <array>
#include <functional>
#include <string>

namespace store::ps3edat {

using Key = std::array<uint8_t, 16>;

enum License : uint32_t { kLocal = 2, kFree = 3 };

struct Header {
    uint32_t version = 0;
    uint32_t license = 0;
    uint32_t type = 0;
    std::string content_id;
    uint32_t flags = 0;
    uint32_t block_size = 0;
    uint64_t file_size = 0;
    bool sdat() const { return (flags & 0x01000000) != 0; }
    bool compressed() const { return (flags & 0x01) != 0; }
};

bool read_header(const std::string& file, Header& header, std::string& problem);

using Reader = std::function<bool(uint64_t offset, size_t size, uint8_t* out)>;

struct Opened {
    Header header;
    uint64_t blocks = 0;
    bool open(const Reader& read, uint64_t edat_size, const std::string& file_name, const Key* licence_key,
              std::string& problem);
    bool read_block(uint64_t index, std::string& out, std::string& problem) const;
    bool read_range(uint64_t offset, uint64_t length, std::string& out, std::string& problem) const;

private:
    Reader read;
    uint64_t edat_size = 0;
    bool licensed = false;
    uint8_t iv[16] = {}, header_hash[16] = {}, crypt_key[16] = {};
};

void aes_cmac(const uint8_t key[16], const uint8_t* data, size_t size, uint8_t out[16]);
void hmac_sha1(const uint8_t* key, size_t key_size, const uint8_t* data, size_t size, uint8_t out[20]);

}
