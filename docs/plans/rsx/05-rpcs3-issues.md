# RPCS3, upstream and tooling issues log

**Status: open log, started 2026-12-06.**
Companion to [04-gpu-drawing-plan.md](04-gpu-drawing-plan.md). Earlier findings come from
[02-development-plan.md](02-development-plan.md) (phase 0) and [01-technical-design.md](01-technical-design.md) §8.

## Purpose

During the RSX work, PKG Manager runs in RPCS3 before the console. Some problems belong to the
emulator, not to the app. This file keeps them apart, so that:

- the app is never bent around an emulator bug without a note saying so;
- each emulator problem is checked against [rpcs3/rpcs3](https://github.com/rpcs3/rpcs3) issues and
  pull requests, then reported or fixed there, in that repository, as separate work.

## What counts as an RPCS3 issue

An entry belongs here when one of these holds:

1. **RPCS3 is wrong:** the app behaves correctly on the console (or the console's behaviour is
   documented) and RPCS3 does something else. Examples: a crash, a wrong picture, a hang.
2. **RPCS3 is too lenient:** RPCS3 accepts what the console rejects, so a console-freezing bug
   passes the emulator. For an RSX renderer this is the dangerous kind.
3. **RPCS3 is missing something:** an HLE function is a stub (`todo`) that the app relies on.

It does **not** belong here when:
- the console also fails (that is our bug, or a PSL1GHT bug);
- the cause is the Docker set-up rather than RPCS3 (llvmpipe's software Vulkan, CPU caps in the
  container);
- the difference is by design (emulated timings).

Those go into the "Not RPCS3 issues" table, so nobody reports them by mistake. When one is a bug or
limitation in another open-source project or in our tooling, it also gets an `UP-n` entry in
"Upstream and tooling issues" at the end, to be addressed later.

## Process for each issue

1. **Write the entry** below with the next id (`RP-n`): what we saw, on which build and RPCS3
   version, and what the console does. If the console was not tried, say so: the status is then
   `needs console`.
2. **Find RPCS3's code path** when it can be found (`gh search code "<log text>" --repo rpcs3/rpcs3`,
   then read the file), and link the file and function.
3. **Search issues and pull requests**, open and closed, with the log text and two or three
   descriptive queries. Record the queries and the date, so a later search can repeat them:
   ```bash
   gh search issues "<query>" --repo rpcs3/rpcs3 --include-prs --limit 10
   ```
4. **Classify:**
   - `known`: an issue or PR covers it. Link it, and add our case only if it adds something.
   - `new`: nothing covers it.
   - `not RPCS3`: move the entry to the table at the end.
5. **Decide the action:**
   - `report`: open an issue with a minimal reproduction;
   - `fix`: a pull request in rpcs3/rpcs3, on a branch of a fork, as separate work;
   - `note`: record only (low value, or by design).
6. **Before anything is posted to GitHub**, the owner approves the text. Nothing is filed
   automatically. The issue or PR link then goes into the entry.
7. **In our code:** a workaround for an RPCS3-only problem gets its own commit that names the entry
   (`RP-n`) in the message. It is removed once RPCS3 has a release with the fix.

### Entry template

```markdown
### RP-n: <short title>

- **Seen:** <date>, PKG Manager <version or commit>, RPCS3 <version> (<Docker or macOS>), <resolution>.
- **RPCS3 does:** ...
- **Console does:** ... (or: not tried)
- **RPCS3 code:** <file>, <function> (link)
- **Search (<date>):** "<query>", "<query>" → <results, or none>
- **Status:** new | known (#nnnn) | needs console | reported (#nnnn) | fixed in <version>
- **Action:** report | fix | note, and why
- **Workaround in PKG Manager:** none | <commit>
- **Reproduction:** <steps or a minimal PSL1GHT sample>
```

## Summary

