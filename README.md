# PKG Manager for PS3 and RPCS3

[![Downloads][img_downloads]][app_downloads] [![Release][img_latest]][app_latest] [![License][img_license]][app_license]

**PKG Manager is a homebrew app that downloads and installs .pkg files on your PS3 or in the RPCS3 emulator, without the hassle.**

Inspired by [PKGi](https://github.com/bucanero/pkgi-ps3) and [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3), but written from scratch to be fast and modern, with a lot of features of its own.

I built PKG Manager for my own PS3. It turned out so good that I decided to share it with the community.

It is written from scratch in C++. The PS3's RSX graphics chip draws every frame, so browsing stays smooth even with large lists.

You add your own content lists, for example homebrew apps, your own package backups, themes or demos, and PKG Manager turns them into a store you can browse: covers, details, search, sorting and filters. Downloads are fast and can be resumed, and finished packages go to the PS3's own installer.

![PKG Manager 2.0: the built-in homebrew catalog, here its emulators](docs/screenshots/homebrew-catalog.png)

**[Watch the PKG Manager 2.0 tour on YouTube](https://youtu.be/VIXc48DAbrs)**

> [!IMPORTANT]
> **PKG Manager comes with no content.** Its only built-in list address is the [homebrew catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog) on the Homebrew tab: free homebrew apps from their authors' own releases. Every other tab shows only the lists you add yourself, and you are responsible for having the right to download and install what they point to.

**Comments, ideas, suggestions?** You can contact [me](https://github.com/HunterBowTen) on GitHub.

## Features

* **Built-in homebrew catalog:** the Homebrew tab starts with apps taken from their authors' own releases and refreshed every 6 hours. Packages with a SHA-256 checksum (most of them) are checked against it, and installed apps show **Update available** when a newer version is out. A Homebrew list you already had, by web address or as a local file, is kept.
* **A smooth, modern interface:** a store-style grid with covers, a details page for every title and smooth animations, drawn by the RSX at 720p or 1080p.
* **Easy to use:** browse, press <kbd>START</kbd> to queue a title, and the PS3 installs it from the XMB when it is done.
* **A tab for each package type:** apps and games, themes, avatars, demos and more.
* **Sorting and filtering:** sort by popularity, score, name, size or release year; filter by region, genre, score and install status (installed or not installed), and clear every filter at once. The filters that are on show next to the title count.
* **Search** by name with the on-screen keyboard.
* **I'm feeling lucky:** 10 random titles from the tab you are on, from the button beside the search field.
* **Game details:** overview, publisher, release date, genre, players and age rating, screenshots and the game's own XMB background, cached for offline use.
* **Fast, resumable downloads:** 4 connections per file, and a queue you can reorder that is kept across restarts. Free space is checked before each download.
* **Background downloads** through the PS3's own Download Manager, so a download continues after you close the app.
* **Any drive:** the internal hard disk or a USB drive formatted FAT32, exFAT or NTFS.
* **Music and sound effects:** 8 background music tracks to choose from, a volume setting, and sounds for moving, selecting and finished downloads.
* **Themes:** 7 themes, starting on Wave in Blue, most with extra colour sets.
* **19 languages:** English, Українська, Deutsch, Français, Español, Italiano, Português (Portugal), Português (Brasil), Polski, Čeština, Nederlands, Русский, 日本語, 한국어, 简体中文, 繁體中文, Tiếng Việt, Filipino and Bahasa Indonesia. The app starts in your console's language when it is one of these.
* **Plenty of settings:** download destination, content sources, theme, colours, grid size, music, sound effects, the tab to start on, default sort and regions, scores on covers, the XMB icon, resolution, language and more.
* **Update check:** a few seconds after it starts, PKG Manager checks for a new version and offers to download it for you to install from the XMB. **Settings > System > Software update** checks again any time.

### Notes:

* **Long names** scroll sideways on the selected title instead of being cut off.

## Runs everywhere: PS3 and RPCS3

PKG Manager fully supports both the real console and [RPCS3](https://rpcs3.net), the PS3 emulator, from the same `.pkg` file:

* **PS3:** any console running HEN or CFW (Evilnat, Cobra or similar) with a network connection.
* **RPCS3 on Windows, macOS or Linux:** no console needed. Browse your own lists, download and install packages right in the emulator, on the computer you already use.

Every release is tested on a real PS3 and in RPCS3.

### Use it in RPCS3

1. Install the PS3 system software in RPCS3: **File > Install Firmware**.
2. Install PKG Manager: **File > Install Packages/Raps/Edats**, then pick `PKGManager.pkg`. It appears in RPCS3's game list.
3. Start it from the game list, [add your lists](#add-your-lists) and download a title.
4. On the **Downloads** tab, press <kbd>✕</kbd> on the finished download (**Send to XMB**), then quit PKG Manager.
5. Choose **File > Boot VSH/XMB**, go to **Game > ★ Install** and install the package. Leave with **Emulation > Stop**, press **Refresh**, and the title is in your game list.

PKG Manager knows when it runs in the emulator and shows these steps itself. The full guide, with RPCS3's keys and fixes for common problems, is [Install a package in RPCS3](docs/PLAY-ON-RPCS3.md).

## Download

Get the [latest version here][app_latest].

The newest package always has the same address, so you can open it in the PS3's web browser or fetch it from a computer:

```
curl -LO https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest/download/PKGManager.pkg
```

### Changelog

Each version's notes are on the [releases][app_downloads] page, and in the app under **Settings > System > About PKG Manager**.

## Install

1. Copy the `.pkg` to a USB drive (or to `/dev_hdd0/packages/` over FTP) and install it from **Game > Package Manager > Install Package Files**. In RPCS3, see [Runs everywhere](#runs-everywhere-ps3-and-rpcs3).
2. Start **PKG Manager** from the XMB's **Network** column.
3. Add your content lists, as described below.

## Add your lists

PKG Manager is empty until you give it lists. Each tab (PS3, Themes and so on) has its own list, and a tab appears once its list has entries.

### Ways to add your lists

* **On the console:** **Settings > Content > Content sources**, pick a tab and type its list's web address. At start, PKG Manager checks lists with an address for changes (at most every 6 hours) and downloads the ones that changed; **Settings > Content > Update lists now** checks straight away. The last copy is used offline.
* **From a USB drive:** save a small `pkg-manager-sources.json` file with your list addresses on a USB drive, then choose **Settings > Content > Content sources > Import from USB**.
* **Local files:** copy list files over FTP to `/dev_hdd0/game/PKG228000/USRDIR/data/ContentJSONs/`, then choose **Settings > Content > Content sources > Reload content lists**.

### Optional extras

* **[Keys file](docs/DEVELOPMENT.md#keys-file):** PKG Manager ships no keys. A few extras need the PS3's format keys in a text file you supply (`keys.txt`): avatar and theme pictures, and the icons and backgrounds read from game packages. Browsing, downloading, installing and background downloads work without it.
* **Your own details:** `metadata.json` adds or corrects a title's details without editing its list.

File names, exact formats and examples for all of these are in the [developer guide](docs/DEVELOPMENT.md#adding-content).

## List formats

PKG Manager works out each list's format from its contents, not from its name. It reads three formats:

* **Title lists** (TSV or CSV), with or without a header row:

  ```
  Title ID,Region,Name,PKG direct link,Content ID,File Size
  ABCD00000,US,Package name,https://example.com/package.pkg,UP0000-ABCD00000_00-0000000000000000,12345678
  ```

* **Package databases**, one package per line, separated by semicolons or commas:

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
| | <kbd>□</kbd> | Search, I'm feeling lucky |
| | <kbd>△</kbd> | Sort & filter |
| | <kbd>○</kbd> | Quit |
| Title page | <kbd>✕</kbd> | Download, download in background, launch |
| | <kbd>START</kbd> | Title options |
| Downloads | <kbd>✕</kbd> | Pause or resume; send a finished package to the XMB |
| | <kbd>□</kbd> | Stop (the partial file is kept), or delete the file |
| | <kbd>L2</kbd> / <kbd>R2</kbd> | Move a download up or down the queue |

Finished packages are installed from the XMB: **Game > ★ Package Manager > ★ PlayStation™Network Content**. Until then they stay on the Downloads tab as **Waiting in XMB**.

### Notes

* A downloaded update waits in the XMB under **★ PlayStation™Network Content**. Close PKG Manager, then install it there.
* Delete installed games from the XMB (**△ > Delete**), so the XMB forgets them too.

## Screenshots

<table>
  <tr>
    <td><img src="docs/screenshots/homebrew-update.png" alt="A homebrew app's page with Update available"></td>
    <td><img src="docs/screenshots/homebrew-categories.png" alt="Homebrew categories"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/theme-ember.png" alt="The Homebrew tab in the Ember theme"></td>
    <td><img src="docs/screenshots/downloads-install-all.png" alt="Finished downloads, ready to install all at once"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/game-details.png" alt="A title's page"></td>
    <td><img src="docs/screenshots/sort-filter.png" alt="Sort &amp; filter"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/theme-tide.png" alt="The Tide theme"></td>
    <td><img src="docs/screenshots/downloads.png" alt="The Downloads tab with a download in progress"></td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/sound.png" alt="Music and sound settings"></td>
    <td><img src="docs/screenshots/settings.png" alt="Settings"></td>
  </tr>
</table>

The homebrew shown is the real catalog. The other titles, their covers and details are placeholders.

## Q&A

1. **Where do I get content lists?**

   The Homebrew tab starts with the built-in [homebrew catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog). For every other tab, make your own in one of the [formats above](#list-formats), for example for your own package backups.

2. **A download says "Not enough free space". What now?**

   The partial download is kept. Free some space on the destination drive, then choose **Retry** to continue from where it stopped.

3. **Can I download to a USB drive formatted NTFS or exFAT?**

   Yes. The XMB cannot install from those drives, so PKG Manager copies the package to the console first when you send it to the XMB.

4. **Something went wrong. How do I report it?**

   Open an [issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues) and add what you can:

   * **A photo of the screen.** If PKG Manager froze or stayed on a black screen while starting, start it again: it opens a report with the step it stopped at and the last lines of its log. Take a photo of that screen and attach it. A photo of any other error helps too.
   * **The log, if you can copy it off the console.** `/dev_hdd0/game/PKG228000/USRDIR/data/pkg-manager.log` is the current run and `pkg-manager.prev.log` the one before it, which is the one to send after a freeze. Copy them with webMAN MOD's FTP server, or to a USB drive with a file manager such as multiMAN or IRISMAN, and remove any list addresses before you post them.

## Credits

* [PKGi PS3](https://github.com/bucanero/pkgi-ps3): the inspiration for PKG Manager, and the list format it reads.
* [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3) by [jw-notes](https://github.com/jw-notes): the interface layout PKG Manager carries over.
* [PSL1GHT](https://github.com/ps3dev/PSL1GHT) and [PS3DK](https://github.com/FirebirdTA01/PS3DK): the open-source PS3 SDK and toolchain.
* Cover art from [GameTDB](https://www.gametdb.com), game details from the PlayStation Store, screenshots and box art from [libretro-thumbnails](https://github.com/libretro-thumbnails).
* The libraries PKG Manager uses and their licences are listed in [NOTICE](NOTICE).

## Building

You need [PS3DK](https://github.com/FirebirdTA01/PS3DK) (it brings its own PSL1GHT and SDK) and the libraries built by `tools/ps3-portlibs/build.sh`. Then:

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
