#pragma once
#include <stddef.h>
#include <stdint.h>

#include "gfx/draw_list.h"
#include "gfx/raster.h"

namespace gfx {

struct Image;
class GpuLink;

void set_render_scale(float scale);
void set_square_corners(bool on);
float render_scale();

class Canvas {
public:
    Canvas(uint32_t* pixels, int pw, int ph, int lw, int lh);
    Canvas(DrawList& list, SoftwareBackend* target, int pw, int ph, int lw, int lh);
    Canvas(GpuLink& gpu, int pw, int ph, int lw, int lh);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    int width() const { return lw_; }
    int height() const { return lh_; }
    int pixel_width() const { return pw_; }
    int pixel_height() const { return ph_; }
    float scale() const { return s_; }
    GpuLink* gpu() const { return gpu_; }
    uint32_t* pixels();
    int px(int v) const;
    Rect px(const Rect& r) const;

    void push_clip(const Rect& r);
    void pop_clip();
    const Rect& clip() const { return list_->clip(); }

    void clear(Color c);
    void fill(const Rect& r, Color c);
    void fill_rounded(const Rect& r, int radius, Color c);
    void fill_rounded_except(const Rect& r, int radius, Color c, const Rect& hole);
    void stroke_rounded(const Rect& r, int radius, int thickness, Color c);
    void fill_vgradient(const Rect& r, Color top, Color bottom);
    void fill_circle(int cx, int cy, int radius, Color c);
    void stroke_circle(int cx, int cy, int radius, int thickness, Color c);
    void line(float x0, float y0, float x1, float y1, float thickness, Color c);
    void draw_image(const Image& img, int x, int y, int opacity = 255);
    void draw_image_in(const Image& img, const Rect& dst, int opacity = 255);
    void draw_image_rounded(const Image& img, int x, int y, int radius);

    void blend_mask(int x, int y, const uint8_t* mask, int mw, int mh, int stride, Color c, uint64_t key = 0);

    void flush();
    const DrawList& list() const { return *list_; }

private:
    void add(const Quad& q, const Rect& bounds);

    DrawList own_list_;
    SoftwareBackend own_target_;
    DrawList* list_;
    SoftwareBackend* target_;
    GpuLink* gpu_ = nullptr;
    size_t replayed_ = 0;
    bool immediate_;
    int pw_, ph_, lw_, lh_;
    float s_;
};

}
