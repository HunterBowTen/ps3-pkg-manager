#include "gfx/gpu.h"
#include "gfx/draw_stats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "core/log.h"
#include "gfx/image.h"
#include "gfx/raster.h"

namespace gfx {

void StagingRing::init(uint8_t* base, uint32_t size) {
    std::lock_guard<std::mutex> l(lock_);
    base_ = base;
    size_ = size & ~(kAlign - 1);
    head_ = 0;
    blocks_.clear();
}

bool StagingRing::alloc(uint32_t bytes, uint32_t* offset) {
    bytes = (bytes + kAlign - 1) & ~(kAlign - 1);
    std::lock_guard<std::mutex> l(lock_);
    if (bytes == 0 || bytes > size_) return false;
    uint32_t at;
    if (blocks_.empty()) {
        at = 0;
    } else {
        const uint32_t tail = blocks_.front().offset;
        if (head_ > tail) {
            if (head_ + bytes <= size_) at = head_;
            else if (bytes <= tail) at = 0;
            else return false;
        } else if (head_ < tail) {
            if (head_ + bytes > tail) return false;
            at = head_;
        } else {
            return false;
        }
    }
    blocks_.push_back({at, bytes, false});
    head_ = at + bytes;
    *offset = at;
    return true;
}

void StagingRing::free(uint32_t offset) {
    std::lock_guard<std::mutex> l(lock_);
    for (Block& b : blocks_)
        if (b.offset == offset && !b.freed) {
            b.freed = true;
            break;
        }
    while (!blocks_.empty() && blocks_.front().freed) blocks_.pop_front();
    if (blocks_.empty()) head_ = 0;
}

uint32_t StagingRing::used() const {
    std::lock_guard<std::mutex> l(lock_);
    if (blocks_.empty()) return 0;
    const uint32_t tail = blocks_.front().offset;
    return head_ > tail ? head_ - tail : size_ - tail + head_;
}

TexturePool::TexturePool(TextureMemory* memory, StagingRing* staging, uint64_t budget)
    : memory_(memory), staging_(staging), budget_(budget) {}

TexturePool::Slot* TexturePool::find(TextureId id) {
    const uint32_t index = (id & ((1u << kIndexBits) - 1));
    if (id == kNoTexture || index == 0 || index > slots_.size()) return nullptr;
    Slot& s = slots_[index - 1];
    if (s.state == State::Free || (s.generation & 0xFFF) != (id >> kIndexBits)) return nullptr;
    return &s;
}

const TexturePool::Slot* TexturePool::find(TextureId id) const {
    return const_cast<TexturePool*>(this)->find(id);
}

TextureId TexturePool::add(uint32_t w, uint32_t h, uint32_t pitch, uint32_t staging_offset, bool first) {
    std::lock_guard<std::mutex> l(lock_);
    uint32_t index;
    if (!free_slots_.empty()) {
        index = free_slots_.back();
        free_slots_.pop_back();
    } else {
        if (slots_.size() + 1 >= (1u << kIndexBits)) return kNoTexture;
        slots_.emplace_back();
        index = (uint32_t)slots_.size();
    }
    Slot& s = slots_[index - 1];
    const uint32_t generation = s.generation;
    s = Slot();
    s.generation = generation;
    s.state = State::Pending;
    s.w = w;
    s.h = h;
    s.pitch = pitch;
    s.staging = staging_offset;
    s.staging_held = true;
    const TextureId id = index | ((generation & 0xFFF) << kIndexBits);
    if (first) pending_.push_front(id);
    else pending_.push_back(id);
    ++stats_.pending;
    return id;
}

void TexturePool::drop(uint32_t index) {
    Slot& s = slots_[index - 1];
    if (s.memory) {
        memory_->free(s.offset);
        stats_.bytes -= (uint64_t)s.pitch * s.h;
        --stats_.resident;
    }
    if (s.staging_held && staging_) staging_->free(s.staging);
    if (s.state == State::Pending) --stats_.pending;
    const uint32_t generation = s.generation + 1;
    s = Slot();
    s.generation = generation;
    free_slots_.push_back(index);
}

void TexturePool::release(TextureId id) {
    std::lock_guard<std::mutex> l(lock_);
    Slot* s = find(id);
    if (!s || s->state == State::Released) return;
    const uint32_t index = id & ((1u << kIndexBits) - 1);
    if (s->state == State::Pending) {
        pending_.erase(std::remove(pending_.begin(), pending_.end(), id), pending_.end());
        drop(index);
        return;
    }
    s->state = State::Released;
}

bool TexturePool::usable(TextureId id) const {
    std::lock_guard<std::mutex> l(lock_);
    const Slot* s = find(id);
    return s && (s->state == State::Pending || s->state == State::Resident);
}

void TexturePool::collect(uint32_t done) {
    std::lock_guard<std::mutex> l(lock_);
    for (uint32_t i = 1; i <= slots_.size(); ++i) {
        Slot& s = slots_[i - 1];
        if (s.state == State::Released && s.last_use <= done) {
            drop(i);
            continue;
        }
        if (s.staging_held && s.memory && s.upload_frame <= done) {
            staging_->free(s.staging);
            s.staging_held = false;
        }
    }
    for (size_t i = 0; i < staging_after_.size();) {
        if (staging_after_[i].first <= done) {
            staging_->free(staging_after_[i].second);
            staging_after_[i] = staging_after_.back();
            staging_after_.pop_back();
        } else {
            ++i;
        }
    }
}

void TexturePool::touch(TextureId id, uint32_t frame) {
    std::lock_guard<std::mutex> l(lock_);
    if (Slot* s = find(id)) s->last_use = std::max(s->last_use, frame);
}

bool TexturePool::evict_one(uint32_t frame, uint32_t done) {
    uint32_t oldest = 0;
    for (uint32_t i = 1; i <= slots_.size(); ++i) {
        const Slot& s = slots_[i - 1];
        if (!s.memory || s.last_use > done || s.last_use >= frame) continue;
        if (s.state != State::Resident && s.state != State::Released) continue;
        if (!oldest || s.last_use < slots_[oldest - 1].last_use) oldest = i;
    }
    if (!oldest) return false;
    if (slots_[oldest - 1].state == State::Resident) ++stats_.evictions;
    drop(oldest);
    return true;
}

void TexturePool::uploads(uint32_t frame, uint32_t done, uint64_t byte_budget, std::vector<Upload>& out) {
    bool evicted = false;
    {
        std::lock_guard<std::mutex> l(lock_);
        uint64_t spent = 0;
        while (!pending_.empty()) {
            const TextureId id = pending_.front();
            Slot* s = find(id);
            if (!s || s->state != State::Pending) {
                pending_.pop_front();
                continue;
            }
            const uint64_t bytes = (uint64_t)s->pitch * s->h;
            if (spent && spent + bytes > byte_budget) break;
            if (bytes > budget_) {
                ++stats_.refused;
                --stats_.pending;
                pending_.pop_front();
                s->state = State::Released;
                s->last_use = 0;
                continue;
            }
            uint32_t offset = 0;
            bool placed = false;
            for (;;) {
                if (stats_.bytes + bytes <= budget_ && memory_->alloc((uint32_t)bytes, &offset)) {
                    placed = true;
                    break;
                }
                const uint32_t before = (uint32_t)stats_.evictions;
                if (!evict_one(frame, done)) break;
                if ((uint32_t)stats_.evictions != before) evicted = true;
            }
            if (!placed) break;
            s = find(id);
            pending_.pop_front();
            --stats_.pending;
            s->state = State::Resident;
            s->memory = true;
            s->offset = offset;
            s->upload_frame = frame;
            s->last_use = frame;
            stats_.bytes += bytes;
            ++stats_.resident;
            ++stats_.uploads;
            stats_.upload_bytes += bytes;
            spent += bytes;
            out.push_back({id, offset, s->staging, s->pitch, s->w, s->h});
        }
    }
    if (evicted && on_evict_) on_evict_();
}

uint64_t TexturePool::update(TextureId id, const Rect& r, uint32_t staging_offset, uint32_t staging_pitch) {
    std::lock_guard<std::mutex> l(lock_);
    const Slot* s = find(id);
    if (!s || (s->state != State::Pending && s->state != State::Resident) || r.empty() || r.x < 0 || r.y < 0 ||
        (uint32_t)r.right() > s->w || (uint32_t)r.bottom() > s->h)
        return 0;
    patches_.push_back({id, r, staging_offset, staging_pitch, ++queued_serial_});
    return queued_serial_;
}

void TexturePool::updates(uint32_t frame, std::vector<Patch>& out) {
    std::lock_guard<std::mutex> l(lock_);
    while (!patches_.empty()) {
        const Queued& q = patches_.front();
        Slot* s = find(q.id);
        if (s && s->state == State::Pending) break;
        if (!s || !s->memory || s->state != State::Resident) {
            if (staging_) staging_->free(q.staging);
        } else {
            out.push_back({q.id, (uint32_t)q.r.x, (uint32_t)q.r.y, (uint32_t)q.r.w, (uint32_t)q.r.h,
                           s->offset + (uint32_t)q.r.y * s->pitch + (uint32_t)q.r.x * 4, s->pitch, q.staging,
                           q.staging_pitch, q.serial});
            s->last_use = std::max(s->last_use, frame);
            staging_after_.push_back({frame, q.staging});
            ++stats_.patches;
            stats_.patch_bytes += (uint64_t)q.staging_pitch * q.r.h;
        }
        applied_serial_ = q.serial;
        patches_.pop_front();
    }
}

uint64_t TexturePool::queued_serial() const {
    std::lock_guard<std::mutex> l(lock_);
    return queued_serial_;
}

uint64_t TexturePool::applied_serial() const {
    std::lock_guard<std::mutex> l(lock_);
    return applied_serial_;
}

const TexturePool::Texture* TexturePool::use(TextureId id, uint32_t frame) {
    std::lock_guard<std::mutex> l(lock_);
    Slot* s = find(id);
    if (!s || !s->memory) return nullptr;
    s->last_use = std::max(s->last_use, frame);
    static thread_local Texture t;
    t = {s->offset, s->w, s->h, s->pitch};
    return &t;
}

TexturePool::Stats TexturePool::stats() const {
    std::lock_guard<std::mutex> l(lock_);
    return stats_;
}

namespace {
std::atomic<TexturePool*> g_pool{nullptr};
}

void set_texture_pool(TexturePool* pool) { g_pool = pool; }

void release_texture(TextureId id) {
    if (TexturePool* pool = g_pool.load()) pool->release(id);
}

namespace {
std::atomic<bool> g_pictures_from_textures{false};
}

bool image_texture_alive(const Image& img) {
    TexturePool* pool = g_pool.load();
    return pool && img.texture.id && pool->usable(img.texture.id);
}
bool pictures_from_textures() { return g_pictures_from_textures.load(); }
void set_pictures_from_textures(bool on) { g_pictures_from_textures = on; }

void ImageTexture::reset() {
    if (id) release_texture(id);
    id = 0;
    pixels = nullptr;
    count = 0;
}

int texture_bucket(int drawn) {
    if (drawn <= 256) return 256;
    if (drawn <= 512) return 512;
    return 1024;
}

DrawList* ListExchange::acquire() {
    std::lock_guard<std::mutex> l(lock_);
    for (int i = 0; i < 3; ++i)
        if (i != published_ && i != current_) {
            building_ = i;
            return &lists_[i];
        }
    return nullptr;
}

void ListExchange::publish(DrawList* list) {
    std::lock_guard<std::mutex> l(lock_);
    const int index = (int)(list - lists_);
    if (index < 0 || index >= 3) return;
    published_ = index;
    building_ = -1;
    serials_[index] = ++published_count_;
}

bool ListExchange::pending() const {
    std::lock_guard<std::mutex> l(lock_);
    return published_ >= 0;
}

int ListExchange::peek() const {
    std::lock_guard<std::mutex> l(lock_);
    return published_;
}

DrawList* ListExchange::take(int* index, bool* fresh) {
    std::lock_guard<std::mutex> l(lock_);
    *fresh = false;
    if (published_ >= 0) {
        current_ = published_;
        published_ = -1;
        *fresh = true;
        taken_serial_ = serials_[current_];
    }
    *index = current_;
    return current_ >= 0 ? &lists_[current_] : nullptr;
}

GpuLink::GpuLink(StagingRing* staging, TexturePool* pool, ListExchange* exchange)
    : staging_(staging), pool_(pool), exchange_(exchange) {}

DrawList& GpuLink::begin_frame(int pw, int ph, int lw, int lh) {
    ++frame_;
    ++stats_.frames;
    copied_ = 0;
    if (frame_ % 30 == 0 || layer_bytes_ > kLayerBudget) {
        std::vector<std::pair<uint64_t, uint64_t>> by_age;
        for (auto it = cache_.begin(); it != cache_.end();) {
            if (frame_ - it->second.frame > kLayerFrames || !pool_->usable(it->second.id)) {
                release_texture(it->second.id);
                layer_bytes_ -= std::min<uint64_t>(layer_bytes_, (uint64_t)texture_pitch(it->second.w) * it->second.h);
                it = cache_.erase(it);
            } else {
                by_age.push_back({it->second.frame, it->first});
                ++it;
            }
        }
        if (layer_bytes_ > kLayerBudget) {
            std::sort(by_age.begin(), by_age.end());
            for (const auto& [frame, key] : by_age) {
                if (layer_bytes_ <= kLayerBudget * 3 / 4 || frame + 1 >= frame_) break;
                const Layer& l = cache_[key];
                release_texture(l.id);
                layer_bytes_ -= std::min<uint64_t>(layer_bytes_, (uint64_t)texture_pitch(l.w) * l.h);
                cache_.erase(key);
            }
        }
    }
    release_retired();
    atlas_reset_ = false;
    atlas_used_.clear();
    if (atlas_id_ && !pool_->usable(atlas_id_)) {
        atlas_id_ = kNoTexture;
        ++stats_.atlas_resets;
    }
    list_ = exchange_->acquire();
    list_->reset(pw, ph, lw, lh);
    list_->set_reorder(shape_program_ && !layers_only_);
    scratch_.reset(pw, ph, lw, lh);
    return scratch_;
}

namespace {

Rect quad_bounds(const Quad& q) {
    if (q.op == Op::RoundedStroke) return {q.r.x - q.i[1], q.r.y - q.i[1], q.r.w + 2 * q.i[1], q.r.h + 2 * q.i[1]};
    return q.r;
}

Rect join_rects(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    return {x0, y0, std::max(a.right(), b.right()) - x0, std::max(a.bottom(), b.bottom()) - y0};
}

bool is_mark(Op op) { return op == Op::Circle || op == Op::Ring || op == Op::Line; }

struct Hash {
    uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    void u32(uint32_t v) { bytes(&v, 4); }
    void f32(float v) { bytes(&v, 4); }
};

}

void GpuLink::layers(size_t first, size_t end) {
    draw_stats::SectionScope timed(draw_stats::kSecLayers);
    const auto& quads = scratch_.quads();
    const auto& clips = scratch_.clips();
    end = std::min(end, quads.size());
    const Rect frame{0, 0, scratch_.pixel_width(), scratch_.pixel_height()};
    size_t start = first;
    Rect box;
    auto close_group = [&](size_t n) {
        if (n > start) emit_layer(start, n, box);
        start = n + 1;
        box = Rect{};
    };
    for (size_t n = first; n < end; ++n) {
        const Quad& q = quads[n];
        const Rect clip = q.clip < clips.size() ? clips[q.clip] : Rect{};
        const Rect b = quad_bounds(q).intersect(q.op == Op::Clear ? frame : clip).intersect(frame);
        if (!layers_only_ && q.op != Op::Clear) {
            if (b.empty() && q.op != Op::Line && q.op != Op::Image && q.op != Op::ImageRounded) continue;
            if (shape_program_ && q.op == Op::ImageRounded && q.image) {
                close_group(n);
                rounded_picture(q, clip);
                continue;
            }
            pieces_.clear();
            if (atlas_pieces(q, n, pieces_)) {
                close_group(n);
                if (q.op == Op::Fill || q.op == Op::Gradient) ++stats_.solids;
                add_direct(pieces_, clip);
                continue;
            }
            if (q.op == Op::Glyph && q.i[3] && q.mask) ++stats_.atlas_fallbacks;
        }
        if (((q.op == Op::Fill || q.op == Op::Clear) && (int64_t)b.w * b.h > kMaxGroupPixels) ||
            q.op == Op::Gradient || (q.op == Op::Fill && q.i[4] == kSolidFill)) {
            close_group(n);
            ++stats_.solids;
            list_->push_clip(q.op == Op::Clear ? frame : clip);
            list_->add(q, q.r);
            list_->pop_clip();
            continue;
        }
        if (n > start) {
            const Rect near{box.x - kJoin, box.y - kJoin, box.w + 2 * kJoin, box.h + 2 * kJoin};
            const Rect grown = join_rects(box, b);
            const bool same_kind = is_mark(q.op) == is_mark(quads[start].op);
            if (b.empty() ||
                (same_kind && !near.intersect(b).empty() && (int64_t)grown.w * grown.h <= kMaxGroupPixels)) {
                box = grown;
                continue;
            }
            emit_layer(start, n, box);
            start = n;
        }
        box = b;
    }
    if (end > start) emit_layer(start, end, box);
}

namespace {
bool contains(const Rect& outer, const Rect& inner) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

void crop_span(uint16_t& a, uint16_t& b, int head, int tail) {
    if (a == b) return;
    if (a < b) {
        a = (uint16_t)(a + head);
        b = (uint16_t)(b - tail);
    } else {
        a = (uint16_t)(a - head);
        b = (uint16_t)(b + tail);
    }
}

bool cropped(Quad& o, const Rect& clip) {
    const Rect r = o.r.intersect(clip);
    if (r.empty()) return false;
    crop_span(o.u0, o.u1, r.x - o.r.x, o.r.right() - r.right());
    crop_span(o.v0, o.v1, r.y - o.r.y, o.r.bottom() - r.bottom());
    o.r = r;
    return true;
}
}

void GpuLink::add_direct(const std::vector<Quad>& pieces, const Rect& clip) {
    const Rect frame{0, 0, list_->pixel_width(), list_->pixel_height()};
    for (Quad o : pieces) {
        if (o.op != Op::Gradient && !contains(clip, o.r) && !cropped(o, clip)) continue;
        Rect use = clip;
        if (contains(clip, o.r)) {
            const auto& batches = list_->batches();
            use = !batches.empty() && contains(batches.back().clip, o.r) ? batches.back().clip : frame;
        }
        list_->push_clip(use);
        if (list_->add(o, o.r)) {
            list_->count_direct();
            ++stats_.direct;
        }
        list_->pop_clip();
    }
}

namespace {

enum ShapeKind : uint64_t { kCornerSprite = 1, kRingCornerSprite = 2, kDiscSprite = 3, kRingSprite = 4 };

uint64_t shape_key(ShapeKind kind, int radius, int thickness) {
    return (1ull << 63) | ((uint64_t)kind << 56) | ((uint64_t)(uint16_t)radius << 16) | (uint16_t)thickness;
}

Quad atlas_piece(Op op, const Rect& r, Color c, TextureId atlas) {
    Quad o;
    o.op = op;
    o.r = r;
    o.color = c;
    o.tex = atlas;
    o.u0 = o.v0 = o.u1 = o.v1 = UiAtlas::kWhite / 2;
    return o;
}

void push_white(std::vector<Quad>& out, const Rect& r, Color c, TextureId atlas) {
    if (!r.empty()) out.push_back(atlas_piece(Op::Fill, r, c, atlas));
}

void push_corners(std::vector<Quad>& out, Op op, const Rect& r, int radius, const UiAtlas::Sprite& s, Color c,
                  TextureId atlas) {
    for (int k = 0; k < 4; ++k) {
        const bool right = k & 1, lower = k & 2;
        Quad o = atlas_piece(op, {right ? r.right() - radius : r.x, lower ? r.bottom() - radius : r.y, radius, radius}, c,
                             atlas);
        const uint16_t u0 = s.x, u1 = (uint16_t)(s.x + radius), v0 = s.y, v1 = (uint16_t)(s.y + radius);
        o.u0 = right ? u1 : u0;
        o.u1 = right ? u0 : u1;
        o.v0 = lower ? v1 : v0;
        o.v1 = lower ? v0 : v1;
        out.push_back(o);
    }
}

bool row_centred(Color top, Color bottom, int h, Color* first, Color* last) {
    uint32_t a = 0, b = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        const int t = (int)((top >> sh) & 255), u = (int)((bottom >> sh) & 255);
        const float step = (u - t) * 0.5f / (h - 1);
        const int x = (int)lroundf(t - step), y = (int)lroundf(u + step);
        if (x < -2 || x > 257 || y < -2 || y > 257) return false;
        a |= (uint32_t)std::min(255, std::max(0, x)) << sh;
        b |= (uint32_t)std::min(255, std::max(0, y)) << sh;
    }
    *first = a;
    *last = b;
    return true;
}

void push_gradient(std::vector<Quad>& out, const Quad& q, TextureId atlas) {
    const Rect& r = q.r;
    if (r.h <= 1 || q.color == q.color2) {
        out.push_back(atlas_piece(Op::Fill, r, q.color, atlas));
        return;
    }
    Color first = 0, last = 0;
    const bool straight_ramp = (q.color >> 24) == (q.color2 >> 24) || (q.color & 0xFFFFFF) == (q.color2 & 0xFFFFFF);
    if (straight_ramp && row_centred(q.color, q.color2, r.h, &first, &last)) {
        Quad o = atlas_piece(Op::Gradient, r, first, atlas);
        o.color2 = last;
        out.push_back(o);
        return;
    }
    for (int i = 0; i < r.h; ++i)
        out.push_back(atlas_piece(Op::Fill, {r.x, r.y + i, r.w, 1}, mix(q.color, q.color2, i * 255 / (r.h - 1)), atlas));
}

}

