#pragma once
#include "ui/screens/common.h"

namespace ui {
namespace detail {

namespace backdrop {

gfx::Color base_row(gfx::Color top, gfx::Color bottom, int y, int h);
gfx::Image compose(const gfx::Image& small, gfx::Color top, gfx::Color bottom, int w, int h);
gfx::Image tint(const gfx::Image& small, gfx::Color top, gfx::Color bottom, int h);
void draw_art(Canvas& c, const gfx::Image& tinted, int opacity);

}

class Backdrop {
public:
    void draw(const Context& ctx, Canvas& c, const std::string& art, int blur = 0);

private:
    static constexpr uint64_t kFadeMs = 300;
    enum class Shown { Nothing, Plain, Art };
    struct Shared {
        gfx::Image picture;
        gfx::Image previous;
        uint64_t swapped_ms = 0;
        std::string source;
        bool building = false;
        uint64_t generation = 0;
        uint64_t made_n = 0, made_us = 0, made_max = 0;
        Shown shown = Shown::Nothing;
        bool fading = false;
        bool from_plain = false;
        int tint_h = 0;
        gfx::Color tint_top = 0, tint_bottom = 0;
    };
    void draw_on_gpu(const Context& ctx, Canvas& c, const std::string& art, bool plain);
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
};

}
}