| Id | Title | Kind | Status | Action |
|---|---|---|---|---|
| RP-1 | `cellGcmSetGraphicsHandler` is a stub: RSX faults never reach the app | missing | new | report, then fix |
| RP-2 | `NV4097_GET_REPORT` with an invalid type is logged and executed; the console faults | too lenient | new | report (with RP-1) |
| RP-3 | A garbage report offset kills RPCS3's RSX thread | wrong (behaviour unknown on console) | known message, needs console | note |
| RP-4 | Linear filtering of 1:1 textures differs slightly from the console | wrong (unmeasured) | needs console | note |
| RP-5 | Starting a game from RPCS3's XMB can end in a black screen | wrong (not our app) | needs reproduction | note |
| RP-6 | Fragment programs with fp16 (`H`) registers may run at full precision | wrong (unmeasured) | known, needs console | note |

## Entries

### RP-1: `cellGcmSetGraphicsHandler` is a stub, so RSX faults never reach the app

- **Seen:** 2026-12-01 to 12-04, RSX phase 0 to 2, RPCS3 0.0.44 (macOS and Docker), 720p and 1080p.
- **RPCS3 does:** accepts the handler and logs `todo`. A faulting command stream is logged at most
  (see RP-2), and the app is never told. The app's `on_graphics_exception`
  ([rsx_renderer.cpp](../../../source/platform/rsx_renderer.cpp)) never runs in RPCS3.
- **Console does:** calls the handler with the fault value (0x106 for the bad report type), and the
  RSX stops. The app's log then names the fault (`rsx: GRAPHICS EXCEPTION`).
- **RPCS3 code:** [`rpcs3/Emu/Cell/Modules/cellGcmSys.cpp`](https://github.com/rpcs3/rpcs3/blob/master/rpcs3/Emu/Cell/Modules/cellGcmSys.cpp),
  `cellGcmSetGraphicsHandler`: `cellGcmSys.todo(...)`, nothing stored.
- **Search (2026-12-06):** "cellGcmSetGraphicsHandler", "graphics exception handler",
  "graphics exception", "rsx exception" (issues and PRs). Results:
  - only unrelated game crashes, and #13082 "rsx: Fix exceptions" (merged 2022, about host
    exceptions in RSX code, not guest faults);
  - nothing about delivering RSX faults to the guest.
- **Status:** new.
- **Action:** report as a missing feature, then propose a fix. Store the handler, and call it on
  the faults RPCS3 already detects (bad report type, bad method, out-of-range report offset). This
  is the change that would let RPCS3 catch the console-freeze class of bugs that D15 worries about,
  for every homebrew RSX renderer. It needs care: games install the handler too, and must not
  start getting calls for faults that are only emulator imprecision. So the first version could be
  behind a config option ("Report RSX faults to the application").
- **Workaround in PKG Manager:** `rsx_check` in debug builds plays this role
  ([rsx_check.h](../../../source/platform/rsx_check.h)).
- **Reproduction:** a PSL1GHT sample that installs `gcmSetGraphicsHandler`, then issues
  `NV4097_GET_REPORT` with type 0x10 (`rsxSetTimeStamp`). On the console the handler runs with
  0x106; in RPCS3 it never runs.

### RP-2: `NV4097_GET_REPORT` with an invalid type is executed; the console faults

- **Seen:** 2026-12-01, phase 0 run 2, RPCS3 0.0.44, 720p.
- **RPCS3 does:** logs `NV4097_GET_REPORT: Bad type 16` and writes a timer value into the report
  anyway. Drawing goes on.
- **Console does:** raises graphics exception 0x106 at the first such report, and the RSX stops for
  good (diagnostic stage 9, 2026-12-01). The first phase 0 build froze at its first frame on the
  console for this reason, while it ran in RPCS3.
