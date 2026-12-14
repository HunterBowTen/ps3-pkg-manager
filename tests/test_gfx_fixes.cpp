#include <math.h>
#include <string.h>

#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/worker.h"
#include "gfx/canvas.h"
#include "gfx/gpu.h"
#include "gfx/image.h"
#include "gfx/image_cache.h"
#include "pal/services.h"
#include "test.h"

namespace {

struct Memory : gfx::TextureMemory {
    uint32_t cap, used = 0, next = 0;
    std::map<uint32_t, uint32_t> live;
    explicit Memory(uint32_t cap_bytes) : cap(cap_bytes) {}
    bool alloc(uint32_t bytes, uint32_t* offset) override {
        if (used + bytes > cap) return false;
        *offset = next;
        next += (bytes + 127) & ~127u;
        live[*offset] = bytes;
        used += bytes;
        return true;
    }
    void free(uint32_t offset) override {
        auto it = live.find(offset);
        if (it == live.end()) return;
        used -= it->second;
        live.erase(it);
    }
};

struct Rig {
    std::vector<uint8_t> stage = std::vector<uint8_t>(8 << 20);
    gfx::StagingRing ring;
    Memory mem{64u << 20};
    gfx::TexturePool pool{&mem, &ring, 64u << 20};
    gfx::ListExchange exchange;
    gfx::GpuLink link{&ring, &pool, &exchange};
    uint32_t frame = 0;
    Rig() {
        ring.init(stage.data(), (uint32_t)stage.size());
        gfx::set_texture_pool(&pool);
    }
    ~Rig() { gfx::set_texture_pool(nullptr); }
    void show() {
        link.publish();
        ++frame;
        pool.collect(frame - 1);
        int index;
        bool fresh;
        exchange.take(&index, &fresh);
        std::vector<gfx::TexturePool::Upload> ups;
        pool.uploads(frame, frame - 1, 1ull << 40, ups);
    }
};

gfx::Image picture(int w, int h) {
    gfx::Image img;
    img.w = w;
    img.h = h;
    img.opaque = true;
    img.px.assign((size_t)w * h, 0xFF336699u);
    return img;
}

void frame() {
    for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
    pal::clock().sleep_ms(2);
}

void settle() {
    while (lib::jobs_in_flight() > 0) frame();
    lib::run_completions();
}

std::string jpeg_of(int w, int h) {
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture(w, h), 90, jpeg));
    return jpeg;
}

const gfx::Image* exact(const std::string& source, int w, int h, bool texture) {
    for (int f = 0; f < 2000; ++f) {
        const gfx::Image* img = texture ? gfx::image_get_texture(source, w, h, gfx::Fit::Cover)
                                        : gfx::image_get(source, w, h, gfx::Fit::Cover);
        if (img && img->w == w && img->h == h && (!img->px.empty() || img->lent_bytes)) return img;
        frame();
    }
    return nullptr;
}

}

TEST(rounded_cover_held_only_as_a_texture_stays_rounded_on_the_shape_program) {
    Rig rig;
    rig.link.set_shape_program(true);
    gfx::Image cover = picture(120, 160);
    {
        gfx::Canvas c(rig.link, 400, 260, 400, 260);
        c.draw_image_rounded(cover, 10, 10, 14);
    }
    rig.show();
    CHECK(gfx::image_texture_alive(cover) && !cover.pixels_wanted);
    cover.lent_bytes = cover.bytes();
    std::vector<uint32_t>().swap(cover.px);
    rig.link.take_stats();
    {
        gfx::Canvas c(rig.link, 400, 260, 400, 260);
        c.draw_image_rounded(cover, 10, 10, 14);
    }
    rig.show();
    const gfx::GpuLink::Stats on = rig.link.take_stats();
    CHECK(on.rounded_pictures == 1 && on.layers == 0 && !cover.pixels_wanted);

    rig.link.set_layers_only(true);
    {
        gfx::Canvas c(rig.link, 400, 260, 400, 260);
        c.draw_image_rounded(cover, 10, 10, 14);
    }
    rig.show();
    const gfx::GpuLink::Stats layers = rig.link.take_stats();
    CHECK(layers.rounded_pictures == 0 && cover.pixels_wanted);
}

