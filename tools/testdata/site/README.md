<div align="center">
  <img src="assets/ps3/ICON0.PNG" alt="PKG Manager for PS3" width="320" height="176">

  <h1>PKG Manager</h1>

  A package manager for the PlayStation 3: browse the content lists you add, download PKG files and install them through the XMB.

  <p>
    <img alt="Platform" src="https://img.shields.io/badge/PS3-HEN%20%2F%20CFW-003791">
    <img alt="Lists" src="https://img.shields.io/badge/lists-PKGi%20%7C%20JSON-6a4bd8">
    <img alt="Status" src="https://img.shields.io/badge/status-early%20release-c77d00">
    <a href="LICENSE"><img alt="Licence" src="https://img.shields.io/badge/licence-GPLv3-blue"></a>
  </p>
</div>

> [!IMPORTANT]
> **PKG Manager comes with no content and no list addresses.** It shows only the lists you add yourself, and you are responsible for having the right to download and install what they point to.

## Features

- **Standalone:** no PC needed; everything runs on the PS3.
- **CSV, TSV and JSON lists:** PKGi-style title lists and PKGi-PS3 databases with tabs, commas or semicolons, and JSON lists, from a web address, a USB drive or files on the console. Existing PKGi lists are imported on first launch.
- **Every package type the PS3 installs:** PS3, PS2 Classics, PS1 Classics, PSP and minis, add-ons, themes and avatars, each on its own tab.
- **Store-style browsing:** covers, details pages, search, and **Sort & filter** by name, size, region, release year, popularity or score, with one-region view by default.
- **Scores:** critic and user scores (Metacritic and PlayStation Store data, shipped with the app), shown on the details page and, if you want, on the covers.
- **Fast, resumable downloads:** up to 8 connections per file, a queue you can reorder, kept across restarts, with a free-space check before each download.
- **Any drive:** the console's hard disk or a USB drive in FAT32, exFAT or NTFS.
- **Background downloads** through the PS3's own Download Manager, so they continue with the app closed.
- **Install through the XMB:** a finished package goes to the console's Package Manager, the same way PKGi does it.
- **Offline cache** of covers and details, nine themes, English and Ukrainian.

<p align="center"><img src="docs/screenshots/settings.png" alt="PKG Manager Settings: download destination, connections, content sources and theme" width="640"></p>

## Install

1. Download the `.pkg` from [Releases](https://github.com/HunterBowTen/ps3-pkg-manager/releases).
2. Copy it to a USB drive (or to `/dev_hdd0/packages/` over FTP) and install it from **Game > Package Manager**.
3. Start **PKG Manager** from the XMB's **Network** column.

Needs a PS3 with HEN or CFW and a network connection. New versions are offered in **Settings > Software update**.

## Add your lists

PKG Manager is empty until you give it lists. A list is a text file with one package per line (or a JSON file); each tab has its own list.

### Tabs

| Tab | Config key | Local file |
| --- | --- | --- |
| PS3 games | `games` | `GAMES.json` or `pkgi_games.txt` |
| PS2 / PS1 / PSP | `PS2` / `PS1` / `PSP` | `PS2.json` / `PS1.json` / `PSP.json` |
| Add-ons | `DLC` | `DLC.json` or `pkgi_dlcs.txt` |
| Demos | `demos` | `DEMOS.json` or `pkgi_demos.txt` |
| Themes | `themes` | `THEMES.json` or `pkgi_themes.txt` |
| Avatars | `avatars` | `AVATARS.json` or `pkgi_avatars.txt` |
| Updates / Apps / Homebrew / Emulators | `updates` / `apps` / `homebrew` / `emulators` | `UPDATES.json` / `APPS.json` / `HOMEBREW.json` / `EMULATORS.json` |

PS2, PS1 and PSP titles found in the `games` list go to their own tabs by themselves. A tab appears once its list has entries.

### Three ways to add a list

1. **On the console:** **Settings > Content sources**, pick a tab, type the list's address.
2. **From a USB drive:** save `pkg-manager-sources.json` at the root of a FAT32 drive, then **Settings > Content sources > Import from USB**. Keys are the config keys above (any case); only `http://` and `https://` values are used; keys you leave out keep their address.

   ```json
   {
     "games": "https://example.com/games.tsv",
     "DLC":   "https://example.com/dlc.tsv"
   }
   ```

   A whole `config.json` (`PREFERENCES.CONTENT_URLS`) or a bare `CONTENT_URLS` object is accepted too.
3. **Local files:** copy the files over FTP to `/dev_hdd0/game/PKG228000/USRDIR/data/ContentJSONs/` under the names above (any of the formats below fits any name), then **Settings > Reload content lists**. If a tab has both, the `.json` file wins.

Lists with an address are downloaded again each time PKG Manager starts; the last copy is used offline. If PKGi is installed, its lists and addresses are copied once on first launch.

### List formats

The format and the separator (tab, comma or semicolon) are detected from the file's contents, not its name. A value that contains the separator goes in double quotes (`"Name, with comma"`; `""` inside is a quote). Rows without a download address (`http://` or `https://`) or a size in bytes are skipped.

**1. Title list with a header row**, tab- or comma-separated (TSV or CSV). The header must start with `Title ID`; the other columns are matched by name (any case, any order), and unknown columns are ignored.

```
Title ID,Region,Name,PKG direct link,Content ID,File Size
ABCD00000,US,Package name,https://example.com/package.pkg,UP0000-ABCD00000_00-0000000000000000,12345678
```

| Header | Required | Value |
| --- | --- | --- |
| `Title ID` | yes | 9 characters, e.g. `ABCD00000` |
| `Name` | yes | shown name |
| `PKG direct link` or `URL` | yes | package address |
| `File Size` or `Size` | yes | bytes |
| `Region` | no | `US`, `EU`, `JP`, `ASIA` or `ALL` (also `USA`, `EUR`, `JPN`) |
| `Content ID` | no | 36 characters; needed for background downloads |
| `Last Modification Date` | no | `YYYY-MM-DD…` |

Without a header row the order is: Title ID, Region, Name, URL, licence, Content ID, date, licence URL, size.

**2. PKGi-PS3 database, no header**, semicolon- or comma-separated (PKGi-PS3's `pkgi.txt` layout; such files are often named `.csv`). Lines starting with `#` are comments.

```
UP0000-ABCD00000_00-0000000000000000;0;Package name;Description;;https://example.com/package.pkg;12345678;;2026-01-01;US
UP0000-ABCD00001_00-0000000000000001,0,Package name,Description,,https://example.com/package.pkg,12345678,
```

Fields: content ID, type, name, description, licence, URL, size, checksum, date, region (the last two are optional). Content ID, name, URL and size are required; the title ID is read from the content ID.

**3. JSON** (the `DATA` format). Each key under `DATA` is a package address:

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

`title_id`, `name` and `size` are required. Other optional fields (`release`, `description`, `publisher`, `genres` and more) are in the [developer guide](docs/DEVELOPMENT.md#making-your-own-lists).

## More

- [Developer guide](docs/DEVELOPMENT.md): every feature, controls, settings, files on the console, custom HTTP headers, building from source.
- [How it works](docs/DETAILS.md).
- Reporting a problem: attach `/dev_hdd0/game/PKG228000/USRDIR/data/pkg-manager.log`.

## Licence

Free software under the [GNU GPL v3](LICENSE); third-party licences are listed in [NOTICE](NOTICE). Not affiliated with or endorsed by Sony Interactive Entertainment.
