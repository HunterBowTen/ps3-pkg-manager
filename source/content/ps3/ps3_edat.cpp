#include "content/ps3/ps3_edat.h"

#include <string.h>

#include <algorithm>

#include "content/ps3/ps3_keys.h"
#include "content/ps3/ps3_pkg.h"

namespace store::ps3edat {

namespace {

const uint8_t* key(ps3keys::Id id) { return ps3keys::get(id); }

constexpr uint32_t kPlainData = 0x02;
constexpr uint32_t kEncryptedKeys = 0x04;
constexpr uint32_t kHashTwice = 0x10;
constexpr uint32_t kInterleaved = 0x20;
constexpr uint32_t kDebug = 0x80000000;

constexpr size_t kDataStart = 0x100;

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint64_t be64(const uint8_t* p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }

void xor16(uint8_t* out, const uint8_t* a, const uint8_t* b) {
    for (int i = 0; i < 16; ++i) out[i] = a[i] ^ b[i];
}

void double_block(uint8_t b[16]) {
    const uint8_t carry = b[0] >> 7;
    for (int i = 0; i < 15; ++i) b[i] = (uint8_t)(b[i] << 1 | b[i + 1] >> 7);
    b[15] = (uint8_t)(b[15] << 1);
    if (carry) b[15] ^= 0x87;
}

void cbc_decrypt(const uint8_t key[16], const uint8_t iv_in[16], uint8_t* data, size_t size) {
    uint8_t iv[16], next[16], plain[16];
    memcpy(iv, iv_in, 16);
    for (size_t at = 0; at + 16 <= size; at += 16) {
        memcpy(next, data + at, 16);
        ps3pkg::aes128_decrypt_block(key, data + at, plain);
        xor16(data + at, plain, iv);
        memcpy(iv, next, 16);
    }
}

bool same(const uint8_t* a, const uint8_t* b, size_t size) { return memcmp(a, b, size) == 0; }

}

void aes_cmac(const uint8_t key[16], const uint8_t* data, size_t size, uint8_t out[16]) {
    uint8_t k1[16] = {0}, k2[16];
    ps3pkg::aes128_encrypt_block(key, k1, k1);
    double_block(k1);
    memcpy(k2, k1, 16);
    double_block(k2);
    const size_t blocks = size == 0 ? 1 : (size + 15) / 16;
    const bool whole = size != 0 && size % 16 == 0;
    uint8_t x[16] = {0}, block[16];
    for (size_t i = 0; i < blocks; ++i) {
        const size_t at = i * 16;
        if (i + 1 < blocks) {
            memcpy(block, data + at, 16);
        } else {
            memset(block, 0, 16);
            const size_t left = size - at;
            memcpy(block, data + at, left);
            if (whole) {
                xor16(block, block, k1);
            } else {
                block[left] = 0x80;
                xor16(block, block, k2);
            }
        }
        xor16(x, x, block);
        ps3pkg::aes128_encrypt_block(key, x, x);
    }
    memcpy(out, x, 16);
}

void hmac_sha1(const uint8_t* key, size_t key_size, const uint8_t* data, size_t size, uint8_t out[20]) {
    uint8_t k[64] = {0};
    if (key_size > 64) ps3pkg::sha1(key, key_size, k);
    else memcpy(k, key, key_size);
    std::string inner(64 + size, '\0');
    for (int i = 0; i < 64; ++i) inner[i] = (char)(k[i] ^ 0x36);
    if (size) memcpy(&inner[64], data, size);
    uint8_t inner_hash[20];
    ps3pkg::sha1((const uint8_t*)inner.data(), inner.size(), inner_hash);
    uint8_t outer[64 + 20];
    for (int i = 0; i < 64; ++i) outer[i] = k[i] ^ 0x5c;
    memcpy(outer + 64, inner_hash, 20);
    ps3pkg::sha1(outer, sizeof outer, out);
}

bool read_header(const std::string& file, Header& h, std::string& problem) {
    if (file.size() < kDataStart || memcmp(file.data(), "NPD\0", 4) != 0) {
        problem = "not an NPDRM data file";
        return false;
    }
    const uint8_t* p = (const uint8_t*)file.data();
    h.version = be32(p + 4);
    h.license = be32(p + 8);
    h.type = be32(p + 12);
    h.content_id.assign((const char*)p + 16, strnlen((const char*)p + 16, 0x30));
    h.flags = be32(p + 0x80);
    h.block_size = be32(p + 0x84);
    h.file_size = be64(p + 0x88);
    if (h.version < 1 || h.version > 4) {
        problem = "unknown NPDRM version " + std::to_string(h.version);
        return false;
    }
    if (h.block_size == 0 || h.block_size > (1u << 20) || h.block_size % 16) {
        problem = "unusable block size";
        return false;
    }
    return true;
}

bool Opened::open(const Reader& read_file, uint64_t size, const std::string& file_name, const Key* licence_key,
                  std::string& problem) {
    read = read_file;
    edat_size = size;
    std::string head(kDataStart, '\0');
    if (size < kDataStart || !read(0, kDataStart, (uint8_t*)&head[0])) {
        problem = "the file is cut short";
        return false;
    }
    if (!read_header(head, header, problem)) return false;
    if (!ps3keys::npdrm_files()) {
        problem = "it needs the keys file";
        return false;
    }
    const uint8_t* p = (const uint8_t*)head.data();
    memcpy(iv, p + 0x40, 16);
    memcpy(header_hash, p + 0x60, 16);

    {
        std::string signed_name((const char*)p + 16, 0x30);
        signed_name += file_name;
        uint8_t mac[16];
        aes_cmac(key(ps3keys::Id::EdatOmacTitle), (const uint8_t*)signed_name.data(), signed_name.size(), mac);
        if (!same(mac, p + 0x50, 16)) {
            problem = "the file name does not match the file";
            return false;
        }
    }

    licensed = false;
    if (header.sdat()) {
        xor16(crypt_key, key(ps3keys::Id::EdatSdatKey), header_hash);
    } else if (header.license == kFree) {
        memcpy(crypt_key, key(ps3keys::Id::EdatFreeLicence), 16);
        uint8_t omac_key[16], mac[16];
        xor16(omac_key, crypt_key, key(ps3keys::Id::EdatOmacHeader));
        aes_cmac(omac_key, p, 0x60, mac);
        if (!same(mac, header_hash, 16)) {
            problem = "it needs its game's key";
            return false;
        }
    } else if (licence_key) {
        memcpy(crypt_key, licence_key->data(), 16);
        licensed = true;
    } else {
        problem = "it needs a licence (RAP), and none was supplied";
        return false;
    }
    if (header.compressed()) {
        problem = "compressed NPDRM files are not supported";
        return false;
    }
    blocks = (header.file_size + header.block_size - 1) / header.block_size;
    return true;
}

bool Opened::read_block(uint64_t i, std::string& out, std::string& problem) const {
    const Header& h = header;
    const bool interleaved = (h.flags & kInterleaved) != 0;
    const uint32_t meta_size = interleaved ? 0x20 : 0x10;
    const bool hash_twice = (h.flags & kHashTwice) != 0;
    const size_t hash_len = hash_twice && interleaved ? 20 : 16;
    const int key_set = h.version == 4 ? 1 : 0;

    const uint64_t length = i + 1 == blocks && h.file_size % h.block_size ? h.file_size % h.block_size : h.block_size;
    const uint64_t padded = (length + 15) & ~(uint64_t)15;
    uint64_t meta_at, data_at;
    if (interleaved) {
        meta_at = kDataStart + i * (meta_size + h.block_size);
        data_at = meta_at + meta_size;
    } else {
        meta_at = kDataStart + i * meta_size;
        data_at = kDataStart + blocks * meta_size + i * h.block_size;
    }
    uint8_t meta[0x20];
    std::string block((size_t)padded, '\0');
    uint8_t* data = (uint8_t*)&block[0];
    if (i >= blocks || data_at + padded > edat_size || !read(meta_at, meta_size, meta) ||
        !read(data_at, (size_t)padded, data)) {
        problem = "the file is cut short";
        return false;
    }
    if (!(h.flags & kDebug)) {
        uint8_t expected[20] = {0};
        if (interleaved) {
            for (int j = 0; j < 16; ++j) expected[j] = meta[j] ^ meta[j + 16];
            memcpy(expected + 16, meta + 16, 4);
        } else {
            memcpy(expected, meta, 16);
        }
        uint8_t block_key[16] = {0}, data_key[16], hash_key[16];
        if (h.version > 1) memcpy(block_key, header_hash, 12);
        block_key[12] = (uint8_t)(i >> 24);
        block_key[13] = (uint8_t)(i >> 16);
        block_key[14] = (uint8_t)(i >> 8);
        block_key[15] = (uint8_t)i;
        ps3pkg::aes128_encrypt_block(crypt_key, block_key, data_key);
        if (hash_twice) ps3pkg::aes128_encrypt_block(crypt_key, data_key, hash_key);
        else memcpy(hash_key, data_key, 16);
        if (h.flags & kEncryptedKeys) {
            const uint8_t* data_set = key(key_set ? ps3keys::Id::EdatDataKey1 : ps3keys::Id::EdatDataKey0);
            ps3pkg::aes128_decrypt_block(data_set, data_key, data_key);
            ps3pkg::aes128_decrypt_block(data_set, hash_key, hash_key);
        }
        uint8_t mac[20];
        if (hash_twice) hmac_sha1(hash_key, 16, data, (size_t)padded, mac);
        else aes_cmac(hash_key, data, (size_t)padded, mac);
        if (!same(mac, expected, hash_len)) {
            problem = licensed ? "the licence (RAP) does not fit it, or the file is damaged"
                               : "block " + std::to_string(i) + " does not check out";
            return false;
        }
        if (!(h.flags & kPlainData)) cbc_decrypt(data_key, iv, data, (size_t)padded);
    }
    out.append(block, 0, (size_t)length);
    return true;
}

bool Opened::read_range(uint64_t offset, uint64_t length, std::string& out, std::string& problem) const {
    out.clear();
    if (offset >= header.file_size || length == 0) return true;
    length = std::min(length, header.file_size - offset);
    const uint64_t first = offset / header.block_size, last = (offset + length - 1) / header.block_size;
    std::string blocks_read;
    for (uint64_t i = first; i <= last; ++i)
        if (!read_block(i, blocks_read, problem)) return false;
    out = blocks_read.substr((size_t)(offset - first * header.block_size), (size_t)length);
    return true;
}

}
