#include "store/catalog.h"

#include "core/i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "core/out_of_memory.h"
#include "core/text.h"
#include "net/url.h"
#include "pal/services.h"
#include "store/catalog_detail.h"
#include "store/endpoints.h"
#include "store/metadata.h"

namespace store {

namespace {

bool is_sha256_hex(std::string_view s) {
    return s.size() == 64 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

std::string base64_decode(const std::string& s) {
    std::string out;
    int bits = 0, value = 0;
    for (char c : s) {
        if (c == '=') break;
        const int v = b64_value(c);
        if (v < 0) return "";
        value = (value << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((value >> bits) & 0xFF));
        }
    }
    return out;
}

uint64_t parse_size(const lib::Json& v) {
    if (v.type() == lib::Json::Type::Number) return v.num() > 0 ? (uint64_t)v.num() : 0;
    std::string s = lib::lower(lib::trim(v.str()));
    if (s.empty()) return 0;
    double n = strtod(s.c_str(), nullptr);
    if (n <= 0) return 0;
    if (lib::ends_with(s, "gb")) n *= 1024.0 * 1024 * 1024;
    else if (lib::ends_with(s, "mb")) n *= 1024.0 * 1024;
    else if (lib::ends_with(s, "kb")) n *= 1024.0;
    return (uint64_t)n;
}

std::string region_of_content_id(const std::string& content_id) {
    const std::string prefix = content_id.substr(0, 2);
    return prefix == "UP" ? "USA" : prefix == "EP" ? "EUR" : prefix == "JP" ? "JAP"
         : (prefix == "HP" || prefix == "KP") ? "ASIA" : "???";
}

}

namespace detail {

bool is_placeholder(const std::string& url) {
    static const char* hosts[] = {"web.site",     "example.com", "example.org", "example.net",
                                  "your-website", "yourwebsite", "directlinkto", "www.site"};
    const std::string u = lib::lower(url);
    for (const char* h : hosts)
        if (lib::icontains(u, std::string("//") + h) || lib::icontains(u, std::string(".") + h)) return true;
    return false;
}

std::string proper_url(std::string url) {
    url = lib::trim(url);
    if (!url.empty() && !lib::is_web_url(url) && url[0] != '/') {
        const std::string decoded = base64_decode(url);
        if (lib::is_web_url(decoded)) url = decoded;
    }
    if (!lib::is_web_url(url)) return url;
    std::string out;
    for (size_t i = 0; i < url.size(); ++i) {
        const unsigned char c = (unsigned char)url[i];
        if (c == ' ') out += "%20";
        else if (c >= 0x80 || c < 0x20 || c == '"' || c == '<' || c == '>' || c == '\\' || c == '^' || c == '`' ||
                 c == '{' || c == '|' || c == '}') {
            char hex[4];
            snprintf(hex, sizeof hex, "%%%02X", c);
            out += hex;
        } else {
            out += (char)c;
        }
    }
    return out;
}

std::string text_of(const lib::Json& v) {
    if (v.is_array()) {
        std::string out;
        for (const auto& entry : v.items()) {
            const std::string s = text_of(entry);
            if (!s.empty()) { if (!out.empty()) out += ", "; out += s; }
        }
        return out;
    }
    if (v.type() == lib::Json::Type::Number) {
        char buf[32];
        snprintf(buf, sizeof buf, "%g", v.num());
        return buf;
    }
    return lib::trim(v.str());
}

}

using detail::is_placeholder;
using detail::proper_url;
using detail::text_of;

static int split_fields(std::string_view line, char sep, std::string_view* fields, int max) {
    int count = 0;
    for (size_t start = 0; count < max;) {
        size_t from = start;
        if (sep != '\t' && start < line.size() && line[start] == '"') {
            for (from = start + 1; from < line.size(); ++from) {
                if (line[from] != '"') continue;
                if (from + 1 < line.size() && line[from + 1] == '"') { ++from; continue; }
                break;
            }
        }
        const size_t at = line.find(sep, from);
        fields[count++] = line.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start);
        if (at == std::string_view::npos) break;
        start = at + 1;
    }
    return count;
}

static std::string_view strip_quotes(std::string_view s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') return s.substr(1, s.size() - 2);
    return s;
}

