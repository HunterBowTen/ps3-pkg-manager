#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/fs.h"
#include "core/worker.h"
#include "gfx/canvas.h"
#include "gfx/image.h"
#include "gfx/image_cache.h"
#include "pal/services.h"
#include "test.h"

TEST(covers_on_screen_stay_after_a_long_scroll) {
    const std::string prefix = "unit-scroll:";
    const std::string dir = lib::join_path(test::temp_dir(), "image-cache-scroll");
    lib::make_dirs(dir);
    gfx::Image picture;
    picture.w = picture.h = 64;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF336699u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 90, jpeg));
    gfx::image_register_local_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    gfx::image_register_sized_cache(prefix, [dir](const std::string& source) {
        return lib::join_path(dir, source.substr(source.find(':') + 1));
    });
    lib::workers_start(4);
    const auto frame = [] {
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(2);
    };
    for (int i = 0; i < 1500; ++i) {
        gfx::image_get(prefix + std::to_string(i), 40, 50, gfx::Fit::Cover);
        if (i % 50 == 0) frame();
    }
    int shown = 0;
    for (int f = 0; f < 1500 && shown < 18; ++f) {
        shown = 0;
        for (int i = 0; i < 18; ++i)
            if (gfx::image_get(prefix + "top" + std::to_string(i), 40, 50, gfx::Fit::Cover)) ++shown;
        frame();
    }
    CHECK(shown == 18);
    for (int f = 0; f < 20; ++f) {
        shown = 0;
        for (int i = 0; i < 18; ++i)
            if (gfx::image_get(prefix + "top" + std::to_string(i), 40, 50, gfx::Fit::Cover)) ++shown;
        frame();
    }
    CHECK(shown == 18);
    while (lib::jobs_in_flight() > 0) frame();
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
}

TEST(image_cache_stays_bounded_with_the_ps3_limits) {
    const std::string prefix = "unit-ps3:";
    const std::string dir = lib::join_path(test::temp_dir(), "image-cache-ps3");
    lib::make_dirs(dir);
    gfx::Image picture;
    picture.w = 420;
    picture.h = 420;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF996633u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 85, jpeg));
    gfx::image_register_local_loader(prefix, [jpeg](const std::string& source, std::string& bytes) {
        if (source.back() == '7') return gfx::LocalResult::Missing;
        if (source.back() == '3') return gfx::LocalResult::NotLocal;
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    gfx::image_register_prefix_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return true;
    });
    gfx::image_register_sized_cache(prefix, [dir](const std::string& source) {
        return lib::join_path(dir, source.substr(source.find(':') + 1));
    });
    const float scale = gfx::render_scale();
    gfx::set_render_scale(1.5f);
    gfx::image_set_limits(40ull * 1024 * 1024, 400);
    lib::workers_start(4);
    uint64_t worst_us = 0;
    const auto get = [&](const std::string& source, int w, int h) {
        const uint64_t t0 = pal::clock().now_us();
        const gfx::Image* image = gfx::image_get(source, w, h, gfx::Fit::Cover);
        worst_us = std::max(worst_us, pal::clock().now_us() - t0);
        return image;
    };
    const auto frame = [] {
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(2);
    };
    const auto screen = [&](int first) {
        int shown = 0;
        for (int i = 0; i < 18; ++i)
            if (get(prefix + std::to_string(first + i), 95, 107)) ++shown;
        get(prefix + std::to_string(first), 110, 124);
        get(prefix + std::to_string(first), 200, 225);
        return shown;
    };
    size_t most = 0;
    for (int first = 0; first < 3000; first += 6) {
        screen(first);
        frame();
        most = std::max(most, gfx::images_count());
    }
    int shown = 0;
    for (int f = 0; f < 2000 && shown < 18; ++f) {
        shown = screen(10000);
        frame();
    }
    CHECK(shown >= 16);
    for (int f = 0; f < 20; ++f) {
        shown = screen(10000);
        frame();
    }
    CHECK(shown >= 16);
    CHECK(most <= 400 + 64);
    CHECK(worst_us < 50 * 1000);
    while (lib::jobs_in_flight() > 0) frame();
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
    gfx::set_render_scale(scale);
    gfx::image_set_limits(160ull * 1024 * 1024, 400);
}

