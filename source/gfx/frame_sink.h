#pragma once
#include <stdint.h>

#include <functional>

#include "gfx/draw_list.h"
#include "gfx/image.h"
#include "gfx/raster.h"

namespace gfx {

class Canvas;
class GpuLink;

class FramePresenter {
public:
    virtual ~FramePresenter() = default;
    virtual int pixel_width() const = 0;
    virtual int pixel_height() const = 0;
    virtual uint32_t* pixels() { return nullptr; }
    virtual void show() = 0;
    virtual void idle() {}
    virtual int animation_interval_ms() const { return 0; }
    virtual void set_resting(bool resting) {}
};

class FrameSink {
public:
    virtual ~FrameSink() = default;
    virtual void draw(const std::function<void(Canvas&)>& draw) = 0;
    virtual void show() = 0;
    virtual void idle() = 0;
    virtual int animation_interval_ms() const = 0;
    virtual int pixel_width() const = 0;
    virtual int pixel_height() const = 0;
    virtual bool gpu() const = 0;
    virtual void set_resting(bool resting) {}
};

class SoftwareSink final : public FrameSink {
public:
    SoftwareSink(FramePresenter& out, int logical_w, int logical_h);
    void draw(const std::function<void(Canvas&)>& draw) override;
    void show() override { out_.show(); }
    void idle() override { out_.idle(); }
    int animation_interval_ms() const override { return out_.animation_interval_ms(); }
    int pixel_width() const override { return out_.pixel_width(); }
    int pixel_height() const override { return out_.pixel_height(); }
    bool gpu() const override { return false; }
    void set_resting(bool resting) override { out_.set_resting(resting); }

private:
    FramePresenter& out_;
    int lw_, lh_;
    DrawList list_;
    SoftwareBackend backend_;
};

class HybridSink final : public FrameSink {
public:
    HybridSink(FramePresenter& out, GpuLink& link, int logical_w, int logical_h);
    void draw(const std::function<void(Canvas&)>& draw) override;
    void show() override { out_.show(); }
    void idle() override { out_.idle(); }
    int animation_interval_ms() const override { return out_.animation_interval_ms(); }
    int pixel_width() const override { return out_.pixel_width(); }
    int pixel_height() const override { return out_.pixel_height(); }
    bool gpu() const override { return true; }
    void set_resting(bool resting) override { out_.set_resting(resting); }

private:
    FramePresenter& out_;
    GpuLink& link_;
    int lw_, lh_;
};

}
