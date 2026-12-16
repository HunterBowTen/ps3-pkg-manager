#include "core/fs.h"
#include "core/log.h"
#include "core/redraw.h"
#include "gfx/canvas.h"
#include "gfx/frame_sink.h"
#include "pal/services.h"
#include "platform/services.h"
#include "test.h"

namespace {

class FakeClock final : public pal::Clock {
public:
    uint64_t us = 0;
    uint64_t now_us() override { return us; }
    void sleep_ms(int ms) override { us += (uint64_t)ms * 1000; }
};

struct Restore {
    ~Restore() {
        pal::install(platform::services());
        lib::fs_configure(platform::fs_policy());
        lib::log_configure(platform::log_policy());
    }
};

}

TEST(pal_services_can_be_swapped_for_fakes) {
    Restore restore;
    FakeClock clock;
    pal::Services s = pal::services();
    s.clock = &clock;
    pal::install(s);
    clock.us = 5'000'000;
    CHECK(pal::clock().now_ms() == 5000);
    pal::clock().sleep_ms(250);
    CHECK(pal::clock().now_ms() == 5250);
    CHECK(pal::installed());
    CHECK(pal::limits().image_loads > 0 && pal::limits().cover_cached_px > 0);
}

TEST(fs_policy_rename_that_does_not_replace_still_replaces) {
    Restore restore;
    lib::FsPolicy ps3_like;
    ps3_like.rename_replaces = false;
    ps3_like.fsync_reliable = false;
    ps3_like.stat_reliable = false;
    lib::fs_configure(ps3_like);
    const std::string path = lib::join_path(test::temp_dir(), "pal-policy.txt");
    CHECK(lib::write_file_atomic(path, "first"));
    CHECK(lib::write_file_atomic(path, "second"));
    std::string text;
    CHECK(lib::read_file(path, text) && text == "second");
    CHECK(!lib::file_exists(path + ".tmp"));
    CHECK(lib::file_size(path) == 6);
    CHECK(lib::file_exists(path) && !lib::dir_exists(path));
    CHECK(lib::dir_exists(test::temp_dir()) && !lib::file_exists(test::temp_dir()));
    std::vector<lib::DirEntry> entries;
    CHECK(lib::list_dir(test::temp_dir(), entries, true));
    bool listed = false;
    for (const auto& e : entries) listed |= e.name == "pal-policy.txt" && e.size == 6 && !e.is_dir;
    CHECK(listed);
}

TEST(read_file_takes_only_the_memory_the_file_needs) {
    const std::string path = lib::join_path(test::temp_dir(), "read-file-size.bin");
    const std::string data((1 << 20) + 17, 'x');
    CHECK(lib::write_file_atomic(path, data));
    std::string text;
    CHECK(lib::read_file(path, text) && text == data);
    CHECK(text.capacity() < data.size() + 64 * 1024);
    std::string limited;
    CHECK(!lib::read_file(path, limited, 1000) && limited.empty());
    CHECK(lib::read_file(path, limited, data.size()) && limited == data);
}

TEST(fs_policy_free_space_and_call_hook) {
    Restore restore;
    lib::FsPolicy p;
    p.free_space = [](const std::string&, uint64_t& bytes) {
        bytes = 123;
        return true;
    };
    static int calls = 0;
    calls = 0;
    p.on_call = [](const std::string&, bool) { ++calls; };
    lib::fs_configure(p);
    uint64_t bytes = 0;
    CHECK(lib::free_space(test::temp_dir(), bytes) && bytes == 123);
    CHECK(calls == 1);
    lib::fs_configure(lib::FsPolicy());
    CHECK(!lib::free_space(test::temp_dir(), bytes) && bytes == 0);
}

TEST(redraw_signal_is_taken_once) {
    lib::take_redraw();
    lib::request_redraw();
    lib::request_redraw();
    CHECK(lib::take_redraw());
    CHECK(!lib::take_redraw());
}

namespace {
class MemoryPresenter final : public gfx::FramePresenter {
public:
    std::vector<uint32_t> px = std::vector<uint32_t>(64 * 36, 0);
    int shown = 0, idles = 0;
    int pixel_width() const override { return 64; }
    int pixel_height() const override { return 36; }
    uint32_t* pixels() override { return px.data(); }
    void show() override { ++shown; }
    void idle() override { ++idles; }
};
}

TEST(software_sink_draws_into_the_presenter_and_shows) {
    MemoryPresenter screen;
    gfx::SoftwareSink sink(screen, 1920, 1080);
    CHECK(!sink.gpu() && sink.pixel_width() == 64 && sink.pixel_height() == 36);
    sink.draw([](gfx::Canvas& c) {
        CHECK(c.width() == 1920 && c.height() == 1080 && c.pixel_width() == 64);
        c.fill({0, 0, 1920, 1080}, gfx::rgb(0x102030));
        c.fill({960, 0, 960, 1080}, gfx::rgb(0xFFFFFF));
    });
    CHECK((screen.px[0] & 0xFFFFFF) == 0x102030);
    CHECK((screen.px[63] & 0xFFFFFF) == 0xFFFFFF);
    CHECK(screen.shown == 0);
    sink.show();
    sink.idle();
    CHECK(screen.shown == 1 && screen.idles == 1);
}
