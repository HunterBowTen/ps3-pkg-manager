# RSX drawing: moving UI drawing from the PPU to the RSX

**Status: finished on the desktop and in RPCS3 (2026-12-06); the console has run none of it.** Steps 0 to 3 and 5
done; step 4 built behind the flag file `data/gpu_shape_program`, off by default; step 6 skipped (not needed). Nothing
is committed: [§10](#10-versions-and-commit-plan) says how to commit it, [§11](#11-console-test-plan) how to test it
on the PS3 in one session. Size: L. Builds on [01-technical-design.md](01-technical-design.md) (D15, the layer cache)
and its rules in §8.

## Where it ends

### What each step changed

| Step | What it changed | New RSX program or command | Default |
|---|---|---|---|
| 0 | `debugToolChain/rsx-scenario.sh` and `debugToolChain/rsx-numbers.py` (one repeatable scenario, desktop and RPCS3, the §9 numbers); `PKGM_CONSOLE_LIMITS` on the SDL build; `direct` and atlas counters in the logs | no | – |
| 1 | UI atlas (`ui_atlas.cpp`, 1024², dirty rectangles patched outside the upload budget); text drawn as one textured quad per glyph | no | on |
| 2 | Fills, gradients, rounded rectangles and strokes, circles and rings drawn from atlas sprites and the white texel, one program for the whole UI, clip-free direct quads: 6 to 10 batches a list | no | on |
| 3 | `ui::FramePacer`: 60 fps while something moves (one vblank from the video mode), 33 ms otherwise, an 8 ms guard; cover keys kept per title (the `covers ahead` peaks) | no | on |
| 4 | Shape program (`ui_shape.vcg`, `shape.fcg`, `textured_rounded.fcg`, fp32): rounded shapes and rounded covers by signed distance, 36-byte vertices, batch reordering; three new `rsx_check` rules | **yes** | **off** (`data/gpu_shape_program`) |
| 5 | Backdrop as a 32 × 18 (21 × 12 at 720p) texture magnified by the RSX, made on the UI thread in 0.02 to 0.06 ms; plain backdrops drawn directly; fix: the blurred backdrop showed the tile's cover, stretched | no | on |
| 6 | Skipped: Arcade pictures are drawn 1:1 and as sharp as the CPU path. Found and fixed instead: the CPU path lost every third Arcade grid line at 720p | no | – |

`data/gpu_layers_only` (PS3 and desktop) still gives the all-layers path of D15 for comparing; `data/renderer_cpu` the
software path. Both win over `gpu_shape_program`.

### The numbers, step 0 to now (§9)

| Tier | Draw stage avg / max (ms) | Layers rasterised / 10 s | Batches per list | Flips / 10 s |
|---|---|---|---|---|
| RPCS3 Docker 720p | 1.3 / 35.8 → 0.9 / 9.4 (step 3) | 60 (max 155) → 1 (max 4) | 40–160 (avg 133) → 6–10 (avg 7) | 300 at the 30 fps limit → 600 at 60 |
| RPCS3 Docker 1080p | 1.8 / 52.3 → 1.1 / 14.3 (step 4, flag off) | 55 (max 120) → 1 (max 3) | 44–172 (avg 144) → 7–10 (avg 8) | 248 → 535 (llvmpipe-bound, UP-6) |
| Desktop 720p | 0.4 / 2.8 → 0.3 / 1.2 | 147 (max 264) → 3 (max 4) | 36–162 (avg 116) → 7–9 (avg 8) | paced 33 ms → 60 Hz while moving (59.5 to 60 fps) |

- Rasterising on the UI thread: 7.0 to 9.2 ms per 10 s in RPCS3 → 0.1 ms; layers hashed per 10 s 14,100 → about 450 to 690.
- Frames while moving: RPCS3 720p 60.0 fps (p99 21.5 ms in the worst window), desktop 59.7 to 60.0; RPCS3 1080p is held
  by the emulated display in Docker (45 to 53), not by drawing.
- Backdrop with art (`--covers --blur`): staging 7.2 → 0.2 MB per 10 s at 720p, the `backdrop` part of the draw stage
  40 → 0.2 ms at 1080p, the worker bake (5 to 15 ms per move) gone.
- Atlas: 0 resets in every run (synthetic Latin names; real CJK lists unmeasured).

### Off by default

- `data/gpu_shape_program` (step 4). It is the only new RSX program; RPCS3 does not report RSX faults (RP-1, RP-2), so it
  stays off until §11 part C passes on the console. Then: delete the flag check, turn batch reordering on for every
  list, and remove the step 2 sprites that it replaces (in a later change).

### Open console questions

1. Is the console's PPU under the 8 ms guard on moving frames (store grid, first sight of a row of tiles: text
   measuring and `full_status` reached 7.7 and 8.2 ms at 1080p in RPCS3)? Does it hold 60 fps (≥ 58, p99 ≤ 20 ms) at
   720p and 1080p, and does a download keep its speed while moving?
2. Is the shape program safe and exact on the RSX (no fault, no fp16 steps on large corners, no seams), and what does it
   cost at 1080p?
3. Does the console's linear filter match the CPU picture 1:1 (RP-4) and when magnifying the backdrop 40 to 60 times
   (banding)?
4. How often does the atlas reset with real lists that have Japanese, Korean and Chinese names?
5. The unexplained 21 ms frame in RPCS3 1080p (image cache bookkeeping during worker 404s): contention or emulator?

## 1. Context

### Today

Since D15 the RSX only composites. The UI thread records `Quad`s through `gfx::Canvas`, `GpuLink::layers`
([gpu.cpp:382](../../../source/gfx/gpu.cpp)) cuts them into groups, hashes each group, and a group not
in the cache is drawn on the PPU twice by `SoftwareBackend` (over black and over white), staged and
uploaded. The RSX then draws textured quads (layers, pictures) and solid quads (large fills,
gradients) with `solid.fcg` and `textured.fcg`.

What still costs the PPU, and why:

| Cost | Where it comes from |
|---|---|
| Rasterising missed layers | Any change inside a group remakes the whole group: a new label, a progress number, a ticker's offset, a spinner dot, a focus frame that grows during the 180 ms zoom ([store_grid.cpp:29](../../../source/ui/screens/store_grid.cpp)). |
| Hashing every group, every frame | `emit_layer` hashes each group's quads (glyph masks byte by byte when they have no key) even when every group hits. About 90 groups per recorded frame on the store grid. |
| Staging copies and uploads | Every miss is copied into staging and uploaded through the blit engine. |
| Draw calls | About 90 batches per list, one per layer texture. RPCS3 pays per draw call (§8 rule 41). |

### Baseline we have (RPCS3 in Docker, 720p, smoke run of 2026-12-06)

From `build/smoke/rpcs3/logs/pkg-manager.log`:

- Idle store grid: 33 recorded frames per 10 s, 2,970 layers hashed, 0 to 1 rasterised; the
  display thread spends 0.22 ms of PPU a frame; 97 quads in 89 draws per list.
- After moving around: 104 recorded frames per 10 s, 130 layers rasterised (1.26 M pixels,
  19.7 ms), 6.9 MB staged. The costliest misses were list rows with text
  (`744x91 fill+glyph`, 5 ms for 6) and big rounded strokes (`769x489 rstroke`, 8 ms for 1).

These are emulator numbers. They show *what* misses, not what it costs on the console; step 0
measures that.

### Goal

Move every per-pixel UI operation the RSX can do safely to the RSX, so that a UI change costs the
PPU only layout and quad generation, and so that motion (focus zoom, tickers, spinners, scrolling)
needs no rasterising at all.

What stays on the PPU in any design: layout and text measuring, glyph rasterising (once per
glyph), image decoding, the backdrop's worker bake, animation state and input.

### Decisions to respect

- **D15's safety rule** (every new RSX program is a console-freeze risk RPCS3 does not catch) holds
  for part A: steps 1 to 3 add no shader, no surface and no new kind of command. They change only
  vertex data and texture contents. Part B adds programs and is optional.
- **The desktop GPU path** ([gpu_sdl.cpp](../../../source/platform/sdl/gpu_sdl.cpp)) draws the same
  lists with `SDL_RenderGeometry`, so every part A step runs and can be measured on the Mac first.
- **The software path** (`SoftwareSink`, `data/renderer_cpu`) stays unchanged and remains the
  reference picture.
- **Rollback during the experiment:** a flag file `data/gpu_layers_only` makes `GpuLink` behave as
  today (every op a layer). Removed once the steps have shipped in a release.

## 2. Ranking

Biggest win first. "Win" means PPU time and dropped frames removed in the common screens (store
grid, downloads, details).

| # | Step | Win | Risk | Size | New RSX program |
|---|---|---|---|---|---|
| 0 | Baseline and harness | enables the rest | none | S | no |
| 1 | UI atlas and text as quads | largest: text is in most missed layers, tickers and progress become free | low | M | no |
| 2 | Shapes from atlas sprites: fills, rounded rects, strokes, circles, rings, straight lines | large: focus zoom, spinner, frames and cards stop rasterising | low | M | no |
| 3 | 60 fps while animating | visible smoothness (design R1) | low | S | no |
| 4 | Shape program (SDF): rounded covers, exact edges | medium: rounded images leave the layer path | **high** | M | yes |
| 5 | Backdrop on the RSX | small: the bake is on a worker already | medium to high | M | maybe |
| 6 | Arcade theme as a sampler mode | smallest | low | XS | no |

Steps 1 and 2 share one texture, the UI atlas, so that after them almost the whole UI is one
program, one texture and one batch per clip rectangle.

## 3. Step 0: baseline and harness (S)

**Status: done 2026-12-06** on the desktop and in RPCS3 (720p and 1080p); the console row waits for the PS3.

**Why first:** the ranking above comes from emulator logs. We need console numbers per step and
one repeatable scenario to compare them.

1. **Scenario.** A scripted pass over the store grid: 40 presses right and down at the repeat rate,
   a focus zoom on each, one page of the Downloads tab with an active download, the details
   screen, back. Desktop: a `tools/mac-run.sh` script with `PKGM_CONSOLE_LIMITS=1`. RPCS3 Docker and
   the console: the same keys from a pad script if `/pad.ps3` works, else by hand for 60 s.
2. **Numbers logged** (most exist; add what is missing to the `rsx ui:` and frame profile lines):
   - UI thread per recorded frame: the `draw` stage avg and max, and the `layers` section
     ([app.cpp:62](../../../source/ui/app.cpp) profile);
   - layers hashed, rasterised, pixels and ms per 10 s; staging KB;
   - batches and quads per list;
   - flips per 10 s and frames with a missed vblank;
   - new: **direct quads** per list (quads that skipped the layer path) and **atlas** uploads,
     KB and resets per 10 s.
3. **Record** the three tiers' numbers in a table at the end of this document (§9).

Done when the table has a desktop and an RPCS3 row; a console row when the PS3 is on.

**What was built:**

