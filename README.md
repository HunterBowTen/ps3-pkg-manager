# PKG Manager for PS3

[![Downloads][img_downloads]][app_downloads] [![Release][img_latest]][app_latest] [![License][img_license]][app_license]

**PKG Manager is a homebrew app that downloads and installs `.pkg` files directly on your PS3, with no PC in the middle.**

I built PKG Manager for my own PS3. It turned out so good that I decided to share it with the community.

It is a modern rewrite of FPKGi+: the interface layout carries over, but the app underneath is new. It was inspired by [PKGi](https://github.com/bucanero/pkgi-ps3) and is written from scratch in C++ with [PSL1GHT](https://github.com/ps3dev/PSL1GHT). The PS3's RSX graphics chip draws every frame, so browsing stays smooth even with tens of thousands of titles in your lists.

You add your own content lists (PKGi lists work as they are), and PKG Manager turns them into a store you can browse: covers, game details, scores, search, sorting and filters. Downloads are fast and can be resumed, and finished packages go to the PS3's own installer.

![PKG Manager: the PS3 tab with covers and scores](docs/screenshots/store-grid.png)

> [!NOTE]
> **Public beta.** PKG Manager is ready to use, but it is new to the community. If something goes wrong, please [open an issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues/new/choose) with your log file.

> [!IMPORTANT]
> **PKG Manager comes with no content and no list addresses.** It shows only the lists you add yourself, and you are responsible for having the right to download and install what they point to.

**Comments, ideas, suggestions?** You can contact [me](https://github.com/HunterBowTen) on GitHub.

## Features

* **A smooth, modern interface:** a store-style grid with covers, a details page for every title and smooth animations, drawn by the RSX at 720p or 1080p.
* **Easy to use:** browse, press <kbd>START</kbd> to queue a title, and the PS3 installs it from the XMB when it is done.
* **Every package type the PS3 installs:** PS3, PS2 Classics, PS1 Classics, PSP and minis, DLC, demos, themes and avatars, each on its own tab.
* **Sorting and filtering:** sort by popularity, name, size, release year or score; show one region or several; set a minimum critic or user score; show only installed titles.
* **Search** by name with the on-screen keyboard.
* **I'm feeling lucky:** don't know what to play? Get 10 random titles from the tab you are on.
* **Scores:** Metacritic critic scores and user scores, on the details page and, if you like, on the covers.
* **Game details:** overview, publisher, release date, genre, players and age rating, screenshots and the game's own XMB background, cached for offline use.
* **Fast, resumable downloads:** up to 8 connections per file, and a queue you can reorder that is kept across restarts. Free space is checked before each download.
* **Background downloads** through the PS3's own Download Manager, so a download continues after you close the app.
* **Any drive:** the internal hard disk or a USB drive formatted FAT32, exFAT or NTFS.
* **[Licences](docs/DEVELOPMENT.md#licences):** a RAP from your list, or one you already have on the console, is turned into a licence (RIF) for your console's account, the same way PKGi does it. PKG Manager creates no keys.
* **Music and sound effects:** 9 background music tracks to choose from, a volume setting, and sounds for moving, selecting and finished downloads.
* **Themes:** 9 themes, from the dark default Obsidian to Retro arcade, most with extra colour sets.
* **19 languages:** English, Українська, Deutsch, Français, Español, Italiano, Português (Portugal), Português (Brasil), Polski, Čeština, Nederlands, Русский, 日本語, 한국어, 简体中文, 繁體中文, Tiếng Việt, Filipino and Bahasa Indonesia. The app starts in your console's language when it is one of these.
* **Plenty of settings:** download destination, connections, content sources, theme, colours, grid size, music, sound effects, the tab to start on, default sort order and regions, resolution, language and more.
* **Self-updating:** **Settings > Software update** checks for a new version and downloads it for you.

### Notes:

* **PKGi users have nothing to set up:** on first launch, PKG Manager imports PKGi's lists and list addresses. PKGi itself is not changed.
* **Long names** scroll sideways on the selected title instead of being cut off.
* **Cache images & info** in Settings can fetch the covers and details of every title in the background, so pages open without waiting.

## Runs everywhere: PS3 and RPCS3

PKG Manager fully supports both the real console and [RPCS3](https://rpcs3.net), the PS3 emulator, from the same `.pkg` file:

* **PS3:** any console running HEN or CFW (Evilnat, Cobra or similar) with a network connection.
* **RPCS3:** install the `.pkg` with **File > Install Packages/Raps/Edats** and start it from the game list. Browsing, downloads and installs all work. PKG Manager knows when it runs in the emulator and shows RPCS3's own install steps.

New to RPCS3? The guide [Download, install and play a game in RPCS3](docs/PLAY-ON-RPCS3.md) walks through it step by step.

## Download

Get the [latest version here][app_latest].

The newest package always has the same address, so you can open it in the PS3's web browser or fetch it from a computer:

```
curl -LO https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest/download/PKGManager.pkg
```

### Changelog

Each version's notes are on the [releases][app_downloads] page, and in the app under **Settings > About PKG Manager**.

## Install

1. Copy the `.pkg` to a USB drive (or to `/dev_hdd0/packages/` over FTP) and install it from **Game > Package Manager > Install Package Files**. In RPCS3, see [Runs everywhere](#runs-everywhere-ps3-and-rpcs3).
2. Start **PKG Manager** from the XMB's **Network** column.
3. Add your content lists, as described below.

## Add your lists

PKG Manager is empty until you give it lists. Each tab (PS3, DLC, Themes and so on) has its own list, and a tab appears once its list has entries.

### Ways to add your lists

* **Already use PKGi?** Nothing to do: your PKGi lists and addresses are imported on first launch.
* **On the console:** **Settings > Content sources**, pick a tab and type its list's web address. Lists with an address are downloaded again each time the app starts, and the last copy is used offline.
* **From a USB drive:** save a small `pkg-manager-sources.json` file with your list addresses on a USB drive, then choose **Settings > Content sources > Import from USB**.
* **Local files:** copy list files over FTP to `/dev_hdd0/game/PKG228000/USRDIR/data/ContentJSONs/`, then choose **Settings > Reload content lists**.

### Optional extras

* **Servers that need a cookie or a token:** add your own HTTP headers, for every server or for one server, in `config.json`.
* **[Keys file](docs/DEVELOPMENT.md#keys-file):** PKG Manager ships no keys. A few extras need the PS3's format keys in a text file you supply (`keys.txt`): turning a RAP into a licence, avatar and theme pictures, and the icons and backgrounds read from game packages. Browsing, downloading, installing and background downloads work without it.
* **Your own details:** `metadata.json` adds or corrects a title's details without editing its list.

File names, exact formats and examples for all of these are in the [developer guide](docs/DEVELOPMENT.md#adding-content).

## List formats

PKG Manager works out each list's format from its contents, not from its name. It reads three formats:

* **PKGi title lists** (TSV or CSV), with or without a header row:

  ```
  Title ID,Region,Name,PKG direct link,Content ID,File Size
  ABCD00000,US,Package name,https://example.com/package.pkg,UP0000-ABCD00000_00-0000000000000000,12345678
  ```

* **PKGi-PS3 databases** (`pkgi.txt` style), separated by semicolons or commas:

  ```
  UP0000-ABCD00000_00-0000000000000000;0;Package name;Description;;https://example.com/package.pkg;12345678;;2026-01-01;US
  ```

* **JSON lists**, which can also carry covers and game details:

  ```json
  {
    "DATA": {
      "https://example.com/package.pkg": {
        "title_id": "ABCD00000",
        "name": "Package name",
        "size": 12345678,
        "region": "USA",
        "content_id": "UP0000-ABCD00000_00-0000000000000000",
        "cover_url": "https://example.com/cover.png"
      }
    }
  }
  ```

Every column and field is described in the [developer guide](docs/DEVELOPMENT.md#making-your-own-lists).

## Usage

| Where | Button | Action |
| --- | --- | --- |
| Everywhere | <kbd>L1</kbd> / <kbd>R1</kbd> | Previous / next tab |
| Store | <kbd>✕</kbd> | Open the title |
| | <kbd>START</kbd> | Add to the download queue |
| | <kbd>□</kbd> | Search |
| | <kbd>△</kbd> | Sort & filter, I'm feeling lucky |
| | <kbd>○</kbd> | Quit |
| Title page | <kbd>✕</kbd> | Download, download in background, launch |
| | <kbd>START</kbd> | Title options |
| Downloads | <kbd>✕</kbd> | Pause or resume; send a finished package to the XMB |
| | <kbd>□</kbd> | Stop (the partial file is kept), or delete the file |
| | <kbd>L2</kbd> / <kbd>R2</kbd> | Move a download up or down the queue |

Finished packages are installed from the XMB: **Game > ★ Package Manager > ★ PlayStation™Network Content**. Until then they stay on the Downloads tab as **Waiting in XMB**.

### Notes

* PKG Manager never installs its own update while it is running. Close it first, then install the update from **Package Manager > Install Package Files**.
* Delete installed games from the XMB (**△ > Delete**), so the XMB forgets them too.

## Screenshots

<table>
  <tr>
    <td><img src="docs/screenshots/game-details.png" alt="A title's page"></td>
    <td><img src="docs/screenshots/sort-filter.png" alt="Sort &amp; filter with I'm feeling lucky"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/theme-arcade.png" alt="The Retro arcade theme"></td>
    <td><img src="docs/screenshots/theme-tide.png" alt="The Tide theme"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/downloads.png" alt="The Downloads tab with a download in progress"></td>
    <td><img src="docs/screenshots/sound.png" alt="Music and sound settings"></td>
  </tr>
</table>

All titles, covers and details in these screenshots are placeholders.

## Q&A

1. **Where do I get content lists?**

   PKG Manager comes with none. Use the lists you already have for PKGi, or make your own in one of the [formats above](#list-formats).

2. **A download says "Not enough free space". What now?**

   The partial download is kept. Free some space on the destination drive, then choose **Retry** to continue from where it stopped.

3. **Can I download to a USB drive formatted NTFS or exFAT?**

   Yes. The XMB cannot install from those drives, so PKG Manager copies the package to the console first when you send it to the XMB.

4. **Something went wrong. How do I report it?**

   Open an [issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues) and attach `/dev_hdd0/game/PKG228000/USRDIR/data/pkg-manager.log`.

## Credits

* [PKGi PS3](https://github.com/bucanero/pkgi-ps3): the inspiration for PKG Manager, and the list format it reads.
* FPKGi+: the interface layout PKG Manager carries over.
* [PSL1GHT](https://github.com/ps3dev/PSL1GHT) and the [ps3toolchain](https://github.com/ps3dev/ps3toolchain): the open-source PS3 SDK.
* Cover art from [GameTDB](https://www.gametdb.com), game details from the PlayStation Store, screenshots and box art from [libretro-thumbnails](https://github.com/libretro-thumbnails).
* The libraries PKG Manager uses and their licences are listed in [NOTICE](NOTICE).

## Building

You need the PS3 toolchain with PSL1GHT. Then:

```
tools/build-ps3.sh pkg
```

The package is written to `dist/ps3/`. A desktop build for macOS and Linux (`make host`) runs the same interface without a console, for development. The [developer guide](docs/DEVELOPMENT.md#building-from-source) covers both, the libraries and the checks to run before a change.

## License

PKG Manager is free software under the [GNU GPL v3][app_license]. Not affiliated with or endorsed by Sony Interactive Entertainment.

[app_downloads]: https://github.com/HunterBowTen/ps3-pkg-manager/releases
[app_latest]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest
[app_license]: LICENSE
[img_downloads]: https://img.shields.io/github/downloads/HunterBowTen/ps3-pkg-manager/total.svg?maxAge=3600
[img_latest]: https://img.shields.io/github/release/HunterBowTen/ps3-pkg-manager.svg?maxAge=3600
[img_license]: https://img.shields.io/github/license/HunterBowTen/ps3-pkg-manager.svg?maxAge=2592000
