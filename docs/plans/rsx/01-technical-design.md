# RSX rendering: technical design

**Status: done (2026-12-04).** Size: L.
Companion documents: [02-development-plan.md](02-development-plan.md), [03-test-plan.md](03-test-plan.md).

## 1. Context

### Problem

PKG Manager draws every pixel on the PPU into a main-memory canvas and copies the
finished frame to RSX memory. The RSX only copies or scales that frame into a
scan-out buffer and flips it. Every visual effect is paid for in PPU time, so
the app has had to give up visual quality to stay usable:

- The frame is drawn at 720 lines and scaled up by the RSX, so text and edges are soft on a 1080p TV. At 1080p the PPU held frames to 40–45 ms ([platform_ps3.cpp:430](../../../source/platform/platform_ps3.cpp)).
- Frames are capped at about 30 a second ([platform_ps3.cpp:452](../../../source/platform/platform_ps3.cpp)), and spinners and arriving images redraw 4 times a second ([platform_ps3.cpp:225](../../../source/platform/platform_ps3.cpp)).
- The blurred artwork backdrop is baked from a 32×18 picture on a worker and cannot animate ([screens.cpp:517](../../../source/ui/screens.cpp)).
- Covers are decoded and resampled on the CPU for every size they are drawn at, with a scaled copy per size in main memory ([image_cache.h](../../../source/gfx/image_cache.h)). A smooth focus zoom is therefore not possible.
- Drawing takes PPU time from downloads, installs and the system's own threads.

### Requirements

The requirements come from the planning discussion of 2026-12-01; there was no separate stage 1 document.

| ID | Requirement | Acceptance |
|---|---|---|
| R1 | Smooth motion | Store grid scrolling and focus animations run at 60 fps on the console (≥ 58 fps average, 99th percentile frame ≤ 20 ms). |
| R2 | Sharp picture | Drawn at the TV's own mode (1080p or 720p), with no upscale of a smaller frame. |
| R3 | Covers as textures | Each cover is uploaded once and scaled by the RSX at any size, so a focus zoom costs no CPU work. |
| R4 | Visual quality restored and raised | Anti-aliased rounded shapes, soft shadows, a live blurred backdrop with cross-fades, and console-style focus effects. |
| R5 | No new freezes | The PS button menu, quitting and system events behave as they do today. Every display-thread invariant is kept ([platform_ps3.cpp:228](../../../source/platform/platform_ps3.cpp)). |
| R6 | Desktop runner and tests keep working | `tools/mac-run.sh`, `make tests` and the debug screenshots still work, with no OpenGL needed on the host. |
| R7 | PPU freed | UI drawing costs the PPU ≤ 6 ms per frame on the store grid, down from 25–45 ms. |
| R8 | Rollback | The CPU renderer stays selectable until the RSX renderer has shipped in a release. |

### What exists today

| Part | Where | Role |
|---|---|---|
| `gfx::Canvas` | [canvas.h](../../../source/gfx/canvas.h), [canvas.cpp](../../../source/gfx/canvas.cpp) | Software rasteriser: fills, rounded shapes, gradients, circles, lines, images and glyph masks. It draws on a 1920×1080 logical canvas scaled to real pixels, with clip rectangles. |
| Text | [font.cpp](../../../source/gfx/font.cpp) | stb_truetype with a glyph bitmap cache. Glyphs reach the canvas through `Canvas::blend_mask` (font.cpp:294). |
| Images | [image.h](../../../source/gfx/image.h), [image_cache.cpp](../../../source/gfx/image_cache.cpp) | Decoding, then size-aware caching of scaled copies with LRU eviction in main memory. |
| Backdrop | [screens.cpp:517–760](../../../source/ui/screens.cpp) | Blur baked on a worker, plus `draw_doubled`, which writes `c.pixels()` directly (screens.cpp:606). |
| Frame loop | [app.cpp:170, 317–364](../../../source/ui/app.cpp) | Builds a `Canvas` on `platform::canvas()`, draws the screen stack and calls `present()`. |
| Present | [platform_ps3.cpp:449](../../../source/platform/platform_ps3.cpp) | Paces to about 30 fps and memcpys the canvas into `ps3video::frame_buffer` under `g_display_lock`. |
| Display thread | [platform_ps3.cpp:302](../../../source/platform/platform_ps3.cpp) | Runs the system's events and pad polling. Every vblank it copies the frame into the off-screen buffer (`copy_frame_to`) and flips. |
| RSX setup | [rsxutil.cpp](../../../source/platform/rsxutil.cpp) | `rsxInit` (1 MB command buffer, 32 MB host memory), two X8R8G8B8 scan-out buffers, a Z16 depth surface, a render target bound after every flip, and a bounded label sync. |
| Draw profiling | [draw_stats.h](../../../source/gfx/draw_stats.h) | Per-frame time spent on images, text, fills, backdrop and shapes. |

