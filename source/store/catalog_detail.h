#pragma once
#include <string>

#include "core/json.h"
#include "store/catalog.h"

namespace store::detail {

struct CategoryInfo {
    const char* name;
    const char* file;
    const char* key;
    const char* pkgi;
};
extern const CategoryInfo kCategories[];
extern const char* const kConfigSpelling[];

bool is_placeholder(const std::string& url);
std::string proper_url(std::string url);
std::string text_of(const lib::Json& v);
}