const UiAtlas::Sprite* GpuLink::atlas_shape(Op op, int radius, int thickness) {
    const bool round = op == Op::Circle || op == Op::Ring;
    ShapeKind kind = kCornerSprite;
    if (op == Op::RoundedStroke && thickness < radius) kind = kRingCornerSprite;
    else if (op == Op::Circle) kind = kDiscSprite;
    else if (op == Op::Ring) kind = kRingSprite;
    if (kind == kCornerSprite || kind == kDiscSprite) thickness = 0;
    if (kind == kRingSprite) thickness = std::min(thickness, radius + 1);
    const int size = round ? 2 * radius + 1 : radius;
    if (radius <= 0 || size + 2 > UiAtlas::kSize) return nullptr;
    if (!atlas_id_ && !make_atlas_texture()) return nullptr;
    const uint64_t key = shape_key(kind, radius, thickness);
    if (const UiAtlas::Sprite* found = atlas_.find(key)) return found;
    Quad shape;
    shape.op = kind == kCornerSprite ? Op::RoundedFill : kind == kRingCornerSprite ? Op::RoundedStroke : op;
    shape.color = 0xFFFFFFFFu;
    if (round) {
        shape.r = {0, 0, size, size};
        shape.i[0] = radius;
        shape.i[1] = radius;
        shape.i[2] = radius;
        shape.i[3] = thickness;
    } else {
        shape.r = {0, 0, 2 * radius, 2 * radius};
        shape.i[0] = radius;
        shape.i[1] = thickness;
    }
    shape_list_.reset(shape.r.w, shape.r.h, shape.r.w, shape.r.h);
    shape_list_.add(shape, shape.r);
    const size_t n = (size_t)size * size;
    const Rect region{0, 0, size, size};
    black_.assign(n, 0xFF000000u);
    white_.assign(n, 0xFFFFFFFFu);
    SoftwareBackend backend;
    backend.set_target(nullptr, shape.r.w, shape.r.h);
    backend.render_region(shape_list_, 0, 1, region, black_.data());
    backend.render_region(shape_list_, 0, 1, region, white_.data());
    shape_mask_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        int show = 0;
        for (int sh = 0; sh < 24; sh += 8)
            show = std::max(show, (int)((white_[i] >> sh) & 255) - (int)((black_[i] >> sh) & 255));
        shape_mask_[i] = (uint8_t)(255 - std::min(255, std::max(0, show)));
    }
    const UiAtlas::Sprite* s = atlas_.add_mask(key, shape_mask_.data(), size, size, size);
    if (!s && reset_atlas()) s = atlas_.add_mask(key, shape_mask_.data(), size, size, size);
    if (s) ++stats_.shape_sprites;
    return s;
}

