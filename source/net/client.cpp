#include "net/client.h"

namespace lib {

namespace {

#ifndef LIB_VERSION
#define LIB_VERSION "dev"
#endif

const char* const kUserAgent = "PKGManager/" LIB_VERSION " (+https://github.com/ HunterBowTen/ps3-pkg-manager)";

constexpr uint64_t kMB = 1024 * 1024;

const FetchProfile kProfiles[] = {
    {"api", 20, 4 * kMB, {3, 500, 8000, 30}},
    {"list", 20, 16 * kMB, {4, 1000, 15000, 60}},
    {"list check", 10, 0, {2, 500, 2000, 5}},
    {"index", 30, 8 * kMB, {3, 1000, 8000, 30}},
    {"picture", 20, 16 * kMB, {2, 300, 2000, 5}},
    {"range", 20, 0, {3, 300, 4000, 10}},
    {"licence", 15, 64, {3, 500, 4000, 10}},
    {"probe", 15, 0, {1, 0, 0, 0}},
    {"package", 60, 0, {1, 0, 0, 0}},
};
static_assert(sizeof kProfiles / sizeof kProfiles[0] == (size_t)Fetch::Package + 1, "one profile per Fetch");

}

const FetchProfile& fetch_profile(Fetch kind) { return kProfiles[(int)kind]; }

HttpRequest make_request(Fetch kind, const std::string& url) {
    const FetchProfile& p = fetch_profile(kind);
    HttpRequest request;
    request.url = url;
    request.timeout_seconds = p.timeout_seconds;
    if (p.max_bytes) request.max_bytes = p.max_bytes;
    request.retry = p.retry;
    return request;
}

HttpRequest make_range_request(const std::string& url, uint64_t offset, uint64_t length) {
    HttpRequest request = make_request(Fetch::Range, url);
    request.max_bytes = length;
    request.headers.emplace_back("Range", "bytes=" + std::to_string(offset) + "-" + std::to_string(offset + length - 1));
    return request;
}

const char* user_agent() { return kUserAgent; }

}
