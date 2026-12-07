#include <vector>

#include "gfx/canvas.h"
#include "gfx/draw_list.h"
#include "gfx/font.h"
#include "gfx/image.h"
#include "gfx/raster.h"
#include "test.h"

using gfx::Batch;
using gfx::Canvas;
using gfx::DrawList;
using gfx::Op;
using gfx::Program;
using gfx::Quad;
using gfx::Rect;

namespace {

bool same(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

gfx::Image picture(int w, int h) {
    gfx::Image img;
    img.w = w;
    img.h = h;
    img.px.assign((size_t)w * h, 0xFF336699u);
    return img;
}

}

TEST(draw_list_records_calls) {
    DrawList list;
    Canvas c(list, nullptr, 1920, 1080, 1920, 1080);
    const gfx::Image a = picture(10, 10), b = picture(10, 10);
    c.clear(gfx::rgb(0));
    c.fill({0, 0, 100, 100}, gfx::rgb(0xFF0000));
    c.fill_vgradient({0, 100, 100, 100}, gfx::rgb(0), gfx::rgb(0xFFFFFF));
    c.fill_rounded({0, 0, 100, 100}, 10, gfx::rgb(0xFF0000));
    c.stroke_rounded({0, 0, 100, 100}, 10, 2, gfx::rgb(0xFF0000));
    c.fill_circle(50, 50, 10, gfx::rgb(0xFFFFFF));
    c.draw_image(a, 10, 10);
    c.draw_image(a, 30, 10);
    c.draw_image(b, 50, 10);
    c.draw_image_rounded(a, 10, 40, 4);
    static const uint8_t mask[4] = {255, 128, 64, 0};
    c.blend_mask(5, 5, mask, 2, 2, 2, gfx::rgb(0xFFFFFF));
    c.blend_mask(9, 5, mask, 2, 2, 2, gfx::rgb(0xFFFFFF));

    const auto& q = list.quads();
    const auto& bt = list.batches();
    CHECK(q.size() == 12);
    if (q.size() != 12) return;
    CHECK(q[0].op == Op::Clear && q[0].program == Program::Solid);
    CHECK(q[1].op == Op::Fill && same(q[1].r, {0, 0, 100, 100}) && q[1].color == gfx::rgb(0xFF0000));
    CHECK(q[2].op == Op::Gradient && q[2].color2 == gfx::rgb(0xFFFFFF));
    CHECK(q[3].op == Op::RoundedFill && q[3].i[0] == 10 && q[3].program == Program::Shape);
    CHECK(q[4].op == Op::RoundedStroke && q[4].i[0] == 10 && q[4].i[1] == 2);
    CHECK(q[5].op == Op::Circle && q[5].i[0] == 50 && q[5].i[2] == 10 && same(q[5].r, {40, 40, 21, 21}));
    CHECK(q[6].op == Op::Image && q[6].image == &a && q[6].program == Program::Textured && same(q[6].r, {10, 10, 10, 10}));
    CHECK(q[9].op == Op::ImageRounded && q[9].i[0] == 4);
    CHECK(q[10].op == Op::Glyph && q[10].mask == mask && q[10].program == Program::Text && q[10].i[0] == 2);

    CHECK(bt.size() == 6);
    if (bt.size() != 6) return;
    CHECK(bt[0].program == Program::Solid && bt[0].first == 0 && bt[0].count == 3);
    CHECK(bt[1].program == Program::Shape && bt[1].first == 3 && bt[1].count == 3);
    CHECK(bt[2].program == Program::Textured && bt[2].image == &a && bt[2].count == 2);
    CHECK(bt[3].program == Program::Textured && bt[3].image == &b && bt[3].count == 1);
    CHECK(bt[4].program == Program::Shape && bt[4].image == &a && bt[4].count == 1);
    CHECK(bt[5].program == Program::Text && bt[5].count == 2);
    for (const Batch& b : bt) CHECK(same(b.clip, {0, 0, 1920, 1080}));
}

TEST(draw_list_clip_push_pop) {
    DrawList list;
    Canvas c(list, nullptr, 1280, 720, 1920, 1080);
    c.fill({0, 0, 300, 300}, gfx::rgb(1));
    c.push_clip({0, 0, 960, 540});
    CHECK(same(c.clip(), {0, 0, 640, 360}));
    c.fill({0, 0, 300, 300}, gfx::rgb(2));
    c.fill({0, 0, 300, 300}, gfx::rgb(3));
    c.pop_clip();
    c.fill({0, 0, 300, 300}, gfx::rgb(4));
    const auto& bt = list.batches();
    CHECK(bt.size() == 3);
    if (bt.size() != 3) return;
    CHECK(same(bt[0].clip, {0, 0, 1280, 720}) && bt[0].count == 1);
    CHECK(same(bt[1].clip, {0, 0, 640, 360}) && bt[1].count == 2);
    CHECK(same(bt[2].clip, {0, 0, 1280, 720}) && bt[2].count == 1);
    CHECK(same(list.quads()[1].r, {0, 0, 200, 200}));
    list.reset(100, 100, 100, 100);
    CHECK(list.quads().empty() && list.batches().empty() && same(list.clip(), {0, 0, 100, 100}));
}

TEST(draw_list_clip_edge_cases) {
    DrawList list;
    Canvas c(list, nullptr, 1920, 1080, 1920, 1080);
    c.push_clip({100, 100, 400, 400});
    c.push_clip({300, 300, 400, 400});
    CHECK(same(c.clip(), {300, 300, 200, 200}));
    c.fill({0, 0, 1920, 1080}, gfx::rgb(1));
    c.fill({0, 0, 50, 50}, gfx::rgb(2));
    c.fill_circle(0, 0, 10, gfx::rgb(3));
    c.line(0, 0, 10, 10, 2, gfx::rgb(3));
    c.push_clip({0, 0, 10, 10});
    CHECK(c.clip().empty());
    c.fill({0, 0, 1920, 1080}, gfx::rgb(4));
    static const uint8_t m[1] = {255};
    c.blend_mask(0, 0, m, 1, 1, 1, gfx::rgb(5));
    c.clear(gfx::rgb(6));
    c.pop_clip();
    c.pop_clip();
    c.pop_clip();
    c.pop_clip();
    CHECK(same(c.clip(), {0, 0, 1920, 1080}));
    c.fill({10, 10, 0, 20}, gfx::rgb(7));
    c.fill({10, 10, 20, 20}, gfx::with_alpha(gfx::rgb(7), 0));
    c.fill_rounded({10, 10, -5, 20}, 4, gfx::rgb(7));
    const gfx::Image none;
    c.draw_image(none, 0, 0);
    const gfx::Image img = picture(4, 4);
    c.draw_image(img, 0, 0, 0);
    c.draw_image(img, 1919, 1079);
    c.draw_image(img, 1920, 1080);
    c.push_clip({200, 0, 100, 100});
    c.stroke_rounded({190, 0, 5, 50}, 0, 20, gfx::rgb(8));
    c.pop_clip();
    const auto& q = list.quads();
    CHECK(q.size() == 4);
    if (q.size() != 4) return;
    CHECK(q[0].color == gfx::rgb(1) && same(list.clips()[q[0].clip], {300, 300, 200, 200}));
    CHECK(q[1].op == Op::Clear && q[1].clip == 0);
    CHECK(q[2].op == Op::Image && same(q[2].r, {1919, 1079, 4, 4}));
    CHECK(q[3].op == Op::RoundedStroke);
}

TEST(draw_list_pixels_flushes_in_order) {
    std::vector<uint32_t> px(16 * 16, 0xFF000000u);
    DrawList list;
    gfx::SoftwareBackend backend;
    backend.set_target(px.data(), 16, 16);
    {
        Canvas c(list, &backend, 16, 16, 16, 16);
        c.fill({0, 0, 16, 16}, gfx::rgb(0x0000FF));
        CHECK(px[0] == 0xFF000000u);
        uint32_t* p = c.pixels();
        CHECK(p == px.data() && px[0] == gfx::rgb(0x0000FF));
        p[0] = gfx::rgb(0x00FF00);
        c.fill({8, 8, 8, 8}, gfx::rgb(0xFF0000));
    }
    CHECK(px[0] == gfx::rgb(0x00FF00));
    CHECK(px[15 * 16 + 15] == gfx::rgb(0xFF0000));
    CHECK(px[7] == gfx::rgb(0x0000FF));
}

TEST(draw_list_immediate_canvas) {
    std::vector<uint32_t> px(8 * 8, 0xFF000000u);
    Canvas c(px.data(), 8, 8, 8, 8);
    c.fill({0, 0, 4, 4}, gfx::rgb(0xFFFFFF));
    CHECK(px[0] == gfx::rgb(0xFFFFFF) && px[63] == 0xFF000000u);
    CHECK(c.list().quads().empty());
    c.push_clip({4, 4, 4, 4});
    c.fill({0, 0, 8, 8}, gfx::rgb(0x00FF00));
    CHECK(px[0] == gfx::rgb(0xFFFFFF) && px[63] == gfx::rgb(0x00FF00));
}

TEST(draw_list_software_textures) {
    gfx::SoftwareBackend backend;
    const gfx::Image img = picture(4, 4);
    const gfx::TextureId id = backend.upload(img);
    CHECK(id != gfx::kNoTexture && backend.texture(id) && backend.texture(id)->w == 4);
    std::vector<uint32_t> px(8 * 8, 0xFF000000u);
    backend.set_target(px.data(), 8, 8);
    DrawList list;
    list.reset(8, 8, 8, 8);
    Quad q;
    q.op = Op::Image;
    q.tex = id;
    q.r = {2, 2, 4, 4};
    q.i[0] = 255;
    CHECK(list.add(q, q.r));
    backend.render(list);
    CHECK(px[2 * 8 + 2] == 0xFF336699u && px[0] == 0xFF000000u);
    backend.release(id);
    CHECK(!backend.texture(id));
    CHECK(backend.upload(img) == id);
}

TEST(draw_list_quad_vertices) {
    Quad q;
    q.op = Op::RoundedStroke;
    q.r = {10, 20, 100, 50};
    q.color = 0x80FF0000u;
    q.i[0] = 12;
    q.i[1] = 3;
    gfx::Vertex v[4];
    gfx::quad_vertices(q, v);
    CHECK(v[0].x == 10 && v[0].y == 20 && v[2].x == 110 && v[2].y == 70);
    CHECK(v[1].u == 1 && v[1].v == 0 && v[3].u == 0 && v[3].v == 1);
    CHECK(v[0].rgba[0] == 0x80 && v[0].rgba[1] == 0 && v[0].rgba[2] == 0 && v[0].rgba[3] == 0x80);
    q.op = Op::Image;
    q.i[0] = 51;
    gfx::quad_vertices(q, v);
    CHECK(v[0].rgba[0] == 51 && v[0].rgba[3] == 51 && v[3].rgba[1] == 51);
    q.op = Op::Gradient;
    q.color = gfx::rgb(0xFF0000);
    q.color2 = gfx::rgb(0x0000FF);
    gfx::quad_vertices(q, v);
    CHECK(v[1].rgba[0] == 255 && v[1].rgba[2] == 0 && v[2].rgba[0] == 0 && v[2].rgba[2] == 255);
}

TEST(draw_list_reorder_merges_only_quads_that_overlap_nothing_between) {
    auto quad = [](gfx::Op op, gfx::Rect r, gfx::TextureId tex) {
        gfx::Quad q;
        q.op = op;
        q.r = r;
        q.tex = tex;
        q.color = 0xFFFFFFFFu;
        return q;
    };
    for (bool reorder : {false, true}) {
        gfx::DrawList list;
        list.reset(400, 200, 400, 200);
        list.set_reorder(reorder);
        for (int k = 0; k < 4; ++k) {
            list.add(quad(gfx::Op::Glyph, {k * 100, 0, 40, 20}, 5), {k * 100, 0, 40, 20});
            list.add(quad(gfx::Op::RoundedFill, {k * 100, 30, 40, 40}, 0), {k * 100, 30, 40, 40});
        }
        CHECK(list.batches().size() == (reorder ? 2u : 8u));
        CHECK(list.reordered() == (reorder ? 3u : 0u));
        if (reorder) {
            CHECK(list.batches()[0].program == gfx::Program::Textured && list.batches()[0].count == 4);
            CHECK(list.batches()[1].program == gfx::Program::Shape && list.batches()[1].first == 4);
            for (uint32_t i = 0; i < 4; ++i) CHECK(list.quads()[i].op == gfx::Op::Glyph && list.quads()[i].r.x == (int)i * 100);
        }
    }
    gfx::DrawList list;
    list.reset(400, 200, 400, 200);
    list.set_reorder(true);
    list.add(quad(gfx::Op::Glyph, {0, 0, 40, 20}, 5), {0, 0, 40, 20});
    list.add(quad(gfx::Op::RoundedFill, {0, 10, 40, 40}, 0), {0, 10, 40, 40});
    list.add(quad(gfx::Op::Glyph, {10, 30, 40, 20}, 5), {10, 30, 40, 20});
    list.add(quad(gfx::Op::RoundedFill, {20, 35, 40, 40}, 0), {20, 35, 40, 40});
    CHECK(list.batches().size() == 4 && list.reordered() == 0);
    list.push_clip({0, 0, 100, 100});
    list.add(quad(gfx::Op::Glyph, {60, 60, 10, 10}, 5), {60, 60, 10, 10});
    list.pop_clip();
    CHECK(list.batches().size() == 5 && list.reordered() == 0);
    list.add(quad(gfx::Op::RoundedFill, {300, 0, 40, 40}, 0), {300, 0, 40, 40});
    CHECK(list.batches().size() == 5 && list.reordered() == 1);
    CHECK(list.quads().back().op == gfx::Op::Glyph && list.quads()[list.quads().size() - 2].r.x == 300);
}
