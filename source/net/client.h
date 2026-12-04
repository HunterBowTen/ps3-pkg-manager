#pragma once
#include <stdint.h>

#include <string>

#include "net/http.h"

namespace lib {

enum class Fetch {
    Api,
    List,
    ListCheck,
    Index,
    Picture,
    Range,
    Licence,
    Probe,
    Package,
};

struct FetchProfile {
    const char* name;
    int timeout_seconds;
    uint64_t max_bytes;
    RetryPolicy retry;
};

const FetchProfile& fetch_profile(Fetch kind);

HttpRequest make_request(Fetch kind, const std::string& url);
HttpRequest make_range_request(const std::string& url, uint64_t offset, uint64_t length);

const char* user_agent();

}