bool GpuLink::shape_piece(const Quad& q, std::vector<Quad>& out) {
    Quad o;
    o.op = q.op;
    o.color = q.color;
    switch (q.op) {
    case Op::RoundedFill:
    case Op::RoundedStroke: {
        const Rect& r = q.r;
        const int radius = std::min(q.i[0], std::min(r.w, r.h) / 2), t = q.op == Op::RoundedStroke ? q.i[1] : 0;
        if (radius <= 0 || (q.op == Op::RoundedStroke && (t <= 0 || t >= radius))) return false;
        const bool interior = q.op == Op::RoundedFill && (int64_t)r.w * r.h > kShapeInteriorPixels;
        if (interior && !atlas_id_ && !make_atlas_texture()) return false;
        o.shape_box = r;
        o.shape[0] = r.w * 0.5f;
        o.shape[1] = r.h * 0.5f;
        o.shape[2] = (float)radius;
        o.shape[3] = q.op == Op::RoundedStroke ? (float)t : kShapeSolid;
        if (interior) {
            push_white(out, {r.x + radius, r.y, r.w - 2 * radius, radius}, q.color, atlas_id_);
            push_white(out, {r.x, r.y + radius, r.w, r.h - 2 * radius}, q.color, atlas_id_);
            push_white(out, {r.x + radius, r.bottom() - radius, r.w - 2 * radius, radius}, q.color, atlas_id_);
        }
        const size_t first = out.size();
        Rect parts[8];
        int n = 0;
        if (q.op == Op::RoundedStroke) {
            parts[n++] = {r.x + radius, r.y, r.w - 2 * radius, t};
            parts[n++] = {r.x + radius, r.bottom() - t, r.w - 2 * radius, t};
            parts[n++] = {r.x, r.y + radius, t, r.h - 2 * radius};
            parts[n++] = {r.right() - t, r.y + radius, t, r.h - 2 * radius};
        }
        if (q.op == Op::RoundedStroke || interior)
            for (int k = 0; k < 4; ++k)
                parts[n++] = {k & 1 ? r.right() - radius : r.x, k & 2 ? r.bottom() - radius : r.y, radius, radius};
        else
            parts[n++] = r;
        for (int k = 0; k < n; ++k) {
            if (parts[k].empty()) continue;
            o.r = parts[k];
            out.push_back(o);
        }
        ++stats_.shapes;
        stats_.shape_quads += out.size() - first;
        return true;
    }
    case Op::Circle:
    case Op::Ring: {
        const int radius = q.i[2], t = q.op == Op::Ring ? q.i[3] : 0;
        if (radius > 0 && (q.op == Op::Circle || t > 0)) {
            const float edge = radius - 0.5f;
            o.r = o.shape_box = {q.i[0] - radius, q.i[1] - radius, 2 * radius + 1, 2 * radius + 1};
            o.shape[0] = o.shape[1] = o.shape[2] = edge;
            o.shape[3] = q.op == Op::Ring ? (float)t : kShapeSolid;
            out.push_back(o);
            ++stats_.shape_quads;
        }
        ++stats_.shapes;
        return true;
    }
    default: return false;
    }
}

