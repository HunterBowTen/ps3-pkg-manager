# Sound, music, Settings sections and the new icon: test handover

Status (2026-12-04): checked on the desktop and group A in RPCS3 Docker. **Not yet run on a real PS3.** All of
it is uncommitted on `further-fixes`.

## What changed

| Area | Change | Where |
|---|---|---|
| Sound effects | Move, value change, select, back, tab, keyboard key; download added / finished / failed and install finished / failed chimes | `source/core/audio.cpp`, hooks in `source/ui/` (see `source/ui/sound.h`) |
| Music | Ambient is the default. Mood: a recorded song, 77 s, decoded as it plays from `assets/music/mood.mp3` (22.05 kHz mono MP3 at 24 kbps, 216 KB, made by `tools/encode-music.py`, decoded by minimp3); without the file it plays Fantasy. Then 8 original pieces made live by a built-in synth: Fantasy, Crystal, Music box, Lo-fi, Night drive, Pixel quest, Ambient, Chiptune | `source/core/audio_mood.cpp`, `source/core/audio_songs.cpp`, `source/core/audio_music.cpp` |
| PS3 output | One stereo port of the system audio server, 8 blocks of 256 frames, a thread one priority above the main thread; stopped before quitting or launching another program | `source/platform/audio_ps3.cpp`, `platform_ps3.cpp` (`shutdown`) |
| Desktop output | SDL audio device, 48 kHz float; `PKGM_AUDIO=0` keeps it silent | `source/platform/sdl/audio_sdl.cpp` |
| Settings | Two panes: sections (Downloads, Content, Appearance, Sound, Defaults, System) on the left, the section's rows on the right; new Sound section | `source/ui/screens/settings.cpp` |
| Config | `PKGMANAGER.soundEffects` (true), `music` ("ambient"; unknown names are also Ambient), `musicVolume` (40, 10 to 100) | `source/store/config.cpp`, `catalog.h` |
| Translations | 14 new strings in 18 languages (machine drafts) | `assets/i18n/*.po` |
| XMB icon | Download arrow on a square tile, no text | `assets/ps3/ICON0.PNG` |

## Already verified

