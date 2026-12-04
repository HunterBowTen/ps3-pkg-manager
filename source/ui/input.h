#pragma once
#include <stdint.h>

#include "pal/input.h"

namespace pal {
class Clock;
}

namespace ui {

struct Input {
    uint32_t held = 0;
    uint32_t pressed = 0;
    uint32_t repeated = 0;
    uint32_t digital = 0;
    int lx = 0, ly = 0;
    int rx = 0, ry = 0;

    bool press(uint32_t b) const { return pressed & b; }
    bool repeat(uint32_t b) const { return repeated & b; }
    bool down(uint32_t b) const { return held & b; }
};

int stick_axis(int value, int deadzone = 18);

class InputReader {
public:
    InputReader(pal::Input& pad, pal::Clock& clock) : pad_(pad), clock_(clock) {}
    Input read();
    void reset();

private:
    pal::Input& pad_;
    pal::Clock& clock_;
    uint32_t previous_ = 0;
    uint64_t repeat_at_ = 0;
    int repeat_count_ = 0;
    uint32_t ignore_ = 0;
};

}
