#pragma once
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "net/http.h"
#include "store/catalog.h"
#include "store/zip_archive.h"

namespace store::image_jobs {

struct ZipPlan {
    bool known = false;
    std::string problem;
    uint64_t total = 0, unpacked = 0;
    zip::Entry image, key;
    bool has_key = false;
};

ZipPlan probe_zip(const Item& item, const std::vector<lib::ScopedHeader>& headers, const std::function<bool()>& stop);
ZipPlan read_zip(const std::string& zip_path, const Item& item);

enum class Unpacked { Done, Stopped, Failed };
struct UnpackResult {
    Unpacked state = Unpacked::Failed;
    std::string problem;
    std::string key;
};
UnpackResult unpack_zip(const std::string& zip_path, const std::string& path, uint64_t split, const ZipPlan& plan,
                        const std::function<bool(uint64_t done, uint64_t total)>& progress);

std::string header_problem(const std::string& path, const Item& item);
std::string sha256_of(const std::string& path);
std::string write_extras(const std::string& path, const Item& item, const std::string& zip_key,
                         const std::vector<lib::ScopedHeader>& headers);
void remove_zip(const std::string& path);

}