TEST(image_peek_asks_for_nothing) {
    const std::string prefix = "unit-peek:";
    gfx::Image picture;
    picture.w = picture.h = 32;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF336699u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 90, jpeg));
    std::shared_ptr<std::atomic<int>> reads = std::make_shared<std::atomic<int>>(0);
    gfx::image_register_local_loader(prefix, [jpeg, reads](const std::string&, std::string& bytes) {
        ++*reads;
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    lib::workers_start(2);
    const size_t before = gfx::images_count();
    for (int i = 0; i < 100; ++i) CHECK(!gfx::image_peek(prefix + std::to_string(i), 32, 32, gfx::Fit::Contain));
    CHECK(gfx::images_count() == before);
    const gfx::Image* got = nullptr;
    for (int f = 0; f < 2000 && !got; ++f) {
        got = gfx::image_get(prefix + "a", 32, 32, gfx::Fit::Contain);
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(1);
    }
    CHECK(got != nullptr);
    CHECK(gfx::image_peek(prefix + "a", 32, 32, gfx::Fit::Contain) != nullptr);
    CHECK(*reads == 1);
    while (lib::jobs_in_flight() > 0) {
        lib::run_completions();
        pal::clock().sleep_ms(1);
    }
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
}

TEST(prefetch_window_loads_after_the_screen_and_stays) {
    const std::string prefix = "unit-window:";
    gfx::Image picture;
    picture.w = picture.h = 64;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF336699u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 90, jpeg));
    auto order = std::make_shared<std::vector<std::string>>();
    auto lock = std::make_shared<std::mutex>();
    gfx::image_register_local_loader(prefix, [jpeg, order, lock](const std::string& source, std::string& bytes) {
        {
            std::lock_guard<std::mutex> hold(*lock);
            order->push_back(source);
        }
        pal::clock().sleep_ms(2);
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    lib::workers_start(4);
    const auto source = [&](int row, int col) { return prefix + std::to_string(row) + "-" + std::to_string(col); };
    const auto frame = [&](int& shown) {
        for (int d = 8; d >= 1; --d)
            for (int row : {10 - d, 12 + d})
                for (int col = 0; col < 6; ++col) gfx::image_prefetch(source(row, col), 40, 50, gfx::Fit::Contain, d);
        shown = 0;
        for (int row = 10; row <= 12; ++row)
            for (int col = 0; col < 6; ++col)
                if (gfx::image_get(source(row, col), 40, 50, gfx::Fit::Contain)) ++shown;
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(1);
    };
    int shown = 0;
    for (int f = 0; f < 3000 && shown < 18; ++f) frame(shown);
    CHECK(shown == 18);
    {
        std::lock_guard<std::mutex> hold(*lock);
        size_t last_shown = 0;
        for (size_t i = 0; i < order->size(); ++i) {
            const int row = std::stoi((*order)[i].substr(prefix.size()));
            if (row >= 10 && row <= 12) last_shown = i;
        }
        CHECK(last_shown < 18 + 2);
    }
    int ready = 0;
    for (int f = 0; f < 5000 && ready < 96; ++f) {
        frame(shown);
        ready = 0;
        for (int d = 1; d <= 8; ++d)
            for (int row : {10 - d, 12 + d})
                for (int col = 0; col < 6; ++col)
                    if (gfx::image_peek(source(row, col), 40, 50, gfx::Fit::Contain)) ++ready;
    }
    CHECK(ready == 96);
    {
        std::lock_guard<std::mutex> hold(*lock);
        CHECK(order->size() == 18 + 96);
        size_t near_last = 0, far_first = order->size();
        for (size_t i = 0; i < order->size(); ++i) {
            const std::string& s = (*order)[i];
            const int row = std::stoi(s.substr(prefix.size()));
            if (row == 9 || row == 13) near_last = std::max(near_last, i);
            if (row == 2 || row == 20) far_first = std::min(far_first, i);
        }
        CHECK(near_last < far_first);
    }
    while (lib::jobs_in_flight() > 0) {
        lib::run_completions();
        pal::clock().sleep_ms(1);
    }
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
}

TEST(prefetch_far_from_the_screen_never_downloads) {
    const std::string prefix = "unit-far:";
    gfx::Image picture;
    picture.w = picture.h = 32;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF336699u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 90, jpeg));
    auto downloads = std::make_shared<std::atomic<int>>(0);
    gfx::image_register_local_loader(prefix, [](const std::string&, std::string&) {
        return gfx::LocalResult::NotLocal;
    });
    gfx::image_register_prefix_loader(prefix, [jpeg, downloads](const std::string&, std::string& bytes) {
        ++*downloads;
        bytes = jpeg;
        return true;
    });
    lib::workers_start(2);
    const auto settle = [] {
        for (int f = 0; f < 200; ++f) {
            for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
            pal::clock().sleep_ms(1);
        }
    };
    for (int f = 0; f < 50; ++f) {
        gfx::image_prefetch(prefix + "far", 32, 32, gfx::Fit::Contain, 6);
        gfx::image_get(prefix + "shown", 32, 32, gfx::Fit::Contain);
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(2);
    }
    settle();
    CHECK(*downloads == 1);
    const gfx::Image* got = nullptr;
    for (int f = 0; f < 2000 && !got; ++f) {
        gfx::image_prefetch(prefix + "far", 32, 32, gfx::Fit::Contain, 1);
        gfx::image_get(prefix + "shown", 32, 32, gfx::Fit::Contain);
        got = gfx::image_peek(prefix + "far", 32, 32, gfx::Fit::Contain);
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(1);
    }
    CHECK(got != nullptr);
    CHECK(*downloads == 2);
    while (lib::jobs_in_flight() > 0) {
        lib::run_completions();
        pal::clock().sleep_ms(1);
    }
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
}

