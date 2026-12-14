#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "gfx/image.h"
#include "gfx/draw_list.h"
#include "gfx/texture.h"
#include "gfx/ui_atlas.h"

namespace gfx {

struct Image;

class StagingRing {
public:
    static constexpr uint32_t kAlign = 128;
    void init(uint8_t* base, uint32_t size);
    bool alloc(uint32_t bytes, uint32_t* offset);
    void free(uint32_t offset);
    uint8_t* at(uint32_t offset) const { return base_ + offset; }
    uint32_t size() const { return size_; }
    uint32_t used() const;

private:
    struct Block {
        uint32_t offset, size;
        bool freed;
    };
    mutable std::mutex lock_;
    std::deque<Block> blocks_;
    uint8_t* base_ = nullptr;
    uint32_t size_ = 0, head_ = 0;
};

struct TextureMemory {
    virtual ~TextureMemory() = default;
    virtual bool alloc(uint32_t bytes, uint32_t* offset) = 0;
    virtual void free(uint32_t offset) = 0;
};

class TexturePool {
public:
    struct Texture {
        uint32_t offset = 0, w = 0, h = 0, pitch = 0;
    };
    struct Upload {
        TextureId id;
        uint32_t offset, staging, pitch, w, h;
    };
    struct Patch {
        TextureId id;
        uint32_t x, y, w, h;
        uint32_t offset, pitch, staging, staging_pitch;
        uint64_t serial;
    };
    struct Stats {
        uint32_t resident = 0, pending = 0;
        uint64_t bytes = 0;
        uint64_t evictions = 0, uploads = 0, upload_bytes = 0, refused = 0, patches = 0, patch_bytes = 0;
    };

    TexturePool(TextureMemory* memory, StagingRing* staging, uint64_t budget);

    TextureId add(uint32_t w, uint32_t h, uint32_t pitch, uint32_t staging_offset, bool first = false);
    uint64_t update(TextureId id, const Rect& r, uint32_t staging_offset, uint32_t staging_pitch);
    void updates(uint32_t frame, std::vector<Patch>& out);
    uint64_t queued_serial() const;
    uint64_t applied_serial() const;
    void release(TextureId id);
    bool usable(TextureId id) const;

    void collect(uint32_t done);
    void touch(TextureId id, uint32_t frame);
    void uploads(uint32_t frame, uint32_t done, uint64_t byte_budget, std::vector<Upload>& out);
    const Texture* use(TextureId id, uint32_t frame);

    Stats stats() const;
    void set_on_evict(std::function<void()> fn) { on_evict_ = std::move(fn); }

private:
    enum class State : uint8_t { Free, Pending, Resident, Released };
    struct Slot {
        State state = State::Free;
        uint32_t generation = 0;
        uint32_t w = 0, h = 0, pitch = 0;
        uint32_t staging = 0;
        bool staging_held = false;
        bool memory = false;
        uint32_t offset = 0;
        uint32_t last_use = 0, upload_frame = 0;
    };
    static constexpr uint32_t kIndexBits = 20;
    Slot* find(TextureId id);
    const Slot* find(TextureId id) const;
    void drop(uint32_t index);
    bool evict_one(uint32_t frame, uint32_t done);

    TextureMemory* memory_;
    StagingRing* staging_;
    uint64_t budget_;
    mutable std::mutex lock_;
    std::vector<Slot> slots_;
    std::vector<uint32_t> free_slots_;
    std::deque<TextureId> pending_;
    struct Queued {
        TextureId id;
        Rect r;
        uint32_t staging, staging_pitch;
        uint64_t serial;
    };
    std::deque<Queued> patches_;
    uint64_t queued_serial_ = 0, applied_serial_ = 0;
    std::vector<std::pair<uint32_t, uint32_t>> staging_after_;
    Stats stats_;
    std::function<void()> on_evict_;
};

class ListExchange {
public:
    DrawList* acquire();
    void publish(DrawList* list);
    bool pending() const;
    int peek() const;
    DrawList* take(int* index, bool* fresh);
    uint64_t published() const { return published_count_; }
    uint64_t taken() const { return taken_serial_; }

private:
    mutable std::mutex lock_;
    DrawList lists_[3];
    uint64_t serials_[3] = {};
    std::atomic<uint64_t> taken_serial_{0};
    int building_ = -1, published_ = -1, current_ = -1;
    std::atomic<uint64_t> published_count_{0};
};

class GpuLink {
public:
    GpuLink(StagingRing* staging, TexturePool* pool, ListExchange* exchange);

