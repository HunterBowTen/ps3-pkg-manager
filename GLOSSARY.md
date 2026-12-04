# PKG Manager for PS3

PKG Manager is a package manager that runs on a PS3 with HEN or CFW: it shows the content lists the user adds as a store-style catalogue, downloads their packages and hands them to the console's own installer in the XMB. It ships no content; a desktop build of the same app only downloads.

None of the shared Ambitionz terms (Cipher, Cyra, Creator, Player, Keys, Listing, Submission, Review, Live, Test, Subscription) exist here. **Game** and **Review** appear only in their everyday sense: see Flagged ambiguities.

## Language

### Product and console

**PKG Manager**:
This app: a catalogue, downloader and install hand-off for the user's own content lists.
_Avoid_: PKGi (another app it imports from), the store

**XMB**:
The PS3's own system menu, where packages are installed, launched and deleted.
_Avoid_: dashboard, home screen, system UI

**Package Manager**:
The XMB menu (**Game > Package Manager**) where packages handed over by PKG Manager wait and are installed.
_Avoid_: installer, Package Installer

**Download Manager**:
The PS3's own downloader, which can download a package while PKG Manager is closed.
_Avoid_: background service, system downloader

**Console**:
The PS3's internal hard disk, as a download destination and as the place installed titles live.
_Avoid_: internal storage, HDD, dev_hdd0

**USB drive**:
A removable drive (FAT32, NTFS or exFAT) used as a download destination, numbered by its port.
_Avoid_: external drive, USB stick, ext drive

### Content lists and the catalogue

**Content list**:
A file the user supplies (title list, PKGi database or JSON list) that names packages and where to download them; one per tab.
_Avoid_: database, feed, source, list file

**Content source**:
The web address set for a tab's content list in **Settings > Content sources**.
_Avoid_: content URL (code name), list URL, repo

**Catalogue**:
All titles read from the user's content lists, shown as tabs.
_Avoid_: store (the **Store** tab), library, database

**Tab**:
One section of the catalogue for one kind of content: PS3, PS2, PS1, PSP, DLC, Demos, Themes, Avatars, Homebrew and others; it appears only once its list has entries.
_Avoid_: category (code name), section, page

**Title**:
One entry of the catalogue: a package with its name, title ID, region, size and download address.
_Avoid_: item (code name), game (unless it is one), entry, product

**Versions**:
The other listings of the same title in a tab and region (another package version, a disc and a PSN release, trial and full); one is shown in the grid and the rest appear under **Versions** on its details page.
_Avoid_: other version (code name), duplicate, variant

**Title ID**:
The 9-character ID of a title, such as `NPUB30000`; a game and its add-ons share one.
_Avoid_: game ID, app ID, TID

**Content ID**:
The 36-character ID of one package, such as `UP0000-NPUB30000_00-0000000000000000`; it names licences, background downloads and cached details.
_Avoid_: package ID, product ID

**Region**:
Where a title was released: USA, Europe, Japan or Asia; a tab shows only the console's own region until the user turns others on.
_Avoid_: locale, market, territory