static std::string first_list_line(const std::string& body) {
    size_t start = lib::starts_with(body, "\xEF\xBB\xBF") ? 3 : 0;
    for (;;) {
        start = body.find_first_not_of(" \t\r\n", start);
        if (start == std::string::npos) return std::string();
        if (body[start] != '#' && body[start] != ';') break;
        start = body.find('\n', start);
        if (start == std::string::npos) return std::string();
    }
    std::string first = body.substr(start, body.find('\n', start) - start);
    if (!first.empty() && first.back() == '\r') first.pop_back();
    return first;
}

static std::string unquote_csv(std::string s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
        for (size_t q = s.find("\"\""); q != std::string::npos; q = s.find("\"\"", q + 1)) s.erase(q, 1);
    }
    return s;
}

// Rows a list holds for show only: banners pinned to its top (control characters in the ID) and, in the
// Other list (titles with no type), titles the list has no name for ("(no name found) ...").
static bool placeholder_row(std::string_view id, std::string_view name, Category c) {
    for (char ch : id)
        if ((unsigned char)ch < 0x20) return true;
    return c == Category::Other && name.substr(0, 15) == "(no name found)";
}

static bool is_title_id(std::string_view s) {
    if (s.size() != 9) return false;
    for (int i = 0; i < 9; ++i)
        if (i < 4 ? !isupper((unsigned char)s[i]) : !isdigit((unsigned char)s[i])) return false;
    return true;
}

static char pkgi_separator(const std::string& body) {
    const size_t start = body.find_first_not_of(" \t\r\n");
    if (start == std::string::npos || body[start] == '{') return 0;
    const std::string first = body.substr(start, body.find('\n', start) - start);
    if (first.find('\t') != std::string::npos) return '\t';
    const size_t comma = first.find(',');
    if (comma == std::string::npos) return 0;
    const std::string trimmed = lib::trim(first.substr(0, comma));
    const std::string_view head = strip_quotes(trimmed);
    return lib::iequals(head, "Title ID") || is_title_id(head) ? ',' : 0;
}

static size_t likely_rows(const std::string& body) {
    constexpr size_t kShortestRow = 16;
    size_t rows = 0, at = 0;
    while (at < body.size() && rows < kMaxListTitles) {
        size_t end = body.find('\n', at);
        if (end == std::string::npos) end = body.size();
        if (end - at >= kShortestRow) ++rows;
        at = end + 1;
    }
    return rows;
}

static size_t rows_to_reserve(const std::string& body, const ListRoom& room) {
    const size_t rows = likely_rows(body);
    if (room.bytes == SIZE_MAX || rows == 0) return rows;
    const size_t left = room.bytes > room.used ? room.bytes - room.used : 0;
    return std::min(rows, left / (sizeof(Item) + body.size() / rows));
}

static bool grow_to(std::vector<Item>& out, size_t n, ListRoom& room) {
    const size_t before = out.capacity();
    if (!lib::block_fits(n * sizeof(Item)) || lib::ran_out_of_memory([&] { out.reserve(n); })) return false;
    room.used += (out.capacity() - before) * sizeof(Item);
    return true;
}

static void reserve_what_fits(std::vector<Item>& out, size_t wanted, ListRoom& room) {
    const size_t have = out.size();
    size_t n = std::min(wanted, out.capacity() + room.left() / sizeof(Item));
    while (n > have && n > out.capacity()) {
        if (grow_to(out, n, room)) return;
        n = have + (n - have) / 2;
    }
}

static bool room_for_one_more(std::vector<Item>& out, ListRoom& room) {
    if (out.size() < out.capacity()) return true;
    const size_t grown = std::min(out.capacity() + std::max<size_t>(out.capacity() / 4, 256),
                                  out.capacity() + room.left() / sizeof(Item));
    return grown > out.capacity() && grow_to(out, grown, room);
}

static std::string limit_note(size_t dropped) {
    return std::to_string(dropped) + " entries past the limit of " + std::to_string(kMaxListTitles) + " were left out";
}

static bool all_digits(std::string_view value) {
    return !value.empty() && value.find_first_not_of("0123456789") == std::string_view::npos;
}

static bool compact_size(std::string_view value) {
    if (!all_digits(value)) return false;
    if (value.size() != 8 || value < "19000101" || value > "21991231") return true;
    const auto month = value.substr(4, 2), day = value.substr(6, 2);
    return month < "01" || month > "12" || day < "01" || day > "31";
}

