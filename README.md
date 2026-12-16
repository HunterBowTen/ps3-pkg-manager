# PKG Manager for PS3 and RPCS3

[![Downloads][img_downloads]][app_downloads] [![Release][img_latest]][app_latest] [![License][img_license]][app_license]

**PKG Manager is a homebrew app that downloads and installs .pkg files on your PS3 or in the RPCS3 emulator, without the hassle.**

You give it content lists, and it turns them into a store you can browse: covers, details, search, sorting and filters. Downloads are fast and resumable, and finished packages go to the PS3's own installer. It is written from scratch in C++ and drawn by the PS3's RSX, so browsing stays smooth even with large lists. Inspired by [PKGi](https://github.com/bucanero/pkgi-ps3) and [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3).

![PKG Manager: the built-in homebrew catalog](docs/screenshots/homebrew-catalog.png)

**[Watch the PKG Manager 2.0 tour on YouTube](https://youtu.be/VIXc48DAbrs)**

> [!IMPORTANT]
> **PKG Manager comes with no content.** Its only built-in list is the [homebrew catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog): free homebrew apps from their authors' own releases. Every other tab shows only the lists you add yourself, and you are responsible for having the right to download and install what they point to.

## Features

* **Built-in homebrew catalog** with checksums and **Update available** for apps you have installed.
* **A store-style grid** with covers, a page for every title (overview, screenshots, release date, players, age rating) and smooth animations at 720p or 1080p.
* **A tab for each type:** PS3, PS2, PS1, PSP, demos, apps, DLC, themes, avatars, homebrew and more.
* **Search, sorting and filters:** newest, popularity, score, name or size; filter by region, genre, score and install status. **I'm feeling lucky** picks 10 random titles.
* **Fast, resumable downloads:** 4 connections per file, a queue kept across restarts, and background downloads through the PS3's own Download Manager.
* **Any drive:** the internal hard disk or a USB drive (FAT32, exFAT or NTFS).
* **7 themes, music and sound effects, 19 languages**, and an update check for PKG Manager itself.

## Runs everywhere: PS3 and RPCS3

The same `.pkg` runs on a real console and in [RPCS3](https://rpcs3.net), and every release is tested on both:

* **PS3:** any console running HEN or CFW (Evilnat, Cobra or similar) with a network connection.
* **RPCS3 on Windows, macOS or Linux:** no console needed. PKG Manager shows the steps to install what you download in the emulator; the full guide is [Install a package in RPCS3](docs/PLAY-ON-RPCS3.md).

## Install

1. Download the [latest `PKGManager.pkg`][app_latest]. The newest package always has the same address: `https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest/download/PKGManager.pkg`.
2. **PS3:** copy it to a USB drive or to `/dev_hdd0/packages/`, install it from **Game > Package Manager > Install Package Files**, and start **PKG Manager** from the **Network** column.
3. **RPCS3:** **File > Install Firmware**, then **File > Install Packages/Raps/Edats**, and start it from the game list.

Each version's changes are on the [releases][app_downloads] page and in the app under **Settings > System > About PKG Manager**.

## Add your lists

PKG Manager is empty until you give it lists. Each tab has its own list, and a tab appears once its list has entries.

* **On the console:** **Settings > Content > Content sources**, pick a tab and type its list's web address.
* **From a USB drive:** put your list addresses in `pkg-manager-sources.json` on a USB drive, then **Settings > Content > Content sources > Import from USB**.
* **From PKGi:** if PKGi-PS3 is installed, its list addresses and lists are taken automatically.
* **Local files:** copy list files over FTP to `/dev_hdd0/game/PKG228000/USRDIR/data/ContentJSONs/`, then **Content sources > Reload content lists**.

A list is downloaded the first time it is added. After that, the saved copy is used, also offline, and **Update lists now** (in **Sort & filter** or **Settings > Content**) checks every list for changes, once per session.

PKG Manager reads PKGi package databases, title lists (TSV or CSV) and JSON lists, and works out the format from the contents. **Every format, the settings file and examples are in [Lists and settings](docs/CONFIG.md).** The optional keys file is in the [developer guide](docs/DEVELOPMENT.md#keys-file).

## Usage

| Where | Button | Action |
| --- | --- | --- |
| Everywhere | <kbd>L1</kbd> / <kbd>R1</kbd> | Previous / next tab |
| Store | <kbd>✕</kbd> / <kbd>START</kbd> | Open the title / add it to the download queue |
| | <kbd>□</kbd> / <kbd>△</kbd> / <kbd>○</kbd> | Search / sort & filter / quit |
| Title page | <kbd>✕</kbd> | Download, download in background, launch |
| Downloads | <kbd>✕</kbd> | Pause or resume; send a finished package to the XMB |
| | <kbd>□</kbd> | Stop, or delete the file |
| | <kbd>L2</kbd> / <kbd>R2</kbd> | Move a download up or down the queue |

Finished packages are installed from the XMB: **Game > ★ Package Manager > ★ PlayStation™Network Content**. Delete installed games from the XMB (**△ > Delete**) so it forgets them too.

![A title's page](docs/screenshots/game-details.png)

## Q&A

1. **Where do I get content lists?** The Homebrew tab has the built-in catalog. For the other tabs, add your own lists, for example for your own package backups.
2. **"Not enough free space"?** The partial download is kept. Free some space, then choose **Retry**.
3. **Something went wrong?** Open an [issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues) with a photo of the screen and, if you can, the log: `/dev_hdd0/game/PKG228000/USRDIR/data/pkg-manager.log` (and `pkg-manager.prev.log` after a freeze). Remove any list addresses before you post it.

## Credits

* [PKGi PS3](https://github.com/bucanero/pkgi-ps3): the inspiration, and the list format it reads.
* [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3) by [jw-notes](https://github.com/jw-notes): the interface layout.
* [PSL1GHT](https://github.com/ps3dev/PSL1GHT) and [PS3DK](https://github.com/FirebirdTA01/PS3DK): the open-source PS3 SDK and toolchain.
* Cover art from [GameTDB](https://www.gametdb.com), details from the PlayStation Store, screenshots and box art from [libretro-thumbnails](https://github.com/libretro-thumbnails). Libraries and their licences are in [NOTICE](NOTICE).

## Building

With [PS3DK](https://github.com/FirebirdTA01/PS3DK) and the libraries from `tools/ps3-portlibs/build.sh`, run `tools/build-ps3.sh pkg`. A desktop build (`make host`) runs the same interface without a console. See the [developer guide](docs/DEVELOPMENT.md#building-from-source).

## License

PKG Manager is free software under the [GNU GPL v3][app_license]. Not affiliated with or endorsed by Sony Interactive Entertainment.

[app_downloads]: https://github.com/HunterBowTen/ps3-pkg-manager/releases
[app_latest]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest
[app_license]: LICENSE
[img_downloads]: https://img.shields.io/github/downloads/HunterBowTen/ps3-pkg-manager/total.svg?maxAge=3600
[img_latest]: https://img.shields.io/github/release/HunterBowTen/ps3-pkg-manager.svg?maxAge=3600
[img_license]: https://img.shields.io/github/license/HunterBowTen/ps3-pkg-manager.svg?maxAge=2592000
