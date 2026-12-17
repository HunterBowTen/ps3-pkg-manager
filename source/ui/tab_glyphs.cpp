#include "ui/tab_glyphs.h"

#include <string>

#include "ui/tab_glyphs/glyph_png.h"

namespace ui {
namespace {
struct Glyph { const char* name; const tab_glyphs::GlyphPng* data; };
const Glyph kGlyphs[] = {
    {"games", &tab_glyphs::games},
    {"ps1", &tab_glyphs::ps1},
    {"ps2", &tab_glyphs::ps2},
    {"psp", &tab_glyphs::psp},
    {"dlc", &tab_glyphs::dlc},
    {"themes", &tab_glyphs::themes},
    {"avatars", &tab_glyphs::avatars},
    {"demos", &tab_glyphs::demos},
    {"updates", &tab_glyphs::updates},
    {"apps", &tab_glyphs::apps},
    {"tools", &tab_glyphs::tools},
    {"homebrew", &tab_glyphs::homebrew},
    {"emulators", &tab_glyphs::emulators},
    {"downloads", &tab_glyphs::downloads},
    {"settings", &tab_glyphs::settings},
    {"store", &tab_glyphs::store},
};
}

std::string tab_glyph_png(const std::string& name) {
    size_t at = sizeof(kGlyphs) / sizeof(kGlyphs[0]) - 1;
    for (size_t i = 0; i < sizeof(kGlyphs) / sizeof(kGlyphs[0]); ++i)
        if (name == kGlyphs[i].name) at = i;
    return std::string((const char*)kGlyphs[at].data->png, kGlyphs[at].data->size);
}
}
