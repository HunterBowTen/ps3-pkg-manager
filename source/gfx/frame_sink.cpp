#include "gfx/frame_sink.h"

#include "gfx/canvas.h"
#include "gfx/gpu.h"

namespace gfx {

SoftwareSink::SoftwareSink(FramePresenter& out, int logical_w, int logical_h)
    : out_(out), lw_(logical_w), lh_(logical_h) {}

void SoftwareSink::draw(const std::function<void(Canvas&)>& draw) {
    backend_.set_target(out_.pixels(), out_.pixel_width(), out_.pixel_height());
    Canvas c(list_, &backend_, out_.pixel_width(), out_.pixel_height(), lw_, lh_);
    draw(c);
    c.flush();
}

HybridSink::HybridSink(FramePresenter& out, GpuLink& link, int logical_w, int logical_h)
    : out_(out), link_(link), lw_(logical_w), lh_(logical_h) {}

void HybridSink::draw(const std::function<void(Canvas&)>& draw) {
    Canvas c(link_, out_.pixel_width(), out_.pixel_height(), lw_, lh_);
    draw(c);
}

}
