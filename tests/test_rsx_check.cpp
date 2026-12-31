#include <initializer_list>
#include <string.h>
#include <vector>

#include "platform/rsx_check.h"
#include "test.h"

using namespace rsx_check;

namespace {

bool has(const Violations& v, const char* rule, Severity s = Severity::Error) {
    for (const auto& x : v)
        if (strcmp(x.rule, rule) == 0 && x.severity == s) return true;
    return false;
}

size_t errors(const Violations& v) {
    size_t n = 0;
    for (const auto& x : v) n += x.severity == Severity::Error;
    return n;
}

bool rules_known(const Violations& v) {
    for (const auto& x : v)
        if (!find_rule(x.rule)) return false;
    return true;
}

constexpr uint32_t kLin = kTexFormatLinear;
constexpr uint32_t kArgb = kTexFormatA8R8G8B8;

struct Cmd {
    std::vector<uint32_t> w;

    void method(uint32_t m, std::initializer_list<uint32_t> args, bool ni = false) {
        w.push_back(((uint32_t)args.size() << 18) | m | (ni ? 0x40000000u : 0));
        w.insert(w.end(), args.begin(), args.end());
    }
    void surface(uint32_t offset, uint32_t pitch, uint32_t width, uint32_t height, uint32_t z_offset, uint32_t z_pitch) {
        method(0x0194, {0xFEED0000u});
        method(0x0198, {0xFEED0000u});
        const uint32_t format = (10u << 24) | (10u << 16) | (1u << 8) | (kZetaZ16 << 5) | kSurfaceX8R8G8B8;
        method(0x0208, {format, pitch, offset, z_offset, 0, 64});
        method(0x022c, {z_pitch});
        method(0x0220, {1});
        method(0x02b8, {0});
        method(0x0200, {width << 16, height << 16});
    }
    void vertex_array(uint32_t attr, uint32_t offset, uint32_t stride, uint32_t elems, uint32_t type, uint32_t loc) {
        method(0x1740 + attr * 4, {(stride << 8) | (elems << 4) | type});
        method(0x1680 + attr * 4, {(loc << 31) | offset});
    }
    void fragment_program(uint32_t offset, uint32_t loc) {
        method(0x08e4, {(loc + 1) | (offset & 0x1fffffff)});
        method(0x1d60, {(2u << 24) | (1u << 10)});
    }
    void texture(uint32_t unit, uint32_t offset, uint32_t format, uint32_t w, uint32_t h, uint32_t pitch) {
        const uint32_t fmt = (kLocationLocal + 1) | (2u << 4) | (format << 8) | (1u << 16) | 0x8u | 0x8000u;
        method(0x1a00 + unit * 32, {offset, fmt});
        method(0x1a10 + unit * 32, {0xAAE4});
        method(0x1a18 + unit * 32, {(w << 16) | h});
        method(0x1840 + unit * 4, {(1u << 20) | pitch});
        method(0x1a0c + unit * 32, {0x80000000u | (12u << 7)});
    }
    void draw(uint32_t type, uint32_t first, uint32_t count) {
        method(0x1714, {0, 0, 0}, true);
        method(0x1808, {type});
        method(0x1814, {((count - 1) << 24) | first});
        method(0x1808, {0});
    }
    void timestamp(uint32_t index) { method(0x1800, {0x01000000u | ((index << 4) & 0x00FFFFF0u)}); }
    void old_timestamp(uint32_t index) { method(0x1800, {0x10000000u | ((index << 4) & 0x0FFFFFF0u)}); }
    void broken_timestamp(uint32_t index, uint32_t stale) {
        w.push_back(0x00041800u);
        w.push_back(stale);
        w.push_back(0x10000000u | ((index << 4) & 0x0FFFFFF0u));
    }
    void label(uint32_t index, uint32_t value) {
        method(0x1d6c, {index * 0x10});
        method(0x1d70, {value});
    }
    void transfer(uint32_t mode, uint32_t dst, uint32_t dst_pitch, uint32_t src, uint32_t src_pitch, uint32_t w,
                  uint32_t h, uint32_t bpp) {
        method(0xc184, {(mode & 1) ? 0xFEED0001u : 0xFEED0000u});
        method(0x6188, {(mode & 2) ? 0xFEED0001u : 0xFEED0000u});
        method(0xc198, {0x313371C3u});
        method(0x630c, {dst});
        method(0x6300, {bpp == 4 ? 0xau : bpp == 2 ? 0x3u : 0u, (dst_pitch << 16) | dst_pitch});
        const uint32_t safe = w < 16 ? 16 : (w + 1) & ~1u;
        method(0xc2fc, {1, bpp == 4 ? 0xcu : bpp == 2 ? 0x1u : 0u, 3, 0, (h << 16) | w, 0, (h << 16) | w, 1u << 20,
                        1u << 20});
        method(0xc400, {(h << 16) | safe, src_pitch | (2u << 16), src, 0});
    }
};

Cmd frame(uint32_t tex_offset, uint32_t tex_pitch, uint32_t tex_w = 300, uint32_t tex_h = 200) {
    Cmd c;
    c.surface(0x00100000, 1920 * 4, 1920, 1080, 0x00900000, 1920 * 2);
    c.method(0x1478, {0});
    c.method(0x0324, {0x01010101});
    c.method(0x0370, {0});
    c.method(0x0a74, {0});
    c.method(0x0a70, {0});
    c.method(0x183c, {0});
    c.method(0x0304, {0});
    c.method(0x0328, {0});
    c.method(0x0368, {0x1d01});
    c.method(0x1d78, {0x110});
    c.method(0x0310, {1});
    c.method(0x0314, {0x00010001, 0x03030303});
    c.method(0x0320, {0x80068006});
    c.method(0x08c0, {1920u << 16, 1080u << 16});
    const uint32_t ring = 0x00200000;
    c.vertex_array(0, ring + 0, 32, 2, kVertexF32, kLocationMain);
    c.vertex_array(8, ring + 8, 32, 2, kVertexF32, kLocationMain);
    c.vertex_array(3, ring + 16, 32, 4, kVertexU8, kLocationMain);
    c.method(0x1710, {0});
    c.method(0x1714, {0});
    c.method(0x1714, {0});
    c.method(0x1714, {0});
    c.fragment_program(0x00A00040, kLocationLocal);
    c.draw(8, 0, 4);
    c.method(0x1fd8, {1});
    c.texture(0, tex_offset, kArgb | kLin, tex_w, tex_h, tex_pitch);
    c.draw(8, 4, 4);
    c.timestamp(400);
    c.method(0x0310, {0});
    c.label(253, 1);
    return c;
}

}

