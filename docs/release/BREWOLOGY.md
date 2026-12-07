# Brewology submission (draft)

Fill in `<version>` and the date when you submit. Brewology's form fields are in bold.

**Name:** PKG Manager

**Version:** `<version>` (from `version.json`)

**Author:** HunterBowTen

**Category:** PS3 > Homebrew > Applications (Utilities)

**Platform / requirements:**
- A PS3 with custom firmware (CFW) or PS3HEN enabled
- A network connection (Wi-Fi or cable)
- Optional: a USB drive in FAT32, exFAT or NTFS to download to
- Also runs in the RPCS3 emulator

**Licence:** GNU GPL v3 or later, with attribution terms (see NOTICE)

**Source code:** https://github.com/HunterBowTen/ps3-pkg-manager

**Download:** https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest (`PKGManager-<version>.pkg` with a `.sha256` file, and the same package as `PKGManager.pkg`)

**Icon:** `assets/ps3/ICON0.PNG` (320 x 176, the download arrow on a purple tile)

## Short description (one line)

A store-style package manager for PS3: browse the lists you add, download PKG files fast to the console or USB, and install them through the XMB.

## Long description

PKG Manager is a package manager for the PlayStation 3 that runs entirely on the console. You give it your own content lists (CSV/TSV title lists, package databases or JSON), for example homebrew apps, your own package backups, themes or demos; it shows them as a store with covers, details pages, search and filters, downloads the packages, and hands them to the console's own installer.

**PKG Manager ships no content, no list addresses and no keys.** It is empty until you add your own lists and files, and you are responsible for having the right to download and install what they point to. Browsing, downloading and installing work without any keys. Previews read out of packages (avatar and theme pictures, package icons and XMB backgrounds) need the PS3 format keys, which you provide yourself in an optional keys file (`keys.txt`, see the developer guide).

Features:

- Standalone: no PC needed, everything runs on the PS3
- Lists from a web address, a USB drive or files on the console
- A tab for each package type: apps and games, themes, avatars, demos and more
- Store-style browsing: covers, details pages (overview, publisher, release date, genre, screenshots), search, and Sort & filter by name, size, region, release year or popularity; "Installed only" and "I'm feeling lucky"
- Fast, resumable downloads with up to 8 connections per file, a queue you can reorder, and a free-space check
- Network failures are retried by themselves and continue where they stopped; a download paused by unplugging its USB drive continues when the drive comes back
- Downloads to the internal disk or a USB drive (FAT32, exFAT or NTFS), or in the background through the PS3's own Download Manager
- Send to XMB: finished packages go to Game > Package Manager
- Optional keys file you supply for package previews; nothing works around it, and key values are never logged or shown
- 19 interface languages, following the console's language on first start
- Themes, sound effects and background music (eight built-in synthesised pieces)
- Offline cache of covers and details; software updates from GitHub Releases inside the app

Not affiliated with or endorsed by Sony Interactive Entertainment.

## Screenshots

Use the files in `docs/screenshots/` (1280 x 720). Every title, cover and detail in them is a placeholder, so they show no commercial game art:

| File | What it shows |
| --- | --- |
| `docs/screenshots/store-grid.png` | The PS3 tab with covers |
| `docs/screenshots/game-details.png` | A title's page |
| `docs/screenshots/downloads.png` | The Downloads tab with one download running and four queued |
| `docs/screenshots/sort-filter.png` | Sort & filter, with I'm feeling lucky |