- `make tests`: 157 tests pass, including `tests/test_audio.cpp` (silent until on, every effect audible, held-direction
  ticks don't pile up, all 8 tracks in range without clipping at 100%, fade and mute, config names) and the
  glyph test for every language.
- `tools/build-ps3.sh`: the PKG builds with no warnings (`dist/ps3/UP0001-PKG228000_00-PKGMANAGERPS3001.pkg`).
- Desktop SDL build: log shows `audio: playing` at start and `audio: stopped` at quit.
- Desktop host build: Settings sections drawn and navigated (Obsidian and Modern, compact layout).
- Mac CPU for 60 s of music: 0.02–0.24% of one core depending on the piece.
- WAV previews of every piece and effect rendered from the app's own code
  (`~/.playwright-mcp/output/sound-2026-12-04/`).

- Mood (2026-12-04): decoded through the app's own mixer and compared with the MP3: matches at the music gain
  (0.55) with 33 dB SNR (normal for 4-bit ADPCM); the second loop is bit-identical to the first; the song starts and
  ends silent, so the loop has no click; loudness -22.0 dBFS against Fantasy's -22.3. Decoding 77 s takes about 20 ms
  of Mac CPU. Desktop host build (when Mood was the default): fresh config showed Music "Mood" at 40%; the row steps Off ↔ Mood ↔
  Fantasy … Chiptune and wraps both ways; the choice survives a restart; the label draws in uk, ja, ko, zh-Hans,
  zh-Hant, de, fil and vi (`~/.playwright-mcp/output/main-theme-2026-12-04/`).
- RPCS3 Docker, group A (2026-12-04, 720p, 30 fps cap): A1 `audio: mood, 76.9 s`, `audio: port 0, 8 blocks,
  thread priority 1000`, `audio: playing`, no errors; A2/A3 flips 291–300 per 10 s over 2 min plus a 10 s held Down
  (the cap is 300); A6 the PS menu opened and closed, no crash; A4 `quit: stopping the sound`, `audio: stopped`,
  `quit: leaving`, left cleanly. A5 (installer hand-over) not run: it needs a downloaded package. Which piece played
  in the container depends on its saved config, which was not read.

Nothing has been **heard** on a PS3, and the desktop build was not listened to either.

## How to test

PS3 first (the new code that has never run): RPCS3 in Docker, then real hardware when it is on.

```bash
tools/build-ps3.sh
```

```bash
tools/rpcs3-docker.sh run
```

```bash
tools/rpcs3-docker.sh down
```

RPCS3 in Docker has no speakers: it can prove the port opens, the thread runs, frames stay smooth and
quitting is clean, but not how it sounds. Listening needs the PS3 (or the native RPCS3.app on the Mac).

Desktop: `make sdl && ./build/host/pkg-manager-sdl` (speakers on). Unit tests: `make tests`.

## Test cases

### A. PS3 audio output (RPCS3 Docker, then hardware)

| # | Do | Expect |
|---|---|---|
| A1 | Boot the app | `pkg-manager.log`: `audio: port N, 8 blocks, thread priority P` then `audio: playing`; no `audioInit` / `audioPortOpen` / `event queue` error |
| A2 | Leave it on the store for 2 minutes with music on | Flips stay where they were before this change (smoke verdict about 600 per 10 s at 60 fps, 300 at 30); no `slow frame` lines that were not there before |
| A3 | Hold Down on the store grid for 10 s | Frames as smooth as before; on hardware, one tick per step, no crackle or dropouts in the music |
| A4 | Quit from the app (and from the XMB "Quit Game") | Log: `quit: stopping the sound`, `audio: stopped`, then the usual quit lines; `app left cleanly: yes`; no hang at "closing the display: sound" |
| A5 | Start a downloaded package's install (hands the console to the installer) | Sound stops first (`audio: stopped` before the hand-over); no crash |
| A6 | PS button: open and close the XMB menu | Music fades out while the menu is open, comes back after |
| A7 | Hardware only: run 30 min with the Mood, then Fantasy, and two downloads going | No dropouts, crackle or drift; downloads as fast as before |

### B. Sound effects (hardware or desktop with speakers)

| # | Do | Expect |
|---|---|---|
| B1 | Move in the store grid, a menu, the Downloads list | A short tick each time the focus moves; **no tick** when pushing against an edge |
| B2 | Hold a direction | Ticks at the repeat rate, never louder than one tick |
| B3 | Cross to open a title; Circle to go back | Select bell; back sound |
| B4 | L1 / R1, and clicking a header tab | Tab sound |
| B5 | Settings: change a value with Left / Right | Lower, rounder tick |
| B6 | On-screen keyboard: type, Square to delete, move around | Key click on type and delete, tick on moving |
| B7 | Choose a menu item (e.g. Sort & filter) | Select (not back) even though the menu closes |
| B8 | Add a download | Two rising bells |
| B9 | A download finishes; an install finishes | Major arpeggio chime |
| B10 | A download fails (e.g. a bad URL) | Two low notes |
| B11 | Launch with a queue restored from last session | No chimes for the restored queue |
| B12 | Settings > Sound > Sound effects Off | No effects anywhere; music unaffected |

### C. Music

| # | Do | Expect |
|---|---|---|
| C1 | Fresh config (delete `PKGMANAGER` keys or the data folder) | Ambient plays at 40% after the lists load; log still shows `audio: mood, 76.9 s` at start (Mood is loaded for when it is chosen) |
| C2 | Settings > Sound > Music, step through all 10 values both ways | Old piece fades out (about 0.6 s), new one fades in from its start; Off is silent; Music volume row hidden when Off |
| C3 | Listen to each piece for a full loop (30–60 s; Mood 77 s) | No clicks at the loop point (Mood fades 20 ms out and in), no stuck notes, no harsh distortion at 100% volume |
| C4 | Music volume 10% → 100% | Loudness follows in steps; 100% does not clip |
| C5 | Restart the app | Music choice, volume and effects setting kept |
| C6 | Compare loudness across pieces at the same volume | Roughly equal (they were matched to within about 1 dB) |

### D. Settings sections

| # | Do | Expect |
|---|---|---|
| D1 | Open Settings | Focus on the section list, first section shown on the right |
| D2 | Up / Down in the list | Right pane follows; stops at both ends |
| D3 | Cross or Right | Into the section, first row focused; footer shows "Sections" for Circle |
| D4 | Circle in a section; Left on a row without ‹ › | Back to the list, same section |
| D5 | Left / Right on a row with ‹ › | Changes the value, does not leave the section |
| D6 | Circle in the list | Back to the first tab (as before) |
| D7 | Every row of every section | Works as before (Download destination, Content sources, Cache images & info, Theme, Colours, Grid size, Language, Regions, Debug logging, Software update, About) |
| D8 | Change theme to Obsidian / Modern / Arcade / a PS theme | Both panes readable; Colours row appears and disappears without moving the focus out of Appearance |
| D9 | Mouse (desktop): hover and click a section, click a value's halves | Section opens; value goes down on the left half, up on the right |
| D10 | 1080p and 720p, TV and compact layouts | Long values (download folder path) shortened, nothing overlaps |

### E. Translations

| # | Do | Expect |
|---|---|---|
| E1 | Switch through all 19 languages, open Settings > Sound | All new strings translated (Sound, Sound effects, Music, Music volume, Sections, Mood, the 8 piece names); nothing cut off in the left column |
| E2 | Japanese, Korean, Chinese (Simplified and Traditional) | Every character drawn (no boxes) |

### F. XMB icon

| # | Do | Expect |
|---|---|---|
| F1 | Install the PKG, look at it in the XMB | Square tile with the arrow, centred, transparent sides, no text; the title under it still "PKG Manager" |

## Known risks

- **PS3 audio** ran on the console (2026-12-04): the audio module loads, music and effects play, and frames held at
  600 per 10 s. Overnight, 36 minutes in RPCS3 (Docker) with the music on held 206-300 flips per 10 s (avg 297
  at the 30 fps cap) and free memory steady at 53-57 MB; the host mixer ran 4 h per piece and a 4 h storm of
  random UI changes under TSan and ASan with no findings. Not yet heard on the console after the DC blocker.
- **The Mood on the PS3**: `audio: no Mood piece at ...` in the log means `USRDIR/assets/music/mood.mp3` is missing from the package (it then plays Fantasy). It holds the 216 KB file in memory and decodes it as it plays.
- **CPU on the PPU** is estimated, not measured: a few percent of one thread for the busiest piece (Fantasy).
  If A2 or A3 shows fewer flips, try Chiptune (cheapest) to tell music cost from the effects.
- Sound for a click on a footer hint or a pointer tap goes through the same path as the buttons; a mouse click on a
  Settings value plays Adjust, a click on a section plays Select.

## Not in this change

- "Your music" (the user's own MP3s from a folder): not built, waiting for a decision; it needs an MP3 decoder (minimp3).
- The Ragnarok Online theme was not added: it is Gravity's copyrighted music and cannot ship in the PKG.
