#include "store/covers.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <stdlib.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <deque>
#include <map>
#include <memory>
#include <vector>

#include "core/fs.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"
#include "pal/services.h"
#include "gfx/cover_preview.h"
#include "gfx/image.h"
#include "gfx/image_cache.h"
#include "net/http.h"
#include "net/client.h"
#include "net/url.h"
#include "store/endpoints.h"
#include "content/api/backend.h"
#include "pal/services.h"
#include "store/installer.h"
#include "store/metadata.h"
#include "store/open_media.h"

namespace store {

constexpr uint32_t kTransparentCoverMatte = 0x14181E;

namespace {

constexpr const char* kPrefix = "art:";
constexpr const char* kAppIcon = "appicon:";
int cached_size() { return pal::limits().cover_cached_px; }

std::string covers_dir() { return lib::join_path(pal::storage().data_root(), "Covers"); }

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

lib::HttpRequest picture_request(const std::string& url) {
    lib::HttpRequest request = lib::make_request(lib::Fetch::Picture, url);
    if (const uint64_t cap = pal::limits().picture_max_bytes) request.max_bytes = std::min(request.max_bytes, cap);
    return request;
}

thread_local bool t_unanswered = false;
thread_local bool t_provisional = false;

struct RegionTwin {
    uint64_t key;
    char content_id[36];
};
std::mutex g_twins_lock;
std::shared_ptr<const std::vector<RegionTwin>> g_twins;

uint64_t twin_key(Category c, const std::string& name) {
    const std::string words = version_key(name);
    return words.empty() ? 0 : fnv1a(std::to_string((int)c) + "|" + words);
}

bool takes_region_twin(Category c) {
    return c == Category::Games || c == Category::PS1 || c == Category::PS2 || c == Category::PSP ||
           c == Category::Demos || c == Category::Apps;
}

bool fetch(const std::string& url, std::string& bytes) {
    if (lib::is_web_url(url)) {
        lib::HttpResponse r = lib::http_request(picture_request(url));
        if (r.status <= 0 || (r.status >= 400 && r.status != 404 && r.status != 410)) t_unanswered = true;
        if (!r.ok()) return false;
        bytes = std::move(r.body);
        return !bytes.empty();
    }
    return lib::read_file(url, bytes, 16 * 1024 * 1024) && !bytes.empty();
}

bool load_app_icon(const std::string& key, std::string& bytes) {
    std::vector<std::string> parts;
    size_t from = strlen(kAppIcon);
    for (int i = 0; i < 3; ++i) {
        const size_t cut = key.find('\x01', from);
        if (cut == std::string::npos) return false;
        parts.push_back(key.substr(from, cut - from));
        from = cut + 1;
    }
    parts.push_back(key.substr(from));
    const std::string& cover = parts[3];
    return lib::is_web_url(cover) && fetch(cover, bytes);
}

constexpr const char* kGameTdb = "gametdb:";
constexpr int kGameTdbMedium = 1, kGameTdbSmall = 2;
bool load_gametdb_cover(const std::string& key, std::string& bytes, int sizes = kGameTdbMedium | kGameTdbSmall) {
    const std::string id = key.substr(strlen(kGameTdb), key.find('\x01') == std::string::npos ? std::string::npos
                                                                                               : key.find('\x01') - strlen(kGameTdb));
    if (id.size() != 9) return false;
    static std::mutex missed_lock;
    static std::map<std::string, uint64_t> missed_until;
    const uint64_t now = (uint64_t)time(nullptr);
    {
        std::lock_guard<std::mutex> l(missed_lock);
        auto at = missed_until.find(id);
        if (at != missed_until.end() && now < at->second) return false;
    }
    const char region = id[2];
    std::vector<const char*> order = region == 'E' ? std::vector<const char*>{"EN", "US"}
                                   : region == 'J' ? std::vector<const char*>{"JA", "US", "EN"}
                                   : region == 'K' ? std::vector<const char*>{"KO", "US", "EN"}
                                                   : std::vector<const char*>{"US", "EN"};
    for (const char* lang : order) {
        if ((sizes & kGameTdbMedium) &&
            fetch(endpoints::gametdb_cover(lang, id, true), bytes))
            return true;
        if ((sizes & kGameTdbSmall) &&
            fetch(endpoints::gametdb_cover(lang, id, false), bytes))
            return true;
    }
    std::lock_guard<std::mutex> l(missed_lock);
    if (missed_until.size() > 4000) missed_until.clear();
    missed_until[id] = now + 30 * 60;
    return false;
}

struct SharedPiece {
    std::string bytes, final_url;
    uint64_t size = 0;
};
std::mutex g_shared_lock;
std::map<std::string, SharedPiece> g_shared_pieces;
std::deque<std::string> g_shared_order;
constexpr size_t kSharedPieces = 24;

class RemotePackage {
public:
    RemotePackage(std::string url, uint64_t piece_size) : key_(url), url_(std::move(url)), piece_size_(piece_size) {}

    bool open() { return piece(0) != nullptr && size_ > 0; }
    uint64_t size() const { return size_; }

