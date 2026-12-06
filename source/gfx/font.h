#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "gfx/canvas.h"

namespace gfx {

enum class Face {
    Sans,
    SansSemiBold,
    SansBold,
    Pixel,
    Count
};

void set_pixel_text(bool on);
std::string capitals(std::string_view text);

struct FontMetrics {
    int ascent = 0;
    int descent = 0;
    int line_height = 0;
};

bool fonts_init(const std::string& directory, const std::string& system_directory = "");
bool has_glyph(uint32_t cp);
void glyph_cache_hold(bool on);
FontMetrics font_metrics(Face face, int px);

int text_width(Face face, int px, std::string_view text);
int draw_text(Canvas& canvas, Face face, int px, int x, int y, std::string_view text, Color color);
int draw_text_baseline(Canvas& canvas, Face face, int px, int x, int baseline, std::string_view text, Color color);
std::string ellipsize(Face face, int px, std::string_view text, int max_width);
std::vector<std::string> wrap_text(Face face, int px, std::string_view text, int width, int max_lines = 1000);
int draw_wrapped(Canvas& canvas, Face face, int px, int x, int y, int width, std::string_view text, Color color,
                 int max_lines = 1000, int line_height = 0);

}