static bool parse_pkgi(const std::string& body, char sep, Category c, std::vector<Item>& out, std::string& problem,
                       ListRoom& room) {
    using sv = std::string_view;
    auto trim_sv = [](sv s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\r')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.remove_suffix(1);
        return s;
    };
    constexpr int kMaxColumns = 16;
    int col_id = 0, col_region = 1, col_name = 2, col_url = 3, col_rap = 4, col_content = 5, col_date = 6, col_rap_url = 7, col_size = 8;
    reserve_what_fits(out, out.size() + rows_to_reserve(body, room), room);
    size_t skipped = 0, dropped = 0, at = 0;
    bool first = true, named_columns = false;
    sv fields[kMaxColumns];
    auto short_shape = [&](int count) {
        auto cell = [&](int i) { return i < count ? strip_quotes(fields[i]) : sv(); };
        return sep == '\t' && count >= 7 && count <= 9 && cell(8).empty() &&
               (cell(7).empty() || is_sha256_hex(cell(7)));
    };
    bool sizes_in_seventh = false;
    for (size_t peek = 0, lines = 0; sep == '\t' && peek < body.size() && lines < 64 && !sizes_in_seventh;) {
        size_t end = body.find('\n', peek);
        if (end == std::string::npos) end = body.size();
        const sv line = trim_sv(sv(body).substr(peek, end - peek));
        peek = end + 1;
        if (line.empty()) continue;
        ++lines;
        const int count = split_fields(line, sep, fields, kMaxColumns);
        for (int i = 0; i < count; ++i) fields[i] = trim_sv(fields[i]);
        sizes_in_seventh = short_shape(count) && compact_size(strip_quotes(fields[6]));
    }
    while (at < body.size()) {
        size_t end = body.find('\n', at);
        if (end == std::string::npos) end = body.size();
        const sv line = trim_sv(sv(body).substr(at, end - at));
        at = end + 1;
        if (line.empty()) continue;
        const int count = split_fields(line, sep, fields, kMaxColumns);
        for (int i = 0; i < count; ++i) fields[i] = trim_sv(fields[i]);
        if (first) {
            first = false;
            if (lib::iequals(strip_quotes(fields[0]), "Title ID")) {
                named_columns = true;
                col_rap = col_content = col_date = col_rap_url = -1;
                for (int i = 0; i < count; ++i) {
                    const std::string h = lib::lower(strip_quotes(fields[i]));
                    if (h == "title id") col_id = i;
                    else if (h == "region") col_region = i;
                    else if (h == "name") col_name = i;
                    else if (h == "pkg direct link" || h == "url") col_url = i;
                    else if (h == "content id") col_content = i;
                    else if (h == "rap") col_rap = i;
                    else if (h == "download .rap file" || h == "rap url") col_rap_url = i;
                    else if (h == "last modification date") col_date = i;
                    else if (h == "file size" || h == "size" || h == "file size (bytes)" ||
                             h == "size (bytes)" || h == "filesize") col_size = i;
                }
                continue;
            }
        }
        auto field = [&](int i) { return i >= 0 && i < count ? strip_quotes(fields[i]) : sv(); };
        const bool short_row = !named_columns && short_shape(count) &&
                               (sizes_in_seventh ? all_digits(field(6)) : compact_size(field(6)));
        const sv url = field(col_url), id = field(col_id), size = field(short_row ? 6 : col_size);
        const sv name = col_name >= 0 && col_name < count ? fields[col_name] : sv();
        uint64_t bytes = 0;
        for (char ch : size) {
            if (ch < '0' || ch > '9') { bytes = 0; break; }
            const uint64_t digit = ch - '0';
            if (bytes > (UINT64_MAX - digit) / 10) { bytes = 0; break; }
            bytes = bytes * 10 + digit;
        }
        if (id.empty() || name.empty() || !lib::is_web_url(url) || placeholder_row(id, name, c)) {
            ++skipped;
            continue;
        }
        if (out.size() >= kMaxListTitles) {
            ++dropped;
            continue;
        }
        if (room.full() || !room_for_one_more(out, room)) {
            ++room.left_out;
            continue;
        }
        out.emplace_back();
        Item& item = out.back();
        item.url.assign(url);
        item.title_id.assign(id);
        item.name = lib::collapse_space(lib::to_utf8(unquote_csv(std::string(name))));
        item.size = bytes;
        item.size_exact = bytes != 0;
        item.region = region_label(std::string(field(col_region)));
        if (field(col_content).size() == 36) item.content_id.assign(field(col_content));
        item.rap.assign(field(col_rap));
        const std::string rap_url(field(col_rap_url));
        if (lib::is_web_url(rap_url))
            item.edit_details().rap_url = rap_url;
        if (!short_row) item.release.assign(field(col_date).substr(0, 10));
        item.category = c;
        room.take(item);
    }
    if (skipped) problem = std::to_string(skipped) + " entries without a download link or a name were skipped";
    if (dropped) problem += (problem.empty() ? "" : "; ") + limit_note(dropped);
    return true;
}

