#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "core/json.h"
#include "net/http.h"

namespace store::github {

struct Asset {
    std::string name;
    std::string api_url;
    std::string download_url;
    uint64_t size = 0;
    std::string sha256;
};

struct Release {
    std::string tag;
    std::string version;
    std::string published_at;
    bool draft = false, prerelease = false;
    std::vector<Asset> assets;
    lib::Json json;
};

enum class Outcome {
    Found,
    NoRelease,
    Limited,
    Failed,
    Invalid,
};

struct Answer {
    Outcome outcome = Outcome::Failed;
    Release release;
    lib::HttpResponse response;
};

Answer latest_release(const std::string& repo);

bool parse_release(const std::string& json, Release& out);

std::string version_of_tag(const std::string& tag);

}
