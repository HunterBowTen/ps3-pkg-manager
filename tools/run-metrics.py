#!/usr/bin/env python3
import json
import re
import sys
from pathlib import Path


def nums(pattern, text, cast=float):
    return [tuple(cast(g) for g in m.groups()) for m in re.finditer(pattern, text)]


def metrics(run: Path) -> dict:
    out = {"run": run.name}
    runner = Path(str(run) + ".txt")
    if runner.exists():
        t = runner.read_text(errors="replace")
        m = re.search(r"run: script ([^\s,]+)", t)
        out["script"] = m.group(1) if m else "?"
        m = re.search(r"installed EBOOT\.BIN \(\w+, (\d+) bytes\)", t)
        if m:
            out["eboot_kb"] = round(int(m.group(1)) / 1024)
        m = re.search(r"flags: (\S+)", t)
        if m:
            out["flags"] = m.group(1)
    log = run / "logs" / "pkg-manager.log"
    if not log.exists():
        return out
    t = log.read_text(errors="replace")

    m = re.search(r"^\[\s*([\d.]+)\] catalog: \d+ titles$", t, re.M)
    if m:
        out["ready_s"] = round(float(m.group(1)), 2)
    quit_lines = nums(r"(?m)^\[\s*([\d.]+)\] quit: ", t)
    leave = nums(r"(?m)^\[\s*([\d.]+)\] quit: leaving", t)
    if quit_lines and leave:
        out["quit_ms"] = round((leave[-1][0] - quit_lines[0][0]) * 1000)

    disp = nums(r"display: (\d+) flips in 10 s, longest (\d+) ms; free memory (\d+) MB of (\d+) MB", t, int)
    if disp:
        flips = [d[0] for d in disp]
        out["fps_avg"] = round(sum(flips) / len(flips) / 10, 1)
        out["fps_min"] = round(min(flips) / 10, 1)
        out["longest_ms"] = max(d[1] for d in disp)
        out["free_min_mb"] = f"{min(d[2] for d in disp)}/{disp[0][3]}"

    ppu = nums(r"PPU per frame avg ([\d.]+) ms, max ([\d.]+) ms", t)
    if ppu:
        out["ppu_ms"] = f"{sum(p[0] for p in ppu) / len(ppu):.2f}/{max(p[1] for p in ppu):.1f}"
    gpu = nums(r"queued -> frame label avg ([\d.]+) ms, max ([\d.]+) ms", t)
    if gpu:
        out["gpu_ms"] = f"{sum(g[0] for g in gpu) / len(gpu):.2f}/{max(g[1] for g in gpu):.0f}"
    draw = nums(r"draw ([\d.]+)/([\d.]+) ms, show", t)
    if draw:
        out["draw_ms"] = f"{sum(d[0] for d in draw) / len(draw):.2f}/{max(d[1] for d in draw):.0f}"

    tex = nums(r"textures \d+ \((\d+) MB\)", t, int)
    cache = nums(r"cache \d+ layers, (\d+) MB", t, int)
    if tex or cache:
        out["tex_mb"] = f"{max((x[0] for x in tex), default=0)}+{max((x[0] for x in cache), default=0)}"

    busy = nums(r"main thread: busy (\d+)% of the last 10 s", t, int)
    if busy:
        out["busy_max"] = f"{max(b[0] for b in busy)}%"
    order = nums(r"grid: \S+ ordered: (\d+) of \d+ titles in (\d+) ms", t, int)
    if order:
        out["order_ms"] = f"{max(o[1] for o in order)} ({max(o[0] for o in order)} titles)"
    dl = nums(r"downloads: \S+ attempt: \d+ KB in \d+ ms, (\d+) KB/s", t, int)
    if dl:
        out["dl_kbs"] = ",".join(str(d[0]) for d in dl)

    http = re.findall(r"HTTP GET .*?\((\d+) ms(?:, (\d+) bytes)?\)", t)
    out["http"] = f"{len(http)} req, {sum(int(b) for _, b in http if b) // 1024} KB"
    return out


COLUMNS = ["run", "script", "flags", "eboot_kb", "ready_s", "quit_ms", "fps_avg", "fps_min", "longest_ms",
           "ppu_ms", "draw_ms", "busy_max", "gpu_ms", "free_min_mb", "tex_mb", "order_ms", "dl_kbs", "http"]


def main(argv):
    as_json = "--json" in argv
    rows = [metrics(Path(a).expanduser()) for a in argv if a != "--json"]
    if as_json:
        for r in rows:
            print(json.dumps(r))
        return
    cols = [c for c in COLUMNS if any(c in r for r in rows)]
    table = [[str(r.get(c, "-")) for c in cols] for r in rows]
    widths = [max(len(c), *(len(row[i]) for row in table)) for i, c in enumerate(cols)]
    print("  ".join(c.ljust(w) for c, w in zip(cols, widths)))
    for row in table:
        print("  ".join(v.ljust(w) for v, w in zip(row, widths)))


if __name__ == "__main__":
    main(sys.argv[1:])
