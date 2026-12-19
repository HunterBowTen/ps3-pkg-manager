#include "gfx/font.h"
#include "gfx/draw_stats.h"

#include <math.h>
#include <pthread.h>

#include <memory>
#include <mutex>
#include <unordered_map>

#include "core/light_mutex.h"

#include "core/fs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/text.h"
#include "core/worker.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"

namespace gfx {

namespace {

struct FontFile {
    std::string data;
    stbtt_fontinfo info{};
    bool ok = false;
};

struct Glyph {
    int advance = 0;
    int x0 = 0, y0 = 0, w = 0, h = 0;
    std::vector<uint8_t> mask;
    bool rendered = false;
};

const char* kFiles[(int)Face::Count] = {
    "NotoSans-Regular.ttf", "NotoSans-SemiBold.ttf", "NotoSans-Bold.ttf",
};

FontFile g_fonts[(int)Face::Count];
std::string g_font_dir;

struct Fallback {
    const char* file;
    bool system;
    FontFile font;
    bool tried = false, loading = false;
};
std::string g_system_font_dir;
enum {
    kJapanese,
    kKorean,
    kChineseSimplified,
    kChineseTraditional,
    kSystemJapanese,
    kSystemKorean,
    kSystemChinese,
    kFallbacks
};
Fallback g_cjk[kFallbacks] = {{"NotoSansJP-Subset.otf", false, {}},  {"NotoSansKR-Subset.otf", false, {}},
                              {"NotoSansSC-Subset.otf", false, {}},  {"NotoSansTC-Subset.otf", false, {}},
                              {"SCE-PS3-NR-R-JPN.TTF", true, {}},    {"SCE-PS3-YG-R-KOR.TTF", true, {}},
                              {"SCE-PS3-DH-R-CGB.TTF", true, {}}};

lib::LightMutex g_lock;
std::atomic<int32_t> g_layout_revision{0};
uint32_t g_font_session = 0;

void read_fallback(int i, const std::string& path, uint32_t session) {
    std::string data;
    const bool read = lib::read_file(path, data);
    std::lock_guard<lib::LightMutex> lock(g_lock);
    Fallback& f = g_cjk[i];
    if (session != g_font_session || f.tried) return;
    f.loading = false;
    f.tried = true;
    f.font.data = std::move(data);
    f.font.ok = read && stbtt_InitFont(&f.font.info, (const unsigned char*)f.font.data.data(), 0) != 0;
    if (f.system) ++g_layout_revision;
    LOG("font: %s %s in the background (%zu KB)", f.file, f.font.ok ? "loaded" : "missing", f.font.data.size() / 1024);
}

void load_fallback(Fallback& f) {
    f.tried = true;
    const std::string& dir = f.system ? g_system_font_dir : g_font_dir;
    if (dir.empty()) return;
    if (lib::read_file(lib::join_path(dir, f.file), f.font.data))
        f.font.ok = stbtt_InitFont(&f.font.info, (const unsigned char*)f.font.data.data(), 0) != 0;
    LOG("font: %s %s on first use (%zu KB)", f.file, f.font.ok ? "loaded" : "missing", f.font.data.size() / 1024);
}

int preferred_fallback() {
    const std::string& lang = lib::language();
    if (lang == "ko") return kKorean;
    if (lang == "zh-Hans") return kChineseSimplified;
    if (lang == "zh-Hant") return kChineseTraditional;
    return kJapanese;
}

bool hangul(uint32_t cp) {
    return (cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x3130 && cp <= 0x318F) || (cp >= 0xA960 && cp <= 0xA97F) ||
           (cp >= 0xAC00 && cp <= 0xD7FF);
}

const FontFile* try_fallback(int i, uint32_t cp, int& glyph_index) {
    Fallback& f = g_cjk[i];
    if (!f.tried && f.system && !g_system_font_dir.empty()) {
        if (!f.loading) {
            f.loading = true;
            lib::run_async([i, path = lib::join_path(g_system_font_dir, f.file), session = g_font_session] {
                read_fallback(i, path, session);
            }, 0);
        }
        glyph_index = -1;
        return nullptr;
    }
    if (!f.tried) load_fallback(f);
    if (f.font.ok && (glyph_index = stbtt_FindGlyphIndex(&f.font.info, (int)cp)) != 0) return &f.font;
    return nullptr;
}

const FontFile* fallback_for(uint32_t cp, int preferred, int& glyph_index) {
    if (const FontFile* f = try_fallback(preferred, cp, glyph_index)) return f;
    for (int i = kJapanese; i <= kChineseTraditional; ++i)
        if (i != preferred)
            if (const FontFile* f = try_fallback(i, cp, glyph_index)) return f;
    const int korean_first[] = {kSystemKorean, kSystemJapanese, kSystemChinese};
    const int chinese_first[] = {kSystemChinese, kSystemJapanese, kSystemKorean};
    const int japanese_first[] = {kSystemJapanese, kSystemChinese, kSystemKorean};
    const int* order = hangul(cp) || preferred == kKorean                                      ? korean_first
                       : preferred == kChineseSimplified || preferred == kChineseTraditional ? chinese_first
                                                                                              : japanese_first;
    for (int k = 0; k < 3; ++k) {
        if (const FontFile* f = try_fallback(order[k], cp, glyph_index)) return f;
        if (glyph_index < 0) break;
    }
    return nullptr;
}
std::unordered_map<uint64_t, Glyph> g_glyphs;
std::unordered_map<uint64_t, int> g_kerning;
int g_glyph_holds = 0;

const FontFile* font_for(Face face, uint32_t cp, int preferred, int& glyph_index) {
    const Face order[] = {face, Face::Sans};
    for (Face f : order) {
        const FontFile& font = g_fonts[(int)f];
        if (!font.ok) continue;
        glyph_index = stbtt_FindGlyphIndex(&font.info, (int)cp);
        if (glyph_index) return &font;
    }
    if (cp >= 0x2000) {
        if (const FontFile* f = fallback_for(cp, preferred, glyph_index)) return f;
        if (glyph_index < 0) return nullptr;
    }
    const FontFile& font = g_fonts[(int)face].ok ? g_fonts[(int)face] : g_fonts[0];
    glyph_index = 0;
    return font.ok ? &font : nullptr;
}

uint64_t key(Face face, int px, int preferred, uint32_t cp) {
    return ((uint64_t)face << 56) | ((uint64_t)px << 32) | ((uint64_t)preferred << 24) | cp;
}

Glyph& glyph(Face face, int px, uint32_t cp, bool need_bitmap) {
    if (g_glyphs.size() > 12000 && g_glyph_holds == 0) g_glyphs.clear();
    const int preferred = cp >= 0x2000 ? preferred_fallback() : kJapanese;
    Glyph& g = g_glyphs[key(face, px, preferred, cp)];
    if (g.advance == 0 && !g.rendered) {
        int index = 0;
        const FontFile* font = font_for(face, cp, preferred, index);
        if (index < 0) {
            static Glyph pending;
            pending.advance = px;
            return pending;
        }
        if (font) {
            const float scale = stbtt_ScaleForMappingEmToPixels(&font->info, (float)px);
            int advance = 0, lsb = 0;
            stbtt_GetGlyphHMetrics(&font->info, index, &advance, &lsb);
            g.advance = (int)lroundf(advance * scale);
            if (g.advance == 0) g.advance = -1;
        }
    }
    if (need_bitmap && !g.rendered) {
        g.rendered = true;
        int index = 0;
        const FontFile* font = font_for(face, cp, preferred, index);
        if (font && cp > 32) {
            const float scale = stbtt_ScaleForMappingEmToPixels(&font->info, (float)px);
            int x0, y0, x1, y1;
            stbtt_GetGlyphBitmapBox(&font->info, index, scale, scale, &x0, &y0, &x1, &y1);
            g.x0 = x0;
            g.y0 = y0;
            g.w = x1 - x0;
            g.h = y1 - y0;
            if (g.w > 0 && g.h > 0) {
                g.mask.resize((size_t)g.w * g.h);
                stbtt_MakeGlyphBitmap(&font->info, g.mask.data(), g.w, g.h, g.w, scale, scale, index);
            }
        }
    }
    return g;
}

int kern(Face face, int px, uint32_t a, uint32_t b) {
    const FontFile& font = g_fonts[(int)face];
    if (!font.ok || a > 0xFFFF || b > 0xFFFF) return 0;
    const uint64_t k = ((uint64_t)face << 60) | ((uint64_t)(px & 0xFFF) << 48) | ((uint64_t)a << 16) | b;
    auto found = g_kerning.find(k);
    if (found != g_kerning.end()) return found->second;
    if (g_kerning.size() > 50000) g_kerning.clear();
    const float scale = stbtt_ScaleForMappingEmToPixels(&font.info, (float)px);
    const int value = (int)lroundf(stbtt_GetCodepointKernAdvance(&font.info, (int)a, (int)b) * scale);
    g_kerning[k] = value;
    return value;
}

int advance_of(const Glyph& g) { return g.advance < 0 ? 0 : g.advance; }

}

void glyph_cache_hold(bool on) {
    g_lock.lock();
    g_glyph_holds += on ? 1 : -1;
    g_lock.unlock();
}

bool has_glyph(uint32_t cp) {
    g_lock.lock();
    int index = 0;
    const FontFile* font = font_for(Face::Sans, cp, preferred_fallback(), index);
    g_lock.unlock();
    return font && index != 0;
}

void fonts_preload_system(const std::string& language) {
    std::vector<int> wanted = {kJapanese, kKorean, kChineseSimplified, kChineseTraditional};
    if (language == "ja") wanted.push_back(kSystemJapanese);
    else if (language == "ko") wanted.push_back(kSystemKorean);
    else if (language == "zh-Hans" || language == "zh-Hant") wanted.push_back(kSystemChinese);
    for (int i : wanted) {
        g_lock.lock();
        Fallback& f = g_cjk[i];
        const std::string& dir = f.system ? g_system_font_dir : g_font_dir;
        const bool start = !dir.empty() && !f.tried && !f.loading;
        if (start) f.loading = true;
        const auto session = g_font_session;
        const std::string path = lib::join_path(dir, f.file);
        g_lock.unlock();
        if (start) read_fallback(i, path, session);
    }
}

bool fonts_init(const std::string& directory, const std::string& system_directory) {
    bool all = true;
    size_t bytes = 0;
    g_lock.lock();
    ++g_font_session;
    ++g_layout_revision;
    g_font_dir = directory;
    g_system_font_dir = system_directory;
    for (Fallback& f : g_cjk) {
        f.font = FontFile{};
        f.tried = f.loading = false;
    }
    g_glyphs.clear();
    g_kerning.clear();
    g_lock.unlock();
    for (int i = 0; i < (int)Face::Count; ++i) {
        FontFile& f = g_fonts[i];
        const std::string path = lib::join_path(directory, kFiles[i]);
        if (!lib::read_file(path, f.data)) {
            LOG("font missing: %s", kFiles[i]);
            all = false;
            continue;
        }
        bytes += f.data.size();
        f.ok = stbtt_InitFont(&f.info, (const unsigned char*)f.data.data(), 0) != 0;
        if (!f.ok) all = false;
    }
    LOG("font: %zu KB of fonts read", bytes / 1024);
    return g_fonts[0].ok && all;
}

namespace {

int real_px(int px) {
    const float s = render_scale();
    return s == 1.f ? px : std::max(1, (int)lroundf(px * s));
}

FontMetrics real_metrics(Face face, int px) {
    const FontFile& f = g_fonts[(int)face].ok ? g_fonts[(int)face] : g_fonts[0];
    FontMetrics m;
    if (!f.ok) return m;
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&f.info, &ascent, &descent, &gap);
    const float scale = stbtt_ScaleForMappingEmToPixels(&f.info, (float)px);
    m.ascent = (int)ceilf(ascent * scale);
    m.descent = (int)ceilf(-descent * scale);
    m.line_height = m.ascent + m.descent + (int)lroundf(gap * scale);
    return m;
}

int to_logical(int v) {
    const float s = render_scale();
    return s == 1.f ? v : (int)lroundf(v / s);
}

}

