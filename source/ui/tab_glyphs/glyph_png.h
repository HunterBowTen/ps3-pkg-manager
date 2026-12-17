#pragma once

#include <cstddef>

// One PNG per rail icon: 96 x 96, white, the shape in the alpha channel. Each lives in its own file here.
namespace ui::tab_glyphs {
struct GlyphPng { const unsigned char* png; size_t size; };

extern const GlyphPng games;
extern const GlyphPng ps1;
extern const GlyphPng ps2;
extern const GlyphPng psp;
extern const GlyphPng dlc;
extern const GlyphPng themes;
extern const GlyphPng avatars;
extern const GlyphPng demos;
extern const GlyphPng updates;
extern const GlyphPng apps;
extern const GlyphPng tools;
extern const GlyphPng homebrew;
extern const GlyphPng emulators;
extern const GlyphPng downloads;
extern const GlyphPng settings;
extern const GlyphPng store;
}
