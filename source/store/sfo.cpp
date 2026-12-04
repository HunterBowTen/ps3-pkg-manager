#include "store/sfo.h"

#include <stdint.h>

#include <algorithm>
#include <vector>

#include "core/text.h"

namespace store {

std::string sfo_string(const std::string& bytes, const std::string& key) {
    if (bytes.size() < 20 || bytes.compare(0, 4, std::string("\0PSF", 4)) != 0) return "";
    auto le = [&](size_t at, size_t n) {
        uint32_t value = 0;
        for (size_t i = 0; i < n; ++i) value |= (uint32_t)(unsigned char)bytes[at + i] << (8 * i);
        return value;
    };
    const uint32_t keys = le(8, 4), data = le(12, 4), count = le(16, 4);
    if (count > 1024 || 20ull + count * 16ull > bytes.size() || keys > data || data > bytes.size()) return "";
    for (size_t i = 0; i < count; ++i) {
        const size_t at = 20 + i * 16;
        const uint64_t name = (uint64_t)keys + le(at, 2), value = (uint64_t)data + le(at + 12, 4);
        const uint32_t length = le(at + 4, 4);
        if (name >= data || value > bytes.size() || length > bytes.size() - value) return "";
        const size_t end = bytes.find('\0', (size_t)name);
        if (end == std::string::npos || end >= data) return "";
        if (bytes.substr((size_t)name, end - name) != key) continue;
        if (le(at + 2, 2) != 0x0204 || length == 0) return "";
        const std::string text = bytes.substr((size_t)value, length);
        return lib::trim(text.substr(0, text.find('\0')));
    }
    return "";
}

int compare_app_versions(const std::string& left, const std::string& right) {
    auto parse = [](std::string text, std::vector<uint64_t>& out) {
        text = lib::trim(text);
        if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.erase(0, 1);
        if (text.empty() || text.size() > 64) return false;
        for (const auto& part : lib::split(text, '.')) {
            if (part.empty() || part.size() > 9 || part.find_first_not_of("0123456789") != std::string::npos) return false;
            uint64_t value = 0;
            for (char c : part) value = value * 10 + c - '0';
            out.push_back(value);
        }
        return !out.empty() && text.back() != '.';
    };
    std::vector<uint64_t> a, b;
    if (!parse(left, a) || !parse(right, b)) return 2;
    a.resize(std::max(a.size(), b.size()), 0); b.resize(a.size(), 0);
    return a < b ? -1 : a > b ? 1 : 0;
}

}