FontMetrics font_metrics(Face face, int px) {
    FontMetrics m = real_metrics(face, real_px(px));
    if (render_scale() == 1.f) return m;
    m.ascent = to_logical(m.ascent);
    m.descent = to_logical(m.descent);
    m.line_height = to_logical(m.line_height);
    return m;
}

namespace {

lib::LightMutex g_text_cache_lock;
std::unordered_map<std::string, int> g_widths;
std::unordered_map<std::string, std::string> g_ellipsized;
std::unordered_map<std::string, std::vector<std::string>> g_wrapped;
constexpr size_t kTextCacheMax = 4096;

std::string text_key(Face face, int px, int extra, std::string_view text) {
    const int32_t layout[] = {(int32_t)face, px, extra, (int32_t)lroundf(render_scale() * 1000),
                              g_layout_revision.load(std::memory_order_relaxed)};
    std::string key;
    key.reserve(sizeof layout + text.size());
    key.append(reinterpret_cast<const char*>(layout), sizeof layout);
    key.append(text);
    return key;
}

int measure(Face face, int lpx, std::string_view text);

}

int text_width(Face face, int lpx, std::string_view text) {
    draw_stats::Scope timed(draw_stats::kMeasure);
    const std::string key = text_key(face, lpx, 0, text);
    {
        std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
        auto found = g_widths.find(key);
        if (found != g_widths.end()) return found->second;
    }
    const int width = measure(face, lpx, text);
    std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
    if (g_widths.size() >= kTextCacheMax) g_widths.clear();
    g_widths.emplace(key, width);
    return width;
}