TEST(rsx_check_rules_have_sources) {
    CHECK(rules().size() >= 40);
    for (const auto& r : rules()) {
        CHECK(r.id && *r.id);
        CHECK(r.text && strlen(r.text) > 10);
        CHECK(r.source && strlen(r.source) > 3);
        CHECK(find_rule(r.id) == &r);
    }
}

TEST(rsx_check_texture) {
    CHECK(check_texture(0x00400000, kLocationLocal, kArgb | kLin, 512, 512, 2048).empty());
    CHECK(check_texture(0x00400080, kLocationLocal, kArgb | kLin, 300, 200, 1216).empty());
    CHECK(check_texture(0x00800000, kLocationLocal, kArgb, 256, 256, 0).empty());
    CHECK(check_texture(0x01000000, kLocationLocal, kTexFormatB8 | kLin, 2048, 2048, 2048).empty());

    Violations v = check_texture(0x00400000, kLocationLocal, kArgb | kLin, 300, 200, 1200);
    CHECK(has(v, "TEX-LIN-PITCH", Severity::Warning));
    CHECK(errors(v) == 0);
    v = check_texture(0x00400040, kLocationLocal, kArgb | kLin, 300, 200, 1216);
    CHECK(has(v, "TEX-LIN-ALIGN", Severity::Warning));
    CHECK(!has(v, "TEX-LIN-PITCH", Severity::Warning));
    CHECK(errors(v) == 0);

    CHECK(has(check_texture(0x00400000, kLocationLocal, kArgb, 300, 200, 0), "TEX-SWZ-POT"));
    CHECK(has(check_texture(0x00400040, kLocationLocal, kArgb, 256, 256, 0), "TEX-SWZ-ALIGN"));
    CHECK(has(check_texture(0, kLocationLocal, kArgb | kLin, 8192, 16, 32768), "TEX-SIZE"));
    CHECK(has(check_texture(0, kLocationLocal, kArgb | kLin, 512, 16, 1024), "TEX-PITCH-MIN"));
    CHECK(has(check_texture(0, kLocationLocal, 9 | kLin, 16, 16, 64), "TEX-FMT"));
    CHECK(has(check_texture(0, 2, kArgb | kLin, 16, 16, 64), "TEX-LOC"));
    CHECK(has(check_texture(0, kLocationLocal, kArgb | kLin, 16, 16, 64, 0), "TEX-MIP"));
    CHECK(has(check_texture(0x0FFF0000, kLocationLocal, kArgb | kLin, 1024, 1024, 4096), "MEM-RANGE"));
    CHECK(check_texture(0, kLocationLocal, kTexFormatDxt1 | kLin, 256, 256, 512).empty());
    CHECK(rules_known(v));
}

