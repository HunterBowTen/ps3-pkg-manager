#include <unistd.h>

#include "core/fs.h"
#include "core/worker.h"
#include "gfx/cover_preview.h"
#include "test.h"

namespace {

void settle() {
    for (int i = 0; i < 300; ++i) {
        lib::run_completions();
        usleep(1000);
    }
}

gfx::Image two_colour_cover(int w, int h) {
    gfx::Image img;
    img.w = w;
    img.h = h;
    img.px.resize((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) img.px[(size_t)y * w + x] = y < h / 2 ? 0xFFFF0000u : 0xFF0000FFu;
    return img;
}

}

TEST(cover_preview_is_remembered_and_blurred) {
    gfx::preview_reset();
    CHECK(gfx::preview_get("cover:a") == nullptr);
    gfx::preview_note("cover:a", two_colour_cover(240, 340));
    const gfx::Image* p = gfx::preview_get("cover:a");
    CHECK(p != nullptr);
    if (!p) return;
    CHECK(p->w == gfx::kPreviewW * 4 && p->h == gfx::kPreviewH * 4);
    const uint32_t top = p->px.front(), bottom = p->px.back(), middle = p->px[(size_t)(p->h / 2) * p->w];
    CHECK(((top >> 16) & 255) > 200 && (top & 255) < 40);
    CHECK(((bottom >> 16) & 255) < 40 && (bottom & 255) > 200);
    CHECK(((middle >> 16) & 255) > 40 && (middle & 255) > 40);
    CHECK(gfx::preview_get("cover:b") == nullptr);
    gfx::preview_reset();
}

TEST(cover_previews_are_kept_in_their_file) {
    gfx::preview_reset();
    lib::workers_start(2);
    const std::string path = lib::join_path(lib::join_path(test::temp_dir(), "previews"), "previews.bin");
    gfx::preview_set_file(path);
    settle();
    for (int i = 0; i < 40; ++i) gfx::preview_note("cover:" + std::to_string(i), two_colour_cover(60, 80));
    settle();
    gfx::preview_reset();
    CHECK(gfx::preview_get("cover:3") == nullptr);
    gfx::preview_set_file(path);
    settle();
    CHECK(gfx::preview_get("cover:3") != nullptr);
    CHECK(gfx::preview_get("cover:31") != nullptr);
    CHECK(gfx::preview_get("cover:other") == nullptr);
    std::string bytes;
    CHECK(lib::read_file(path, bytes));
    CHECK(bytes.size() % 104 == 0);
    CHECK(lib::write_file_atomic(path, bytes + std::string(50, '\x7f')));
    gfx::preview_reset();
    gfx::preview_set_file(path);
    settle();
    CHECK(gfx::preview_get("cover:0") != nullptr);
    gfx::preview_reset();
    lib::workers_stop();
}
