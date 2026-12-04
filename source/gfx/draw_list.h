#pragma once
#include <stdint.h>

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
    Rect intersect(const Rect& o) const;
};

struct Image;

enum class Program : uint8_t { Solid, Textured, Text, Shape };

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

private:
    std::vector<Quad> quads_;
    std::vector<Batch> batches_;
    std::vector<Rect> clips_{Rect{}};
    std::vector<uint32_t> clip_stack_;
    uint32_t clip_ = 0;
    int pw_ = 0, ph_ = 0, lw_ = 0, lh_ = 0;
};

void quad_vertices(const Quad& q, Vertex out[4]);

struct Backend {
    virtual ~Backend() = default;
    virtual TextureId upload(const Image& image) = 0;
    virtual void release(TextureId id) = 0;
    virtual void render(const DrawList& list) = 0;
};

}
