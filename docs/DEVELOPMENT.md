# PKG Manager for PS3: developer guide

The detailed reference for PKG Manager: every feature, licences, list formats, custom HTTP headers, files on the console, and building from source. The short page for users is the [README](../README.md); how downloads, installs, licences, game pages and connections work inside is in [DETAILS.md](DETAILS.md).

> [!IMPORTANT]
> PKG Manager ships with no content lists. Its one built-in list address is the homebrew catalog (`kHomebrewCatalog` in `source/store/endpoints.h`), set once on the Homebrew tab when that tab has no address: free homebrew from the authors' own GitHub releases, built by the [ps3-homebrew-catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog) repository. Everything else comes from lists the user adds.

## Features

- **Catalogue tabs:** PS3, PS2, PS1, PSP, DLC, Themes, Avatars and Demos, then Downloads and Settings. The games list is split by platform, and each title is shown in its own platform's case. A tab only appears when its content list has entries.
- **One region by default:** a store tab shows only your console's region (Japan when the system language is Japanese, otherwise by its time zone: USA, Europe or Asia), so a game is not listed three times as EU, US and JP copies. Turn other regions on in **Sort & filter > Regions** (Triangle); the choice is saved at once and kept.
- **Most popular first:** game tabs are sorted by popularity until you pick another sort in **Sort & filter**; tabs without scores (add-ons, themes, homebrew) stay A-Z.
- **PKGi lists work as they are:** on first launch PKG Manager imports PKGi-PS3's databases and list addresses. PKGi itself is not changed.
- **Every PlayStation format the PS3 installs:** PS3, PS2, PS1 Classic and PSP (games and minis) packages, DLC, themes and avatars. PS1 and PSP titles come in the PSP's own package format, which PKG Manager reads too.
- **Downloads:** resumable downloads with 4 connections each, to the console or a USB drive (FAT32, NTFS or exFAT). Move downloads up and down the queue with L2 / R2: one moved above the running download starts in its place, and the other continues later from where it stopped. The queue survives closing the app. The free space of the destination (and of the console) is shown, and checked before each download starts.
- **Background downloads:** hand a package to the PS3's own Download Manager, as PKGi's background mode does, so it downloads while PKG Manager is closed. See [Background downloads](#background-downloads).
- **Send to XMB:** a downloaded PKG goes to the console's own installer, the way PKGi does it. It stays on the Downloads tab as **Waiting in XMB** until you install it.
- **Licences (RAP/RIF):** a list's RAP is saved and turned into a signed RIF for the console's activated account. When a list has no RAP, PKG Manager looks for a licence you already have. See [Licences](#licences).
- **Avatar and theme pictures:** they are no longer on any online store, so PKG Manager reads each one out of its package with range requests (about 100 KB for an avatar), using its own NPDRM (EDAT) decrypter. This needs the [keys file](#keys-file); without it the page says so and the game's cover is shown instead.
- **Game details:** overview, publisher, release date, genre, players and age rating from the PlayStation Store, found by the list's content ID and cached for offline use. Only the details that are known are shown. Covers come from the list, else [GameTDB](https://www.gametdb.com) by title ID, else [libretro-thumbnails](https://github.com/libretro-thumbnails) box art by name (most PS1, PS2 and PSP titles), else the PlayStation Store's square cover.
- **Pictures:** each game's page shows its own XMB background, read out of its package with range requests, and in-game screenshots from [libretro-thumbnails](https://github.com/libretro-thumbnails) where it has them (mostly disc releases, and PS1, PS2 and PSP titles). Browse them full screen with **Pictures**. The PlayStation Store has no screenshots for PS3 titles.
- **Long names** scroll sideways on the selected item and on the details page instead of being cut off.
- **About pages:** Settings > System > About PKG Manager has pages you flip with Left/Right: About, the update log (one page per release, from `assets/changelog.txt`) and Credits.
- **Seven themes:** Wave (the default, in its Blue colours), Obsidian, Ember, Tide, Retro Grey, Black Tower and Handheld, most with extra colour sets in **Settings > Colours**. A saved theme that is no longer offered opens as Wave in Blue.

## Requirements

- A PS3 running HEN or CFW (Evilnat, Cobra or similar).
- A network connection for web content lists, downloads, cover art and game details.

## Installing

1. Download `UP0001-PKG228000_00-PKGMANAGERPS3001.pkg` from the [releases](https://github.com/HunterBowTen/ps3-pkg-manager/releases), or build it (see [Building from source](#building-from-source)).
2. Copy it to a USB drive or to `/dev_hdd0/packages/` over FTP, and install it from **Game > Package Manager > Install Package Files**.
3. Start **PKG Manager** from the XMB's **Network** column, next to PKGi.

## Updating PKG Manager

In **Settings > System > Software update**, PKG Manager checks for a newer release and can download it to `/dev_hdd0/packages/PKGManager-update.pkg`. Its size and SHA-256 checksum are checked against the release. Close PKG Manager, then install the update from **Package Manager > Install Package Files**. PKG Manager never installs its own update while it is running, and Send to XMB refuses a PKG Manager package.

Releases come from [HunterBowTen/ps3-pkg-manager](https://github.com/HunterBowTen/ps3-pkg-manager/releases) (`UPDATE_REPO` in `Makefile.ps3`). Its title ID is `PKG228000`.

## Installing what you download

- **Send to XMB** (Cross on a finished download) moves the PKG into the console's internal package folder and adds an install task. The XMB then lists it as **★ Install "name"** under **Game > ★ Package Manager > ★ PlayStation™Network Content**. Install it from there; the title then appears under **Game**.
- Until it is installed, the package stays on the **Downloads** tab as **Waiting in XMB**. **Options > Delete PKG waiting in the XMB** removes it.
- A PKG on an NTFS or exFAT drive is first copied to `/dev_hdd0/packages/` (the XMB cannot read those drives). The copy on the drive stays.
- Installed titles are recognised by their folder in `/dev_hdd0/game/`, and get a tick in the catalogue. Installed PSN titles can be launched from PKG Manager (CFW).
- Installed games are deleted from the XMB (select the game, **Triangle > Delete**): the XMB keeps its own record of what it installed, and only its Delete removes that record with the files. **Options > Delete installed game** in PKG Manager explains this.

## Background downloads

**Download in background** (on a title's page) writes a download task for the PS3's own Download Manager, as PKGi's background mode does. It needs a list that gives the content ID (PKGi lists do) and an `http://` link. The Download Manager cannot send [custom HTTP headers](#servers-that-need-a-cookie-or-token), so the option is not offered for a server that `config.json` gives headers for.

- As with PKGi, the console only picks up new background downloads when it starts: **restart the PS3** after adding them.
- It then downloads them without PKG Manager running, and lists each finished one with the other packages waiting to be installed (**Game > ★ Package Manager > ★ PlayStation™Network Content**).
- **Options > Remove from the XMB's downloads** cancels one that has not finished. PKG Manager only removes its own tasks, never the console's.

## Licences

PSN content needs a licence: a RAP key, turned into a RIF for the account that plays it.

- A list's 32-digit hexadecimal RAP is saved as `/dev_hdd0/exdata/<content-id>.rap`, and a signed RIF is made in the first activated user's `/dev_hdd0/home/<user>/exdata/`, using that user's existing `act.dat` and the console's ID. This happens for ordinary and background downloads and when sending to the XMB.
- If no account on the console is activated, the RAP is kept and PKG Manager says that the licence was not finished.
- `NOT REQUIRED` in a list means the content needs no licence.
- **When the RAP is `MISSING` or empty**, PKG Manager looks for a RAP you already have, matching the exact content ID:
  - `.rap` files in `/dev_hdd0/exdata`, in the users' `exdata` folders, in `exdata` on USB drives and in `/dev_hdd0/game/PS3XPLOIT/USRDIR`;
  - `rap.bin` archives in those folders;
  - a separate RAP link, if the list gives one.

  A licence found this way is used as if the list had supplied it, and recorded in `/dev_hdd0/exdata/PKG_Manager-recovery.json`. If none is found, the package still downloads and installs, with a warning that it may not run without its licence. The title's details show whether a licence is available.
- PKG Manager creates no keys: every licence comes from a RAP your list or your own files supply. No key material is logged or exported.
- Making the RIF needs the [keys file](#keys-file). Without it the RAP is still saved, and PKG Manager says that the licence needs the keys file.
- Malformed RAPs or content IDs are reported as errors. An existing licence that differs is never overwritten, and no activation or account files are created or changed.

## Keys file

PKG Manager ships no keys: none are in its source or its package. Browsing, downloading, Send to XMB and background downloads work without any. A few features need the PS3's format keys, which you supply in an optional text file:

- making a licence (RIF) from a RAP;
- avatar and theme pictures, read out of their packages;
- reading a finalized package's file list: game package icons and XMB backgrounds, and a downloaded package's PARAM.SFO. Debug-signed packages (most homebrew) need no keys.

Put it next to `config.json`, as `/dev_hdd0/game/PKG228000/USRDIR/data/keys.txt`, and restart PKG Manager. One key per line as `name = hex`; `#` starts a comment:

```
# PKG Manager keys file
pkg_key_ps3 = <32 hex digits>
pkg_key_psp = <32 hex digits>
rap_init_key = <32 hex digits>
rap_pbox = <32 hex digits>
rap_e1 = <32 hex digits>
rap_e2 = <32 hex digits>
npdrm_const = <32 hex digits>
rif_key = <32 hex digits>
rif_sign_private = <40 hex digits>
edat_omac_title = <32 hex digits>
edat_omac_header = <32 hex digits>
edat_free_licence = <32 hex digits>
edat_sdat_key = <32 hex digits>
edat_data_key_0 = <32 hex digits>
edat_data_key_1 = <32 hex digits>
```

PKG Manager knows only each key's SHA-256: a value that does not match is ignored and named in the log. Key values are never logged, shown or exported. **Settings > System > About PKG Manager** says whether the file was found and how many keys it gave. The desktop build reads the file named by `PKGM_KEYS_FILE` (else `keys.txt` in its data folder).

## Adding content

PKG Manager shows nothing until you give it **content lists**: files that list packages and where to download them. Use any one of these three ways.

### 1. You already use PKGi: nothing to do

The first time PKG Manager starts, it copies PKGi-PS3's lists (`pkgi_games.txt`, `pkgi_dlcs.txt`, `pkgi_demos.txt`, `pkgi_themes.txt` and `pkgi_avatars.txt`) and the web addresses from PKGi's settings. PKGi itself is not changed.

This happens only once. If PKGi's lists change later, copy the new files over yourself (see [way 3](#3-copy-list-files-to-the-console)).

### 2. Download the lists from the web

1. Open **Settings > Content > Content sources**.
2. Pick a tab and enter the address of its list. The **PS3** entry is the games list: its PS2, PS1 and PSP titles and demos go to their own tabs.
3. PKG Manager then checks the lists for changes when it starts (at most every 6 hours; **Settings > Content > Update lists now** checks straight away), and uses the last copy when it is offline. A tab with no address uses its local file.

To skip typing the addresses, put them in `pkg-manager-sources.json` at the root of a FAT32 USB drive and choose **Settings > Content > Content sources > Import from USB**. The file may be a whole `config.json`, its `CONTENT_URLS` object, or just the lines inside it:

```
"games": "http://example.com/PS3_GAMES.tsv",
"DLC":   "http://example.com/PS3_DLCS.tsv"
```

Only `http://` and `https://` addresses are taken; categories left out keep the address they have. PKG Manager reads PKGi's title lists (tab- or comma-separated, with a `Title ID` header or a title ID in the first column) and its database format (semicolon- or comma-separated).

### 3. Copy list files to the console

1. Connect to the PS3 over FTP (webMAN MOD's FTP server, for example) and open `/dev_hdd0/game/PKG228000/USRDIR/data/ContentJSONs/`.
2. Copy your lists there, named like this:

   | File | Tab |
   | --- | --- |
   | `pkgi_games.txt` | PS3 (its PS2, PS1 and PSP titles and demos go to their own tabs) |
   | `pkgi_dlcs.txt` | DLC |
   | `pkgi_demos.txt` | Demos |
   | `pkgi_themes.txt` | Themes |
   | `pkgi_avatars.txt` | Avatars |

3. In PKG Manager, choose **Settings > Content > Content sources > Reload content lists**.

A tab only appears once its list has entries.

### Making your own lists

PKG Manager reads three formats, and works out which one a file is from what is in it, not from its name:

- **PKGi's title-list format**, tab- or comma-separated (the format PKGi-PS3 uses). The `RAP` column gives the licence, and a `RAP URL` or `Download .RAP file` column a separate RAP link.
- **PKGi-PS3's database format**, semicolon- or comma-separated (content ID; flags; name; description; RAP; URL; size; checksum; date; region). The fifth field is the RAP. With commas or semicolons, a value holding the separator goes in double quotes.
- **JSON lists** (`DATA` JSON). Each key in `DATA` is the PKG's download URL:

```json
{
  "DATA": {
    "https://example.com/files/MyGame.pkg": {
      "title_id": "NPUB30000",
      "content_id": "UP0000-NPUB30000_00-0000000000000000",
      "rap": "00112233445566778899AABBCCDDEEFF",
      "name": "My Game",
      "size": 12345678,
      "region": "USA",
      "release": "2026-01-01",
      "cover_url": "https://example.com/covers/NPUB30000.png"
    }
  }
}
```

`title_id`, `name` and `size` are required; entries without them, or without a download link, are skipped. `content_id`, `rap` and `rap_url` are optional and used for licences and background downloads. These optional detail fields are also read: `description`, `developer`, `publisher`, `genres`, `players`, `languages`, `rating` and `release_date` (`YYYY-MM-DD`, `YYYY-MM` or `YYYY`).

Homebrew lists can also give:

- `sha256`: the package's SHA-256 (64 hex digits). A finished download that does not match is deleted and reported as damaged or altered.
- `app_ver`: the package's own PARAM.SFO `APP_VER` (for example `01.30`). When an installed app's `APP_VER` is lower, the title shows **Update available** and offers **Download update**.
- `homebrew_category`: `Utilities`, `Media`, `Emulators`, `Games` or `Other`.

A Homebrew entry whose URL is a GitHub release file and that has no `release_date` is checked against the repository's latest release on the console (one GitHub API call per repository, at most every 6 hours). An entry with `release_date` counts as already resolved by its list and is not looked up, so a large list such as the built-in catalog makes no GitHub API calls.

A JSON list can also be copied to the console under these names: `GAMES.json`, `DLC.json`, `DEMOS.json`, `THEMES.json` or `AVATARS.json`, and `PS1.json`, `PS2.json` or `PSP.json` for a separate list of those. When a tab has both a `.json` and a `pkgi_*.txt` file, the `.json` file is used.

To add or correct a title's details without editing its list, create `metadata.json` in `/dev_hdd0/game/PKG228000/USRDIR/data/`, keyed by title ID:

```json
{
  "NPUB30000": {
    "description": "A description of the game.",
    "release_date": "2010-05-04",
    "developer": "Developer name",
    "publisher": "Publisher name",
    "genres": ["Adventure", "Puzzle"],
    "players": "1 player"
  }
}
```

### Servers that need a cookie or token

If a list server or a package host needs a cookie, a token or another header, add it to `config.json` (in `/dev_hdd0/game/PKG228000/USRDIR/data/`, over FTP) under `PREFERENCES`, then restart PKG Manager or choose **Settings > Content > Content sources > Reload content lists**:

```json
"PREFERENCES": {
  "CONTENT_URLS": { ... },
  "HTTP_HEADERS": {
    "User-Agent": "PKGManager"
  },
  "HTTP_HEADERS_BY_HOST": {
    "myserver.com": { "Cookie": "session=abc123" },
    "files.example.org:8080": { "Authorization": "Bearer xyz" }
  }
}
```

- `HTTP_HEADERS` are sent to every server; `HTTP_HEADERS_BY_HOST` only to the host named (any case; add `:port` to match one port only). A host's header replaces an every-server header of the same name.
- They are sent with content-list downloads, package downloads and a list's separate RAP links. Covers, game details and PKG Manager's own update check do not send them.
- A cookie is just a `Cookie` header.
- When a server redirects to another host (a CDN, a mirror), that host gets only its own `HTTP_HEADERS_BY_HOST` entry and the harmless `HTTP_HEADERS`: a cookie, `Authorization` or any header whose name holds "auth", "token", "key", "secret", "session" or "pass" is not passed on. A redirect from `https://` to `http://` drops them as well, even on the same host.
- A header PKG Manager sets itself (`Range`, `Host`, `Connection` and the like), a value that is not text in quotes, or one with a line break is skipped, and the reason is written to PKG Manager's log.
- Settings never changes or removes them. They are written to the log by name only, never with their values.
- **Download in background** is not offered for those servers: the PS3's Download Manager cannot send headers.

## Controls

| Where | Button | Action |
| --- | --- | --- |
| Everywhere | L1 / R1 | Previous / next tab |
| Catalogue | Cross | Open the title |
| | Start | Add to the download queue |
| | Square | Search |
| | Triangle | Sort and filter |
| | Circle | Quit |
| Title details | Cross | The selected button: Download, Download in background, Launch |
| | Start | Title options: find game info, delete the installed title, delete the downloaded PKG or the one waiting in the XMB |
| | Up / Down | Scroll the details |
| Downloads | Cross | Pause or resume the selected download; Send to XMB a finished one |
| | Start | Install all: send every finished download to the installer (shown when two or more are ready) |
| | Square | Stop (the partial file is kept), or delete the file |
| | Triangle | Clear finished entries (their PKGs are kept) |
| | L2 / R2 | Move the selected waiting download up / down the queue. Moved above the running one, it starts in its place after a second; the other goes back to the queue and continues later |
| | Select | Back to the top |
| About | Left / Right (or L1 / R1) | Previous / next page |
| | Up / Down | Scroll the page |

## Settings

| Setting | What it does |
| --- | --- |
| Download destination | **Console** (`/dev_hdd0/packages/`) or **USB drive** (the drive's top folder): ← and → switch between them, ✕ opens the list. If several drives are connected, you choose one. After a title downloaded to a USB drive is installed, PKG Manager asks once whether to delete its PKG from the drive. |
| Content sources | The content-list URL for each category. Leave a URL empty to use local files. **Reload content lists** there reads all lists again. |
| Update lists now | Downloads the lists' changes. |
| App icon | PKG Manager's XMB icon: Gamepad box (default), Gear or Box. The XMB shows a new choice after you quit PKG Manager. |
| Theme | Wave (default, in Blue), Obsidian, Ember, Tide, Retro Grey, Black Tower or Handheld. |
| Language | The interface's language, of 19: English, Українська, Deutsch, Français, Español, Italiano, Português (Portugal), Português (Brasil), Polski, Čeština, Nederlands, Русский, 日本語, 한국어, 简体中文, 繁體中文, Tiếng Việt, Filipino, Bahasa Indonesia. Until one is chosen, the console's own language when it is one of these, else English. See [Translations](#translations). |
| Diagnostics | Off, Compact or Full. Compact shows CPU and RSX temperature, the frame rate (the last draw time while nothing moves) and the download speed beside the clock. Full shows a see-through panel under the header: a graph of the last 60 draw times against the frame budget, draw load, temperatures, fan speed, free memory and the network link. Temperatures turn amber from 70 °C and red from 78 °C. A value the console does not report is left out. |
| Debug logging | Writes more detail to the log file (always on in pre-release builds). |
| Software update | Checks for a newer PKG Manager and downloads it. See [Updating PKG Manager](#updating-pkg-manager). |
| About PKG Manager | Pages (Left / Right): about the app, the update log, credits. |

## USB drives

The PS3 reads only FAT32 drives itself. PKG Manager also mounts **NTFS** drives (MBR or GPT) with [libntfs_ext](https://github.com/Estwald/libntfs_ext) and **exFAT** drives with [FatFs](https://elm-chan.org/fsw/ff/) as they are plugged in, and downloads to them like any other USB drive.

- NTFS writing is experimental in libntfs_ext. Quit PKG Manager before unplugging an NTFS drive (PKG Manager unmounts it cleanly when it closes), and check it with Windows' `chkdsk` now and then.
- A Windows drive left hibernated (Fast Startup) is only read, never written, so it is not offered for downloads. Shut Windows down fully, or turn Fast Startup off, before moving the drive.
- Drives up to 2 TB.

## Files on the console

PKG Manager installs as title ID `PKG228000`.

Everything is kept in `/dev_hdd0/game/PKG228000/USRDIR/data/`:

| Path | Contents |
| --- | --- |
| `config.json` | Settings, content-source URLs and [custom HTTP headers](#servers-that-need-a-cookie-or-token) |
| `keys.txt` | The optional [keys file](#keys-file) you supply |
| `ContentJSONs/` | Local, imported and cached content lists |
| `Covers/` | Cached cover art, avatar and theme pictures |
| `metadata.json` | Your own title details (optional) |
| `Info/` | Cached game details and picture links, by content ID (256 zlib-compressed files) |
| `Screenshots/` | Cached pictures: thumbnails, and full-screen copies of pictures you opened |
| `OpenMedia/` | libretro-thumbnails name lists with their match keys (`.idx`, kept 30 days) |
| `download-queue.json` | The saved download queue |
| `pending-installs.json`, `cleared-downloads.json` | Downloads sent to the XMB, and finished entries you cleared |
| `usb-copies.json` | PKGs on a USB drive sent to install, so PKG Manager can offer to delete each once its title is installed |
| `pkg-manager.log`, `pkg-manager.prev.log` | Logs from this run and the previous one. A run whose log passes 4 MB starts it over, keeping the newest lines. On the PS3, lines are written as they come until the first frame, then every half second |
| `crash.log` | Written if the app crashes |
| `startup-step.txt` | The startup step in progress, deleted once the first frame is on screen. One left behind means the last launch stopped at that step: the next launch logs it and shows a report to photograph |

Downloads go to `/dev_hdd0/packages/` (or a USB drive's top folder); licences to `/dev_hdd0/exdata/` and the users' `exdata` folders. If you report a problem, please attach `pkg-manager.log` (`pkg-manager.prev.log` after a freeze, since the next launch starts a new log) and `crash.log` if there is one, or a photo of the startup report.

## Building from source

### The PS3 package

The PS3 build uses [PS3DK](https://github.com/FirebirdTA01/PS3DK), from the fork [HunterBowTen/PS3DK](https://github.com/HunterBowTen/PS3DK) at commit `b1801cc8` (upstream `main` of 2026-12-12 with fixes for the `.opd` descriptors, socket timeouts, `<sys/stat.h>` time macros and the `net/` headers) (PPU GCC 16.1, binutils 2.42, newlib 4.4, its PSL1GHT and SDK), and the libraries the app links: libcurl 8.24, Mbed TLS 3.6 (LTS) and zlib 1.4, built by [tools/ps3-portlibs/build.sh](../tools/ps3-portlibs/build.sh) into `$PS3DEV/pkgm-portlibs`, apart from PS3DK's own `portlibs`. On a Mac it runs natively:

1. Build that PS3DK from source as its `docs/building.md` describes, into `~/.ps3dk/<tag>/ps3dev` (about 16 minutes on an M-series Mac).
2. Build the libraries: `PS3DEV=~/.ps3dk/<tag>/ps3dev PSL1GHT=$PS3DEV/ps3dk PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH bash tools/ps3-portlibs/build.sh <work folder>`.

```sh
tools/build-ps3.sh          # dist/ps3/UP0001-PKG228000_00-PKGMANAGERPS3001.pkg
tools/build-ps3.sh all      # build/ps3/out/EBOOT.BIN (signed, for the console) and PKGManager.self
tools/build-ps3.sh clean
```

`tools/build-ps3.sh` looks for the toolchain in `~/.ps3dk/$PS3DK_TAG/ps3dev` (`PS3DK_TAG` defaults to `v0.36.0-fixes`); `PS3DK_PREFIX` names another folder. A clean build takes about 15 s on an M-series Mac.

The Docker image ([tools/ps3-build.Dockerfile](../tools/ps3-build.Dockerfile)) is what CI, releases and `PS3_BUILD=docker` use: it builds PS3DK from source at `PS3DK_COMMIT` (`PS3DK_REF` names the image and the CI caches), then the libraries, and adds NVIDIA's Cg for `cgcomp` on amd64. CI does not build it on every run: the `ps3-image` workflow builds it once on amd64 (about an hour) and pushes it to GHCR as `ghcr.io/hunterbowten/ps3-pkg-manager-build:<PS3DK_REF>-<hash>`, where the hash covers the Dockerfile and `tools/ps3-portlibs/` (`tools/ps3-image.sh` prints the name). It runs on pushes to `main` that change those, and by hand (Actions > ps3-image > Run workflow). `build` and `release` pull that image; when it is not there yet (a pull request that changes the Dockerfile, or before `ps3-image` has finished) they build it themselves from the GitHub Actions cache, without pushing it. To move to another PS3DK, change `PS3DK_COMMIT` and `PS3DK_REF` in the Dockerfile and `PS3DK_REF` in `build.yml` and `release.yml`; the commit must stay reachable in the fork (merged into `main` or tagged). `PS3_PLATFORM=linux/arm64` builds and runs the image natively on an Apple silicon Mac (no Cg, so only `SHADERS=prebuilt`).

What PS3DK changes for the app:

- **32-bit pointers and `off_t`** (ILP32). Files over 2 GiB go through `lib::seek_file`, `lib::file_position` and `lib::resize_file` in `source/core/fs.h`, which the PS3 backs with `sysLv2FsLSeek64` and `sysLv2FsTruncate`; never `fseeko`, `ftello`, `truncate` or `stat` sizes on files that can be large.
- **Threads:** libstdc++ has real `std::thread`, `std::mutex` and guarded statics; pthreads come from PS3DK's `librt`.
- **The heap** is one arena sized at link time (`PS3TC_HEAP_SIZE` in `platform_ps3.cpp`, 150 MiB); PS3DK's default of 64 MiB is too small for the full catalog.
- [source/platform/ps3dk_compat.h](../source/platform/ps3dk_compat.h), included into every file, keeps the third-party C (libntfs) building with newlib 4.4.

#### The libraries (curl, Mbed TLS, zlib)

[tools/ps3-portlibs/build.sh](../tools/ps3-portlibs/build.sh) pins each library's version and SHA-256 and builds it for the PS3. Both builds run it, so they link the same library code. What the PS3 needs:

- **Mbed TLS:** no `/dev/urandom` and no `clock_gettime`, so entropy (`sysGetRandomNumber`) and the millisecond clock (`sysGetSystemTime`) come from [platform_ps3.c](../tools/ps3-portlibs/platform_ps3.c) through Mbed TLS's documented hooks. Its socket and timing modules are left out, because curl does its own I/O. It's built thread-safe on pthreads, because downloads run TLS on several threads, and without its assembly (`MBEDTLS_HAVE_ASM` off): the PowerPC64 bignum assembly loads pointers as 8 bytes and crashes under 32-bit pointers.
- **libcurl:**
  - `--disable-socketpair`: the PS3 has no `socketpair`, and curl 8 otherwise fails every transfer with "Out of memory".
  - `SOCK_CLOEXEC=0`: the PS3's `fcntl` has no `FD_CLOEXEC`.
  - [curl-ps3-nonblock.patch](../tools/ps3-portlibs/curl-ps3-nonblock.patch) makes sockets non-blocking with `setsockopt(SO_NBIO)`. curl 7.64 ignored a failed `fcntl` and left its sockets blocking; curl 8 gives up instead.

To change a version, edit `build.sh`, then give the image a new tag. `tools/build-ps3.sh` builds the image only when its tag is missing, so the tag must change in `tools/build-ps3.sh`, `tools/ci-local.sh` and `.github/workflows/`. For the native build, run `build.sh` again (step 2 above). Test HTTPS in RPCS3: the app's firmware-TLS fallback (`http: libcurl TLS failed … trying the firmware's TLS` in the log) can hide a broken curl.

#### The RSX shaders

The shaders in `source/platform/shaders/` are Cg, and compiling them needs NVIDIA's Cg library, which exists only for x86. So the compiled `.vpo` / `.fpo` are committed in `source/platform/shaders/compiled/`, with the SHA-256 of the sources they came from (`SOURCES.sha256`). The native build uses them. The Docker build (and CI) compiles the shaders and fails if the result differs from the committed files. Either build fails if a shader source no longer matches `SOURCES.sha256`. After editing a shader:

```sh
PS3_BUILD=docker tools/build-ps3.sh update-shaders   # then commit source/platform/shaders/compiled/
```

`cgcomp` compiles with `-fastprecision`, which lets Cg put arithmetic into half-precision (fp16) registers. That is fine for `ui`, `solid` and `textured`, but not for distances in pixels: at fp16 a length near 150 is only accurate to 0.125 px. The shaders listed in `SHADER_FULL_PRECISION` in `Makefile.ps3` (`shape`, `textured_rounded`) are compiled with `-Wcg,-nofastprecision` (all fp32); check a new shader's registers with `cgcomp -f -d` in the image (`R` registers are fp32, `H` are fp16). `shape`, `textured_rounded` and the vertex program `ui_shape` are used only when the data flag file `gpu_shape_program` exists (off by default until a console run).

Add `JOBS=2` if Docker drops the container during the build; set `PS3_IMAGE` to use an image of your own. The version is set in `version.json` only, as SemVer (`MAJOR.MINOR.PATCH`); tag releases `v` plus that version (`v1.2.3`). PARAM.SFO takes only `NN.NN`, so the package gets `MAJOR` as two digits and `MINOR` and `PATCH` as one each (`1.2.3` becomes `01.23`), which keeps the console's order the same as SemVer's: `MAJOR` goes up to 99, `MINOR` and `PATCH` to 9, and the build stops on any other version. Test builds keep a detailed log from the first line (it can be turned off in Settings, and that is kept); build a public release with `DEBUG_LOG=0` (`tools/build-ps3.sh clean`, then `DEBUG_LOG=0 tools/build-ps3.sh pkg`).

### Checking before a push

`tools/ci-local.sh` runs what the build workflow runs, on your computer: the layer check, the desktop build and unit tests (Make and CMake), the ratings, release notes and translation scripts' tests, that the translations' template matches the code, every portable source and test compiled by the Linux GCC of the PS3 build image (the runners use GCC; macOS clang lets a missing `#include` through), and the PS3 package. About two minutes; `--quick` leaves out the two Docker steps, and naming steps runs only those (`tools/ci-local.sh layers desktop`). Logs go to `build/ci-local/`. GitHub's own runners stay free for this public repository, so this is for catching a red run early, not instead of CI.

### Releases

[.github/workflows/release.yml](../.github/workflows/release.yml) publishes a [GitHub release](https://github.com/HunterBowTen/ps3-pkg-manager/releases) only when it is run by hand: Actions > release > Run workflow, with the branch chosen under "Use workflow from". Merging into `main` publishes nothing. To release, bump `app_version` (within the limits above) in your pull request, add its notes as `changelog/<version>.md`, merge it, then run the workflow on `main`. Run on `main`, it publishes the full release `v<version>`, marked Latest, which consoles are offered as an update. Run on any other branch, it publishes a pre-release tagged `v<version>-pre.<commit>` for testers: the app's update check reads only the Latest release, so no console is offered it, and the site is not updated. A version that already has its `v<version>` tag is refused: bump it. The release runs the unit tests, builds the package with `DEBUG_LOG=0`, tags the commit and attaches `PKGManager-<version>.pkg`, its `.sha256` file and the same package as `PKGManager.pkg` (GitHub shows each file's sha256). `PKGManager.pkg` gives the README a download address that always points to the newest release: `releases/latest/download/PKGManager.pkg`. `EBOOT.BIN`, for testers, is only in the `nightly` pre-release. Nothing is committed to `main`.

Each release's notes are written by hand in `changelog/<version>.md`, for the people who install it: one line per change they will notice, each starting with `* `, in plain words (what they can now do or what no longer goes wrong, not how the code changed). The file may start with one `# <name>` line to name the release (`# Homebrew edition`): the release is then titled `PKG Manager v2.0.0 — Homebrew edition`, its notes start with that name, and the app's update log shows it beside the version. The release workflow will not publish a version without that file, and refuses a file with no `* ` lines or with other text in it (`tools/changelog.py check-notes <version>`). The notes on the release page (`tools/release-notes.sh`) are those lines followed by how to install. The app's update log (Settings > About, `changelog.txt` in the package's `USRDIR/assets`) is made when the package is built (`tools/changelog.py app-log`): one page per version up to the one in `version.json`, newest first, from its `changelog/` file, dated by its tag; versions from before these files come from their versioned commit subjects (`<version>: <what changed>`), and it ends with the first release's notes from `tools/changelog-0.0.1.txt`. The app log needs the whole git history: a shallow clone stops the build. Optionally run the ratings workflow first and merge its pull request, so the package has fresh scores.

On a pull request into `main` the release workflow only does a dry run: its summary says whether running the release on `main` after merging would publish, and with which notes, and when it would, it also posts those notes as a comment on the pull request (updated on each push), so you read the published text before you merge. A version bump without its notes file fails this check. To retry a release that failed, run the workflow again.

Every push to `main` also replaces the [`nightly` pre-release](https://github.com/HunterBowTen/ps3-pkg-manager/releases/tag/nightly) (the build workflow): that commit's package (debug log on) and `EBOOT.BIN` as direct downloads, with the commit subjects since the last release as notes. Every build workflow run, pull requests included, keeps the same files as a zipped artifact on the run's page for one day.

The landing page, <https://hunterbowten.github.io/ps3-pkg-manager/>, is what players find from a forum or a search: what PKG Manager is, a Download button for the latest release's `.pkg` (with its version, date, size and sha256), that release's notes without their install part, the screenshots, and the README's Features, Install and Add your lists sections. [.github/workflows/pages.yml](../.github/workflows/pages.yml) builds it and deploys it with GitHub's Pages actions (no `gh-pages` branch, nothing committed; `docs/` is not published). It fetches the latest release from the GitHub API, renders the README and the notes with GitHub's Markdown API, and `tools/site.py` writes `build/site/` from the template in [site/](../site/). It is rebuilt after every release (`release.yml` calls it after publishing, since a release made with the workflow's token starts no other workflow), on every push to `main` that changes `README.md`, `docs/screenshots/`, the icon, `site/` or the builder, and by hand (Actions > pages > Run workflow). A pull request that changes those builds the site without deploying it and keeps it as the run's artifact `site`. `python3 -I tools/site.py` builds a preview offline from the saved inputs in `tools/testdata/site/` (open `build/site/index.html`); `python3 -I tools/test_site.py` tests it. Before the first deploy, the owner sets Settings > Pages > Build and deployment > Source to **GitHub Actions** once; until then the deploy job fails and the build still works.

The app's updater (Settings > System > Software update) takes the first `.pkg` of the latest release, so a release carries exactly one. RPCS3 installs the same package (File > Install Packages/Raps/Edats): there is no separate build for the emulator.

The scores in `assets/ratings.tsv` are refreshed by [.github/workflows/ratings.yml](../.github/workflows/ratings.yml) on the 1st of each month (and by hand), as a pull request. It needs the secret `RATINGS_LISTS` (the content lists' addresses, one per line) and "Allow GitHub Actions to create and approve pull requests" in Settings > Actions > General.

The console and RSX debugging tools (`ps3-run.sh`, `rsx-scenario.sh`, `rsx-numbers.py`, `rsx-scenario-covers.py`, `run-metrics.py`) are not in this repository: they live in a `debugToolChain` folder next to the checkout (`../debugToolChain`), with its own README. They find the checkout as `../pkg-manager-ps3` from their own folder, or through `PKGM_REPO`. The smoke test, `tools/mac-run.sh`, the RPCS3 Docker set-up and the build tools stay here.

To try a change on the console without reinstalling the package, copy `build/ps3/out/EBOOT.BIN` over FTP (webMAN MOD's FTP server) to `/dev_hdd0/game/PKG228000/USRDIR/EBOOT.BIN`, start PKG Manager again, and read its log back from `/dev_hdd0/game/PKG228000/USRDIR/data/pkg-manager.log`. Copy `EBOOT.BIN`, not `PKGManager.self`: only the first is signed as the package signs it (NPDRM), and the console refuses to start the other there with error 80029530 (RPCS3 runs either).

### The desktop build (macOS and Linux)

`make host` builds the app for the computer you are on, for development: it runs without a window, a script presses the buttons and screenshots are saved as PNG files. It uses a PS3-like back end with the XMB-task lookups, so most of the store, catalogue, image and download code is the console's own.

- macOS: `brew install mbedtls@3`, then `make host` (Apple clang; the Makefile finds Homebrew's mbedTLS 3).
- Linux or WSL: mbedTLS development headers and library (`libmbedtls-dev` on Debian-derived systems; mbedTLS 2.28 or 3.6).

`tools/mac-run.sh` runs it against a throwaway data folder (`build/host/run`) with synthetic PKGi lists (17,500 games and 8,000 add-ons), or your own lists with `LISTS=<folder>` (`GAMES.json`, `DLC.json`, `pkgi_*.txt`), and writes screenshots to `build/host/run/shots`. Every package link in the synthetic lists points at a closed local port.

```sh
tools/mac-run.sh                                    # the default walk-through
tools/mac-run.sh "down down x idle shot:details quit"   # your own script
```

The PS3's hard disk is far slower than a computer's: `PKGM_SLOW_FS=28` adds 28 ms to every file-system call (about what one costs on the console), and the log then reports each frame of 100 ms or more with the number of file-system calls the UI thread made in it (`slow frame: ... file-system calls on the UI thread`). `PKGM_FS_TRACE=1` prints each call's path, `TASKS=<n>` sets how many XMB task folders the data folder has (default 6), and `PKGM_CONSOLE_LIMITS=1` uses the console's image-cache budget.

`APP=sdl tools/mac-run.sh` runs the windowed SDL build (`make sdl`) with the same script instead; with `PKGM_RENDERER=gpu` it draws through the GPU path (`gpu_sdl.cpp`), and `PKGM_CONSOLE_LIMITS=1` there also paces frames like the console: one 60 Hz vblank (a fixed 16.7 ms grid, whatever the Mac's display runs at) while something moves, 33 ms otherwise (`PKGM_VBLANK_MS=33` emulates a 30 Hz vblank instead). Without `PKGM_RENDERER=gpu` it keeps a fixed 33 ms. `debugToolChain/rsx-scenario.sh desktop` (or `rpcs3`, in RPCS3 in Docker) runs the RSX drawing scenario: about 40 presses on the store grid, a download from a throttled local server, the Downloads tab, the details screen, back; `debugToolChain/rsx-numbers.py <log>` prints its numbers (UI draw stage, layers rasterised, batches per list, flips, direct quads and atlas uploads, frames a second while moving and the 99th percentile frame interval, the backdrop's bakes and drawing time). `debugToolChain/rsx-scenario.sh rpcs3 --fps 60` lifts the emulator's frame limit for frame timings; `--covers` gives every synthetic title a cover from the local server (so the details screen and Downloads rows draw rounded covers) and `--flag NAME` installs with a data flag file such as `gpu_shape_program` or `renderer_cpu`; `--blur` picks the Ember theme, whose store grid shows the focused title's blurred cover behind it (with `--covers` every move makes a new backdrop; the numbers then include `backdrop_bake`); `SCENARIO_RENDERER=cpu` runs the desktop scenario on the CPU path; `SCENARIO_THEME=tide` (or any theme id) picks the theme; `debugToolChain/rsx-scenario.sh speed` (also with `--covers --blur`) compares a fast download's speed on the desktop while the store grid moves at 60 and at 30 fps.

On the GPU paths the UI thread paces itself (`ui::FramePacer`): one vblank (16 ms at 60 Hz, 20 ms at 50 Hz, read from the video mode on the PS3) while the screen moves (store grid scrolling and focus zoom, tickers, the backdrop's cross-fade), 33 ms for everything else (download progress, spinners, clocks), so the PPU keeps time for downloads and installs. A guard keeps it honest: when drawing a frame takes over 10 ms in 3 of the last 60 frames, moving screens drop to 30 fps until 60 frames in a row draw in under 10 ms; both changes are logged (`video: 30 fps while moving: ...`), and every 10 s a `pacing:` line gives frames a second while moving, the frame interval (average, 99th percentile, longest) and the frames that missed a vblank.

On the GPU paths (RSX and `gpu_sdl.cpp`) text and shapes are drawn from a UI atlas (`source/gfx/ui_atlas.cpp`): each glyph is rasterised once into a 1024 × 1024 texture and drawn as a textured quad; fills and gradients are quads on the atlas's white texel; rounded rectangles, rounded strokes, circles and rings are quarter-corner or disc sprites (made once by the rasteriser, mirrored by their texture coordinates) plus white quads. All of them use one program and texture, so a screen is a few batches, and new or moving text and shapes rasterise no layer. Lines, rounded images and shapes past the size caps (corner radius 128, disc radius 64) stay layers. An empty file `gpu_layers_only` in the data folder (PS3 and desktop) turns this off and draws text and shapes into layers as before, for comparing pictures and numbers during the RSX drawing experiment.

`make tests` builds and runs the unit tests in `tests/` (`make tests ONLY=json` runs the ones whose names contain "json").

The repository has no keys. `PKGM_KEYS_FILE=<path>` points the desktop build and the tests at a [keys file](#keys-file) (for example `~/.config/pkg-manager/keys.txt`, outside the repository); the app otherwise reads `keys.txt` in its data folder. Without it, the tests that need keys (making a RIF) print `skip` and pass, and the app runs with those features off. `tools/homebrew-catalog.py` reads the two package keys from the same file (`PKGM_KEYS_FILE`, else `~/.config/pkg-manager/keys.txt`).

To add an app to the Homebrew tab, open a pull request on [ps3-homebrew-catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog) that adds it to `catalog/sources.json` (its README lists the fields). That repository builds the list the app reads and republishes it once a day. A change in this repository does not reach the app.

`tools/homebrew-sources.json` is read only by `tools/homebrew-catalog.py`, which builds a HOMEBREW.json on your own computer, for example for a list of your own. Each project links to its own GitHub release asset: `repo` (owner/name), `asset` (a regular expression, needed when a release has more than one .pkg) and `category` (Utilities, Media, Emulators, Games or Other); optional `name`, `description`, `developer`, `prerelease` (take the newest release even if it is a pre-release) and `version` (`"sfo"`: the package's own APP_VER instead of the release tag).

[.github/workflows/build.yml](../.github/workflows/build.yml) does the same on GitHub for every push to `main` and every pull request (desktop build and tests on Ubuntu, then the PS3 package in the cached build image), and keeps the package and EBOOT as the run's artifact.

How downloads, installs, licences, game pages and connections work is in [docs/DETAILS.md](DETAILS.md).

## Smoke tests

[SMOKE-TESTS.md](SMOKE-TESTS.md) lists the end-to-end checks, and `tools/smoke.sh` runs them: `tools/smoke.sh` for the desktop cases (about 4 minutes), `--all` adds the SDL app, a clean PS3 build and an RPCS3 run. Run it before a release and after large changes.

## Translations

The code is written in English, and the English is the key: `T("Settings")` looks it up in the chosen language and returns the English itself when that language has no translation. Each language is one [gettext](https://www.gnu.org/software/gettext/manual/html_node/PO-Files.html) file, `assets/i18n/<code>.po`, shipped in the package (`USRDIR/assets/i18n`) and read at run time: only the chosen language's. The template of every text, `assets/i18n/pkg-manager.pot`, is made from the code by `tools/i18n.py`; CI fails when it does not match the code, and prints each language's coverage.

| Code | Language | Plural forms | State |
| --- | --- | --- | --- |
| `en` | English | 2 | the source |
| `uk` | Українська | 3 (one, few, many) | reviewed |
| `de` `fr` `es` `it` `pt-PT` `pt-BR` `pl` `cs` `nl` `ru` `ja` `ko` `zh-Hans` `zh-Hant` `vi` `fil` `id` | | 1 to 3, from each file's header | machine drafts (`X-Draft` in the header): native review welcome |

The console's language picks the first start's: German, French, Spanish, Italian, Dutch, both Portuguese, Polish, Russian, Japanese, Korean and both Chinese map to theirs; any other (Swedish, Turkish, Finnish, Danish, Norwegian) is English. Ukrainian, Czech, Vietnamese, Filipino and Indonesian are never a console setting: choose them in Settings. A saved choice no longer offered (Swedish and Turkish, until 2026-12) falls back to the console's language. On the desktop build, `PKGM_LANG` sets it (`PKGM_LANG=de tools/mac-run.sh`).

### Adding a text

1. Write the English in the code, short (it fills fixed buttons, tabs and rows), and translate it where it is used:
   - `T("Settings")`; a composed text as a whole, with `{1}`..`{9}` for its parts: `Tf("Downloading {1}", {name})`, so a translation can put them in its own order;
   - a count with both English forms: `Tn(n, "{1} title", "{1} titles", {count})`; each language gives as many forms as its plural rule has;
   - a text kept in a variable or a table and translated later with `T(label)`: mark it where it is written, `N_("Store")` (`Nn_("{1} file", "{1} files")` for a count). The marker does nothing at run time; it is how the template finds it.
2. Run `python3 -I tools/i18n.py extract` (writes the template) and `python3 -I tools/i18n.py update` (adds the new text, empty, to every `.po`, and drops texts the code no longer has). Commit the template and the `.po` files with the code.
3. Translate it where you can; an empty translation shows the English.

Not translated: game names, paths, sizes, the log, product names, and the XMB's own menu names (Game, Package Manager, Install Package Files, Delete), which the console shows in English.

### Adding a language

1. Add it to `kLanguages` in [source/core/i18n.cpp](../source/core/i18n.cpp) (its code and its name in itself), and its console setting to `system_language()` in [source/platform/platform_ps3.cpp](../source/platform/platform_ps3.cpp) if the PS3 has one.
2. Copy the template to `assets/i18n/<code>.po` and fill its header: `Language: <code>` and the language's `Plural-Forms` (the [CLDR / gettext rules](https://www.gnu.org/software/gettext/manual/html_node/Plural-forms.html); a C expression of `n`).
3. Add its expected plural forms to `i18n_plural_rules` in [tests/test_i18n.cpp](../tests/test_i18n.cpp).
4. Its script must be in the fonts: Latin (Vietnamese included), Greek and Cyrillic are in Noto Sans, cut down by `tools/latin-fonts.sh` to those scripts and common symbols, without hinting (the renderer does not use it); Japanese, Korean and Chinese in Noto Sans JP, KR, SC and TC, cut down by `tools/cjk-fonts.sh` to the characters their translation files use. Any other Japanese, Korean or Chinese character, as in game names, is drawn with the console's own fonts in `/dev_flash/data/font` (`SCE-PS3-NR-R-JPN.TTF`, `SCE-PS3-YG-R-KOR.TTF`, `SCE-PS3-DH-R-CGB.TTF`), loaded on first use; desktop builds show those characters as boxes. After a Japanese, Korean or Chinese file changes, run `tools/cjk-fonts.sh` (Docker) to cut them again; the unit test `i18n_every_glyph_draws` names any character a font lacks.
5. Check every screen on the desktop build (`PKGM_LANG=<code> tools/mac-run.sh`) and in RPCS3: the texts must fit their buttons, tabs and rows.

### Contributing a translation

Edit `assets/i18n/<code>.po` with any text editor, [Poedit](https://poedit.net) or a hosting service such as Weblate, and open a pull request. In each entry, `msgid` is the English and `msgstr` your translation (a count has `msgstr[0]`, `msgstr[1]`... in the order of the header's plural rule).

- Keep every `{1}`, `{2}`... the English has, each once, where your grammar wants it.
- Keep it about as short as the English: most texts fill a fixed button, tab or row. The `#:` line names the source files that use a text, for context.
- An entry marked `#, fuzzy` or left empty shows the English.
- Then run `python3 -I tools/i18n.py check`: it names any `{n}` lost or added, a wrong number of plural forms, or a text the code no longer has, and prints your file's coverage.
- When a machine draft has been read through by a native speaker, remove `X-Draft` from its header.

## Credits and licence

PKG Manager is free software under the [GNU GPL v3](../LICENSE); third-party licences are listed in [NOTICE](../NOTICE).

- RIF signing uses mbedTLS under Apache-2.0.
- NTFS drives: [libntfs_ext](https://github.com/Estwald/libntfs_ext) by Estwald, after NTFS-3G and libntfs-wii. exFAT drives: [FatFs](https://elm-chan.org/fsw/ff/) by ChaN.
- HTTPS: [libcurl](https://curl.se) with [mbedTLS](https://www.trustedfirmware.org/projects/mbed-tls/) and zlib (built by `tools/ps3-portlibs/build.sh`).
- Built with [PS3DK](https://github.com/FirebirdTA01/PS3DK) and its [PSL1GHT](https://github.com/ps3dev/PSL1GHT).
- Game details from the PlayStation Store. Screenshots and box art from [libretro-thumbnails](https://github.com/libretro-thumbnails). Cover art from [GameTDB](https://www.gametdb.com).
- Third-party libraries, fonts and certificates are listed in [NOTICE](../NOTICE); their licences ship in the package's `USRDIR/licenses/` folder.

PKG Manager is not affiliated with or endorsed by Sony Interactive Entertainment. No games or PKGs are included or distributed with this app.