void GpuLink::rounded_picture(const Quad& q, const Rect& clip) {
    draw_stats::SectionScope timed(draw_stats::kSecPictures);
    const TextureId id = texture_for(*q.image);
    if (!id) return;
    ++stats_.pictures;
    ++stats_.rounded_pictures;
    Quad o = q;
    o.tex = id;
    o.image = nullptr;
    o.shape[0] = q.r.w * 0.5f;
    o.shape[1] = q.r.h * 0.5f;
    o.shape[2] = (float)std::max(0, q.i[0]);
    o.shape[3] = 0;
    list_->push_clip(clip);
    list_->add(o, o.r);
    list_->pop_clip();
}

bool GpuLink::atlas_pieces(const Quad& q, size_t index, std::vector<Quad>& out) {
    if (shape_program_ && shape_piece(q, out)) return true;
    switch (q.op) {
    case Op::Fill:
    case Op::Gradient: {
        const TextureId tex = atlas_id_ || make_atlas_texture() ? atlas_id_ : kNoTexture;
        if (q.op == Op::Gradient) push_gradient(out, q, tex);
        else out.push_back(atlas_piece(Op::Fill, q.r, q.color, tex));
        return true;
    }
    case Op::Glyph: {
        if (!q.i[3] || !q.mask) return false;
        const UiAtlas::Sprite* s = atlas_glyph(q, index);
        if (!s) return false;
        Quad o = atlas_piece(Op::Glyph, q.r, q.color, atlas_id_);
        o.u0 = s->x;
        o.v0 = s->y;
        o.u1 = (uint16_t)(s->x + s->w);
        o.v1 = (uint16_t)(s->y + s->h);
        out.push_back(o);
        return true;
    }
    case Op::RoundedFill: {
        const Rect& r = q.r;
        const int radius = std::min(q.i[0], std::min(r.w, r.h) / 2);
        if (radius > kMaxCornerRadius) return false;
        const UiAtlas::Sprite* s = radius > 0 ? atlas_shape(Op::RoundedFill, radius, 0) : nullptr;
        if (radius > 0 && !s) return false;
        if (!atlas_id_ && !make_atlas_texture()) return false;
        if (s) push_corners(out, Op::RoundedFill, r, radius, *s, q.color, atlas_id_);
        push_white(out, {r.x + radius, r.y, r.w - 2 * radius, radius}, q.color, atlas_id_);
        push_white(out, {r.x, r.y + radius, r.w, r.h - 2 * radius}, q.color, atlas_id_);
        push_white(out, {r.x + radius, r.bottom() - radius, r.w - 2 * radius, radius}, q.color, atlas_id_);
        ++stats_.shapes;
        return true;
    }
    case Op::RoundedStroke: {
        const Rect& r = q.r;
        const int radius = std::min(q.i[0], std::min(r.w, r.h) / 2), t = q.i[1];
        if (radius > kMaxCornerRadius) return false;
        const UiAtlas::Sprite* s = radius > 0 ? atlas_shape(Op::RoundedStroke, radius, t) : nullptr;
        if (radius > 0 && !s) return false;
        if (!atlas_id_ && !make_atlas_texture()) return false;
        push_white(out, {r.x + radius, r.y, r.w - 2 * radius, t}, q.color, atlas_id_);
        push_white(out, {r.x + radius, r.bottom() - t, r.w - 2 * radius, t}, q.color, atlas_id_);
        push_white(out, {r.x, r.y + radius, t, r.h - 2 * radius}, q.color, atlas_id_);
        push_white(out, {r.right() - t, r.y + radius, t, r.h - 2 * radius}, q.color, atlas_id_);
        if (s) push_corners(out, Op::RoundedStroke, r, radius, *s, q.color, atlas_id_);
        ++stats_.shapes;
        return true;
    }
    case Op::Circle:
    case Op::Ring: {
        const int radius = q.i[2];
        if (radius > kMaxDiscRadius) return false;
        ++stats_.shapes;
        if (radius <= 0) return true;
        const UiAtlas::Sprite* s = atlas_shape(q.op, radius, q.i[3]);
        if (!s) {
            --stats_.shapes;
            return false;
        }
        Quad o = atlas_piece(q.op, {q.i[0] - radius, q.i[1] - radius, 2 * radius + 1, 2 * radius + 1}, q.color, atlas_id_);
        o.u0 = s->x;
        o.v0 = s->y;
        o.u1 = (uint16_t)(s->x + s->w);
        o.v1 = (uint16_t)(s->y + s->h);
        out.push_back(o);
        return true;
    }
    default: return false;
    }
}