TEST(rsx_check_surface_1080p) {
    Surface s;
    s.color_format = kSurfaceX8R8G8B8;
    s.color_offset = 0x00100000;
    s.color_pitch = 1920 * 4;
    s.depth_format = kZetaZ16;
    s.depth_offset = 0x00900000;
    s.depth_pitch = 1920 * 2;
    s.width = 1920;
    s.height = 1080;
    CHECK(check_surface(s).empty());
    s.width = 1280;
    s.height = 720;
    CHECK(check_surface(s).empty());

    Surface bad = s;
    bad.color_pitch = 7700;
    CHECK(has(check_surface(bad), "SURF-PITCH"));
    bad = s;
    bad.color_offset = 0x00100020;
    CHECK(has(check_surface(bad), "SURF-ALIGN"));
    bad = s;
    bad.depth_pitch = 2000;
    CHECK(has(check_surface(bad), "SURF-ZPITCH"));
    bad = s;
    bad.width = 5000;
    CHECK(has(check_surface(bad), "SURF-SIZE"));
    bad = s;
    bad.swizzled = true;
    bad.color_pitch = 64;
    CHECK(has(check_surface(bad), "SURF-SWZ-POT"));
    bad = s;
    bad.color_format = 7;
    CHECK(has(check_surface(bad), "SURF-FMT"));

    CHECK(check_display_buffer(0x00100000, 7680, 1920, 1080).empty());
    CHECK(has(check_display_buffer(0x00100010, 7680, 1920, 1080), "DISP-BUFFER"));
    CHECK(has(check_display_buffer(0x00100000, 7000, 1920, 1080), "DISP-BUFFER"));
}

TEST(rsx_check_surface_every_video_mode) {
    const uint32_t modes[][2] = {{720, 480}, {720, 576}, {1280, 720}, {1920, 1080}};
    for (const auto& mode : modes) {
        Surface s;
        s.depth_format = kZetaZ16;
        s.depth_offset = 0x00900000;
        s.width = mode[0];
        s.height = mode[1];
        s.color_pitch = mode[0] * 4;
        s.depth_pitch = surface_pitch(mode[0], 2);
        CHECK(check_surface(s).empty());
        CHECK(check_display_buffer(0, s.color_pitch, s.width, s.height).empty());
    }
    CHECK(surface_pitch(720, 2) == 1472);
    CHECK(surface_pitch(1280, 2) == 2560);
    CHECK(surface_pitch(1920, 2) == 3840);
}