- **RPCS3 code:** [`rpcs3/Emu/RSX/NV47/HW/nv4097.cpp`](https://github.com/rpcs3/rpcs3/blob/master/rpcs3/Emu/RSX/NV47/HW/nv4097.cpp),
  `get_report`: the `default:` branch logs and writes the report.
- **Search (2026-12-06):** "GET_REPORT Bad type", "Bad type", "report type", "NV4097_GET_REPORT".
  Results:
  - game issues about ZCULL reports and report offsets (#19010 open, #19733, #14688, #1950 closed);
  - none about invalid types being accepted.
- **Status:** new.
- **Action:** report together with RP-1. Alone it is low value: games do not send bad types, and
  stopping RPCS3's RSX would only turn a warning into a hang. With RP-1 it becomes "call the
  graphics handler".
- **Workaround in PKG Manager:** none needed. The app no longer uses `rsxSetTimeStamp`
  (design §8 rule 17), and `rsx_check` flags report types (rule 29).

### RP-3: a garbage report offset kills RPCS3's RSX thread

- **Seen:** 2026-12-01, phase 0 run 1, RPCS3 0.0.44, after about 17 s.
  `Local RSX REPORT offset out of range`, offset 0x41808.
- **RPCS3 does:** a fatal error in the RSX thread; emulation stops.
- **Console does:** not tried with this offset. The cause was ours (PSL1GHT's `rsxSetTimeStamp`
  writes its argument at +8, so the RSX read a stale command word as the offset), and it was fixed
  before a console run.
- **RPCS3 code:** `util::get_report_data_impl`, called from `get_report` in `nv4097.cpp`.
- **Search (2026-12-06):** "Local RSX REPORT offset out of range". Results: game reports with the
  same message, all closed (#19733 The Saboteur, #12698 and #8100 WipeOut HD, #9021 God of War III).
  The message is known; its handling for bad input is not discussed.
- **Status:** known message, needs console.
- **Action:** note. Whether "fatal" is wrong depends on what the console does with an
  out-of-range report offset, which we have not tried and should not try casually (a hard freeze
  needs the power button). If RP-1 is fixed, this case could raise the handler instead.

### RP-4: linear filtering of 1:1 textures differs slightly from the console

- **Seen:** 2026-12-02, RSX phase 2. RPCS3 frames against the CPU path in RPCS3: PSNR 42.5 dB
  (design §8 rule 39). The test plan treats the console as the reference.
- **RPCS3 does:** small differences from the CPU picture when a linear A8R8G8B8 texture is drawn one
  texel per pixel with LINEAR filtering.
- **Console does:** not measured with a pixel diff yet.
- **Search:** not done; there is nothing to report until the console numbers exist.
- **Status:** needs console.
- **Action:** note. Step 1 of the GPU drawing plan draws every atlas sprite 1:1, so compare an RPCS3
  screenshot and a console screenshot of the same screen then. Report only if the console matches
  the CPU picture and RPCS3 does not.
- **Also magnified textures (2026-12-06):** step 5 draws the backdrop as a 32 × 18 texture magnified 40 to 60
  times. On the desktop and in RPCS3 it matches the CPU bake within 3/255; the console's filter weights (sub-texel
  precision) are unknown. Compare the details screen's backdrop on the console with `renderer_cpu`; banding in
  steps of 1/16 or 1/64 of a texel would show the console's precision.

### RP-5: starting a game from RPCS3's XMB can end in a black screen

- **Seen:** while writing [PLAY-ON-RPCS3.md](../../PLAY-ON-RPCS3.md) (RPCS3 0.0.44, macOS). Not PKG
  Manager itself: it concerns games it installs.
- **RPCS3 does:** sometimes a black screen when a game starts from the emulated XMB; RPCS3 must be
  restarted.
- **Console does:** starts the game.
- **Search (2026-12-06):** "boot game from VSH black screen", "launch game from XMB black screen":
  nothing.
- **Status:** needs reproduction (which game, which steps, log).
- **Action:** note. Outside the RSX work; report only with a reproduction.

### RP-6: fragment programs with fp16 registers may run at full precision

- **Seen:** 2026-12-06, step 4 of the GPU drawing plan. `cgcomp` compiles with `-fastprecision`, and the first
  `shape.fpo` computed the signed distance in fp16 (`H`) registers (`cgcomp -f -d`). At fp16 a length near 150 px
  is accurate to 0.125 px, up to about 32/255 on a large rounded corner. RPCS3 showed no such error.
- **RPCS3 does:** the RSX's half-precision registers are emulated with the host GPU's floats; how closely F32 to
  F16 quantisation is reproduced depends on RPCS3's version and the Shader Precision setting.
- **Console does:** fp16 arithmetic in `H` registers (not measured for this program).
- **Search (2026-12-06):** "precision", "half precision fragment": PR
  [rpcs3/rpcs3#20078](https://github.com/rpcs3/rpcs3/pull/20078) (rsx/fp: reproduce RSX floating point precision,
  merged 2026-11-14, after the 0.0.44 build the Docker image runs; edge cases depend on Shader Precision
  Ultra/High/Low), issue rpcs3/rpcs3#19870 (half round trips on macOS) and rpcs3/rpcs3#19293. Known upstream.
- **Status:** known, needs console.
- **Action:** note, no workaround needed: `shape` and `textured_rounded` are compiled with `-Wcg,-nofastprecision`
  (`SHADER_FULL_PRECISION` in `Makefile.ps3`), which is correct on the console. RPCS3 pictures cannot show a
  precision bug in a shader, so check every new shader's `cgcomp -d` dump for `H` registers. Why `cgcomp` produces fp16 code: [UP-7](#up-7-cgcomp-always-passes--fastprecision-psl1ght).

## Not RPCS3 issues

Recorded so they are not reported by mistake.

| Finding | Why it is not an RPCS3 issue |
|---|---|
| `rsxSetTimeStamp` writes its argument at +8 instead of +4 | A PSL1GHT bug: tracked as UP-2 below. |
| RSX timestamps in RPCS3 are tens of µs for 4,000 quads | By design: emulator time, not GPU cost (rule 19). |
| Linear textures with a pitch that is not a multiple of 64 draw fine | The console drew pitch 1200 too (diagnostic stage 7), so RPCS3 matches. We still keep pitch a multiple of 64 (rule 21). |
| Fewer flips per 10 s with many draw calls in Docker | llvmpipe's software Vulkan in the container (rule 41), not RPCS3. |
| 1080p flips stay at about 260 per 10 s with 7 to 10 draws a list (step 2 of the GPU drawing plan, 2026-12-06; 720p is at the 300 cap) | Most likely llvmpipe filling 2.25 times the pixels of 720p in the container, not RPCS3: the draw-call count no longer changes it (112 draws: 251; 8 draws: 260). Measure on the console before suspecting anything else. Step 3 (2026-12-06), frame limit 60 and 8 CPUs: 720p flips 600 per 10 s, 1080p 546 (521 to 583) with the UI drawing under 7 ms a frame, so the display, not the app, holds 1080p under 60 in Docker. |
| Flips per 10 s lower while the Mac is busy (S13: 278, 170) | Most likely load on the host during those runs (S13 in [SMOKE-TESTS.md](../../SMOKE-TESTS.md) expects ~299); re-check on an idle Mac before suspecting anything else. |

## Upstream and tooling issues (UP-n)

Problems that are neither ours nor RPCS3's: they belong to another open-source project (PSL1GHT,
the ps3toolchain, Mesa, SDL) or to our build and test tooling. They are kept here so they are
addressed later, each in its own repository or in our tools, as separate work.

The process is the same as for `RP-n`: an entry with what was seen and what the console does, a
search of that project's issues and pull requests (queries and date recorded), a status (`known`,
`new`, `open PR`, `fixed in <version>`, `limitation`), an action (`report`, `fix`, `note`), and
nothing posted without the owner's approval. A workaround in PKG Manager names its `UP-n` in the
commit message.