Facts already learned on this console that the design must respect:

- **The PS button menu is drawn on the app's flips.** If the app stops drawing and flipping, the menu hangs the console (2026-11-17/18). So every frame shown must be drawn afresh, every vblank, by a thread that never waits on the UI.
- **The RSX must always have a bound surface**, or the menu froze the console (rsxutil.cpp:58).
- **`rsxSetTransferData` loops forever** in PSL1GHT on unsigned pitches (rsxutil.cpp:166). Use `rsxSetTransferImage` or the scaled blit.
- **Waits on the RSX must be bounded** (`sync_rsx`, at most 100 ms). An unbounded `rsxFinish` stalled quitting for seconds.

## 2. Decisions

### D1. Renderer architecture: a draw list behind the existing `Canvas` API

| Option | Pros | Cons |
|---|---|---|
| **A. `Canvas` records a draw list. The RSX backend replays it on the PS3; the existing rasteriser replays it on the host.** | No UI code changes. The host runner and tests keep working. Batching and sorting are possible. Only one thread touches the RSX. | One more layer (small). |
| B. `Canvas` calls the RSX directly | Fewer moving parts | Makes the UI thread own the RSX context and fights the display-thread rule (R5). No host path. |
| C. Adopt Tiny3D or RSXGL | Existing code | Their own context and flip handling clash with our display thread. Large and old; we would end up rewriting parts of them anyway. |

**Choice: A.** The roughly 150 drawing calls in `source/ui` keep using `Canvas`. Tiny3D and RSXGL stay as references for how to drive the RSX.

### D2. Which thread talks to the RSX: the display thread only

The main thread builds a `DrawList` and publishes it. Every vblank the display
thread renders the latest published list into the off-screen buffer and flips
it. Today it copies `frame_buffer` at the same point (`copy_frame_to`). When no
new list has arrived it renders the last one again. This keeps three invariants
that today's design already relies on:

- A fresh frame is drawn on every vblank, whatever the UI thread is doing (R5).
- The RSX command buffer has a single writer, so no locking is needed around `gcmContextData`.
- The UI never waits on the RSX. The only shared state is a pointer swap under `g_display_lock`.

Draw lists are triple-buffered: one being built, one published, and one the RSX may still be reading. A list is reused only after the RSX has written the label of the frame that last used it (D11).

### D3. Shader toolchain: NVIDIA Cg Toolkit 3.1 inside the build image

`cgcomp` is in the image, but it needs NVIDIA's Cg library at run time. Checked
on 2026-12-01: `cgcomp -f t.fcg` printed "Unable to load Cg, aborting", and the
assembly mode (`-a`) segfaulted.

