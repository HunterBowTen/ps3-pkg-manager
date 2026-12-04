#include "gfx/gpu.h"
#include "gfx/draw_stats.h"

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

TextureId TexturePool::add(uint32_t w, uint32_t h, uint32_t pitch, uint32_t staging_offset) {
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
    pending_.push_back(id);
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
    ++published_count_;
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
    list_ = exchange_->acquire();
    list_->reset(pw, ph, lw, lh);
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
    void ptr(const void* p) { bytes(&p, sizeof p); }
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
    for (size_t n = first; n < end; ++n) {
        const Quad& q = quads[n];
        const Rect b = quad_bounds(q).intersect(q.clip < clips.size() ? clips[q.clip] : frame).intersect(frame);
        if (((q.op == Op::Fill || q.op == Op::Clear) && (int64_t)b.w * b.h > kMaxGroupPixels) ||
            q.op == Op::Gradient || (q.op == Op::Fill && q.i[4] == kSolidFill)) {
            if (n > start) emit_layer(start, n, box);
            start = n + 1;
            box = Rect{};
            ++stats_.solids;
            list_->push_clip(q.op == Op::Clear ? frame : (q.clip < clips.size() ? clips[q.clip] : Rect{}));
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
                h.ptr(img.px.data());
                h.u32((uint32_t)img.w);
                h.u32((uint32_t)img.h);
                h.u32(img.px.front());
                h.u32(img.px[img.px.size() / 2]);
                h.u32(img.px.back());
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
    if (img.px.empty() || img.w <= 0 || img.h <= 0) return kNoTexture;
    ImageTexture& t = img.texture;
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
    exchange_->publish(list_);
    list_ = nullptr;
}

uint64_t (*platform_clock_us)() = nullptr;

}
