# PKG Manager

[![Downloads][img_downloads]][app_downloads] [![Release][img_latest]][app_latest] [![License][img_license]][app_license]

Browse the built-in Homebrew catalog, add your own lists and download PS3 packages on your console or computer.

**[Download PKGManager.pkg][pkg]** · [Desktop downloads and release notes][app_latest] · [Video tour](https://youtu.be/m9YGpDkvAw0)

https://github.com/user-attachments/assets/be5b62e3-a9c9-4cb4-bc16-4ba82030fe74

Inspired by [PKGi](https://github.com/bucanero/pkgi-ps3) and [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3).

## Supported platforms

- **PS3** — Download and install packages directly on a console running HEN or CFW.
- **[RPCS3](docs/PLAY-ON-RPCS3.md)** — Install the same [PKGManager.pkg][pkg] in the PS3 emulator.
- **[Windows, Linux and macOS](docs/DOWNLOADS.md#download-on-a-computer)** — Use the desktop app to download packages and copy them to a USB drive for your PS3.

![Homebrew catalog in PKG Manager](docs/screenshots/homebrew-catalog.png)

## Install

On a PS3 running HEN or CFW, follow these steps to install PKG Manager.

1. Copy [PKGManager.pkg][pkg] to the root of a FAT32 USB drive or upload it to `/dev_hdd0/packages/` over FTP.
2. On the XMB, open **Game → Package Manager → Install Package Files** and select the package.
3. Open **Network → PKG Manager**.

To update the app, go to **Settings → System → Software update**.

## Features

- Search by title or filter by region, genre, score or install status.
- Queue downloads to the internal drive or USB and resume them after restarting the app.
- Install packages directly from FAT32, exFAT or NTFS USB drives.

## Add your lists

Open **Settings → Content → Content sources**, choose a tab and select **Add source**. Repeat to combine several lists in one tab. PKG Manager checks saved lists for changes when it starts, at most once every 6 hours; press **△** and choose **Update lists now** to check at once. Only add content you have permission to download and install.

## Guides

- [Downloads, USB installation and troubleshooting](docs/DOWNLOADS.md) · [Controller shortcuts](docs/DEVELOPMENT.md#controls)
- [List formats, imports and settings](docs/CONFIG.md) · [Avatar and theme previews](docs/DEVELOPMENT.md#keys-file)
- [Build from source](docs/DEVELOPMENT.md#building-from-source)

## Credits

[PKGi PS3](https://github.com/bucanero/pkgi-ps3) inspired the app, which also reads its list format. The interface follows the layout of [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3) by [jw-notes](https://github.com/jw-notes). See [credits](docs/DEVELOPMENT.md#credits-and-licence) and [third-party licences](NOTICE).

Brewology forum: [HunterBowTen](https://www.brewology.com/forum/memberlist.php?mode=viewprofile&u=405726)

[GNU GPL v3](LICENSE) · PKG Manager is not affiliated with or endorsed by Sony Interactive Entertainment.

[pkg]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest/download/PKGManager.pkg
[app_latest]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest
[app_downloads]: https://github.com/HunterBowTen/ps3-pkg-manager/releases
[app_license]: LICENSE
[img_downloads]: https://img.shields.io/github/downloads/HunterBowTen/ps3-pkg-manager/total.svg?maxAge=3600
[img_latest]: https://img.shields.io/github/release/HunterBowTen/ps3-pkg-manager.svg?maxAge=3600
[img_license]: https://img.shields.io/github/license/HunterBowTen/ps3-pkg-manager.svg?maxAge=2592000
