#include <stdio.h>

#include <string>

#include "gfx/font.h"
#include "test.h"

TEST(wrap_cuts_a_word_wider_than_the_line_on_any_line) {
    if (!gfx::fonts_init("third_party/fonts")) {
        printf("    no fonts in third_party/fonts: skipped\n");
        return;
    }
    const int width = 200, px = 24;
    const std::string wide(48, 'W');
    for (const std::string& text : {wide + " 15", "Edition " + wide + " 15", wide, "A " + wide}) {
        const auto lines = gfx::wrap_text(gfx::Face::SansBold, px, text, width, 3);
        CHECK(!lines.empty());
        for (const std::string& line : lines) {
            const int w = gfx::text_width(gfx::Face::SansBold, px, line);
            if (w > width) printf("    \"%s\" -> \"%s\" is %d px wide (max %d)\n", text.c_str(), line.c_str(), w, width);
            CHECK(w <= width);
        }
    }
    const auto plain = gfx::wrap_text(gfx::Face::SansBold, px, "Synthetic Game 00015", width, 3);
    CHECK(plain.size() >= 2 && plain[0].find("\xE2\x80\xA6") == std::string::npos);
}
