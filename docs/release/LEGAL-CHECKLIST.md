# Legal checklist for a public release

Go through this before each public release (GitHub Releases, Brewology, PSX-Place).
Status as of 2026-12-04, the first commit (v0.0.1).
This is an engineering checklist, not legal advice.

## 1. GPL-3.0 source offer

- [x] The project is GPL-3.0-or-later (`LICENSE`).
- [x] Each release's notes end with a "Source code" link to the release's tag
      (`.github/workflows/release.yml`), and GitHub attaches the tag's source archives.
      The .pkg is built from exactly that tag by the workflow, so the tag is the complete
      corresponding source.
- [x] Build scripts needed to rebuild the .pkg are in the tree: `Makefile.ps3`,
      `tools/build-ps3.sh`, `tools/ps3-toolchain.sh`, `tools/ps3-portlibs/` (with the
      curl patch), `tools/ps3-build.Dockerfile`.
- [x] The Brewology and PSX-Place drafts link the source repository.
- [x] The package carries `USRDIR/licenses/LICENSE.txt` and `NOTICE.txt`.

## 2. Trademarks: not affiliated with Sony

- [x] NOTICE, README and the release drafts say PKG Manager is not affiliated with or
      endorsed by Sony Interactive Entertainment; NOTICE adds the trademark sentence.
- [ ] The in-app About page has no such sentence (it would be a new text for 19 languages).
      Optional; NOTICE is in the package.
- [x] `assets/ps3/ICON0.PNG`: a plain download arrow on a purple tile; no Sony logo, no
      PlayStation wordmark or PS family logo.
- [x] `assets/ps3/PIC1.PNG`: abstract purple light waves; no logo or wordmark.
- [x] The app name does not contain "PlayStation" or "PS3"; "PS3" is used only to name the
      platform (nominative use).
- [ ] Controller button glyphs (cross, circle, square, triangle) are drawn by the app as
      plain shapes; check that no glyph images were copied from Sony firmware or SDK files.
- [x] Screenshots: `docs/screenshots/` show made-up titles with generated covers and no
      scores (retaken 2026-12-07); no commercial box art.

## 3. No content, no keys, no list addresses

- [x] The .pkg contains no games, no packages, no content lists and no list addresses
      (`USRDIR/assets` holds fonts, music, translations, the CA bundle, `ratings.tsv` and the
      changelog).
- [x] No keys in the tracked source: Sony's keys are read at run time from an optional
      `keys.txt` the user supplies; `source/content/ps3/ps3_keys.cpp` and
      `tools/homebrew-catalog.py` hold only SHA-256 digests. A scan for 32+ hex-digit
      constants finds only those digests, the public curve parameters of the RIF signature,
      the install-task data blocks, and dummy test values.
- [x] No keys in git history: the repository starts from a single clean first commit
      (2026-12-04); the old repository was deleted.
- [x] No list-site names or links in NOTICE, docs or code comments; the format is
      described as the "PKGi-PS3 database format".
- [x] `config_examples/` (which has third-party list addresses and a commercial sample row) is
      gitignored: it is not in the repository, the source archives or the package. Keep it
      out of any zip you share by hand.
- [x] README states "PKG Manager comes with no content and no list addresses" and makes the
      user responsible for their lists; its "Keys file" section says the app ships no keys.
- [x] Release texts say licences from the user's own RAPs and previews read out of packages
      need the user's keys file, and mention no other licence features.

## 4. Third-party licences

- [x] Every bundled component is in NOTICE with its version, licence and licence file
      (inventory in `THIRD-PARTY-AUDIT.md`).
- [x] All licence texts are in `licenses/` and in the .pkg's `USRDIR/licenses/`; the build
      fails if a copy drifts from `third_party/`.
- [x] Certificates: only the Mozilla bundle (MPL-2.0), unmodified.
- [x] Fonts are OFL-1.1; the Noto CJK fonts (Copyright Adobe) are subsets under names that
      use no Reserved Font Name.
- [x] The toolchain's runtime (newlib, libstdc++, libgcc) is named in NOTICE.

## 5. Asset provenance

| Asset | Origin | Licence | In NOTICE |
| --- | --- | --- | --- |
| `assets/ps3/SND0.AT3` (30 s of Ambient) |  HunterBowTen, rendered from the built-in Ambient piece (`tools/xmb-sound.sh`) | GPL-3.0-or-later | yes |
| Built-in music and sound effects | generated at run time by the app's synthesiser | GPL (code) | yes |
| `assets/ps3/ICON0.PNG` |  HunterBowTen | GPL-3.0-or-later | yes |
| `assets/ps3/PIC1.PNG` |  HunterBowTen | GPL-3.0-or-later | yes |
| `docs/screenshots/*.png` |  HunterBowTen; placeholder titles and generated covers | GPL-3.0-or-later | n/a |
| `assets/i18n/*.po` | this project (translations) | GPL-3.0-or-later | n/a |
| `assets/ratings.tsv` | Metacritic and PlayStation Store scores (see 6) | third-party data | accepted risk |

## 6. Open risks

**Accepted by the owner**

- **Scores (Metacritic and PlayStation Store data).** `assets/ratings.tsv` ships critic and
  user scores collected by `tools/ratings-*.py` and refreshed monthly by
  `.github/workflows/ratings.yml`. Metacritic's terms do not allow redistribution of its
  scores, and the PlayStation Store data is Sony's. The owner keeps the feature as it is and
  accepts the risk of a takedown request; the response would be to drop the file from the
  package.

**Open**

1. **Keys in old copies:** the deleted old repository had keys in its history; copies may survive in caches or clones outside this repo's control. Low.
2. **Wording that reads as a piracy tool:** resolved for the README on 2026-12-07. It no longer
   names PKGi outside Credits, advertises the PKGi import, licences or scores, or lists paid
   package types, and the RPCS3 guide uses a homebrew package. The `pkgi` repository topic was
   removed. The v0.0.1 release notes still mention PKGi-PS3 lists and RAP licences. Low.
3. **Licence (RAP to RIF) feature**: even limited to RAPs the user supplies and keys the user
   supplies, writing licences is the most sensitive feature for a reviewer. Medium.
4. **Run-time use of third-party services**: game details from the PlayStation Store's public
   catalogue, box art and screenshots from libretro-thumbnails, covers from GameTDB. Nothing is
   shipped, but the app fetches and shows them; a service may object or block it. Low to
   medium.
5. **PS3 button glyphs and the word "PlayStation"** in UI text and translations: nominative
   use, low.