TEST(rsx_check_vertex_and_draw) {
    CHECK(check_vertex_array(0, 0x00200000, kLocationMain, 32, 2, kVertexF32).empty());
    CHECK(check_vertex_array(8, 0x00200008, kLocationMain, 32, 2, kVertexF32).empty());
    CHECK(check_vertex_array(3, 0x00200010, kLocationMain, 32, 4, kVertexU8).empty());
    CHECK(check_vertex_array(5, 0, kLocationMain, 0, 0, 0).empty());
    CHECK(has(check_vertex_array(16, 0, kLocationMain, 32, 2, kVertexF32), "VTX-ATTR"));
    CHECK(has(check_vertex_array(0, 0, kLocationMain, 300, 2, kVertexF32), "VTX-FORMAT"));
    CHECK(has(check_vertex_array(0, 0, kLocationMain, 32, 5, kVertexF32), "VTX-FORMAT"));
    CHECK(has(check_vertex_array(0, 0, kLocationMain, 32, 2, 9), "VTX-FORMAT"));
    CHECK(has(check_vertex_array(0, 0x10000000, kLocationMain, 32, 2, kVertexF32), "VTX-OFFSET"));
    CHECK(has(check_vertex_array(0, 2, kLocationMain, 32, 2, kVertexF32), "VTX-ALIGN", Severity::Warning));
    CHECK(has(check_vertex_array(0, 0, kLocationMain, 4, 2, kVertexF32), "VTX-ALIGN", Severity::Warning));

    CHECK(check_draw(8, 0, 4).empty());
    CHECK(check_draw(8, 20, 16000).empty());
    CHECK(has(check_draw(11, 0, 4), "DRAW-TYPE"));
    CHECK(has(check_draw(8, 0, 0), "DRAW-RANGE"));
    CHECK(has(check_draw(8, 0xFFFFFE, 4), "DRAW-RANGE"));
    CHECK(has(check_draw(8, 0, 6), "DRAW-RANGE", Severity::Warning));
}

TEST(rsx_check_fragment_program) {
    CHECK(check_fragment_program(0x00A00040, kLocationLocal, 256).empty());
    CHECK(check_fragment_program(0x00A00080, kLocationMain, 256, 512).empty());
    CHECK(has(check_fragment_program(0x00A00020, kLocationLocal, 256), "FP-ALIGN"));
    CHECK(has(check_fragment_program(0x00A00040, kLocationMain, 256), "FP-ALIGN"));
    CHECK(has(check_fragment_program(0x00A00040, kLocationLocal, 100), "FP-SIZE"));
    CHECK(has(check_fragment_program(0x00A00040, 3, 256), "FP-LOC"));
    Violations v = check_fragment_program(0x00A00040, kLocationLocal, 256, 256);
    CHECK(has(v, "FP-PREFETCH", Severity::Warning));
    CHECK(!has_errors(v));
}