namespace {
uint64_t glyph_key(const Quad& q) { return (uint64_t)(uint32_t)q.i[1] | ((uint64_t)(uint32_t)q.i[2] << 32); }
}

bool GpuLink::make_atlas_texture() {
    if (atlas_id_) return true;
    const uint32_t bytes = UiAtlas::kPitch * UiAtlas::kSize;
    uint32_t offset = 0;
    if (!staging_->alloc(bytes, &offset)) {
        owed_ = true;
        return false;
    }
    memcpy(staging_->at(offset), atlas_.pixels(), bytes);
    const TextureId id = pool_->add(UiAtlas::kSize, UiAtlas::kSize, UiAtlas::kPitch, offset, true);
    if (!id) {
        staging_->free(offset);
        owed_ = true;
        return false;
    }
    atlas_.take_dirty();
    atlas_id_ = id;
    return true;
}

bool GpuLink::reset_atlas() {
    if (atlas_reset_) return false;
    atlas_reset_ = true;
    flush_atlas();
    if (atlas_id_) retired_.push_back({atlas_id_, exchange_->published() + 1});
    atlas_id_ = kNoTexture;
    atlas_.reset();
    ++stats_.atlas_resets;
    const auto& quads = scratch_.quads();
    for (uint32_t i : atlas_used_) {
        const Quad& u = quads[i];
        if (!atlas_.add_mask(glyph_key(u), u.mask, u.r.w, u.r.h, u.i[0])) break;
    }
    return make_atlas_texture();
}