- `debugToolChain/rsx-scenario.sh desktop|rpcs3 [--res 720|1080]` runs the scenario and prints the §9 numbers
  (`debugToolChain/rsx-numbers.py <log>` reads any log). It makes 2,000 synthetic titles whose packages a
  throttled local server sends (about 1.1 MB/s), so the download stays active. The scenario: grid
  idle, down held 1.2 s, right and left held 0.6 s, up held 1.2 s (the app's own repeat), then five
  right/left pairs with the zoom finishing, details, ✕ to download, back, R1 to Downloads for 6 to
  10 s, □ to stop the download, L1, details again, back, quit. About 50 moves in all.
- Desktop: the SDL build through `APP=sdl tools/mac-run.sh`, `PKGM_RENDERER=gpu`,
  `PKGM_CONSOLE_LIMITS=1`. That variable now also applies to the SDL build: frames paced to 33 ms
  (as the console's `present()`) and the console's 64 MB image budget. Before, the Mac recorded 105
  to 120 frames a second at the display's refresh rate.
- RPCS3: `tools/rpcs3-docker.sh run` with a generated script (`keys`, `hold`). The script saves the
  app's data folder in the container, empties the lists and the download queue, puts the synthetic
  list in, and restores everything afterwards (also any XMB task or package file of a synthetic
  title). The emulated PS3 resolves names through its own DNS, so the list uses the IP of
  `host.docker.internal` (192.168.65.254), not the name.
- New counters, 0 until step 1: `direct` quads per list in the `rsx:` and `sdl gpu:` lines
  (`last list N quads (D direct) in B draws`, from `DrawList::direct_quads()`), and in the
  `rsx ui:` and `sdl gpu ui:` lines `N direct quads (x a list); atlas U uploads (K KB), R resets`
  (`GpuLink::Stats::direct`, `atlas_uploads`, `atlas_bytes`, `atlas_resets`).

**What it does not automate:**

- The console: the PS3 is off in this phase.
- In RPCS3 a key goes through `docker exec` and xdotool, about 0.5 s apart; the repeat rate comes
  only from held keys.
- The synthetic titles have no covers (the RPCS3 run asks gametdb and the PlayStation Store, gets
  404s), so cover decoding and picture uploads are lighter than with real lists.
- The desktop numbers measure the Mac's CPU: they say what misses, not what it costs.

## 4. Part A: no new RSX program

### Step 1: UI atlas and text as quads (M)

**Status: done 2026-12-06** on the desktop and in RPCS3 (720p and 1080p, `rsx_check` on, 0 errors); the
console waits for the PS3. What was built and where it differs from the plan below: see "What was
built" at the end of this step.

#### The atlas

New `source/gfx/ui_atlas.{h,cpp}` (portable, owned by `GpuLink`, used on the UI thread only).

- **Texture:** 1024 × 1024 A8R8G8B8, linear, pitch 4,096 (§8 rules 21–23), 4 MB of local memory
  from the existing `TexturePool` budget. Premultiplied like everything else.
- **Shadow copy:** a 4 MB main-memory copy of the atlas pixels. The PPU never reads local memory
  (§8 rule 10). Uploads are staged from the shadow.
- **Packing:** shelf packer. Shelf heights rounded up to 4 px, 1 px of transparent padding around
  every sprite so linear filtering never mixes neighbours.
- **White texel:** a 4 × 4 opaque white block at (0,0). Solid quads sample its centre, so fills
  and text share one program and one texture (step 2 uses it).
- **Lookup:** `std::unordered_map<uint64_t, Sprite>` with
  `Sprite { uint16_t x, y, w, h; int16_t ox, oy; }`. Keys are the glyph keys font.cpp already
  makes (`key(face, px, fallback, cp)`, passed to `blend_mask` in `q.i[1..2]`); step 2 adds shape
  keys in another key range.
- **Pixel format of a glyph:** coverage `a` stored as `(a, a, a, a)`. Drawn with `textured.fcg`
  (`tex2D * colour`) and a premultiplied vertex colour, the result is coverage × colour: what
  `blend_mask` does on the CPU, within rounding.

#### Uploads: dirty rectangles, not whole textures

- `TexturePool` gains `update(TextureId, Rect, uint32_t staging_offset, uint32_t staging_pitch)`.
  It queues an `Upload` whose destination is `texture.offset + y * pitch + x * 4` with the
  texture's pitch. The renderer's existing `transfer()` already takes a destination offset and pitch.
- **Alignment (§8 rule 27, XFER-DST-ALIGN):** the destination offset must be 64-byte aligned, so
  a dirty rectangle's left edge is rounded down to a multiple of 16 pixels and its width up to one.
  The widened pixels come from the shadow copy, so they are rewritten with their own values.
- **One dirty rectangle per shelf per frame:** new glyphs on a shelf are merged into one
  rectangle, so a frame of new text is one to three transfers.
- **Not subject to the 4 MB per-frame budget:** atlas updates go in their own queue, and the
  renderer applies all of them before drawing the list that needs them. Each published `DrawList`
  carries `atlas_serial`. The renderer draws a list only after the atlas updates up to that serial
  are in the command stream, before the draws. This keeps a glyph from ever showing before its
  pixels arrive.
- **No write-after-read hazard:** new sprites go into space no earlier frame references. Rewriting
  neighbours with identical values is harmless.
- **`rsxInvalidateTextureCache`** after the updates, as today (§8 rule 9).

#### When the atlas is full

- Start a new atlas: a new `TextureId`, the shadow cleared, the white texel and the sprites used by
  the current frame re-added. The old texture is released through the pool, so it is freed only
  after the RSX passes its last use (§8 rule 11). At most one reset per recorded frame; anything
  that still does not fit falls back to a layer for that frame and is counted.
- Japanese, Korean and Chinese game names are the likely cause of resets. If step 0's logs show
  resets more often than once a minute, go to 2048 × 2048 (16 MB) or a second page.

#### Drawing text

- **`Quad` gets texture coordinates:** `uint16_t u0, v0, u1, v1` in texels. `quad_vertices`
  ([draw_list.cpp:81](../../../source/gfx/draw_list.cpp)) turns them into normalised UVs, keeping 0..1
  as the default. The renderer and the SDL path need no change for that, since they already read
  `Vertex::u/v`.
- **In `GpuLink::layers`**, a `Glyph` quad with a key (`q.i[3] == 1`) becomes a **direct quad**:
  - the current group is closed first, as is done for big solid fills today, so drawing order is
    kept;
  - the glyph is looked up or added to the atlas;
  - one textured quad goes into the published list, pixel-aligned (`q.r.x/y` are already whole
    pixels; the atlas sprite is drawn 1:1, §8 rule 39).
- Glyphs without a key keep the layer path.
- **Clipping** stays the scissor of the batch (`push_clip`). The ticker's moving text is then just
  quads at a new x inside the same scissor.
- **Batching:** `DrawList::add` already merges quads with the same program, texture and clip. A row
  of text becomes one batch.

#### Desktop

`gpu_sdl.cpp` handles `update` with `SDL_UpdateTexture(texture, &rect, pixels, pitch)` from the
same staging bytes.

#### Tests (`tests/test_gpu.cpp`, `tests/test_ui_atlas.cpp`)

- The packer places, pads and resets as specified. The white texel survives a reset.
- Dirty rectangles are 16-pixel aligned and merged per shelf.
- `update` produces the right destination offsets and queues outside the byte budget.
- **Text through the atlas composites like the rasteriser:** draw strings in several faces,
  sizes and colours, composite the published list in software (as
  `gpu_layers_composite_like_the_rasteriser` does), and compare with `SoftwareSink`: at most 3/255.
- A ticker frame and the next one rasterise no layer.

#### Done when

- On the store grid scenario, no layer that contains only text is rasterised. Missed layers drop
  by at least half against step 0.
- Atlas uploads stay under 64 KB per 10 s after the first screenful.
- The desktop and RPCS3 pictures match the software path (golden tests and an RPCS3 screenshot
  check).

#### What was built

- `source/gfx/ui_atlas.{h,cpp}` as specified (`UiAtlas`, 1024², shelves rounded to 4 px, 1 px padding,
  white 4 × 4 block at (0,0), one dirty rectangle per shelf aligned to 16 px). Sprites are made from the
  mask the `Glyph` quad already carries (`q.mask`, stride `q.i[0]`), so **font.cpp did not change**.
- `Quad::u0, v0, u1, v1` in texels of `kAtlasSize`; `quad_vertices` maps them, 0..1 when `u1 = v1 = 0`.
- **Direct glyphs keep `Op::Glyph`** (program `Text`, `tex` = the atlas). A batch with a texture is drawn
  with `textured.fcg`, so no renderer change was needed. Step 2 should give fills and glyphs one program
  so that they share batches (the batch key is program + texture + clip).
- **Batches merge on the clip rectangle, not the clip index,** and `push_clip` reuses the last entry
  when the rectangle is the same. Without this, every direct quad pushed its own clip and a row of
  text stayed one batch per glyph.
- `TexturePool::update(id, rect, staging, pitch)` queues a patch with a serial;
  `updates(frame, out)` returns them in order (stopping at a texture still waiting for its first
  upload), with the destination offset `offset + y * pitch + x * 4`, outside the byte budget. The
  published list carries `atlas_serial`; the RSX renderer and `gpu_sdl.cpp` apply the patches after
  the frame's uploads and before drawing, then `rsxInvalidateTextureCache`. The `rsx:` and `sdl gpu:`
  lines count `atlas patches N (K KB), F frames before their atlas` (F was 0 in every run).
- **A new atlas texture is uploaded whole once** (a 4 MB snapshot of the shadow, queued first with
  `add(..., first)`); its bytes are not in the atlas KB counter.
- **Reset happens in the frame that needs it.** Quads already in the list keep the old atlas; the old
  texture is released only after the renderer has taken a newer list (`ListExchange` now keeps a
  serial per list and `taken()`). Releasing it straight to the pool could free it before the renderer
  took the list that still used it. The new atlas gets the frame's glyphs again; anything that still
  does not fit is drawn into a layer and counted (`glyphs in layers` in the `rsx ui:` line).
- `data/gpu_layers_only` (PS3 and desktop) logs `video: text drawn into layers` and keeps the old path.
- Tests: `tests/test_ui_atlas.cpp` (packing and padding, filling up and reset with the white block,
  aligned dirty rectangles one per shelf, patch offsets and order outside the budget) and in
  `tests/test_gpu.cpp` text in four faces, several sizes, colours and alphas composited through the
  atlas vs `SoftwareSink` (≤ 3/255), the same with `gpu_layers_only`, four ticker frames that rasterise
  no layer, and a reset in mid-frame (one reset, fallbacks counted, picture ≤ 3/255, old atlas freed
  only after a newer list was taken).

#### Results against "Done when"

- **Text-only layers:** none rasterised in any run (no `glyph` kind in the costliest-layers lines).
  Layers rasterised per 10 s: desktop 147 → 48 (720p) and 134 → 33 (1080p); RPCS3 60 → 21 and 55 → 16.
  **Met** (−64 % to −75 %).
- **Atlas uploads under 64 KB per 10 s after the first screenful: met only once screens repeat.** In
  the scenario every 10 s window opens a screen with text sizes not seen before (details, Downloads),
  so windows after the first cost 0 to 115 KB (RPCS3 720p, average 45) and up to 230 KB (1080p,
  average 88); windows that revisit screens cost 5 to 7 KB. It is small next to the layer staging it
  replaces (RPCS3 720p 1,944 → 923 KB per window). No resets with the synthetic lists.
- **Pictures:** in RPCS3 720p the atlas path and `gpu_layers_only` differ by more than 3/255 only in
  the clock (the minute changed between runs); both differ from `renderer_cpu` by the same amount as
  before step 1. On the desktop the golden and composite tests pass. **Met.**

### Step 2: shapes from atlas sprites (M)

**Status: done 2026-12-06** on the desktop and in RPCS3 (720p and 1080p, `rsx_check` on, 0 errors); the
console waits for the PS3. What was built, where it differs from the plan below, and the hand-over
for step 3: see the end of this step.

The rasteriser draws every rounded shape from one coverage function, mirrored to the four corners
(`corner_coverage` in [raster.cpp](../../../source/gfx/raster.cpp): `fill_rounded_raw`,
`stroke_rounded`, `fill_circle`, `stroke_circle`). So a cached quarter sprite, mirrored by its
texture coordinates, gives exactly the pixels the CPU would.

| Canvas op | GPU form | Atlas sprite (key) |
|---|---|---|
| `fill` (any size) | one quad on the white texel | none |
| `fill_vgradient` | one quad on the white texel, top and bottom vertex colours | none |
| `fill_rounded` r | 4 corner quads (UVs mirrored) + up to 3 white quads (top band, middle, bottom band) | corner(r): r × r |
| `stroke_rounded` r, t | 4 corner quads + 4 side quads (the split in [canvas.cpp:151](../../../source/gfx/canvas.cpp), for every size) | ring corner(r, t): r × r |
| `fill_circle` r | one quad | disc(r): (2r+1)² |
| `stroke_circle` r, t | one quad | ring(r, t): (2r+1)² |
| `line` | layer, as today: lines have round, anti-aliased ends, and all 19 call sites draw small static icons (download, check, warning arrows), which the layer cache already keeps | none |
| `fill_rounded_except` | unchanged: it is `fill_rounded` under clips | as above |

- **Sprites are made by the existing rasteriser.** Draw the shape at the origin into a small
  buffer with `SoftwareBackend` and keep the top-left quarter, or the whole disc. Same edges, by
  construction. Use the over-black and over-white method of `emit_layer` to get premultiplied
  alpha.
- **Size caps:** radius ≤ 128 px for corners, ≤ 64 px for discs and rings. Larger shapes fall back
  to a layer.
- **Program unification:** with fills and gradients on the white texel, `solid.fcg` is left for
  `Clear` only. A screen of cards, frames, text and spinners is then one batch per clip.
- **Blending** stays `ONE, ONE_MINUS_SRC_ALPHA`. An optional later tweak: opaque full-screen
  quads with blending off (§8 rule 15).

What this removes:
- **Focus zoom:** the frame, glow and card grow and the cover texture is scaled by the RSX. No
  layer changes during the 180 ms zoom.
- **Spinner** ([widgets.cpp:363](../../../source/ui/widgets.cpp)): 10 disc quads with new positions
  each frame.
- **Big rounded strokes** (`769x489 rstroke`, the costliest miss in the baseline): 8 quads.

#### Tests

- Every op in the table composites like the rasteriser, at a range of sizes, radii (0, 1, r = w/2,
  odd and even sizes) and thicknesses: at most 3/255.
- A focus zoom sequence (`grown(rect, z)` for z from 0 to 1) rasterises no layer.
- Square corners (`set_square_corners`, Arcade) give plain white quads.

#### Done when

- On the scenario, layers rasterised during navigation are near zero (only rounded covers and
  line icons remain, and the icons hit the cache).
- Batches per list drop from about 90 to under 20 on the store grid.
- The UI thread's `draw` stage is measured against step 0 on all three tiers.

#### What was built

- **Every atlas quad is one program.** `DrawList::add` gives any quad with a texture other than `Clear`
  `Program::Textured`, so fills, gradients, glyphs and shape sprites on the atlas share a batch;
  the renderers already chose `textured.fcg` for any batch with a texture, so neither renderer
  changed. `solid.fcg` is left for `Clear`, and for fills only when the atlas texture cannot be made
  (staging full). No shader, surface or command type was added (D15).
- **`GpuLink::layers`** sends every op it can to `atlas_pieces` (new), which returns the quads for it,
  then closes the current group and adds them (`add_direct`). Draw order is unchanged. What is left
  for layers: `Line`, `ImageRounded`, glyphs without a key, and shapes past the caps.
  - `fill`: one quad on the white texel (texel 2,2 of the 4 × 4 block).
  - `fill_vgradient`: one quad with top and bottom vertex colours, **extrapolated half a row outward**
    so that the colour at each pixel centre is the rasteriser's `mix(top, bottom, i * 255 / (h - 1))`
    (the plain corner colours were up to 28/255 off on short gradients). When the extrapolation would
    clamp by more than 2, or when both colour and alpha change (straight-alpha interpolation is not
    linear in premultiplied colour; no screen draws such a gradient), it is one quad per row.
  - `fill_rounded` r: 4 corner quads + top band, middle, bottom band (up to 7 quads).
  - `stroke_rounded` r, t: the rasteriser's 4 side rectangles (same rectangles, so overlaps blend the
    same) + 4 ring-corner quads. **The split moved into `GpuLink`** for every size; `canvas.cpp`'s
    big-ring split now runs only under `gpu_layers_only`, to keep that path as it was.
  - `fill_circle` / `stroke_circle`: one quad of the disc or ring sprite. Radius 0 draws nothing, as
    on the CPU.
- **Sprites** (`atlas_shape`): the shape is drawn in white at the origin by `SoftwareBackend` over
  black and over white; the coverage (255 − difference, exact for white) goes into the atlas through
  `add_mask` as `(a, a, a, a)`, tinted by the vertex colour like a glyph. Corner sprites are the
  top-left r × r quarter; the other corners mirror it by swapping `u0/u1` or `v0/v1`. Keys:
  bit 63 set, kind in bits 56–62 (corner, ring corner, disc, ring), radius in 16–31, thickness in
  0–15; glyph keys never set bit 63. A ring corner with t ≥ r is the plain corner sprite; a ring's
  thickness is keyed up to r + 1. Caps: corners r ≤ 128 (`kMaxCornerRadius`), discs and rings
  r ≤ 64 (`kMaxDiscRadius`); larger shapes fall back to a layer. The scenario made 26 to 29 sprites a
  run.
- **Clip-free direct quads (not in the plan, and the biggest batch win).** A direct quad that lies
  inside its clip draws the same pixels under any clip that contains it, so `add_direct` gives it
  the previous batch's clip (or the frame). A quad that straddles its clip is cropped to it, with its
  texture coordinates moved by the same whole pixels (mirroring aware); every atlas piece is drawn
  1:1, so this is exact. Only gradients keep their clip. Without it, the store grid stayed at 59
  batches (each tile label and each `fill_rounded_except` piece has its own clip); with it, 7.
- Counters: `GpuLink::Stats::shapes` (shape ops drawn from sprites) and `shape_sprites` (new sprites),
  logged as `; S shapes from P new sprites` at the end of the `rsx ui:` and `sdl gpu ui:` lines and
  printed by `rsx-numbers.py` (`shapes`). The `plain fills` counter now counts every fill and
  gradient drawn as one quad (atlas or solid), so it is in the thousands per 10 s.
- `data/gpu_layers_only` still gives the all-layers path (no atlas texture, no direct quads, the old
  solid fills and big-ring split).
- Tests (`tests/test_gpu.cpp`): the fake RSX composites any textured quad (vertex-colour
  interpolation, mirrored texture coordinates). New: `gpu_shapes_composite_like_the_rasteriser` (every
  op of the table, 229 shapes × 3 positions (inside, straddling the clip's top-left and bottom-right) ×
  2 colours, 1,374 cases: sizes 1 to 120, odd and even, radii 0, 1, 2, 5, 12 and w/2, thicknesses 1 to 40; at most
  3/255, no layer, one batch, two with a straddling gradient), `gpu_shapes_beyond_the_caps_fall_back_to_layers`,
  `gpu_focus_zoom_rasterises_no_layer` (11 frames of `grown(rect, z)` with glow rings, frame,
  `fill_rounded_except`, badge, progress, 10 dots and text: no layer, no new sprite after the first
  frame, one batch per list), `gpu_square_corners_are_plain_white_quads`,
  `gpu_layers_only_draws_shapes_into_layers`. Updated expectations in the older scene tests (fewer
  layers, recolouring now misses nothing, big rings are 17 direct quads).

#### Results against "Done when"

- **Layers rasterised during navigation: near zero. Met.** Per 10 s window: desktop 48 → 3 (720p) and
  33 → 2 (1080p); RPCS3 21 → 1 (max 4) and 16 → 1 (max 3). What is left is line icons (`39x42 line`
  and similar in the costliest-layers lines), which then hit the cache. Layers hashed per window fell
  from about 9,800 to 690. The `layers` part of the draw stage peaks at 1.3 to 1.6 ms (was 3.9 and
  28.0 ms in step 1).
- **Batches per list on the store grid under 20: met.** 7 on the store grid, 6 to 10 on every list of
  every run (step 1: 33 to 135, average 112 in RPCS3). Quads per list 389 to 617, nearly all direct.
- **Draw stage measured on all three tiers: two of three.** Desktop 0.4 / 1.1 (720p), 0.4 / 1.8
  (1080p); RPCS3 1.4 / 38.5 and 2.1 / 39.9. The RPCS3 peaks are `covers ahead` (cover preloading,
  33 ms in the first window), not drawing. The console row waits for the PS3.
- **Flips:** RPCS3 720p 300 (299 to 301), at the 30 fps cap. 1080p 260 (243 to 281), against 251 and
  248 before: with 8 batches instead of 112, RPCS3 in Docker is no longer bound by draw calls at
  1080p. The remaining cost is most likely llvmpipe filling 2.25 times the pixels (Docker, not RPCS3;
  logged under "Not RPCS3 issues" in [05-rpcs3-issues.md](05-rpcs3-issues.md)). The target "back
  toward ~299" at 1080p is **not met in Docker**; the console decides.
- **Pictures.** Desktop 720p store grid against step 1: equal except the clock and the four corners
  of the focus glow, which are 3 to 4/255 brighter. RPCS3 720p (Arcade theme in the container):
  against `gpu_layers_only` the differences (clock, the details ticker, the animated cover in the
  side panel) are the same as between two runs of the same build; against `renderer_cpu` both GPU
  paths differ by about the same amount (76,000 to 85,000 pixels over 3/255, as before step 1).
  Screenshots: `~/.playwright-mcp/output/rsx-compare-2026-12-06/step2/`.
- **Why the glow is brighter, and the one test tolerance above 3/255.** The rasteriser blends with
  `>> 8` instead of `/ 255` and truncates, so each blended op loses up to 1/255. Before this step
  the 7 overlapping translucent glow rings were rasterised together into one layer and lost that
  together; now each is blended by the GPU, which rounds correctly. A single op over a background is
  within 3/255 in every case tested; a stack of many translucent ops can be up to 5/255 brighter
  than the CPU (never more than 3 darker). `gpu_layers_are_cached_by_content` (a glyph over a ring
  edge over a gradient) is checked at 4/255 and the focus-zoom scene at 5/255 brighter, 3 darker.
- **`rsx_check`:** 0 errors, 0 warnings in both runs (94 s and about 95 s, past a command-buffer
  wrap). `tools/smoke.sh --ps3` passes (S13: 291 flips per 10 s).

#### Hand-over for step 3

- A frame of motion now costs the UI thread only recording: store-grid frames are 0.4 ms of `draw` on
  the Mac and 0.3 to 0.6 ms in RPCS3 once covers are loaded; layers are hashed about 70 times a frame
  (line icons and rounded covers) and almost never rasterised. Step 3's guard (`draw` under 8 ms) has
  to be read from the console's numbers, with the `covers ahead` peaks (up to 33 ms in RPCS3) looked
  at separately: they come from cover preloading, not drawing, and may need their own budget before
  60 fps pacing is turned on.
- Lists are 6 to 10 batches and 400 to 600 quads (about 12 KB of vertices); 60 fps doubles list
  building and uploads but not textures. Atlas uploads stay 0 to 280 KB per 10 s after the first
  window (new text sizes on first visits).
- The focus zoom and spinners now change only vertex data, so they are the cheapest animations to pace
  at 60 Hz first. Tickers too (step 1).
- Open: 1080p flips in Docker (260) are fill-bound in llvmpipe; measure flips and the 99th percentile
  frame time on the console before judging 60 fps at 1080p. Rounded covers (`ImageRounded`) stay
  layers until step 4.

### Step 3: 60 fps while animating (S)

**Status: done 2026-12-06** on the desktop and in RPCS3 (720p and 1080p, `rsx_check` on, 0 errors); the
R1 target needs the console. What was built, the results and the hand-over for step 4: see the end of
this step.

After steps 1 and 2, a frame of motion should cost the PPU only recording.

- `present()` and `submit()` pace to 33 ms ([platform_ps3.cpp](../../../source/platform/platform_ps3.cpp)).
  While the screen animates (`Screen::animating()`, `tickers_animating()`), pace to one vblank
  (16.7 ms at 60 Hz). Keep 33 ms otherwise, to save PPU for downloads and installs.
- Guard: only when step 0's numbers show the `draw` stage under 8 ms on the console. Else keep 30
  and log why.
- The display thread already flips every vblank. Nothing changes on the RSX side.

**Done when:** a focus zoom and a ticker run at 60 fps on the console (≥ 58 fps average, 99th
percentile frame ≤ 20 ms: design R1), and download speed during animation is unchanged.

#### What was built

- **Cover preloading first: the peaks were string building, not decoding.** A probe in RPCS3 split the
  `covers ahead` section: `store::cover_source` (the image key of a title, built from its ID, region,
  name, content ID and URL) cost 9 to 16 ms **every frame** on the store grid, for the 80 covers the
  preload budget visits, and up to 19 ms in one frame; the `image_prefetch` calls themselves took
  0.1 ms (decoding and scaling were already on workers, the image cache's own counter never passed
  1 ms). The store screen now keeps those keys per title (`cover_of`, an `unordered_map` from the
  title to its key, dropped when the catalog is replaced or past 2,048 keys; catalogs are replaced
  whole, never edited after they are published). Every `cover_source` call of the store screen goes
  through it. What players see is unchanged (the same keys, the same preload order and budget).
- **`ui::FramePacer`** (`source/ui/frame_pacer.{h,cpp}`, portable, `tests/test_frame_pacer.cpp`) decides
  the interval between frames on the GPU paths (the software path keeps its old rules):
  - **while something moves**, one vblank, opened 1 ms early so that the real vblank wait sets the
    exact time (on the PS3 `submit()` waiting for the display thread to take the list, on the desktop
    the presenter's vblank): 15 ms at 60 Hz, 19 ms at 50 Hz. "Moving" is the screen's new
    `Screen::moving()` (the store grid's scroll glide, focus zoom and covers passing), a running
    ticker (`tickers_animating()`) and the backdrop's 300 ms cross-fade (`note_motion()`).
  - **otherwise 33 ms**: download progress, the Downloads screen, details loading, clocks and the
    spinner. The spinner steps every 120 ms, so 60 fps would add nothing to it; it is left out of
    "moving" on purpose. Button presses on a still screen draw after one vblank at most.
  - **the guard**: the draw stage of every frame drawn while moving goes into a ring of the last
    60. When 3 of them took over 8 ms, moving screens fall back to 33 ms
    (`video: 30 fps while moving: drawing took over 8 ms in 3 of the last 60 frames (longest
    10.6 ms)`); after 60 moving frames in a row under 8 ms it returns
    (`video: 60 fps while moving again: ...`). Still frames (start-up, a screen's first draw) do not
    count: they are not animation and tripped the guard at start-up in the first run.
  - **every 10 s** a `pacing:` line: mode, vblank, seconds moving, frames and frames a second while
    moving, frame interval average, 99th percentile and longest, frames that took more than
    1.25 vblanks (over 20 ms at 60 Hz), still frames, draw max and fallbacks.
- **PS3** (`platform_ps3.cpp`, `rsxutil.cpp`): the vblank comes from the video mode's refresh rate
  (`ps3video::vblank_ms`: 16 for 60 and 59.94 Hz, 20 for 50 Hz; logged in the `video:` line);
  `animation_interval_ms()` returns it on the RSX path (250 on the CPU path, unchanged). `submit()`
  waits for the display thread to take the published list for up to two vblanks + 2 ms (was 20 ms),
  so a frame the UI records is a frame that is shown, also when the display flips slower than the
  vblank (RPCS3 at its 30 fps limit). The wait is bounded and only the UI thread waits; the display
  thread still flips every vblank and never waits on the UI (§8 rules 1 and 3). The CPU path's
  `present()` keeps its 33 ms.
- **Desktop** (`display_sdl.cpp`): with `PKGM_RENDERER=gpu` and `PKGM_CONSOLE_LIMITS=1` the presenter
  reports a 16 ms vblank and waits for a virtual 60 Hz vblank (a fixed 16.67 ms grid) before it
  presents, as a console flip does: a late frame costs a whole vblank. The Mac's own display runs at
  120 Hz, which made the first runs read 63.7 fps. `PKGM_VBLANK_MS=33` emulates a 30 Hz vblank (used
  for the download comparison). The software SDL path keeps its fixed 33 ms.
- **Tools**: `rsx-numbers.py` prints `moving_fps` (frames a second while moving, weighted over the
  run, with the range of the windows), `interval` (average, the worst and median window's 99th
  percentile, longest, frames over one vblank), `pacing_mode`, `guard` (the logged fallbacks) and
  `download` (KB/s of the run's download attempts). `rsx-scenario.sh rpcs3 --fps 60` lifts the
  emulator's frame limit; `rsx-scenario.sh speed` runs the desktop twice with a 1 GB download from
  the local server at about 50 MB/s while the store grid moves for 24 s, paced to 60 and to 30, and
  prints both speeds.

#### Results against "Done when"

RPCS3 runs used the frame-timing set-up of `tools/rpcs3-docker/README.md` (`RPCS3_CPUS=8
RPCS3_LP_THREADS=6`, `--fps 60`); the earlier steps' rows used the 30 fps limit, so their flips are
capped at 300.

- **Cover-preloading peaks: removed.** `covers ahead` per frame: RPCS3 720p 2.4 / 33.3 ms (step 2) →
  0.1 / 0.9 ms; 1080p 3.1 / 20.7 → 0.1 / 0.6 ms in all windows but one (21.3 ms once, see the
  hand-over). The draw stage max on the store grid: RPCS3 720p 38.5 → 9.4 ms, 1080p 39.9 → 33.3 ms
  (that one frame; the next largest is 18.8).
- **60 fps while moving: met on the desktop and in RPCS3 720p; 1080p in RPCS3 is bound by the
  emulated display.**
  - Desktop 720p: 59.7 fps (windows 59.6 to 60.0), p99 18.9 to 19.2 ms, 3 of 740 frames over a vblank.
    1080p: 60.0 fps, p99 17.9 ms, 3 of 849. Draw max 1.3 and 1.6 ms. No fallback.
  - RPCS3 720p: 60.0 fps (59.9 to 60.1), p99 per window 19.5 to 21.5 ms (3 of 5 windows ≤ 20.2), 10 of
    298 frames over 20 ms; flips 600 per 10 s (600 to 601); no fallback; draw on moving frames
    ≤ 4.6 ms.
  - RPCS3 1080p: 53 fps while moving at 60 (52.5 to 53.1), p99 about 22 ms, because the display thread
    itself flips only 546 times per 10 s (521 to 583): llvmpipe fills 2.25 times the pixels in
    Docker (the same cause as step 2's 260 at the 30 fps limit; "Not RPCS3 issues" in
    [05-rpcs3-issues.md](05-rpcs3-issues.md)). Drawing was ≤ 7 ms in those windows. One fallback
    (three draws of 8 to 9.6 ms while new rows of covers arrived) held 30 fps for 5.5 s and recovered
    by itself; that window reads 40 fps.
  - The R1 target (≥ 58 fps, p99 ≤ 20 ms) **is met on the desktop, nearly met in RPCS3 720p (p99
    up to 21.5 ms), and not met in RPCS3 1080p (display-bound)**. Emulator numbers say the UI thread
    keeps up (draw well under 8 ms on moving frames) and that nothing in the app holds the frame rate
    below the vblank at 720p; they cannot say whether the console's PPU draws under 8 ms (the Cell's
    PPU may be slower than RPCS3's recompiled code), nor what the console's RSX does at 1080p. The
    console decides.
- **Download speed during animation: unchanged.** Desktop, 1 GB at about 50 MB/s while the store grid
  moved for 24 s: 50,984 KB/s paced to 60, 50,870 KB/s paced to 30. In RPCS3 the scenario's download
  is throttled by the server (1,168 to 1,206 KB/s, the same as step 2's 1,208), so it shows only that
  nothing broke. On the console the question is PPU time, which these runs cannot show: moving frames
  cost 0.3 to 1.5 ms each, so 60 fps costs at most about 5 % of one PPU thread more than 30 while
  something moves, and nothing while the screen is still (Downloads and progress stay at 33 ms).
- **`rsx_check`:** 0 errors, 0 warnings in both runs (95 s, past a command-buffer wrap, at 60 flips a
  second). `tools/smoke.sh --ps3` passes, S01 to S13 (S13: 293 flips per 10 s at the 30 fps limit, against about 299).

#### Hand-over for step 4

- **Pacing is in place for any later step.** A step that makes drawing more expensive shows up in the
  `pacing:` lines and, past 8 ms on moving frames, in `video: 30 fps while moving` lines. Step 4's SDF
  program adds RSX work, not PPU work, so it should not move the guard; watch flips per 10 s at
  1080p on the console instead (the display thread must still flip every vblank).
- **What is left in the draw stage on moving frames (RPCS3):** `tiles` up to 8 ms on the first frame
  a row of tiles appears: text measuring of new labels (up to 4.4 ms at 720p, 7.7 at 1080p) and
  `full_status` for new titles (up to 4.7 / 8.2 ms for 10 tiles). They are first-sight costs and
  stayed under the guard's "3 in 60" at 720p; at 1080p they tripped it once. If the console shows
  them, cache the status per title like the cover keys.
- **One unexplained 21 ms frame** (RPCS3 1080p, 41 s): inside the image cache's new-entry bookkeeping
  (`image lookups` 23 ms in one frame), during a burst of worker HTTP 404s for the synthetic titles'
  covers. On the desktop the same code costs about 9 µs a pump and at most 1.2 ms per second, so the
  likely cause is contention with the workers (the loader mutex or the allocator) rather than work.
  Not proven; check on the console before changing threading.
- **Console checks for R1:** the focus zoom on the store grid and a details-screen ticker at 720p and
  1080p, with the `pacing:` lines (≥ 58 fps, p99 ≤ 20 ms), `display:` flips (600 per 10 s at 60 Hz),
  and a download running (KB/s against a 30 fps run: `PKGM_VBLANK_MS` is desktop-only; on the console
  compare against a build of step 2).
- `Screen::moving()` is the switch for 60 fps: a new animation (a screen transition, a sliding panel)
  must report it there or through `note_motion()`, or it runs at 30.

## 5. Part B: new RSX programs (optional, after part A)

Each step here re-opens D15. It needs the owner's go-ahead, `rsx_check` on, an RPCS3 run past a
command-buffer wrap (> 20 s, §8 rule 17), and a console run before it is turned on by default.

### Step 4: shape program, signed distance (M, high risk)

**Status: built 2026-12-06, off by default.** The flag file `data/gpu_shape_program` turns it on (PS3 only; the
desktop ignores it). Without the flag the app is the step 3 app: the same vertex program, 20-byte vertices, programs,
lists and pictures. Checked on the desktop and in RPCS3 (720p and 1080p, flag on and off, `rsx_check` on, 0 errors);
the console has not run it. What was built, where it differs from the plan below, the results, the console checklist
and the hand-over for step 5: see the end of this step.

- **New `shape.fcg`:** coverage = clamp(0.5 − d, 0, 1), where d is the signed distance to a
  rounded box. Plus `textured_rounded.fcg` = `tex2D * colour * coverage`.
- **Parameters travel in vertex attributes** (§8 rule 6, D4): a second attribute `TEXCOORD1` as
  `float4 (half width, half height, radius, thickness)`. Vertex stride 20 → 36 bytes, within the
  255-byte limit (§8 rule 26). `bind_vertices` binds one more array; the vertex buffer still fits
  (3 MB / 144 bytes per quad ≈ 21,800 quads).
- **What it buys:**
  - **rounded covers** (`ImageRounded`, today always a layer) become one quad;
  - edges stay exact at fractional sizes;
  - the corner sprites of step 2 are no longer needed.
- **What it costs:**
  - a program the console has never run;
  - pixels that differ slightly from the software path (tests move to a tolerance against an SDF
    reference);
  - the desktop path keeps step 2's sprites, since SDL has no custom shaders.

#### What was built

- **Three new programs**, compiled in Docker and committed with `SOURCES.sha256` (the Docker build recompiles them and
  matches the committed bytes; `solid.fpo`, `textured.fpo` and `ui.vpo` did not change):
  - `ui_shape.vcg`: `ui.vcg` plus `TEXCOORD1` passed through (inputs 0x309, outputs 0xC005). Flag-off frames keep
    loading `ui.vcg`.
  - `shape.fcg`: `colour * (saturate(0.5 - d) - saturate(0.5 - d - thickness))`, d the signed distance of the local
    position (`TEXCOORD0`, pixels from the box centre) to the rounded box (`TEXCOORD1` = half width, half height,
    radius, thickness). A fill sends thickness 65,536 (`GpuLink::kShapeSolid`), which leaves no hole and saves the
    branch: 16 instructions.
  - `textured_rounded.fcg`: `tex2D * colour * saturate(0.5 - d)`, the local position taken from the texture
    coordinates (`(uv * 2 - 1) * half size`; pictures always span 0..1): 16 instructions and one texture fetch.
  - **Full precision.** `cgcomp` compiles with `-fastprecision`, and the first `shape.fpo` did the distance in fp16
    (`H`) registers: at fp16 a length near 150 px is accurate to 0.125 px, up to about 32/255 on a large corner, on
    the console. `Makefile.ps3` now passes `-Wcg,-nofastprecision` for the shaders in `SHADER_FULL_PRECISION`
    (`shape`, `textured_rounded`): every register is fp32 (checked with `cgcomp -f -d`). RPCS3 may not show fp16
    quantisation at all ([RP-6](05-rpcs3-issues.md)).
- **Vertices** (`gfx::ShapeVertex`, 36 bytes: the 20-byte vertex + 4 floats) only with the flag on; `rsx_renderer`
  then binds `GCM_VERTEX_ATTRIB_TEX1` (array 9) at +20 and every batch of the frame runs under `ui_shape.vcg`
  (`solid` and `textured` ignore `TEXCOORD1`). 21,845 quads a list instead of 39,321; lists are 350 to 610 quads.
  Shutdown also disables array 9.
- **`GpuLink` with the flag** (`shape_piece`, `rounded_picture`):
  - `fill_circle` / `stroke_circle`: one shape quad, box `(2r+1)²`, radius and half size `r - 0.5` (the
    rasteriser's circle). No size cap.
  - `stroke_rounded` with `0 < t < r`: the rasteriser's 4 side rectangles and 4 corner squares, all 8 drawn by the
    shape program as crops of one box (`Quad::shape_box` keeps the local coordinates when a piece is cropped). Strokes
    with `t >= r` (overlapping sides, as on the CPU) stay step 2 sprites.
  - `fill_rounded` with `r > 0`: up to 128 × 128 px one shape quad; larger, the 3 interior rectangles are white atlas
    quads (cheap `textured.fcg`) and only the 4 corner squares run the shape program. Without the split, every
    tile's placeholder and every card ran 16 instructions a pixel: RPCS3 1080p fell to 418 flips per 10 s.
  - `ImageRounded` (rounded covers on the details screen and the Downloads rows): one quad with `textured_rounded`
    and the picture's texture, under its clip, never a layer. Opacity 255 (the rasteriser ignores it too).
  - Shape quads straddling their clip are cropped like step 2's atlas pieces (exact: the box keeps their local
    coordinates), so they share batches. Radius 0 and plain fills stay step 2 white quads; lines stay layers.
- **Batches: quads move back into the batch before the last** (`DrawList::set_reorder`, flag on only). Text and shapes
  are now two programs, so a row of tiles alternated: 27 to 45 batches a list (step 3: 7 to 10). When a quad would
  open a new batch but matches the batch before the last (program, texture, image, clip) and its rectangle overlaps
  no quad of the last batch, it is inserted at the end of that batch: quads that do not overlap commute under
  source-over, so the picture is the same. RPCS3 now 11 to 17 batches (avg 12), about 6,000 to 90,000 moves per 10 s
  (`quads moved into an earlier batch` in the log).
- **`rsx_check`, three new rules** (no new PSL1GHT helper was used: `ui_shape` and the new fragment programs go
  through the same `rsxLoadVertexProgram`, `rsxLoadFragmentProgramLocation` and `rsxBindVertexArrayAttrib`, whose
  methods were in the table; `ppu-objdump -d` of the toolchain's `librsx.a` confirms that
  `rsxLoadFragmentProgramLocation` writes FP_ADDRESS, one TEX_COORD_CONTROL(i) per texcoord bit and FP_CONTROL, two
  words each, header at +0):
  - `VTX-BOUNDS`: every vertex a draw reads, at the array stride, ends inside the 3 MB vertex buffer (per draw call).
  - `VTX-INPUT`: every attribute in `VP_ATTRIB_EN` has an enabled array (error); an enabled array the program does not
    read is a warning (stream).
  - `VP-OUTPUT`: every texture coordinate the fragment program declares (its TEX_COORD_CONTROL writes after
    FP_ADDRESS) is in `VP_RESULT_EN` (TEX0 is bit 14). Checked per program pair at start-up and per draw in the stream.
- **Logs:** with the flag, the renderer logs the programs (`shape 320 bytes`, `textured_rounded 320 bytes`), `shape
  program on ... vertices 36 bytes, 21845 quads a list`, and every 10 s `rsx ui: shape program
  (data/gpu_shape_program): N shape quads, P rounded pictures in 10 s; M quads moved into an earlier batch`
  (`rsx-numbers.py` prints it as `shape_program`).
- **Tools:** `rsx-scenario.sh --flag NAME` (install with a data flag) and `--covers` (a JSON list whose titles have
  covers from the local server, `debugToolChain/rsx-scenario-covers.py`, so rounded covers are drawn).
- **Tests** (`tests/test_gpu.cpp`, `tests/test_rsx_check.cpp`, `tests/test_draw_list.cpp`); the fake RSX now runs
  both programs with a CPU copy of the shader formula:
  - `gpu_shape_program_reference_matches_the_rasteriser`: the reference coverage against the rasteriser's own
    coverage (white over black), 136 shapes from the step 2 set plus radii 65 to 200: at most 2/255. The rasteriser
    truncates `(0.5 - d) * 255` once (rings: twice, outer minus inner), so 2 is the bound.
  - `gpu_shape_program_composites_like_the_rasteriser`: the 1,374 step 2 cases with the flag: ≤ 3/255, no layer, no
    sprite, at most 2 batches.
  - `gpu_shape_program_draws_shapes_past_the_sprite_caps`, `..._draws_rounded_covers_as_one_quad` (opaque, translucent,
    clipped, radius past half the size, 5 × 5, off screen: 5 quads, no layer), `..._keeps_the_draw_order` (the scene of
    `gpu_layers_composite_like_the_rasteriser` with translucent shapes and rounded covers stacked: flag on against flag
    off within 2/255 brighter, 1 darker), `..._focus_zoom_rasterises_no_layer` (no layer, no sprite, ≤ 4 batches),
    `gpu_shape_vertices_carry_the_shape`, `draw_list_reorder_merges_only_quads_that_overlap_nothing_between`,
    `rsx_check_draw_bounds`, `rsx_check_program_link`, `rsx_check_stream_program_link`.
  - **Tolerance:** against the CPU, a single translucent shape is up to 4/255 brighter on edge pixels (1 darker). The
    shader's coverage is exact; the rasteriser truncates the coverage, then the alpha, then blends with `>> 8`, and
    step 2's sprites copied those truncations. Flag on against flag off stays within 2/255.

#### Results

RPCS3 in Docker, `RPCS3_CPUS=8 RPCS3_LP_THREADS=6 --fps 60`, debug build with `rsx_check`, 2026-12-06 (logs and shots
under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step4-*`):

- **`rsx_check`: 0 errors, 0 warnings** in all 10 RSX runs of about 95 s (flag on and off, 720p and 1080p, with and
  without covers), past many command-buffer wraps. No graphics exception, no stall. `tools/smoke.sh --ps3` passes
  S01 to S13 (S13: 299 flips per 10 s).
- **Flag off is unchanged.** Screenshots against step 3's run: 6 of 8 identical (worst 0/255); the other two differ only
  in the clock, the download indicator and the "seconds left" text. Same layers (1 a window), batches (6 to 10), atlas
  and staging as step 3; desktop 720p as step 3 (0.3 / 1.2 ms draw, 8 batches, 60.0 fps while moving).
- **Flag on draws the same pictures.** Against flag off: every screenshot within 1 to 3/255 outside the clock and
  countdown, on the store grid, details, Downloads and back (rounded covers: 0 pixels over 3/255 in the cover). Against
  `renderer_cpu`: both paths differ from the CPU by the same amount (details cover: 30 pixels, worst 5). 503 rounded
  covers drawn by `textured_rounded` in the covers run, none rasterised; 1 sprite made in a run (step 3: 29).
- **Numbers, flag on against flag off on the same day** (the Mac's load moves 1080p by ±10 %, so compare within a row
  pair, not with step 3's day): 720p 600 vs 599 flips per 10 s, 60.0 vs 59.6 fps while moving, p99 22.3 vs 35.9 ms
  (one doubled frame in the flag-off run); 1080p 531 vs 535 flips, 44.5 vs 45.6 fps while moving, both with one guard
  fallback from first-sight tiles (as in step 3). Batches 11 to 17 vs 7 to 10. The `layers` part of the draw stage
  (now also the reordering) 0.4 / 2.1 ms vs 0.1 / 1.5 at 720p, 0.5 / 2.7 vs 0.2 / 2.1 at 1080p.
- **What the variants cost** (RPCS3 1080p, flag on, flips per 10 s / fps while moving): every stroke one quad over its
  whole rectangle and every fill one quad, fp16 program: 418 / 36.7; strokes as 8 pieces, fp32 16-instruction program:
  434 / 44.4; large fills' interiors on the atlas: 468 / 40.2 (one fallback); plus reordering: 531 / 44.5. In RPCS3 the
  fill cost of the shader and the draw calls both count (llvmpipe, §8 rule 41); on the console neither should, but the
  console decides.

#### Console checklist (before `gpu_shape_program` may be on by default)

RPCS3 is lenient (RP-1: RSX faults never reach the app; RP-2: invalid commands are executed): a clean run there does
not prove the console safe. On the console, with a debug build (`rsx_check` on) and `data/gpu_shape_program`:

1. **It starts and keeps flipping:** the log has `shape program on`, the three programs with their sizes, and no
   `rsx: GRAPHICS EXCEPTION`, `STALLED` or `rsx check` error line; `display:` flips stay at 600 per 10 s (60 Hz) at
   720p and 1080p for at least 2 minutes (many command-buffer wraps), on the store grid, details, Downloads and
   Settings. Then quit through the menu: `the RSX finished its last frame`.
2. **Pictures, against the same screens without the flag** (`ftp` the screenshots or photograph them): rounded
   tile placeholders, cards, buttons, the focus frame and its 7 glow rings during the zoom, the spinner and progress
   bars, badges (circles and rings), the rounded covers on the details screen and the Downloads rows. Look for: no
   black, white or missing interiors (`length(0)` is `rcp(rsq(0))` = `rcp(inf)`, which must give 0), no hard or
   stair-stepped corners (fp16 would show steps on large radii; the programs must be fp32), no seams between a
   stroke's 8 pieces or between a fill's interior and its corners, no edge 1 px off.
3. **Clipped shapes:** scroll the store grid and the details page so that rounded tiles, rings and covers are cut by
   the list's clip at the top and bottom; the cut must be straight and the rest unchanged.
4. **Square corners (Arcade theme):** everything square, no shape-program quads (the log's shape quads per 10 s fall
   to circles and rings only).
5. **Cost:** `pacing:` lines while moving at 720p and 1080p (≥ 58 fps, p99 ≤ 20 ms) and the `rsx:` line's PPU per
   frame and draws per list, with and without the flag. If 1080p flips fall below 600 with the flag and not without,
   the fill cost of the program matters on the console: raise `kShapeInteriorPixels`' effect by splitting smaller
   fills too.
6. **`renderer_cpu` and `gpu_layers_only` still win over the flag** (no shape program with either).

Only after 1 to 6 pass: delete the flag check (on by default), keep `gpu_layers_only` as the rollback, and remove
the step 2 corner, ring-corner, disc and ring sprites (`atlas_shape`) in a later step.

#### Hand-over for step 5

- **The second vertex layout exists.** A step that needs per-quad parameters (the backdrop's blur radius, a mode)
  can use `ShapeVertex` and `ui_shape.vcg` as they are; a new fragment program only needs `TEXCOORD1` and a place in
  `fragment_for`. Keep new precision-sensitive programs in `SHADER_FULL_PRECISION` and look at their `cgcomp -d`
  dump.
- **Two layouts mean two paths to test.** Until the flag goes, every RSX change must run with and without
  `gpu_shape_program` (`rsx-scenario.sh rpcs3 --flag gpu_shape_program`).
- **Batch reordering is general** (`DrawList::set_reorder`), only on with the flag so that flag-off lists stay as in
  step 3. It would bring flag-off lists below 7 batches too; turn it on for every GPU list when the flag goes.
- **Step 6 (Arcade sampler):** square corners already give no shape quads; with the flag, rounded covers in Arcade
  are plain pictures (radius 0), so a `NEAREST` sampler mode applies to `textured.fcg` only.
- **Not done:** the step 2 sprites stay for strokes with `t >= r` and for the desktop (SDL has no shaders). Shadows
  (soft edges) were not added; `shape.fcg` could take them as a fifth parameter later.

### Step 5: backdrop on the RSX (M, small win)

**Status: option a built 2026-12-06 (no new program, no new RSX command, no flag); option b not built (design
note below).** Checked on the desktop and in RPCS3 (720p and 1080p, `gpu_shape_program` on and off, `rsx_check`
on, 0 errors); the console has not run it. The decision, what was built, the results and the hand-over for step 6:
see below.

The plan as written before step 5:

- **Today the backdrop is cheap already:**
  - the blur is baked on a worker from a 32 × 18 picture, at half size;
  - on the GPU path the RSX scales it to full size (`backdrop::finished`,
    [backdrop.cpp:84](../../../source/ui/screens/backdrop.cpp));
  - the 300 ms cross-fade is two textured quads.
- **Option a (no program):** upload the small picture and let the blit engine's linear scaling
  (`rsxSetTransferScaleSurface`, already used by `copy_frame_to`) do the upscale in steps. This only
  makes sense if step 0 shows the worker bake hurting downloads.
- **Option b (program):** render-to-texture plus a two-pass blur shader, to animate the backdrop.
  This needs a second surface setup, the riskiest change in this plan. Only with a concrete visual
  goal.

#### Measuring first (step 4's code)

The step 0 scenario never baked a backdrop: the store grid's art backdrop exists only in the Modern and Ember
themes (`Style::grid_backdrop`), and the synthetic titles had no covers. `rsx-scenario.sh --covers --blur` (Modern
theme, a cover per title) makes every focus move bake one; the log line `backdrop: 10 made on a worker, avg/max ...,
WxH (K KB each)` and `rsx-numbers.py`'s `backdrop_bake`, `backdrop_draw` (the store grid's `backdrop` part of the draw
stage) and `backdrop_sync` give the numbers.

| Tier | Bakes in the run | Worker time per bake avg / max | Picture | Staging per 10 s (without `--blur`) | `backdrop` part of the draw stage, max | Moving fps, fallbacks |
|---|---|---|---|---|---|---|
| Desktop 720p | 50 | 4.4 / 5.6 ms | 640 × 360, 900 KB | 27,124 KB (2,373) | 0.5 ms | 60.0, 0 |
| Desktop 1080p | 50 | 8.4 / 9.8 ms | 960 × 540, 2,025 KB | 60,993 KB | 1.8 ms | 59.7, 0 |
| RPCS3 720p | 50 | 5.6 / 9.6 ms | 640 × 360, 900 KB | 7,231 KB avg, 28,800 KB in the busiest window (26,100 KB uploaded in 29 blits) | 1.1 ms | 57.6, 0 |
| RPCS3 1080p | 40 | 12.8 / 15.4 ms | 960 × 540, 2,025 KB | 14,586 KB avg | **40.0 ms** | **32.8, 1** (`drawing took over 8 ms in 3 of the last 60 frames (longest 41.3 ms)`) |

- **Downloads:** on the desktop (`speed --covers --blur`, 1 GB at about 50 MB/s while the grid moved for 24 s) 120
  bakes did not lower the speed: 50,707 KB/s at 60 fps and 49,989 at 30 with the bakes, 50,943 without. The Mac has
  cores to spare; the console's PPU has two threads, so the worker's 5 to 15 ms per move (more on the Cell) competes
  with the download and install threads there. Not measurable here.
- **The real cost is on the UI thread and the upload path:** every new picture is copied into staging on the UI
  thread (`GpuLink::texture_for`), 0.9 or 2 MB, and goes through the 4 MB-a-frame upload budget. At 1080p in RPCS3
  that copy (with the allocator) took 40 ms in one frame and tripped the 60 fps guard.

**Decision: build option a.** The guard trip, 7 to 61 MB a window through staging and a worker bake per move are a
real cost, and the picture can stay the same within rounding.

#### What was built

- **No full-size bake on the GPU paths** (`Backdrop::draw_on_gpu`, `source/ui/screens/backdrop.{h,cpp}`): when the
  art changes, the UI thread makes the backdrop texture straight from the small cover. `backdrop::tint` folds what
  `compose` did per screen row into the small picture's rows: the theme gradient darkened toward the bottom
  (`base_row`, the same integer formula) plus the cover weighted by the row's art weight (80 × (255 − dark) / 255).
  The result is an opaque 32 × 18 picture at 1080p (21 × 12 at 720p: the image cache asks for 32 × 18 logical pixels
  at the render scale), 2 KB, made in 0.02 to 0.06 ms in RPCS3. It is drawn full screen with `draw_image_in`: one
  `textured.fcg` quad, magnified by the RSX's linear filter (clamp to edge), the same program, sampler and blend as
  every picture since D15. No surface, program, transfer mode or command is new, so no flag file; it runs the same
  with either vertex layout of step 4 (`textured.fcg` ignores `TEXCOORD1`).
- **Why it matches the CPU bake:** `compose` samples the small picture bilinearly at texel centres
  (`(x + 0.5) × sw / w − 0.5`, clamped), the RSX's linear filter samples the same points, and filtering is linear,
  so baking the per-row terms in before filtering changes only where they are interpolated: the art weight and the
  gradient vary slowly (at most 1.8 levels per texel row), so the error stays under 1/255; the rest is 8-bit rounding.
  The first version kept the gradient as 4 solid strips and the tinted cover as an additive texture (alpha 0,
  premultiplied); it matched as well but drew the screen twice, and RPCS3 at 720p fell to 52 fps while moving
  (llvmpipe pays per pixel, UP-6). Folding the gradient into the texture keeps one full-screen quad, as step 4.
- **Cross-fade:** as before, 300 ms, the old picture at full opacity and the new one over it with rising opacity
  (`note_motion()` keeps 60 fps during it); from a plain background the plain gradient is drawn instead of the old
  picture. A new resolution or theme re-makes the texture without a fade.
- **Plain backdrops on the GPU paths** (Obsidian and most themes, Arcade, titles without art) are drawn directly
  each frame with `draw_background` (gradients, glow, Arcade grid lines: atlas quads since step 2) instead of a
  half-size picture baked on the UI thread (`backdrop_sync`, up to 4.1 ms at 1080p in RPCS3) and uploaded.
- **CPU path unchanged:** `renderer_cpu` and the software desktop keep the worker bake at full size, the panel and
  no fade.
- **Bug fixed on both paths: the "blurred" backdrop showed the tile's cover, stretched.** While the 32 × 18 copy of a
  cover is being made (and always while covers pass during a glide), `image_get` and `image_peek` return the nearest
  copy they have, the store tile's 203 × 203 (720p) or 304 × 304 (1080p) cover; the backdrop was baked from it,
  stretched to 16:9 and barely blurred, and never re-made when the small copy arrived. Visible behind the details
  screen and after moving on the grid (screenshots `step5-shots/old-gpu-720/03-details.png` against
  `new-gpu-720/03-details.png`). The backdrop now takes a cover only at the size it asked for (`small_cover`) and keeps
  the previous one until then, so it changes when a glide ends instead of once per tile passed.
- **Logs and tools:** the bake line is now `backdrop: 10 made on a worker|the UI thread, avg/max X/Y ms, WxH (K KB
  each)` (every 10, was 20 without the size); `rsx-numbers.py` prints `backdrop_bake`, `backdrop_draw`,
  `backdrop_sync`; `rsx-scenario.sh --blur` (Modern theme) on every tier, `speed --covers --blur`, and
  `SCENARIO_RENDERER=cpu` for the desktop scenario.
- **Tests** (`tests/test_gpu.cpp`; the fake RSX gained `linear_pictures`, bilinear sampling with clamp to edge):
  `backdrop_on_the_gpu_matches_the_worker_bake` (three themes at 1280 × 720, 1920 × 1080 and 720 × 480 against
  `compose` at full size: ≤ 3/255, no layer, one picture, 18 rows of staging; the same pixels with the shape program
  on) and `backdrop_on_the_gpu_cross_fades_like_two_bakes` (opacities 0, 40, 128, 200, 255 against the blend of two
  full-size bakes: ≤ 3/255 at the ends, ≤ 4 mid-fade from the two roundings of the opacity).

#### Results

RPCS3 in Docker, `RPCS3_CPUS=8 RPCS3_LP_THREADS=6 --fps 60 --covers --blur`, debug build with `rsx_check`, 2026-12-06
(logs and shots under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step5-*`; desktop shots of a fixed script
under `step5-shots/`):

- **`rsx_check`: 0 errors, 0 warnings** in all six RSX runs of about 95 s (flag on and off at 720p and 1080p, Obsidian
  without `--blur`, `renderer_cpu`), past command-buffer wraps; every run quit through the menu (`the RSX finished its
  last frame`). No graphics exception, no stall.
- **Cost, against step 4's code on the same scenario:** staging per window 7,231 → 198 KB (720p) and 14,586 → 329 KB
  (1080p); the `backdrop` part of the draw stage 1.1 → 0.1 ms (720p) and 40.0 → 0.2 ms (1080p) at most; no guard
  fallback at 1080p (was 1); moving 57.6 → 59.0 fps at 720p and 32.8 → 36.1 at 1080p (display-bound in Docker, as in
  steps 3 and 4); flips 596 → 599 and 464 → 504. On the desktop staging per window fell from 27,124 to 616 KB (720p)
  and from 60,993 to 1,316 KB (1080p); moving 59.5 and 59.1 fps, the tint 0.01 ms.
- **Pictures:** the GPU backdrop against `renderer_cpu`, in the backdrop-only part of the screen: desktop details and
  grid ≤ 3/255 at 720p and 1080p (≤ 4 in one grid shot, 66 pixels); RPCS3 first grid shot ≤ 2/255. Flag on against
  flag off in RPCS3: ≤ 2/255 in the grid, second details and back shots (the first details shot showed another
  title). Against step 4 where step 4 had the right
  cover: ≤ 3/255, 0 pixels over 3 (desktop 720p and 1080p). Where it had not (details, after moving) the pictures
  differ by up to 30/255: that is the bug fixed above. Later RPCS3 shots focus different titles from run to run (held
  keys), so only the first is compared.
- **Downloads:** desktop `speed --covers --blur` 43,627 KB/s at 60 fps and 43,939 at 30, against 43,905 and 44,300 with
  a plain backdrop in the same hour (the Mac was slower than in the morning's 50 MB/s runs).
- `tools/smoke.sh --ps3` passes S01 to S13 (S11 needs `--sdl`; S13 300 flips per 10 s). Host tests 194, 0 failed.

#### Console checks for step 5

With a debug build and the Modern theme, on the console:

1. Details screen and store grid with covers at 720p and 1080p: the backdrop is a soft blur with no visible steps or
   bands (the RSX magnifies a 21 × 12 or 32 × 18 texture 60 times: the filter's sub-texel precision is unknown, see
   RP-4) and no seam at the screen edges. Compare with `renderer_cpu` screenshots of the same title.
2. Hold a direction on the grid: the backdrop stays until the glide ends, then fades in 300 ms; `pacing:` lines keep
   60 fps while moving, no `30 fps while moving` line.
3. A download running while moving on the grid: KB/s against step 4's build (the worker bakes are gone).

#### Option b: render-to-texture blur (design note, not built)

For the owner to decide when there is a visual goal (an animated backdrop: a slow pan or zoom of the art, a blur
that changes with the focus, parallax). Today's static backdrop needs none of it.

- **Surfaces.** Two colour targets of a quarter of the display (320 × 180 at 720p, 480 × 270 at 1080p),
  `GCM_SURFACE_A8R8G8B8`, linear, in local memory, allocated once at start with `rsxMemalign(128, ...)`: 128-byte
  offsets satisfy both §8 rule 24 [SURF-ALIGN] (64) and rule 22 [TEX-LIN-ALIGN] (128), since each target is also
  sampled as a texture. Pitches 1,280 and 1,920 bytes are multiples of 64 [SURF-PITCH] [TEX-LIN-PITCH]. No depth
  test; if `rsxSetSurface` needs a depth target, a Z16 of the same size (pitch 640 or 960) [SURF-ZPITCH]. The
  targets are freed only at shutdown, after the last frame's label (D11).
- **Passes, only when the art changes or while it animates:** bind target A, viewport and scissor to its size, draw
  the cover (`textured.fcg`); bind target B and draw A through a new `blur.fcg` (horizontal, 9 taps as 5 bilinear
  fetches, the tap offsets per quad in `TEXCOORD1` of `ShapeVertex`, D4 and §8 rule 6); bind A and blur B
  vertically; bind the display buffer again (§8 rule 2), restore viewport and scissor, invalidate the texture cache
  (§8 rule 9), then draw A full screen as today's picture. `blur.fcg` is a weighted sum, so fp16 is enough; still
  read its `cgcomp -f -d` dump (UP-7).
- **`rsx_check` would need, before the first RPCS3 run:** the words of `rsxSetSurface` in the stream table (rule 31;
  it already checks the call's arguments: SURF-FMT, SURF-LOC, SURF-SIZE, SURF-ALIGN, SURF-PITCH, SURF-ZPITCH), and
  new stream rules: **SURF-RESTORE** (a frame ends with a display buffer bound and the full-screen viewport and
  scissor), **SURF-FEEDBACK** (no draw samples a texture whose memory overlaps the bound colour target),
  **TEX-AFTER-RENDER** (a texture-cache invalidate between the last draw into a target and the first fetch from it)
  and **SURF-CLIP** (viewport and scissor inside the bound target). The fake RSX in `tests/test_gpu.cpp` would need
  render targets to test the passes against a CPU blur.
- **Console checks it would need:** RPCS3 does not report RSX faults (RP-1) and runs invalid commands (RP-2), so a
  clean emulator run proves little. On the console: 2 minutes of an animated backdrop at 720p and 1080p with 600
  flips per 10 s, no `GRAPHICS EXCEPTION` or `STALLED` line, the PS button menu opening during the passes (§8 rule 1),
  the passes' RSX time from backend labels around them (§8 rule 17), and screenshots against a CPU blur of the same
  art.
- **Cost:** three passes of a quarter screen are about 0.2 M pixels at 720p, 0.4 M at 1080p, plus 5 fetches each in
  the blur passes: small for the RSX, but it is a second surface set-up and a new program, the riskiest change in this
  plan, for a picture players do not see today.

#### Hand-over for step 6

- **The backdrop is a magnified picture.** A `NEAREST` sampler for Arcade must not reach it: Arcade's backdrop is plain
  today (`arcade()` makes it plain), but if the sampler mode becomes a per-list flag, a non-Arcade screen drawn in
  the same list, or a later Arcade backdrop with art, would turn the 32 × 18 picture into blocks. Make the sampler a
  per-picture property (a bit on the quad, a batch break), or keep the backdrop LINEAR explicitly.
- **Pictures that are not 1:1 now exist on purpose** (the backdrop at 40 to 60 times); §8 rule 35's warning is about
  minifying, which nothing does here.
- **`--blur` and `--covers`** make the scenario exercise the art backdrop; keep them in the step 6 runs, with and
  without `gpu_shape_program`.

### Step 6: Arcade theme as a sampler mode (XS)

Arcade's square corners already come for free from step 2 (radius 0 gives plain white quads). What
is left is its pixel look when pictures are scaled: `GCM_TEXTURE_NEAREST` instead of linear
filtering in `bind_texture` while that theme is on, with a flag on the list. Smallest win; do it
only if Arcade covers look soft.

**Status: skipped 2026-12-06. Arcade covers do not look soft, so there is nothing for a NEAREST sampler to fix; it
would only make the GPU path differ from the CPU path.** No code for it; `bind_texture` keeps LINEAR for every
picture. Found on the way and fixed: the CPU path lost every third Arcade grid line at 720p (below).

#### What was looked at

Arcade with a cover per title (`SCENARIO_THEME=arcade debugToolChain/rsx-scenario.sh ... --covers`, a new override of the
scenario's theme), the GPU path against `renderer_cpu`, on the desktop at 720p and 1080p (the scenario plus a fixed
script that shoots the store list, the details screen and back, also in the first frame after each move, while a
cover may still be at another size) and in RPCS3 Docker at 720p and 1080p (`--fps 60`, `rsx_check` on, and once with
`gpu_shape_program`). Shots and logs: `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step6-*`.

- **Pictures in Arcade are drawn 1:1.** Every cover is asked for at the size it is drawn (the list's side panel, the
  details box, the Downloads rows), and the image log counts 95 to 100 % of draws "ready at their size" (desktop 100 %,
  RPCS3 97 % at 720p, 100 % at 1080p); the rest are a frame or two while a new size is made. At 1:1 NEAREST and LINEAR
  sample the same texel, so a sampler mode would change nothing there. Arcade's backdrop is plain (grid lines and
  gradients, atlas quads since step 2), so no magnified picture is drawn either.
- **The GPU covers are as sharp as the CPU's.** Mean horizontal gradient inside the cover (higher is sharper): desktop
  720p details 2.82 GPU against 2.57 CPU, list panel 4.31 against 4.30; 1080p 1.95 against 1.94 and 3.40 against 3.39;
  RPCS3 720p 2.58 against 2.57. Pixel diffs: in RPCS3 at 720p the GPU and CPU details shots differ only in the clock
  (74 pixels); on the desktop at 1080p only in the clock; at 720p the cover differs by single-pixel offsets of edges (the
  render scale 2/3 rounds the box and the picture separately), with no difference in softness (zoomed crops under
  `step6-shots/`).
- **What Arcade is meant to look like is the CPU path,** and the CPU path scales pictures bilinearly
  (`raster.cpp`, `resampled`). Where a picture is scaled by a pixel or two (the 2/3 rounding above, a cover at another
  size for a frame), NEAREST would double or drop a whole row or column, a visible seam that neither path has today.
- **With the shape program**, Arcade drew 806 shape quads per 10 s (spinner dots and status circles) and no rounded
  picture: square corners give radius 0, as step 4's console checklist expects.

#### Bug found and fixed: Arcade's grid lines on the CPU path at 720p

The CPU path baked plain backdrops at half size and doubled the pixels. At 720p the render scale is 2/3, so Arcade's
2-pixel grid lines (every 64 logical pixels) were 0.67 pixels wide in the half-size picture and every third one fell
between pixels and vanished; the others came out 2 pixels wide on even columns only. The GPU path draws the background
directly since step 5 and shows all of them (1 or 2 pixels wide, every 42.67 pixels); before step 5 the GPU path had
the same half-size bake and the same missing lines. `Backdrop::draw` now bakes plain backdrops at full size on the CPU
path (once per theme, resolution or panel change; the worker bake of art backdrops is unchanged). Desktop 720p, GPU
against CPU on the same title: pixels over 3/255 fell from 18,880 to 4,110 on the store list and from 53,610 to 11,816
on the details screen, none of them in the background any more; RPCS3 720p: 1,576 on the store list (the clock and the
header's fade). Host tests and the golden tests are unchanged (194, 0 failed).

#### Results

| Tier | Draw stage avg / max (ms) | Layers rasterised / 10 s | Batches per list | Flips / 10 s | `rsx_check` |
|---|---|---|---|---|---|
| RPCS3 720p, Arcade, `--covers` | 0.7 / 5.5 | 1 (max 4) | 9–11 (avg 11) | 574 (559–591) | 0 errors, 0 warnings, 95 s |
| RPCS3 1080p, Arcade, `--covers` | 0.7 / 4.2 | 1 (max 4) | 11 | 349 (327–386) | 0 errors, 0 warnings, 96 s |
| RPCS3 720p, Arcade, `--covers`, `gpu_shape_program` | 0.7 / 2.3 | 1 (max 4) | 12–14 (avg 13) | 568 (548–592) | 0 errors, 0 warnings, 96 s |
| RPCS3 720p / 1080p, Arcade, `renderer_cpu` | 7.3 / 19.0, 4.7 / 11.6 | – | – | 600 / 600 | not run on the CPU path |
| Desktop 720p / 1080p, Arcade, `--covers` | 0.2 / 1.4, 0.3 / 1.7 | 4, 3 | 11 | 323, 319 recorded; 59.0 and 58.1 fps while moving | – |

Every RSX run quit through the menu (`the RSX finished its last frame`), past command-buffer wraps, with no graphics
exception or stall. Arcade lists carry about 900 quads (the scanlines over the list and the grid), against 500 in the
other themes; RPCS3 1080p flips 349 in Arcade against about 500 in Modern on the same day: llvmpipe filling pixels in
Docker (UP-6), since the desktop draws the same lists at 58 to 59 fps while moving and the draw stage stays under 6 ms.
Worth a look on the console (§11, part B).

## 6. Code changes, by file

| File | Steps | Change |
|---|---|---|
| `source/gfx/ui_atlas.{h,cpp}` (new) | 1, 2 | Shelf packer, shadow copy, sprite map, white texel, dirty rectangles, reset. |
| `source/gfx/draw_list.{h,cpp}` | 1 | `Quad` texel coordinates; `quad_vertices` maps them. |
| `source/gfx/gpu.{h,cpp}` | 1, 2 | `TexturePool::update` and its queue; `GpuLink` owns the atlas; `layers` sends glyphs and shapes as direct quads; `atlas_serial` on the list; `gpu_layers_only` switch; new counters. |
| `source/gfx/canvas.cpp` | 2 | `stroke_rounded` split for every size on the GPU path (or moved into `GpuLink`). |
| `source/gfx/font.cpp` | 1 | Expose the glyph bitmap by key for the atlas (no change to measuring or layout). |
| `source/platform/rsx_renderer.cpp` | 1 | Apply atlas updates before drawing a list; counters in the 10 s line. |
| `source/platform/sdl/gpu_sdl.cpp` | 1 | `SDL_UpdateTexture` for updates. |
| `source/platform/platform_ps3.cpp`, `rsxutil.{h,cpp}` | 3 | Vblank from the video mode; `submit()` waits up to two vblanks for the display to take the list. |
| `source/ui/frame_pacer.{h,cpp}` (new), `app.{h,cpp}`, `screen.h`, `widgets.{h,cpp}`, `screens/store_grid.cpp`, `screens/backdrop.cpp` | 3 | Pacing, guard and `pacing:` report; `Screen::moving()`, `note_motion()`; cover keys kept per title. |
| `source/platform/sdl/display_sdl.cpp` | 3 | Virtual 60 Hz vblank under `PKGM_CONSOLE_LIMITS`; `PKGM_VBLANK_MS`. |
| `source/platform/shaders/*`, `Makefile.ps3` | 4, 5 | Step 4: `ui_shape.vcg`, `shape.fcg`, `textured_rounded.fcg` (fp32: `SHADER_FULL_PRECISION`). |
| `source/gfx/draw_list.{h,cpp}`, `gpu.{h,cpp}`, `source/platform/rsx_renderer.{h,cpp}`, `rsx_check.{h,cpp}`, `platform_ps3.cpp` | 4 | `ShapeVertex`, `Quad::shape`/`shape_box`, `Program::TexturedRounded`, batch reordering; `GpuLink::shape_piece`, `rounded_picture`; the flag file, second layout and programs; `VTX-BOUNDS`, `VTX-INPUT`, `VP-OUTPUT`. |
| `source/ui/screens/backdrop.{h,cpp}` | 5 | `draw_on_gpu`: `backdrop::tint` (32 × 18 texture with the gradient and art weight), drawn magnified; plain backdrops drawn directly; `small_cover` (only the asked size); the bake log line. |
| `debugToolChain/rsx-scenario.sh`, `debugToolChain/rsx-numbers.py` | 5 | `--blur`, `SCENARIO_RENDERER`, `speed --covers --blur`; `backdrop_bake`, `backdrop_draw`, `backdrop_sync`. |
| `source/ui/screens/backdrop.cpp`, `debugToolChain/rsx-scenario.sh` | 6 | Step 6 itself skipped. The CPU path bakes plain backdrops at full size (Arcade's grid lines at 720p); `SCENARIO_THEME`. |
| `tests/test_gpu.cpp`, `tests/test_ui_atlas.cpp` (new) | 1, 2 | As listed per step. |

The layer check (`tools/check-layers.sh`) stays green: `ui_atlas` lives in `gfx` and uses only
`core` and `gfx`.

## 7. Testing order (every step)

1. `make host tests && build/host/tests`, and the golden tests.
2. Desktop GPU path on the Mac with the step 0 scenario (`tools/mac-run.sh`).
3. PS3 build natively (`tools/build-ps3.sh pkg`), then RPCS3 in Docker (`tools/rpcs3-docker.sh`,
   then `down`), with a debug build that has `PKGM_RSX_CHECK` on. It must show 0 errors and run past
   a command-buffer wrap.
4. The console, when it is on (`debugToolChain/ps3-run.sh run`). Until then the step is reported as
   untested on hardware.
5. `tools/smoke.sh --ps3`; flips per 10 s compared with the ~299 baseline (S13).

**When RPCS3 and the console disagree,** or RPCS3 shows a problem the app does not cause, log it
in [05-rpcs3-issues.md](05-rpcs3-issues.md) with the search of rpcs3/rpcs3 issues and pull
requests. It is fixed or reported there, in the RPCS3 repository, as separate work, not worked
around here without an `RP-n` note.

## 8. Risks

| Risk | Mitigation |
|---|---|
| A glyph drawn before its atlas pixels arrive (garbage or a blank glyph for a frame) | `atlas_serial` per list; updates outside the upload budget; a test that publishes a list with new glyphs and checks the upload order. |
| Unaligned blit destination freezes the console | Dirty rectangles aligned to 16 pixels; `rsx_check` XFER rules on every update in debug builds. |
| Atlas thrash with many CJK names | Reset counter in the log; 2048² or a second page if needed. |
| Pictures differ from the software path | Composite-vs-rasteriser tests per op at 3/255; golden tests. |
| Draw order changes when a group is split by direct quads | Groups are closed before every direct quad, as today for solid fills; a test with interleaved text, fills and pictures. |
| More quads per list | 3 MB vertex buffer = 39,000 quads; a full screen of text is a few thousand. Logged when truncated. |
| Linear texture sampling cost at 1:1 is fine; minified it is slow (§8 rule 35) | Atlas sprites are always drawn 1:1. Only pictures are scaled, as today. |

## 9. Measurements

| Tier | Step | Draw stage avg / max (ms) | Layers rasterised / 10 s | Raster ms / 10 s | Batches per list | Flips / 10 s |
|---|---|---|---|---|---|---|
| RPCS3 Docker 720p | baseline (smoke, idle) | – | 0–1 | 0 | 89 | 268 |
| RPCS3 Docker 720p | baseline (smoke, moving) | – | 130 | 19.7 | 90 | 279 |
| Desktop SDL GPU (Mac, Metal) 720p | 0, scenario | 0.4 / 2.8 | 147 (max 264) | 7.8 (max 11.6) | 36–162 (avg 116) | 269 recorded (paced 33 ms) |
| Desktop SDL GPU (Mac, Metal) 1080p | 0, scenario | 0.4 / 2.1 | 134 (max 245) | 10.2 (max 18.2) | 40–172 (avg 124) | 273 recorded (paced 33 ms) |
| RPCS3 Docker 720p | 0, scenario | 1.3 / 35.8 | 60 (max 155) | 7.0 (max 12.3) | 40–160 (avg 133) | 300 (297–301) |
| RPCS3 Docker 1080p | 0, scenario | 1.8 / 52.3 | 55 (max 120) | 9.2 (max 19.7) | 44–172 (avg 144) | 248 (221–288) |
| Desktop SDL GPU (Mac, Metal) 720p | 1, scenario | 0.4 / 1.4 | 48 (max 97) | 0.8 (max 1.0) | 17–129 (avg 59) | 263 recorded (paced 33 ms) |
| Desktop SDL GPU (Mac, Metal) 1080p | 1, scenario | 0.4 / 1.7 | 33 (max 60) | 1.4 (max 2.8) | 30–126 (avg 64) | 272 recorded (paced 33 ms) |
| RPCS3 Docker 720p | 1, scenario | 2.3 / 36.5 | 21 (max 73) | 2.1 (max 5.9) | 33–135 (avg 112) | 298 (290–300) |
| RPCS3 Docker 1080p | 1, scenario | 1.4 / 50.5 | 16 (max 60) | 4.1 (max 12.7) | 33–135 (avg 112) | 251 (226–289) |
| Desktop SDL GPU (Mac, Metal) 720p | 2, scenario | 0.4 / 1.1 | 3 (max 4) | 0.1 (max 0.1) | 7–9 (avg 8) | 261 recorded (paced 33 ms) |
| Desktop SDL GPU (Mac, Metal) 1080p | 2, scenario | 0.4 / 1.8 | 2 (max 3) | 0.0 (max 0.0) | 7–9 (avg 8) | 262 recorded (paced 33 ms) |
| RPCS3 Docker 720p | 2, scenario | 1.4 / 38.5 | 1 (max 4) | 0.1 (max 0.2) | 6–10 (avg 7) | 300 (299–301) |
| RPCS3 Docker 1080p | 2, scenario | 2.1 / 39.9 | 1 (max 3) | 0.1 (max 0.3) | 7–10 (avg 8) | 260 (243–281) |
| Desktop SDL GPU (Mac, Metal) 720p | 3, scenario | 0.4 / 1.3 | 3 (max 4) | 0.1 (max 0.1) | 7–9 (avg 8) | 392 recorded (60 Hz moving, 33 ms still) |
| Desktop SDL GPU (Mac, Metal) 1080p | 3, scenario | 0.3 / 1.6 | 2 (max 3) | 0.0 (max 0.0) | 7–9 (avg 8) | 419 recorded (60 Hz moving, 33 ms still) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 3, scenario | 0.9 / 9.4 | 1 (max 4) | 0.1 (max 0.3) | 7–10 (avg 8) | 600 (600–601) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 3, scenario | 1.4 / 33.3 | 1 (max 3) | 0.3 (max 1.7) | 7–10 (avg 8) | 546 (521–583) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 4 flag off, scenario | 1.3 / 23.2 | 1 (max 4) | 0.1 (max 0.2) | 6–10 (avg 7) | 599 (595–600) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 4 flag on, scenario | 1.1 / 15.7 | 1 (max 4) | 0.1 (max 0.3) | 11–17 (avg 12) | 600 (596–601) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 4 flag off, scenario | 1.1 / 14.3 | 1 (max 3) | 0.1 (max 0.4) | 7–10 (avg 8) | 535 (504–580) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 4 flag on, scenario | 1.6 / 11.1 | 1 (max 3) | 0.1 (max 0.4) | 11–17 (avg 12) | 531 (507–572) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 4 flag off, `--covers` | 0.4 / 4.0 | 1 (max 5) | 0.3 (max 2.2) | 11–28 (avg 24) | 599 (594–600) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 4 flag on, `--covers` | 0.4 / 4.6 | 1 (max 4) | 0.1 (max 0.2) | 17–42 (avg 37) | 597 (592–600) |
| Desktop SDL GPU (Mac, Metal) 720p | 4 (the flag has no effect), scenario | 0.3 / 1.2 | 3 (max 4) | 0.0 (max 0.1) | 7–9 (avg 8) | 395 recorded (60 Hz moving, 33 ms still) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 4 code, `--covers --blur` | 0.7 / 8.3 | – | – | 11–31 (avg 26) | 596 (585–600) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 4 code, `--covers --blur` | 0.9 / 41.3 | – | – | 8–29 (avg 22) | 464 (386–545) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 5 flag off, `--covers --blur` | 0.4 / 3.3 | – | – | 11–29 (avg 24) | 599 (597–600) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 5 flag on, `--covers --blur` | 0.5 / 5.5 | – | – | 17–43 (avg 37) | 598 (589–600) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 5 flag off, `--covers --blur` | 0.5 / 15.3 | – | – | 11–29 (avg 24) | 504 (420–576) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 5 flag on, `--covers --blur` | 0.5 / 3.4 | – | – | 17–43 (avg 36) | 490 (406–558) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 5 flag off, `--covers` (Obsidian, plain backdrop) | 0.4 / 2.4 | – | – | 11–27 (avg 23) | 600 (600–600) |
| Desktop SDL GPU (Mac, Metal) 720p | 5, `--covers --blur` | 0.2 / 3.1 | – | – | – | 60 Hz moving: 59.5 fps |
| Desktop SDL GPU (Mac, Metal) 1080p | 5, `--covers --blur` | 0.2 / 1.0 | – | – | – | 60 Hz moving: 59.1 fps |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 6 (skipped), Arcade `--covers` | 0.7 / 5.5 | 1 (max 4) | 0.1 (max 0.3) | 9–11 (avg 11) | 574 (559–591) |
| RPCS3 Docker 720p (60 fps limit, 8 CPUs) | 6 (skipped), Arcade `--covers`, flag on | 0.7 / 2.3 | 1 (max 4) | 0.1 (max 0.3) | 12–14 (avg 13) | 568 (548–592) |
| RPCS3 Docker 1080p (60 fps limit, 8 CPUs) | 6 (skipped), Arcade `--covers` | 0.7 / 4.2 | 1 (max 4) | 0.1 (max 0.4) | 11 | 349 (327–386) |
| Desktop SDL GPU (Mac, Metal) 720p | 6 (skipped), Arcade `--covers` | 0.2 / 1.4 | 4 (max 4) | 0.0 (max 0.0) | 11 | 60 Hz moving: 59.0 fps |
| Desktop SDL GPU (Mac, Metal) 1080p | 6 (skipped), Arcade `--covers` | 0.3 / 1.7 | 3 (max 4) | 0.1 (max 0.1) | 11 | 60 Hz moving: 58.1 fps |
| **PS3 (real console) 1080p** | steps 0–6, owner's own 13-minute session, real lists, `debugLog` off | – | 1 (max 12) | 3.6 (max 67.9) | 1–27 (avg 20) | 599 (595–600); moving 45.3 fps, 5 fallbacks to 30 |
| **PS3 (real console) 1080p** | steps 0–6, pad-driven pass (store grid, details, Downloads), `debugLog` on | 4.2 / 91.2 | 1 (max 4) | 5.5 (max 70.0) | 3–39 (avg 27) | 597 (589–600); moving 53.1 fps, 11 of 13 windows at 60, 2 fallbacks |

How to read the scenario rows (step 0, 2026-12-06, `debugToolChain/rsx-scenario.sh`; logs under
`~/.playwright-mcp/output/rsx-scenario-2026-12-06/`):

- **Draw stage:** the UI thread's `draw` per recorded frame, weighted over every screen of the run,
  average / largest single frame. By screen in RPCS3 720p: store grid 2.3 / 35.8, details 0.4 / 31.3,
  Downloads 0.3 / 5.9. The `layers` part of it: 0.2 / 29.9 ms (720p), 0.5 / 50.7 ms (1080p). The
  spikes are layer rasterising on the store grid, not the average.
- **Layers rasterised and raster ms:** per 10 s window with at least one recorded frame, average
  (largest window). Hashed per window: 14,100 (RPCS3 720p) to 23,000 (desktop 1080p).
- **Batches per list:** the last list of each 10 s window. Store grid lists are 159 to 172
  batches, Downloads and details 36 to 44. Quads equal batches: every quad is its own draw today.
- **Flips:** the display thread's flips per 10 s. The desktop has none, so its row gives frames
  recorded per 10 s.
- **Direct quads and atlas:** 0 everywhere, as expected before step 1.
- Recorded frames per 10 s in RPCS3: 200 on average, 346 to 386 while moving.

Step 1 rows (2026-12-06, same scenario; logs under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step1-*`):

- **Direct quads:** 350 to 370 a list; quads per list 318 to 583 (one per glyph) in 17 to 135 batches.
  Text rows merge into one batch each; store grid lists are still about 130 batches because layers,
  fills and text alternate. Step 2 is what brings that down.
- **Layers hashed** fell by a third (RPCS3 720p 14,100 → 9,800 per window) and the `layers` part of the
  draw stage peaks at 3.9 ms (720p, was 29.9) and 28.0 ms (1080p, was 50.7; big rounded strokes).
- **Atlas:** 80 to 99 patches and 420 to 800 KB over a whole run, 0 resets, 0 glyphs in layers,
  0 frames drawn before their atlas patches. `rsx_check`: 0 errors in both runs (720p: the same
  38 `XFER-SMALL` warnings at startup as step 0; 1080p: 2), runs of 95 s, past a command-buffer wrap.
- **The RPCS3 720p draw average rose (1.3 → 2.3 ms)** only in the first 20 s window, in `tiles`
  (text measuring and first glyph rasterising, which step 1 does not change; 3.3 vs 1.9 ms); the later
  windows equal step 0 and the 1080p run fell (1.8 → 1.4). Read it as emulator noise until the
  console row exists.
- **Flips** are unchanged (298 and 251): RPCS3 at 1080p still pays for about 112 batches a list.

Step 2 rows (2026-12-06, same scenario; logs under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step2-*`):

- **Layers hashed** per window: about 690 in RPCS3 (step 1: 9,800; step 0: 14,100), about 860 on the
  desktop. Rasterised layers are line icons only.
- **Direct quads:** 470 to 515 a list of 389 to 617 quads; shapes from sprites about 8,300 (RPCS3) to
  11,400 (desktop) per window, from 26 to 29 sprites made in the whole run.
- **Atlas:** 82 to 117 patches and 430 to 940 KB over a run (sprites included), 0 resets, 0 glyphs in
  layers, 0 frames before their atlas. After the first window: RPCS3 45 KB (max 127) at 720p, 97 KB
  (max 282) at 1080p, as in step 1.
- **Staging** per window fell in RPCS3 from 923 to 566 KB (720p) and from 2,067 to 1,270 KB (1080p).
- **Draw stage peaks** (38 to 40 ms in RPCS3) are `covers ahead` on the store grid in the first two
  windows, not layers (the `layers` part peaks at 1.6 ms).

Step 3 rows (2026-12-06, same scenario; logs under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step3-*`):

| Tier | Frames a second while moving | Frame interval avg / p99 (worst window) / max | Frames over one vblank | Fallbacks to 30 | Download |
|---|---|---|---|---|---|
| Desktop 720p | 59.7 (59.6–60.0) | 16.8 / 19.2 / 33.2 ms | 3 of 740 | 0 | 1,106 KB/s (server-throttled) |
| Desktop 1080p | 60.0 (59.9–60.3) | 16.7 / 17.9 / 49.9 ms | 3 of 849 | 0 | 1,183 KB/s (server-throttled) |
| Desktop 720p, 50 MB/s download, 24 s moving (`speed`) | 60.2 vs 30.3 paced to 30 | 16.6 / 18.0 / 19.0 ms | 0 of 1,440 | 0 | 50,984 KB/s at 60, 50,870 at 30 |
| RPCS3 720p | 60.0 (59.9–60.1) | 16.7 / 21.5 / 21.5 ms | 10 of 298 | 0 | 1,168 KB/s (server-throttled) |
| RPCS3 1080p | 45.9 (40.3–53.1); 53 outside the fallback | 22.2 / 40.8 / 41.0 ms | 115 of 331 | 1 (5.5 s) | 1,179 KB/s (server-throttled) |

- The desktop's "recorded" column rose from 261 to 392–419 per 10 s: moving frames at 60 instead of 33 ms.
- **Recorded frames in RPCS3** (156 to 173 per 10 s) are fewer than step 2's 208 at the 30 fps limit:
  `submit()` now waits until the display took the list, so frames that would have been replaced are
  no longer recorded.
- **Batches, layers, atlas and staging** are as in step 2 (8 batches a list, 1 layer per window, 0 atlas
  resets).

Step 4 rows (2026-12-06, same scenario and set-up as step 3; logs under
`~/.playwright-mcp/output/rsx-scenario-2026-12-06/step4-*`):

| Tier | Frames a second while moving | Frame interval avg / p99 (worst window) / max | Frames over one vblank | Fallbacks to 30 | Shape program |
|---|---|---|---|---|---|
| RPCS3 720p, flag off | 59.6 (58.7–60.1) | 16.7 / 35.9 / 35.9 ms | 10 of 304 | 0 | – |
| RPCS3 720p, flag on | 60.0 (60.0–60.1) | 16.7 / 22.3 / 22.3 ms | 15 of 293 | 0 | 42,700 shape quads a window |
| RPCS3 1080p, flag off | 45.6 (40.9–52.3) | 22.2 / 44.3 / 61.2 ms | 127 of 328 | 1 | – |
| RPCS3 1080p, flag on | 44.5 (41.0–51.1) | 22.7 / 44.0 / 44.1 ms | 132 of 283 | 1 | 41,700 shape quads a window |
| RPCS3 720p `--covers`, flag off | 59.7 (59.3–60.4) | 16.8 / 30.2 / 32.8 ms | 17 of 369 | 0 | – |
| RPCS3 720p `--covers`, flag on | 59.5 (57.9–60.2) | 16.8 / 37.8 / 37.8 ms | 15 of 367 | 0 | 27,900 shape quads, 63 rounded covers a window |

- 1080p is lower than step 3 in both flag states (535 and 531 flips against 546): the host's load on that day. Compare
  flag on with flag off.
- With covers, flag on has more batches (37 against 24): every rounded cover is its own texture and stops the
  reordering at it; with the flag off the covers were layers, one texture each too, but grouped with their neighbours.
  The flips do not show it (597 against 599).

Step 5 rows (2026-12-06; `--covers --blur` is the Modern theme with a cover per title, so every move makes a
backdrop; logs under `~/.playwright-mcp/output/rsx-scenario-2026-12-06/step5-*`). Layers and raster columns are left
out ("–"): with covers they are dominated by the cover pictures, not by step 5.

| Tier | Moving fps (windows) | Frame interval p99 worst window | Fallbacks to 30 | Backdrop bakes: where, avg / max | Staging KB per 10 s | `backdrop` part of the draw stage, max |
|---|---|---|---|---|---|---|
| RPCS3 720p, step 4 code | 57.6 (56.7–58.0) | 35.9 ms | 0 | worker, 5.6 / 9.6 ms, 900 KB | 7,231 | 1.1 ms |
| RPCS3 720p, flag off | 59.0 (58.9–59.2) | 23.5 ms | 0 | UI thread, 0.02 / 0.04 ms, 21 × 12 | 198 | 0.1 ms |
| RPCS3 720p, flag on | 57.2 (56.6–57.9) | 25.0 ms | 0 | UI thread, 0.02 / 0.04 ms | 198 | 0.1 ms |
| RPCS3 1080p, step 4 code | 32.8 (28.7–34.6) | 66.9 ms | 1 | worker, 12.8 / 15.4 ms, 2,025 KB | 14,586 | 40.0 ms |
| RPCS3 1080p, flag off | 36.1 (35.0–37.5) | 31.9 ms | 0 | UI thread, 0.06 / 0.08 ms, 32 × 18 | 329 | 0.2 ms |
| RPCS3 1080p, flag on | 35.2 (33.9–36.8) | 32.8 ms | 0 | UI thread, 0.05 / 0.07 ms | 329 | 0.1 ms |
| Desktop 720p, step 4 code | 60.0 | 17.9 ms | 0 | worker, 4.4 / 5.6 ms, 900 KB | 27,124 | 0.5 ms |
| Desktop 720p | 59.5 (58.8–60.1) | – | 0 | UI thread, 0.01 / 0.01 ms | 616 | 0.2 ms |
| Desktop 1080p, step 4 code | 59.7 | 18.0 ms | 0 | worker, 8.4 / 9.8 ms, 2,025 KB | 60,993 | 1.8 ms |
| Desktop 1080p | 59.1 (57.8–59.9) | – | 0 | UI thread, 0.01 / 0.01 ms | 1,316 | 0.2 ms |

- RPCS3 1080p stays display-bound in Docker (llvmpipe, UP-6), as in steps 3 and 4; the step 5 runs flipped 504 and 490
  times per 10 s against 464 for step 4's code on the same day.
- Flag on is about 2 fps lower than flag off at 720p in RPCS3, as in step 4 (more batches: 37 against 24).

Step 6 rows (2026-12-06; the Arcade theme with a cover per title, `SCENARIO_THEME=arcade`; logs under
`~/.playwright-mcp/output/rsx-scenario-2026-12-06/step6-arcade-*`). Step 6 was skipped, so these are the code of step 5
(plus the CPU path's grid fix) in the one theme the earlier rows did not measure. Arcade lists are about 900 quads (the
scanlines over the list and the background grid) in 9 to 11 batches; RPCS3 1080p flips are lower than in Modern (349
against about 500 on the same day): llvmpipe's fill rate in Docker (UP-6), not drawing (draw stage ≤ 4.2 ms).

Console rows (2026-12-06, real PS3 at 1080p, the build of this working tree with the live log; logs under
`~/.playwright-mcp/output/ps3-run-2026-12-06/user-session/` and `measure/`):

- **RSX and display thread:** 0 `rsx_check` errors, warnings or refused frames in either run, no graphics exception,
  and a clean shutdown (`the RSX finished its last frame after 214 us`). The display thread spends 0.4 to 0.5 ms of PPU a
  frame. The RSX takes 3.8 to 4.3 ms from queueing to the frame label (max 16.6), so it is about a quarter busy at 60 Hz.
- **UI thread:** drawing averages 3.3 to 4.5 ms a frame (`frames:`), under the 8 ms guard, but spikes on first sight
  of new content reach 91 ms: `header and footer` up to 78 ms, `tiles` 46 ms, `covers ahead` 44 ms, `status` 32 ms
  (profile lines). Rounded 440 × 440 covers on the details screen are still rasterised as layers (3 in 69 ms). The
  shape program (step 4, `gpu_shape_program`) draws those on the RSX; §11 part C. Each spike costs a fallback to 30
  fps for a moment; open question 1 is answered: not always at 1080p.
- **One 1.1 s stall** at 31.8 s: the main thread sat in `completions` for 1,078 ms while covers arrived (`slow frame:
  1142 ms`, no file-system calls). Not a drawing cost; to investigate on its own.
- **Atlas:** 0 resets with the owner's real lists. Free memory stays at 78 to 88 MB of 209.
- **Download** 706 to 718 KB/s while browsing (internet-bound; no console figure at 30 fps to compare yet).

What the numbers say for the ranking:

- **Batches are higher than the smoke baseline:** 159 to 172 on a scrolled store grid, against 89
  to 90. At 1080p RPCS3 kept only 221 to 288 flips per 10 s (§8 rule 41: it pays per draw).
  Step 2's goal (under 20 batches) matters more than the baseline suggested.
- **The costliest misses are text, alone or on a rounded fill:**
  - `992x29 rfill+glyph`: the Downloads row's progress line, about 15 times per 10 s, 7 ms in RPCS3;
  - `600x35 rfill+glyph`: a details-screen row;
  - `152x13` and `132x49 glyph`: tile labels while scrolling.

  Step 1 (text as quads) takes the glyphs out of all of them; the fills then hit the cache. This
  confirms step 1 as the largest win.
- **The draw stage averages 1 to 2 ms in RPCS3 but peaks at 36 to 52 ms on the store grid,** in
  the `layers` part. Step 3's guard (draw under 8 ms on the console) needs the peaks, not only the
  average, measured on the console.
- **No atlas data yet.** The reset rate with CJK names needs real lists, not the synthetic ones.

## 10. Versions and commit plan

Each step that changes the package was meant to be its own commit with its own version. Steps 1 and 2 do not change
what players see: PATCH. Step 3 makes motion visibly smoother: MINOR. Step 4 is off by default and changes nothing
players see: PATCH; turning it on by default after the console run is its own PATCH (the corners look the same). Step 5
changes what players see only by fixing the blurred backdrop (it showed the tile's cover, stretched): PATCH. Step 6 was
skipped; the Arcade grid fix found during it is a PATCH.

### Commit plan (nothing is committed yet)

The work of steps 0 to 6 is uncommitted in one working tree. Steps 0, 1, 2 and 4 cannot be separated: they share
`gpu.cpp`, `gpu.h`, `draw_list.*`, `rsx_renderer.cpp`, `gpu_sdl.cpp` and `tests/test_gpu.cpp`, and each later step
rewrote the earlier steps' code in the same functions (`GpuLink::layers`, `add_direct`, `DrawList::add`, the
renderer's batch loop), so the state after step 1 or step 2 no longer exists to commit; rebuilding it would mean
writing and testing code that never ran. They go in as one commit, "text and shapes drawn by the RSX", with the shape
program as its off-by-default variant. Everything else splits by purpose.

Seven commits (with 5 dropped and 6b added), in this order, from `1.1.1` (`version.json` today). Commits 1 to 5 and 7 were planned as six; the tool move (commit 1) and the live log (commit 6) were added after that check and the saved per-commit patches do not include them. Each state below was built and tested on its own in a
scratch clone of the repository on 2026-12-06 (`make host tests sdl`, `build/host/tests`, `tools/check-layers.sh
--check`; `tools/build-ps3.sh pkg` after commits 2, 3 and 5). Author HunterBowTen; `version.json` changes in the same
commit as the code it versions.

| # | Version | Subject (what players read) | Files |
|---|---|---|---|
| 1 | – | `Move the console and RSX debugging tools out of the repository` | `tools/mac-run.sh` (the scenario's options); `tools/ps3-run.sh` and `tools/run-metrics.py` removed (now in `../debugToolChain`, with the new `rsx-scenario.sh`, `rsx-numbers.py` and `rsx-scenario-covers.py`, none of them committed here) |
| 2 | 1.1.2 | `1.1.2: Menus draw their text and shapes on the graphics chip, leaving the processor more time for downloads and installs` | `source/gfx/ui_atlas.{h,cpp}` (new), `source/gfx/gpu.{h,cpp}`, `source/gfx/draw_list.{h,cpp}`, `source/gfx/canvas.cpp`, `source/platform/rsx_renderer.{h,cpp}`, `source/platform/rsx_check.{h,cpp}`, `source/platform/sdl/gpu_sdl.cpp`, `source/platform/shaders/{ui_shape.vcg,shape.fcg,textured_rounded.fcg}` (new), `source/platform/shaders/compiled/{ui_shape.vpo,shape.fpo,textured_rounded.fpo}` (new), `source/platform/shaders/compiled/SOURCES.sha256`, `Makefile.ps3`, `tests/test_ui_atlas.cpp` (new), `tests/test_draw_list.cpp`, `tests/test_rsx_check.cpp`; part of: `source/platform/platform_ps3.cpp` (the two flag-file names, `video_start`'s flag files, the longer `rsx ui:` line and the shape-program line), `source/platform/sdl/display_sdl.cpp` (the `gpu_layers_only` hunk in `start`), `tests/test_gpu.cpp` (all but the include of `ui/screens/backdrop.h`, the `namespace` block with `small_art` and `backdrop_on_gpu`, and the two `backdrop_on_the_gpu_*` tests) |
| 3 | 1.2.0 | `1.2.0: Scrolling, the focus zoom and scrolling names move at 60 fps` | `source/ui/frame_pacer.{h,cpp}` (new), `tests/test_frame_pacer.cpp` (new), `source/ui/app.{h,cpp}`, `source/ui/screen.h`, `source/ui/widgets.{h,cpp}`, `source/ui/screens/store_grid.cpp`, `source/platform/rsxutil.{h,cpp}`, `source/platform/sdl/services_sdl.cpp`; the rest of `source/platform/platform_ps3.cpp` (`animation_interval_ms` and `submit()`'s wait) and of `source/platform/sdl/display_sdl.cpp` (the console pacing) |
| 4 | 1.2.1 | `1.2.1: Fix the blurred background behind the store and the details screen showing a stretched cover instead of a blur` | `source/ui/screens/backdrop.{h,cpp}` without the step 6 hunk (the full-size plain bake in `Backdrop::draw`), the rest of `tests/test_gpu.cpp` |
| 5 | – | (dropped 2026-12-06: the Retro arcade theme was removed, so its grid-line fix has nothing to fix. The full-size plain bake stays in `backdrop.cpp` because the plain backdrop uses it; stage it with commit 4) | – |
| 6 | 1.2.2 | `1.2.2: Test builds can send their log live to a computer on the network` | `source/core/log.{h,cpp}` (`log_set_sink`), `source/platform/live_log.h` (new), `source/platform/live_log_ps3.cpp` (new), `source/platform/http_ps3.cpp` (starts it after the network), `mk/platform_ps3.mk`. Release builds (`DEBUG_LOG=0`) compile it out, so players see nothing; it still changes `source/`, so it takes a version |
| 6b | 1.3.0 | `1.3.0: Wave in blue is the new default theme, with a matching blue icon and XMB background; the Modern and Retro arcade themes are gone` | `source/ui/theme.{h,cpp}`, `source/ui/metrics.{h,cpp}`, `source/ui/app.cpp`, `source/ui/widgets.{h,cpp}`, `source/ui/screens/{store_grid,settings,downloads_screen,details,backdrop}.cpp`, `source/ui/screens/backdrop.h`, `source/gfx/font.{h,cpp}`, `source/gfx/canvas.{h,cpp}`, `source/store/catalog.h`, `source/store/config.cpp`, `Makefile.ps3` (`PS3_FONTS`), `NOTICE`, `assets/ps3/ICON0.PNG`, `assets/ps3/PIC1.PNG`, `assets/i18n/*`, the theme tests, `README.md`, `docs/release/*`, `docs/plans/redesign/0{1,2}*`; removed `third_party/fonts/PressStart2P-Regular.ttf`, its two licence files and `docs/screenshots/theme-arcade.png`. These files overlap commits 2 to 4 (`backdrop.cpp`, `widgets.cpp`, `store_grid.cpp`, `app.cpp`): stage the theme removal last, after those commits' hunks |
| 7 | – | `Record the RSX drawing plan, its results and the console test plan` | `docs/plans/rsx/04-gpu-drawing-plan.md` (new), `docs/plans/rsx/05-rpcs3-issues.md` (new), `docs/plans/rsx/01-technical-design.md`, `docs/plans/rsx/02-development-plan.md`, `docs/plans/rsx/03-test-plan.md`, `docs/plans/quality/01-acceptance-and-metrics.md`, `docs/plans/quality/02-baseline.md`, `docs/plans/quality/03-measure-2026-12-03.md`, `docs/SMOKE-TESTS.md`, `tools/rpcs3-docker/README.md`, `docs/DEVELOPMENT.md` (tool paths now `debugToolChain/`) |

- Commit 2's subject is the one players will notice least: nothing looks different, but it is the change the console
  run must prove (§11 parts A and C). The shape program in it stays off without its flag file.
- Staging the split files by hand (`git add -p`): in `platform_ps3.cpp` split the `submit()` hunk with `s`; the wait
  (`longest = 2 * ps3video::vblank_ms + 2`) and `animation_interval_ms` go to commit 3. In `test_gpu.cpp` the backdrop
  lines sit inside one large hunk: edit it (`e`) to leave out the include, the `small_art` and `backdrop_on_gpu` block and the two backdrop tests
  in commit 2 (they need commit 4's code), and stage the whole file in commit 4. In `backdrop.cpp`, commit 5's hunk is
  the block that starts `gfx::Image full;` in `Backdrop::draw`; for commit 4 that block is the half-size bake
  (`gfx::Image half;` ... `full_size(half, ...)`), so stage commit 4 from a copy with that block and commit 5 from
  the file as it is.
- **Pushing publishes releases.** A push to `main` with a new version publishes it (AGENTS.md). Commit locally, run
  §11 on the console with the build of commit 5, and push only when it passes. Pushed one at a time, each version
  becomes its own release; pushed together, the release is 1.3.0 with the notes of 1.1.2 to 1.3.0.
- If §11 fails for the shape program only (part C), nothing needs to change in these commits: the flag stays off. If it
  fails in part A or B, fix it first, as its own versioned commit on top, before pushing.

## 11. Console test plan

One session on the real PS3 that runs every console check of steps 0 to 6 (the step 3 R1 checks, step 4's checklist,
step 5's checks, RP-4, the §9 console row and the open questions of "Where it ends"). Parts A and B decide whether the
commits of §10 may be pushed; part C decides whether `gpu_shape_program` may be turned on by default. About 90 minutes.

### Before you start

- **Build** the working tree (commit 5's state) as a test build: `tools/build-ps3.sh pkg`. It keeps the detailed log
  and has `rsx_check` on (`DEBUG_LOG=1` is the default; never test with `DEBUG_LOG=0`). Use the toolchain the releases
  use (UP-1).
- **Console:** webMAN MOD running (FTP and its web server); `debugToolChain/ps3-run.sh find` gives its address (`PS3_HOST`).
  Install the package once (`dist/ps3/*.pkg`), then `debugToolChain/ps3-run.sh deploy` copies the new `EBOOT.BIN` and assets.
- **Lists:** your own lists with real covers, including Japanese, Korean and Chinese names (the atlas question), and one
  title with a package you can download (a few hundred MB) for the speed checks.
- **Tools during the session:** `debugToolChain/ps3-run.sh flag on|off NAME` (data flag files), `debugToolChain/ps3-run.sh shot NAME`
  (a screenshot into `~/.playwright-mcp/output/ps3-run-<date>/`), `debugToolChain/ps3-run.sh logs` (the app's log),
  `debugToolChain/ps3-run.sh quit`. `python3 -I debugToolChain/rsx-numbers.py <log>` prints the §9 numbers from a log.
- **Resolution** is the XMB's (Settings > Display Settings > Video Output Settings): the RSX path draws at the
  display's resolution. Each part runs at 720p first, then 1080p.
- **What to look for in every log** (`grep -E` on `pkg-manager.log`):
  - must not appear: `GRAPHICS EXCEPTION`, `STALLED`, an `rsx check:` line with errors, warnings or frames refused above
    0, `only N fit the vertex buffer`;
  - `video: RSX renderer` and `video: WxH (... a vblank is 16 ms)` at start;
  - every 10 s: `display: N flips in 10 s`, `rsx:` (`last list N quads (D direct) in B draws`, PPU per frame), `rsx ui:`
    (layers rasterised, atlas uploads and resets), `pacing:` (fps while moving, p99, frames over a vblank), and
    `video: 30 fps while moving` only if the guard falls back;
  - on quitting through the menu: `the RSX finished its last frame`.

### Part A: the default build, 720p (steps 1, 2, 3, 5)

No flag files. Theme Modern (art backdrop). Save the log after the part (`debugToolChain/ps3-run.sh logs`).

| # | Do | Pass |
|---|---|---|
| A1 | Start; wait on the store grid for 20 s. | Start-up lines as above; `rsx check: 0 errors, 0 warnings`; `display:` 600 flips per 10 s (60 Hz) or 500 (50 Hz). |
| A2 | Hold down for 5 s, right for 5 s, left, up; then 10 single presses with the focus zoom finishing. Repeat for 2 minutes in all (many command-buffer wraps). | `pacing:` while moving ≥ 58 fps and p99 ≤ 20 ms in every window; no `30 fps while moving` line (if one appears, note its `longest` and what was on screen: first sight of tiles is the known suspect); `rsx:` 6 to 10 draws a list; `rsx ui:` layers rasterised ≤ 4 per 10 s; draw stage (`rsx-numbers.py` `draw`) max under 8 ms on moving frames. |
| A3 | Open a title with a long name (details ticker); wait 10 s. | Ticker smooth; `pacing:` ≥ 58 fps while it moves. |
| A4 | Start the download; hold a direction on the grid for 30 s; then leave the grid still for 30 s. | KB/s in the log (`rsx-numbers.py` `download`) while moving within 5 % of while still. Compare with the same title on release 1.1.1 if you have time: no lower. |
| A5 | Downloads tab with the download running; Settings; back. | No missing or garbled glyphs; progress bars, rounded rows and rounded covers (layers here, without part C's flag) look as on 1.1.1. |
| A6 | Shots: store grid, details, Downloads, Settings (`debugToolChain/ps3-run.sh shot`). Then `flag on renderer_cpu`, restart, the same shots, `flag off renderer_cpu`. | Text, rounded corners, focus glow, spinner and badges match the CPU shots (no edge 1 px off, no dark fringes on text). Record the diff of a 1:1 region (a list of names) for RP-4: if the console matches the CPU and RPCS3 does not, RP-4 is RPCS3's. |
| A7 | Backdrop: focus titles with covers on the grid; hold a direction; open details. | The blur is soft, with no steps or bands (the RSX magnifies 21 × 12 pixels 60 times; bands at 1/16 or 1/64 of a texel would show the filter's precision, RP-4) and no seam at the edges; it stays during a glide and fades in 300 ms after; it shows the focused title's colours, never its cover stretched. Compare a details shot with the same title under `renderer_cpu` (A6). |
| A8 | Real lists with CJK names: scroll through 200 titles. | `rsx ui:` atlas resets: if more than one a minute, note it (§4 step 1 says: 2048² or a second page). |
| A9 | Press the PS button while moving on the grid; close the menu; quit through the menu. | The XMB menu opens and closes; `the RSX finished its last frame`. |

### Part B: 1080p and the other themes (steps 3 to 6)

| # | Do | Pass |
|---|---|---|
| B1 | XMB to 1080p; repeat A1, A2, A3, A7. | As in part A. RPCS3 in Docker could not show 1080p (UP-6): this is the first real 1080p number. If moving windows read under 58 fps with draw stage under 8 ms, the RSX is the limit: note flips and `rsx:` PPU per frame. |
| B2 | Theme Obsidian (plain backdrop), 720p and 1080p: grid, details. | Gradient smooth; nothing else changes. |
| B3 | Theme Retro arcade, 720p and 1080p: the store list, the side panel's cover, details, Downloads. | Covers sharp (as on the CPU path), square corners everywhere, every background grid line present; `display:` 600 flips at 1080p (RPCS3 in Docker had 349). |
| B4 | Retro arcade at 720p with `renderer_cpu` (commit 5's fix). | Every grid line present, as on the GPU path. |
| B5 | `flag on gpu_layers_only`, restart, store grid and details; `flag off`. | It starts (`video: text drawn into layers`) and looks like part A: the rollback works. |
| B6 | For §9: the scenario of §3 by hand at 720p and 1080p (about 60 s each), the log kept. | `rsx-numbers.py` gives the console rows of §9 (draw stage, layers, batches, flips, fps while moving). |

### Part C: the shape program (step 4's checklist; decides `gpu_shape_program`)

`debugToolChain/ps3-run.sh flag on gpu_shape_program`, restart. Then at 720p and at 1080p:

| # | Do | Pass |
|---|---|---|
| C1 | Start; 2 minutes over the store grid, details, Downloads and Settings, as A2. | `rsx: shape program on ... vertices 36 bytes`, the three programs with their sizes; no exception, stall or `rsx check` error; flips 600 per 10 s; quits with `the RSX finished its last frame`. |
| C2 | Shots of the same screens as A6, with the flag. | Against part A's shots: rounded placeholders, cards, buttons, the focus frame and its 7 glow rings during the zoom, the spinner, progress bars, badges, the rounded covers on details and Downloads. No black, white or missing interiors, no stair-stepped large corners (fp16), no seams between a stroke's 8 pieces or a fill's interior and corners, no edge 1 px off. |
| C3 | Scroll the store grid and a long details page so rounded tiles, rings and covers are cut at the list's top and bottom. | The cut is straight; the rest unchanged. |
| C4 | Retro arcade theme with the flag. | Everything square; `rsx ui: shape program` lines count only circles and rings, 0 rounded pictures (RPCS3: 806 shape quads per 10 s). |
| C5 | Compare the `pacing:` and `rsx:` lines with part A/B. | ≥ 58 fps, p99 ≤ 20 ms while moving; if 1080p flips fall below 600 with the flag and not without, the program's fill cost matters (§4 step 4). |
| C6 | `flag on renderer_cpu` and `flag on gpu_layers_only` each with the flag still on. | Both win: no `shape program on` line. Then `flag off gpu_shape_program`. |

Pass: C1 to C6 at both resolutions. Then (a later change) delete the flag check, turn batch reordering on for every
list and remove the step 2 sprites the program replaces.

### On a freeze or a crash

- The console stops answering on the pad: wait 30 s (`debugToolChain/ps3-run.sh` calls a run hung after `STALL`, 30 s). Try
  `debugToolChain/ps3-run.sh reboot` (webMAN's restart); if the console does not answer at all, hold the power button.
- After it is up again, `debugToolChain/ps3-run.sh logs` first: the log is written as the app runs, so its last lines show where
  it stopped. Keep the last `rsx:` line (GET and PUT, the label), the last `rsx check` line, the screen and the flag
  files in use.
- Remove the flag that was on before starting the app again (`debugToolChain/ps3-run.sh flag off gpu_shape_program`), so the
  next start is the default build.
- A freeze with `gpu_shape_program` only: part C fails, the flag stays off, the commits can still be pushed. A freeze in
  part A or B: do not push; record it in this plan, and as `RP-n` in [05-rpcs3-issues.md](05-rpcs3-issues.md) if
  RPCS3 ran the same steps cleanly (RP-1 and RP-2 say why it may have).

### Results

Record each part's pass or fail, the logs' folder and the §9 console rows here, and update "Where it ends".

| Part | 720p | 1080p | Notes |
|---|---|---|---|
| A | | – | |
| B | | | |
| C | | | |