static bool content_id_header(std::string_view line) {
    constexpr std::string_view header = "contentid\ttype\tname\tdescription\trap\turl\tsize\tchecksum";
    return lib::iequals(line, header);
}

static char pkgi_db_separator(const std::string& body) {
    const std::string first = first_list_line(body);
    if (content_id_header(first)) return '\t';
    if (first.size() > 37 && first[6] == '-' && first[16] == '_' && first[19] == '-' &&
        (first[36] == ';' || first[36] == ','))
        return first[36];
    return 0;
}

static bool parse_pkgi_db(const std::string& body, char sep, Category c, std::vector<Item>& out, std::string& problem,
                          ListRoom& room) {
    using sv = std::string_view;
    auto trim_sv = [](sv s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\r' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\t')) s.remove_suffix(1);
        return s;
    };
    constexpr int kColumns = 10;
    reserve_what_fits(out, out.size() + rows_to_reserve(body, room), room);
    size_t skipped = 0, dropped = 0, at = lib::starts_with(body, "\xEF\xBB\xBF") ? 3 : 0;
    sv f[kColumns];
    while (at < body.size()) {
        size_t end = body.find('\n', at);
        if (end == std::string::npos) end = body.size();
        const sv line = trim_sv(sv(body).substr(at, end - at));
        at = end + 1;
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (sep == '\t' && content_id_header(line)) continue;
        const int count = split_fields(line, sep, f, kColumns);
        for (int i = 0; i < kColumns; ++i) f[i] = i < count ? trim_sv(f[i]) : sv();
        const sv content_id = strip_quotes(f[0]), name = f[2], url = strip_quotes(f[5]), size = strip_quotes(f[6]);
        uint64_t bytes = 0;
        for (char ch : size) {
            if (ch < '0' || ch > '9') { bytes = 0; break; }
            bytes = bytes * 10 + (uint64_t)(ch - '0');
        }
        if (content_id.size() < 16 || name.empty() || !lib::is_web_url(url) || placeholder_row(content_id, name, c)) {
            ++skipped;
            continue;
        }
        if (out.size() >= kMaxListTitles) {
            ++dropped;
            continue;
        }
        if (room.full() || !room_for_one_more(out, room)) {
            ++room.left_out;
            continue;
        }
        out.emplace_back();
        Item& item = out.back();
        item.url.assign(url);
        item.title_id.assign(content_id.substr(7, 9));
        if (content_id.size() == 36) item.content_id.assign(content_id);
        item.rap = unquote_csv(std::string(f[4]));
        item.name = lib::collapse_space(lib::to_utf8(unquote_csv(std::string(name))));
        item.size = bytes;
        item.size_exact = bytes != 0;
        std::string region(strip_quotes(f[9]));
        if (region.empty()) {
            const sv prefix = content_id.substr(0, 2);
            region = prefix == "UP" ? "US" : prefix == "EP" ? "EU" : prefix == "JP" ? "JP"
                   : (prefix == "HP" || prefix == "KP") ? "ASIA" : "";
        }
        item.region = region_label(region);
        item.release.assign(strip_quotes(f[8]).substr(0, 10));
        item.category = c;
        room.take(item);
    }
    if (skipped) problem = std::to_string(skipped) + " entries without a download link or a name were skipped";
    if (dropped) problem += (problem.empty() ? "" : "; ") + limit_note(dropped);
    return true;
}