    bool read(uint64_t offset, size_t length, uint8_t* out) {
        if (offset > size_ || length > size_ - offset) return false;
        if (length > 2 * piece_size_) return read_direct(offset, length, out);
        while (length) {
            const std::string* p = piece(offset / piece_size_);
            const size_t skip = (size_t)(offset % piece_size_);
            if (!p || skip >= p->size()) return false;
            const size_t n = std::min(length, p->size() - skip);
            memcpy(out, p->data() + skip, n);
            out += n;
            offset += n;
            length -= n;
        }
        return true;
    }

private:
    static constexpr uint64_t kMaxBytes = 12 << 20;

    bool read_direct(uint64_t offset, size_t length, uint8_t* out) {
        if (length > kMaxBytes) return false;
        lib::HttpResponse r = lib::http_request(lib::make_range_request(url_, offset, length));
        if (r.status != 206 || r.body.size() != length) return false;
        memcpy(out, r.body.data(), length);
        return true;
    }

    std::string shared_key(uint64_t index) const {
        return key_ + '\x01' + std::to_string(piece_size_) + '\x01' + std::to_string(index);
    }

    const std::string* piece(uint64_t index) {
        auto found = pieces_.find(index);
        if (found != pieces_.end()) return &found->second;
        if ((pieces_.size() + 1) * piece_size_ > kMaxBytes) return nullptr;
        {
            std::lock_guard<std::mutex> l(g_shared_lock);
            auto shared = g_shared_pieces.find(shared_key(index));
            if (shared != g_shared_pieces.end()) {
                if (!size_) size_ = shared->second.size;
                if (!shared->second.final_url.empty()) url_ = shared->second.final_url;
                return &pieces_.emplace(index, shared->second.bytes).first->second;
            }
        }
        const uint64_t from = index * piece_size_;
        if (size_ && from >= size_) return nullptr;
        const uint64_t to = (size_ ? std::min(size_, from + piece_size_) : from + piece_size_) - 1;
        lib::HttpResponse r = lib::http_request(lib::make_range_request(url_, from, to - from + 1));
        if (r.status != 206) return nullptr;
        if (!r.final_url.empty()) url_ = r.final_url;
        if (!size_) {
            const size_t slash = r.content_range.rfind('/');
            if (slash != std::string::npos) size_ = strtoull(r.content_range.c_str() + slash + 1, nullptr, 10);
            if (!size_) return nullptr;
        }
        {
            std::lock_guard<std::mutex> l(g_shared_lock);
            const std::string key = shared_key(index);
            if (g_shared_pieces.emplace(key, SharedPiece{r.body, url_, size_}).second) g_shared_order.push_back(key);
            while (g_shared_order.size() > kSharedPieces) {
                g_shared_pieces.erase(g_shared_order.front());
                g_shared_order.pop_front();
            }
        }
        return &pieces_.emplace(index, std::move(r.body)).first->second;
    }