| Option | Pros | Cons |
|---|---|---|
| **A. Install Cg Toolkit 3.1 (Linux x86-64) in `tools/ps3-build.Dockerfile`. Shaders compile at build time and are embedded with `bin2s`.** | Shaders live as source. Edit and rebuild like any other file. CI builds them. | One more download in the image (NVIDIA's legacy, non-free package). |
| B. Compile once elsewhere and commit the `.vpo`/`.fpo` binaries | No change to the image | Every shader edit needs that other machine. Binaries in git drift from their sources. |

**Choice: A (open — needs your OK).** Use Debian's `nvidia-cg-toolkit` (non-free) or NVIDIA's tgz. If neither installs in the image, fall back to B for the spike only.

### D4. Per-draw parameters travel in vertex attributes, never in fragment constants

On the RSX, fragment program constants are embedded in the program's
microcode. `rsxSetFragmentProgramParameter` patches the microcode in memory, so
changing a constant between draws means a write to RSX memory and a stall or
race with the GPU. Per-quad data therefore goes in vertex attributes:

- colour
- rectangle size
- corner radius
- stroke width
- shadow softness
- mode

This makes each quad self-describing, so a whole frame can be submitted as a
few large batches. Vertex program constants (the screen-to-clip transform) are
cheap and are set once per frame.

### D5. One vertex format and a small set of programs

| Program | Used for |
|---|---|
| `ui.vcg` | The only vertex program. Logical-to-clip transform; passes the attributes on. |
| `solid.fcg` | Plain fills, gradients (colour interpolated per vertex). |
| `textured.fcg` | Covers, icons, backdrop and other pictures. Texture × colour (opacity). |
| `text.fcg` | Glyphs: B8 atlas coverage × colour. |
| `shape.fcg` | Rounded rects, strokes, circles, rings and shadows: signed-distance coverage. Optional texture for rounded images. |
| `blur.fcg` | Separable Gaussian pass for the backdrop (D8). |

Vertex layout (32 bytes):

| Attribute | Content |
|---|---|
| `pos` | 2 × f32, logical pixels |
| `uv` | 2 × f32 |
| `color` | 4 × u8, premultiplied |
| `p0`, `p1` | 2 × f32 and 2 × f32, used by `shape.fcg` |

Quads are drawn as `GCM_TYPE_QUADS` from a vertex array in host memory (D10).

### D6. Premultiplied alpha everywhere on the GPU path

Blend with `ONE, ONE_MINUS_SRC_ALPHA`:

- Images are converted to premultiplied alpha at upload, so bilinear filtering never bleeds dark fringes into transparent edges.
- Colours are premultiplied in the vertex.
- `Image` stays straight alpha on the CPU side (image.h:20), so nothing else changes.

### D7. Textures: linear A8R8G8B8 in RSX local memory, uploaded at size buckets

- **Format:** `GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN`, which is the same byte order as our `0xAARRGGBB` words on the big-endian PPU. Linear textures need no swizzling and no power-of-two sizes, but have no mipmaps.
- **Minification:** a bilinear sample of a texture drawn at less than half its size shimmers, so the cache keeps a cover at the bucket nearest above its drawn size:
  - 256 px: grid tiles, lists;
  - 512 px: the focused or zoomed tile;
  - 1024 px: game details hero.
  
  A zoom from a 256 tile to 1.15× still samples the 256 texture; the 512 texture is requested when focus lands and swapped in when ready.
- **Memory:** the texture pool lives in RSX local memory (`rsxMemalign`, 128-byte aligned, pitch a multiple of 64; confirm both in the spike). Budget: 96 MB to start, LRU evicted. That is about 360 tiles at 256 px, or 90 at 512 px. Main memory then no longer holds scaled copies, which frees PPU RAM (R7).
- **Upload:** a worker decodes and scales into a main-memory staging buffer. The display thread copies staging into the pool with `rsxSetTransferImage` (DMA, no CPU copy), then calls `rsxInvalidateTextureCache`.
- **Never read RSX local memory from the PPU.** It is extremely slow. The debug screenshot (`capture_half`) is the only exception and stays debug-only.

### D8. Text: glyph atlas texture

- A 2048×2048 B8 atlas (4 MB) is filled by the existing glyph rasteriser at real pixel size, using shelf packing.
- When the atlas is full it is cleared and refilled, at most once per frame. Glyphs are then drawn as `text.fcg` quads, so text costs the PPU only layout.
- The pixel font (Arcade theme) uses `NEAREST` filtering to keep it sharp.

### D9. Backdrop: blurred on the GPU every frame

- Render the artwork texture into a 480×270 render target (`GCM_SURFACE_X8R8G8B8`, local memory).
- Run two `blur.fcg` passes (horizontal, vertical; 9 taps using bilinear offsets) between two such targets.
- Draw the result full screen, scaled up. A cross-fade between the old and the new artwork is two draws with opacities.

This replaces the worker bake, `draw_doubled` and the direct `c.pixels()` writes in `screens.cpp` (lines 517–760). The software host path keeps a simple CPU blur, so the runner still shows a backdrop. The GPU path is measured in phase 5; if it costs more than 2 ms a frame, the blur is made only when the art changes and cached as a texture.

### D10. Vertex and command memory

- **Vertex data:** a ring of 3 × 1 MB in the 32 MB host memory already mapped for the RSX (`kHostSize`), one segment per draw list in flight (D2), reached with `rsxAddressToOffset`. At 32 bytes × 4 vertices, 1 MB holds 8,192 quads per frame; the store grid uses about 1–2 thousand.
- **Commands:** the existing 1 MB command buffer (`kCommandBufferSize`). Each draw is a state change plus `rsxDrawVertexArray`, a few dozen words, so it stays well inside.
- **Batching:** consecutive quads with the same program and texture become one draw call.
- **Clipping:** `rsxSetScissor` takes the clip rectangle, in real pixels as today's `Canvas::clip()`.

### D11. Synchronisation and lifetimes

- After each frame the display thread writes a backend label: `rsxSetWriteBackendLabel(frame_no)`.
- A draw list's vertex segment and any texture it used may be reused or freed only once the label has passed that frame number.
- Texture eviction marks the texture dead and frees it when the label passes.
- All waits are bounded, as `sync_rsx` already is.
- Shutdown order is unchanged: stop publishing, `wait_flip`, then bounded sync.

### D12. Host backend: software replay of the same draw list

The current rasteriser code moves behind a `SoftwareBackend` that replays a `DrawList` into a pixel buffer. The host keeps drawing exactly what it draws today, which gives the desktop runner (R6) and golden-image tests that compare the GPU and software paths. No OpenGL on the Mac.

### D13. Resolution and pacing

- The RSX renders at the display mode's full size (`display_width × display_height`). There is no separate frame buffer and no scaled blit.
- The Settings > Resolution row (720p/1080p) is removed once R1 holds at 1080p.
- The UI thread builds at most one list per vblank, and only when something changed. The display thread re-renders the last list on every vblank.
- `animation_interval_ms` becomes 16, and the 33 ms pacing in `present()` goes away.

### D14. Rollback: a renderer switch

- `data/renderer_cpu` (a flag file, like `kFullResolutionFile`) selects the current CPU path at start.
- The CPU path and `copy_frame_to` stay until a release has shipped with the RSX renderer.
- No build-time flags.

### D15. Hybrid: the RSX composites, the CPU rasterises cached layers (2026-12-02)

Supersedes D5's extra programs (`text.fcg`, `shape.fcg`, `blur.fcg`), D8 (glyph atlas) and D9 (GPU blur). Decided with the user after phase 2: every new RSX path is a console risk RPCS3 does not catch, and the CPU rasteriser already gives the right pixels.

- **Only the programs of phase 0** run on the RSX: `ui.vcg`, `solid.fcg`, `textured.fcg` (texture × colour, premultiplied).
- **Pictures are textures** (covers, artwork, icons, the backdrop): uploaded once through staging and the pool (D7, D11), scaled and moved by the RSX.
- **Everything else is a layer.** On the GPU path `Canvas` records into a scratch list (`GpuLink::scratch`). Before each picture and when the canvas closes, the draws since the last picture are cut into groups: consecutive draws within 16 px of the group, at most 160,000 pixels (a frame-sized fill is a group of its own). Each group is keyed by a hash of its draws relative to the group's corner and its size (glyphs by face, size and code point; pictures inside rounded images by their pixels' address and a few pixels). A known key is drawn from its texture; a new one is rasterised by the unchanged `SoftwareBackend` at the group's size, twice (over black and over white: the difference is 1 − alpha, and over black the colour is already premultiplied), and uploaded.
- **The published list holds only textured quads** (layers and pictures, with their clips), so it keeps no pointer into the UI thread's memory. Compositing premultiplied layers in order equals drawing their contents in order (source-over is associative), so the result is the software path's frame within rounding (`tests/test_gpu.cpp`, at most 3/255).
- **Cache:** 40 MB of layer textures, a layer unused for 600 UI frames goes, the oldest first when over budget; textures are freed through the pool, so never while a frame in flight draws them.
- **Backdrop:** baked on a worker as before (`backdrop::compose`, `full_size`) and drawn as one texture; when a new one arrives the old one is kept for 300 ms and the new one fades in over it (two textured quads). Since step 5 of [04-gpu-drawing-plan.md](04-gpu-drawing-plan.md) the GPU paths bake no full-size picture: the UI thread folds the theme gradient and the art weight into the 32 × 18 cover (`backdrop::tint`, 2 KB) and the RSX magnifies it with linear filtering; the CPU path keeps the worker bake.
- **Cost:** nothing changes → the UI thread records nothing (it draws only when something changed). A focus change re-rasterises the few layers that changed; a scrolled grid re-uses the layers of boxes and titles it has seen.