const UiAtlas::Sprite* GpuLink::atlas_glyph(const Quad& q, size_t index) {
    if (q.r.w <= 0 || q.r.h <= 0 || q.r.w + 2 > UiAtlas::kSize || q.r.h + 2 > UiAtlas::kSize) return nullptr;
    if (!atlas_id_ && !make_atlas_texture()) return nullptr;
    const uint64_t key = glyph_key(q);
    const UiAtlas::Sprite* s = atlas_.add_mask(key, q.mask, q.r.w, q.r.h, q.i[0]);
    if (!s && reset_atlas()) s = atlas_.add_mask(key, q.mask, q.r.w, q.r.h, q.i[0]);
    if (s) atlas_used_.push_back((uint32_t)index);
    return s;
}

void GpuLink::flush_atlas() {
    if (!atlas_id_ || !atlas_.dirty()) return;
    std::vector<Rect> kept;
    for (const Rect& r : atlas_.take_dirty()) {
        const uint32_t pitch = (uint32_t)r.w * 4, bytes = pitch * (uint32_t)r.h;
        uint32_t offset = 0;
        if (!staging_->alloc(bytes, &offset)) {
            kept.push_back(r);
            owed_ = true;
            continue;
        }
        uint8_t* dst = staging_->at(offset);
        for (int y = 0; y < r.h; ++y)
            memcpy(dst + (size_t)y * pitch, atlas_.pixels() + (size_t)(r.y + y) * UiAtlas::kSize + r.x, pitch);
        if (!pool_->update(atlas_id_, r, offset, pitch)) {
            staging_->free(offset);
            continue;
        }
        ++stats_.atlas_uploads;
        stats_.atlas_bytes += bytes;
    }
    atlas_.keep_dirty(kept);
}

