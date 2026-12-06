# GitHub release: notes and checklist

The release workflow (`.github/workflows/release.yml`) publishes a release when a push to
`main` carries a `version.json` version with no tag yet. It runs the tests, builds the
package with `DEBUG_LOG=0`, creates tag `v<version>`, and attaches:

- `PKGManager-<version>.pkg`
- `PKGManager-<version>.pkg.sha256` (`sha256sum -c PKGManager-<version>.pkg.sha256`)
- `PKGManager.pkg`, the same package under a fixed name for `releases/latest/download/PKGManager.pkg`

The notes are `tools/release-notes.sh <version>`: the subjects of the versioned commits
(`<version>: <what changed>`) since the previous release, then how to install, then a "Source code" line linking the tag (the GPL
source offer). GitHub also attaches the tag's source archives itself.

## Notes text (what the workflow produces, for review)

```markdown
### Changes

* <each versioned commit subject since the previous release, without its version>

### Install

- **PS3:** copy `PKGManager-<version>.pkg` to a USB drive (or `/dev_hdd0/packages`) and install it from the XMB: Game > Package Manager > Install Package Files. Once installed, later versions are offered in Settings > System > Software update.
- **RPCS3:** File > Install Packages/Raps/Edats, then choose `PKGManager-<version>.pkg`. The same package works in the emulator.

### Source code

The complete corresponding source for this package is the tag [v<version>](https://github.com/HunterBowTen/ps3-pkg-manager/tree/v<version>) (GPL-3.0-or-later; licences and attribution in NOTICE and licenses/).
```

Suggested first paragraph to add to the release by hand after it is published:

> PKG Manager is a package manager for the PS3 (CFW or HEN). It ships no content, no list
> addresses and no keys: it shows only the lists you add yourself. Licences from your own
> RAPs and previews read out of packages need the PS3 format keys in an optional keys file
> you supply (developer guide, "Keys file"). Not affiliated with or
> endorsed by Sony Interactive Entertainment.

## Draft "What's new" written for v0.0.1

Items about licence features are left out on purpose; the developer guide's Licences and Keys file sections describe them.

### Added
- The interface in 19 languages, chosen in Settings > Language; the first start follows the console's language
- Sort & filter > Installed only, and I'm feeling lucky (10 random titles)
- Sounds and music: interface sound effects, download chimes, and background music (the Mood and eight built-in synthesised pieces), set in Settings > Sound
- Settings split into sections (Downloads, Content, Appearance, Sound, Defaults, System)
- A new XMB icon
- Region labels on covers when more than one region is shown
- Downloads that fail because of the network are retried by themselves and continue where they stopped
- A download paused by unplugging its USB drive continues when the drive is plugged back in

### Fixed
- Scores on covers work with the new themes again
- The store no longer slows down while covers load; saved covers show at once, six covers download at a time
- Empty store tabs say why they are empty
- Network errors are shown in the chosen language
- Clearer messages for a full drive, queued downloads and unplugged USB drives, and several Settings navigation fixes
- No click where a music piece loops

### Misc
- HTTPS uses current libraries: libcurl 8.23, Mbed TLS 3.6 (LTS) and zlib 1.3.2; TLS 1.3 where the server offers it

## Checklist before merging the version bump

- [ ] `tools/release-notes.sh <version>` reads well and describes licence features only as the developer guide does (your own RAPs, your own keys file)
- [ ] NOTICE points at `licenses/` and names no list sites
- [ ] `docs/release/LEGAL-CHECKLIST.md` gone through, every box ticked or accepted
- [ ] `config_examples/` is still gitignored (`git check-ignore config_examples/`): it holds third-party list addresses
- [ ] Screenshots retaken with homebrew-only lists
- [ ] Desktop build and unit tests pass (`make -j tests`), and the PS3 package builds (`tools/build-ps3.sh pkg`)
- [ ] The .pkg holds `USRDIR/licenses/` with LICENSE, NOTICE and every file in `licenses/`
- [ ] The .pkg installs and starts on RPCS3 (or a console), with no list configured: empty tabs, no errors
- [ ] Git history rewritten to strip keys (done by the owner) before the repository is announced

## After the workflow has run

- [ ] The release has the .pkg and the .sha256, and `sha256sum -c` passes on the downloaded files
- [ ] The notes end with the Source code link, and the link opens the tag
- [ ] Settings > Software update on an older install offers the new version
- [ ] Post on Brewology (`BREWOLOGY.md`) and PSX-Place (`PSX-PLACE.bbcode.txt`) with the release link