## 3. Design

### Module layout

```
source/gfx/draw_list.h/.cpp     DrawList: vertices + batches + clip stack; Canvas records into it
source/gfx/canvas.h/.cpp        Canvas API unchanged; methods append to a DrawList
source/gfx/raster.h/.cpp        SoftwareBackend: today's rasteriser, replaying a DrawList (host, CPU fallback)
source/gfx/glyph_atlas.h/.cpp   atlas packing; feeds both backends
source/gfx/texture.h            TextureId handles shared by image_cache and the backends
source/platform/rsx_renderer.h/.cpp   PS3 backend: programs, state, batches, textures, labels
source/platform/texture_pool_ps3.cpp  local-memory pool, uploads, deferred frees
source/platform/shaders/*.vcg|*.fcg   Cg sources, compiled by Makefile.ps3 and embedded with bin2s
```

### Contracts

```cpp
namespace gfx {
using TextureId = uint32_t;            // 0 = none
struct Batch { uint8_t program; TextureId tex; Rect clip; uint32_t first, count; };
class DrawList {                       // filled by Canvas on the UI thread
public:
    void reset(int pw, int ph, int lw, int lh);
    void quad(const Vertex v[4], uint8_t program, TextureId tex);
    void push_clip(const Rect& real_px); void pop_clip();
    const std::vector<Vertex>& vertices() const; const std::vector<Batch>& batches() const;
};
struct Backend {                       // SoftwareBackend (host, CPU fallback) and RsxRenderer (PS3)
    virtual TextureId upload(const Image& premultiplied) = 0;   // async on PS3
    virtual void release(TextureId) = 0;                         // deferred until the GPU is done
    virtual void render(const DrawList&) = 0;
};
}
```