TEST(rsx_check_transfer) {
    CHECK(check_transfer(kTransferMainToLocal, 0x00400000, 2048, 0, 0, 0x00300000, 2048, 0, 0, 512, 512, 4).empty());
    CHECK(check_transfer(kTransferLocalToLocal, 0x00100000, 7680, 0, 0, 0x01000000, 7680, 0, 0, 1920, 1080, 4).empty());

    CHECK(has(check_transfer(kTransferMainToLocal, 0x00400000, 2048, 0, 0, 0, 2048, 0, 0, 512, 512, 3), "XFER-BPP"));
    CHECK(has(check_transfer(kTransferMainToLocal, 0x00400000, 1200, 0, 0, 0, 1200, 0, 0, 300, 200, 4),
              "XFER-DST-ALIGN"));
    CHECK(has(check_transfer(kTransferMainToLocal, 0x00400020, 2048, 0, 0, 0, 2048, 0, 0, 512, 512, 4),
              "XFER-DST-ALIGN"));
    CHECK(has(check_transfer(kTransferMainToLocal, 0, 0x10000, 0, 0, 0, 2048, 0, 0, 512, 512, 4), "XFER-PITCH"));
    CHECK(has(check_transfer(kTransferMainToLocal, 0, 1024, 0, 0, 0, 2048, 0, 0, 512, 512, 4), "XFER-PITCH"));
    CHECK(has(check_transfer(4, 0, 2048, 0, 0, 0, 2048, 0, 0, 512, 512, 4), "XFER-MODE"));
    CHECK(has(check_transfer(kTransferLocalToMain, 0, 2048, 0, 0, 0, 2048, 0, 0, 512, 512, 4), "XFER-DST-LOCAL",
              Severity::Warning));
    CHECK(has(check_transfer(kTransferMainToLocal, 0, 64, 0, 0, 0, 64, 0, 0, 8, 8, 4), "XFER-SMALL",
              Severity::Warning));
}

TEST(rsx_check_labels_and_reports) {
    CHECK(check_label(253).empty());
    CHECK(check_label(255).empty());
    CHECK(check_label(64).empty());
    CHECK(has(check_label(10), "LABEL-RESERVED"));
    CHECK(has(check_label(256), "LABEL-RANGE"));
    CHECK(check_report(400).empty());
    CHECK(check_report(2047).empty());
    CHECK(has(check_report(2048), "REPORT-RANGE"));
    CHECK(check_scissor(0, 0, 1920, 1080, 1920, 1080).empty());
    CHECK(has(check_scissor(0, 0, 5000, 1080, 1920, 1080), "SCISSOR"));
    CHECK(has(check_scissor(100, 0, 1920, 1080, 1920, 1080), "SCISSOR", Severity::Warning));
}

TEST(rsx_check_stream_good_frame) {
    const Cmd c = frame(0x00400000, 1216);
    const Violations v = check_commands(c.w.data(), c.w.size(), 0x0E000000);
    CHECK(!has_errors(v));
    CHECK(rules_known(v));
    CHECK(v.empty());
}

TEST(rsx_check_stream_texture_probes) {
    Cmd c = frame(0x00400000, 1200);
    Violations v = check_commands(c.w.data(), c.w.size());
    CHECK(has(v, "TEX-LIN-PITCH", Severity::Warning));
    c = frame(0x00400040, 1216);
    v = check_commands(c.w.data(), c.w.size());
    CHECK(has(v, "TEX-LIN-ALIGN", Severity::Warning));
    CHECK(!has(v, "TEX-LIN-PITCH", Severity::Warning));
    bool at_begin = false;
    for (const auto& x : v)
        if (strcmp(x.rule, "TEX-LIN-ALIGN") == 0) {
            const uint32_t word = c.w[x.at / 4 - 1];
            at_begin = (word & 0xfffc) == 0x1808;
        }
    CHECK(at_begin);
}

TEST(rsx_check_stream_timestamp) {
    Cmd fresh;
    fresh.broken_timestamp(400, 0);
    Violations v = check_commands(fresh.w.data(), fresh.w.size());
    CHECK(has(v, "REPORT-TYPE"));
    CHECK(has_errors(v));
    Cmd wrapped;
    wrapped.broken_timestamp(400, 0x00041808u);
    v = check_commands(wrapped.w.data(), wrapped.w.size());
    CHECK(has(v, "REPORT-RANGE"));
    CHECK(has(v, "CMD-COUNT"));
    Cmd fixed;
    fixed.timestamp(400);
    v = check_commands(fixed.w.data(), fixed.w.size());
    CHECK(!has_errors(v));
    Cmd old;
    old.old_timestamp(400);
    v = check_commands(old.w.data(), old.w.size());
    CHECK(has(v, "REPORT-TYPE", Severity::Error));
    Cmd far;
    far.timestamp(4000);
    CHECK(has(check_commands(far.w.data(), far.w.size()), "REPORT-RANGE"));
}

