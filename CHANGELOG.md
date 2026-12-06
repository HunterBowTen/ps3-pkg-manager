# Changelog

All notable changes to PKG Manager for PS3 are documented in this file. This project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html), within what PARAM.SFO allows: `MAJOR` up to 99, `MINOR` and `PATCH` up to 9.

Add what you change under `[Unreleased]`, as `* ` bullets under `### Added`, `### Fixed` or `### Misc`. To release, run `tools/changelog.py release <version>` (moves them under the new version and bumps `version.json`) and merge. A version bumped without a section here is released with its commit subjects as notes. The update log in the app (Settings > About) is made from the released sections at build time.

## [Unreleased]()

---

## [v0.0.3](https://github.com/AndriiKr/ps3-pkg-manager/releases/tag/v0.0.3) - 2026-12-06

### Fixed

* A list entry on a server that does not answer no longer holds up every other download and cover for about 10 seconds at a time

---

## [v0.0.2](https://github.com/AndriiKr/ps3-pkg-manager/releases/tag/v0.0.2) - 2026-12-06

### Fixed

* The Downloads tab no longer shows another title's icon on some rows after you switch tabs a few times

---

## [v0.0.1](https://github.com/AndriiKr/ps3-pkg-manager/releases/tag/v0.0.1) - 2026-12-04

The first release of PKG Manager, a catalogue and downloader for the PS3 that works with your own content lists. It comes with no games, no packages, no keys and no list addresses: add your own sources in Settings > Content. PKG Manager is not affiliated with or endorsed by Sony Interactive Entertainment.

### Features

* **Store:** browse your own content lists (JSON lists and PKGi-PS3 lists) in tabs for PS3, PS2, PS1 and PSP titles, DLC, themes, avatars, demos and apps, as a grid of covers with region badges and scores. Covers come from GameTDB, the PlayStation Store and libretro-thumbnails
* **Sort & filter:** sort by popularity, name, size or score; choose the regions to show; search by name; show only the titles installed on the console; or "I'm feeling lucky" for 10 random titles
* **Game pages:** overview, publisher, release date, genre and age rating from the PlayStation Store, critic and user scores, screenshots, and the game's own XMB background
* **Downloads:** a queue that saves to the console or a USB drive (FAT32, exFAT or NTFS), with several connections at once and resume. A download that fails because of the network is tried again by itself, and one paused because its USB drive was unplugged continues when the drive is back. Reorder the queue with L2 / R2; the Downloads tab shows the free space. Downloads can also run in the background through the PS3's own Download Manager
* **Send to XMB:** a finished package goes to the console's own installer, under Game > Package Manager
* **Licences:** a RAP from your list or your own files is turned into a RIF for your activated account (needs your keys file, see README)
* **Offline cache:** Settings > Cache images & info keeps covers, details and screenshots on the hard disk, so pages open without waiting
* **19 languages:** English, Ukrainian, German, French, Spanish, Italian, Portuguese (Portugal and Brazil), Polish, Czech, Dutch, Russian, Japanese, Korean, Chinese (Simplified and Traditional), Vietnamese, Filipino and Indonesian. The first start follows the console's language
* **Sounds and music:** soft interface sounds, chimes when a download is added, finishes or fails, and background music: the Mood (a recorded song) and eight pieces played live by a built-in synthesiser. Choose one, set its volume or turn it off in Settings > Sound
* **Settings:** in sections (Downloads, Content, Appearance, Sound, Defaults, System), with themes, colours and grid size
* **Software update:** later versions are offered in Settings > System > Software update
* **Secure downloads:** HTTPS with libcurl 8.23, Mbed TLS 3.6 and TLS 1.3 where the server offers it

---