    DrawList& begin_frame(int pw, int ph, int lw, int lh);
    DrawList& scratch() { return scratch_; }
    void layers(size_t first, size_t end);
    void picture(const Quad& q, const Image& img);
    void publish();
    bool redraw_owed() { return owed_.exchange(false); }
    ListExchange& exchange() { return *exchange_; }

    TextureId texture_for(const Image& img, bool premultiplied = false);
    void set_layers_only(bool on) { layers_only_ = on; }
    bool layers_only() const { return layers_only_; }
    void set_shape_program(bool on) {
        shape_program_ = on;
        set_pictures_from_textures(on);
    }
    bool shape_program() const { return shape_program_; }
    TextureId atlas_texture() const { return atlas_id_; }
    const UiAtlas& atlas() const { return atlas_; }

    struct Stats {
        uint64_t frames = 0, layers = 0, hits = 0, misses = 0, raster_us = 0, raster_px = 0, pictures = 0,
                 copied_bytes = 0, owed = 0, cached = 0, cached_bytes = 0, solids = 0, direct = 0, atlas_uploads = 0,
                 atlas_bytes = 0, atlas_resets = 0, atlas_fallbacks = 0, shapes = 0, shape_sprites = 0, shape_quads = 0,
                 rounded_pictures = 0, reordered = 0;
    };
    Stats take_stats();
    std::string take_miss_report(int top = 5);

    static constexpr uint64_t kCopyBudget = 16u * 1024 * 1024;
    static constexpr uint64_t kLayerBudget = 40u * 1024 * 1024;
    static constexpr uint64_t kLayerFrames = 600;
    static constexpr int64_t kMaxGroupPixels = 96 * 1000;
    static constexpr int kJoin = 16;
    static constexpr int kMaxCornerRadius = 128;
    static constexpr int kMaxDiscRadius = 64;
    static constexpr float kShapeSolid = 65536.f;
    static constexpr int64_t kShapeInteriorPixels = 128 * 128;

private:
    struct Layer {
        TextureId id = kNoTexture;
        int w = 0, h = 0;
        uint64_t frame = 0;
    };
    void emit_layer(size_t first, size_t end, const Rect& box);
    const UiAtlas::Sprite* atlas_glyph(const Quad& q, size_t index);
    const UiAtlas::Sprite* atlas_shape(Op op, int radius, int thickness);
    bool atlas_pieces(const Quad& q, size_t index, std::vector<Quad>& out);
    bool shape_piece(const Quad& q, std::vector<Quad>& out);
    void rounded_picture(const Quad& q, const Rect& clip);
    void add_direct(const std::vector<Quad>& pieces, const Rect& clip);
    bool make_atlas_texture();
    bool reset_atlas();
    void flush_atlas();
    void release_retired();

    StagingRing* staging_;
    TexturePool* pool_;
    ListExchange* exchange_;
    DrawList scratch_;
    DrawList* list_ = nullptr;
    uint64_t copied_ = 0, frame_ = 0, layer_bytes_ = 0;
    std::unordered_map<uint64_t, Layer> cache_;
    struct MissKind {
        uint64_t n = 0, us = 0, px = 0;
        int w = 0, h = 0, x = 0, y = 0, draws = 0;
        uint32_t ops = 0;
    };
    std::unordered_map<uint64_t, MissKind> miss_kinds_;
    std::vector<uint32_t> black_, white_;
    Stats stats_;
    std::atomic<bool> owed_{false};
    bool layers_only_ = false;
    bool shape_program_ = false;
    UiAtlas atlas_;
    TextureId atlas_id_ = kNoTexture;
    bool atlas_reset_ = false;
    std::vector<uint32_t> atlas_used_;
    std::vector<Quad> pieces_;
    std::vector<uint8_t> shape_mask_;
    DrawList shape_list_;
    struct Retired {
        TextureId id;
        uint64_t serial;
    };
    std::vector<Retired> retired_;
};

void set_texture_pool(TexturePool* pool);
void release_texture(TextureId id);

extern uint64_t (*platform_clock_us)();

inline uint32_t texture_pitch(uint32_t w) { return (w * 4 + 63) & ~63u; }

int texture_bucket(int drawn);

}
