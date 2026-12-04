#pragma once
#include <string>
#include <string_view>

namespace lib {

struct Url {
    std::string scheme;
    std::string host;
    int port = 0;
    std::string path = "/";
    std::string fragment;

    std::string origin() const;
    std::string str() const;
};

bool parse_url(const std::string& text, Url& out);
bool is_web_url(std::string_view text);
std::string resolve_url(const std::string& base, const std::string& ref);
std::string url_path_only(const std::string& url);
std::string strip_fragment(const std::string& url);

}
