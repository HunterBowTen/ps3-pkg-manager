#pragma once
// A debug (keyless) PS3 package built in memory, for the unit tests and the drive tests.
#include <string.h>

#include <string>
#include <vector>

#include "content/ps3/ps3_pkg.h"

namespace test_pkg {

namespace pkg = store::ps3pkg;

inline void be32(std::vector<uint8_t>& f, size_t at, uint32_t v) {
    for (int i = 3; i >= 0; --i) { f[at + i] = (uint8_t)(v & 0xFF); v >>= 8; }
}
inline void be64(std::vector<uint8_t>& f, size_t at, uint64_t v) {
    for (int i = 7; i >= 0; --i) { f[at + i] = (uint8_t)(v & 0xFF); v >>= 8; }
}

struct File {
    std::string name, data;
    uint32_t type = 3;  // 3 regular file, 4 folder; | 0x80000000 overwrite
};

// A debug (keyless) PS3 package as the console's own tools lay it out: header, metadata (content type, install
// folder), then the encrypted data area: file table, names, file data.
inline std::vector<uint8_t> make_package(const std::vector<File>& files, uint32_t content_type = 5,
                                  const std::string& install_dir = "NPEB99904",
                                  const std::string& content_id = "UP0001-NPEB99904_00-DIRECTINSTALL001") {
    std::vector<uint8_t> meta;
    auto packet = [&](uint32_t id, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> h(8);
        be32(h, 0, id);
        be32(h, 4, (uint32_t)body.size());
        meta.insert(meta.end(), h.begin(), h.end());
        meta.insert(meta.end(), body.begin(), body.end());
    };
    std::vector<uint8_t> type(4);
    be32(type, 0, content_type);
    packet(0x02, type);
    if (!install_dir.empty()) {
        std::vector<uint8_t> dir(8, 0);
        dir.insert(dir.end(), install_dir.begin(), install_dir.end());
        dir.resize(dir.size() + 8, 0);
        packet(0x0A, dir);
    }
    const size_t meta_offset = 0xC0, data_offset = 0x400;
    std::vector<uint8_t> data(files.size() * 32);
    for (size_t i = 0; i < files.size(); ++i) {
        const size_t name_at = data.size();
        data.insert(data.end(), files[i].name.begin(), files[i].name.end());
        data.resize((data.size() + 15) / 16 * 16, 0);
        const size_t body_at = data.size();
        data.insert(data.end(), files[i].data.begin(), files[i].data.end());
        data.resize((data.size() + 15) / 16 * 16, 0);
        be32(data, i * 32, (uint32_t)name_at);
        be32(data, i * 32 + 4, (uint32_t)files[i].name.size());
        be64(data, i * 32 + 8, (files[i].type & 0xFF) == 4 ? 0 : body_at);
        be64(data, i * 32 + 16, (files[i].type & 0xFF) == 4 ? 0 : files[i].data.size());
        be32(data, i * 32 + 24, files[i].type);
    }
    pkg::Info info;
    info.debug = true;
    for (int i = 0; i < 16; ++i) info.digest[i] = (uint8_t)(0x30 + i * 7);
    pkg::crypt(info, false, 0, data.data(), data.size());
    std::vector<uint8_t> f(data_offset, 0);
    memcpy(f.data(), "\x7FPKG", 4);
    f[4] = 0x00;  // debug
    f[7] = 0x01;  // PS3
    be32(f, 0x08, (uint32_t)meta_offset);
    be32(f, 0x0C, content_type ? 2 : 1);
    be32(f, 0x10, (uint32_t)meta.size());
    be32(f, 0x14, (uint32_t)files.size());
    be64(f, 0x18, data_offset + data.size() + 0x60);
    be64(f, 0x20, data_offset);
    be64(f, 0x28, data.size());
    memcpy(&f[0x30], content_id.data(), content_id.size());
    memcpy(&f[0x60], info.digest, 16);
    memcpy(&f[meta_offset], meta.data(), meta.size());
    f.insert(f.end(), data.begin(), data.end());
    f.resize(f.size() + 0x60, 0);
    return f;
}

}
