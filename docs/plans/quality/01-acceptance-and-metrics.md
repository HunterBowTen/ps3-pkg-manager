# Acceptance checklist and performance metrics

**Status: done (2026-12-04).** F1-F6 checked and the metrics measured.

History:
Status (2026-12-02): **first baseline taken in RPCS3 (Docker)**, see [02-baseline.md](02-baseline.md). The log now
carries M9 and M10; `debugToolChain/run-metrics.py` reads M1-M11 from a run. Real-PS3 values and the F1-F6 walk-through
are still to do.

The app runs on old hardware (PS3: 256 MB XDR + 256 MB GDDR3, Cell PPU, RSX), so resource use matters as much
as features. Every item below must pass before a release, and every metric gets a target and a measured value.

## 1. Functional checklist

| # | Area | Must hold | Notes |
| --- | --- | --- | --- |
| F1 | Fast scrolling | Holding a direction through a large tab stays at 30-60 fps; content and covers already in the cache appear at once (no placeholder flash). | Measure on the PS3, not only the desktop build. |
| F2 | Download queue | Several downloads queue and run in order; quitting the app mid-download and opening it again resumes from where it stopped. Quitting is fast even with a running download. | Check console and USB destinations. |
| F3 | Hand-off to Download Manager | A queued or running download can be moved to the PS3's own Download Manager (background mode). | May need more work: confirm what exists today first. |
| F4 | Settings | Every setting switches and takes effect (theme, language, regions, cache options, destinations, etc.), and is kept after a restart. | List every config.json key and test each. |
| F5 | Filter, sort, search | Every filter, sort and search is correct and fast on the biggest tab (about 17,500 titles). | Correctness against a reference list; latency per action. |
| F6 | UI/UX | Smooth, consistent, modern console look: eased transitions, no tearing or jumps, readable from a sofa. | Check 720p and 1080p, all themes. |

## 2. Metrics

For each metric: define the ideal target, measure today's value on real hardware, then track it per release.
Targets marked `TBD` are set after the first baseline.

| # | Metric | How to measure | Target | Baseline (now) |
| --- | --- | --- | --- | --- |
| M1 | Cold start: launch to first interactive frame | Timestamp at `main` and at first presented frame, logged | TBD (aim: under 2 s) | 0.55-0.68 s to the catalogue (RPCS3) |
| M2 | Quit time: exit pressed to back in XMB | Timestamp at exit request and after cleanup | TBD (aim: under 1 s) | 88-274 ms (RPCS3) |
| M3 | Frame rate while scrolling (avg and 1% low) | Per-frame time log during a scripted scroll through the biggest tab | 60 fps avg, never below 30 | 46 avg / 35 min (Europe, cached covers); 34 avg / 23 min holding Down through 3,105 titles with covers not cached |
| M4 | PPU (CPU) load idle / scrolling / downloading | Frame-time split (update vs. draw vs. wait), thread timings | TBD | main thread 11% idle, 67-72% browsing, 97-100% fast scrolling over uncached covers; 81-86% while downloading |
| M5 | RSX (GPU) time per frame | RSX timestamps / frame-time split | TBD | 3-4 ms queued to shown on average, 65 ms worst |
| M6 | Main memory (XDR) peak and steady | Allocator high-water mark, `sys_memory_get_user_memory_size` | TBD | 193 MB free of 209 at start; 37-48 MB at the lowest (local lists), 23-26 MB (web lists, 17,203 titles) |
| M7 | Video memory (GDDR3) peak | Texture/cache allocator totals | TBD | textures 51-63 MB + layer cache 38-39 MB at the peak (RSX budget 96 MB) |
| M8 | Network: bytes and requests per action | Counters in the HTTP layer (catalogue load, opening a game page, scroll with cold cache) | TBD | launch check: 1 HEAD per list, 0 bytes; refresh: only changed lists (others 304) |
| M9 | Download throughput vs. raw link speed | Same file through the app and a plain HTTP fetch | TBD (aim: within 10%) | 11.1 MB/s with 4 connections against 7.3 MB/s for curl on one connection, same server and container |
| M10 | Filter / sort / search latency on the biggest tab | Time from input to updated list | TBD (aim: one frame or under 100 ms) | 1-10 ms per sort, filter or search over 3,105 titles; 49 ms average from press to screen while scrolling uncached |
| M11 | Package size (.pkg) | Size of the release PKG, split by binary and assets | TBD, never grows without a reason | 12.7 MB PKG: EBOOT 1.9 MB, fonts 10 MB (3.6 MB of them never used), other assets 0.4 MB |
| M12 | On-disk footprint after use | App data + caches after a full "Cache images & info" | Known and shown to the user | 315 MB in the test container: covers 291 MB, lists 7.2 MB, OpenMedia 3.3 MB |

## 3. Work to do when this starts

1. Add a lightweight metrics layer (timestamps, counters, memory high-water marks) that can be switched on in a debug
   build or setting and writes to a log file, with near-zero cost when off.
2. Record a baseline for M1-M12 on a real PS3 (and RPCS3 for comparison), and keep it in this folder.
3. Set the targets from the baseline, then fix the largest gaps first.
4. Walk the F1-F6 checklist on the console; file each failure as its own fix.
5. Add a size check to the release build (M11) so package growth is visible in every build.