void GpuLink::release_retired() {
    const uint64_t taken = exchange_->taken();
    for (size_t i = 0; i < retired_.size();) {
        if (taken > retired_[i].serial) {
            pool_->release(retired_[i].id);
            retired_[i] = retired_.back();
            retired_.pop_back();
        } else {
            ++i;
        }
    }
}

void GpuLink::emit_layer(size_t first, size_t end, const Rect& box) {
    if (box.empty()) return;
    ++stats_.layers;
    const auto& quads = scratch_.quads();
    const auto& clips = scratch_.clips();
    Hash h;
    h.u32((uint32_t)box.w);
    h.u32((uint32_t)box.h);
    const int ox = box.x, oy = box.y;
    for (size_t n = first; n < end; ++n) {
        const Quad& q = quads[n];
        h.u32((uint32_t)q.op);
        h.u32(q.color);
        h.u32(q.color2);
        const Rect c = (q.clip < clips.size() ? clips[q.clip] : Rect{}).intersect(box);
        const int32_t rect[8] = {q.r.x - ox, q.r.y - oy, q.r.w, q.r.h, c.x - ox, c.y - oy, c.w, c.h};
        h.bytes(rect, sizeof rect);
        switch (q.op) {
        case Op::Circle:
        case Op::Ring: {
            const int32_t v[4] = {q.i[0] - ox, q.i[1] - oy, q.i[2], q.i[3]};
            h.bytes(v, sizeof v);
            break;
        }
        case Op::Line:
            h.f32(q.f[0] - ox);
            h.f32(q.f[1] - oy);
            h.f32(q.f[2] - ox);
            h.f32(q.f[3] - oy);
            h.f32(q.f[4]);
            break;
        case Op::Glyph:
            if (q.i[3]) {
                h.u32((uint32_t)q.i[1]);
                h.u32((uint32_t)q.i[2]);
            } else {
                for (int y = 0; y < q.r.h; ++y) h.bytes(q.mask + (size_t)y * q.i[0], (size_t)q.r.w);
            }
            break;
        case Op::Image:
        case Op::ImageRounded:
            if (q.image && !q.image->px.empty()) {
                const Image& img = *q.image;
                const uint64_t serial = image_serial(img);
                h.bytes(&serial, sizeof serial);
                h.u32((uint32_t)img.w);
                h.u32((uint32_t)img.h);
            }
            h.bytes(q.i, sizeof q.i);
            break;
        default: h.bytes(q.i, sizeof q.i); break;
        }
    }
    auto found = cache_.find(h.h);
    if (found != cache_.end() && (found->second.w != box.w || found->second.h != box.h || !pool_->usable(found->second.id))) {
        release_texture(found->second.id);
        layer_bytes_ -= std::min<uint64_t>(layer_bytes_, (uint64_t)texture_pitch(found->second.w) * found->second.h);
        cache_.erase(found);
        found = cache_.end();
    }
    TextureId id;
    if (found != cache_.end()) {
        ++stats_.hits;
        found->second.frame = frame_;
        id = found->second.id;
    } else {
        ++stats_.misses;
        const uint64_t t0 = platform_clock_us ? platform_clock_us() : 0;
        const size_t n = (size_t)box.w * box.h;
        const Quad& q0 = quads[first];
        const Rect c0 = q0.clip < clips.size() ? quad_bounds(q0).intersect(clips[q0.clip]) : Rect{};
        const bool covered = (q0.op == Op::Fill || q0.op == Op::Gradient || q0.op == Op::Clear) &&
                             (q0.op == Op::Clear || ((q0.color >> 24) == 255 &&
                                                     (q0.op != Op::Gradient || (q0.color2 >> 24) == 255))) &&
                             c0.x <= box.x && c0.y <= box.y && c0.right() >= box.right() && c0.bottom() >= box.bottom();
        black_.assign(n, 0xFF000000u);
        SoftwareBackend backend;
        backend.set_target(nullptr, scratch_.pixel_width(), scratch_.pixel_height());
        backend.render_region(scratch_, first, end, box, black_.data());
        if (covered) white_ = black_;
        else {
            white_.assign(n, 0xFFFFFFFFu);
            backend.render_region(scratch_, first, end, box, white_.data());
        }
        Image layer;
        layer.w = box.w;
        layer.h = box.h;
        layer.px.resize(n);
        bool opaque = true;
        for (size_t i = 0; i < n; ++i) {
            const uint32_t b = black_[i], w = white_[i];
            int show = 0;
            for (int sh = 0; sh < 24; sh += 8) show = std::max(show, (int)((w >> sh) & 255) - (int)((b >> sh) & 255));
            const uint32_t a = (uint32_t)(255 - std::min(255, std::max(0, show)));
            if (a != 255) opaque = false;
            const uint32_t r = std::min(a, (b >> 16) & 255), g = std::min(a, (b >> 8) & 255), bl = std::min(a, b & 255);
            layer.px[i] = (a << 24) | (r << 16) | (g << 8) | bl;
        }
        layer.opaque = opaque;
        stats_.raster_px += n;
        static int logged = 0;
        if (n >= 100000 && lib::log_debug() && logged < 300) {
            ++logged;
            LOGD("rsx ui: layer %dx%d at %d,%d made (%u draws, first op %d, last op %d, frame %llu)", box.w, box.h, box.x,
                 box.y, (unsigned)(end - first), (int)quads[first].op, (int)quads[end - 1].op,
                 (unsigned long long)frame_);
        }
        id = texture_for(layer, true);
        if (t0) stats_.raster_us += platform_clock_us() - t0;
        {
            uint32_t ops = 0;
            for (size_t k = first; k < end; ++k) ops |= 1u << (unsigned)quads[k].op;
            const uint64_t kind = ((uint64_t)box.w << 40) ^ ((uint64_t)box.h << 24) ^ ops;
            MissKind& m = miss_kinds_[kind];
            ++m.n;
            m.px += n;
            if (t0) m.us += platform_clock_us() - t0;
            m.w = box.w, m.h = box.h, m.x = box.x, m.y = box.y, m.draws = (int)(end - first), m.ops = ops;
        }
        if (black_.capacity() > 1024 * 1024) {
            std::vector<uint32_t>().swap(black_);
            std::vector<uint32_t>().swap(white_);
        }
        if (!id) return;
        layer.texture.id = 0;
        cache_[h.h] = {id, box.w, box.h, frame_};
        layer_bytes_ += (uint64_t)texture_pitch(box.w) * box.h;
    }
    Quad o;
    o.op = Op::Image;
    o.r = box;
    o.tex = id;
    o.i[0] = 255;
    list_->add(o, o.r);
}

