#pragma once
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/font.h"
#include "gfx/image_cache.h"
#include "ui/context.h"
#include "ui/screen.h"
#include "ui/theme.h"

namespace ui {

inline int box_height(int width) { return width * 1255 / 1000; }

void bind_widgets(pal::Clock& clock, pal::System& system, pal::Input& input);

void draw_background(gfx::Canvas& c);
gfx::Color background_at(int y, int height);
void draw_header(gfx::Canvas& c, const Context& ctx, int active);
void draw_footer(gfx::Canvas& c, const Metrics& m, const std::vector<Hint>& hints, App* app = nullptr,
                 const FooterNote& note = {});
int draw_button_glyph(gfx::Canvas& c, uint32_t button, int x, int cy, int size);
void draw_spinner(gfx::Canvas& c, int cx, int cy, int radius);
void draw_loading(gfx::Canvas& c, const Metrics& m, const gfx::Rect& area, const std::string& label);
void draw_message(gfx::Canvas& c, const Metrics& m, const gfx::Rect& area, const std::string& title,
                  const std::string& body, bool error = false);
void draw_progress(gfx::Canvas& c, const gfx::Rect& r, float value, gfx::Color color = 0);
void draw_scrollbar(gfx::Canvas& c, const gfx::Rect& track, int first, int visible, int total);
int draw_chip(gfx::Canvas& c, int x, int y, const std::string& text, gfx::Color fg, gfx::Color bg, int px = 22);
int chip_width(const std::string& text, int px = 22);

void draw_ticker(gfx::Canvas& c, gfx::Face face, int px, int x, int y, int max_w, const std::string& text,
                 gfx::Color color, bool active);
bool tickers_animating();
void note_motion();
bool motion_noted();
void tickers_new_frame();
std::string clock_text();

enum class BoxStyle { PS3, PS1, PS2, PSP };
const char* box_label(BoxStyle style);

void draw_game_box(gfx::Canvas& c, const gfx::Rect& r, const std::string& art, const std::string& title, BoxStyle style,
                   bool shadow = true, const char* tag = nullptr, int art_box_w = 0);

void draw_cover(gfx::Canvas& c, const gfx::Rect& r, const std::string& art, const std::string& title, int art_w = 0,
                int shade = 0, bool over_picture = false, const BoxStyle* stub = nullptr,
                const std::string* homebrew_category = nullptr);
void set_covers_passing(bool on);
bool covers_passing();
const gfx::Image* cover_image(const std::string& art, int w, int h, gfx::Fit fit, bool texture_only = false);
void draw_focus_ring(gfx::Canvas& c, const gfx::Rect& r, int radius);
struct MetaPart {
    std::string text;
    gfx::Color color = 0;
};
int draw_meta_line(gfx::Canvas& c, gfx::Face face, int px, int x, int y, int max_w, const std::vector<MetaPart>& parts);

struct ListNav {
    int index = 0;
    int top = 0;
    bool update(const Input& in, int count, int visible, bool paging = true);
    void clamp(int count, int visible);
};

struct GridNav {
    int index = 0;
    int top_row = 0;
    bool update(const Input& in, int count, int cols, int visible_rows);
    void clamp(int count, int cols, int visible_rows);
};

}
