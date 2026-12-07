# RSX rendering: development plan

**Status: done (2026-12-04).**
Design: [01-technical-design.md](01-technical-design.md). Tests: [03-test-plan.md](03-test-plan.md).

## Ground rules

- **Branch.** Merge `perf-and-fixes` first: the RSX work touches the same files (`canvas.*`, `image_cache.*`, `platform_ps3.cpp`, `rsxutil.*`, `screens.cpp`). Then branch `rsx-renderer` from `origin/main`. One PR per phase, or per pair of small phases, into `main`.
- **Order of checks for every phase:**
  1. `make tests` and the host runner.
  2. PS3 build.
  3. RPCS3.
  4. The console. Only once RPCS3 is clean.
- **Gate commands for every PR:**
  ```bash
  heavy make tests
  heavy make host
  JOBS=4 heavy tools/build-ps3.sh all
  ```
  Then the RPCS3 run from 03-test-plan.md §Setup.
- **The CPU renderer is the fallback** until phase 8 (D14).
- **No phase leaves the console worse than before.** Until phase 6, the RSX path is off by default (`data/renderer_rsx` flag file during development). After that it flips to on, with `data/renderer_cpu` as the way back. (Phase 6 is built: the RSX is the default in the tree and `renderer_rsx` is ignored; it still has to pass the console test plan.)

## Phases

### Phase 0: spike, shader toolchain, and first RSX draw (S)

**Proves:** D3, D4, D7 (formats and alignment), and D2 (rendering from the display thread).

| Batch | Files | Done |
|---|---|---|
| 0a Toolchain | `tools/ps3-build.Dockerfile` (Cg Toolkit 3.1), `Makefile.ps3` (rule `%.vcg/%.fcg → .vpo/.fpo → bin2s .o`) | `cgcomp` compiles a trivial `.vcg` and `.fcg` in the image. The PS3 build links the embedded programs. |
| 0b First draw | `source/platform/rsx_renderer.{h,cpp}` (minimal), `platform_ps3.cpp` (behind `data/renderer_rsx`), `source/platform/shaders/{ui.vcg,solid.fcg,textured.fcg}` | In RPCS3 the display thread draws one solid quad and one cover texture over the copied CPU frame, every vblank, for 10 minutes. The PS button menu opens and closes. Quitting takes < 1 s. |
| 0c Measurements | log lines only | Logged: the RSX time for 2,000 textured quads (via `rsxSetTimeStamp`/`gcmGetTimeStamp`), the upload time of a 512² texture, and the alignment rules that actually work. |

**Exit:** a go/no-go note in this file, with the numbers. If Cg cannot be installed, fall back to committed binaries (D3 option B) and decide again.

#### Phase 0 status and go/no-go (2026-12-01)

**Decision: GO on the toolchain (D3 option A); go/no-go on rendering is still open: the RPCS3 run had not happened yet, so no 0c numbers.**

- **0a, done.** Cg 3.1 comes from Ubuntu 24.04's `multiverse` component (`libcg` 3.1.0013, which installs `libCg.so`; `nvidia-cg-toolkit` is not needed). With it, `cgcomp -f`/`-v` compile `.fcg`/`.vcg` files. The image now has the tag `pkg-manager-ps3-build:<PS3DEV_TAG>-cg` (`build-ps3.sh` and CI use it). Older images are kept and no longer used. `Makefile.ps3` compiles `source/platform/shaders/*.vcg|*.fcg` and embeds them with `bin2s` as `<name>_vpo` / `<name>_fpo`. A shader with a syntax error makes `cgcomp` exit 1, which fails the build (TC-A10).
- **0b, built, not yet run.** `rsx_renderer.{h,cpp}` and `ui.vcg`, `solid.fcg` and `textured.fcg` compile and link. With `data/renderer_rsx` set, the display thread draws these after `copy_frame_to`:
  - a sliding solid quad;
  - the 512² ICON0 cover, uploaded with `rsxSetTransferImage` from main to local memory;
  - three 300×200 probes, written by the PPU: pitch 1200, pitch 1216, and pitch 1216 at offset 64 mod 128.
