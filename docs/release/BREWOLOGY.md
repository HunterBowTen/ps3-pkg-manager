# Brewology submission (draft)

Fill in `<version>` and the date when you submit. Brewology's form fields are in bold.

**Name:** PKG Manager

**Version:** `<version>` (from `version.json`)

**Author:** AndriiKr

**Category:** PS3 > Homebrew > Applications (Utilities)

**Platform / requirements:**
- A PS3 with custom firmware (CFW) or PS3HEN enabled
- A network connection (Wi-Fi or cable)
- Optional: a USB drive in FAT32, exFAT or NTFS to download to
- Also runs in the RPCS3 emulator

**Licence:** GNU GPL v3 or later, with attribution terms (see NOTICE)

**Source code:** https://github.com/HunterBowTen/ps3-pkg-manager

**Download:** https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest (`PKGManager-<version>.pkg`, with a `.sha256` file)

**Icon:** `assets/ps3/ICON0.PNG` (320 x 176, the download arrow on a purple tile)

## Short description (one line)

A store-style package manager for PS3: browse the lists you add, download PKG files fast to the console or USB, and install them through the XMB.

## Long description

PKG Manager is a package manager for the PlayStation 3 that runs entirely on the console. You give it your own content lists (PKGi-PS3 database format, PKGi-style CSV/TSV title lists, or JSON); it shows them as a store with covers, details pages, search and filters, downloads the packages, and hands them to the console's own installer.

**PKG Manager ships no content, no list addresses and no keys.** It is empty until you add your own lists and files, and you are responsible for having the right to download and install what they point to. Browsing, downloading and installing work without any keys. Writing a licence (RIF) from a RAP you supply, and previews read out of packages (avatar and theme pictures, game package icons and XMB backgrounds), need the PS3 format keys, which you provide yourself in an optional keys file (`keys.txt`, see the developer guide).

Features:

- Standalone: no PC needed, everything runs on the PS3
- Lists from a web address, a USB drive or files on the console; existing PKGi lists are imported on first start
- A tab per package type: PS3, PS2 Classics, PS1 Classics, PSP and minis, add-ons, themes, avatars and demos
- Store-style browsing: covers, details pages (overview, publisher, release date, genre, screenshots), search, and Sort & filter by name, size, region, release year, popularity or score; "Installed only" and "I'm feeling lucky"
- Scores: critic and user scores (Metacritic and PlayStation Store data, shipped with the app), on the details page and, if you want, on the covers
- Fast, resumable downloads with up to 8 connections per file, a queue you can reorder, and a free-space check
- Network failures are retried by themselves and continue where they stopped; a download paused by unplugging its USB drive continues when the drive comes back
- Downloads to the internal disk or a USB drive (FAT32, exFAT or NTFS), or in the background through the PS3's own Download Manager
- Send to XMB: finished packages go to Game > Package Manager
- Optional keys file you supply for licences from your own RAPs and package previews; nothing works around it, and key values are never logged or shown
- 19 interface languages, following the console's language on first start
- Themes, sound effects and background music (a recorded piece and eight built-in synthesised ones)
- Offline cache of covers and details; software updates from GitHub Releases inside the app

Not affiliated with or endorsed by Sony Interactive Entertainment.

## Screenshots

The current `docs/screenshots/` files must **not** be used: they show
an old app name and commercial game covers. Take new ones (960 x 540 or 1280 x 720)
on the desktop build or RPCS3 with a list of free homebrew only, then save them under the same names:

| File | What it should show |
| --- | --- |
| `docs/screenshots/store-grid.png` | A store tab with homebrew covers and the side panel |
| `docs/screenshots/game-details.png` | A homebrew app's details page |
| `docs/screenshots/downloads.png` | The Downloads tab with a homebrew package downloading and one ready to install |
| `docs/screenshots/settings.png` | Settings with its sections (Downloads, Content, Appearance, Sound, Defaults, System) |

Check each one before upload: no commercial titles or covers, no list addresses or IP addresses, no licence or key wording, no Sony logos.