### Summary

| Id | Project | Title | Status | Action |
|---|---|---|---|---|
| UP-1 | PSL1GHT | RSX freeze with GCC 11+: no clobbers in `rsxContextCallback` | open PR ps3dev/PSL1GHT#176 (ours) | follow the PR; stay on GCC 7 until it lands |
| UP-2 | PSL1GHT | `rsxSetTimeStamp` writes its argument at +8 instead of +4 | known (#172, #173 closed unmerged) | fix, with console proof |
| UP-3 | PSL1GHT | `rsxSetTransferData` loops forever on unsigned pitches | new | report, then fix |
| UP-4 | PSL1GHT | `rsxVertexProgramGetAttribIndex` is declared but missing from the library | new | report, then fix |
| UP-5 | Tooling | NVIDIA Cg compiler runs only on x86, so shaders cannot build natively on the Mac | limitation | note |
| UP-6 | Tooling | RPCS3 in Docker renders with llvmpipe: draw calls and 1080p fill rate are emulator costs | limitation | note |
| UP-7 | PSL1GHT | `cgcomp` always passes `-fastprecision`: fragment maths may run in fp16 registers | new (by design upstream) | note; per-shader `-nofastprecision` |

### UP-1: RSX freeze with GCC 11+ (PSL1GHT)

- **Seen:** 2026-12-06. Apps built with the GCC 13 ps3toolchain freeze once the RSX command buffer
  wraps; the stock `samples/graphics/rsxtest` too, on the console and in RPCS3.
- **Cause:** `rsxContextCallback` in `ppu/include/rsx/rsx_function_macros.h` has no "memory" clobber,
  so GCC 11+ keeps a stale `context->current` across the wrap callback.
- **Search (2026-12-06):** "clobber" in ps3dev/PSL1GHT → #176 (ours, open), #173 and #172 (closed
  unmerged, they touched the same area), #68 (merged 2017, GCC 7 fix).