    std::string key_;
    std::string url_;
    uint64_t piece_size_;
    uint64_t size_ = 0;
    std::map<uint64_t, std::string> pieces_;
};

constexpr const char* kPsnArt = "psnart:";
bool load_psn_art(const std::string& key, std::string& bytes) {
    std::vector<std::string> parts = lib::split(key.substr(strlen(kPsnArt)), '\x01');
    if (parts.size() != 3) return false;
    const content::Backend& backend = content::backend();
    RemotePackage package(parts[0], backend.license_absent(parts[1]) ? 16 * 1024 : 128 * 1024);
    std::string problem = backend.package_art_problem();
    if (problem.empty() && package.open() &&
        backend.package_art([&package](uint64_t offset, size_t size, uint8_t* out) { return package.read(offset, size, out); },
                            package.size(), parts[1], bytes, problem))
        return true;
    LOG("covers: no picture from the package of %s: %s", parts[2].c_str(),
        problem.empty() ? "the server did not answer a range request" : problem.c_str());
    return load_gametdb_cover(kGameTdb + parts[2], bytes);
}

}

gfx::Image icon_on_ground(const gfx::Image& icon, int max_size) {
    if (icon.empty()) return gfx::Image();
    const int n = std::max(1, std::min(max_size, icon.w));
    const gfx::Image fit = gfx::fit_image(icon, n, n);
    const int x0 = (n - fit.w) / 2, y0 = (n - fit.h) / 2;
    constexpr int kParts = 2, kEdgeRows = 6;
    struct Rgb {
        float r = 0, g = 0, b = 0;
    };
    auto edge = [&](int from) {
        std::vector<Rgb> out(kParts);
        for (int k = 0; k < kParts; ++k) {
            double r = 0, g = 0, b = 0, wsum = 0;
            const int xa = k == 0 ? 0 : fit.w * 4 / 5, xb = k == 0 ? fit.w / 5 : fit.w;
            for (int y = from; y < from + kEdgeRows && y < fit.h; ++y)
                for (int x = xa; x < xb; ++x) {
                    const uint32_t p = fit.px[(size_t)y * fit.w + x];
                    const double a = (p >> 24) / 255.0;
                    r += ((p >> 16) & 255) * a;
                    g += ((p >> 8) & 255) * a;
                    b += (p & 255) * a;
                    wsum += a;
                }
            const double dark = 24, have = std::min(1.0, wsum / std::max(1.0, (double)(xb - xa) * kEdgeRows));
            const double d = std::max(wsum, 1e-6);
            out[k] = {(float)(r / d * have + dark * (1 - have)), (float)(g / d * have + dark * (1 - have)),
                      (float)(b / d * have + dark * (1 - have))};
        }
        return out;
    };
    const std::vector<Rgb> top = edge(0), bottom = edge(std::max(0, fit.h - kEdgeRows));
    auto across = [&](const std::vector<Rgb>& c, int x) {
        float pos = ((float)x + 0.5f) / (float)n * kParts - 0.5f;
        pos = std::max(0.f, std::min((float)kParts - 1.001f, pos));
        const int i = (int)pos;
        const float f = pos - (float)i;
        const Rgb& a = c[i];
        const Rgb& b = c[std::min(kParts - 1, i + 1)];
        return Rgb{a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
    };
    auto pack = [](float r, float g, float b) {
        auto c = [](float v) { return (uint32_t)std::max(0.f, std::min(255.f, v + 0.5f)); };
        return 0xFF000000u | c(r) << 16 | c(g) << 8 | c(b);
    };
    gfx::Image out;
    out.w = out.h = n;
    out.opaque = true;
    out.px.resize((size_t)n * n);
    std::vector<Rgb> top_x(n), bottom_x(n);
    for (int x = 0; x < n; ++x) {
        top_x[x] = across(top, x);
        bottom_x[x] = across(bottom, x);
    }
    for (int y = 0; y < n; ++y) {
        float shade = 1.f, mix = 0.f;
        if (y < y0) shade = 0.72f + 0.28f * (float)y / (float)std::max(1, y0);
        else if (y >= y0 + fit.h) {
            shade = 0.72f + 0.28f * (float)(n - 1 - y) / (float)std::max(1, n - y0 - fit.h);
            mix = 1.f;
        } else {
            mix = (float)(y - y0) / (float)std::max(1, fit.h - 1);
        }
        for (int x = 0; x < n; ++x) {
            const Rgb& a = top_x[x];
            const Rgb& b = bottom_x[x];
            out.px[(size_t)y * n + x] = pack((a.r + (b.r - a.r) * mix) * shade, (a.g + (b.g - a.g) * mix) * shade,
                                             (a.b + (b.b - a.b) * mix) * shade);
        }
    }
    constexpr int kFeather = 8;
    for (int y = 0; y < fit.h; ++y) {
        const int from_edge = std::min(y, fit.h - 1 - y);
        const uint32_t fade = from_edge >= kFeather ? 255 : (uint32_t)(255 * (from_edge + 1) / (kFeather + 1));
        for (int x = 0; x < fit.w; ++x) {
            const uint32_t s = fit.px[(size_t)y * fit.w + x], a = (s >> 24) * fade / 255;
            uint32_t& d = out.px[(size_t)(y + y0) * n + (x + x0)];
            if (a == 255) {
                d = s | 0xFF000000u;
            } else if (a) {
                uint32_t v = 0xFF000000u;
                for (int shift = 0; shift < 24; shift += 8)
                    v |= ((((s >> shift) & 255) * a + ((d >> shift) & 255) * (255 - a)) / 255) << shift;
                d = v;
            }
        }
    }
    return out;
}

gfx::Image ps2_case_from_icon(const gfx::Image& icon) {
    if (icon.empty() || icon.px.size() < (size_t)icon.w * icon.h) return gfx::Image();
    constexpr int kLit = 72;
    int left = icon.w, right = -1, top = icon.h, bottom = -1;
    for (int y = 0; y < icon.h; ++y)
        for (int x = 0; x < icon.w; ++x) {
            const uint32_t p = icon.px[(size_t)y * icon.w + x];
            const int m = std::max((int)((p >> 16) & 255), std::max((int)((p >> 8) & 255), (int)(p & 255)));
            if ((p >> 24) < 128 || m < kLit) continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    if (right < 0) return gfx::Image();
    ++left, --right, ++top, --bottom;
    const int w = right - left + 1, h = bottom - top + 1;
    if (w < icon.w / 5 || w > icon.w * 3 / 4 || h < 136 || h * 100 < w * 115 || h * 100 > w * 175) return gfx::Image();
    gfx::Image out;
    out.w = w;
    out.h = h;
    out.opaque = true;
    out.px.resize((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t s = icon.px[(size_t)(y + top) * icon.w + (x + left)], a = s >> 24;
            uint32_t v = 0xFF000000u;
            for (int shift = 0; shift < 24; shift += 8) v |= (((s >> shift) & 255) * a / 255) << shift;
            out.px[(size_t)y * w + x] = v;
        }
    return out;
}

gfx::Image icon_on_art(const gfx::Image& icon, const gfx::Image& art, int max_size) {
    if (icon.empty() || art.empty()) return icon_on_ground(icon, max_size);
    const int n = std::max(1, std::min(max_size, 320));
    gfx::Image out = gfx::cover_image(art, n, n);
    out.opaque = true;
    const int width = std::min(n, icon.w * 2);
    const gfx::Image fit = gfx::fit_image(icon, width, n);
    const int x0 = (n - fit.w) / 2, y0 = (n - fit.h) / 2;
    int left = fit.w, right = -1, top = fit.h, bottom = -1;
    for (int y = 0; y < fit.h; ++y)
        for (int x = 0; x < fit.w; ++x)
            if ((fit.px[(size_t)y * fit.w + x] >> 24) >= 32) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
    if (right < 0) left = 0, right = fit.w - 1, top = 0, bottom = fit.h - 1;
    const int sx0 = x0 + left, sx1 = x0 + right, sy0 = y0 + top, sy1 = y0 + bottom;
    constexpr int kShadow = 16;
    for (int y = 0; y < n; ++y) {
        const int dy = y < sy0 ? sy0 - y : y > sy1 ? y - sy1 : 0;
        if (dy > kShadow) continue;
        for (int x = 0; x < n; ++x) {
            const int dx = x < sx0 ? sx0 - x : x > sx1 ? x - sx1 : 0;
            const float d = std::sqrt((float)(dx * dx + dy * dy));
            if (d > kShadow) continue;
            const float t = d / kShadow;
            const uint32_t percent = (uint32_t)(50.f + 50.f * t * t);
            uint32_t& p = out.px[(size_t)y * n + x];
            const uint32_t r = ((p >> 16) & 255) * percent / 100, g = ((p >> 8) & 255) * percent / 100,
                           b = (p & 255) * percent / 100;
            p = 0xFF000000u | r << 16 | g << 8 | b;
        }
    }
    for (int y = 0; y < fit.h; ++y)
        for (int x = 0; x < fit.w; ++x) {
            const uint32_t s = fit.px[(size_t)y * fit.w + x], a = s >> 24;
            uint32_t& d = out.px[(size_t)(y + y0) * n + (x + x0)];
            if (a == 255) {
                d = s;
            } else if (a) {
                uint32_t v = 0xFF000000u;
                for (int shift = 0; shift < 24; shift += 8)
                    v |= ((((s >> shift) & 255) * a + ((d >> shift) & 255) * (255 - a)) / 255) << shift;
                d = v;
            }
        }
    return out;
}

namespace {

bool package_icon_cover(const std::string& package_url, std::string& jpeg, bool with_art, bool ps2_case = false) {
    if (!lib::is_web_url(package_url)) return false;
    RemotePackage package(package_url, 256 * 1024);
    std::string png, problem;
    const bool opened = package.open();
    const auto read = [&package](uint64_t offset, size_t size, uint8_t* out) { return package.read(offset, size, out); };
    if (!opened || !content::backend().package_icon(read, package.size(), &png, problem)) {
        if (!opened) t_unanswered = true;
        LOG("covers: no icon from %s: %s", package_url.c_str(),
            problem.empty() ? "the server did not answer a range request" : problem.c_str());
        return false;
    }
    gfx::Image icon, art;
    if (!gfx::decode_image(png, icon, 640, 640) || icon.empty()) return false;
    if (with_art) {
        std::string background;
        if (content::backend().package_background(read, package.size(), &background, problem) &&
            gfx::decode_image(background, art, 960, 544) && !art.empty())
            LOG("covers: %s has its icon on its own background", package_url.c_str());
    }
    if (ps2_case) {
        const gfx::Image cased = ps2_case_from_icon(icon);
        if (!cased.empty() && gfx::encode_jpeg(cased, 92, jpeg)) {
            LOG("covers: %s: the case out of its icon (%dx%d)", package_url.c_str(), cased.w, cased.h);
            return true;
        }
    }
    const gfx::Image made = art.empty() ? icon_on_ground(icon, cached_size()) : icon_on_art(icon, art, cached_size());
    return gfx::encode_jpeg(made, 92, jpeg);
}


bool load_twin_cover(const Item& item, std::string& bytes, bool& answered) {
    for (const std::string& disc : gametdb_disc_twins(item, 4, &answered)) {
        const char r = disc[2];
        const char* lang = r == 'E' ? "EN" : r == 'J' ? "JA" : r == 'K' ? "KO" : "US";
        if (fetch(endpoints::gametdb_cover(lang, disc, true), bytes)) {
            LOG("covers: %s has the box art of its disc, %s", item.title_id.c_str(), disc.c_str());
            return true;
        }
    }
    return false;
}

bool load_region_twin_cover(const Item& item, std::string& bytes) {
    if (!takes_region_twin(item.category) || lib::starts_with(item.content_id, "UP")) return false;
    Item twin;
    twin.content_id = region_twin(item.category, item.name);
    if (twin.content_id.empty() || twin.content_id == item.content_id) return false;
    const std::string url = store_cover_image_url(twin, cached_size());
    if (url.empty() || !fetch(url, bytes)) return false;
    LOG("covers: %s has the cover of the same game in another region, %s", item.content_id.c_str(),
        twin.content_id.c_str());
    return true;
}

bool load_cover_with_fallbacks(const std::string& key, std::string& bytes) {
    const auto parts = lib::split(key, '\x01');
    Item item;
    const std::string package = parts.size() >= 6 ? parts[5] : "";
    if (parts.size() >= 5) {
        item.title_id = parts[0].substr(strlen(kGameTdb));
        item.category = (Category)atoi(parts[1].c_str());
        item.region = parts[2];
        item.name = parts[3];
        item.content_id = parts[4];
    }
    const bool psn = lib::starts_with(item.title_id, "NP");
    if (psn && item.category == Category::Games) {
        bool asked = true;
        if (load_twin_cover(item, bytes, asked)) return true;
        if (!asked) t_unanswered = true;
    }
    const bool case_first = item.category == Category::PS2 && parts.size() >= 5;
    if (psn && !case_first) {
        const std::string direct = store_cover_image_url(item, cached_size());
        if (!direct.empty() && fetch(direct, bytes)) return true;
        if (parts.size() >= 5 && load_region_twin_cover(item, bytes)) return true;
    }
    if (!psn && load_gametdb_cover(key, bytes)) return true;
    if (parts.size() < 5) return psn && load_gametdb_cover(key, bytes, kGameTdbSmall);
    bool answered = true;
    const std::string boxart = libretro_boxart(item, &answered);
    if (!answered) t_unanswered = true;
    if (!boxart.empty() && fetch(boxart, bytes)) return true;
    if (!psn) {
        const std::string square = store_cover_url(item);
        if (!square.empty() && fetch(square, bytes)) return true;
    } else if (case_first) {
        const std::string direct = store_cover_image_url(item, cached_size());
        if (!direct.empty() && fetch(direct, bytes)) return true;
    }
    const bool refused = t_unanswered;
    if (package_icon_cover(package, bytes, item.category == Category::PSP, item.category == Category::PS2) ||
        (psn && load_gametdb_cover(key, bytes, kGameTdbSmall))) {
        t_provisional = refused;
        return true;
    }
    return false;
}

constexpr const char* kTitleCoverVersion = "|v3";
constexpr const char* kRetroCoverVersion = "|v4";
bool rematched_title(const std::string& url) {
    if (!lib::starts_with(url, kGameTdb)) return false;
    const size_t a = url.find('\x01');
    if (a == std::string::npos) return false;
    const Category c = (Category)atoi(url.c_str() + a + 1);
    return c == Category::PS1 || c == Category::PS2 || c == Category::PSP || c == Category::Games;
}
constexpr const char* kPspCoverVersion = "|v5";
bool psp_title(const std::string& url) {
    const size_t a = url.find('\x01');
    return a != std::string::npos && (Category)atoi(url.c_str() + a + 1) == Category::PSP;
}
constexpr const char* kPs2CoverVersion = "|v6";
bool ps2_title(const std::string& url) {
    if (!lib::starts_with(url, kGameTdb)) return false;
    const size_t a = url.find('\x01');
    return a != std::string::npos && (Category)atoi(url.c_str() + a + 1) == Category::PS2;
}
std::string cache_key(const std::string& url) {
    if (!lib::starts_with(url, kGameTdb)) return url;
    const std::string id = url.substr(0, url.find('\x01'));
    if (psp_title(url)) return id + kPspCoverVersion;
    if (ps2_title(url)) return id + kPs2CoverVersion;
    return id + (rematched_title(url) ? kRetroCoverVersion : kTitleCoverVersion);
}
constexpr int64_t kRetryMissing = 7 * 24 * 3600;
std::string missing_path(const std::string& cached) { return cached + ".missing"; }

constexpr int64_t kRetryProvisional = 24 * 3600;
std::mutex g_provisional_lock;
std::string provisional_list() { return lib::join_path(covers_dir(), "provisional.txt"); }
void note_provisional(const std::string& cached) {
    std::lock_guard<std::mutex> hold(g_provisional_lock);
    std::string list;
    lib::read_file(provisional_list(), list, 1024 * 1024);
    if (("\n" + list).find(" " + lib::file_name(cached) + "\n") != std::string::npos) return;
    list += std::to_string((long long)time(nullptr)) + " " + lib::file_name(cached) + "\n";
    lib::write_file_atomic(provisional_list(), list);
    LOG("covers: %s is a stand-in for now (a source did not answer): asked again in a day", lib::file_name(cached).c_str());
}

bool known_missing(const std::string& cached) {
    std::string text;
    if (!lib::read_file(missing_path(cached), text, 64)) return false;
    const int64_t found_at = strtoll(text.c_str(), nullptr, 10), now = (int64_t)time(nullptr);
    return found_at > 0 && now >= found_at && now - found_at < kRetryMissing;
}

}

namespace {

bool load(const std::string& source, std::string& bytes) {
    const std::string url = source.substr(4);
    const std::string cached = cover_cache_path(cache_key(url));
    if (lib::read_file(cached, bytes, 8 * 1024 * 1024) && !bytes.empty()) {
        gfx::image_note_from_cache();
        return true;
    }
    bytes.clear();
    if (known_missing(cached)) return false;
    t_unanswered = false;
    t_provisional = false;
    const bool got = lib::starts_with(url, kAppIcon)   ? load_app_icon(url, bytes)
                     : lib::starts_with(url, kGameTdb) ? load_cover_with_fallbacks(url, bytes)
                     : lib::starts_with(url, kPsnArt)  ? load_psn_art(url, bytes)
                                                       : fetch(url, bytes);
    if (!got) {
        if (!t_unanswered && (lib::starts_with(url, kGameTdb) || lib::starts_with(url, "http"))) {
            lib::make_dirs(covers_dir());
            lib::write_file_atomic(missing_path(cached), std::to_string((long long)time(nullptr)) + "\n");
        }
        return false;
    }
    int w = 0, h = 0;
    if (bytes.size() > 3 && (uint8_t)bytes[0] == 0xFF && (uint8_t)bytes[1] == 0xD8 &&
        gfx::image_dimensions(bytes, w, h) && w > 0 && h > 0 && w <= cached_size() && h <= cached_size()) {
        lib::make_dirs(covers_dir());
        lib::write_file_atomic(cached, bytes);
        if (t_provisional) note_provisional(cached);
        return true;
    }
    gfx::Image image;
    if (gfx::decode_image(bytes, image, cached_size(), cached_size())) {
        std::string jpeg;
        if (gfx::encode_jpeg(image, 88, jpeg, kTransparentCoverMatte)) {
            lib::make_dirs(covers_dir());
            lib::write_file_atomic(cached, jpeg);
            if (t_provisional) note_provisional(cached);
            bytes = std::move(jpeg);
        }
    }
    return true;
}

constexpr const char* kShotPrefix = "shot:";
constexpr const char* kThumbPrefix = "thumb:";
constexpr const char* kPackagePicture = "pkg:";
constexpr uint64_t kBackgroundPiece = 256 * 1024;
std::string shots_dir() { return lib::join_path(pal::storage().data_root(), "Screenshots"); }

bool load_package_background(const std::string& url, std::string& png) {
    RemotePackage package(url, kBackgroundPiece);
    std::string problem;
    if (package.open() &&
        content::backend().package_background(
            [&package](uint64_t offset, size_t size, uint8_t* out) { return package.read(offset, size, out); }, package.size(),
            &png, problem))
        return true;
    LOG("covers: no background from %s: %s", url.c_str(),
        problem.empty() ? "the server did not answer a range request" : problem.c_str());
    return false;
}

std::string full_path(const std::string& picture) {
    char name[32];
    snprintf(name, sizeof name, "%016llx.jpg", (unsigned long long)fnv1a(picture));
    return lib::join_path(shots_dir(), name);
}
std::string thumb_path(const std::string& picture, int w, int h) {
    char name[48];
    snprintf(name, sizeof name, "%016llx-%dx%d.jpg", (unsigned long long)fnv1a(picture), w, h);
    return lib::join_path(shots_dir(), name);
}

bool fetch_picture(const std::string& picture, std::string& bytes) {
    if (lib::starts_with(picture, kPackagePicture)) return load_package_background(picture.substr(strlen(kPackagePicture)), bytes);
    return lib::is_web_url(picture) && fetch(picture, bytes);
}

bool full_picture(const std::string& picture, std::string& bytes) {
    const std::string cached = full_path(picture);
    if (lib::read_file(cached, bytes, 16 * 1024 * 1024) && !bytes.empty()) {
        gfx::image_note_from_cache();
        return true;
    }
    if (pal::memory().low()) {
        LOG("covers: not loading a full-size picture now: %s", pal::system().memory_report().c_str());
        return false;
    }
    if (!fetch_picture(picture, bytes)) return false;
    gfx::Image image;
    if (!gfx::decode_image(bytes, image, kShotWidth, kShotHeight)) return false;
    if (image.w < kShotWidth && image.h < kShotHeight) image = gfx::fit_image(image, kShotWidth, kShotHeight);
    std::string jpeg;
    if (!gfx::encode_jpeg(image, 85, jpeg)) return false;
    lib::make_dirs(shots_dir());
    lib::write_file_atomic(cached, jpeg);
    bytes = std::move(jpeg);
    return true;
}

bool load_shot(const std::string& source, std::string& bytes) { return full_picture(source.substr(strlen(kShotPrefix)), bytes); }

bool parse_thumb(const std::string& source, int& w, int& h, std::string& picture) {
    if (!lib::starts_with(source, kThumbPrefix)) return false;
    const size_t at = strlen(kThumbPrefix), x = source.find('x', at), colon = source.find(':', at);
    if (x == std::string::npos || colon == std::string::npos || x > colon) return false;
    w = atoi(source.c_str() + at);
    h = atoi(source.c_str() + x + 1);
    picture = source.substr(colon + 1);
    return w > 0 && h > 0 && w <= kShotWidth && h <= kShotHeight;
}

bool load_thumb(const std::string& source, std::string& bytes) {
    int w = 0, h = 0;
    std::string picture;
    if (!parse_thumb(source, w, h, picture)) return false;
    const std::string cached = thumb_path(picture, w, h);
    if (lib::read_file(cached, bytes, 4 * 1024 * 1024) && !bytes.empty()) {
        gfx::image_note_from_cache();
        return true;
    }
    if (lib::starts_with(picture, kPackagePicture) && pal::memory().low()) {
        LOG("covers: not making a background thumbnail now: %s", pal::system().memory_report().c_str());
        return false;
    }
    std::string original;
    if (!lib::read_file(full_path(picture), original, 16 * 1024 * 1024) && !fetch_picture(picture, original)) return false;
    gfx::Image image;
    if (!gfx::decode_image(original, image, w * 2, h * 2)) return false;
    std::string jpeg;
    if (!gfx::encode_jpeg(gfx::cover_image(image, w, h), 80, jpeg)) return false;
    lib::make_dirs(shots_dir());
    lib::write_file_atomic(cached, jpeg);
    bytes = std::move(jpeg);
    return true;
}

}

std::string screenshot_source(const std::string& picture) { return picture.empty() ? "" : kShotPrefix + picture; }

std::string thumbnail_source(const std::string& picture, int w, int h) {
    if (picture.empty()) return "";
    return kThumbPrefix + std::to_string(w) + "x" + std::to_string(h) + ":" + picture;
}

void forget_full_pictures() { gfx::images_forget(kShotPrefix); }

bool cover_cached(const std::string& source) {
    if (!lib::starts_with(source, kPrefix)) return false;
    const std::string url = source.substr(strlen(kPrefix)), cached = cover_cache_path(cache_key(url));
    return lib::file_exists(cached);
}

bool cache_picture(const std::string& source) {
    std::string bytes;
    if (lib::starts_with(source, kPrefix)) {
        const std::string cached = cover_cache_path(cache_key(source.substr(strlen(kPrefix))));
        if (lib::file_exists(cached) || known_missing(cached)) return true;
        return load(source, bytes);
    }
    int w = 0, h = 0;
    std::string picture;
    if (parse_thumb(source, w, h, picture)) {
        if (lib::file_exists(thumb_path(picture, w, h))) return true;
        return load_thumb(source, bytes);
    }
    return false;
}

bool package_has_background(const std::string& url) {
    if (!lib::is_web_url(url)) return false;
    RemotePackage package(url, kBackgroundPiece);
    std::string problem;
    const bool found = package.open() &&
        content::backend().package_background(
            [&package](uint64_t offset, size_t size, uint8_t* out) { return package.read(offset, size, out); }, package.size(),
            nullptr, problem);
    if (!found) LOG("covers: %s: %s", url.c_str(), problem.empty() ? "the server did not answer a range request" : problem.c_str());
    return found;
}

std::string cover_cache_path(const std::string& cover_url) {
    char name[32];
    snprintf(name, sizeof name, "%016llx.jpg", (unsigned long long)fnv1a(cover_url));
    return lib::join_path(covers_dir(), name);
}


gfx::LocalResult local_cover(const std::string& source, std::string& bytes) {
    const std::string cached = cover_cache_path(cache_key(source.substr(strlen(kPrefix))));
    if (lib::read_file(cached, bytes, 8 * 1024 * 1024) && !bytes.empty()) {
        return gfx::LocalResult::Found;
    }
    bytes.clear();
    if (known_missing(cached)) return gfx::LocalResult::Missing;
    return gfx::LocalResult::NotLocal;
}

gfx::LocalResult local_thumb(const std::string& source, std::string& bytes) {
    int w = 0, h = 0;
    std::string picture;
    if (!parse_thumb(source, w, h, picture)) return gfx::LocalResult::NotLocal;
    if (lib::read_file(thumb_path(picture, w, h), bytes, 4 * 1024 * 1024) && !bytes.empty())
        return gfx::LocalResult::Found;
    return gfx::LocalResult::NotLocal;
}

gfx::LocalResult local_shot(const std::string& source, std::string& bytes) {
    if (lib::read_file(full_path(source.substr(strlen(kShotPrefix))), bytes, 16 * 1024 * 1024) && !bytes.empty())
        return gfx::LocalResult::Found;
    return gfx::LocalResult::NotLocal;
}

void sweep_provisional_covers() {
    lib::run_async([] {
        std::lock_guard<std::mutex> hold(g_provisional_lock);
        std::string list;
        if (!lib::read_file(provisional_list(), list, 1024 * 1024) || list.empty()) return;
        const int64_t now = (int64_t)time(nullptr);
        const std::string dir = covers_dir(), sized_dir = lib::join_path(dir, "sized");
        std::string kept;
        std::vector<std::string> due;
        for (const std::string& line : lib::split(list, '\n')) {
            const size_t space = line.find(' ');
            if (space == std::string::npos || space == 0) continue;
            if (line.find_first_not_of("0123456789") != space) continue;
            const int64_t at = strtoll(line.c_str(), nullptr, 10);
            const std::string name = line.substr(space + 1);
            if (name.empty() || name[0] == '.' || name.find('/') != std::string::npos ||
                name.find('\\') != std::string::npos || name.find(' ') != std::string::npos)
                continue;
            if (at > 0 && now >= at && now - at < kRetryProvisional) kept += line + "\n";
            else due.push_back(name);
        }
        if (due.empty()) return;
        std::vector<lib::DirEntry> sized;
        lib::list_dir(sized_dir, sized, false);
        for (const std::string& name : due) {
            lib::remove_file(lib::join_path(dir, name));
            const std::string base = name.substr(0, name.rfind('.')) + "_";
            for (const auto& k : sized)
                if (lib::starts_with(k.name, base)) lib::remove_file(lib::join_path(sized_dir, k.name));
        }
        if (kept.empty()) lib::remove_file(provisional_list());
        else lib::write_file_atomic(provisional_list(), kept);
        LOG("covers: %d stand-in covers will be asked for again", (int)due.size());
    }, 0);
}

void covers_init() {
    lib::make_dirs(covers_dir());
    gfx::image_set_fetcher([](const std::string& url, std::string& bytes) {
        lib::HttpResponse response = lib::http_request(picture_request(url));
        if (!response.ok()) return false;
        bytes = std::move(response.body);
        return true;
    });
    sweep_provisional_covers();
    gfx::preview_set_file(lib::join_path(covers_dir(), "previews.bin"));
    gfx::image_register_prefix_loader(kPrefix, load);
    gfx::image_register_local_loader(kPrefix, local_cover);
    gfx::image_register_sized_cache(kPrefix, [](const std::string& source) {
        const std::string cached = cover_cache_path(cache_key(source.substr(strlen(kPrefix))));
        std::string name = lib::file_name(cached);
        const size_t dot = name.rfind('.');
        if (dot != std::string::npos) name.erase(dot);
        return lib::join_path(lib::join_path(covers_dir(), "sized"), name);
    });
    gfx::image_register_local_loader(kShotPrefix, local_shot);
    gfx::image_register_local_loader(kThumbPrefix, local_thumb);
    gfx::image_register_prefix_loader(kShotPrefix, load_shot);
    gfx::image_register_prefix_loader(kThumbPrefix, load_thumb);
}

std::string cover_source(const std::string& cover_url) { return cover_url.empty() ? "" : kPrefix + cover_url; }

std::string cover_source(const Item& item) {
    const content::Capabilities& caps = content::backend().caps();
    if (item.cover_url.empty() && (item.category == Category::Avatars || item.category == Category::Themes) &&
        lib::is_web_url(item.url))
        return std::string(kPrefix) + kPsnArt + item.url + '\x01' + item.rap + '\x01' + item.title_id;
    if (caps.title_id_covers && item.cover_url.empty() && item.title_id.size() == 9 && item.category != Category::Homebrew)
        return std::string(kPrefix) + kGameTdb + item.title_id + '\x01' + std::to_string((int)item.category) + '\x01' +
               item.region + '\x01' + item.name + '\x01' + item.content_id + '\x01' + item.url;
    if (item.category != Category::Homebrew || item.title_id.empty()) return cover_source(item.cover_url);
    return std::string(kPrefix) + kAppIcon + item.title_id + '\x01' + item.version + '\x01' + item.url + '\x01' + item.cover_url;
}

void index_region_twins(const std::vector<Item>* lists, size_t count) {
    auto twins = std::make_shared<std::vector<RegionTwin>>();
    for (size_t i = 0; i < count; ++i)
        for (const Item& it : lists[i]) {
            if (!takes_region_twin(it.category) || it.content_id.size() != 36 ||
                !lib::starts_with(it.content_id, "UP") || !lib::starts_with(it.title_id, "NP"))
                continue;
            const uint64_t key = twin_key(it.category, it.name);
            if (!key) continue;
            RegionTwin twin{key, {}};
            memcpy(twin.content_id, it.content_id.data(), sizeof twin.content_id);
            twins->push_back(twin);
        }
    std::stable_sort(twins->begin(), twins->end(), [](const RegionTwin& a, const RegionTwin& b) { return a.key < b.key; });
    twins->erase(std::unique(twins->begin(), twins->end(),
                             [](const RegionTwin& a, const RegionTwin& b) { return a.key == b.key; }),
                 twins->end());
    twins->shrink_to_fit();
    LOG("covers: %zu US titles can lend their cover to another region (%zu KB)", twins->size(),
        twins->size() * sizeof(RegionTwin) / 1024);
    std::lock_guard<std::mutex> hold(g_twins_lock);
    g_twins = std::move(twins);
}

std::string region_twin(Category c, const std::string& name) {
    std::shared_ptr<const std::vector<RegionTwin>> twins;
    {
        std::lock_guard<std::mutex> hold(g_twins_lock);
        twins = g_twins;
    }
    const uint64_t key = twin_key(c, name);
    if (!twins || !key) return "";
    const auto at = std::lower_bound(twins->begin(), twins->end(), key,
                                     [](const RegionTwin& t, uint64_t k) { return t.key < k; });
    if (at == twins->end() || at->key != key) return "";
    return std::string(at->content_id, sizeof at->content_id);
}

}