### Other changes

- `image_cache` returns a `TextureId` plus its logical size, in place of a scaled `Image`, and keeps one decoded copy per size bucket only until it is uploaded.
- `Canvas::draw_image` and `draw_image_rounded` take the texture.
- `Canvas::pixels()` and direct pixel writes are removed from UI code. The backdrop is the only user (D9).
- `platform.h` gets `platform::submit(DrawList&&)`, which replaces `canvas()` and `present()` on the RSX path. The host implementation replays the list with `SoftwareBackend` into its window buffer.

### Display thread loop (PS3, RSX path)

Every vblank, unchanged except for the step that renders:

```
sysUtilCheckCallback(); poll_pads();
lock g_display_lock { if a new list is published: take it }
if flip_done():
    render(list) into color_buffer[current]   // was: copy_frame_to(current)
    rsxSetWriteBackendLabel(frame_no++)
    flip()                                    // gcmSetFlip + bound the next surface, as today
```

## 4. Compatibility

- **Config and data:** none change format. `data/full_resolution` is ignored once D13 lands, and `data/renderer_cpu` is new.
- **Themes:** Arcade (square corners and pixel font) is a shader mode and a filter setting; the default theme is unchanged.
- **Disk caches:** sized cover JPEGs (`image_register_sized_cache`) stay valid. Their sizes move to the buckets, and old sizes are simply not read again.
- **The desktop build** keeps the CPU path by construction (D12).
- **There is no server side.**

## 5. Security and safety

- **No new inputs.** Textures come from images that are already decoded and bounded (16 MP limit, image.h:33).
- **The GPU-hang risk is the real one:** a bad command or a texture outside its allocation can freeze the console. Mitigations:
  - test every phase in RPCS3 first;
  - bounds-check every texture and vertex offset in debug builds;
  - bound every wait;
  - keep the CPU renderer switch (D14).

## 6. Rollout and rollback

1. Phases ship behind the renderer switch. The default changes to RSX only after the console test plan passes (03-test-plan.md, exit criteria).
2. Rollback: create `data/renderer_cpu` over FTP or from Settings, or install the previous package.
3. Nothing is irreversible; no data is migrated.

## 7. Out of scope

- 3D, video playback, and 4K output (PS3 apps output up to 1080p).
- Rewriting UI layouts. The visual polish in phase 7 uses the same screens.
- An OpenGL host backend.
- SPU offload (decode on SPUs is a separate idea).

## 8. Best practices (RSX / PSL1GHT), quick reference

The sources tag says where each point comes from:

- **[seen]** learned on this console or in this code;
- **[doc]** a document linked in §9;
- **[GPU]** general NV40-class GPU practice, to confirm in the spike.

