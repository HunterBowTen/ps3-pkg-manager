# Lists and settings

The Homebrew tab includes a [catalog of free apps](https://github.com/HunterBowTen/ps3-homebrew-catalog). Use this guide to add your own lists, import existing sources or edit the settings file.

All files below live in PKG Manager's data folder on the console, `/dev_hdd0/game/PKG228000/USRDIR/data/`. Reach it over FTP, for example with webMAN MOD's FTP server.

## Contents

- [How lists are loaded and updated](#how-lists-are-loaded-and-updated)
- [Four ways to add lists](#four-ways-to-add-lists)
- [Source names](#source-names)
- [The settings file: config.json](#the-settings-file-configjson)
- [Import from USB: pkg-manager-sources.json](#import-from-usb-pkg-manager-sourcesjson)
- [PKGi-PS3 import](#pkgi-ps3-import)
- [Local list files](#local-list-files)
- [List formats](#list-formats)
- [Title details: metadata.json](#title-details-metadatajson)
- [Your own colours: colours.json](#your-own-colours-coloursjson)
- [Servers that need a cookie or token](#servers-that-need-a-cookie-or-token)

## How lists are loaded and updated

- A list with a web address is downloaded the first time it is added, then saved. After that PKG Manager starts from the saved copy, also offline, and makes no list requests on its own.
- **Update lists now** (in **Sort & filter** or **Settings > Content**) checks every list with an address for changes and downloads the ones that changed. It shows a progress bar and can be used once per session.
- A list that cannot be reached keeps its saved copy; the others still update.
- A tab with no address uses its local file, if there is one. A tab appears once its list has entries.
- The **PS3** list is the games list: its PS2, PS1 and PSP titles, demos and apps move to their own tabs.

## Four ways to add lists

| Way | How |
| --- | --- |
| On the console | Open **Settings > Content > Content sources**, pick a tab and select **Add source**. |
| From a USB drive | Put [`pkg-manager-sources.json`](#import-from-usb-pkg-manager-sourcesjson) at the root of a FAT32 USB drive, then **Content sources > Import from USB**. |
| From PKGi-PS3 | Nothing to do: its addresses and lists are [taken automatically](#pkgi-ps3-import). |
| Local files | Copy [list files](#local-list-files) to `ContentJSONs/` over FTP, then **Content sources > Reload content lists**. |

## Source names

Each tab can combine several lists. Select an existing web source to edit, disable, enable or remove it. Disabling keeps the address for later. Removing the last web source returns the tab to local files.

PKG Manager reads enabled web sources in the order shown, then files in the tab's [local folder](#local-list-files) in filename order. When two lists contain the same package, the earlier list takes priority. PKG Manager checks the download URL and content ID, keeping different regions and versions separate. The usual catalog memory limits still apply.

Use the following names in `config.json` and the USB import file. USB import accepts any letter case.

| Name | Tab | Local file | PKGi file and key |
| --- | --- | --- | --- |
| `games` | PS3 (and the PS2, PS1, PSP, demo and app titles in it) | `GAMES.json` or `pkgi_games.txt` | `pkgi_games.txt`, `url_games` |
| `DLC` | DLC | `DLC.json` or `pkgi_dlcs.txt` | `pkgi_dlcs.txt`, `url_dlcs` |
| `demos` | Demos | `DEMOS.json` or `pkgi_demos.txt` | `pkgi_demos.txt`, `url_demos` |
| `themes` | Themes | `THEMES.json` or `pkgi_themes.txt` | `pkgi_themes.txt`, `url_themes` |
| `avatars` | Avatars | `AVATARS.json` or `pkgi_avatars.txt` | `pkgi_avatars.txt`, `url_avatars` |
| `tools` | Tools | `TOOLS.json` or `pkgi_tools.txt` | `pkgi_tools.txt`, `url_tools` |
| `other` | None: its titles join the games list and go to the PS3, PS2, PS1, PSP, demo and app tabs | `OTHER.json` or `pkgi.txt` | `pkgi.txt`, `url` |
| `PS1` | PS1 | `PS1.json` | |
| `PS2` | PS2 | `PS2.json` | |
| `PSP` | PSP | `PSP.json` | |
| `apps` | Apps | `APPS.json` or `pkgi_apps.txt` | `pkgi_apps.txt`, `url_apps` |
| `updates` | Updates | `UPDATES.json` or `pkgi_updates.txt` | `pkgi_updates.txt`, `url_updates` |
| `homebrew` | Homebrew (the built-in catalog unless you set your own) | `HOMEBREW.json` | |
| `emulators` | Emulators | `EMULATORS.json` or `pkgi_emulators.txt` | `pkgi_emulators.txt`, `url_emulators` |

## The settings file: config.json

`config.json` holds PKG Manager's settings. The app writes it whenever a setting changes, so edit it only while PKG Manager is closed. The parts you may want to edit by hand:

```json
{
  "PREFERENCES": {
    "CONTENT_URLS": {
      "games": "https://example.com/lists/PS3_GAMES.tsv",
      "DLC": "https://example.com/lists/PS3_DLCS.tsv",
      "demos": "",
      "themes": "",
      "avatars": ""
    },
    "DOWNLOADS": {
      "downloadPath": "/dev_hdd0/packages/",
      "downloadToUsb": false
    },
    "HTTP_HEADERS": {},
    "HTTP_HEADERS_BY_HOST": {}
  },
  "FILTERING": {
    "REGIONS": ["Europe", "USA"]
  }
}
```

- `CONTENT_URLS` accepts a single address or an array of addresses per [source name](#source-names). Existing settings need no changes. When saving, the app keeps the first address as a string for older versions and writes extra addresses to `PREFERENCES.ADDITIONAL_CONTENT_URLS`. Disabled addresses appear in `PREFERENCES.DISABLED_CONTENT_URLS`. Older versions only read the first address, even if disabled.
- `DOWNLOADS`: where packages are saved. `downloadPath` is `/dev_hdd0/packages/` or the root of a USB drive such as `/dev_usb000/`.
- `HTTP_HEADERS`, `HTTP_HEADERS_BY_HOST`: see [Servers that need a cookie or token](#servers-that-need-a-cookie-or-token).
- `FILTERING.REGIONS`: the regions shown, any of `Asia`, `Europe`, `Japan` and `USA`.

Everything else in the file (theme, language, sort, music and so on, mostly under `PKGMANAGER`) is set from **Settings** and **Sort & filter**. Keys PKG Manager does not know are kept as they are.

## Import from USB: pkg-manager-sources.json

**Settings > Content > Content sources > Import from USB** reads `pkg-manager-sources.json` from the root of a USB drive. It can be a whole `config.json`, just its `CONTENT_URLS` object, or only the lines inside it:

```
"games": "https://example.com/lists/PS3_GAMES.tsv",
"DLC":   "https://example.com/lists/PS3_DLCS.tsv"
```

Only `http://` and `https://` addresses are imported. A single URL updates the first address and keeps additional sources. An array replaces the sources for that category. Categories left out keep their settings.

To combine two emulator lists, save this as `pkg-manager-sources.json` with your own URLs.

```json
{
  "emulators": ["https://example.com/emulators.tsv", "https://example.org/ports.json"]
}
```

## PKGi-PS3 import

When PKGi-PS3 is installed (`/dev_hdd0/game/NP00PKGI3/USRDIR/`), PKG Manager takes from it, each time it starts:

- the list addresses in PKGi's `config.txt` (`url_games`, `url_dlcs`, `url_demos`, `url_themes`, `url_avatars`, `url_updates`, `url_apps`, `url_emulators`, `url_tools`, and `url`, PKGi's list of titles with no type), but only into sources that have no address yet;
- PKGi's list files (`pkgi_games.txt` and the others in the [table above](#source-names)), copied once to `ContentJSONs/` when there is no file of that name.

Each address and file is taken only once: one you remove in PKG Manager is not added back. The record is `pkgi-imported` in the data folder; delete it to import from PKGi again. PKGi itself is never changed.

## Local list files

To combine local files, create a folder under `ContentJSONs/` using the lowercase source name. For example, put `arcade.tsv` and `consoles.tsv` in `ContentJSONs/emulators/`, then select **Content sources > Reload content lists**. The app reads `.tsv`, `.csv`, `.txt` and `.json` files in that folder even when web sources are enabled.

Copy lists to `ContentJSONs/` in the data folder, named as in the [table](#source-names), then choose **Content sources > Reload content lists**. When a tab has both a `.json` and a `pkgi_*.txt` file, the `.json` file is used. A list may be up to 16 MB; on the PS3 a JSON list may be up to 4 MB.

## List formats

PKG Manager detects the format from the file contents. Rows without a download link or a name are skipped. JSON entries also need a title ID and a size. Text lists can show packages with unknown sizes.

### PKGi-PS3 database

One package per line, separated by semicolons or commas, in this order: content ID, type, name, description, RAP, URL, size, checksum, date, region. A value that holds the separator goes in double quotes.

```
UP0000-ABCD00000_00-0000000000000000;0;Package name;Description;;https://example.com/package.pkg;12345678;;2026-01-01;US
```

The fifth field is the licence (RAP, 32 hex digits).

### Title lists (TSV or CSV)

For TSV files without a header, the standard layout puts the size in column nine. A shorter layout can put the size in bytes in column seven after the content ID. A value that looks like a date, such as `20250301`, is read as a size when other rows near the top of the list hold sizes in that column. If every such value looks like a date, add a `File Size` header to make the meaning clear. The app also recognizes `File Size (Bytes)`, `Size (Bytes)` and `Filesize`.

Tab- or comma-separated, with a header row (first column `Title ID`) or with the title ID in the first column:

```
Title ID	Region	Name	PKG direct link	RAP	Content ID	Last Modification Date	Download .RAP file	File Size
ABCD00000	US	Package name	https://example.com/package.pkg	00112233445566778899AABBCCDDEEFF	UP0000-ABCD00000_00-0000000000000000	2026-01-01 00:00:00		12345678
```

With a header, columns are found by name, in any order and any letter case: `Title ID`, `Region`, `Name`, `PKG direct link` (or `URL`), `Content ID`, `RAP`, `Download .RAP file` (or `RAP URL`), `Last Modification Date` and `File Size` (or `Size`). Other columns are ignored. `RAP` gives the licence, and `Download .RAP file` a separate RAP link.

### JSON lists

Each key in `DATA` is the package's download address:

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

- Required: `title_id`, `name` and `size`.
- Optional: `content_id`, `rap` and `rap_url` (licences and background downloads), `cover_url`, and the details `description`, `developer`, `publisher`, `genres`, `players`, `languages`, `rating` and `release_date` (`YYYY-MM-DD`, `YYYY-MM` or `YYYY`).
- Homebrew lists can also give `sha256` (64 hex digits; a finished download that does not match is deleted), `app_ver` (the package's `APP_VER`, for **Update available**) and `homebrew_category` (`Utilities`, `Media`, `Emulators`, `Games` or `Other`).

A Homebrew entry whose address is a GitHub release file and that has no `release_date` is checked against the repository's latest release (one GitHub API call per repository, at most every 6 hours).

## Title details: metadata.json

To add or correct a title's details without editing its list, create `metadata.json` in the data folder, keyed by title ID:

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

## Your own colours: colours.json

To use your own colours, create `colours.json` in the data folder. **Settings > Colours** then offers one more choice for every theme, named by `name` (or **Custom**). It starts from the theme's first colour set and replaces the colours you list, as `#RRGGBB`:

```json
{
  "name": "Neon",
  "bg": "#100020",
  "bg_top": "#3A0A5C",
  "accent": "#FF3CAC",
  "focus": "#FF3CAC",
  "cta": "#FF3CAC",
  "cta_text": "#FFFFFF"
}
```

| Key | Colours |
| --- | --- |
| `bg`, `bg_top` | the background, its bottom and top |
| `surface`, `surface_hi` | panels, rows and menus, and their raised parts |
| `text`, `muted`, `faint` | text, secondary text and the faintest text |
| `accent`, `accent_text` | the selected row and the text on it |
| `focus` | the ring around the selected title |
| `divider` | lines between sections |
| `error`, `success`, `warning` | messages and states |
| `cta`, `cta_text` | the main button on a title's page and its text |

PKG Manager reads the file at start and each time you change the theme or the colours, so after editing it over FTP, choose the colours again. A key it does not know, or a colour it cannot read, is skipped and named in the log.

## Servers that need a cookie or token

If a list server or package host needs a cookie, a token or another header, add it to `config.json` under `PREFERENCES` while PKG Manager is closed:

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

- `HTTP_HEADERS` go to every server; `HTTP_HEADERS_BY_HOST` only to the host named (any case; add `:port` to match one port only). A host's header replaces an every-server header of the same name.
- They are sent with list downloads, package downloads and a list's separate RAP links, not with covers, game details or PKG Manager's own update check.
- On a redirect to another host, or from `https://` to `http://`, a cookie, `Authorization` or any header whose name holds "auth", "token", "key", "secret", "session" or "pass" is not passed on.
- Headers PKG Manager sets itself (`Range`, `Host`, `Connection` and the like), values that are not text in quotes, and values with a line break are skipped, with the reason in the log.
- They are written to the log by name only, never with their values.
- **Download in background** is not offered for those servers: the PS3's Download Manager cannot send headers.
