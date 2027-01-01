#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace rsx_check {

enum class Severity : uint8_t {
    Error,
    Warning,
};

struct Violation {
    const char* rule;
    Severity severity;
    std::string message;
    uint32_t at = 0;
};
using Violations = std::vector<Violation>;

struct Rule {
    const char* id;
    const char* text;
    const char* source;
};
const std::vector<Rule>& rules();
const Rule* find_rule(const char* id);

bool has_errors(const Violations& v);
std::string describe(const Violations& v, size_t max = 8);

constexpr uint32_t kLocationLocal = 0;
constexpr uint32_t kLocationMain = 1;
constexpr uint32_t kLocalMemorySize = 256u * 1024 * 1024;

constexpr uint32_t kTexFormatLinear = 0x20;
constexpr uint32_t kTexFormatUnnormal = 0x40;
constexpr uint32_t kTexFormatB8 = 1;
constexpr uint32_t kTexFormatA8R8G8B8 = 5;
constexpr uint32_t kTexFormatDxt1 = 6;

constexpr uint32_t kSurfaceX8R8G8B8 = 5;
constexpr uint32_t kSurfaceA8R8G8B8 = 8;
constexpr uint32_t kSurfaceB8 = 9;
constexpr uint32_t kZetaNone = 0;
constexpr uint32_t kZetaZ16 = 1;
constexpr uint32_t kZetaZ24S8 = 2;

constexpr uint32_t kVertexF32 = 2;
constexpr uint32_t kVertexU8 = 4;

constexpr uint32_t kTransferLocalToLocal = 0;
constexpr uint32_t kTransferMainToLocal = 1;
constexpr uint32_t kTransferLocalToMain = 2;
constexpr uint32_t kTransferMainToMain = 3;

constexpr uint32_t kFirstUserLabel = 64;
constexpr uint32_t kLocalReports = 2048;

Violations check_texture(uint32_t offset, uint32_t location, uint32_t format, uint32_t width, uint32_t height,
                         uint32_t pitch, uint32_t mipmaps = 1, bool cubemap = false);

struct Surface {
    uint32_t color_format = kSurfaceA8R8G8B8;
    uint32_t color_location = kLocationLocal;
    uint32_t color_offset = 0;
    uint32_t color_pitch = 0;
    uint32_t depth_format = kZetaNone;
    uint32_t depth_location = kLocationLocal;
    uint32_t depth_offset = 0;
    uint32_t depth_pitch = 0;
    uint32_t width = 0, height = 0;
    uint32_t x = 0, y = 0;
    bool swizzled = false;
};
Violations check_surface(const Surface& s);

constexpr uint32_t kSurfacePitchAlign = 64;
constexpr uint32_t surface_pitch(uint32_t width, uint32_t bytes_per_pixel) {
    return (width * bytes_per_pixel + kSurfacePitchAlign - 1) / kSurfacePitchAlign * kSurfacePitchAlign;
}

Violations check_display_buffer(uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height);

Violations check_vertex_array(uint32_t attr, uint32_t offset, uint32_t location, uint32_t stride, uint32_t elems,
                              uint32_t dtype);

Violations check_draw(uint32_t type, uint32_t first, uint32_t count);

Violations check_draw_bounds(uint32_t first, uint32_t count, uint32_t stride, uint64_t buffer_bytes);

uint32_t texcoord_output_bit(uint32_t texcoord);
Violations check_program_link(uint32_t vertex_outputs, uint32_t fragment_texcoords);

Violations check_fragment_program(uint32_t offset, uint32_t location, uint32_t size, uint32_t allocated = 0);

Violations check_transfer(uint32_t mode, uint32_t dst_offset, uint32_t dst_pitch, uint32_t dst_x, uint32_t dst_y,
                          uint32_t src_offset, uint32_t src_pitch, uint32_t src_x, uint32_t src_y, uint32_t width,
                          uint32_t height, uint32_t bytes_per_pixel);

Violations check_label(uint32_t index);

Violations check_report(uint32_t index);

Violations check_scissor(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t target_w, uint32_t target_h);

constexpr uint32_t kFilterLinear = 2;
constexpr uint32_t kFilterConvolutionMin = 7;
constexpr uint32_t kConvolutionQuincunx = 1;
constexpr uint32_t kConvolutionGaussian = 2;
constexpr uint32_t kGaussianBelowWidth = 1280;
struct TextureFilter {
    uint32_t min, mag, convolution;
};
TextureFilter texture_filter(uint32_t display_width);
const char* texture_filter_name(const TextureFilter& f);

class CommandChecker {
public:
    CommandChecker();

    Violations check(const uint32_t* words, size_t count, uint32_t base = 0);

    void reset();

    bool known(uint32_t method) const;
    uint32_t reg(uint32_t method) const;

private:
    void write(uint32_t method, uint32_t value, uint32_t at, Violations& out);
    void check_draw_state(uint32_t at, Violations& out);
    void check_blit(uint32_t at, Violations& out);

    std::vector<uint32_t> regs_;
    std::vector<uint8_t> written_;
    bool in_begin_ = false;
    uint32_t begin_type_ = 0;
    bool fragment_seen_ = false;
    uint32_t fragment_texcoords_ = 0;
};

Violations check_commands(const uint32_t* words, size_t count, uint32_t base = 0);

}