void GpuLink::picture(const Quad& q, const Image& img) {
    draw_stats::SectionScope timed(draw_stats::kSecPictures);
    const TextureId id = texture_for(img);
    if (!id) return;
    ++stats_.pictures;
    Quad o = q;
    o.tex = id;
    o.image = nullptr;
    const auto& clips = scratch_.clips();
    list_->push_clip(q.clip < clips.size() ? clips[q.clip] : Rect{});
    list_->add(o, o.r);
    list_->pop_clip();
}

std::string GpuLink::take_miss_report(int top) {
    std::vector<MissKind> v;
    v.reserve(miss_kinds_.size());
    for (const auto& e : miss_kinds_) v.push_back(e.second);
    miss_kinds_.clear();
    std::sort(v.begin(), v.end(), [](const MissKind& a, const MissKind& b) { return a.us > b.us; });
    static const char* names[] = {"clear", "fill", "grad", "rfill", "rstroke", "circle", "ring", "line", "img", "rimg", "glyph"};
    std::string out;
    char buf[160];
    for (int i = 0; i < (int)v.size() && i < top; ++i) {
        const MissKind& m = v[i];
        std::string ops;
        for (unsigned b = 0; b < sizeof names / sizeof *names; ++b)
            if (m.ops & (1u << b)) ops += (ops.empty() ? "" : "+") + std::string(names[b]);
        snprintf(buf, sizeof buf, "%s%dx%d %s x%llu %.0f ms (%d draws, last at %d,%d)", out.empty() ? "" : "; ", m.w, m.h,
                 ops.c_str(), (unsigned long long)m.n, m.us / 1000.0, m.draws, m.x, m.y);
        out += buf;
    }
    if ((int)v.size() > top) {
        snprintf(buf, sizeof buf, "; %d more kinds", (int)v.size() - top);
        out += buf;
    }
    return out;
}

GpuLink::Stats GpuLink::take_stats() {
    Stats s = stats_;
    s.cached = cache_.size();
    s.cached_bytes = layer_bytes_;
    stats_ = Stats();
    return s;
}

TextureId GpuLink::texture_for(const Image& img, bool premultiplied) {
    ImageTexture& t = img.texture;
    if (img.lent_bytes) return t.id && pool_->usable(t.id) ? t.id : kNoTexture;
    if (img.px.empty() || img.w <= 0 || img.h <= 0) return kNoTexture;
    if (t.id && t.pixels == img.px.data() && t.count == img.px.size() && pool_->usable(t.id)) return t.id;
    t.reset();
    if (img.w > 4096 || img.h > 4096) return kNoTexture;
    const uint32_t pitch = texture_pitch((uint32_t)img.w);
    const uint64_t bytes = (uint64_t)pitch * img.h;
    uint32_t offset = 0;
    if ((copied_ && copied_ + bytes > kCopyBudget) || !staging_->alloc((uint32_t)bytes, &offset)) {
        owed_ = true;
        ++stats_.owed;
        return kNoTexture;
    }
    copied_ += bytes;
    stats_.copied_bytes += bytes;
    uint8_t* dst = staging_->at(offset);
    for (int y = 0; y < img.h; ++y) {
        const uint32_t* src = img.px.data() + (size_t)y * img.w;
        uint32_t* row = (uint32_t*)(dst + (size_t)y * pitch);
        if (img.opaque || premultiplied) {
            memcpy(row, src, (size_t)img.w * 4);
            continue;
        }
        for (int x = 0; x < img.w; ++x) {
            const uint32_t c = src[x], a = c >> 24;
            if (a == 255) {
                row[x] = c;
                continue;
            }
            const uint32_t r = (((c >> 16) & 255) * a + 127) / 255, g = (((c >> 8) & 255) * a + 127) / 255,
                           b = ((c & 255) * a + 127) / 255;
            row[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    const TextureId id = pool_->add((uint32_t)img.w, (uint32_t)img.h, pitch, offset);
    if (!id) {
        staging_->free(offset);
        owed_ = true;
        return kNoTexture;
    }
    t.id = id;
    t.pixels = img.px.data();
    t.count = img.px.size();
    return id;
}

void GpuLink::publish() {
    if (!list_) return;
    flush_atlas();
    stats_.reordered += list_->reordered();
    list_->set_atlas_serial(pool_->queued_serial());
    exchange_->publish(list_);
    list_ = nullptr;
}

uint64_t (*platform_clock_us)() = nullptr;

}
