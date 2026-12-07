# Baseline, RPCS3 in Docker (2026-12-02)

Build 46069d6 plus the M9/M10 log lines. Docker RPCS3, 1080p, RSX renderer, local test lists (5,479 titles),
the Mac quiet (load average 2-3). RPCS3 emulates the Cell and RSX, so these numbers compare builds with each other;
the console gives the real values.

How to repeat:

```bash
SCRIPT=metrics.script session.sh metrics-base 1080 queue      # the scratch runner around tools/rpcs3-docker.sh run
debugToolChain/run-metrics.py ~/.playwright-mcp/output/rsx-phases-2026-12-01/metrics-base
```

[`metrics.script`](metrics.script): turns on all four regions (3,105 PS3 titles, the biggest tab), holds Down
for 10 s and Up for 10 s, runs four sorts and three searches, steps through every language twice and quits (until
2026-12-03 it resumed the first queued download for 30 s instead of the languages; see
[03-measure-2026-12-03.md](03-measure-2026-12-03.md)).

## Results

| # | Metric | Value | Against the aim |
| --- | --- | --- | --- |
| M1 | Launch to catalogue ready | 0.55-0.68 s (`catalog: N titles`) | under 2 s: met |
| M2 | Quit to leaving | 88-274 ms | under 1 s: met |
| M3 | Frame rate | 46 avg / 35 min browsing (cached covers); 34 avg / 23 min holding Down through 3,105 titles with uncached covers | 60 avg, never below 30: **missed while fast-scrolling uncached** |
| M4 | Main thread busy (10 s windows) | idle 11%, browsing 67-72%, fast scroll over uncached covers 97-100%, downloading 81-86% | the scroll case is the limit |
| M5 | RSX, queued to shown | 3-4 ms average, 65 ms worst | fine |
| M6 | Free XDR | 193 of 209 MB at start; lowest 37 MB here (48 MB in the Europe-only full script); 23-26 MB with the web lists (17,203 titles) | watch: the web catalogue costs about 25 MB more |
| M7 | GDDR3 | textures 51-63 MB + layer cache 38-39 MB at the peak (budget 96 MB) | fine |
| M8 | Lists | launch check one HEAD per list, 0 bytes; a refresh fetches only changed lists | fine |
| M9 | Download | 11.1 MB/s with 4 connections; curl from the same container on one connection 7.3 MB/s | above the plain fetch |
| M10 | Sort, filter, search over 3,105 titles | 1-10 ms per rebuild; press to screen 17-23 ms browsing, 49 ms (worst 201) while scrolling uncached | under 100 ms: met |
| M11 | Package | 12.7 MB: EBOOT 1.9 MB, fonts 10 MB, other assets 0.4 MB | see findings |
| M12 | On disk | 315 MB in the test container: covers 291 MB, lists 7.2 MB, OpenMedia 3.3 MB, logs and info under 0.5 MB | covers dominate |

## Findings, largest first

1. **Fast scrolling over covers not yet cached (F1, M3, M4).** Holding Down through the all-regions list, the UI
   thread is 97-100% busy: per frame 0.7 ms text (82 ms worst), 3.7 ms text measuring (43 ms worst), 2.8 ms image
   lookups (32 ms worst); 92% of the covers asked for are still loading, 1,134 waiting loads were dropped, and the
   pad repeat falls from 54 to 26 rows a second. Cached (Europe only) the same hold stays at 42-46 fps. Candidates:
   measure titles once per item instead of every frame, skip text layout for rows scrolling past, cap image lookups
   per frame.
2. **Fonts (M6, M11).** Every font file is read whole into memory at start, about 10 MB of XDR. Five faces are never
   used by the UI (Noto Serif x4, Noto Sans Mono, Noto Sans Italic: 3.6 MB; Serif and Mono are only glyph
   fallbacks after Sans). The Japanese font is 4.5 MB and only needed for Japanese names. Dropping the unused faces
   (after checking Sans covers what Serif adds) saves 3.6 MB of package and memory; loading Japanese on first use
   would save 4.5 MB of memory for most users.
3. **Web catalogue memory (M6).** 17,203 titles leave 23-26 MB free at the lowest against 37-48 MB with 5,479.
   Paging the catalogue would help here too.
4. **Sort & filter menu draw.** Its first frames took 48 ms, 13.5 ms of it measuring text (74 calls): fine once
   cached, noticeable on opening.

## Not measured yet

- Everything on a real PS3.
- M12 after a full "Cache images & info" run (the container's covers come from many test runs).
- F2-F6 walk-through (queue order and resume after quit, Download Manager hand-off, every setting, all themes at
  720p and 1080p).

## After the four fixes (2026-12-02, commits 87f6741, 65c3029, dd8a5ed)

Same RPCS3 setup and scripts. The "after" runs ran with the Mac's load average at 5-8 (other sessions busy), so
their frame rates are, if anything, low; memory and sizes compare regardless.

| # | Metric | Before | After |
| --- | --- | --- | --- |
| M3 | metrics.script, fps avg / min (whole run) | 33.6 / 23.3 | 36.5 / 26.4 |
| M3 | Held scrolling through 3,105 titles, uncached covers, rows a second | 25.8-40.6 | 61.2-64.0 |
| M4 | Drawing a frame, avg / worst (metrics.script) | 6.6 / 348 ms | 1.2 / 89 ms |
| M4 | Drawing a frame during the cold hold (profile windows) | 29 ms | 1-6 ms |
| M10 | Press to screen during the cold hold | 62-87 ms | 15-20 ms |
| M10 | Sort, filter, search over 3,105 titles | 1-10 ms | 1-5 ms |
| M6 | Fonts read at start | 10.4 MB | 2.5 MB (Japanese 4.5 MB more on its first character) |
| M6 | Catalogue in memory, 17,203 web titles | 25.0 MB (Item 960 bytes) | 11.0 MB (Item 360 bytes) |
| M6 | Lowest free memory, metrics.script (all regions) | 37 MB | 60 MB |
| M6 | Lowest free memory, full.script, local lists | 48 MB | 70 MB |
| M6 | Lowest free memory, full.script, web lists | 26 MB | 58 MB |
| M11 | Package | 13.0 MB | 9.8 MB |
| M1 | Launch to catalogue ready | 0.55-0.68 s | 0.43-0.60 s |
| M2 | Quit | 88-274 ms | 89-235 ms |

Finding 4 (the Sort & filter menu's first frames: 48 ms, 13.5 ms of it measuring text) is gone with fix 1: the
menu now draws in 0.9-1.2 ms on average with 0.1 ms of text measuring. What remains is a single frame of up to 88 ms
right after a sort change, when the grid under the menu draws its new labels once; within the M10 aim.

Still open: M3 on a real PS3 (RPCS3 caps the display at about 30-42 flips a second in this setup), a burst of cover
requests right after a scroll stops, and the next memory costs per title (`rap` as text, the shared url prefix,
about 0.6 MB each with the web lists).