**Add-on**:
Extra content for a game, listed on the DLC tab.
_Avoid_: DLC (the tab's name only), addcont (code name), expansion

**Classic**:
A PS1 or PS2 game re-released as a PS3 package; it gets its own tab and its own case.
_Avoid_: PSX, emulated game, retro game

**Minis**:
Small PSP-format games, shown on the PSP tab.
_Avoid_: mini games, PSP apps

**Homebrew**:
Unofficial apps and emulators from a user-added homebrew content list; never looked up on the PlayStation Store.
_Avoid_: apps, unofficial software

### Title details

**Details page**:
The page a title opens to: its facts, pictures, scores and actions.
_Avoid_: game page, title page, info screen

**Game details**:
The overview, publisher, release date, genre, players and age rating of a title, looked up on the PlayStation Store and cached.
_Avoid_: metadata (code name), info, store data

**Cover**:
The box-art picture of a title in the catalogue grid, from the list, GameTDB, libretro-thumbnails or the PlayStation Store.
_Avoid_: thumbnail, icon, box art

**Case**:
The console-shaped frame a cover is drawn in (PS1, PS2, PSP, PS3 and so on).
_Avoid_: box (code name), frame

**Pictures**:
A title's screenshots and artwork, shown on its details page and full screen.
_Avoid_: gallery, media, images

**Artwork**:
The package's own XMB background, read out of the package.
_Avoid_: PIC1 (code name), background, wallpaper

**Screenshot**:
An in-game picture or title screen of a title, from libretro-thumbnails.
_Avoid_: capture, snapshot

**Score**:
A title's critic score (Metascore) or user score (Metacritic users and PlayStation Store players), 0 to 100, shipped with the app.
_Avoid_: rating (that is the age rating), review, stars

**Popularity**:
How much a title is played on its platform, 0 to 100, shipped with the app; the default sort of game tabs.
_Avoid_: rank, trending

**Sort & filter**:
The menu that orders and narrows a tab by name, size, region, year, popularity, score and genre.
_Avoid_: options (that is a title's **Options**), view settings

**Cache images & info**:
A background run that fetches every title's game details, cover and screenshot thumbnails so pages open without waiting.
_Avoid_: prefetch (code name), warm-up, sync

### Downloading

**Download**:
One package being fetched from its address to a destination, in the download queue.
_Avoid_: job (code name), transfer, task

**Download queue**:
The ordered downloads that run one at a time, kept across restarts.
_Avoid_: job list, pipeline

**Destination**:
Where a download is saved: the console or a USB drive; fixed for each download when it is queued.
_Avoid_: download path, folder, target

**Queued**:
A download waiting its turn.
_Avoid_: pending, scheduled

**Paused**:
A download stopped with its partial file and its place in the queue, continued with **Resume**.
_Avoid_: suspended, on hold

**Stopped**:
A download the user ended with **Stop**: it leaves the queue, its partial file is kept and downloading it again continues from there.
_Avoid_: cancelled (code name), aborted

**Partial download**:
The part of a package saved so far, with its resume data.
_Avoid_: part file, temp file, chunk

**Background download**:
A download handed to the PS3's Download Manager so it runs with PKG Manager closed; it starts after the PS3 restarts.
_Avoid_: system download, direct download (the opposite), offline download

**Connections**:
How many parallel connections one download uses, 1 to 8.
_Avoid_: threads, streams, workers

### Installing

**Package**:
A PS3 install file (`.pkg`) that a title points to.
_Avoid_: PKG file, archive, ROM, game file

**Send to XMB**:
Handing a finished download to the Package Manager by adding an install task; the user then installs it in the XMB.
_Avoid_: install (PKG Manager never installs on the PS3), push, export

**Install task**:
The console's record of a package waiting in the Package Manager.
_Avoid_: XMB task, pending install (code name), install job

**Waiting in XMB**:
A sent package whose install task the user has not installed yet; it stays on the Downloads tab.
_Avoid_: pending, queued for install

**Installed**:
A title whose folder on the console holds its files, marked with a tick in the catalogue.
_Avoid_: owned, present

**Launch**:
Starting an installed PSN title from its details page.
_Avoid_: run, play, boot

**Software update**:
A newer release of PKG Manager itself, checked on GitHub and downloaded as a package the user installs by hand.
_Avoid_: app update, self-update (code name), updater; not a game's **Update**

**Update**:
A patch package for a game, listed on the Updates tab.
_Avoid_: patch (code name), game update; not a **Software update**

### Licences

**Licence**:
What lets PSN content run on the console: a RAP turned into a RIF for the activated account.
_Avoid_: license (US spelling), key, activation, DRM

**RAP**:
The 32-hex-digit licence key a content list supplies for a package.
_Avoid_: key, rap key, license key

**RIF**:
The signed licence file PKG Manager makes from a RAP for the console's activated account.
_Avoid_: license file, act file

**Licence recovery**:
Finding a RAP the user already has (a `.rap` file or a Cobra `rap.bin` on the console or a USB drive, or the list's RAP link) when the list gives none.
_Avoid_: RAP search, licence lookup

## Relationships

- A **Content list** feeds one **Tab**; a **Content source** is where that list is downloaded from.
- A **Tab** holds many **Titles**; a **Title** points to one **Package** and may group **Versions**.
- A **Title** has one **Title ID** and usually one **Content ID**; an **Add-on** and **Update** share their game's **Title ID**.
- A **Title** may have **Game details**, a **Cover**, **Pictures** and a **Score**, all keyed by its IDs.
- A **Download** fetches one **Package** to one **Destination** and is **Queued**, downloading, **Paused**, **Stopped**, done or failed.
- A finished **Download** is **Sent to XMB** as an **Install task**, is **Waiting in XMB**, and becomes **Installed** when the user installs it there.
- A **Package** of PSN content needs a **Licence**: a **RAP** from the list or from **Licence recovery**, turned into a **RIF**.
- A **Background download** skips the **Download queue** and becomes an **Install task** after the PS3 restarts.

## Flagged ambiguities

- **"store"** means the **Catalogue** (the Store tab, "the store's pages"), the PlayStation Store (source of **Game details**), and PKG Manager as a whole in some docs. Say **Catalogue** for the user's titles and "PlayStation Store" for Sony's.
- **"game"** means a PS3 game (the PS3 tab, `GAMES.json`, the games list that also holds classics and minis), any **Title**, or a playable product as opposed to an **Add-on**. Use **Title** for a catalogue entry; "game" only for a playable game.
- **"key"** means a **RAP**, a config key in `config.json`, or a translation key. Use **RAP** by name.
- **"update"** means a **Software update** of PKG Manager, a game's **Update** (the Updates tab), the update log on the About pages, or a homebrew project's latest GitHub release. Always qualify it.
- **"install"** on the PS3 means **Send to XMB** (PKG Manager only hands over); on the desktop it does not install at all. On the PS3, say **Send to XMB** for PKG Manager's step and "install" only for the user's step in the XMB.
- **"Options"** is a title's menu on its details page (Start); the regions shown are chosen in **Sort & filter**, never in Options.
- **"Stop" / "cancelled"**: the user sees **Stop** and **Stopped**; the code calls the state cancelled. Say **Stopped**.
- **"pending"** means a **Queued** download, an **Install task** **Waiting in XMB**, and an install the console has not confirmed. Use the specific term.
- **"licence" / "license"**: write **Licence** (British, as the docs and the UI); "license" stays only in code names and in list names PKG Manager matches ("Unlock License").
- **"version"** means a **Title**'s package version, one of a title's **Versions**, PKG Manager's own version, and a homebrew release. Qualify it.
- **"thumbnail"** means a small cached copy of a **Screenshot** or **Artwork**, not a **Cover**.
- **"region"** in the code's lists is also "ALL" and spelled US/EU/JP/USA/EUR/JPN; the user sees only USA, Europe, Japan and Asia.
- **"Store"** is only a fallback tab label for when no tab has a name; in docs and copy say **Catalogue**.

### Open questions

- **Apps, Emulators and Homebrew** are three tabs on the PS3, while Homebrew also has its own groups (Utilities, Media, Other). Where does an emulator belong when a homebrew list holds one?
