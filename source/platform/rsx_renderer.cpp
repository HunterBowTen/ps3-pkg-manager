#include "platform/rsx_renderer.h"

#include <malloc.h>
#ifndef PKGM_RSX_CHECK
#define PKGM_RSX_CHECK 0
#endif
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include <rsx/rsx.h>
#include <sys/systime.h>

#include "core/log.h"
#include "gfx/draw_list.h"
#include "gfx/gpu.h"
#include "pal/services.h"
#include "core/redraw.h"
#include "platform/rsxutil.h"
#include "platform/rsx_check.h"

extern "C" {
extern const u8 ui_vpo[];
extern const u8 ui_shape_vpo[];
extern const u8 solid_fpo[];
extern const u8 textured_fpo[];
extern const u8 shape_fpo[];
extern const u8 textured_rounded_fpo[];
}

namespace rsx_renderer {

namespace {

using gfx::ShapeVertex;
using gfx::Vertex;

constexpr u32 kLists = 3;
constexpr u32 kVertexBufferSize = 3 * 1024 * 1024;
constexpr u64 kTextureBudget = 96ull * 1024 * 1024;
constexpr u64 kUploadBudget = 4ull * 1024 * 1024;
constexpr u32 kTransferMax = 1024;

constexpr u8 kFrameLabel = 253;
constexpr u32 kMaxAhead = 3;

struct Fragment {
    const char* name = "";
    rsxFragmentProgram* program = nullptr;
    u32 offset = 0;
    u32 unit = 0;
};

bool g_ready = false;
rsxVertexProgram* g_vp = nullptr;
void* g_vp_ucode = nullptr;
rsxProgramConst* g_transform = nullptr;
Fragment g_solid, g_textured, g_shape, g_textured_rounded;
bool g_shape_program = false;
u32 g_stride = sizeof(Vertex);
u32 g_max_quads = kVertexBufferSize / (4 * sizeof(Vertex));

u8* g_vb[kLists] = {};
u32 g_vb_offset[kLists] = {};
u32 g_vb_last_use[kLists] = {};
u32 g_vb_quads[kLists] = {};
u32 g_staging_io = 0;


struct LocalMemory : gfx::TextureMemory {
    std::unordered_map<u32, void*> blocks;
    bool alloc(u32 bytes, u32* offset) override {
        void* mem = rsxMemalign(128, bytes);
        if (!mem) return false;
        if (rsxAddressToOffset(mem, offset) != 0) {
            rsxFree(mem);
            return false;
        }
        blocks[*offset] = mem;
        return true;
    }
    void free(u32 offset) override {
        auto it = blocks.find(offset);
        if (it == blocks.end()) return;
        rsxFree(it->second);
        blocks.erase(it);
    }
};

LocalMemory g_memory;
gfx::StagingRing g_staging;
gfx::TexturePool* g_pool = nullptr;
gfx::ListExchange g_exchange;
gfx::GpuLink* g_link = nullptr;

const gfx::DrawList* g_list = nullptr;
int g_list_index = -1;

u32 g_frame = 0;
constexpr u32 kQueued = 8;
u64 g_queued_us[kQueued] = {};
u32 g_seen_frame = 0;
u64 g_latency_sum_us = 0, g_latency_max_us = 0;
u32 g_latency_count = 0, g_seconds = 0;
u32 g_skipped = 0, g_frames = 0, g_lists = 0, g_truncated = 0;
u64 g_draw_sum_us = 0, g_draw_max_us = 0, g_expand_sum_us = 0;
u32 g_batches = 0, g_quads = 0, g_direct = 0, g_batches_skipped = 0;
u64 g_uploads = 0, g_upload_bytes = 0, g_patches = 0, g_patch_bytes = 0;
u32 g_atlas_late = 0;

struct Mark {
    const char* what;
    u32 at;
};
constexpr int kMaxMarks = 24;
Mark g_marks[kMaxMarks];
int g_mark_count = 0;
u32 g_frame_end = 0;
u32 g_cmd_io = 0;

void mark(gcmContextData* ctx, const char* what) {
    if (g_mark_count < kMaxMarks) g_marks[g_mark_count++] = {what, g_cmd_io + (u32)((ctx->current - ctx->begin) * 4)};
}

std::atomic<u32> g_gfx_errors{0}, g_gfx_value{0};
void on_graphics_exception(const u32 val) {
    g_gfx_value = val;
    ++g_gfx_errors;
}
u32 g_gfx_reported = 0;
u32 g_stalled_seconds = 0;

u64 micros() { return (u64)sysGetSystemTime(); }

u32 g_frame_errors = 0;
u32 g_check_errors = 0, g_check_warnings = 0, g_frames_refused = 0;
#if PKGM_RSX_CHECK
std::map<std::string, u32> g_check_seen;
bool checked(const char* what, const rsx_check::Violations& v) {
    if (v.empty()) return true;
    const bool errors = rsx_check::has_errors(v);
    for (const auto& x : v) ++(x.severity == rsx_check::Severity::Error ? g_check_errors : g_check_warnings);
    if (errors) ++g_frame_errors;
    const u32 n = g_check_seen[std::string(what) + (errors ? " (error)" : "")]++;
    if (n < (errors ? 20u : 3u) || n % 3600 == 0) {
        LOG("rsx check: %s (%u times): %s", what, (unsigned)(n + 1), rsx_check::describe(v, errors ? 8 : 4).c_str());
        lib::log_flush();
    }
    return !errors;
}
rsx_check::CommandChecker g_stream;
#define RSX_CHECK(what, call) checked(what, rsx_check::call)
#else
inline bool rsx_unchecked() { return true; }
#define RSX_CHECK(what, call) rsx_unchecked()
#endif

bool load_fragment(const u8* blob, Fragment& out, const char* name, const char* sampler) {
    out.name = name;
    out.program = (rsxFragmentProgram*)blob;
    void* ucode = nullptr;
    u32 size = 0;
    rsxFragmentProgramGetUCode(out.program, &ucode, &size);
    const u32 allocated = size + 256;
    void* mem = rsxMemalign(64, allocated);
    if (!mem || rsxAddressToOffset(mem, &out.offset) != 0) {
        LOG("rsx: no RSX memory for the %s program", name);
        return false;
    }
    memset(mem, 0, allocated);
    memcpy(mem, ucode, size);
    RSX_CHECK(name, check_fragment_program(out.offset, GCM_LOCATION_RSX, size, allocated));
    if (sampler) {
        rsxProgramAttrib* unit = rsxFragmentProgramGetAttrib(out.program, sampler);
        out.unit = unit ? unit->index : 0;
    }
    LOG("rsx: fragment program %s, %u bytes at offset 0x%08x%s%u", name, (unsigned)size, (unsigned)out.offset,
        sampler ? ", texture unit " : "", sampler ? (unsigned)out.unit : 0u);
    return true;
}

u32 remap() {
    const u32 a = GCM_TEXTURE_REMAP_COLOR_A, r = GCM_TEXTURE_REMAP_COLOR_R, g = GCM_TEXTURE_REMAP_COLOR_G;
    return (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
           (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
           (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
           (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
           (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) | (g << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
           (r << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) | (a << GCM_TEXTURE_REMAP_COLOR_A_SHIFT);
}

static_assert(rsx_check::kFilterLinear == GCM_TEXTURE_LINEAR, "linear filter value");
static_assert(rsx_check::kFilterConvolutionMin == GCM_TEXTURE_CONVOLUTION_MIN, "convolution min filter value");
static_assert(rsx_check::kConvolutionQuincunx == GCM_TEXTURE_CONVOLUTION_QUINCUNX, "quincunx value");
static_assert(rsx_check::kConvolutionGaussian == GCM_TEXTURE_CONVOLUTION_GAUSSIAN, "Gaussian value");

rsx_check::TextureFilter g_texture_filter = rsx_check::texture_filter(0);

bool bind_texture(gcmContextData* ctx, u32 unit, u32 offset, u32 w, u32 h, u32 pitch) {
    const u32 format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
    if (!RSX_CHECK("texture", check_texture(offset, GCM_LOCATION_RSX, format, w, h, pitch, 1, false))) return false;
    gcmTexture tex;
    memset(&tex, 0, sizeof tex);
    tex.format = (u8)format;
    tex.mipmap = 1;
    tex.dimension = GCM_TEXTURE_DIMS_2D;
    tex.cubemap = GCM_FALSE;
    tex.remap = remap();
    tex.width = (u16)w;
    tex.height = (u16)h;
    tex.depth = 1;
    tex.location = GCM_LOCATION_RSX;
    tex.pitch = pitch;
    tex.offset = offset;
    rsxLoadTexture(ctx, (u8)unit, &tex);
    rsxTextureControl(ctx, (u8)unit, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(ctx, (u8)unit, 0, (u8)g_texture_filter.min, (u8)g_texture_filter.mag, (u8)g_texture_filter.convolution);
    rsxTextureWrapMode(ctx, (u8)unit, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE,
                       0, GCM_TEXTURE_ZFUNC_LESS, 0);
    return true;
}

void bind_array(gcmContextData* ctx, u8 attr, u32 offset, u8 elems, u8 dtype) {
    RSX_CHECK("vertex array", check_vertex_array(attr, offset, GCM_LOCATION_CELL, g_stride, elems, dtype));
    rsxBindVertexArrayAttrib(ctx, attr, 0, offset, (u8)g_stride, elems, dtype, GCM_LOCATION_CELL);
}

void bind_vertices(gcmContextData* ctx, u32 base) {
    bind_array(ctx, GCM_VERTEX_ATTRIB_POS, base + 0, 2, GCM_VERTEX_DATA_TYPE_F32);
    bind_array(ctx, GCM_VERTEX_ATTRIB_TEX0, base + 8, 2, GCM_VERTEX_DATA_TYPE_F32);
    bind_array(ctx, GCM_VERTEX_ATTRIB_COLOR0, base + 16, 4, GCM_VERTEX_DATA_TYPE_U8);
    if (g_shape_program) bind_array(ctx, GCM_VERTEX_ATTRIB_TEX1, base + 20, 4, GCM_VERTEX_DATA_TYPE_F32);
}

void transfer(gcmContextData* ctx, u32 dst, u32 dst_pitch, u32 src, u32 src_pitch, u32 w, u32 h) {
    rsxSetTransferScaleMode(ctx, GCM_TRANSFER_MAIN_TO_LOCAL, GCM_TRANSFER_SURFACE);
    for (u32 y = 0; y < h; y += kTransferMax)
        for (u32 x = 0; x < w; x += kTransferMax) {
            const u32 bw = w - x < kTransferMax ? w - x : kTransferMax, bh = h - y < kTransferMax ? h - y : kTransferMax;
            if (!RSX_CHECK("upload", check_transfer(GCM_TRANSFER_MAIN_TO_LOCAL, dst, dst_pitch, x, y, src, src_pitch, x, y,
                                                    bw, bh, 4)))
                continue;
            gcmTransferSurface surface;
            memset(&surface, 0, sizeof surface);
            surface.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
            surface.pitch = (u16)dst_pitch;
            surface.offset = dst + y * dst_pitch + x * 4;
            gcmTransferScale scale;
            memset(&scale, 0, sizeof scale);
            scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
            scale.format = GCM_TRANSFER_SCALE_FORMAT_A8R8G8B8;
            scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
            scale.clipW = scale.outW = (u16)bw;
            scale.clipH = scale.outH = (u16)bh;
            scale.ratioX = scale.ratioY = 1 << 20;
            scale.inW = (u16)(bw < 16 ? 16 : (bw + 1) & ~1u);
            scale.inH = (u16)bh;
            scale.pitch = (u16)src_pitch;
            scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
            scale.interp = GCM_TRANSFER_INTERPOLATOR_NEAREST;
            scale.offset = src + y * src_pitch + x * 4;
            rsxSetTransferScaleSurface(ctx, &scale, &surface);
        }
}

void set_state(gcmContextData* ctx) {
    rsxSetUserClipPlaneControl(ctx, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetColorMask(ctx, GCM_COLOR_MASK_B | GCM_COLOR_MASK_G | GCM_COLOR_MASK_R | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(ctx, 0);
    rsxSetDepthTestEnable(ctx, GCM_FALSE);
    rsxSetDepthWriteEnable(ctx, GCM_FALSE);
    rsxSetCullFaceEnable(ctx, GCM_FALSE);
    rsxSetAlphaTestEnable(ctx, GCM_FALSE);
    rsxSetStencilTestEnable(ctx, GCM_FALSE);
    rsxSetShadeModel(ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetZMinMaxControl(ctx, 0, 1, 1);
    rsxSetBlendEnable(ctx, GCM_TRUE);
    rsxSetBlendFunc(ctx, GCM_ONE, GCM_ONE_MINUS_SRC_ALPHA, GCM_ONE, GCM_ONE_MINUS_SRC_ALPHA);
    rsxSetBlendEquation(ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
}

void set_scissor(gcmContextData* ctx, const gfx::Rect& clip) {
    const u32 tw = ps3video::display_width, th = ps3video::display_height;
    const gfx::Rect r = clip.intersect({0, 0, (int)tw, (int)th});
    RSX_CHECK("scissor", check_scissor((u32)r.x, (u32)r.y, (u32)r.w, (u32)r.h, tw, th));
    rsxSetScissor(ctx, (u16)r.x, (u16)r.y, (u16)r.w, (u16)r.h);
}

void draw_quads(gcmContextData* ctx, u32 first_quad, u32 quads) {
    RSX_CHECK("draw", check_draw(GCM_TYPE_QUADS, first_quad * 4, quads * 4));
    RSX_CHECK("draw", check_draw_bounds(first_quad * 4, quads * 4, g_stride, kVertexBufferSize));
    rsxDrawVertexArray(ctx, GCM_TYPE_QUADS, first_quad * 4, quads * 4);
}

void expand(const gfx::DrawList& list, int index) {
    const u64 t0 = micros();
    const auto& quads = list.quads();
    u32 n = (u32)quads.size();
    if (n > g_max_quads) {
        if (g_truncated++ % 60 == 0)
            LOG("rsx: a list of %u quads; only %u fit the vertex buffer", (unsigned)n, (unsigned)g_max_quads);
        n = g_max_quads;
    }
    if (g_shape_program) {
        ShapeVertex* v = (ShapeVertex*)g_vb[index];
        for (u32 i = 0; i < n; ++i) gfx::quad_shape_vertices(quads[i], v + 4 * i);
    } else {
        Vertex* v = (Vertex*)g_vb[index];
        for (u32 i = 0; i < n; ++i) gfx::quad_vertices(quads[i], v + 4 * i);
    }
    g_vb_quads[index] = n;
    __sync_synchronize();
    g_expand_sum_us += micros() - t0;
}

const Fragment* fragment_for(const gfx::Batch& b) {
    if (g_shape_program && b.program == gfx::Program::Shape) return b.tex ? nullptr : &g_shape;
    if (g_shape_program && b.program == gfx::Program::TexturedRounded) return b.tex ? &g_textured_rounded : nullptr;
    if (b.tex) return &g_textured;
    return b.program == gfx::Program::Solid ? &g_solid : nullptr;
}

u32 vertex_outputs(const rsxVertexProgram* vp) { return vp->output_mask; }

u32 fragment_texcoords(const Fragment& f) { return f.program ? f.program->texcoords : 0; }

bool load_vertex_program(const u8* blob, const char* name) {
    g_vp = (rsxVertexProgram*)blob;
    u32 vp_size = 0;
    rsxVertexProgramGetUCode(g_vp, &g_vp_ucode, &vp_size);
    g_transform = rsxVertexProgramGetConst(g_vp, "transform");
    auto attrib = [](const char* attr) {
        rsxProgramAttrib* a = rsxVertexProgramGetAttrib(g_vp, attr);
        return a ? (int)a->index : -1;
    };
    LOG("rsx: vertex program %s, %u bytes; attributes position %d, color %d, uv %d, shape %d; inputs 0x%04x, outputs "
        "0x%08x; transform const %s",
        name, (unsigned)vp_size, attrib("position"), attrib("color"), attrib("uv"), attrib("shape"),
        (unsigned)g_vp->input_mask, (unsigned)g_vp->output_mask, g_transform ? "found" : "MISSING");
    return g_transform != nullptr;
}

bool load_shape_programs() {
    if (!load_vertex_program(ui_shape_vpo, "ui_shape")) return false;
    if (!load_fragment(shape_fpo, g_shape, "shape", nullptr) ||
        !load_fragment(textured_rounded_fpo, g_textured_rounded, "textured_rounded", "image"))
        return false;
    bool linked = true;
    for (const Fragment* f : {&g_solid, &g_textured, &g_shape, &g_textured_rounded})
        linked = RSX_CHECK(f->name, check_program_link(vertex_outputs(g_vp), fragment_texcoords(*f))) && linked;
    return linked;
}

}

bool init(void* host_region, u32 region_size, bool shape_program) {
    const u32 buffers = kLists * kVertexBufferSize;
    if (region_size < buffers + 8 * 1024 * 1024) {
        LOG("rsx: host region too small (%u bytes)", (unsigned)region_size);
        return false;
    }
    u8* base = (u8*)host_region;
    for (u32 i = 0; i < kLists; ++i) {
        g_vb[i] = base + i * kVertexBufferSize;
        if (rsxAddressToOffset(g_vb[i], &g_vb_offset[i]) != 0) {
            LOG("rsx: the vertex buffers are not in RSX-mapped memory");
            return false;
        }
    }
    u8* staging = base + buffers;
    if (rsxAddressToOffset(staging, &g_staging_io) != 0) return false;
    g_staging.init(staging, region_size - buffers);

    if (!load_vertex_program(ui_vpo, "ui")) return false;
    if (!load_fragment(solid_fpo, g_solid, "solid", nullptr) ||
        !load_fragment(textured_fpo, g_textured, "textured", "image"))
        return false;
    if (shape_program) {
        if (load_shape_programs()) {
            g_shape_program = true;
            g_stride = sizeof(ShapeVertex);
            g_max_quads = kVertexBufferSize / (4 * g_stride);
            LOG("rsx: shape program on (data/gpu_shape_program): rounded shapes and covers by signed distance, "
                "vertices %u bytes, %u quads a list",
                (unsigned)g_stride, (unsigned)g_max_quads);
        } else {
            LOG("rsx: shape program NOT started (data/gpu_shape_program); drawing as without it");
            if (!load_vertex_program(ui_vpo, "ui")) return false;
        }
    }

    g_pool = new gfx::TexturePool(&g_memory, &g_staging, kTextureBudget);
    g_pool->set_on_evict([] { lib::request_redraw(); });
    gfx::set_texture_pool(g_pool);
    g_link = new gfx::GpuLink(&g_staging, g_pool, &g_exchange);
    g_link->set_shape_program(g_shape_program);
    gfx::platform_clock_us = [] { return pal::clock().now_us(); };

    *(volatile u32*)gcmGetLabelAddress(kFrameLabel) = 0;
    RSX_CHECK("frame label", check_label(kFrameLabel));
#if PKGM_RSX_CHECK
    LOG("rsx: command check on (PKGM_RSX_CHECK): every call and every frame's commands");
#endif
    g_texture_filter = rsx_check::texture_filter(ps3video::display_width);
    LOG("rsx: texture filter %s for a %u px wide screen", rsx_check::texture_filter_name(g_texture_filter),
        (unsigned)ps3video::display_width);
    gcmSetGraphicsHandler(on_graphics_exception);
    if (gcmContextData* ctx = ps3video::context()) rsxAddressToOffset(ctx->begin, &g_cmd_io);
    LOG("rsx: renderer ready: %ux%u, vertex buffers 3 x %u KB (%u quads each), staging %u MB, texture budget %u MB; "
        "command buffer at RSX offset 0x%08x",
        (unsigned)ps3video::display_width, (unsigned)ps3video::display_height, (unsigned)(kVertexBufferSize / 1024),
        (unsigned)g_max_quads, (unsigned)(g_staging.size() >> 20), (unsigned)(kTextureBudget >> 20), (unsigned)g_cmd_io);
    g_ready = true;
    return true;
}

gfx::GpuLink* link() { return g_link; }

void draw() {
    if (!g_ready) return;
    gcmContextData* ctx = ps3video::context();
    if (!ctx) return;
    const u64 t0 = micros();
    const u32 done = *(volatile u32*)gcmGetLabelAddress(kFrameLabel);
    const u32 frame = g_frame + 1;
    if (frame > kMaxAhead && done + kMaxAhead < frame) {
        if (g_skipped++ % 60 == 0)
            LOG("rsx: the RSX is behind (done %u, frame %u); not drawing this frame (%u skipped)", (unsigned)done,
                (unsigned)frame, (unsigned)g_skipped);
        return;
    }
    g_frame = frame;
    g_mark_count = 0;
    g_pool->collect(done);

    const int next = g_exchange.peek();
    if (next >= 0 && g_vb_last_use[next] <= done) {
        int index = -1;
        bool fresh = false;
        const gfx::DrawList* list = g_exchange.take(&index, &fresh);
        if (list && fresh) {
            expand(*list, index);
            g_list = list;
            g_list_index = index;
            ++g_lists;
        }
    }

    u32* const frame_start = ctx->current;
    g_frame_errors = 0;
    mark(ctx, "uploads");
    bool uploaded = false;
    if (g_list)
        for (const gfx::Batch& b : g_list->batches())
            if (b.tex) g_pool->touch(b.tex, frame);
    std::vector<gfx::TexturePool::Upload> ups;
    g_pool->uploads(frame, done, kUploadBudget, ups);
    for (const auto& u : ups) {
        transfer(ctx, u.offset, u.pitch, g_staging_io + u.staging, u.pitch, u.w, u.h);
        ++g_uploads;
        g_upload_bytes += (u64)u.pitch * u.h;
        uploaded = true;
    }
    mark(ctx, "atlas patches");
    std::vector<gfx::TexturePool::Patch> patches;
    g_pool->updates(frame, patches);
    for (const auto& p : patches) {
        transfer(ctx, p.offset, p.pitch, g_staging_io + p.staging, p.staging_pitch, p.w, p.h);
        ++g_patches;
        g_patch_bytes += (u64)p.staging_pitch * p.h;
        uploaded = true;
    }
    if (g_list && g_pool->applied_serial() < g_list->atlas_serial()) ++g_atlas_late;
    if (uploaded) rsxInvalidateTextureCache(ctx, GCM_INVALIDATE_TEXTURE);

    mark(ctx, "state");
    set_state(ctx);
    const u32 pw = ps3video::display_width, ph = ps3video::display_height;
    if (!g_list || g_list->pixel_width() != (int)pw || g_list->pixel_height() != (int)ph) {
        set_scissor(ctx, {0, 0, (int)pw, (int)ph});
        rsxSetClearColor(ctx, 0xFF000000u);
        rsxClearSurface(ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A);
    } else {
        mark(ctx, "vertex program");
        rsxLoadVertexProgram(ctx, g_vp, g_vp_ucode);
        const f32 transform[4] = {2.0f / pw, -2.0f / ph, -1.0f, 1.0f};
        rsxSetVertexProgramParameter(ctx, g_vp, g_transform, transform);
        mark(ctx, "vertex arrays");
        bind_vertices(ctx, g_vb_offset[g_list_index]);
        rsxInvalidateVertexCache(ctx);
        mark(ctx, "batches");
        const u32 quads = g_vb_quads[g_list_index];
        const Fragment* program = nullptr;
        u32 bound_tex = ~0u, bound_unit = ~0u;
        gfx::Rect scissor{-1, -1, -1, -1};
        u32 drawn = 0;
        for (const gfx::Batch& b : g_list->batches()) {
            if (b.first >= quads) break;
            const u32 count = b.first + b.count > quads ? quads - b.first : b.count;
            const Fragment* fp = fragment_for(b);
            if (!fp) continue;
            const Fragment& f = *fp;
            if (b.tex) {
                if (bound_tex != b.tex || bound_unit != f.unit) {
                    const gfx::TexturePool::Texture* t = g_pool->use(b.tex, frame);
                    if (!t) {
                        ++g_batches_skipped;
                        continue;
                    }
                    if (!bind_texture(ctx, f.unit, t->offset, t->w, t->h, t->pitch))
                        continue;
                    bound_tex = b.tex;
                    bound_unit = f.unit;
                } else {
                    g_pool->use(b.tex, frame);
                }
            }
            if (&f != program) {
                rsxLoadFragmentProgramLocation(ctx, f.program, f.offset, GCM_LOCATION_RSX);
                program = &f;
            }
            if (b.clip.x != scissor.x || b.clip.y != scissor.y || b.clip.w != scissor.w || b.clip.h != scissor.h) {
                set_scissor(ctx, b.clip);
                scissor = b.clip;
            }
            draw_quads(ctx, b.first, count);
            ++drawn;
        }
        g_vb_last_use[g_list_index] = frame;
        g_batches = drawn;
        g_quads = quads;
        g_direct = g_list->direct_quads();
    }
    mark(ctx, "end + frame label");
    set_scissor(ctx, {0, 0, (int)pw, (int)ph});
    rsxSetBlendEnable(ctx, GCM_FALSE);
    rsxSetWriteBackendLabel(ctx, kFrameLabel, frame);
    g_frame_end = g_cmd_io + (u32)((ctx->current - ctx->begin) * 4);
#if PKGM_RSX_CHECK
    rsx_check::Violations found;
    g_stream.reset();
    const bool wrapped = ctx->current < frame_start;
    const u32 io_start = g_cmd_io + (u32)((frame_start - ctx->begin) * 4);
    if (!wrapped) {
        found = g_stream.check(frame_start, (size_t)(ctx->current - frame_start), io_start);
    } else {
        u32* const buffer_end = (u32*)((char*)ctx->begin - g_cmd_io + ps3video::kCommandBufferSize);
        found = g_stream.check(frame_start, buffer_end > frame_start ? (size_t)(buffer_end - frame_start) : 0, io_start);
        const rsx_check::Violations rest = g_stream.check(ctx->begin, (size_t)(ctx->current - ctx->begin), g_cmd_io);
        found.insert(found.end(), rest.begin(), rest.end());
    }
    for (size_t i = 0; i < found.size();)
        if (strcmp(found[i].rule, "CMD-FLOW") == 0 && found[i].severity == rsx_check::Severity::Warning)
            found.erase(found.begin() + i);
        else
            ++i;
    checked("frame commands", found);
    if (g_frame_errors) {
        if (!wrapped) {
            ctx->current = frame_start;
            rsxSetWriteBackendLabel(ctx, kFrameLabel, frame);
            if (g_frames_refused++ < 20 || g_frames_refused % 600 == 0) {
                LOG("rsx check: frame %u refused (%u errors); %u refused so far; its sections (RSX offsets):",
                    (unsigned)frame, (unsigned)g_frame_errors, (unsigned)g_frames_refused);
                for (int i = 0; i < g_mark_count; ++i) LOG("rsx check:   0x%08x %s", (unsigned)g_marks[i].at, g_marks[i].what);
                lib::log_flush();
            }
        } else {
            LOG("rsx check: frame %u has errors but is already partly with the RSX (a wrap)", (unsigned)frame);
        }
    }
#else
    (void)frame_start;
#endif
    g_queued_us[frame % kQueued] = micros();
    ++g_frames;
    const u64 took = micros() - t0;
    g_draw_sum_us += took;
    if (took > g_draw_max_us) g_draw_max_us = took;
}

bool list_waiting() { return g_ready && g_exchange.pending(); }

Queue queue() {
    Queue q;
    if (!g_ready) return q;
    if (const gcmControlRegister* reg = gcmGetControlRegister()) {
        q.get = reg->get;
        q.put = reg->put;
    }
    q.frame = g_frame;
    q.label = *(volatile u32*)gcmGetLabelAddress(kFrameLabel);
    return q;
}

void poll() {
    if (!g_ready || !g_frame) return;
    const u32 done = *(volatile u32*)gcmGetLabelAddress(kFrameLabel);
    if (done == g_seen_frame || done > g_frame || g_frame - done >= kQueued) {
        g_seen_frame = done;
        return;
    }
    g_seen_frame = done;
    const u64 queued = g_queued_us[done % kQueued];
    if (!queued) return;
    const u64 latency = micros() - queued;
    g_latency_sum_us += latency;
    if (latency > g_latency_max_us) g_latency_max_us = latency;
    ++g_latency_count;
}

void tick_second(u32 flips) {
    if (!g_ready) return;
    const gcmControlRegister* reg = gcmGetControlRegister();
    const u32 get = reg ? reg->get : 0, put = reg ? reg->put : 0;
    const u32 errors = g_gfx_errors.load();
    if (errors != g_gfx_reported) {
        LOG("rsx: GRAPHICS EXCEPTION x%u, last value 0x%08x; gcmDumpGraphicsError -> %d",
            (unsigned)(errors - g_gfx_reported), (unsigned)g_gfx_value.load(), (int)gcmDumpGraphicsError());
        g_gfx_reported = errors;
    }
    const bool idle = get == put && *(volatile u32*)gcmGetLabelAddress(kFrameLabel) == g_frame;
    if (flips == 0 && !idle) ++g_stalled_seconds;
    else g_stalled_seconds = 0;
    if (g_stalled_seconds > 0 && (g_stalled_seconds <= 5 || g_stalled_seconds % 10 == 0))
        LOG("rsx: %u flips in 1 s; RSX GET 0x%08x PUT 0x%08x; frame %u, label %u", (unsigned)flips, (unsigned)get,
            (unsigned)put, (unsigned)g_frame, (unsigned)*(volatile u32*)gcmGetLabelAddress(kFrameLabel));
    if (g_stalled_seconds == 2) {
        LOG("rsx: STALLED. Last frame %u, its sections (RSX offsets):", (unsigned)g_frame);
        for (int i = 0; i < g_mark_count; ++i)
            LOG("rsx:   0x%08x %s%s", (unsigned)g_marks[i].at, g_marks[i].what,
                get >= g_marks[i].at && (i + 1 == g_mark_count ? get < g_frame_end : get < g_marks[i + 1].at)
                    ? "   <== GET is here"
                    : "");
        LOG("rsx:   0x%08x end of frame (flip follows)", (unsigned)g_frame_end);
    }
    if (++g_seconds % 10 == 0) {
        const gfx::TexturePool::Stats s = g_pool->stats();
        LOG("rsx: %u frames, %u new lists; last list %u quads (%u direct) in %u draws; PPU per frame avg %.2f ms, max %.2f ms "
            "(making vertices %.2f ms a list); queued -> frame label avg %.2f ms, max %.2f ms (%u seen); "
            "textures %u (%u MB), %u waiting, %llu uploads (%llu KB) in 10 s, %llu evicted in all; "
            "atlas patches %llu (%llu KB), %u frames before their atlas; "
            "staging %u KB used; %u draws left out (textures not ready), %u frames skipped (RSX behind)",
            (unsigned)g_frames, (unsigned)g_lists, (unsigned)g_quads, (unsigned)g_direct, (unsigned)g_batches,
            g_frames ? g_draw_sum_us / 1000.0 / g_frames : 0.0, g_draw_max_us / 1000.0,
            g_lists ? g_expand_sum_us / 1000.0 / g_lists : 0.0,
            g_latency_count ? g_latency_sum_us / 1000.0 / g_latency_count : 0.0, g_latency_max_us / 1000.0,
            (unsigned)g_latency_count, (unsigned)s.resident, (unsigned)(s.bytes >> 20), (unsigned)s.pending,
            (unsigned long long)g_uploads, (unsigned long long)(g_upload_bytes >> 10),
            (unsigned long long)s.evictions, (unsigned long long)g_patches, (unsigned long long)(g_patch_bytes >> 10),
            (unsigned)g_atlas_late, (unsigned)(g_staging.used() >> 10), (unsigned)g_batches_skipped,
            (unsigned)g_skipped);
        if (PKGM_RSX_CHECK && g_seconds % 60 == 0)
            LOG("rsx check: %u errors, %u warnings, %u frames refused so far", (unsigned)g_check_errors,
                (unsigned)g_check_warnings, (unsigned)g_frames_refused);
        g_latency_sum_us = g_latency_max_us = 0;
        g_latency_count = g_frames = g_lists = g_batches_skipped = 0;
        g_draw_sum_us = g_draw_max_us = g_expand_sum_us = 0;
        g_uploads = g_upload_bytes = g_patches = g_patch_bytes = 0;
        g_atlas_late = 0;
    }
    if (flips == 0) lib::log_flush();
}

void shutdown() {
    if (!g_ready) return;
    g_ready = false;
    gcmContextData* ctx = ps3video::context();
    if (!ctx) return;
    const u32 frame = ++g_frame;
    LOG("rsx: shutdown: last frame %u (texture unit and vertex arrays off, frame label)", (unsigned)frame);
    lib::log_flush();
    rsxTextureControl(ctx, (u8)g_textured.unit, GCM_FALSE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
    if (g_shape_program && g_textured_rounded.unit != g_textured.unit)
        rsxTextureControl(ctx, (u8)g_textured_rounded.unit, GCM_FALSE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
    const u8 attrs[] = {GCM_VERTEX_ATTRIB_POS, GCM_VERTEX_ATTRIB_TEX0, GCM_VERTEX_ATTRIB_COLOR0, GCM_VERTEX_ATTRIB_TEX1};
    for (u8 a : attrs) if (a != GCM_VERTEX_ATTRIB_TEX1 || g_shape_program) rsxBindVertexArrayAttrib(ctx, a, 0, 0, 0, 0, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxSetBlendEnable(ctx, GCM_FALSE);
    rsxSetWriteBackendLabel(ctx, kFrameLabel, frame);
    rsxFlushBuffer(ctx);
    volatile u32* label = (volatile u32*)gcmGetLabelAddress(kFrameLabel);
    const u64 start = micros();
    while (*label != frame && micros() - start < 300000) usleep(200);
    const gcmControlRegister* reg = gcmGetControlRegister();
    LOG("rsx: shutdown: %s after %llu us (label %u, GET 0x%08x PUT 0x%08x)",
        *label == frame ? "the RSX finished its last frame" : "the RSX did NOT finish its last frame",
        (unsigned long long)(micros() - start), (unsigned)*label, reg ? (unsigned)reg->get : 0u,
        reg ? (unsigned)reg->put : 0u);
    lib::log_flush();
}

}
