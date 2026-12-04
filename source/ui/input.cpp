#include "ui/input.h"

#include <stdlib.h>
#include <algorithm>

#include "pal/services.h"

namespace ui {

using namespace pal::buttons;

namespace {
constexpr uint32_t kRepeatable = kUp | kDown | kLeft | kRight | kL1 | kR1 | kL2 | kR2;

}

int stick_axis(int value, int deadzone) {
    const int magnitude = std::min(127, std::abs(value));
    return magnitude <= deadzone ? 0 : (value < 0 ? -1 : 1) * (magnitude - deadzone) * 127 / (127 - deadzone);
}

Input InputReader::read() {
    const pal::Pad pad = pad_.read();
    uint32_t held = pad.buttons;
    if (pad.lx < -64) held |= kLeft;
    if (pad.lx > 64) held |= kRight;
    if (pad.ly < -64) held |= kUp;
    if (pad.ly > 64) held |= kDown;
    ignore_ &= held;
    held &= ~ignore_;

    Input in;
    in.held = held;
    in.digital = pad.buttons & ~ignore_;
    in.pressed = held & ~previous_;
    in.repeated = in.pressed;
    const uint64_t now = clock_.now_ms();
    if (in.pressed & kRepeatable) {
        repeat_at_ = now + 300;
        repeat_count_ = 0;
    } else if ((held & kRepeatable) && (held & kRepeatable) == (previous_ & kRepeatable) && now >= repeat_at_) {
        in.repeated |= held & kRepeatable;
        ++repeat_count_;
        repeat_at_ = now + (repeat_count_ > 10 ? 30 : repeat_count_ > 3 ? 50 : 85);
    }
    previous_ = held;
    in.lx = stick_axis(pad.lx);
    in.ly = stick_axis(pad.ly);
    in.rx = stick_axis(pad.rx);
    in.ry = stick_axis(pad.ry);
    return in;
}

void InputReader::reset() { ignore_ = previous_; }

}