TEST(cover_copy_kept_on_disk_drops_its_original) {
    const std::string prefix = "unit-drop:";
    const std::string dir = lib::join_path(test::temp_dir(), "image-cache-drop");
    lib::make_dirs(dir);
    gfx::Image picture;
    picture.w = picture.h = 256;
    picture.opaque = true;
    picture.px.assign((size_t)picture.w * picture.h, 0xFF336699u);
    std::string jpeg;
    CHECK(gfx::encode_jpeg(picture, 90, jpeg));
    gfx::image_register_local_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return gfx::LocalResult::Found;
    });
    gfx::image_register_sized_cache(prefix, [dir](const std::string& source) {
        return lib::join_path(dir, source.substr(source.find(':') + 1));
    });
    lib::workers_start(2);
    const size_t before = gfx::images_memory();
    const gfx::Image* got = nullptr;
    for (int f = 0; f < 3000 && !(got && got->w == 40 && gfx::images_memory() - before < 64 * 1024); ++f) {
        got = gfx::image_get(prefix + "a", 40, 50, gfx::Fit::Cover);
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(1);
    }
    CHECK(got != nullptr && got->w == 40 && got->h == 50);
    CHECK(gfx::images_memory() - before < 64 * 1024);
    for (int f = 0; f < 10; ++f) CHECK(gfx::image_get(prefix + "a", 40, 50, gfx::Fit::Cover) != nullptr);
    while (lib::jobs_in_flight() > 0) {
        lib::run_completions();
        pal::clock().sleep_ms(1);
    }
    lib::run_completions();
    lib::workers_stop();
    gfx::images_forget(prefix);
}

namespace {

std::string solid_jpeg(int w, int h) {
    gfx::Image picture;
    picture.w = w;
    picture.h = h;
    picture.opaque = true;
    picture.px.assign((size_t)w * h, 0xFF336699u);
    std::string jpeg;
    gfx::encode_jpeg(picture, 80, jpeg);
    return jpeg;
}

}

TEST(decode_refuses_pictures_past_the_platform_pixel_cap) {
    const std::string big = solid_jpeg(1200, 1000), small = solid_jpeg(900, 900);
    gfx::image_set_decode_limits(1000 * 1000, 0);
    gfx::Image out;
    CHECK(!gfx::decode_image(big, out) && out.empty());
    CHECK(gfx::decode_image(small, out) && out.w == 900 && out.h == 900);
    gfx::image_set_decode_limits(0, 0);
    CHECK(gfx::decode_image(big, out) && out.w == 1200);
}

TEST(picture_file_past_the_platform_cap_is_not_read) {
    const std::string path = lib::join_path(test::temp_dir(), "picture-cap.jpg");
    const std::string jpeg = solid_jpeg(300, 300);
    CHECK(lib::write_file_atomic(path, jpeg));
    gfx::image_set_decode_limits(0, jpeg.size() - 1);
    lib::workers_start(2);
    for (int f = 0; f < 2000 && gfx::image_state(path) == gfx::ImageState::Loading; ++f) {
        gfx::image_get(path, 50, 50, gfx::Fit::Cover);
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        pal::clock().sleep_ms(1);
    }
    CHECK(gfx::image_state(path) == gfx::ImageState::Failed);
    while (lib::jobs_in_flight() > 0) lib::run_completions();
    lib::run_completions();
    lib::workers_stop();
    gfx::image_set_decode_limits(0, 0);
}

TEST(decodes_in_flight_stay_inside_the_picture_budget) {
    const std::string prefix = "unit-room:";
    const std::string jpeg = solid_jpeg(1000, 1000);
    const size_t one_picture = (size_t)1000 * 1000 * 4 * 2;
    const size_t budget = 12ull * 1024 * 1024;
    gfx::image_register_prefix_loader(prefix, [jpeg](const std::string&, std::string& bytes) {
        bytes = jpeg;
        return true;
    });
    gfx::image_set_limits(budget, 400);
    lib::workers_start(4);
    size_t worst = 0;
    const int count = 40;
    std::vector<bool> seen(count, false);
    int ready = 0;
    for (int f = 0; f < 20000 && ready < count; ++f) {
        for (int i = 0; i < count; ++i) {
            if (seen[i]) continue;
            const std::string source = prefix + std::to_string(i);
            if (gfx::image_state(source) == gfx::ImageState::Ready) {
                seen[i] = true;
                ++ready;
                continue;
            }
            gfx::image_get(source, 1000, 1000, gfx::Fit::Cover);
        }
        for (int i = 0; i < 4 && lib::run_completions(); ++i) {}
        worst = std::max(worst, gfx::images_memory() + gfx::images_decoding());
        pal::clock().sleep_ms(1);
    }
    CHECK(ready == count);
    CHECK(worst <= budget + one_picture);
    CHECK(worst > 0);
    gfx::images_forget(prefix);
    for (int i = 0; i < 5000 && (lib::jobs_in_flight() > 0 || lib::run_completions()); ++i) pal::clock().sleep_ms(1);
    CHECK(gfx::images_decoding() == 0);
    lib::workers_stop();
    gfx::image_set_limits(160ull * 1024 * 1024, 400);
}