bool parse_content(const std::string& text, Category c, std::vector<Item>& out, std::string& problem, ListRoom* room) {
    ListRoom unlimited;
    ListRoom& space = room ? *room : unlimited;
    bool ok = false;
    const bool bom = lib::starts_with(text, "\xEF\xBB\xBF");
    const std::string stripped = bom ? text.substr(3) : std::string();
    const std::string& body = bom ? stripped : text;
    if (const char sep = pkgi_separator(body)) {
        if (sep == '\t' && content_id_header(first_list_line(body)))
            return parse_pkgi_db(body, sep, c, out, problem, space);
        return parse_pkgi(body, sep, c, out, problem, space);
    }
    if (const char sep = pkgi_db_separator(body)) return parse_pkgi_db(body, sep, c, out, problem, space);
    const uint64_t json_cap = pal::limits().json_list_max_bytes;
    if (json_cap && body.size() > json_cap) {
        problem = N_("too large for a JSON list");
        return false;
    }
    const lib::Json root = lib::Json::parse(body, &ok);
    if (!ok) {
        problem = N_("not valid JSON");
        return false;
    }
    const lib::Json& data = root["DATA"];
    if (!data.is_object()) {
        problem = "no \"DATA\" object";
        return false;
    }
    size_t skipped = 0, dropped = 0;
    for (const auto& [key, v] : data.members()) {
        Item item;
        item.url = proper_url(key);
        item.title_id = lib::trim(v["title_id"].str());
        item.content_id = lib::trim(v["content_id"].str());
        item.rap = lib::trim(v["rap"].str());
        if (std::string rap_url = lib::trim(v["rap_url"].str()); !rap_url.empty())
            item.edit_details().rap_url = std::move(rap_url);
        item.name = lib::collapse_space(lib::to_utf8(unquote_csv(v["name"].str())));
        item.size = parse_size(v["size"]);
        item.size_exact = v["size"].type() == lib::Json::Type::Number;
        if (item.url.empty() || item.title_id.empty() || item.name.empty() || item.size == 0 ||
            is_placeholder(item.url)) {
            ++skipped;
            continue;
        }
        item.region = region_label(v["region"].str());
        if (item.region == "???") item.region = region_of_content_id(item.content_id);
        item.version = text_of(v["version"]);
        item.release = text_of(v["release"]);
        apply_metadata(item, v);
        if (const std::string sha = lib::lower(lib::trim(v["sha256"].str())); is_sha256_hex(sha))
            item.edit_details().sha256 = sha;
        if (std::string package_version = lib::trim(text_of(v["app_ver"])); !package_version.empty())
            item.edit_details().package_version = std::move(package_version);
        if (v["console_only"].boolean(false)) item.edit_details().console_only = true;
        if (v["featured"].boolean(false)) item.edit_details().featured = true;
        if (c == Category::Homebrew) {
            const lib::Json& entry = v;
            const auto count = [&entry](const char* key, int64_t most) {
                const int64_t n = entry[key].type() == lib::Json::Type::Number ? (int64_t)entry[key].num() : 0;
                return n > 0 && n <= most ? n : 0;
            };
            if (const int64_t n = count("new_rank", 1000)) item.edit_details().new_rank = (int)n;
            if (const int64_t n = count("month_rank", 1000)) item.edit_details().month_rank = (int)n;
            if (const int64_t n = count("downloads", 0xFFFFFFFFll)) item.edit_details().downloads = (uint32_t)n;
        }
        const bool resolved_by_list = c == Category::Homebrew && !item.details().release_date.empty();
        if (resolved_by_list) item.edit_details().latest_release_date = item.details().release_date;
        item.min_fw = text_of(v["min_fw"]);
        item.cover_url = v["cover_url"].is_null() ? "" : proper_url(v["cover_url"].str());
        item.category = c;
        {
            const std::string u = item.url;
            size_t gh = u.find("github.com/");
            if (lib::starts_with(u, store::endpoints::kGithubSite) && gh != std::string::npos &&
                (u.find("/releases/latest/download/") != std::string::npos ||
                 (c == Category::Homebrew && !resolved_by_list && u.find("/releases/download/") != std::string::npos))) {
                std::vector<std::string> parts = lib::split(u.substr(gh + 11), '/');
                if (parts.size() >= 2) {
                    item.edit_details().github_repo = parts[0] + "/" + parts[1];
                    item.edit_details().github_asset = parts.back();
                }
            }
        }
        if (out.size() >= kMaxListTitles) {
            ++dropped;
            continue;
        }
        if (space.full() || !room_for_one_more(out, space)) {
            ++space.left_out;
            continue;
        }
        out.push_back(std::move(item));
        space.take(out.back());
    }
    if (skipped) problem = std::to_string(skipped) + " entries without a title ID, name or size were skipped";
    if (dropped) problem += (problem.empty() ? "" : "; ") + limit_note(dropped);
    return true;
}

}
