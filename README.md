# PKG Manager for PS3

[![Downloads][img_downloads]][app_downloads] [![Release][img_latest]][app_latest] [![License][img_license]][app_license]

PKG Manager lets you browse homebrew, check for updates and download packages on your PS3, in RPCS3 or on your computer (Windows, macOS and Linux).

**[Download PKGManager.pkg][pkg]** · [Release notes][app_latest] · [Watch the 2.0 tour](https://youtu.be/VIXc48DAbrs)

I built PKG Manager so I could browse my collection from the couch, pick a title with my controller and download it straight to my PS3.

Inspired by [PKGi](https://github.com/bucanero/pkgi-ps3) and [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3).

![Homebrew apps in the PKG Manager catalog](docs/screenshots/homebrew-catalog.png)

## Install

### PS3

You'll need HEN or CFW and a network connection for downloads.

1. Copy [PKGManager.pkg][pkg] to the root of a FAT32 USB drive or to `/dev_hdd0/packages/` over FTP.
2. On the XMB, open **Game → Package Manager → Install Package Files** and select the package.
3. Launch **PKG Manager** from the **Network** column.

To update PKG Manager, open **Settings → System → Software update** and follow the instructions on screen.

### RPCS3

If you haven't installed the PS3 firmware yet, use **File → Install Firmware**. Then choose **File → Install Packages/Raps/Edats**, select the [same package][pkg] and launch PKG Manager from the game list.

[How to install downloaded packages in RPCS3](docs/PLAY-ON-RPCS3.md)

### Windows, macOS and Linux

Download the archive for your system from the [latest release][app_latest], unpack it and open PKG Manager. Each archive has a README.txt with the details. The desktop apps download packages to your computer; copy them to a USB drive and install them with PKG Manager on the PS3.

## Features

- **Install games straight from a USB drive.** Put a PKG on a FAT32, exFAT or NTFS USB drive, open **Downloads** and press **X**: PKG Manager unpacks it onto the PS3 without copying the package first and uses the licence file from your list or the drive's `exdata` folder. PKG Manager mounts exFAT and NTFS drives itself, so no extra plugin is needed.
- **Desktop apps for Windows, macOS and Linux.** Browse the same lists and download on your computer. Licence files from your list are saved in an `exdata` folder beside the downloads, ready to copy to the USB drive.
- Browse the [Homebrew catalog](https://github.com/HunterBowTen/ps3-homebrew-catalog) without adding a list. Apps come from their developers' releases.
- See which installed homebrew apps have updates available.
- Search by title or filter by region, genre, score and install status.
- Pause downloads and resume them after restarting the app.
- Download to the internal drive or a FAT32, exFAT or NTFS USB drive.
- Send [background downloads](docs/DEVELOPMENT.md#background-downloads) to the PS3 Download Manager. Restart the console to start them.
- Choose from seven themes and 19 languages.

![A title page with cover art and game details](docs/screenshots/game-details.png)

## Add your lists

For your own packages, open **Settings → Content → Content sources**, choose a tab and enter the list URL. The tab appears once the list has entries. Only add content you have permission to download and install.

PKG Manager saves each list for offline use. To refresh your lists, press **△** and choose **Update lists now**. You can do this once per session.

The [lists and settings guide](docs/CONFIG.md) covers USB and FTP setup, automatic PKGi-PS3 imports and examples for JSON, TSV and CSV files.

For avatar and theme previews, see the [optional keys file](docs/DEVELOPMENT.md#keys-file).

## Controls

| Where | Button | Action |
| --- | --- | --- |
| Catalog | L1 / R1 | Switch tabs |
| Catalog | ✕ | Open a title |
| Catalog | START | Add to the download queue |
| Catalog | □ | Search |
| Catalog | △ | Sort, filter or update lists |
| Catalog | ○ | Quit |
| Downloads | ✕ | Pause, resume or send a finished package to the XMB |
| Downloads | □ | Stop a download or delete the file |
| Downloads | L2 / R2 | Move a download up or down the queue |

After sending a package to the XMB, install it from **Game → ★ Package Manager → ★ PlayStation™Network Content**.

## Troubleshooting

**Missing a title?** Press **△** and check **Regions**. By default, the catalog shows your region.

**Out of space?** Free up space and choose **Retry**. PKG Manager keeps the partial download.

**Crash or freeze?** [Open an issue](https://github.com/HunterBowTen/ps3-pkg-manager/issues/new/choose) with a photo and the steps that led to it. Logs are in `/dev_hdd0/game/PKG228000/USRDIR/data/`. Attach `pkg-manager.log` or, after restarting, `pkg-manager.prev.log`. Remove private URLs and credentials first.

## Building

See the [developer guide](docs/DEVELOPMENT.md#building-from-source) for PS3 and desktop builds.

## Credits

* [PKGi PS3](https://github.com/bucanero/pkgi-ps3): the inspiration, and the list format it reads.
* [FPKGi+](https://github.com/jw-notes/FPKGiPLUS-PS3) by [jw-notes](https://github.com/jw-notes): the interface layout.
* [PSL1GHT](https://github.com/ps3dev/PSL1GHT) and [PS3DK](https://github.com/FirebirdTA01/PS3DK): the open-source PS3 SDK and toolchain.
* Cover art from [GameTDB](https://www.gametdb.com), details from the PlayStation Store, screenshots and box art from [libretro-thumbnails](https://github.com/libretro-thumbnails). Libraries and their licences are in [NOTICE](NOTICE).

## License

PKG Manager is free software under the [GNU GPL v3][app_license]. Not affiliated with or endorsed by Sony Interactive Entertainment.

[pkg]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest/download/PKGManager.pkg
[app_downloads]: https://github.com/HunterBowTen/ps3-pkg-manager/releases
[app_latest]: https://github.com/HunterBowTen/ps3-pkg-manager/releases/latest
[app_license]: LICENSE
[img_downloads]: https://img.shields.io/github/downloads/HunterBowTen/ps3-pkg-manager/total.svg?maxAge=3600
[img_latest]: https://img.shields.io/github/release/HunterBowTen/ps3-pkg-manager.svg?maxAge=3600
[img_license]: https://img.shields.io/github/license/HunterBowTen/ps3-pkg-manager.svg?maxAge=2592000