namespace {
int measure(Face face, int lpx, std::string_view text) {
    const int px = real_px(lpx);
    int width = 0;
    uint32_t previous = 0;
    g_lock.lock();
    for (size_t i = 0; i < text.size();) {
        const uint32_t cp = lib::utf8_next(text, i);
        if (previous) width += kern(face, px, previous, cp);
        width += advance_of(glyph(face, px, cp, false));
        previous = cp;
    }
    g_lock.unlock();
    return to_logical(width);
}
}

namespace {

int draw_real(Canvas& canvas, Face face, int px, int x, int baseline, std::string_view text, Color color) {
    const int start = x;
    uint32_t previous = 0;
    const Rect& clip = canvas.clip();
    g_lock.lock();
    for (size_t i = 0; i < text.size();) {
        const uint32_t cp = lib::utf8_next(text, i);
        if (cp == 0xAD) continue;
        if (previous) x += kern(face, px, previous, cp);
        previous = cp;
        if (x > clip.right()) {
            x += advance_of(glyph(face, px, cp, false));
            continue;
        }
        const Glyph& g = glyph(face, px, cp, true);
        if (!g.mask.empty())
            canvas.blend_mask(x + g.x0, baseline + g.y0, g.mask.data(), g.w, g.h, g.w, color,
                              key(face, px, cp >= 0x2000 ? preferred_fallback() : kJapanese, cp));
        x += advance_of(g);
    }
    g_lock.unlock();
    return x - start;
}

}