TEST(rsx_check_stream_headers_and_flow) {
    const uint32_t bad_header[] = {0x80041800u, 0};
    CHECK(has(check_commands(bad_header, 2), "CMD-HEADER"));
    const uint32_t overrun[] = {0x00101a00u, 1, 2};
    CHECK(has(check_commands(overrun, 3), "CMD-COUNT"));
    const uint32_t call[] = {0x00001002u};
    CHECK(has(check_commands(call, 1), "CMD-FLOW"));
    const uint32_t ret[] = {0x00020000u};
    CHECK(has(check_commands(ret, 1), "CMD-FLOW"));
    const uint32_t jump[] = {0x20001000u, 0xFFFFFFFFu};
    Violations v = check_commands(jump, 2);
    CHECK(has(v, "CMD-FLOW", Severity::Warning));
    CHECK(!has_errors(v));
    const uint32_t nops[] = {0, 0, 0};
    CHECK(check_commands(nops, 3).empty());
    Cmd c;
    c.method(0x1234, {1});
    CHECK(has(check_commands(c.w.data(), c.w.size()), "CMD-UNKNOWN", Severity::Warning));
    Cmd d;
    d.method(0x230c, {0, 0});
    CHECK(has(check_commands(d.w.data(), d.w.size()), "XFER-DATA", Severity::Warning));
}

TEST(rsx_check_stream_begin_end) {
    Cmd c;
    c.method(0x1814, {0});
    CHECK(has(check_commands(c.w.data(), c.w.size()), "CMD-BEGIN"));
    Cmd s;
    s.fragment_program(0x00A00040, kLocationLocal);
    s.method(0x1808, {8});
    s.method(0x0310, {1});
    s.method(0x1808, {0});
    Violations v = check_commands(s.w.data(), s.w.size());
    CHECK(has(v, "CMD-BEGIN"));
    Cmd t;
    t.fragment_program(0x00A00040, kLocationLocal);
    t.method(0x1808, {12});
    CHECK(has(check_commands(t.w.data(), t.w.size()), "DRAW-TYPE"));
    Cmd u;
    u.method(0x1808, {8});
    CHECK(has(check_commands(u.w.data(), u.w.size()), "FP-LOC"));
}

TEST(rsx_check_stream_state_and_labels) {
    Cmd c;
    c.fragment_program(0x00A00020, kLocationLocal);
    CHECK(has(check_commands(c.w.data(), c.w.size()), "FP-ALIGN"));
    Cmd v;
    v.fragment_program(0x00A00040, kLocationLocal);
    v.vertex_array(0, 0x10000000, 32, 2, kVertexF32, kLocationLocal);
    v.draw(8, 0, 4);
    CHECK(has(check_commands(v.w.data(), v.w.size()), "VTX-OFFSET"));
    Cmd l;
    l.method(0x1d6c, {0x18});
    CHECK(has(check_commands(l.w.data(), l.w.size()), "SEM-OFFSET"));
    Cmd sys;
    sys.label(3, 1);
    CHECK(has(check_commands(sys.w.data(), sys.w.size()), "LABEL-RESERVED", Severity::Warning));
    Cmd ok;
    ok.label(253, 7);
    CHECK(check_commands(ok.w.data(), ok.w.size()).empty());
    Cmd dma;
    dma.method(0x0194, {0x12345678});
    CHECK(has(check_commands(dma.w.data(), dma.w.size()), "CMD-DMA"));
    Cmd sf;
    sf.surface(0x00100000, 7700, 1920, 1080, 0x00900000, 3840);
    sf.fragment_program(0x00A00040, kLocationLocal);
    sf.draw(8, 0, 4);
    CHECK(has(check_commands(sf.w.data(), sf.w.size()), "SURF-PITCH"));
}

