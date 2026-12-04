#pragma once
#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

namespace lib {

uint32_t utf8_next(std::string_view s, size_t& i);
void utf8_append(std::string& out, uint32_t cp);
size_t utf8_prefix(std::string_view s, size_t count);
std::string to_utf8(std::string_view s);

std::string lower(std::string_view s);
std::string trim(std::string_view s);
std::string collapse_space(std::string_view s);
bool starts_with(std::string_view s, std::string_view prefix);
bool ends_with(std::string_view s, std::string_view suffix);
bool iequals(std::string_view a, std::string_view b);
bool icontains(std::string_view haystack, std::string_view needle);
std::vector<std::string> split(std::string_view s, char separator);
std::string replace_all(std::string s, std::string_view from, std::string_view to);
bool natural_less(std::string_view a, std::string_view b);

std::string decode_entities(std::string_view s);

std::string url_encode(std::string_view s, bool keep_slash = false);

std::string format_bytes(uint64_t bytes);
std::string format_count(uint64_t n);

}