int draw_text_baseline(Canvas& canvas, Face face, int px, int x, int baseline, std::string_view text, Color color) {
    draw_stats::Scope timed(draw_stats::kText);
    return to_logical(draw_real(canvas, face, real_px(px), canvas.px(x), canvas.px(baseline), text, color));
}

int draw_text(Canvas& canvas, Face face, int px, int x, int y, std::string_view text, Color color) {
    draw_stats::Scope timed(draw_stats::kText);
    const int rp = real_px(px);
    const int baseline = canvas.px(y) + real_metrics(face, rp).ascent;
    return to_logical(draw_real(canvas, face, rp, canvas.px(x), baseline, text, color));
}

std::string ellipsize(Face face, int px, std::string_view text, int max_width) {
    draw_stats::Scope timed(draw_stats::kMeasure);
    if (text_width(face, px, text) <= max_width) return std::string(text);
    const std::string key = text_key(face, px, max_width, text);
    {
        std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
        auto found = g_ellipsized.find(key);
        if (found != g_ellipsized.end()) return found->second;
    }
    const char* dots = "\xE2\x80\xA6";
    const int dots_w = measure(face, px, dots);
    size_t lo = 0, hi = text.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        const size_t bytes = lib::utf8_prefix(text, mid);
        if (measure(face, px, text.substr(0, bytes)) + dots_w <= max_width) lo = mid;
        else hi = mid - 1;
    }
    std::string out = lib::trim(text.substr(0, lib::utf8_prefix(text, lo))) + dots;
    std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
    if (g_ellipsized.size() >= kTextCacheMax) g_ellipsized.clear();
    g_ellipsized.emplace(key, out);
    return out;
}