- **0c, logged when run.** The code logs these lines:
  - `rsx: upload of the 512x512 texture ... took N us of RSX time`;
  - `rsx: 2000 textured quads 32x32: N us; 2000 textured quads 128x128: N us`, about every 10 s;
  - the PPU time to stage 512² and to memcpy 1 MB into local memory.
  
  Which probe draws correctly answers the pitch and alignment question. RPCS3 timestamps are emulated, so the deciding numbers must come from the console.
- **Next:** run the RPCS3 checks of 03-test-plan.md (TC-S1, TC-S2, a 10-minute run with and without the flag), fill in the numbers here, then decide.

**RPCS3 run 1 (later on 2026-12-01): RPCS3's RSX thread died after about 17 s.**

- Error: "Local RSX REPORT offset out of range", offset 0x41808.
- Cause: PSL1GHT's `rsxSetTimeStamp` stores its argument at +8 instead of +4 (`stw r31,8(r10)` in `librsx.a`). The RSX read a stale command word as the report offset.
- It ran while the stale word was 0, which wrote report 0 and explains the "0 us" readings. It failed once the 1 MB command buffer wrapped and the stale word was an old command header.
- Fix: `set_timestamp()` in `rsx_renderer.cpp` lets `rsxSetTimeStamp` reserve its two words, then writes the argument into the slot the RSX reads (design §8 #17).

**RPCS3 run 2, with the fix (RPCS3 0.0.44, 1280×720, store grid, flag on, 280 s): no fatal lines.**

- Every 10 s: 599–601 flips (60 Hz), longest 19 ms after the first 10 s (42 ms in the first 10 s, during start-up). 0 frames skipped by the vertex-ring guard.
- The overlay draws every vblank over the CPU frame (the red quad slides between screenshots).
- RSX errors: only `NV4097_GET_REPORT: Bad type 16`, from PSL1GHT's report type; RPCS3 still writes the timer.
- Measured in RPCS3 (emulator time, not GPU cost):

| Measurement | RPCS3 result |
|---|---|
| Upload of the 512² texture (1 MB, `rsxSetTransferImage` main → local) | 20 µs |
| 2,000 textured quads, 32×32 | 14–37 µs |
| 2,000 textured quads, 128×128 | 14–37 µs |
| PPU: premultiply 512² into staging | 0.8 ms |
| PPU: memcpy 1 MB into local memory | 0.1 ms |

- Alignment probes: RPCS3 drew all three without skew: pitch 1200 (not a multiple of 64), pitch 1216, and pitch 1216 at offset 64 mod 128. RPCS3 is lenient here, so keep pitch a multiple of 64 and offset 128-aligned until the console confirms.
- **Decision:** go on the approach (toolchain, display-thread rendering, vertex-attribute data, linear textures). The cost numbers (TC-P3, upload budget) need a console run; RPCS3 cannot give them.
- **Console run 1 (1080p, same build): the RSX stopped at its first frame.**
  - Log: "flip held 706 ms", then 0–1 flips every 10 s; the PS menu opened but could not draw.
  - The app itself kept running and exited cleanly from the system menu.
  - RPCS3 tolerated whatever the console did not. The decision on the approach therefore waits for the diagnostic run.
- **Diagnostic build (uploaded to the console, not yet run):** with `renderer_rsx`, the features switch on in 10 stages of 5 s each, and each start is logged as `rsx stage N: …` (flushed):

| Stage | What switches on |
|---|---|
| 0 | CPU copy only |
| 1 | default state and frame label |
| 2 | programs, constant and host-memory vertex arrays bound, no draw |
| 3 | solid draw |
| 4 | main → local upload |
| 5 | cover drawn |
| 6 | probe, pitch 1216 |
| 7 | probe, pitch 1200 |
| 8 | probe at offset 64 mod 128 |
| 9 | timestamps and the 2,000-quad timing |

  - Every second it logs flips, the RSX GET/PUT pointers and any `gcmSetGraphicsHandler` exception.
  - On a stall it logs the command-buffer sections of the last frame and marks the one that holds GET.
- **Not yet verified in RPCS3:**
  - ○ → Quit (pad input could not be sent);
  - the PS button menu over the RSX path;
  - a run with the flag off after this fix (the coordinator's earlier flag-off run, without the fix, was clean for 200 s).

#### Console results (2026-12-01, PS3 at 1080p, `renderer_rsx`, runs via `debugToolChain/ps3-run.sh`)

**Diagnostic run 1:** stages 0–8 all ran at about 60 flips/s, including the pitch-1200 probe and the probe at offset 64 mod 128. Stage 9 (`GET_REPORT` timestamps) raised RSX graphics exception 0x106, and the RSX stopped for good. The first phase 0 build had stalled at its first frame for the same reason: it timed the texture upload with timestamps.

**Diagnostic run 2:** the console froze hard when ○ → Quit was pressed during a download.
- The display thread got stuck in a system call (pads; "reading the pads took 495 ms").
- `platform::shutdown` then sat in `pthread_join`. PSL1GHT's join spins, and that starved the console off the network.

**Fixes:**
- No `GET_REPORT` at all. Timing uses backend labels polled with the PPU clock.
- An orderly RSX shutdown on the display thread: a last frame turns the texture unit and vertex arrays off, and the app waits up to 300 ms for its label.
- No `pthread_join`: a bounded 1 s wait on a "display thread finished" flag.
- The quit-deadline thread stops the display thread before ending the process.
- Watchdog steps for the display thread, and `gcmSetGraphicsHandler` with the stall log kept permanently.
- The `rsx_check` command checker runs in debug builds: per-call checks, a scan of each frame's commands, and refusal of a frame with errors.

**Runs 3–6 (fixed builds): no graphics exception, no stall, no hang.**

| Measure | Console result |
|---|---|
| Flips per 10 s | 590–598 (60 Hz) with nothing happening. The load-test frame every 10 s holds one flip for 50–70 ms, by design of the test. |
| Frame done (queued → frame label seen) | Average 2.2–2.7 ms. This is a 1080p `copy_frame_to` plus the overlay, measured with ~1 ms polling. |
| Texture upload, 512² (1 MB, `rsxSetTransferImage` main → local) | 73 µs |
| PPU: premultiply 512² into staging | 3.5 ms |
| PPU: memcpy 1 MB into local memory | 1.5 ms |
| 2,000 solid quads, 32×32 | 1.2 ms |
| 2,000 textured quads, 32×32, one texel per pixel | 1.2 ms |
| 200 textured quads, 128×128, one texel per pixel | 1.7 ms |
| 2,000 textured quads, 32×32, whole 512² linear cover (16× minified) | 25–30 ms |
| 200 textured quads, 128×128, whole cover (4× minified) | 11.6–12.0 ms (2,000 of them: > 50 ms) |
| Quit with ○ during a running download (run 3; the download had resumed with 4 connections) | 0.73 s to "leaving"; the RSX finished its last frame in 214 µs; the display thread stopped in 5 ms |
| Quit through the system's exit request (runs 4–6) | 0.2–0.5 s from the event to "leaving" |

- **PS button menu over the RSX path:** opened and closed with the app flipping throughout (runs 4 and 6).
- **Screenshot:** the overlay draws correctly over the store grid: `~/.playwright-mcp/output/rsx-console-2026-12-01/run4/rsx-overlay.png`.
- **Linear-texture layouts:** pitch 1200 and offset 64 mod 128 both draw fine. In `rsx_check` they are warnings now, not errors.

**Decision: go.**
- Rendering from the display thread, per-quad data in vertex attributes, linear A8R8G8B8 textures in local memory, and labels for synchronisation and timing all work on the console.
- Condition for phase 2: textures must be drawn near their size. A linear texture minified 4–16× costs 7–20 times as much as the same quads at one texel per pixel. The D7 size buckets are therefore required, not optional. Measure swizzled textures (or a mip level) before choosing the format for the grid bucket (design §8 #35).
- Still open: the load-test frame itself (every 10 s) is for phase 0 only and must not ship. The debug screenshot reads RSX memory and holds flips for 1–2 s while it runs; it is debug only, as before.

### Phase 1: draw list behind `Canvas` and the software backend (M)

**Covers:** R6, the foundation for every later phase. No visual change.

| Batch | Files | Done |
|---|---|---|
| 1a Contracts | `source/gfx/draw_list.{h,cpp}`, `source/gfx/texture.h` | `DrawList`, `Vertex`, `Batch` and `Backend` as in design §3. Unit tests for recording, clip push/pop and batch merging. |
| 1b Software backend | `source/gfx/raster.{h,cpp}` (today's raster code moved out of `canvas.cpp`), `source/gfx/canvas.{h,cpp}` | `Canvas` records; `SoftwareBackend::render` produces pixel-identical frames to today's code for every screen (golden test, TC-A3). |
| 1c Callers | `source/ui/app.cpp:170` (frame build), `source/gfx/font.cpp:294` (glyphs as quads that reference the glyph cache), `platform_host.cpp`, `platform_ps3.cpp` (CPU path replays the list into `g_canvas`) | The host runner and the PS3 CPU path look and measure the same as before (TC-R1). |
| 1d Backdrop | `source/ui/screens.cpp:517–760` | `draw_doubled` no longer writes `c.pixels()`. The baked backdrop is drawn as an image. No UI code touches pixels directly. |

1a goes first; 1b and 1c follow it in order (they share `canvas.cpp`); 1d can run in parallel with 1c.

#### Phase 1 notes (1a–1c done, 2026-12-01)

Where the code differs from design §3, and why (also at the top of `draw_list.h`):

- **Quads, not vertices.** `DrawList` holds one `Quad` per `Canvas` call: the op (fill, gradient, rounded fill or stroke, circle, ring, line, image, rounded image, glyph, clear), its real-pixel rectangle, colours and integer parameters (radius, thickness, opacity). The software backend needs those exact integers to stay pixel-identical. `quad_vertices()` expands a `Quad` into D5's four vertices (premultiplied colour, `p0` = half size, `p1` = radius and thickness) for the RSX backend to write straight into its vertex ring. There is no `DrawList::quad(const Vertex[4], …)` yet.
- **Vertex is 36 bytes.** pos, uv, colour, p0 and p1 as D5 lists them do not fit in 32; decide in phase 2 (for example p1 as two halves).
- **Batches** merge consecutive quads with the same program, texture and clip. `Batch` also carries `image` (a `const Image*`) until phase 2 gives pictures `TextureId`s. Glyph quads always share a Text batch (one atlas from phase 3).
- **Lifetimes until phase 2/3.** Image quads point at the caller's `Image` (image_cache can drop an entry within a frame), so a deferred `Canvas` replays what it has recorded before every picture. Glyph quads point at the glyph cache's bitmaps; the cache is not cleared while a deferred canvas is open (`glyph_cache_hold`).
- **Immediate canvases.** A `Canvas` built on a pixel buffer (the backdrop's worker pictures in `screens.cpp`) records and replays each draw at once, so pictures can be read while the canvas is open. `Canvas::pixels()` on the frame canvas replays what was recorded so far and returns the frame, so `draw_doubled` (1d) keeps working, in order.
- **Frame build (1c).** `App::draw` records into a static `DrawList` and replays with a `SoftwareBackend` into `platform::canvas()` before `present()`. `platform_host.cpp` and `platform_ps3.cpp` are unchanged; the PS3 CPU path gets the replay through `app.cpp`.
- **draw_stats** now times the replay per kind of draw; text time is layout plus recording, and glyph blending counts as text in the replay.

Evidence:

- TC-A3 goldens: `tests/test_draw_golden.cpp` draws three scenes (every operation with nested, empty and off-frame clips, the Arcade theme, and a store grid) at 1280×720 and 1920×1080. The expected 64-bit hashes were recorded from the rasteriser before the change, immediate and deferred paths both match them, and they match each other pixel for pixel.
- TC-A1/A2: `tests/test_draw_list.cpp`.
- Speed on the Mac (`PKGM_DRAW_BENCH=1 build/host/tests draw_bench`): the store scene took 0.36–0.38 ms a frame at 720p before and 0.34 ms after, recorded and replayed. Runner StoreScreen draw average over three alternating runs: 1.63 → 1.50 ms at 720p and 2.9 → 2.7 ms at 1080p.
- TC-R2: runner shots taken with the old canvas and the new one on the same tree differ only in the clock, the Mac's free disk space and ticker or scroll timing (the same differences two runs of one binary show). TC-A9: the ASan runner and the ASan unit tests reported nothing.

### Phase 2: RSX backend, fills, images, clips (L)

**Covers:** R3, R5, R7.

| Batch | Files | Done |
|---|---|---|
| 2a Renderer | `rsx_renderer.cpp`: programs, default state (design §8 #16), vertex ring (D10), batches, `rsxSetScissor`, labels (D11) | Every `Batch` of a list renders: solid fills, gradients and images. The rounded shapes still go through a temporary path that draws them square or as CPU-made textures, so the screens stay complete. |
| 2b Texture pool | `source/platform/texture_pool_ps3.cpp`, `source/gfx/image_cache.{h,cpp}` | `image_get` gives a `TextureId`. Buckets of 256/512/1024 (D7). Staging, `rsxSetTransferImage` upload, invalidate, LRU with deferred free, 96 MB budget. Main-memory scaled copies are gone on the RSX path. |
| 2c Display thread | `platform_ps3.cpp` (`display_main`), `rsxutil.cpp` | Renders the latest list on every vblank in place of `copy_frame_to` (design §3 loop). Draw lists are triple-buffered. |

**Exit:** with `renderer_rsx` set, the store grid is complete and correct in RPCS3 (TC-V1…V4), and the frame time numbers are logged.

### Phases 3–5: replaced by the hybrid (design D15, 2026-12-02)

The glyph atlas (phase 3), the signed-distance shape shader (phase 4) and the GPU blur (phase 5) are not built. Decided with the user during phase 2: every new RSX path is a console risk that RPCS3 does not catch. Instead the RSX only composites, with the two programs of phase 0, and the unchanged CPU rasteriser draws everything that is not a picture into layer textures cached by content (D15). The backdrop is baked on a worker as before and cross-faded by the RSX (two textured quads, 300 ms).

A glyph atlas, `text.fcg`, `shape.fcg` (with its C++ twin `gfx/sdf.h`) were written and ran in RPCS3 before the change; they were deleted, not left unused (nothing of them is in the tree).

### Phase 6: native resolution and 60 fps (S)

**Covers:** R1 and R2. The RSX becomes the default.

| Batch | Files | Done |
|---|---|---|
| 6a Pacing | `platform_ps3.cpp` (`present` → `submit`, `animation_interval_ms` 16), `app.cpp` (one list per vblank at most) | 60 fps with no 33 ms sleep. The UI thread idles when nothing changes. |
| 6b Resolution | `rsxutil.cpp` (no separate frame buffer or scaled blit on the RSX path), `screens.cpp:2900` (Resolution row removed) | Drawn at the TV mode. Default flipped to RSX, `data/renderer_cpu` is the rollback. |

**Exit:** the full console test plan passes (03-test-plan.md exit criteria).

#### Phase 2 and 6 notes, with D15 (2026-12-02, RPCS3 in Docker only; the console has not run it)

What was built:

- `source/gfx/gpu.{h,cpp}`: `StagingRing` (21 MB of the RSX-mapped host memory, allocated in order, given back in any order); `TexturePool` (TextureIds with a generation, uploads queued from staging with a byte budget per vblank (4 MB) and at least one a vblank, residency in local memory, 96 MB budget, LRU eviction only of textures whose last use is at or below the frame label and below the current frame, frees of released textures deferred until the label passes their last use, staging given back when the copy's frame is done); `ListExchange` (three draw lists: building, published, current; a newer list replaces one never taken); `GpuLink` (the UI side: textures for pictures, D15's layer cache, publishing). `Image` carries its texture (`ImageTexture`: a copy has none, a move keeps it, the Image going releases it).
- `source/gfx/canvas.*`: a `Canvas` made on a `GpuLink` records into the link's scratch list; pictures become texture quads, the draws between them layers. UI code is unchanged. `blend_mask` takes a glyph key (face, size, code point) so layers hash glyphs without reading them.
- `source/gfx/raster.*`: `SoftwareBackend::render_region` draws part of a frame into a buffer of that part only (layers).
- `source/platform/rsx_renderer.*`: rewritten. Vertex buffers per list (3 × 3 MB in host memory, written once when the display thread takes the list, rewritten only after the frame label passes the last frame that read them), uploads, batches with texture binds and scissors, the solid and textured programs only, frame label, stall log, graphics-exception handler, `rsx_check` on every call and every frame in debug builds, orderly shutdown. The phase 0 overlay, staged diagnostic and load test are gone.
- `source/platform/platform_ps3.cpp`, `rsxutil.*`: the RSX renderer is the default; `data/renderer_cpu` is the rollback (D14). RSX path: drawn at the TV's mode, no frame buffer and no CPU canvas, `animation_interval_ms` 16, `submit()` publishes and waits at most 20 ms for the display thread to take the list (one list a vblank; the display thread never waits on the UI). Settings > Resolution is shown only on the CPU path.
- `source/ui/app.cpp`: the frame is drawn on the GPU canvas when `platform::gpu()` is set. `source/ui/screens.cpp`: the backdrop cross-fade (GPU path only).
- `tools/rpcs3-docker.sh run --res 720|1080` (`RPCS3_RES`).

Deviations:

- **No cover size buckets in use.** `gfx::texture_bucket` (D7) exists and is tested, but `image_cache` still makes each cover at exactly its drawn size (on a worker, kept on disk), so every picture texture is sampled one texel per pixel, which is what §8 #35 asks. Buckets would trade sharpness (bilinear minification up to 2× with no mipmaps) for nothing until phase 7's focus zoom; wire them in there.
- **Big plain fills and gradients** (larger than one layer) are drawn by `solid.fcg` with per-corner colours instead of becoming frame-sized layers: no 8 MB textures for a background or a dimming overlay.

Lessons (also in design §8, rows 36–41):

- An animated element grouped with static ones remakes the whole group every frame: the header's spinner remade a 1280 × 95 layer at 60 Hz. Circles, rings and lines now group only with each other, groups stop at 96,000 pixels, and a group that starts with an opaque fill covering it is rasterised once instead of twice.
- RPCS3 on llvmpipe pays per draw call: 326 draws a frame gave 210 flips per 10 s, about 70 draws 450–600. That is the emulator, not the console.

Evidence (RPCS3 0.0.44 in Docker; `~/.playwright-mcp/output/rsx-phases-2026-12-01/`; numbers per 10 s window unless stated):

- Host: `make tests` 60 tests pass, among them `tests/test_gpu.cpp` (staging, pool deferred frees and LRU (TC-A5), upload budget, triple buffering, premultiplied uploads and texture lifetime (TC-A8), buckets (TC-A4), layers composited like the rasteriser (at most 3/255), the layer cache by content and by position, grouping, the UI and display threads at once). The same under ASan + UBSan and TSan: no reports (UBSan flags a pre-existing shift in `stb_image_write.h`).
- Visual: the CPU and RSX frames of the search screen differ by PSNR 42.5 dB (a few levels); store, details, settings, about, downloads with the paused queue and the Arcade theme look the same as the CPU path.
- Final runs, 2026-12-02 (folders `final*`; one session each: start, hold Down 2.5 s, details, tabs, Downloads with the console's two-download queue, Settings, Arcade theme and back, search, hold Down 3 s, ○ → Quit; 140 s):

| Run | Verdict | Flips per 10 s (min/avg) | UI rasterising per recorded frame | Display thread PPU per frame | Queued → frame label (avg/max) | rsx_check errors / refused | Free memory at the end |
|---|---|---|---|---|---|---|---|
| RSX 720p #1 | pass, left at 140.3 s | 393 / 479 | 0.41 ms | 0.25 ms | 2.8 / 65 ms | 0 / 0 | 59 MB |
| RSX 720p #2 | pass | 395 / 488 | 0.37 ms | 0.24 ms | 2.9 / 65 ms | 0 / 0 | 65 MB |
| RSX 720p #3 | pass | 359 / 470 | 0.41 ms | 0.26 ms | 3.0 / 77 ms | 0 / 0 | 71 MB |
| RSX 1080p | pass | 236 / 345 | 0.51 ms | 0.30 ms | 3.7 / 149 ms | 0 / 0 | 24 MB |
| CPU 720p (`renderer_cpu`) | pass | 596 / 599 | (CPU draws every frame) | – | – | – | 65 MB |
| CPU 1080p (`renderer_cpu`) | pass | 593 / 598 | | – | – | – | 65 MB |

  No graphics exception, stall or watchdog line in any run; the RSX finished its last frame at quit in 3–14 ms. The only checker findings are XFER-SMALL warnings (§8 #40). Flips under 600 on the RSX path are RPCS3's cost per draw call on llvmpipe (§8 #41), not the console's. Free memory at 1080p ends lower than on the CPU path, which draws at 720 lines: pictures, glyphs and the 8 MB backdrop are at 1080p size (and the old backdrop is held while it fades); watch TC-P6 on the console.
- One CPU-path run at 1080p (`diag6-cpu-1080`) crashed at 51 s in `store::cover_warmer::run()` → `pthread_join` (PSL1GHT pthread-emb, reading a handle that held the text "art:game"); a rerun passed.
- **Both fixed (2026-12-02):**
  - **The crash:** pthread-emb keeps each thread's data in `__threadInfo[thread id & 0xff]`. The cover warmer started 2 threads per batch of 24 covers, and Cache images & info 5 per 50 titles. After about 256 starts, a new thread took the slot of a live one, which then read freed memory. Both now use `lib::ThreadTeam` (`core/worker.h`): the same threads for every round (tests: `thread_team_*`).
  - **Memory at 1080p:** on the RSX path the backdrop is kept at half size, and the RSX enlarges it with filtering. The panel is drawn over it, not baked in. That is 2 MB a picture instead of 8, for the Store's and a details page's backdrop plus the ones fading out. The image cache's budget is 28 MB when drawing more than 720 lines.
  - **Reruns (`verify4/5-rsx-1080`):** pass, with free memory 57–67 MB during the session and 38–43 MB at the end (was 24); flips 353–361 avg. RSX 720p (`verify2`) ends at 73 MB, CPU 1080p (`verify3`) at 68 MB.

### Phase 7: visual polish (M)

**Covers:** R4. Uses only what phases 2–5 built.

- **Focus:** the focused tile scales to 1.12 with a spring (critically damped, about 180 ms), with a soft glow or shadow and a 512 texture swap.
- **Scrolling:** eased scroll position (no jumps), with tiles fading in as their textures arrive.
- **Backdrop:** a cross-fade of about 300 ms on focus change, with a slight parallax drift.
- **Text:** title scrolling at sub-pixel positions (the ticker in `widgets.cpp`).
- **Bring back what had degraded.** Before this phase, collect a list of the specific screens and elements from you and compare them with `docs/screenshots/*.png`.

Each effect gets a config switch only if it costs > 1 ms a frame.

### Phase 8: cleanup (S, after a release)

- Remove the CPU path on the PS3: `copy_frame_to`, the scaled blit, `g_canvas`, `kFullResolutionFile` and the flag files.
- Keep `SoftwareBackend` for the host.

## Requirement to batch mapping

| Requirement | Batches |
|---|---|
| R1 60 fps | 2a, 2c, 3b, 6a |
| R2 sharp | 3a, 6b |
| R3 covers as textures | 2b, 7 |
| R4 visual quality | 4a, 4b, 5a, 5b, 7 |
| R5 no new freezes | 0b, 2c (display-thread invariants), every phase's RPCS3-then-console gate |
| R6 host and tests | 1a, 1b, 1c, 3a, 4b, 5b |
| R7 PPU freed | 2b, 3b, 6a |
| R8 rollback | flags in 0b, 6b; removal only in 8 |

## Risks and what happens if they hit

| Risk | Signal | Response |
|---|---|---|
| Cg will not install in the image | 0a fails | Committed shader binaries (D3 B). |
| RPCS3 renders differently from the console | The console differs from the TC-V goldens | Console screenshots (`shot_req.txt`) are the reference. Note the RPCS3 difference in 03-test-plan.md. |
| Texture upload stalls frames | The phase 0c measurements, or a frame > 20 ms when covers arrive | Limit uploads per vblank (budget in bytes), and spread large uploads over frames. |
| The PS button menu freezes on the RSX path | TC-S1 fails | Stop. Compare with the CPU path; the likely cause is a surface or label left in a bad state. Don't continue the phase until it is fixed. |
| Local-memory budget too small | Covers evicted while visible | Drop the 1024 bucket to 768, consider DXT1 for the grid bucket (8:1). |
