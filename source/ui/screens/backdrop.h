#pragma once
#include "ui/screens/common.h"

namespace ui {
namespace detail {

struct BackdropPanel {
    gfx::Rect r;
    int radius = 0;
    gfx::Color color = 0;
};

class Backdrop {
public:
    bool draw(const Context& ctx, Canvas& c, const std::string& art, const BackdropPanel* panel = nullptr, int blur = 0);

private:
    static constexpr uint64_t kFadeMs = 300;
    struct Shared {
        gfx::Image picture;
        gfx::Image previous;
        uint64_t swapped_ms = 0;
        std::string source;
        std::string panel_key;
        bool with_panel = false;
        bool building = false;
        uint64_t generation = 0;
        uint64_t made_n = 0, made_us = 0, made_max = 0;
    };
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
};

}
}
