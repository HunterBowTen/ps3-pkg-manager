#pragma once
#include <stdint.h>

namespace pal {

namespace buttons {
enum Button : uint32_t {
    kL3 = 0x0002,
    kR3 = 0x0004,
    kStart = 0x0008,
    kUp = 0x0010,
    kRight = 0x0020,
    kDown = 0x0040,
    kLeft = 0x0080,
    kL2 = 0x0100,
    kR2 = 0x0200,
    kL1 = 0x0400,
    kR1 = 0x0800,
    kTriangle = 0x1000,
    kCircle = 0x2000,
    kCross = 0x4000,
    kSquare = 0x8000,
    kSelect = 0x100000,
};
}
using namespace buttons;

struct Pad {
    uint32_t buttons = 0;
    int lx = 0, ly = 0, rx = 0, ry = 0;
    bool connected = true;
};

struct ButtonLabels {
    const char* start = "START";
    const char* select = "SELECT";
    // Keyboard key names; nullptr keeps the controller's own symbol or name.
    const char* cross = nullptr;
    const char* circle = nullptr;
    const char* square = nullptr;
    const char* triangle = nullptr;
    const char* l1 = nullptr;
    const char* r1 = nullptr;
    const char* l2 = nullptr;
    const char* r2 = nullptr;
};

struct PointerEvent {
    enum class Kind : uint8_t {
        Move,
        Down,
        Up,
        Wheel,
        Cancel,
    };
    Kind kind = Kind::Move;
    int x = 0, y = 0;
    bool secondary = false;
    bool touch = false;
    int wheel = 0;
};

class Input {
public:
    virtual ~Input() = default;
    virtual Pad read() = 0;
    virtual const ButtonLabels& labels() = 0;
    virtual bool next_pointer(PointerEvent& out) {
        (void)out;
        return false;
    }
};

}