namespace {

bool cjk(uint32_t cp) {
    return (cp >= 0x3000 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF);
}
bool closing(uint32_t cp) {
    return cp == 0x3001 || cp == 0x3002 || cp == 0x300D || cp == 0x300F || cp == 0xFF09 || cp == 0xFF0C ||
           cp == 0xFF0E || cp == 0x30FC || cp == 0xFF01 || cp == 0xFF1F || cp == 0x3011;
}

struct Token {
    std::string text;
    bool glued = false;
    bool line_break = false;
};

void line_tokens(std::string_view text, std::vector<Token>& out) {
    for (const std::string& word : lib::split(lib::collapse_space(text), ' ')) {
        if (word.empty()) continue;
        bool first = true;
        std::string run;
        size_t i = 0;
        auto flush = [&] {
            if (run.empty()) return;
            out.push_back({run, !first});
            first = false;
            run.clear();
        };
        while (i < word.size()) {
            const size_t start = i;
            const uint32_t cp = lib::utf8_next(word, i);
            const std::string ch = word.substr(start, i - start);
            if (closing(cp) && run.empty() && !out.empty() && !first) {
                out.back().text += ch;
            } else if (cjk(cp) && !closing(cp)) {
                flush();
                run = ch;
                flush();
            } else if (closing(cp)) {
                run += ch;
                flush();
            } else {
                run += ch;
            }
        }
        flush();
    }
}

std::vector<Token> tokens(std::string_view text) {
    std::vector<Token> out;
    int breaks = 0;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const size_t before = out.size();
        line_tokens(text.substr(start, end - start), out);
        if (out.size() != before) breaks = 0;
        if (end == text.size()) break;
        if (!out.empty() && breaks < 2) {
            out.push_back({"", false, true});
            ++breaks;
        }
        start = end + 1;
    }
    while (!out.empty() && out.back().line_break) out.pop_back();
    return out;
}

}

namespace {
std::vector<std::string> wrap_uncached(Face face, int px, std::string_view text, int width, int max_lines);
}

std::vector<std::string> wrap_text(Face face, int px, std::string_view text, int width, int max_lines) {
    draw_stats::Scope timed(draw_stats::kMeasure);
    const std::string key = text_key(face, px, width * 64 + std::min(max_lines, 63), text);
    {
        std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
        auto found = g_wrapped.find(key);
        if (found != g_wrapped.end()) return found->second;
    }
    std::vector<std::string> lines = wrap_uncached(face, px, text, width, max_lines);
    std::lock_guard<lib::LightMutex> lock(g_text_cache_lock);
    if (g_wrapped.size() >= kTextCacheMax / 4) g_wrapped.clear();
    g_wrapped.emplace(key, lines);
    return lines;
}

namespace {
std::vector<std::string> wrap_uncached(Face face, int px, std::string_view text, int width, int max_lines) {
    std::vector<std::string> lines;
    const auto words = tokens(text);
    std::string line;
    const int space = measure(face, px, " ");
    int line_w = 0;
    const auto end_line = [&](size_t next) {
        lines.push_back(width > 0 && line_w > width ? ellipsize(face, px, line, width) : line);
        line.clear();
        line_w = 0;
        if ((int)lines.size() < max_lines) return true;
        std::string rest = lines.back();
        for (size_t j = next; j < words.size(); ++j) {
            if (words[j].line_break) continue;
            if (!rest.empty() && !words[j].glued) rest += ' ';
            rest += words[j].text;
        }
        lines.back() = ellipsize(face, px, rest, width);
        return false;
    };
    for (size_t i = 0; i < words.size(); ++i) {
        if (words[i].line_break) {
            if (!end_line(i + 1)) return lines;
            continue;
        }
        const std::string& word = words[i].text;
        const int gap = words[i].glued ? 0 : space;
        const int ww = measure(face, px, word);
        if (!line.empty() && line_w + gap + ww > width) {
            if (!end_line(i)) return lines;
        }
        if (!line.empty()) {
            if (!words[i].glued) line += ' ';
            line_w += gap;
        }
        line += word;
        line_w += ww;
    }
    if (!line.empty()) lines.push_back(width > 0 ? ellipsize(face, px, line, width) : line);
    return lines;
}
}

int draw_wrapped(Canvas& canvas, Face face, int px, int x, int y, int width, std::string_view text, Color color,
                 int max_lines, int line_height) {
    if (line_height <= 0) line_height = font_metrics(face, px).line_height;
    const auto lines = wrap_text(face, px, text, width, max_lines);
    for (size_t i = 0; i < lines.size(); ++i) draw_text(canvas, face, px, x, y + (int)i * line_height, lines[i], color);
    return (int)lines.size() * line_height;
}

}
