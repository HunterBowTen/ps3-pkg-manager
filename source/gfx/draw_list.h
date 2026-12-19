#pragma once
#include <stdint.h>

#include <array>
#include <vector>

#include "gfx/texture.h"

namespace gfx {

using Color = uint32_t;
constexpr Color rgb(uint32_t v) { return 0xFF000000u | v; }
constexpr Color with_alpha(Color c, int alpha) { return ((uint32_t)alpha << 24) | (c & 0xFFFFFF); }
Color mix(Color a, Color b, int t);

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(const Rect& r) const {
        return r.x >= x && r.y >= y && r.right() <= right() && r.bottom() <= bottom();
    }
    Rect intersect(const Rect& o) const;
};

inline std::array<Rect, 4> stroke_sides(const Rect& r, int radius, int t) {
    return {{{r.x + radius, r.y, r.w - 2 * radius, t},
             {r.x + radius, r.bottom() - t, r.w - 2 * radius, t},
             {r.x, r.y + radius, t, r.h - 2 * radius},
             {r.right() - t, r.y + radius, t, r.h - 2 * radius}}};
}

struct Image;

enum class Program : uint8_t { Solid, Textured, Text, Shape, TexturedRounded };

enum class Op : uint8_t {
    Clear,
    Fill,
    Gradient,
    RoundedFill,
    RoundedStroke,
    Circle,
    Ring,
    Line,
    Image,
    ImageRounded,
    Glyph,
};

Program program_of(Op op);

constexpr int32_t kSolidFill = 0x534F4C44;
constexpr int64_t kSplitRingPixels = 128 * 128;
constexpr int kAtlasSize = 1024;

struct Quad {
    Rect r;
    Color color = 0;
    Color color2 = 0;
    union {
        int32_t i[5];
        float f[5];
    };
    union {
        const Image* image;
        const uint8_t* mask;
        const void* ref;
    };
    TextureId tex = kNoTexture;
    uint32_t clip = 0;
    uint16_t u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float shape[4] = {};
    Rect shape_box;
    Op op = Op::Fill;
    Program program = Program::Solid;

    Quad() : i{}, ref(nullptr) {}
};

struct Batch {
    Program program;
    TextureId tex;
    const Image* image;
    Rect clip;
    uint32_t clip_index;
    uint32_t first, count;
};

struct Vertex {
    float x, y;
    float u, v;
    uint8_t rgba[4];
};
static_assert(sizeof(Vertex) == 20, "Vertex layout");

struct ShapeVertex {
    Vertex base;
    float shape[4];
};
static_assert(sizeof(ShapeVertex) == 36, "Shape vertex layout");

class DrawList {
public:
    void reset(int pw, int ph, int lw, int lh);

    bool add(Quad q, const Rect& bounds);
    void push_clip(const Rect& real_px);
    void pop_clip();
    const Rect& clip() const { return clips_[clip_]; }
    uint32_t clip_index() const { return clip_; }

    const std::vector<Quad>& quads() const { return quads_; }
    const std::vector<Batch>& batches() const { return batches_; }
    const std::vector<Rect>& clips() const { return clips_; }
    int pixel_width() const { return pw_; }
    int pixel_height() const { return ph_; }
    int width() const { return lw_; }
    int height() const { return lh_; }

    void drop_quads();
    void count_direct(uint32_t n = 1) { direct_ += n; }
    uint32_t direct_quads() const { return direct_; }
    void set_atlas_serial(uint64_t serial) { atlas_serial_ = serial; }
    void set_reorder(bool on) { reorder_ = on; }
    uint32_t reordered() const { return reordered_; }
    uint64_t atlas_serial() const { return atlas_serial_; }

private:
    std::vector<Quad> quads_;
    std::vector<Batch> batches_;
    std::vector<Rect> clips_{Rect{}};
    std::vector<uint32_t> clip_stack_;
    friend class GpuLink;
    friend class Canvas;
    bool add_clipped(Quad q, const Rect& clip);
    void add_visible(Quad& q);
    void record(const Quad& q, const Rect& bounds);
    uint32_t store_clip(const Rect& clip);
    void batch(Quad& q);
    bool merge_back(const Quad& q);

    uint32_t clip_ = 0, direct_ = 0, reordered_ = 0;
    bool reorder_ = false;
    uint64_t atlas_serial_ = 0;
    int pw_ = 0, ph_ = 0, lw_ = 0, lh_ = 0;
};

void quad_vertices(const Quad& q, Vertex out[4]);
void quad_shape_vertices(const Quad& q, ShapeVertex out[4]);
bool shape_program(Program p);

struct Backend {
    virtual ~Backend() = default;
    virtual TextureId upload(const Image& image) = 0;
    virtual void release(TextureId id) = 0;
    virtual void render(const DrawList& list) = 0;
};

}