| # | Practice | Source |
|---|---|---|
| 1 | Flip every vblank from a thread that never waits on the UI; the PS button menu needs it. | seen |
| 2 | Always leave a surface bound (`rsxSetSurface` after every flip). | seen |
| 3 | Bound every wait on a label or flip; never call `rsxFinish` without a bounded sync first. | seen |
| 4 | Avoid `rsxSetTransferData` (infinite loop in PSL1GHT); use `rsxSetTransferImage` or the scaled blit. | seen |
| 5 | One thread writes the command buffer. | GPU |
| 6 | Put per-draw parameters in vertex attributes; fragment constants live in microcode and cost a memory patch. | doc (fp40 profile, PSL1GHT `rsxSetFragmentProgramParameter`) |
| 7 | Batch by program and texture; sort within a clip region; few state changes. | GPU |
| 8 | Premultiplied alpha with `ONE, ONE_MINUS_SRC_ALPHA`. | GPU |
| 9 | `rsxInvalidateTextureCache` after writing or uploading any texture memory. | doc (PSL1GHT samples) |
| 10 | The PPU writes RSX local memory sequentially and never reads it (reads crawl). | GPU / psdevwiki |
| 11 | Free GPU memory only after a label shows the RSX is past its last use. | GPU |
| 12 | Linear textures: pitch a multiple of 64 bytes, offset 128-aligned; no mipmaps, so keep size buckets. | doc (gcm_sys.h), to confirm |
| 13 | Keep the vertex ring in the mapped host memory and the textures in local memory. Local memory has the bandwidth; host memory is for streaming. | doc (psdevwiki RSX) |
| 14 | Test in RPCS3 first; a GPU fault on the console is a hard freeze. | seen |
| 15 | Draw the opaque background first, then everything translucent back to front. With no depth test, keep blending off for opaque quads. | GPU |
| 16 | Turn off unused state at start: depth test, depth write, cull face, alpha test, stencil. | doc (rsxtest) |
| 17 | **No GET_REPORT timestamps (`rsxSetTimeStamp`): time the RSX with backend labels.** `rsxSetTimeStamp` writes its argument at +8 instead of +4, so the RSX reads a stale command word as the report offset; that killed RPCS3's RSX thread once the 1 MB command buffer wrapped. Even with the argument patched into place (PSL1GHT's type 0x10), the console raised RSX graphics exception 0x106 at the first report and the RSX stopped for good (2026-12-01, staged diagnostic, stage 9). That was also the cause of the first-frame stall of the first phase 0 build, which timed the texture upload. For timing, write a backend label before and after the work, flush, and poll both labels with the PPU clock (bounded); for frame time, record when each frame is queued and when its frame label appears. Disassemble every new PSL1GHT command once (`ppu-objdump -d librsx.a`: header at +0, arguments from +4, `current` advanced by the same amount), and test past a command-buffer wrap (> 20 s at 60 Hz). | seen (RPCS3 and console, 2026-12-01) |
| 18 | `rsxVertexProgramGetAttribIndex` is declared but missing from this libgcm (link error); use `rsxVertexProgramGetAttrib(...)->index`. | seen |
| 19 | RPCS3's RSX timestamps are emulator time (tens of µs for 4,000 quads), not GPU cost. RSX timing numbers only count on the console. | seen (RPCS3 0.0.44) |
| 20 | Debug builds run `platform/rsx_check` (rule ids in brackets): per-call checks before each texture, surface, program, vertex array, transfer and label, and a command-stream scan of each frame before it is submitted. RPCS3 tolerates most of the rules below; the console's RSX does not. | seen (2026-12-01) |
| 21 | [TEX-LIN-PITCH] A linear texture's pitch is a multiple of 64 bytes (a 300-pixel A8R8G8B8 row is 1200: pad to 1216). [TEX-PITCH-MIN] Pitch ≥ width × bytes per texel. [TEX-PITCH-FIELD] Pitch < 2^20 (TEXTURE_CONTROL3 holds depth above bit 20). | inferred (nouveau `nv30_miptree.c` aligns linear pitch to 64); doc (gcm_sys.h `gcmTexture.pitch`; `rsxLoadTexture` encoding; RPCS3 `RSXTexture::pitch() & 0xfffff`) |
| 22 | [TEX-LIN-ALIGN] Linear textures start 128-byte aligned. [TEX-SWZ-ALIGN] Swizzled and cube-map textures must. | inferred for linear (NCL GCM texturing notes: "64 or 128" by type; samples use 128); doc for swizzled (gcm_sys.h `GCM_TEXTURE_SWIZZLE_ALIGN_OFFSET` 128) |
| 23 | [TEX-SWZ-POT] Swizzled textures are power-of-two; anything else is LIN with a pitch. [TEX-SIZE] Textures are 1..4096 on each side. [TEX-FMT] In the command the format byte is the libgcm code `0x80 \| format` (0x85 A8R8G8B8, 0xA5 with LIN); `rsxLoadTexture` ORs the 0x80 in. | doc (nouveau `nv30_miptree.c`, `nv30_screen.c` max 4096; `librsx.a` disassembly; RPCS3 `gcm_enums.h`) |
| 24 | [SURF-ALIGN] Colour and depth offsets 64-byte aligned (128 swizzled). [SURF-PITCH] Colour pitch a multiple of 64 and ≥ width × bpp; a swizzled target's pitch is 64. [SURF-SIZE] 1..4096. At 1080p: X8R8G8B8 pitch 7,680 and Z16 pitch 3,840 both qualify. [SURF-ZPITCH] Depth pitch the same way. | doc (gcm_sys.h `gcmSurface`; nouveau: "hardware rounds down render target offset to 64 bytes"); depth pitch inferred |
| 25 | [FP-ALIGN] Fragment microcode 64-byte aligned in local memory, 128 in main. [FP-PREFETCH] The RSX prefetches 16 instructions (256 bytes) past the program: allocate size + 256. | doc (gcm_sys.h `GCM_FRAGMENT_UCODE_*_ALIGN_OFFSET`); prefetch inferred (RPCS3 `gcm_enums.h` `..._INSTRUCTION_PREFETCH_COUNT` 16) |
| 26 | [VTX-FORMAT] Vertex attribute 0..15, elements 0..4, type 1..7, stride ≤ 255 (8-bit field). [VTX-OFFSET] Offset < 0x10000000; bit 31 is the location. [VTX-ALIGN] Offsets and strides multiples of 4. [DRAW-RANGE] Last vertex index < 2^24. | doc (`rsxBindVertexArrayAttrib` encoding, nv40.h masks, RPCS3 `CELL_GCM_VERTEX_*`); alignment inferred (nouveau `nv30_vbo.c`) |
| 27 | [XFER-DST-ALIGN] `rsxSetTransferImage`: destination offset 64-aligned and destination pitch a multiple of 64. [XFER-PITCH] Pitches 1..65535 (16-bit fields). [XFER-BPP] 2 or 4 bytes per pixel only (anything else writes colour format 0). [XFER-SIZE] ≤ 1024 × 1024 per blit (the helper splits). [XFER-DST-LOCAL] Pitched destinations in local memory. [XFER-SMALL] Under 16 pixels wide it reads 16 source pixels a row. | doc (nouveau `nv30_transfer.c` `nv30_transfer_sifm`; PSL1GHT `commands_impl.h`); local destination and small blits inferred |
| 28 | [LABEL-RESERVED] Labels 0..63 belong to the system; use 64..255. [SEM-OFFSET] Semaphore offsets are multiples of 16 below 0x1000. | doc (RPCS3 `gcm_enums.h` `CELL_GCM_INDEX_RANGE_LABEL_MIN` 64; `nv4097.cpp` recovers the FIFO on an unaligned offset) |
| 29 | [REPORT-RANGE] Local report slots 0..2047: GET_REPORT offset < 0x8000 and a multiple of 16. [REPORT-TYPE] Type 1..5, never 0. Type 0x10 (PSL1GHT's timestamp) raised exception 0x106 on the console: no GET_REPORT at all (rule 17). | doc (RPCS3 `gcm_enums.h`, `cellGcmSys.cpp`, `rsx_utils.cpp` "Local RSX REPORT offset out of range", `nv4097.cpp` "Bad type") |
| 30 | [CMD-HEADER] [CMD-COUNT] A method header has bits 0-1, 16-17, 29 and 31 clear, count in bits 18-28 (≤ 0x7ff), method in 2-15 (subchannel in 13-15), bit 30 non-incrementing; jump/call/return are the other forms. [CMD-FLOW] No CALL or RETURN in a frame; a JUMP is the buffer wrap. | doc (PSL1GHT `rsx_internal.h`; RPCS3 `gcm_enums.h` `RSX_METHOD_*`, `RSXFIFO.cpp`) |
| 31 | [CMD-UNKNOWN] The stream check knows only the methods whose helpers were disassembled (rule 17); a new helper adds its methods to the table in `rsx_check.cpp` after its words are checked. In the image's `librsx.a`, `rsxSetTimeStamp` is the only simple helper whose stores do not match its reserved words. | seen (2026-12-01, `ppu-objdump -d librsx.a`) |
| 32 | [CMD-BEGIN] Between `SET_BEGIN_END(type)` and `SET_BEGIN_END(0)` only draws and vertex data; no nesting; no frame ends inside one. [XFER-DATA] No NV0039 (`rsxSetTransferData`) methods (rule 4). | inferred (NV40 / OpenGL begin-end rules); doc for NV0039 (`commands_impl.h`) |
| 33 | **Quitting: never join the display thread, never end the process while the RSX reads app memory.** PSL1GHT's `pthread_join` spins; with the display thread stuck in a system call (pads, after "reading the pads took 495 ms" while downloads stopped) the main thread spun in it at its priority and starved the console off the network (2026-12-01, ○ → Quit during a download). Stop the display thread with a flag, wait for a "finished" atomic with a bound (1 s), and let that thread queue a last frame (texture unit and vertex arrays off, frame label) and wait for its label (≤ 300 ms) before the process may end. A quit deadline thread does the same before `sysProcessExit`. | seen (console) |
| 34 | Name every step of the display thread (`display_step`) so the watchdog can say where it is stuck; log the RSX's GET/PUT and the last frame's command sections on a stall, and install `gcmSetGraphicsHandler`. One console run then names the failing command. | seen (console) |
| 35 | A linear (unswizzled) texture minified a lot is slow on the console: 2,000 textured 32 x 32 quads sampling the 512 x 512 linear cover took about 27 ms of RSX time, and 2,000 textured 128 x 128 quads more than 50 ms (1080p). Draw textures near their size (the D7 buckets), and measure swizzled textures before choosing the cover format. See the phase 0 note for the solid vs textured split. | seen (console, 2026-12-01) |
| 36 | (D15) An animated element in the same cached layer as static ones remakes the whole layer every frame (the header's spinner: a 1280 × 95 layer at 60 Hz). Keep circles, rings and lines in groups of their own, cap groups (96,000 pixels), and log layers rasterised per 10 s (`rsx ui:` line) to catch it. | seen (RPCS3, 2026-12-02) |
| 37 | (D15) Frame-sized plain fills and gradients as layers cost 8 MB of main and local memory each at 1080p: draw them with `solid.fcg` (corner colours) instead. | seen (RPCS3, 2026-12-02) |
| 38 | Rasterising a layer over black and over white gives premultiplied colour (over black) and alpha (255 minus the difference) with the rasteriser unchanged; composited in order with ONE / ONE_MINUS_SRC_ALPHA it equals drawing the contents in order (source-over is associative), within 3/255. | tests/test_gpu.cpp |
| 39 | A linear A8R8G8B8 texture drawn one texel per pixel, quad corners on whole pixels, LINEAR filtering: identical to the CPU copy (no half-pixel offset; RPCS3 frames match the CPU path at PSNR 42.5 dB). Confirm on the console. | seen (RPCS3) |
| 40 | [XFER-SMALL] warnings for textures under 16 pixels wide are harmless here: their pitch is at least 64 bytes, so the 16 pixels a row the blit reads stay inside the staged row. | inferred |
| 41 | RPCS3 on llvmpipe pays per draw call (326 draws: 210 flips per 10 s; ~70: 450–600). Flip counts in Docker measure the emulator; batch by texture anyway. | seen (RPCS3) |

## 9. References

### PS3 SDK (PSL1GHT)

- PSL1GHT source: https://github.com/ps3dev/PSL1GHT. Samples are under `samples/graphics/`: `rsxtest` (shaders, textures, FIFO) and `blitting` (2D blits; see rsxutil.cpp).
- PSL1GHT API docs (Doxygen):
  - index: https://bucanero.github.io/PSL1GHT/
  - `rsx.h`: https://bucanero.github.io/PSL1GHT/rsx_8h.html
  - RSX quick reference: https://bucanero.github.io/PSL1GHT/rsxqk.html
- DeepWiki summaries (third party):
  - graphics system: https://deepwiki.com/ps3dev/PSL1GHT/3-graphics-system-(rsx)
  - command interface: https://deepwiki.com/ps3dev/PSL1GHT/3.1-rsx-command-interface
  - shader compilation: https://deepwiki.com/ps3dev/PSL1GHT/3.2-shader-compilation
- Headers in the build image, at `/usr/local/ps3dev/ppu/include/rsx/`:
  - `rsx.h`, `commands.h` (all `rsx*` commands, e.g. `rsxSetScissor`, `rsxLoadTexture`, `rsxDrawVertexArray`, `rsxSetBlendFunc`, `rsxLoadFragmentProgramLocation`, `rsxSetWriteBackendLabel`, `rsxInvalidateTextureCache`);
  - `gcm_sys.h` (formats, `GCM_TEXTURE_FORMAT_*`, surfaces, flips);
  - `rsx_program.h` (`rsxVertexProgramGetUCode`, `rsxFragmentProgramGetConstIndex`).
- To read them: `docker run --rm --platform linux/amd64 --entrypoint sh pkg-manager-ps3-build:<tag> -c 'cat /usr/local/ps3dev/ppu/include/rsx/commands.h'`.

### Hardware

- psdevwiki RSX: https://psdevwiki.com/ps3/RSX. 256 MB GDDR3 local memory, and up to 224 MB of XDR main memory reachable by the RSX.
- Wikipedia, RSX Reality Synthesizer: https://en.wikipedia.org/wiki/RSX_Reality_Synthesizer. Local-memory bandwidth limits; render targets in either pool.
- envytools, NV40 (Curie) graphics: https://envytools.readthedocs.io/en/latest/hw/graph/curie/index.html. Mostly stubs, but it is where the register names live.

### Shaders

- Cg Toolkit download (3.1, last release): https://developer.nvidia.com/cg-toolkit-download
- Debian package: https://packages.debian.org/sid/nvidia-cg-toolkit
- Cg `fp40` profile (what RSX fragment programs are): https://developer.download.nvidia.com/cg/fp40.html
- `NV_fragment_program2` (the fp40 assembly): https://developer.download.nvidia.com/opengl/specs/GL_NV_fragment_program2.txt

### Libraries to read, not adopt (D1)

- Tiny3D, 2D sprites and TTF fonts on PSL1GHT: https://github.com/wargio/Tiny3D. The crystalct fork has `sprites2D` and `fonts_from_ttf` samples: https://github.com/crystalct/tiny3D
- RSXGL, OpenGL on the RSX: https://github.com/gzorin/RSXGL

### Emulator

- RPCS3: https://github.com/RPCS3/rpcs3. Local setup notes: per-game config `custom_configs/config_PKG228000.yml`; logs in `~/Library/Caches/rpcs3/RPCS3.log`.

### Other

- A PS3 homebrew programming log (PSL1GHT and RSX set-up notes): https://beedge.neocities.org/pages/ps3programming
