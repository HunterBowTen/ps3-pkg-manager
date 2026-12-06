# Third-party components: audit against NOTICE

Checked on 2026-12-04 against the first commit (v0.0.1). "In the .pkg" means
the native build `UP0001-PKG228000_00-PKGMANAGERPS3001.pkg`, whose entries were
listed with `tools/homebrew-catalog.py`'s package reader.

All licence texts now live in [`licenses/`](../../licenses/), named as NOTICE lists
them. The package build (`Makefile.ps3`, target `pkg`) copies `licenses/*.txt` into
`USRDIR/licenses/` and stops if a copy of a `third_party/` licence file has drifted
from its original.

## Inventory

| Component | Version in the tree | Licence | Licence file | In the .pkg |
| --- | --- | --- | --- | --- |
| Mozilla CA bundle (curl's cacert.pem) | Mozilla 2026-11-05, 118 certificates | MPL-2.0 | `licenses/cacert-LICENSE.txt`, `licenses/cacert-SOURCE.txt` | yes |
| libcurl (PS3 port lib, static) | 8.23.0 (`tools/ps3-portlibs/build.sh`) | curl (MIT-style) | `licenses/curl-LICENSE.txt` | yes |
| Mbed TLS (static) | 3.6.8 | Apache-2.0 (dual with GPL-2.0-or-later) | `licenses/mbedtls-LICENSE.txt` | yes |
| zlib (static) | 1.3.2 | Zlib | `licenses/zlib-LICENSE.txt` | yes |
| FatFs | R0.16 | 1-clause BSD-style | `licenses/fatfs-LICENSE.txt` | yes |
| libntfs_ext (NTFS-3G, ext2fs ports) | commit 841e03d | GPL-2.0-or-later; `ps3_io.c` GPL-3.0-or-later | `licenses/libntfs_ext-LICENSE_LIBNTFS.txt`, `licenses/libntfs_ext-LICENSE_LIBEXT2FS.txt` (+ AUTHORS/CREDITS copied at build) | yes |
| libwebp | 1.4.0 (`src/dec/vp8i_dec.h`) | BSD-3-Clause + Google patent grant | `licenses/libwebp-COPYING.txt`, `licenses/libwebp-PATENTS.txt` | yes |
| miniz | 11.0.2 (`MZ_VERSION`) | MIT | `licenses/miniz-LICENSE.txt` | yes |
| stb_image / stb_image_write / stb_truetype | 2.30 / 1.16 / 1.26 | MIT or public domain (Unlicense) | `licenses/stb-LICENSE.txt` (new, extracted unchanged from the headers) | yes |
| Noto Sans Regular/SemiBold/Bold | 2.015 | OFL-1.1 | `licenses/fonts-OFL.txt` | yes (and `assets/fonts/OFL.txt`) |
| Noto Sans JP/KR/SC/TC subsets | 2.004, notofonts/noto-cjk @ f8d1575 | OFL-1.1, Copyright 2014-2021 Adobe | `licenses/fonts-OFL-NotoSansCJK.txt` (new: noto-cjk's `Sans/LICENSE` at that commit, unchanged) | yes |
| Press Start 2P | 3.000 | OFL-1.1, RFN "Press Start 2P" | `licenses/fonts-OFL-PressStart2P.txt` | yes |
| PSL1GHT and its PS3 libraries (libhttp, libssl, libnet, librsx, ...) | psl1ght f649a08, ps3libraries 93c0200 | MIT | none (not required in a file by NOTICE) | linked |
| ps3dev GCC runtime: newlib, libstdc++, libgcc | toolchain nightly-2026-07-24 | newlib: BSD-style notices; libstdc++/libgcc: GPL-3.0 with GCC Runtime Library Exception | none | linked |

## Mismatches

Status after phase 2: every item below is fixed in NOTICE or the tree, except where noted.

1. **`licenses/` did not exist.** NOTICE pointed at `licenses/*.txt`, but the texts were in
   `assets/` or only in `third_party/`. Fixed: `licenses/` created, `Makefile.ps3` updated.
2. **Font licence paths are wrong.** NOTICE says `assets/fonts/OFL.txt` and
   `assets/fonts/OFL-PressStart2P.txt`; the repo has them in `third_party/fonts/` (and the
   package in `USRDIR/assets/fonts/`). Point NOTICE at `licenses/fonts-OFL.txt` and
   `licenses/fonts-OFL-PressStart2P.txt`.
3. **Noto Sans CJK copyright holder missing.** The JP/KR/SC/TC subsets are "Copyright
   2014-2021 Adobe", from notofonts/noto-cjk; NOTICE cites the Latin Noto OFL file, whose
   copyright line is "The Noto Project Authors". NOTICE should name Adobe and
   `licenses/fonts-OFL-NotoSansCJK.txt`.
4. **libwebp:** no version in NOTICE (1.4.0), and its `PATENTS` grant was neither listed
   nor shipped. Now shipped as `licenses/libwebp-PATENTS.txt`; add both to NOTICE.
5. **miniz:** no version in NOTICE (11.0.2), and its licence also names "RAD Game Tools and
   Valve Software" as copyright holders; NOTICE names only Rich Geldreich / Tenacious Software.
6. **stb:** no versions in NOTICE and no licence file; `licenses/stb-LICENSE.txt` added.
7. **Toolchain runtime not listed.** newlib, libstdc++ and libgcc are linked statically into
   EBOOT.BIN. libstdc++/libgcc need no notice (Runtime Library Exception); newlib's BSD-style
   parts ask for their notices in binary distributions. Add one line naming them and the
   ps3dev toolchain, with a pointer to the toolchain's sources. Low risk.
8. **Audio has no provenance line:** `assets/music/mood.mp3` and `assets/ps3/SND0.AT3`
    (added by  HunterBowTen in 8167982 and bd6ad2d). Fixed: NOTICE, "Artwork and audio".
9. **Images:** `assets/ps3/PIC1.PNG` and `ICON0.PNG` were made by  HunterBowTen. Fixed: NOTICE, "Artwork and audio".
10. **A list site's link** in NOTICE.
    Fixed: NOTICE now just says "PKGi-PS3 database format"; three code comments too.

## Found outside NOTICE (not components, but they affect publishing)

- **`docs/screenshots/*.png`** show an old app name, commercial
  game box art (Grand Theft Auto IV, Call of Duty, Far Cry 4 ...), a 1,381-title PS3 tab, a
  17,506-title catalogue and "RAP supplied by list". They are not fit for Brewology or
  PSX-Place. New screenshots with a homebrew-only list are needed (see BREWOLOGY.md).
- **`config_examples/`** ships third-party list addresses (in its JSON configs and
  `content-urls-import.txt`), and sample rows for a commercial game (content ID
  `EP0002-NPEB00113_00-CALLOFDUTYCLSCFR`) with a 32-hex licence field and a `.rap` link.
  The folder is gitignored (`.gitignore`: `/config_examples/`), so it is in neither the repo,
  the source archives nor the package: local files only. No change made.
- The package's content ID is `UP0001-PKG228000_00-PKGMANAGERPS3001`. That is the app's
  identity.
