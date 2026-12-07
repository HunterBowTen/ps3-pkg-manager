# RSX rendering: test plan

**Status: done (2026-12-04).**
Design: [01-technical-design.md](01-technical-design.md). Phases: [02-development-plan.md](02-development-plan.md).

## Setup

### Host

- `heavy make tests` runs the unit tests (`./build/host/tests`).
- `tools/mac-run.sh "<script>"` runs the desktop runner with `RUN_DIR`, `LISTS`, `PKGM_PS3_COVERS=1` and `PKGM_CONSOLE_LIMITS=1`. It needs network, so the sandbox must be off.
- Sanitizer builds (afterwards rebuild the normal binary: `rm build/host/pkg-manager; make host`):
  ```bash
  make HOST_OBJ=build/asan/obj HOST_CXX="clang++ -fsanitize=address -fno-omit-frame-pointer" HOST_CC="clang -fsanitize=address" build/host/pkg-manager
  ```
  TSan is the same with `thread`.

### PS3 build

- `JOBS=4 heavy tools/build-ps3.sh all` produces `build/ps3/out/EBOOT.BIN` and the pkg.

### RPCS3 0.0.44 on this Mac

- Per-game config: `custom_configs/config_PKG228000.yml` (network on).
- Input: key mapping Home = Cross, End = Circle, arrows (keep it in scratchpad `rpcs3-backup/`; restore the user's SDL mapping after).
- Log: `~/Library/Caches/rpcs3/RPCS3.log`.

### Console

- Address: `192.168.8.152` (it moves; `debugToolChain/ps3-run.sh find` scans the /24 for FTP with `/dev_hdd0/game/PKG228000`). Set `PS3_HOST`.
- App folder: `/dev_hdd0/game/PKG228000/USRDIR/`. Data: `.../USRDIR/data/`.
- Debug log on. Screenshots: write `name` or `name count interval_ms` to `data/shot_req.txt`; the result appears in `data/shots/` (debug log only).

#### The console loop: `debugToolChain/ps3-run.sh`

Runs the app on the console with nobody there, over webMAN MOD's FTP and HTTP (the sandbox must be off). Usage is at the top of the script.

- `deploy [EBOOT]` uploads `build/ps3/out/EBOOT.BIN`, keeps the console's previous EBOOT in `$TMPDIR` (or `BACKUP_DIR`), and checks the upload with `cmp`. It refuses while `data/renderer_rsx` is there (`ALLOW_RSX=1` overrides) or while a game runs.
- `flag on|off <name>` creates or removes `data/<name>` (`renderer_rsx`, `render-1080`, ...).
- `launch` sends `/play.ps3?PKG228000` and waits for a fresh log, meaning `pkg-manager.prev.log` now equals the log from before. Right after a boot the XMB ignores the launch for a minute or so, so it sends again every 30 s while no game process shows.
- `watch [sec] [--until RE] [--fail RE]` prints new log lines. It returns 3 on a hang (two `display: 0 flips in 10 s` lines in a row, or no log line for `STALL`=30 s) and 4 when the console stops answering.
- `shot <name>`, `quit` (`/xmb.ps3$exit`), `reboot` (`/restart.ps3`, then waits up to 4 min for FTP and HTTP), `logs [dir]`, `running`, `popup`, `status`.
- `run <sec> [--deploy] [--flag f]... [--until RE] [--fail RE] [--shot n]... [--out dir]` chains the steps: deploy, flags, launch, watch, shots, logs, then quit. On a hang it reboots instead of quitting. Afterwards it removes only the flags it added. The exit code is the verdict: 0 pass, 1 fail, 3 hung (rebooted), 4 console gone.
- Running check: the PS3MAPI page `/home.ps3mapi` lists `01010200_main_EBOOT.BIN` next to `01000300_main_vsh.self` while the app runs. `/cpursx.ps3` shows `MEM: ... (XMB)` when nothing runs.
- What still needs a person: a hard freeze, where the console drops off the network and `find` sees nothing, needs the power button. Input is not scripted (webMAN's `/pad.ps3` is untried).

### Renderer switch

- During phases 0–5, `data/renderer_rsx` turned the RSX path on.
- Since phase 6 (built 2026-12-02) the RSX path is the default and `data/renderer_cpu` turns the CPU path back on; `renderer_rsx` is ignored.
- Docker RPCS3 (`tools/rpcs3-docker.sh run --res 720|1080`) is the local check before the console. Phases 3–5 were replaced by design D15; TC-A6, TC-A7, TC-S6 and TC-P7 (atlas, SDF, GPU blur) no longer apply: the layer cache's tests in `tests/test_gpu.cpp` and the `rsx ui:` log line take their place.

### Test data

- The lists in scratchpad `lists-ps3`: a large list of 2,000+ titles, plus covers cached and uncached.
- A paused download in the queue.
- A USB drive.

### Artifacts

- Everything goes in `~/.playwright-mcp/output/rsx-<phase>-<date>/`, never in the repo: screenshots, log excerpts and measurement tables.

## Measurements used by several cases

| Metric | How | Source |
|---|---|---|
| Flips per 10 s | The `display: N flips in 10 s, longest X ms` log line | platform_ps3.cpp |
| UI build time per frame | `draw_stats` breakdown (debug log), per kind | draw_stats.h |
| RSX time per frame | `rsxSetTimeStamp` at frame start and end, read with `gcmGetTimeStamp`, logged as average and max per 10 s (added in 0c) | rsx_renderer.cpp |
| Frame interval p50, p99, max | The new `frames:` log line, every 10 s, from the display thread's render timestamps | rsx_renderer.cpp |
| Memory | `memory_report()` in the same 10 s line: main memory free, plus the texture pool used and evicted (new) | platform_ps3.cpp |

## Test cases

Priority: P1 must pass before any console use, P2 before the default flips to the RSX (phase 6), P3 nice to have.

### Automated (host, `make tests`)

| ID | Proves | Phase | Steps | Expected | Pri |
|---|---|---|---|---|---|
| TC-A1 | D1 | 1 | Record fills, images and text on a `Canvas`; inspect the `DrawList` | Quads, programs, textures and clips match the calls; consecutive same-state quads merge into one `Batch`; push/pop clip produces the right scissor per batch | P1 |
| TC-A2 | D1 | 1 | Clip edge cases: empty clip, nested clips, a quad entirely outside | Empty or outside quads are dropped; nested clips intersect | P1 |
| TC-A3 | R6, D12 | 1 | For each screen in the runner (store grid, details, downloads, settings, menus, notices), render with today's `Canvas` and with `Canvas` → `DrawList` → `SoftwareBackend` at 1280×720 and 1920×1080 | Pixel-identical (0 differing pixels) | P1 |
| TC-A4 | D7 | 2 | `image_cache` bucket choice for drawn sizes 40…1200 px and zoom 1.0…1.2 | The smallest bucket ≥ drawn size (with zoom up to 1.15 staying in the bucket); a 512 request on focus; never more than one decoded copy per bucket | P1 |
| TC-A5 | D11 | 2 | Pool with a fake label: allocate, use in frame N, release, advance the label to N−1, then N | Not freed at N−1; freed at N; LRU evicts the least recently drawn | P1 |
| TC-A6 | D8 | 3 | Fill the glyph atlas past capacity with mixed sizes | Shelf packing without overlap; a full atlas clears and refills once per frame; no glyph references a stale slot | P1 |
| TC-A7 | D5, D6 | 4 | `SoftwareBackend` SDF shapes (rounded fill and stroke, circle, shadow) against analytical coverage | Max per-pixel error ≤ 2/255 inside, edges anti-aliased; Arcade gives square corners | P2 |
| TC-A8 | D6 | 2 | Premultiply at upload for transparent PNG edges | No dark fringe: an edge pixel's colour equals the straight colour × alpha ± 1 | P2 |
| TC-A9 | R6 | each | ASan and TSan host builds run the runner script (scroll the grid, open details, back, quit) | No reports | P1 |
| TC-A10 | D3 | 0, CI | The CI PS3 build compiles every shader | The build fails if a shader fails to compile | P1 |

### Visual (RPCS3 first, then the console)

The method is the same for each case: take the same screen with the CPU path and the RSX path (`shot_req.txt` on the console; window capture in RPCS3), then compare them side by side and with a pixel diff.

| ID | Proves | Phase | Screen and steps | Expected | Pri |
|---|---|---|---|---|---|
| TC-V1 | R3, D7 | 2 | Store grid, top and after scrolling 5 rows | All covers present, correct aspect and crop, no stretching, no blank tiles once loaded; differs from the CPU path only by filtering | P1 |
| TC-V2 | D10 | 2 | Every screen with a scroll area (lists, settings, downloads, details) | Nothing drawn outside its clip; clip edges match the CPU path | P1 |
| TC-V3 | D6 | 2 | Icons and covers with transparency, translucent panels over the backdrop | No dark fringes, no colour shift; translucent panels match the CPU path's tint | P1 |
| TC-V4 | D14 | 2 | Themes: default and Arcade | Arcade: square corners, pixel font sharp (no bilinear blur) | P2 |
| TC-V5 | R2, D8 | 3 / 6 | Text at 1080p: titles, small labels, wrapped details text, Cyrillic and Japanese titles | Sharp at the TV resolution; same layout as the CPU path; no missing glyphs; ellipsis in the same places | P1 |
| TC-V6 | R4 | 4 | Rounded cards, buttons, focus ring, progress bars, circles (spinners), shadows | Anti-aliased edges (no stair-steps), soft shadows | P2 |
| TC-V7 | R4, D9 | 5 | Backdrop on the store and details screens; move focus across 10 titles | Blurred art follows focus with a cross-fade, no flashes of black, no banding visible from the sofa | P2 |
| TC-V8 | R4 | 7 | Focus zoom, eased scroll, fade-in of arriving covers | Smooth, no pop; the 512 texture swap is not noticeable | P3 |

### Performance and benchmarks (console, the numbers decide)

Method: debug log on, the 2,000-title list, covers cached. Each case runs 60 s and collects the 10-second log lines.

| ID | Proves | Phase | Steps | Pass threshold | Pri |
|---|---|---|---|---|---|
| TC-P1 | R1 | 6 | Hold down for continuous grid scrolling for 60 s | 600 ± 6 flips per 10 s; frame interval p99 ≤ 20 ms; average ≥ 58 fps | P1 |
| TC-P2 | R7 | 2, 3, 6 | The same scroll; read `draw_stats` | UI build ≤ 6 ms a frame on average at 1080p (today 25–45 ms) | P1 |
| TC-P3 | D10 | 2 | The same scroll; RSX timestamps | RSX time per frame ≤ 8 ms average, ≤ 12 ms max | P2 |
| TC-P4 | D7 | 2 | Scroll through uncached covers so that they arrive while scrolling | No frame > 33 ms caused by uploads (upload budget per vblank works) | P2 |
| TC-P5 | R7 | 6 | One download running, scroll for 60 s, then idle for 60 s | Download speed while scrolling ≥ 90% of its idle speed; the "display thread did not run" line never appears | P2 |
| TC-P6 | R3 | 2 | `memory_report` before and after scrolling the whole list | Main memory free stays ≥ the CPU path's value + 20 MB (no scaled copies); pool ≤ 96 MB; evictions only for off-screen covers | P2 |
| TC-P7 | D9 | 5 | Details screen, backdrop cross-fading | Backdrop cost ≤ 2 ms RSX time a frame | P2 |
| TC-P8 | | 6 | Cold start to the first full grid | Not slower than today by more than 300 ms | P3 |

### Stability and system integration (console; these are the ones that froze it before)

| ID | Proves | Phase | Steps | Expected | Pri |
|---|---|---|---|---|---|
| TC-S1 | R5 | 0, 2, 6 | During an animation (scrolling, a spinner), press PS; wait 10 s; close the menu; repeat 10 times | The menu opens and closes every time; the app continues; no "flip held" line longer than while the menu is up | P1 |
| TC-S2 | R5 | 0, 2, 6 | Download running, quit via ○ → Quit | The dialog shows; the app exits in < 1 s; the log shows the full quit sequence through "leaving"; the queue resumes on the next start | P1 |
| TC-S3 | R5 | 6 | Quit from the PS button menu (Quit Game) during scrolling | Exits cleanly; no freeze | P1 |
| TC-S4 | D11 | 2 | Soak: 30 minutes of alternating scrolling, opening details and downloads | No crash, no growth in main memory used beyond the cache budget, no RSX fault in the log, flips steady | P1 |
| TC-S5 | D7 | 2 | Stress the pool: a budget lowered to 16 MB (debug flag), scroll the whole list twice | Constant eviction with no visual corruption (a texture freed while in use would show as garbage) | P1 |
| TC-S6 | D8 | 3 | Many glyphs: open the details of titles in several scripts (Latin, Cyrillic, CJK) in turn | Atlas refills without corrupted text | P2 |
| TC-S7 | R5 | 6 | Plug and unplug a USB drive during scrolling; install a pkg from the queue | No frame stall > 100 ms caused by drawing; the existing USB and install behaviour unchanged | P2 |

### Regression (CPU path and existing features)

| ID | Proves | Phase | Steps | Expected | Pri |
|---|---|---|---|---|---|
| TC-R1 | R8 | 1, 6 | `data/renderer_cpu` (or no `renderer_rsx` before 6): run TC-V1, TC-S1 and TC-S2 | The same as today's build | P1 |
| TC-R2 | R6 | each | Host runner script through all screens | Unchanged screenshots apart from the intended changes | P1 |
| TC-R3 | | each | Debug screenshots (`shot_req.txt`) on the RSX path | The BMP shows what the TV shows | P2 |
| TC-R4 | | 6 | Every existing flow once: browse, search, details, download, pause and resume, install, settings, theme switch, update check | Works as before | P1 |

### Backward compatibility

| ID | Proves | Steps | Expected | Pri |
|---|---|---|---|---|
| TC-B1 | §4 | Upgrade over a data folder from the current release: config, queue, covers and sized cover cache | Starts and keeps everything; sized cover JPEGs either used or ignored, never errors | P1 |
| TC-B2 | §4 | A data folder with `full_resolution` present | Ignored after phase 6; no error | P3 |
| TC-B3 | §4 | A 720p TV mode (set the PS3 to 720p) | Renders at 1280×720 native, same layout | P2 |

### Production (released package, read-only checks)

There is no server; "production" here is the released `.pkg` on your console after install. Every case below is `prod-safe`: it reads and looks, and leaves nothing behind.

| ID | Steps | Expected |
|---|---|---|
| TC-X1 | Install the release pkg, start, scroll the grid for 30 s | Smooth, sharp, covers present |
| TC-X2 | PS button menu open and close | Works |
| TC-X3 | Quit via ○ | Clean exit |
| TC-X4 | Settings → About shows the new version | Correct version |

## Exit criteria

- **Default flip to the RSX (end of phase 6):** every P1 and P2 case passes on the console. TC-P1, TC-S1 and TC-S2 are each run on 3 separate days, with no open regression.
- **Release:** the exit criteria above, plus TC-X1…X4 on the installed pkg.
- **Phase 8 cleanup:** one release in use with no rollback needed.

## Not tested, and why

- **4K output.** PS3 apps output at most 1080p.
- **Other firmware than Evilnat with Cobra.** It is the only console available. Note it in the release notes.
- **Exact pixel equality between RPCS3 and the console.** RPCS3's filtering differs; the console is the reference.
