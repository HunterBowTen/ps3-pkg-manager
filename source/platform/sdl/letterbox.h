#pragma once
#include <stdint.h>

#include <math.h>

namespace platform::sdl {

struct Box {
    int x = 0, y = 0, w = 0, h = 0;
};

inline Box letterbox(int out_w, int out_h, int frame_w, int frame_h) {
    Box b;
    if (out_w <= 0 || out_h <= 0 || frame_w <= 0 || frame_h <= 0) return b;
    if ((int64_t)out_w * frame_h > (int64_t)out_h * frame_w) {
        b.h = out_h;
        b.w = (int)((int64_t)out_h * frame_w / frame_h);
        b.x = (out_w - b.w) / 2;
    } else {
        b.w = out_w;
        b.h = (int)((int64_t)out_w * frame_h / frame_w);
        b.y = (out_h - b.h) / 2;
    }
    return b;
}

inline void window_to_logical(double px, double py, int win_w, int win_h, int out_w, int out_h, int frame_w,
                              int frame_h, int logical_w, int logical_h, int& lx, int& ly) {
    const double sx = win_w > 0 ? (double)out_w / win_w : 1.0, sy = win_h > 0 ? (double)out_h / win_h : 1.0;
    const Box b = letterbox(out_w, out_h, frame_w, frame_h);
    if (b.w <= 0 || b.h <= 0) {
        lx = ly = -1;
        return;
    }
    lx = (int)floor((px * sx - b.x) * logical_w / b.w);
    ly = (int)floor((py * sy - b.y) * logical_h / b.h);
}

}