TEST(rsx_check_stream_transfer) {
    Cmd good;
    good.transfer(kTransferMainToLocal, 0x00400000, 2048, 0x00300000, 2048, 512, 512, 4);
    Violations v = check_commands(good.w.data(), good.w.size());
    CHECK(v.empty());
    Cmd bpp;
    bpp.transfer(kTransferMainToLocal, 0x00400000, 2048, 0x00300000, 2048, 512, 512, 3);
    CHECK(has(check_commands(bpp.w.data(), bpp.w.size()), "XFER-BPP"));
    Cmd pitch;
    pitch.transfer(kTransferMainToLocal, 0x00400000, 1200, 0x00300000, 1200, 300, 200, 4);
    CHECK(has(check_commands(pitch.w.data(), pitch.w.size()), "XFER-DST-ALIGN"));
    Cmd off64;
    off64.transfer(kTransferMainToLocal, 0x00400040, 1216, 0x00300000, 1216, 300, 200, 4);
    CHECK(!has_errors(check_commands(off64.w.data(), off64.w.size())));
}

TEST(rsx_check_stream_state_carries_over) {
    CommandChecker checker;
    Cmd first;
    first.fragment_program(0x00A00040, kLocationLocal);
    first.texture(0, 0x00400000, kArgb | kLin, 300, 200, 1200);
    CHECK(!has_errors(checker.check(first.w.data(), first.w.size())));
    CHECK(checker.known(0x1a00) && checker.reg(0x1a00) == 0x00400000);
    Cmd second;
    second.draw(8, 0, 4);
    CHECK(has(checker.check(second.w.data(), second.w.size()), "TEX-LIN-PITCH", Severity::Warning));
    checker.reset();
    CHECK(!checker.known(0x1a00));
    const std::string text = describe(check_texture(0x40, 0, kArgb | kLin, 300, 200, 1200));
    CHECK(text.find("warning TEX-LIN-ALIGN") != std::string::npos);
    CHECK(text.find("warning TEX-LIN-PITCH") != std::string::npos);
}

TEST(rsx_check_draw_bounds) {
    const uint64_t buffer = 3u * 1024 * 1024;
    CHECK(check_draw_bounds(0, 4, 20, buffer).empty());
    CHECK(check_draw_bounds(0, (uint32_t)(buffer / 20), 20, buffer).empty());
    CHECK(has(check_draw_bounds(0, (uint32_t)(buffer / 20), 36, buffer), "VTX-BOUNDS"));
    CHECK(check_draw_bounds(0, (uint32_t)(buffer / 36) & ~3u, 36, buffer).empty());
    CHECK(has(check_draw_bounds((uint32_t)(buffer / 36) - 2, 4, 36, buffer), "VTX-BOUNDS"));
    CHECK(has(check_draw_bounds(0, 4, 0, buffer), "VTX-BOUNDS"));
    CHECK(check_draw_bounds(5, 0, 36, buffer).empty());
    CHECK(rules_known(check_draw_bounds(0, 1u << 20, 36, buffer)));
}

TEST(rsx_check_program_link) {
    const uint32_t ui = 0x4005, ui_shape = 0xC005;
    CHECK(texcoord_output_bit(0) == 1u << 14 && texcoord_output_bit(1) == 1u << 15 && texcoord_output_bit(7) == 1u << 21);
    CHECK(texcoord_output_bit(8) == 1u << 12 && texcoord_output_bit(9) == 1u << 13 && texcoord_output_bit(10) == 0);
    CHECK(check_program_link(ui, 0).empty());
    CHECK(check_program_link(ui, 1).empty());
    CHECK(has(check_program_link(ui, 3), "VP-OUTPUT"));
    CHECK(check_program_link(ui_shape, 3).empty());
    CHECK(has(check_program_link(ui_shape, 1u << 8), "VP-OUTPUT"));
    CHECK(errors(check_program_link(0, 0x3ff)) == 10);
}