- **Status:** open PR [ps3dev/PSL1GHT#176](https://github.com/ps3dev/PSL1GHT/pull/176), confirmed on
  the console.
- **Action:** follow the PR. PKG Manager stays on GCC 7 (ps3toolchain nightly-2026-07-24) until it
  lands; moving to GCC 13 also needs a small `std::thread` guard in
  `source/platform/ps3_std_thread.h`.

### UP-2: `rsxSetTimeStamp` writes its argument at +8 instead of +4 (PSL1GHT)

- **Seen:** 2026-12-01, RSX phase 0 (design §8 rule 17). The argument lands one word late, so the
  RSX reads a stale command word as the report offset. In RPCS3 this killed the RSX thread after a
  command-buffer wrap (RP-3). On the console the timestamp report (type 0x10) raised graphics
  exception 0x106 and the RSX stopped (RP-2).
- **Search (2026-12-06):** "rsxSetTimeStamp", "timestamp", "GET_REPORT" in ps3dev/PSL1GHT: no issue.
  The bug was listed in [#172](https://github.com/ps3dev/PSL1GHT/pull/172) and
  [#173](https://github.com/ps3dev/PSL1GHT/pull/173) ("SetTimeStamp was writing to current[1]
  instead of [2]"). Both were closed unmerged. The maintainers asked for proof on hardware and a
  human-written description (the project's AI policy), and suspected an RPCS3 bug.
- **Status:** known, unfixed.
- **Action:** fix, with the console evidence we already have (diagnostic stage 9: exception 0x106 at
  the first timestamp). A separate PR from UP-1, in the same style: a description written by the
  owner and a hardware video or log.
- **Workaround in PKG Manager:** none needed. The app uses backend labels for timing and never calls
  `rsxSetTimeStamp`.

### UP-3: `rsxSetTransferData` loops forever on unsigned pitches (PSL1GHT)

- **Seen:** 2026-11, before the RSX renderer (design §1, `rsxutil.cpp`, §8 rule 4).
- **Search (2026-12-06):** "rsxSetTransferData", "TransferData" in ps3dev/PSL1GHT issues and PRs:
  nothing.
- **Status:** new.
- **Action:** report, then fix. First reproduce it in a minimal sample, and write down the exact
  pitch values and the loop in the helper (the details were not kept when it was found).
- **Workaround in PKG Manager:** uses `rsxSetTransferImage` and the scaled blit instead.

### UP-4: `rsxVertexProgramGetAttribIndex` is declared but missing (PSL1GHT)

- **Seen:** RSX phase 0 (design §8 rule 18): declared in the headers, but linking fails because
  `librsx` does not define it.
- **Search (2026-12-06):** "rsxVertexProgramGetAttribIndex", "GetAttribIndex" in issues and PRs:
  nothing.
- **Status:** new.
- **Action:** report, then fix (implement it, or remove the declaration). Small and low risk; a good
  first PR alongside UP-2.
- **Workaround in PKG Manager:** `rsxVertexProgramGetAttrib(...)->index`.

### UP-5: Cg compiler only on x86 (tooling)

- NVIDIA's Cg Toolkit 3.1 is abandoned and exists only for x86. Shaders are compiled in the Docker
  image under x86 emulation, and the compiled `.vpo`/`.fpo` files are committed with
  `SOURCES.sha256` (DEVELOPMENT.md, "The RSX shaders").
- **Status:** limitation, nothing upstream to fix.
- **Action:** note. Revisit if shader work grows (step 4 onward): options are a native
  `cgcomp`-compatible compiler, or keeping Docker for shaders only, as now.

### UP-6: llvmpipe in the RPCS3 Docker image (tooling)

- RPCS3 in Docker has no GPU on macOS and renders with Mesa's llvmpipe. Draw calls (§8 rule 41) and
  1080p fill rate cost emulator time: 1080p flips at about 260 per 10 s with 8 draws a list, and
  the display, not the app, holds 1080p under 60 fps (steps 2 and 3, "Not RPCS3 issues" above).
- **Arcade at 1080p (2026-12-06, step 6):** 349 flips per 10 s (327 to 386) against about 500 in the Modern theme on
  the same day, with a draw stage under 4.2 ms and 11 draws a list: Arcade lists carry about 900 quads (scanlines over
  the list, the background grid), so llvmpipe fills more pixels. The desktop draws the same lists at 58 to 59 fps while
  moving. Console check: §11 B3 of the plan.
- **Status:** limitation of the test set-up, not a bug in Mesa or RPCS3.
- **Action:** note. Performance verdicts come from the console. The native RPCS3.app on the Mac uses
  the GPU, and can serve as a second opinion when the owner runs it.

### UP-7: `cgcomp` always passes `-fastprecision` (PSL1GHT)

- **Seen:** 2026-12-06, step 4 of the GPU drawing plan. `tools/cgcomp/source/main.cpp` passes
  `-O3 -fastmath -fastprecision -unroll count=8 -ifcvt all` to every compile, before the user's
  `-Wcg` arguments. With `-fastprecision` the first `shape.fpo` computed its signed distance in fp16
  (`H`) registers (`cgcomp -f -d`): accurate to 0.125 px near 150 px, up to about 32/255 on large
  rounded corners on the console. `#pragma optionNV(fastprecision off)` in the shader had no effect;
  `-Wcg,-nofastprecision` on the command line does (all `R` registers).
- **Also seen in the same function:** `memset(argv, 0, numArgs)` clears `numArgs` bytes, not
  `numArgs` pointers, so whether the argument list ends in `NULL` depends on the allocation when
  extra `-Wcg` arguments are given. It worked in every build here; not reported.
- **Console does:** runs `H` registers at fp16, as compiled (RPCS3 may not: [RP-6](#rp-6-fragment-programs-with-fp16-registers-may-run-at-full-precision)).
- **Search (2026-12-06), ps3dev/PSL1GHT issues and PRs:** "fastprecision", "precision": nothing;
  "cgcomp": #152 (open, `-O3` changes nothing in the output), #113, #121, PRs #85, #88, #156: none
  about precision. New.
- **Status:** new; the default is a reasonable choice for colour shaders, so not a bug as such.
- **Action:** note. PKG Manager compiles precision-sensitive shaders with `-Wcg,-nofastprecision`
  (`SHADER_FULL_PRECISION` in `Makefile.ps3`). A documentation note or the `memset` fix could go
  upstream later, with the owner's approval.
