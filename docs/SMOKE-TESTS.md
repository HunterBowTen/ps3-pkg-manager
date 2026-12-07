# Smoke tests

A short suite that shows PKG Manager still works end to end: it builds, loads a list, downloads,
survives a restart mid-download, hands a package to the XMB, deletes files, imports sources from
USB, shows every language, and boots on the PS3 (in RPCS3). Run it before a release, after a large
change (a refactor, a rename, a toolchain update) and whenever "does it still work?" needs an answer.

Most cases are automated by [`tools/smoke.sh`](../tools/smoke.sh). The ones only the console can
answer are manual (H01 to H05 below).

## Running it

```sh
tools/smoke.sh               # S01-S10: desktop test build, about 4 minutes
tools/smoke.sh --sdl         # also S11: the SDL desktop app opens a window for a few seconds
tools/smoke.sh --ps3         # also S12-S13: clean PS3 build and an RPCS3 run in Docker
tools/smoke.sh --all         # everything
tools/smoke.sh S03 S04 S05   # only these cases (S01 still builds the app)
```

The script prints `PASS`, `FAIL` or `SKIP` per case, writes `build/smoke/results.txt`, keeps the
screenshots in `build/smoke/shots/` and exits 1 if any case failed. `SMOKE_OUT` moves the output
folder and `SMOKE_PORT` the test server's port (default 8765).

S13 starts the RPCS3 container (CPU-heavy, see [`tools/rpcs3-docker/README.md`](../tools/rpcs3-docker/README.md))
and takes it down at the end. Run `--ps3` when the change touches PS3 code, the toolchain or the
package, not for every check.

## Test data

Everything is made fresh in `build/smoke/` by [`tools/smoke/fixtures.py`](../tools/smoke/fixtures.py),
so the suite needs no network and no real content:

- Three fake packages (`T0.pkg` 2 MB, `T1.pkg` 12 MB, `T2.pkg` 1 MB): random bytes behind the PKG
  magic. The app's "package is damaged or incomplete" note for their covers is expected.
- A PKGi-format list `pkgi_games.txt` with three titles, `NPUB90000` to `NPUB90002`, that point at
  the local server.
- A simulated USB drive (`usb/usb0/`) holding `pkg-manager-sources.json`.

[`tools/smoke/serve.py`](../tools/smoke/serve.py) serves the packages on `127.0.0.1` with range
requests, throttled (`SMOKE_THROTTLE=0.05`, about 1.1 MB/s) so a download can be interrupted.

The app runs through [`tools/mac-run.sh`](../tools/mac-run.sh): the desktop test build, driven by a
pad script (`x`, `o`, `square`, `up`, `r1`, `wait:<ms>`, `idle`, `shot:<name>`, `quit`), with its data
in `build/smoke/run/data/`. Cases S02 to S10 run in order and share that data: S05 resumes the
download S04 interrupted, and S07 deletes one of the files S03 and S05 downloaded.

## Cases

Every app case also fails if the app writes `crash.log` or does not reach `quit: leaving`.

| ID | Case | Steps | Pass when | Automated |
| --- | --- | --- | --- | --- |
| S01 | Build and unit tests | `make host tests sdl`, `build/host/tests`, the Python tests in `tools/`, `tools/i18n.py check`, `tools/check-layers.sh` | all succeed | yes |
| S02 | List, store grid, details | start with the test list; open the first title | log says `catalog: 3 titles`; grid and details drawn | yes |
| S03 | Download | details of Test Title 0 > Download, wait | `[NPUB90000] Test Title 0.pkg` is byte-identical to `T0.pkg` | yes |
| S04 | Interrupted download | start Test Title 1 (12 MB), quit after 2.5 s | `.pkg.part` exists, the `.pkg` does not | yes |
| S05 | Resume after restart | start again; log restores the job; Download on Test Title 1 | `restored 1 saved download`; the `.pkg` is byte-identical; no `.part` left | yes |
| S06 | Downloads list, Send to XMB | Downloads tab > top row > Send to XMB | log says `installer: task N completed` | yes |
| S07 | Delete file | Downloads tab > Delete file > Delete (the dialog opens on Cancel) | one PKG fewer in `Downloads/` | yes |
| S08 | Import sources from USB | Settings > Content > Content sources > Import from USB | log says `list addresses imported from .../usb0/pkg-manager-sources.json` | yes |
| S09 | About and Credits | Settings > System > About PKG Manager; page right to the end | both pages drawn; review `S09-*.png` | yes, plus a look |
| S10 | Every language | for each `assets/i18n/*.po`: start in that language, Downloads and Settings tabs | every language starts and quits; review `S10-<lang>-*.png` for missing glyphs and text that does not fit | yes, plus a look |
| S11 | SDL desktop app | `build/host/pkg-manager-sdl` with an empty data folder | window drawn, `quit: leaving` in its log | `--sdl` |
| S12 | PS3 build | delete `build/ps3`, `tools/build-ps3.sh` (native toolchain) | `dist/ps3/UP0001-PKG228000_00-PKGMANAGERPS3001.pkg` written | `--ps3` |
| S13 | PS3 boot in RPCS3 | `tools/rpcs3-docker.sh run` (boot, move, details, quit dialog), then `down` | `verdict: PASS`; about 299 flips per 10 s at the 30 fps cap | `--ps3` |

### On the console (manual)

Only the PS3 can answer these. `debugToolChain/ps3-run.sh` helps over webMAN MOD's FTP and HTTP
(`status`, `deploy`, `launch`, `watch`, `shot`, `press`); set `PS3_HOST`. Write down the firmware
and CFW/HEN version.

| ID | Case | Pass when |
| --- | --- | --- |
| H01 | Install the `.pkg` from Package Manager > Install Package Files, start it from the XMB | the app starts; `pkg-manager.log` in `/dev_hdd0/game/PKG228000/USRDIR/data/` |
| H02 | Install a newer build over an installed one | it installs over it; settings and lists are kept |
| H03 | Download a real homebrew PKG from your own list, Send to XMB, install it from the XMB | the title appears in the XMB and starts |
| H04 | Download to a USB drive (FAT32, and exFAT or NTFS if you use them) | the file is written and can be sent to the XMB |
| H05 | Quit from the quit dialog and with the PS button | back to the XMB, no freeze |

## Maintaining the suite

- A new feature that users depend on gets a case here: add a row to the table and, when the desktop
  build can show it, a block in `tools/smoke.sh` with a check that reads a file, a log line or a
  byte comparison, not only a screenshot.
- Prefer checks the app already logs. If a case needs a new log line, add one in the app rather
  than reading pixels.
- When a screen's layout changes, fix the pad script of the cases that walk through it (the
  number of `down` or `right` presses), run the case alone (`tools/smoke.sh S09`) and look at its
  screenshots.
- Keep case IDs stable; add new ones at the end of their group.
- Record a run worth keeping (a release check) with the date, the commit and `results.txt`.