namespace {

Cmd linked_frame(uint32_t vp_inputs, uint32_t vp_outputs, std::initializer_list<uint32_t> arrays,
                 std::initializer_list<uint32_t> texcoords) {
    Cmd c;
    c.surface(0x00100000, 1280 * 4, 1280, 720, 0x00900000, 1280 * 2);
    c.method(0x08c0, {1280u << 16, 720u << 16});
    c.method(0x1ff0, {vp_inputs, vp_outputs | 0x20});
    for (uint32_t a : arrays) c.vertex_array(a, 0x00200000 + a * 4, 36, a == 3 ? 4 : 2, a == 3 ? kVertexU8 : kVertexF32,
                                             kLocationMain);
    c.method(0x08e4, {1 | 0x00A00040});
    for (uint32_t t : texcoords) c.method(0x0b40 + t * 4, {1});
    c.method(0x1d60, {(2u << 24) | (1u << 10)});
    c.draw(8, 0, 4);
    return c;
}

}

TEST(rsx_check_stream_program_link) {
    Violations v = check_commands(linked_frame(0x309, 0xC005, {0, 3, 8, 9}, {0, 1}).w.data(),
                                  linked_frame(0x309, 0xC005, {0, 3, 8, 9}, {0, 1}).w.size());
    CHECK(errors(v) == 0 && !has(v, "VTX-INPUT", Severity::Warning));
    const Cmd plain = linked_frame(0x109, 0x4005, {0, 3, 8}, {0});
    v = check_commands(plain.w.data(), plain.w.size());
    CHECK(errors(v) == 0 && !has(v, "VTX-INPUT", Severity::Warning));
    const Cmd unwritten = linked_frame(0x309, 0x4005, {0, 3, 8, 9}, {0, 1});
    v = check_commands(unwritten.w.data(), unwritten.w.size());
    CHECK(has(v, "VP-OUTPUT") && rules_known(v));
    const Cmd no_array = linked_frame(0x309, 0xC005, {0, 3, 8}, {0, 1});
    v = check_commands(no_array.w.data(), no_array.w.size());
    CHECK(has(v, "VTX-INPUT") && !has(v, "VP-OUTPUT"));
    const Cmd unread = linked_frame(0x109, 0x4005, {0, 3, 8, 9}, {0});
    v = check_commands(unread.w.data(), unread.w.size());
    CHECK(errors(v) == 0 && has(v, "VTX-INPUT", Severity::Warning));
    Cmd reloaded = linked_frame(0x309, 0xC005, {0, 3, 8, 9}, {0, 1});
    reloaded.method(0x1ff0, {0x109, 0x4005 | 0x20});
    reloaded.method(0x08e4, {1 | 0x00A00080});
    reloaded.method(0x0b40, {1});
    reloaded.draw(8, 4, 4);
    v = check_commands(reloaded.w.data(), reloaded.w.size());
    CHECK(!has(v, "VP-OUTPUT") && has(v, "VTX-INPUT", Severity::Warning));
}

TEST(rsx_texture_filter_by_screen_width) {
    for (uint32_t width : {720u, 1024u, 1279u}) {
        const TextureFilter f = texture_filter(width);
        CHECK(f.min == kFilterConvolutionMin);
        CHECK(f.convolution == kConvolutionGaussian);
        CHECK(f.mag == kFilterLinear);
    }
    for (uint32_t width : {0u, 1280u, 1920u}) {
        const TextureFilter f = texture_filter(width);
        CHECK(f.min == kFilterLinear);
        CHECK(f.convolution == kConvolutionQuincunx);
        CHECK(f.mag == kFilterLinear);
    }
}