TEST(only_covers_at_their_exact_size_give_up_their_pixels) {
    const float scale = gfx::render_scale();
    gfx::set_render_scale(1.f);
    const std::string prefix = "unit-lend:";
    const std::string jpeg = jpeg_of(64, 64);
    gfx::image_register_local_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    lib::workers_start(4);
    {
        Rig rig;
        rig.link.begin_frame(64, 64, 64, 64);
        const std::string tile = prefix + "tile";
        const gfx::Image* first = exact(tile, 40, 50, true);
        CHECK(first && first->texture_only && !first->px.empty());
        if (first) CHECK(rig.link.texture_for(*first) != 0);
        const gfx::Image* lent = gfx::image_get_texture(tile, 40, 50, gfx::Fit::Cover);
        CHECK(lent && lent->px.empty() && lent->lent_bytes > 0);

        const gfx::Image* wanted = gfx::image_get(tile, 40, 50, gfx::Fit::Cover);
        CHECK(wanted && wanted->pixels_wanted);
        const gfx::Image* back = nullptr;
        for (int f = 0; f < 2000 && !back; ++f) {
            const gfx::Image* img = gfx::image_get(tile, 40, 50, gfx::Fit::Cover);
            if (img && img->w == 40 && img->h == 50 && !img->px.empty()) back = img;
            else frame();
        }
        CHECK(back && back->pixels_wanted && !back->lent_bytes);

        const std::string shared = prefix + "shared";
        const gfx::Image* small = exact(shared, 40, 50, false);
        CHECK(small && !small->texture_only);
        const gfx::Image* stand_in = gfx::image_get_texture(shared, 60, 60, gfx::Fit::Cover);
        CHECK(stand_in && stand_in->w == 40 && !stand_in->texture_only);
        settle();
        gfx::images_forget(prefix);
    }
    lib::workers_stop();
    gfx::set_render_scale(scale);
}

TEST(covers_held_only_as_textures_count_toward_the_image_budget) {
    const float scale = gfx::render_scale();
    gfx::set_render_scale(1.f);
    gfx::images_forget("");
    const std::string prefix = "unit-lent-budget:";
    const std::string dir = lib::join_path(test::temp_dir(), "image-cache-lent-budget");
    lib::make_dirs(dir);
    const std::string jpeg = jpeg_of(64, 64);
    gfx::image_register_local_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    gfx::image_register_sized_cache(prefix, [dir](const std::string& source) {
        return lib::join_path(dir, source.substr(source.find(':') + 1));
    });
    lib::workers_start(4);
    {
        Rig rig;
        rig.link.begin_frame(64, 64, 64, 64);
        for (int i = 0; i < 6; ++i) {
            const std::string source = prefix + std::to_string(i);
            const gfx::Image* img = exact(source, 40, 50, true);
            CHECK(img != nullptr);
            if (img) rig.link.texture_for(*img);
            settle();
            const gfx::Image* lent = gfx::image_get_texture(source, 40, 50, gfx::Fit::Cover);
            CHECK(lent && lent->px.empty() && lent->lent_bytes == 40u * 50 * 4);
        }
        CHECK(gfx::images_count() == 6);
        gfx::image_set_limits(gfx::images_memory() + 3 * 40u * 50 * 4, 400);
        CHECK(gfx::images_count() == 3);
        gfx::image_set_limits(0, 0);
    }
    gfx::image_set_limits(1, 400);
    CHECK(gfx::images_count() == 3);
    gfx::image_set_limits(0, 0);
    settle();
    lib::workers_stop();
    gfx::images_forget(prefix);
    gfx::set_render_scale(scale);
}

TEST(a_cover_that_failed_to_download_is_tried_again_after_eviction) {
    const std::string prefix = "unit-retry:";
    gfx::images_forget("");
    static std::atomic<int> net_calls{0}, bad_calls{0};
    net_calls = bad_calls = 0;
    const std::string jpeg = jpeg_of(16, 16);
    gfx::image_register_prefix_loader(prefix, [jpeg](const std::string& source, std::string& bytes) {
        if (source == "unit-retry:net") {
            ++net_calls;
            return false;
        }
        if (source == "unit-retry:bad") {
            ++bad_calls;
            bytes = "not a picture";
            return true;
        }
        bytes = jpeg;
        return true;
    });
    lib::workers_start(4);
    const std::string net = prefix + "net", bad = prefix + "bad";
    for (int f = 0; f < 2000; ++f) {
        gfx::image_get(net, 40, 50);
        gfx::image_get(bad, 40, 50);
        if (gfx::image_state(net) == gfx::ImageState::Failed && gfx::image_state(bad) == gfx::ImageState::Failed) break;
        frame();
    }
    CHECK(gfx::image_state(net) == gfx::ImageState::Failed && gfx::image_state(bad) == gfx::ImageState::Failed);
    CHECK(net_calls == 1 && bad_calls == 1);
    gfx::image_get(prefix + "keep", 40, 50);
    gfx::image_set_limits(1, 1);
    gfx::image_set_limits(0, 0);
    settle();
    for (int f = 0; f < 2000 && net_calls < 2; ++f) {
        gfx::image_get(net, 40, 50);
        gfx::image_get(bad, 40, 50);
        frame();
    }
    CHECK(net_calls == 2);
    CHECK(bad_calls == 1 && gfx::image_state(bad) == gfx::ImageState::Failed);
    settle();
    lib::workers_stop();
    gfx::images_forget(prefix);
}
