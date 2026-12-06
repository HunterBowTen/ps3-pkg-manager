# RPCS3 in Docker, for agents

`tools/rpcs3-docker.sh` runs PKG Manager in RPCS3 inside a container
([linuxserver/rpcs3](https://docs.linuxserver.io/images/docker-rpcs3/)), so an agent can boot,
drive, screenshot and log the app from the command line without touching anyone's desktop. Nothing
goes to the Mac's screen: the emulator draws into a virtual X display (Xvfb, 1280x720) inside the
container.

The native RPCS3 app on the Mac is only read, once, to seed the container: the firmware
(`dev_flash`) and the installed game folder `dev_hdd0/game/PKG228000`.

## Quick start

Docker commands need the Claude Code sandbox off (`dangerouslyDisableSandbox: true`).

```sh
tools/rpcs3-docker.sh run                  # up, install build/ps3/out/EBOOT.BIN, boot, smoke.script,
                                           # quit, logs, verdict; exit code 0 = pass
tools/rpcs3-docker.sh run --flag renderer_cpu --out /tmp/cpu-run
tools/rpcs3-docker.sh run --script my.script --eboot path/to/EBOOT.BIN
tools/rpcs3-docker.sh run --res 1080       # the PS3 in 1080p (default 720p; RPCS3_RES for `up`)
tools/rpcs3-docker.sh run --fps 60         # frame limit 60 (default 30; RPCS3_FPS for `up`)
tools/rpcs3-docker.sh down                 # remove the container; the volume (and the compile cache) stays
```

`run` writes into `$OUT` (default `~/.playwright-mcp/output/rpcs3-docker-<date>/run-<time>/`):
the screenshots, `logs/` (`pkg-manager.log`, `RPCS3.log`, `TTY.log`, RPCS3's stdout, the log of the
boot before), `run.txt` (what the script printed) and `verdict.txt`:

```
verdict: PASS
boot: 13 s to the first display line (app clock at that line: 10.18 s)
flips: 5 lines, min 599, avg 600, max 601 flips per 10 s (0 with 0)
app left cleanly: yes
  [ 58.220] quit: closing the screens ... [ 58.275] quit: leaving
```

Exit codes: 0 pass; 1 the app failed (an `expect` never matched, the emulator died or was killed
for memory, a 10 s window with 0 flips, the app never left); 2 usage or setup error; 3 a hang or a
timeout (the emulator was killed).

## Step by step

```sh
tools/rpcs3-docker.sh up                       # start or check the container (idempotent)
tools/rpcs3-docker.sh install [EBOOT] [--flag renderer_cpu] [--fresh]
tools/rpcs3-docker.sh boot [--wait 300]        # returns once the app logs its first "display:" line
tools/rpcs3-docker.sh keys down*5 right*2 cross
tools/rpcs3-docker.sh shot /tmp/a.png
tools/rpcs3-docker.sh log -n 20                # app log; --rpcs3, --tty, --stdout for RPCS3's
tools/rpcs3-docker.sh status                   # container health, memory, emulator, FPS, last log line
tools/rpcs3-docker.sh logs /tmp/logs           # copy every log out
tools/rpcs3-docker.sh stop                     # TERM, then KILL after 8 s
tools/rpcs3-docker.sh down [--volume]          # --volume also deletes the seeded data and caches
```

- `install` copies the EBOOT into the game folder and checks its SHA-256 inside the container.
  Flag files given with `--flag` are created in `USRDIR/data/`; flags set by an earlier `install`
  and not named again are removed, so each install states the whole flag set. `--fresh` copies
  the game folder from the native RPCS3 again (resets the app's data: config, caches, queue).
  The EBOOT, the translations (`assets/i18n`) and the Mood piece (`assets/music`) are copied from the repo; other
  assets are not: the game folder keeps the assets of the package installed
  in the native RPCS3. Install a fresh `PKGManager.pkg` there and use `--fresh` when assets change.
- `boot` always stops a running emulator first, archives the previous app log as
  `pkg-manager.before-boot.log`, starts `rpcs3 --no-gui EBOOT.BIN` and waits for the app's first
  `display: N flips in 10 s` line. It fails at once if RPCS3 dies (and says so when the 4 GB cap
  killed it), and stops it after `--wait` seconds without a display line (exit 3).
- `keys`: `cross circle square triangle start select ps l1 r1 l2 r2 l3 r3 up down left right`, or
  any X keysym; `Key*N` repeats. Each key is held 120 ms and keys are 350 ms apart: the app reads
  the pad once a frame, and an instant tap is often missed.

## Scripts

`run --script FILE` runs one step a line (see `smoke.script`):

| Step | Does |
| --- | --- |
| `wait <seconds>` | sleep |
| `keys <key...>` | pad keys, as above |
| `hold <key> <ms>` | hold one key |
| `shot <name>` | screenshot to `<out>/<name>.png` |
| `expect <regex> [seconds]` | wait (default 20 s) for an app-log line matching the extended regex, written after the last `keys`/`hold` |
| `alive` | fail now if the emulator has stopped |

Every step but `expect` first checks that the emulator still runs. After the script, a quit the
app logged (`quit: leaving`) is waited for; whatever still runs is stopped; logs are always
collected, pass or fail.

## Watching it

The container streams its desktop at `https://localhost:3301` (self-signed certificate; HTTP on
3300 is meant for a reverse proxy only). Both ports listen on 127.0.0.1 only: the web desktop has
no password and a root terminal. Watching does not disturb a run, but clicking or typing in it
does: the game window takes the keys. Ports: `RPCS3_HTTP_PORT`, `RPCS3_HTTPS_PORT`.

## How it is set up, and why

| Choice | Why |
| --- | --- |
| Native arm64 image | linuxserver/rpcs3 publishes arm64; no Rosetta or qemu. Same RPCS3 as the Mac app (0.0.44). |
| `PIXELFLUX_WAYLAND=false` | the image's X11 mode (Xvfb on `:1`) instead of labwc/Xwayland: xdotool's XTEST and `xwd` work as on any X server. Since build ls16 (2026-12-05) there is no window manager and the display needs the cookie in `/config/.XDG/Xauthority`; the script passes `XAUTHORITY` to every X call, and `xwd2png.py` needs only Python's standard library. |
| 1280x720 screen, fullscreen game | screenshots are the PS3 frame at 1:1. |
| No GUI autostart | `setup` replaces the image's desktop autostart (which opens the RPCS3 game list); the script starts `--no-gui` itself. The welcome dialog is switched off (`infoBoxEnabledWelcome=false`) and closed if it shows anyway. |
| Vulkan on llvmpipe (lavapipe) | no GPU in Docker on macOS; RPCS3 picks the software Vulkan device, which draws every frame on the CPU. |
| 4 CPUs, llvmpipe on 2 threads, 30 fps limit | uncapped, one emulator kept about 3 cores of the Mac busy at about 55 fps; capped about 1.8 cores at about 27 fps (2026-12-02). For frame timings: `tools/rpcs3-docker.sh down`, then `RPCS3_CPUS=8 RPCS3_LP_THREADS=6 tools/rpcs3-docker.sh run --fps 60`. |
| Shader mode `Legacy Recompiler (single-threaded)` | the default, "Async with Shader Interpreter", has llvmpipe compile RPCS3's huge interpreter shader on 10 threads: memory climbed past 7 GB in 15 s and the kernel killed RPCS3. Legacy peaks near 3 GB. |
| `Max LLVM Compile Threads: 4` | bounds the PPU compile's memory. |
| 4 GB cap, no swap | a runaway RPCS3 is killed inside the container, the Mac stays usable; `boot` and `run` report the kill. |
| `Exit RPCS3 when process finishes` | when the app quits, RPCS3 ends too: a clean end is visible. |
| Keyboard pad (`input_Default.yml`) | Home=Cross, End=Circle, PgUp=Square, PgDn=Triangle, Return=Start, Space=Select, Backspace=PS, Q/E=L1/R1, W/R=L2/R2, arrows. Global and per-game. |

Per-game settings are in `config_PKG228000.yml` (custom config; RPCS3's global `config.yml` is left
at the image's defaults). `up` writes the config every time and copies firmware and the game folder
only when missing, so it can be run any number of times.

## Limits

- First boot of a new EBOOT compiles it (PPU LLVM): about 50 s on a fresh volume (firmware modules
  too), then 13 to 14 s per boot while the EBOOT is unchanged. The compile cache lives in the
  volume (`/config/.cache/rpcs3`); `down --volume` throws it away.
- Software rendering: fine for PKG Manager (2D, 60 fps), not a measure of real RSX speed. Flips here are
  RPCS3's, not the console's; use `tools/ps3-run.sh` on the real PS3 for timing.
- RPCS3 runs the app with the network on (`Internet enabled: Connected`); it reaches the internet
  through Docker's NAT. Hosts on the Mac's LAN are reachable as well; the Mac itself is
  `host.docker.internal`.
- The RSX renderer is the default and works here: RPCS3 emulates the RSX commands and llvmpipe draws
  them, at 579 to 600 flips per 10 s (2026-12-01). It shows whether the command stream is valid for
  RPCS3, not how the console's RSX treats it. `--flag renderer_cpu` switches to the CPU renderer.
- The app data seeded from the native RPCS3 (catalogue lists, covers, `config.json`, the download
  queue) is a copy made at the first `up` or `install --fresh`; later changes in the native app do
  not reach the container.
- One container, one emulator at a time. Two agents must not drive it at once.
- Docker Desktop's VM has 8 GB; the container takes up to 4 GB of it while the emulator runs and
  about 400 MB idle. `down` when finished.
