#include "platform/rsx_check.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <utility>

namespace rsx_check {

namespace {

const std::vector<Rule> kRules = {
    {"TEX-LOC", "Texture location is 0 (RSX local) or 1 (main memory); the format word carries location + 1 in two bits.",
     "gcm_sys.h GCM_LOCATION_*; commands_impl.h rsxLoadTexture; RPCS3 RSXTexture.cpp location()"},
    {"TEX-FMT", "Texture colour format is one of GCM_TEXTURE_FORMAT_*; in the command the format byte is the libgcm code (0x80 | format, e.g. 0x85 A8R8G8B8, 0xA5 with LIN).",
     "gcm_sys.h; librsx.a rsxLoadTexture ORs 0x8000 (disassembly); RPCS3 gcm_enums.h CELL_GCM_TEXTURE_A8R8G8B8 = 0x85"},
    {"TEX-SIZE", "Texture width and height are 1..4096.", "nouveau nv30_screen.c max_texture_2d_size = 4096 (NV40 class)"},
    {"TEX-MIP", "Mipmap count is at least 1 and at most 1 + log2(max(width, height)).", "GL/NV40 mip chain; RPCS3 RSXTexture get_exact_mipmap_count()"},
    {"TEX-SWZ-POT", "A swizzled texture has power-of-two width and height; other sizes must be linear (LIN) with a pitch.",
     "nouveau nv30_miptree.c (NPOT textures get a uniform pitch, i.e. linear); NCL GCM texturing notes"},
    {"TEX-SWZ-ALIGN", "Swizzled and cube-map textures start 128-byte aligned.",
     "gcm_sys.h GCM_TEXTURE_SWIZZLE_ALIGN_OFFSET, GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET = 128"},
    {"TEX-LIN-ALIGN", "Linear textures start 128-byte aligned (64 or 128 depending on type; 128 always works).",
     "NCL GCM texturing notes (\"either 64 or 128-byte aligned\", samples use localMemoryAlign(128)); RPCS3 gcm_enums L2 texture cache line 64 local / 128 main; console 2026-12-01: offset 64 mod 128 drew fine (warning only)"},
    {"TEX-LIN-PITCH", "A linear texture's pitch is a multiple of 64 bytes.",
     "nouveau nv30_miptree.c aligns every linear (uniform) pitch to 64; design D7; console 2026-12-01: pitch 1200 drew fine (warning only)"},
    {"TEX-PITCH-MIN", "A linear texture's pitch is at least width x bytes per texel (bytes per row).",
     "gcm_sys.h gcmTexture.pitch (\"size of a texture line in bytes\")"},
    {"TEX-PITCH-FIELD", "The pitch fits the 20-bit field of TEXTURE_CONTROL3 (depth sits above bit 20).",
     "commands_impl.h rsxLoadTexture size1 = depth << 20 | pitch; RPCS3 RSXTexture::pitch() & 0xfffff"},
    {"SURF-FMT", "Colour format is a GCM_SURFACE_* value, depth format Z16 or Z24S8.", "gcm_sys.h GCM_SURFACE_*"},
    {"SURF-LOC", "Surface locations are 0 (local) or 1 (main).", "gcm_sys.h gcmSurface colorLocation/depthLocation"},
    {"SURF-SIZE", "Render target width and height are 1..4096, window offset 0..4095.", "gcm_sys.h gcmSurface width/height/x/y"},
    {"SURF-ALIGN", "Colour and depth offsets are 64-byte aligned (128 for a swizzled target).",
     "gcm_sys.h gcmSurface colorOffset/depthOffset, GCM_SURFACE_LINEAR_ALIGN_OFFSET 64, GCM_SURFACE_SWIZZLE_ALIGN_OFFSET 128; nouveau nv30_state_validate.c (\"hardware rounds down render target offset to 64 bytes\")"},
    {"SURF-PITCH", "Colour pitch is a multiple of 64 and at least width x bytes per pixel; a swizzled target's pitch is 64.",
     "gcm_sys.h gcmSurface colorPitch"},
    {"SURF-ZPITCH", "Depth pitch is a multiple of 64 and at least width x bytes per depth sample.",
     "by analogy with colorPitch (gcm_sys.h documents only depthOffset)"},
    {"SURF-SWZ-POT", "A swizzled render target has power-of-two width and height (SET_SURFACE_FORMAT carries only log2 sizes).",
     "commands_impl.h rsxSetSurface (log2Width/log2Height)"},
    {"DISP-BUFFER", "A scan-out buffer is 64-byte aligned, with a pitch that is a multiple of 64 and at least width x 4.",
     "rsx.h quick guide (\"64-byte aligned buffer\"); gcm_sys.h colorPitch"},
    {"VTX-ATTR", "Vertex attribute index 0..15.", "nv40.h NV40TCL_VTXFMT__SIZE 16"},
    {"VTX-FORMAT", "Attribute elements 0..4 (0 disables), type 1..7 (CELL_GCM_VERTEX_S1..UB256), stride 0..255.",
     "commands_impl.h rsxBindVertexArrayAttrib (u8 stride, 4-bit size field); RPCS3 gcm_enums.h CELL_GCM_VERTEX_*"},
    {"VTX-OFFSET", "Vertex array offset below 0x10000000 (bit 31 is the location; nouveau masks 28 bits), location 0 or 1.",
     "commands_impl.h rsxBindVertexArrayAttrib (location << 31 | offset); nv40.h VTXBUF_ADDRESS_OFFSET_MASK"},
    {"VTX-ALIGN", "Vertex array offset and stride are multiples of 4, and the stride covers the attribute's bytes.",
     "nouveau nv30_vbo.c pads vertex elements to 4 bytes"},
    {"VTX-BOUNDS", "Every vertex a draw reads, at the array's stride, lies inside the vertex buffer the arrays point into.",
     "design §8 #26; GCM_TYPE_QUADS reads 4 vertices a quad from the bound arrays (rsxDrawVertexArray); a 36-byte vertex fits fewer quads than a 20-byte one"},
    {"VTX-INPUT", "Every attribute the vertex program reads (VP_ATTRIB_EN) has an enabled array; an enabled array the program does not read is still fetched.",
     "PSL1GHT commands_impl.h rsxLoadVertexProgramBlock (NV40TCL_VP_ATTRIB_EN = program->input_mask); nv40.h VTXFMT size 0 disables an array"},
    {"VP-OUTPUT", "Every texture coordinate the fragment program reads (its TEX_COORD_CONTROL writes) is written by the vertex program (VP_RESULT_EN bit 14 + n, TEX8/9 at bits 12/13).",
     "PSL1GHT commands_impl.h rsxLoadFragmentProgramLocation (one TEX_COORD_CONTROL per program->texcoords bit) and rsxLoadVertexProgramBlock (VP_RESULT_EN = output_mask); gcm_sys.h GCM_ATTRIB_OUTPUT_MASK_TEX*"},
    {"DRAW-TYPE", "Primitive type 1..10 (GCM_TYPE_POINTS..POLYGON).", "gcm_sys.h GCM_TYPE_*"},
    {"DRAW-RANGE", "A draw has at least one vertex and its last vertex index fits 24 bits (DRAW_ARRAYS start field).",
     "nv40.h NV40TCL_VB_VERTEX_BATCH_START_MASK 0x00ffffff"},
    {"FP-LOC", "Fragment program location 0 (local) or 1 (main).", "commands_impl.h rsxLoadFragmentProgramLocation"},
    {"FP-ALIGN", "Fragment microcode starts 64-byte aligned in local memory, 128 in main memory.",
     "gcm_sys.h GCM_FRAGMENT_UCODE_LOCAL_ALIGN_OFFSET 64, GCM_FRAGMENT_UCODE_MAIN_ALIGN_OFFSET 128"},
    {"FP-SIZE", "Fragment microcode is a whole number of 16-byte instructions.", "fp40 instructions are 4 words (NV_fragment_program2; RPCS3 fragment decompiler)"},
    {"FP-PREFETCH", "The RSX prefetches 16 instructions (256 bytes) past the program: keep that much readable memory after it.",
     "RPCS3 gcm_enums.h CELL_GCM_IDX_FRAGMENT_UCODE_INSTRUCTION_PREFETCH_COUNT = 16"},
    {"XFER-MODE", "Transfer mode 0..3 (GCM_TRANSFER_LOCAL_TO_LOCAL..MAIN_TO_MAIN).", "gcm_sys.h"},
    {"XFER-BPP", "Bytes per pixel 2 or 4: rsxSetTransferImage writes colour format 0 for anything else.",
     "commands_impl.h rsxSetTransferImage"},
    {"XFER-PITCH", "Source and destination pitches are 1..65535 (16-bit fields) and cover a row (width x bpp).",
     "commands_impl.h rsxSetTransferImage (dstPitch << 16 | dstPitch; srcPitch in IMAGE_IN_FORMAT low 16 bits); gcm_sys.h u16 pitch"},
    {"XFER-DST-ALIGN", "Destination offset 64-byte aligned and destination pitch a multiple of 64.",
     "nouveau nv30_transfer.c nv30_transfer_sifm (dst->offset & 63, dst->pitch & 63 rejected)"},
    {"XFER-DST-LOCAL", "A pitched destination should be in local memory (nouveau never blits a pitched surface into system memory).",
     "nouveau nv30_transfer.c nv30_transfer_sifm (dst->domain must be VRAM)"},
    {"XFER-SMALL", "Blits narrower than 16 pixels read 16 source pixels per row; blits of width or height 1 are not used by nouveau.",
     "commands_impl.h rsxSetTransferImage safeDstBltWidth; nouveau nv30_transfer_sifm (w, h >= 2)"},
    {"XFER-SIZE", "Each blit is at most 1024 x 1024 (rsxSetTransferImage splits larger ones).",
     "commands_impl.h rsxSetTransferImage (BLOCK_SIZE 1 << 10); nouveau nv30_transfer_sifm (src w, h <= 1024)"},
    {"XFER-DATA", "Do not use rsxSetTransferData (NV0039): its pitch test sends every call into an endless loop.",
     "commands_impl.h SetTransferData (unsigned pitch < -32768); design §8 #4"},
    {"LABEL-RANGE", "Label index 0..255 (256 labels of 16 bytes).", "gcm_sys.h gcmGetLabelAddress(u8); commands_impl.h offset = 0x10 * index"},
    {"LABEL-RESERVED", "Labels 0..63 belong to the system; use 64..255.", "RPCS3 gcm_enums.h CELL_GCM_INDEX_RANGE_LABEL_MIN = 64 (Sony's enum)"},
    {"SEM-OFFSET", "Semaphore offsets are multiples of 16 below 0x1000.",
     "RPCS3 nv4097.cpp (\"semaphore using unaligned offset\" -> FIFO recovery); 256 labels x 16 bytes"},
    {"REPORT-RANGE", "Local report index 0..2047: GET_REPORT offset below 0x8000 and a multiple of 16.",
     "RPCS3 gcm_enums.h CELL_GCM_INDEX_RANGE_REPORT_LOCAL_COUNT 2048; rsx_utils.cpp \"Local RSX REPORT offset out of range\""},
    {"REPORT-TYPE", "GET_REPORT type 1..5 (pixel count, z-cull stats); a timestamp is type 1. Type 0x10 (old PSL1GHT rsxSetTimeStamp) and 0 are not valid.",
     "RPCS3 nv4097.cpp get_report (\"Bad type\"); PS3DK gcm_command_c.h cellGcmSetTimeStamp (type 1); console test for PSL1GHT PR 181: type 0x10 raised graphics exception 0x106 and stopped the RSX"},
    {"SCISSOR", "Scissor x, y 0..4095, width and height 0..4096, inside the render target.", "commands_inc.h viewport ranges (0..4096); 16-bit fields"},
    {"MEM-RANGE", "Local-memory objects end inside the 256 MB of RSX local memory.", "psdevwiki RSX (256 MB GDDR3); RPCS3 rsx_utils.cpp \"Local RSX offset out of range\""},
    {"CMD-HEADER", "A method header has bits 0-1, 16-17, 29 and 31 clear; other forms are jump (old 0x20000000 | offset, new offset | 1), call (offset | 2) or return (0x00020000).",
     "PSL1GHT rsx_internal.h RSX_METHOD_*; RPCS3 gcm_enums.h RSX_METHOD_*_MASK, RSXFIFO.cpp"},
    {"CMD-COUNT", "A header's count (bits 18-28, at most 0x7ff) of arguments follows it inside the buffer.", "PSL1GHT rsx_internal.h RSX_MAX_METHOD_COUNT"},
    {"CMD-FLOW", "No CALL or RETURN in a frame (the RSX allows one call level; we use none); a JUMP is only the buffer wrap.",
     "RPCS3 RSXFIFO.cpp (\"CALL found inside a subroutine\", \"RET found without corresponding CALL\")"},
    {"CMD-NI", "Non-incrementing headers only for the methods that take a stream (DRAW_ARRAYS, INVALIDATE_VERTEX_FILE, NO_OPERATION).",
     "commands_impl.h (the only RSX_METHOD_NI uses)"},
    {"CMD-UNKNOWN", "Only methods whose arguments have been checked (design §8 #17); add a method to the checker's table after disassembling its helper.",
     "design §8 #17"},
    {"CMD-BEGIN", "SET_BEGIN_END opens with a type 1..10 and closes with 0, never nested; only vertex data and draw methods in between; a frame never ends inside one.",
     "gcm_sys.h GCM_TYPE_*; NV40 / OpenGL begin-end rules"},
    {"CMD-DMA", "Context DMA handles are 0xFEED0000 (local) / 0xFEED0001 (main); the blit surface object is SURFACE2D or SWIZZLE2D.",
     "gcm_sys.h GCM_DMA_MEMORY_*, GCM_CONTEXT_SURFACE2D/SWIZZLE2D"},
};

void add(Violations& out, const char* rule, Severity severity, uint32_t at, const char* fmt, ...)
    __attribute__((format(printf, 5, 6)));
void add(Violations& out, const char* rule, Severity severity, uint32_t at, const char* fmt, ...) {
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    out.push_back({rule, severity, buf, at});
}

constexpr Severity E = Severity::Error;
constexpr Severity W = Severity::Warning;

bool pow2(uint32_t v) { return v && !(v & (v - 1)); }

uint32_t log2_floor(uint32_t v) {
    uint32_t r = 0;
    while (v >>= 1) ++r;
    return r;
}

uint32_t texture_row_bytes(uint32_t base, uint32_t width) {
    switch (base) {
    case 1: return width;
    case 2: case 3: case 4: case 11: case 15: case 18: case 19:
    case 20: case 23: case 24: case 25: case 29:
        return width * 2;
    case 13: case 14: return ((width + 1) / 2) * 4;
    case 5: case 16: case 17: case 21: case 28: case 30: case 31: return width * 4;
    case 26: return width * 8;
    case 27: return width * 16;
    case 6: return ((width + 3) / 4) * 8;
    case 7: case 8: return ((width + 3) / 4) * 16;
    default: return 0;
    }
}

uint32_t texture_rows(uint32_t base, uint32_t height) {
    return (base >= 6 && base <= 8) ? (height + 3) / 4 : height;
}

uint32_t surface_bytes_per_pixel(uint32_t format) {
    switch (format) {
    case 1: case 2: case 3: case 10: return 2;
    case 4: case 5: case 8: case 13: case 14: case 15: case 16: return 4;
    case 9: return 1;
    case 11: return 8;
    case 12: return 16;
    default: return 0;
    }
}

uint32_t vertex_type_bytes(uint32_t type) {
    switch (type) {
    case 1: case 3: case 5: return 2;
    case 2: case 6: return 4;
    case 4: case 7: return 1;
    default: return 0;
    }
}

void check_local_range(Violations& out, uint32_t location, uint64_t offset, uint64_t bytes, const char* what,
                       uint32_t at = 0) {
    if (location == kLocationLocal && offset + bytes > kLocalMemorySize)
        add(out, "MEM-RANGE", E, at, "%s at local offset 0x%08llx + %llu bytes ends past 256 MB", what,
            (unsigned long long)offset, (unsigned long long)bytes);
}

void append_at(Violations& out, Violations&& v, uint32_t at) {
    for (auto& x : v) {
        x.at = at;
        out.push_back(std::move(x));
    }
}

constexpr uint32_t kSemaphoreOffset406E = 0x0064;
constexpr uint32_t kSemaphoreAcquire406E = 0x0068;
constexpr uint32_t kSemaphoreRelease406E = 0x006c;
constexpr uint32_t kNop = 0x0100;
constexpr uint32_t kDmaColorB = 0x018c, kDmaColorA = 0x0194, kDmaZeta = 0x0198, kDmaColorC = 0x01b4, kDmaColorD = 0x01b8;
constexpr uint32_t kClipHorizontal = 0x0200, kClipVertical = 0x0204;
constexpr uint32_t kSurfaceFormat = 0x0208, kPitchA = 0x020c, kOffsetA = 0x0210, kOffsetZeta = 0x0214;
constexpr uint32_t kColorTarget = 0x0220, kPitchZeta = 0x022c;
constexpr uint32_t kScissorHorizontal = 0x08c0, kScissorVertical = 0x08c4;
constexpr uint32_t kShaderProgram = 0x08e4, kTexCoordControl = 0x0b40;
constexpr uint32_t kVertexAttribInputMask = 0x1ff0, kVertexAttribOutputMask = 0x1ff4;
constexpr uint32_t kVertexArrayOffset = 0x1680, kInvalidateVertexFile = 0x1714, kVertexArrayFormat = 0x1740;
constexpr uint32_t kGetReport = 0x1800, kBeginEnd = 0x1808, kDrawArrays = 0x1814;
constexpr uint32_t kTextureControl3 = 0x1840;
constexpr uint32_t kTextureOffset = 0x1a00, kTextureFormat = 0x1a04, kTextureControl0 = 0x1a0c, kTextureImageRect = 0x1a18;
constexpr uint32_t kSemaphoreOffset4097 = 0x1d6c, kBackEndWriteRelease = 0x1d70, kTextureReadRelease = 0x1d74;
constexpr uint32_t k3062DmaDestin = 0x6188, k3062ColorFormat = 0x6300, k3062Pitch = 0x6304, k3062OffsetDestin = 0x630c;
constexpr uint32_t k3089DmaImage = 0xc184, k3089ContextSurface = 0xc198, k3089ColorFormat = 0xc300, k3089Operation = 0xc304;
constexpr uint32_t k3089ImageInSize = 0xc400, k3089ImageInFormat = 0xc404, k3089ImageIn = 0xc40c;

constexpr uint32_t kDmaLocal = 0xFEED0000u, kDmaMain = 0xFEED0001u;
constexpr uint32_t kContextSurface2D = 0x313371C3u, kContextSwizzle2D = 0x31337A73u;

struct Method {
    uint32_t start;
    uint32_t count;
    const char* name;
};

const Method kMethods[] = {
    {0x0050, 1, "NV406E_SET_REFERENCE"},
    {0x0060, 1, "NV406E_SET_CONTEXT_DMA_SEMAPHORE"},
    {0x0064, 1, "NV406E_SEMAPHORE_OFFSET"},
    {0x0068, 1, "NV406E_SEMAPHORE_ACQUIRE"},
    {0x006c, 1, "NV406E_SEMAPHORE_RELEASE"},
    {0x0100, 1, "NV4097_NO_OPERATION"},
    {0x0110, 1, "NV4097_WAIT_FOR_IDLE"},
    {0x018c, 1, "NV4097_SET_CONTEXT_DMA_COLOR_B"},
    {0x0194, 1, "NV4097_SET_CONTEXT_DMA_COLOR_A"},
    {0x0198, 1, "NV4097_SET_CONTEXT_DMA_ZETA"},
    {0x01b4, 2, "NV4097_SET_CONTEXT_DMA_COLOR_C/D"},
    {0x0200, 2, "NV4097_SET_SURFACE_CLIP_HORIZONTAL/VERTICAL"},
    {0x0208, 6, "NV4097_SET_SURFACE_FORMAT/PITCH_A/COLOR_AOFFSET/ZETA_OFFSET/COLOR_BOFFSET/PITCH_B"},
    {0x0220, 1, "NV4097_SET_SURFACE_COLOR_TARGET"},
    {0x022c, 1, "NV4097_SET_SURFACE_PITCH_Z"},
    {0x0280, 4, "NV4097_SET_SURFACE_PITCH_C/D, COLOR_C/DOFFSET"},
    {0x02b8, 1, "NV4097_SET_WINDOW_OFFSET"},
    {0x0304, 1, "NV4097_SET_ALPHA_TEST_ENABLE"},
    {0x0310, 1, "NV4097_SET_BLEND_ENABLE"},
    {0x0314, 2, "NV4097_SET_BLEND_FUNC_SFACTOR/DFACTOR"},
    {0x0320, 1, "NV4097_SET_BLEND_EQUATION"},
    {0x0324, 1, "NV4097_SET_COLOR_MASK"},
    {0x0328, 1, "NV4097_SET_STENCIL_TEST_ENABLE"},
    {0x0368, 1, "NV4097_SET_SHADE_MODE"},
    {0x0370, 1, "NV4097_SET_COLOR_MASK_MRT"},
    {0x0394, 2, "NV4097_SET_CLIP_MIN/MAX"},
    {0x08c0, 2, "NV4097_SET_SCISSOR_HORIZONTAL/VERTICAL"},
    {0x08e4, 1, "NV4097_SET_SHADER_PROGRAM"},
    {0x0a00, 2, "NV4097_SET_VIEWPORT_HORIZONTAL/VERTICAL"},
    {0x0a20, 8, "NV4097_SET_VIEWPORT_OFFSET/SCALE"},
    {0x0a70, 1, "NV4097_SET_DEPTH_MASK"},
    {0x0a74, 1, "NV4097_SET_DEPTH_TEST_ENABLE"},
    {0x0b40, 10, "NV4097_SET_TEX_COORD_CONTROL"},
    {0x0b80, 32, "NV4097_SET_TRANSFORM_PROGRAM"},
    {0x1478, 1, "NV4097_SET_USER_CLIP_PLANE_CONTROL"},
    {0x1680, 16, "NV4097_SET_VERTEX_DATA_ARRAY_OFFSET"},
    {0x1710, 1, "NV4097_INVALIDATE_VERTEX_CACHE_FILE"},
    {0x1714, 1, "NV4097_INVALIDATE_VERTEX_FILE"},
    {0x1740, 16, "NV4097_SET_VERTEX_DATA_ARRAY_FORMAT"},
    {0x1800, 1, "NV4097_GET_REPORT"},
    {0x1808, 1, "NV4097_SET_BEGIN_END"},
    {0x1814, 1, "NV4097_DRAW_ARRAYS"},
    {0x183c, 1, "NV4097_SET_CULL_FACE_ENABLE"},
    {0x1840, 16, "NV4097_SET_TEXTURE_CONTROL3"},
    {0x1a00, 128, "NV4097_SET_TEXTURE_* (units 0-15)"},
    {0x1d60, 1, "NV4097_SET_SHADER_CONTROL"},
    {0x1d6c, 1, "NV4097_SET_SEMAPHORE_OFFSET"},
    {0x1d70, 1, "NV4097_BACK_END_WRITE_SEMAPHORE_RELEASE"},
    {0x1d74, 1, "NV4097_TEXTURE_READ_SEMAPHORE_RELEASE"},
    {0x1d78, 1, "NV4097_SET_ZMIN_MAX_CONTROL"},
    {0x1d88, 1, "NV4097_SET_SHADER_WINDOW"},
    {0x1d8c, 1, "NV4097_SET_ZSTENCIL_CLEAR_VALUE"},
    {0x1d90, 1, "NV4097_SET_COLOR_CLEAR_VALUE"},
    {0x1d94, 1, "NV4097_CLEAR_SURFACE"},
    {0x1e9c, 2, "NV4097_SET_TRANSFORM_PROGRAM_LOAD/START"},
    {0x1ef8, 1, "NV4097_SET_TRANSFORM_TIMEOUT"},
    {0x1efc, 33, "NV4097_SET_TRANSFORM_CONSTANT_LOAD + constants"},
    {0x1fd8, 1, "NV4097_INVALIDATE_L2 (rsxInvalidateTextureCache)"},
    {0x1ff0, 2, "NV4097_SET_VERTEX_ATTRIB_INPUT/OUTPUT_MASK"},
    {0x6188, 1, "NV3062_SET_CONTEXT_DMA_IMAGE_DESTIN"},
    {0x6300, 4, "NV3062_SET_COLOR_FORMAT/PITCH/OFFSET_SOURCE/OFFSET_DESTIN"},
    {0xc184, 1, "NV3089_SET_CONTEXT_DMA_IMAGE"},
    {0xc198, 1, "NV3089_SET_CONTEXT_SURFACE"},
    {0xc2fc, 9, "NV3089_SET_COLOR_CONVERSION..DT_DY"},
    {0xc400, 4, "NV3089_IMAGE_IN_SIZE/FORMAT/OFFSET/IMAGE_IN"},
};

const Method* find_method(uint32_t m) {
    for (const auto& k : kMethods)
        if (m >= k.start && m < k.start + k.count * 4) return &k;
    return nullptr;
}

bool allowed_in_begin(uint32_t m) {
    return m == kNop || m == kBeginEnd || (m >= 0x1814 && m <= 0x181c) || (m >= 0x1880 && m < 0x1a00) ||
           (m >= 0x1c00 && m < 0x1d00) || (m >= 0x1e40 && m < 0x1e80);
}

}

const std::vector<Rule>& rules() { return kRules; }

const Rule* find_rule(const char* id) {
    for (const auto& r : kRules)
        if (strcmp(r.id, id) == 0) return &r;
    return nullptr;
}

bool has_errors(const Violations& v) {
    for (const auto& x : v)
        if (x.severity == Severity::Error) return true;
    return false;
}

std::string describe(const Violations& v, size_t max) {
    std::string out;
    size_t n = 0;
    for (const auto& x : v) {
        if (n++ == max) {
            char more[48];
            snprintf(more, sizeof more, "... and %u more\n", (unsigned)(v.size() - max));
            out += more;
            break;
        }
        char head[64];
        snprintf(head, sizeof head, "%s %s @0x%08x: ", x.severity == Severity::Error ? "ERROR" : "warning", x.rule,
                 (unsigned)x.at);
        out += head;
        out += x.message;
        out += '\n';
    }
    return out;
}

Violations check_texture(uint32_t offset, uint32_t location, uint32_t format, uint32_t width, uint32_t height,
                         uint32_t pitch, uint32_t mipmaps, bool cubemap) {
    Violations out;
    const uint32_t base = format & ~(kTexFormatLinear | kTexFormatUnnormal) & 0xff;
    const bool linear = (format & kTexFormatLinear) != 0;
    if (location > kLocationMain) add(out, "TEX-LOC", E, 0, "texture location %u (0 local, 1 main)", location);
    const uint32_t row = texture_row_bytes(base, width);
    if (!row) add(out, "TEX-FMT", E, 0, "texture format 0x%02x is no GCM_TEXTURE_FORMAT_* value", format);
    if (width < 1 || width > 4096 || height < 1 || height > 4096)
        add(out, "TEX-SIZE", E, 0, "texture %u x %u is outside 1..4096", width, height);
    const uint32_t max_levels = 1 + log2_floor(width > height ? width : height);
    if (mipmaps < 1 || (width && height && mipmaps > max_levels))
        add(out, "TEX-MIP", E, 0, "%u mipmap levels for %u x %u (1..%u)", mipmaps, width, height, max_levels);
    if (!linear) {
        if (!pow2(width) || !pow2(height))
            add(out, "TEX-SWZ-POT", E, 0, "swizzled texture %u x %u is not power-of-two (use LIN with a pitch)",
                width, height);
        if (offset % 128)
            add(out, "TEX-SWZ-ALIGN", E, 0, "swizzled texture offset 0x%08x is %u mod 128", offset, offset % 128);
    } else {
        if (cubemap && offset % 128)
            add(out, "TEX-SWZ-ALIGN", E, 0, "cube-map texture offset 0x%08x is %u mod 128", offset, offset % 128);
        else if (offset % 128)
            add(out, "TEX-LIN-ALIGN", W, 0, "linear texture offset 0x%08x is %u mod 128", offset, offset % 128);
        if (pitch % 64)
            add(out, "TEX-LIN-PITCH", W, 0, "linear texture pitch %u is not a multiple of 64 (next: %u)", pitch,
                (pitch + 63) / 64 * 64);
        if (row && pitch < row)
            add(out, "TEX-PITCH-MIN", E, 0, "pitch %u is less than a row of %u texels (%u bytes)", pitch, width, row);
        if (pitch > 0xFFFFF) add(out, "TEX-PITCH-FIELD", E, 0, "pitch %u does not fit 20 bits", pitch);
    }
    if (row) {
        const uint64_t rows = texture_rows(base, height);
        const uint64_t bytes = linear ? (uint64_t)pitch * rows : (uint64_t)row * rows;
        check_local_range(out, location, offset, bytes * (cubemap ? 6 : 1), "texture");
    }
    return out;
}

Violations check_surface(const Surface& s) {
    Violations out;
    const uint32_t bpp = surface_bytes_per_pixel(s.color_format);
    if (!bpp) add(out, "SURF-FMT", E, 0, "colour format %u is no GCM_SURFACE_* value", s.color_format);
    if (s.depth_format > kZetaZ24S8) add(out, "SURF-FMT", E, 0, "depth format %u (1 Z16, 2 Z24S8)", s.depth_format);
    if (s.color_location > kLocationMain || (s.depth_format && s.depth_location > kLocationMain))
        add(out, "SURF-LOC", E, 0, "surface location %u/%u (0 local, 1 main)", s.color_location, s.depth_location);
    if (s.width < 1 || s.width > 4096 || s.height < 1 || s.height > 4096)
        add(out, "SURF-SIZE", E, 0, "render target %u x %u is outside 1..4096", s.width, s.height);
    if (s.x > 4095 || s.y > 4095) add(out, "SURF-SIZE", E, 0, "window offset %u, %u is past 4095", s.x, s.y);
    const uint32_t align = s.swizzled ? 128 : 64;
    if (s.color_offset % align)
        add(out, "SURF-ALIGN", E, 0, "colour offset 0x%08x is %u mod %u", s.color_offset, s.color_offset % align,
            align);
    if (s.swizzled) {
        if (s.color_pitch != 64) add(out, "SURF-PITCH", E, 0, "swizzled target pitch %u (must be 64)", s.color_pitch);
        if (!pow2(s.width) || !pow2(s.height))
            add(out, "SURF-SWZ-POT", E, 0, "swizzled target %u x %u is not power-of-two", s.width, s.height);
    } else {
        if (s.color_pitch % 64 || s.color_pitch == 0)
            add(out, "SURF-PITCH", E, 0, "colour pitch %u is not a multiple of 64", s.color_pitch);
        if (bpp && s.color_pitch < s.width * bpp)
            add(out, "SURF-PITCH", E, 0, "colour pitch %u is less than %u x %u bytes", s.color_pitch, s.width, bpp);
        check_local_range(out, s.color_location, s.color_offset, (uint64_t)s.color_pitch * s.height, "colour buffer");
    }
    if (s.depth_format) {
        const uint32_t zbpp = s.depth_format == kZetaZ16 ? 2 : 4;
        if (s.depth_offset % 64)
            add(out, "SURF-ALIGN", E, 0, "depth offset 0x%08x is %u mod 64", s.depth_offset, s.depth_offset % 64);
        if (!s.swizzled && (s.depth_pitch % 64 || s.depth_pitch < s.width * zbpp))
            add(out, "SURF-ZPITCH", E, 0, "depth pitch %u (a multiple of 64, at least %u)", s.depth_pitch,
                s.width * zbpp);
        check_local_range(out, s.depth_location, s.depth_offset, (uint64_t)s.depth_pitch * s.height, "depth buffer");
    }
    return out;
}

Violations check_display_buffer(uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height) {
    Violations out;
    if (offset % 64) add(out, "DISP-BUFFER", E, 0, "display buffer offset 0x%08x is %u mod 64", offset, offset % 64);
    if (pitch % 64 || pitch < width * 4)
        add(out, "DISP-BUFFER", E, 0, "display pitch %u (a multiple of 64, at least %u)", pitch, width * 4);
    check_local_range(out, kLocationLocal, offset, (uint64_t)pitch * height, "display buffer");
    return out;
}

Violations check_vertex_array(uint32_t attr, uint32_t offset, uint32_t location, uint32_t stride, uint32_t elems,
                              uint32_t dtype) {
    Violations out;
    if (attr > 15) add(out, "VTX-ATTR", E, 0, "vertex attribute %u (0..15)", attr);
    if (elems > 4) add(out, "VTX-FORMAT", E, 0, "attribute %u: %u elements (0..4)", attr, elems);
    if (elems == 0) return out;
    const uint32_t tbytes = vertex_type_bytes(dtype);
    if (!tbytes) add(out, "VTX-FORMAT", E, 0, "attribute %u: data type %u (1..7)", attr, dtype);
    if (stride > 255) add(out, "VTX-FORMAT", E, 0, "attribute %u: stride %u does not fit 8 bits", attr, stride);
    if (location > kLocationMain) add(out, "VTX-OFFSET", E, 0, "attribute %u: location %u", attr, location);
    if (offset >= 0x10000000u) add(out, "VTX-OFFSET", E, 0, "attribute %u: offset 0x%08x is past 28 bits", attr, offset);
    if (offset % 4 || stride % 4)
        add(out, "VTX-ALIGN", W, 0, "attribute %u: offset 0x%08x / stride %u not a multiple of 4", attr, offset,
            stride);
    if (tbytes && stride && stride < tbytes * elems)
        add(out, "VTX-ALIGN", W, 0, "attribute %u: stride %u is less than its %u bytes", attr, stride,
            tbytes * elems);
    return out;
}

Violations check_draw_bounds(uint32_t first, uint32_t count, uint32_t stride, uint64_t buffer_bytes) {
    Violations out;
    if (count == 0) return out;
    const uint64_t end = ((uint64_t)first + count) * stride;
    if (!stride || end > buffer_bytes)
        add(out, "VTX-BOUNDS", E, 0, "vertices %u..%u at stride %u end at byte %llu of a %llu-byte buffer", first,
            first + count - 1, stride, (unsigned long long)end, (unsigned long long)buffer_bytes);
    return out;
}

uint32_t texcoord_output_bit(uint32_t texcoord) {
    if (texcoord < 8) return 1u << (14 + texcoord);
    if (texcoord < 10) return 1u << (12 + texcoord - 8);
    return 0;
}

Violations check_program_link(uint32_t vertex_outputs, uint32_t fragment_texcoords) {
    Violations out;
    for (uint32_t t = 0; t < 32; ++t) {
        if (!(fragment_texcoords & (1u << t))) continue;
        const uint32_t bit = texcoord_output_bit(t);
        if (!bit || !(vertex_outputs & bit))
            add(out, "VP-OUTPUT", E, 0, "the fragment program reads TEXCOORD%u, the vertex program writes 0x%08x", t,
                vertex_outputs);
    }
    return out;
}

Violations check_draw(uint32_t type, uint32_t first, uint32_t count) {
    Violations out;
    if (type < 1 || type > 10) add(out, "DRAW-TYPE", E, 0, "primitive type %u (1..10)", type);
    if (count == 0) add(out, "DRAW-RANGE", E, 0, "draw of 0 vertices");
    else if ((uint64_t)first + count - 1 > 0xFFFFFF)
        add(out, "DRAW-RANGE", E, 0, "vertices %u..%u pass the 24-bit index", first, first + count - 1);
    if (type == 8 && count % 4) add(out, "DRAW-RANGE", W, 0, "%u vertices is not a whole number of quads", count);
    if (type == 5 && count % 3) add(out, "DRAW-RANGE", W, 0, "%u vertices is not a whole number of triangles", count);
    return out;
}

Violations check_fragment_program(uint32_t offset, uint32_t location, uint32_t size, uint32_t allocated) {
    Violations out;
    if (location > kLocationMain) add(out, "FP-LOC", E, 0, "fragment program location %u", location);
    const uint32_t align = location == kLocationMain ? 128 : 64;
    if (offset % align)
        add(out, "FP-ALIGN", E, 0, "fragment program offset 0x%08x is %u mod %u", offset, offset % align, align);
    if (size == 0 || size % 16) add(out, "FP-SIZE", E, 0, "fragment microcode of %u bytes (16 per instruction)", size);
    if (allocated && allocated < size + 256)
        add(out, "FP-PREFETCH", W, 0, "%u bytes allocated for %u bytes of microcode; the RSX reads up to 256 past it",
            allocated, size);
    check_local_range(out, location, offset, size + 256, "fragment program");
    return out;
}

Violations check_transfer(uint32_t mode, uint32_t dst_offset, uint32_t dst_pitch, uint32_t dst_x, uint32_t dst_y,
                          uint32_t src_offset, uint32_t src_pitch, uint32_t src_x, uint32_t src_y, uint32_t width,
                          uint32_t height, uint32_t bpp) {
    Violations out;
    if (mode > 3) add(out, "XFER-MODE", E, 0, "transfer mode %u (0..3)", mode);
    if (bpp != 2 && bpp != 4) add(out, "XFER-BPP", E, 0, "%u bytes per pixel (2 or 4)", bpp);
    if (width == 0 || height == 0) add(out, "XFER-SIZE", E, 0, "transfer of %u x %u", width, height);
    if (dst_pitch == 0 || dst_pitch > 0xFFFF || src_pitch == 0 || src_pitch > 0xFFFF)
        add(out, "XFER-PITCH", E, 0, "pitches %u / %u (1..65535)", dst_pitch, src_pitch);
    if (dst_pitch < width * bpp || src_pitch < width * bpp)
        add(out, "XFER-PITCH", E, 0, "pitches %u / %u are less than a row of %u bytes", dst_pitch, src_pitch,
            width * bpp);
    if (dst_offset % 64) add(out, "XFER-DST-ALIGN", E, 0, "destination offset 0x%08x is %u mod 64", dst_offset,
                             dst_offset % 64);
    if (dst_pitch % 64) add(out, "XFER-DST-ALIGN", E, 0, "destination pitch %u is not a multiple of 64", dst_pitch);
    if (mode & 2) add(out, "XFER-DST-LOCAL", W, 0, "destination in main memory");
    if (width < 16)
        add(out, "XFER-SMALL", W, 0, "width %u: the blit reads 16 source pixels per row", width);
    if (width < 2 || height < 2) add(out, "XFER-SMALL", W, 0, "transfer of %u x %u", width, height);
    if (!(mode & 2))
        check_local_range(out, kLocationLocal, dst_offset + (uint64_t)dst_y * dst_pitch + (uint64_t)dst_x * bpp,
                          (uint64_t)dst_pitch * (height ? height - 1 : 0) + (uint64_t)width * bpp, "transfer destination");
    if (!(mode & 1))
        check_local_range(out, kLocationLocal, src_offset + (uint64_t)src_y * src_pitch + (uint64_t)src_x * bpp,
                          (uint64_t)src_pitch * (height ? height - 1 : 0) + (uint64_t)width * bpp, "transfer source");
    return out;
}

Violations check_label(uint32_t index) {
    Violations out;
    if (index > 255) add(out, "LABEL-RANGE", E, 0, "label %u (0..255)", index);
    else if (index < kFirstUserLabel) add(out, "LABEL-RESERVED", E, 0, "label %u is a system label (use 64..255)", index);
    return out;
}

Violations check_report(uint32_t index) {
    Violations out;
    if (index >= kLocalReports) add(out, "REPORT-RANGE", E, 0, "report %u (local reports 0..2047)", index);
    return out;
}

Violations check_scissor(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t target_w, uint32_t target_h) {
    Violations out;
    if (x > 4095 || y > 4095 || w > 4096 || h > 4096)
        add(out, "SCISSOR", E, 0, "scissor %u,%u %ux%u outside 0..4096", x, y, w, h);
    else if (x + w > target_w || y + h > target_h)
        add(out, "SCISSOR", W, 0, "scissor %u,%u %ux%u reaches past the %ux%u target", x, y, w, h, target_w, target_h);
    return out;
}

TextureFilter texture_filter(uint32_t display_width) {
    if (display_width && display_width < kGaussianBelowWidth)
        return {kFilterConvolutionMin, kFilterLinear, kConvolutionGaussian};
    return {kFilterLinear, kFilterLinear, kConvolutionQuincunx};
}

const char* texture_filter_name(const TextureFilter& f) {
    return f.min == kFilterConvolutionMin ? "Gaussian convolution when shrinking" : "linear";
}

CommandChecker::CommandChecker() { reset(); }

void CommandChecker::reset() {
    regs_.assign(0x10000 / 4, 0);
    written_.assign(0x10000 / 4, 0);
    in_begin_ = false;
    begin_type_ = 0;
    fragment_seen_ = false;
    fragment_texcoords_ = 0;
}

bool CommandChecker::known(uint32_t method) const { return method < 0x10000 && written_[method / 4]; }
uint32_t CommandChecker::reg(uint32_t method) const { return method < 0x10000 ? regs_[method / 4] : 0; }

Violations CommandChecker::check(const uint32_t* words, size_t count, uint32_t base) {
    Violations out;
    size_t i = 0;
    while (i < count) {
        const uint32_t w = words[i];
        const uint32_t at = base + (uint32_t)(i * 4);
        if ((w & 0xe0000003u) == 0x20000000u || (w & 0xe0000003u) == 0x00000001u) {
            const uint32_t target = (w & 0xe0000003u) == 0x20000000u ? (w & 0x1ffffffcu) : (w & 0xfffffffcu);
            add(out, "CMD-FLOW", W, at, "JUMP to 0x%08x (a buffer wrap?); the words after it are not decoded", target);
            break;
        }
        if ((w & 3u) == 2u) {
            add(out, "CMD-FLOW", E, at, "CALL 0x%08x inside a frame", w & 0x1ffffffcu);
            ++i;
            continue;
        }
        if ((w & 0xffff0003u) == 0x00020000u) {
            add(out, "CMD-FLOW", E, at, "RETURN without a CALL");
            ++i;
            continue;
        }
        if (w & 0xa0030003u) {
            add(out, "CMD-HEADER", E, at, "0x%08x is no method header (reserved bits 0x%08x set)", w, w & 0xa0030003u);
            ++i;
            continue;
        }
        const uint32_t n = (w >> 18) & 0x7ff;
        const uint32_t method = w & 0xfffc;
        const bool ni = (w & 0x40000000u) != 0;
        if (n == 0) {
            if (w != 0) add(out, "CMD-COUNT", W, at, "header 0x%08x with no arguments", w);
            ++i;
            continue;
        }
        if (i + 1 + n > count) {
            add(out, "CMD-COUNT", E, at, "header 0x%08x wants %u arguments, %u words are left", w, n,
                (unsigned)(count - i - 1));
            break;
        }
        if (ni && n > 1 && method != kDrawArrays && method != kInvalidateVertexFile && method != kNop)
            add(out, "CMD-NI", W, at, "non-incrementing header for method 0x%04x", method);
        const uint32_t last = ni ? method : method + (n - 1) * 4;
        if (last >= 0x10000) {
            add(out, "CMD-HEADER", E, at, "header 0x%08x runs past method 0xfffc", w);
            i += 1 + n;
            continue;
        }
        for (uint32_t k = 0; k < n; ++k) {
            const uint32_t m = ni ? method : method + k * 4;
            write(m, words[i + 1 + k], base + (uint32_t)((i + 1 + k) * 4), out);
        }
        i += 1 + n;
    }
    return out;
}

void CommandChecker::write(uint32_t m, uint32_t v, uint32_t at, Violations& out) {
    const Method* known_method = find_method(m);
    if (!known_method) add(out, "CMD-UNKNOWN", W, at, "method 0x%04x (subchannel %u) has not been reviewed", m, m >> 13);
    if (m >= 0x2000 && m < 0x4000) add(out, "XFER-DATA", W, at, "NV0039 method 0x%04x (rsxSetTransferData)", m);
    if (in_begin_ && !allowed_in_begin(m))
        add(out, "CMD-BEGIN", E, at, "method 0x%04x (%s) inside SET_BEGIN_END", m,
            known_method ? known_method->name : "?");

    regs_[m / 4] = v;
    written_[m / 4] = 1;
    if (m == kShaderProgram) {
        fragment_seen_ = true;
        fragment_texcoords_ = 0;
    } else if (m >= kTexCoordControl && m < kTexCoordControl + 10 * 4) {
        fragment_texcoords_ |= 1u << ((m - kTexCoordControl) / 4);
    }

    switch (m) {
    case kBeginEnd:
        if (v == 0) {
            if (!in_begin_) add(out, "CMD-BEGIN", E, at, "SET_BEGIN_END(0) without a begin");
            in_begin_ = false;
        } else {
            if (in_begin_) add(out, "CMD-BEGIN", E, at, "SET_BEGIN_END(%u) inside another begin", v);
            if (v > 10) add(out, "DRAW-TYPE", E, at, "SET_BEGIN_END type %u (1..10)", v);
            in_begin_ = true;
            begin_type_ = v;
            check_draw_state(at, out);
        }
        break;
    case kDrawArrays: {
        if (!in_begin_) add(out, "CMD-BEGIN", E, at, "DRAW_ARRAYS outside SET_BEGIN_END");
        const uint32_t first = v & 0xFFFFFF, n = (v >> 24) + 1;
        if (first + n - 1 > 0xFFFFFF) add(out, "DRAW-RANGE", E, at, "vertices %u..%u pass 24 bits", first, first + n - 1);
        break;
    }
    case kGetReport: {
        const uint32_t type = v >> 24, offset = v & 0xFFFFFF;
        if (type == 0x10)
            add(out, "REPORT-TYPE", E, at, "GET_REPORT type 0x10 (old rsxSetTimeStamp): graphics exception 0x106 on the console");
        else if (type == 0 || type > 5)
            add(out, "REPORT-TYPE", E, at, "GET_REPORT argument 0x%08x: type %u", v, type);
        if (offset >= kLocalReports * 16 || offset % 16)
            add(out, "REPORT-RANGE", E, at, "GET_REPORT offset 0x%06x (multiples of 16 below 0x8000)", offset);
        break;
    }
    case kSemaphoreOffset4097:
    case kSemaphoreOffset406E:
        if (v % 16 || v >= 0x1000) add(out, "SEM-OFFSET", E, at, "semaphore offset 0x%08x", v);
        break;
    case kBackEndWriteRelease:
    case kTextureReadRelease:
        if (!known(kSemaphoreOffset4097)) add(out, "SEM-OFFSET", W, at, "label write with no semaphore offset seen");
        else if (reg(kSemaphoreOffset4097) / 16 < kFirstUserLabel)
            add(out, "LABEL-RESERVED", W, at, "write to system label %u", reg(kSemaphoreOffset4097) / 16);
        break;
    case kSemaphoreAcquire406E:
    case kSemaphoreRelease406E:
        if (known(kSemaphoreOffset406E) && reg(kSemaphoreOffset406E) / 16 < kFirstUserLabel)
            add(out, "LABEL-RESERVED", W, at, "semaphore on system label %u", reg(kSemaphoreOffset406E) / 16);
        break;
    case kShaderProgram: {
        const uint32_t loc_bits = v & 3;
        if (loc_bits != 1 && loc_bits != 2) {
            add(out, "FP-LOC", E, at, "SET_SHADER_PROGRAM 0x%08x: location bits %u (1 local, 2 main)", v, loc_bits);
        } else {
            for (auto x : check_fragment_program(v & ~3u, loc_bits - 1, 16)) {
                if (strcmp(x.rule, "FP-SIZE") == 0) continue;
                x.at = at;
                out.push_back(x);
            }
        }
        break;
    }
    case kDmaColorA: case kDmaColorB: case kDmaColorC: case kDmaColorD: case kDmaZeta:
    case k3062DmaDestin: case k3089DmaImage:
        if (v != kDmaLocal && v != kDmaMain) add(out, "CMD-DMA", E, at, "context DMA 0x%08x for method 0x%04x", v, m);
        break;
    case k3089ContextSurface:
        if (v != kContextSurface2D && v != kContextSwizzle2D)
            add(out, "CMD-DMA", E, at, "NV3089 surface object 0x%08x", v);
        break;
    case k3089ImageIn:
        check_blit(at, out);
        break;
    default:
        break;
    }
}

void CommandChecker::check_draw_state(uint32_t at, Violations& out) {
    if (known(kSurfaceFormat) && known(kPitchA) && known(kOffsetA) && known(kClipHorizontal) && known(kClipVertical)) {
        const uint32_t f = reg(kSurfaceFormat);
        Surface s;
        s.color_format = f & 0x1f;
        s.depth_format = (f >> 5) & 7;
        s.swizzled = ((f >> 8) & 0xf) == 2;
        s.width = reg(kClipHorizontal) >> 16;
        s.height = reg(kClipVertical) >> 16;
        s.x = reg(kClipHorizontal) & 0xffff;
        s.y = reg(kClipVertical) & 0xffff;
        s.color_pitch = reg(kPitchA);
        s.color_offset = reg(kOffsetA);
        s.color_location = known(kDmaColorA) ? reg(kDmaColorA) - kDmaLocal : 0;
        const bool depth = known(kOffsetZeta) && known(kPitchZeta);
        if (!depth) s.depth_format = kZetaNone;
        s.depth_offset = reg(kOffsetZeta);
        s.depth_pitch = reg(kPitchZeta);
        s.depth_location = known(kDmaZeta) ? reg(kDmaZeta) - kDmaLocal : 0;
        if (!known(kColorTarget) || (reg(kColorTarget) & 1)) {
            append_at(out, check_surface(s), at);
        }
        if (known(kScissorHorizontal) && known(kScissorVertical)) {
            const uint32_t h = reg(kScissorHorizontal), v = reg(kScissorVertical);
            append_at(out, check_scissor(h & 0xffff, v & 0xffff, h >> 16, v >> 16, s.x + s.width, s.y + s.height), at);
        }
    }
    for (uint32_t unit = 0; unit < 16; ++unit) {
        const uint32_t c0 = kTextureControl0 + unit * 32;
        if (!known(c0) || !(reg(c0) & 0x80000000u)) continue;
        const uint32_t fo = kTextureFormat + unit * 32, off = kTextureOffset + unit * 32;
        const uint32_t rect = kTextureImageRect + unit * 32, c3 = kTextureControl3 + unit * 4;
        if (!known(fo) || !known(off) || !known(rect) || !known(c3)) {
            add(out, "TEX-FMT", E, at, "texture unit %u enabled before its offset/format/size/pitch were set", unit);
            continue;
        }
        const uint32_t f = reg(fo);
        const uint32_t fmt_byte = (f >> 8) & 0xff;
        if (!(fmt_byte & 0x80))
            add(out, "TEX-FMT", E, at, "texture unit %u: format byte 0x%02x lacks 0x80 (libgcm codes are 0x81..)", unit,
                fmt_byte);
        const uint32_t loc_bits = f & 3;
        if (loc_bits != 1 && loc_bits != 2) add(out, "TEX-LOC", E, at, "texture unit %u: location bits %u", unit, loc_bits);
        Violations v = check_texture(reg(off), loc_bits ? loc_bits - 1 : 7, fmt_byte & 0x7f, reg(rect) >> 16,
                                     reg(rect) & 0xffff, reg(c3) & 0xfffff, (f >> 16) & 0xffff, ((f >> 2) & 1) != 0);
        for (auto& x : v) {
            if (strcmp(x.rule, "TEX-LOC") == 0) continue;
            x.at = at;
            char unit_text[24];
            snprintf(unit_text, sizeof unit_text, "texture unit %u: ", unit);
            x.message = unit_text + x.message;
            out.push_back(x);
        }
    }
    for (uint32_t a = 0; a < 16; ++a) {
        const uint32_t fm = kVertexArrayFormat + a * 4, of = kVertexArrayOffset + a * 4;
        if (!known(fm)) continue;
        const uint32_t f = reg(fm);
        const uint32_t elems = (f >> 4) & 0xf;
        if (!elems) continue;
        if (!known(of)) {
            add(out, "VTX-OFFSET", E, at, "attribute %u enabled with no array offset", a);
            continue;
        }
        const uint32_t o = reg(of);
        append_at(out, check_vertex_array(a, o & 0x7fffffffu, o >> 31, (f >> 8) & 0xff, elems, f & 0xf), at);
    }
    if (!known(kShaderProgram)) add(out, "FP-LOC", E, at, "draw with no fragment program bound");
    if (known(kVertexAttribInputMask)) {
        const uint32_t inputs = reg(kVertexAttribInputMask);
        for (uint32_t a = 0; a < 16; ++a) {
            const uint32_t fm = kVertexArrayFormat + a * 4;
            const bool enabled = known(fm) && ((reg(fm) >> 4) & 0xf) != 0;
            if ((inputs & (1u << a)) && !enabled)
                add(out, "VTX-INPUT", E, at, "the vertex program reads attribute %u, which has no array", a);
            else if (!(inputs & (1u << a)) && enabled)
                add(out, "VTX-INPUT", W, at, "attribute %u has an array the vertex program does not read", a);
        }
    }
    if (fragment_seen_ && known(kVertexAttribOutputMask))
        append_at(out, check_program_link(reg(kVertexAttribOutputMask), fragment_texcoords_), at);
}

void CommandChecker::check_blit(uint32_t at, Violations& out) {
    const uint32_t size = reg(k3089ImageInSize), format = reg(k3089ImageInFormat);
    const uint32_t w = size & 0xffff, h = size >> 16, src_pitch = format & 0xffff;
    if (src_pitch == 0) add(out, "XFER-PITCH", E, at, "blit source pitch 0");
    if (w > 1024 || h > 1024) add(out, "XFER-SIZE", E, at, "blit of %u x %u (at most 1024 x 1024)", w, h);
    if (w < 2 || h < 2) add(out, "XFER-SMALL", W, at, "blit of %u x %u", w, h);
    const uint32_t origin = (format >> 16) & 0xff, interp = format >> 24;
    if ((origin != 1 && origin != 2) || interp > 1)
        add(out, "XFER-MODE", E, at, "IMAGE_IN_FORMAT 0x%08x: origin %u, interpolator %u", format, origin, interp);
    if (!known(k3089ColorFormat) || reg(k3089ColorFormat) == 0)
        add(out, "XFER-BPP", E, at, "blit with source colour format 0 (bytes per pixel not 2 or 4?)");
    if (known(k3089Operation) && reg(k3089Operation) > 5)
        add(out, "XFER-MODE", E, at, "blit operation %u (0..5)", reg(k3089Operation));
    if (!known(k3089ContextSurface) || reg(k3089ContextSurface) != kContextSurface2D) return;
    if (!known(k3062ColorFormat) || reg(k3062ColorFormat) == 0)
        add(out, "XFER-BPP", E, at, "blit with destination colour format 0 (bytes per pixel not 2 or 4?)");
    const uint32_t dst_pitch = reg(k3062Pitch) >> 16, dst = reg(k3062OffsetDestin);
    if (dst_pitch == 0 || dst_pitch % 64)
        add(out, "XFER-DST-ALIGN", E, at, "blit destination pitch %u is not a multiple of 64", dst_pitch);
    if (dst % 64) add(out, "XFER-DST-ALIGN", E, at, "blit destination offset 0x%08x is %u mod 64", dst, dst % 64);
    if (known(k3062DmaDestin) && reg(k3062DmaDestin) == kDmaMain)
        add(out, "XFER-DST-LOCAL", W, at, "blit destination in main memory");
}

Violations check_commands(const uint32_t* words, size_t count, uint32_t base) {
    CommandChecker checker;
    return checker.check(words, count, base);
}

}
