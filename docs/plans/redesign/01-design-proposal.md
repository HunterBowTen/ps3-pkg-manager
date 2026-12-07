# PKG Manager redesign: design proposal

**Status: done (2026-12-04).** Built as direction A · Obsidian, with B's full-bleed backdrop on the details page. Scope: the **Modern** theme only; the Retro arcade theme stays as it is.

**Since 2026-12-06:** the Modern and Retro arcade themes are removed; Wave in its Blue colours is the default, and a saved theme that is no longer offered opens as Wave in Blue.

Mockups (1920x1080, real covers, all three directions, store grid, details page and Settings):
<https://claude.ai/artifact/AWyGmTxMpeJ37rgvVEXbss> (private artifact; the same page is in this folder as `mockups.html`).

## 1. What makes the current look cheap

Read from `source/ui/theme.cpp`, `source/ui/widgets.cpp`, `source/ui/screens.cpp` and the screenshots in
`~/.playwright-mcp/output/rsx-phases-2026-12-01/` (`grid4/5-rsx-1080`, `verify1-rsx-1080`).

1. **Navy-violet everywhere.** The base `#0A0F1C`, `#121A2E`, `#18223A`, `#24314F` are blue-violet greys. Next to the button-glyph discs (`#2B3446`), the pink square (`#F5A3D7`) and the generated-cover palette (`#4A3B66`, `#3F3570`, `#55354A`), the whole screen reads purple on a TV.
2. **Bootstrap blue as the accent.** `accent #2F7BFF` with white text fills the active tab pill, the main button, the logo tile and the "+" in the name. One saturated blue doing four jobs is the default web-app look.
3. **Pills and chips.** The active tab is a full-radius pill (`fill_rounded(..., h/2, accent)`); the details page has three chips in a row (`PS3`, `EUR`, `PS3` again, one of them blue). Chips repeat what the tab already says.
4. **Fake plastic game cases.** `draw_game_box` paints a case body, a 3% rim, a silver or black "PS3" band at the top, a shine stripe and a three-layer drop shadow. It spends about 20% of every tile on chrome, shrinks the art, and repeats "PS3" eighteen times on a screen whose tab already says PS3.
5. **The art itself is mistreated.** Many PS3 covers are square PSN images or the 320x176 `ICON0.PNG`. Cropped to a tall case window, they lose their sides, and icons with transparency show the smeared garbage of their transparent pixels (Buzz!, Jungle Party in the screenshot). Square tiles fit the art that exists; transparency must be composited on a dark backing.
6. **Every surface is a rounded card.** Settings rows, download rows and details buttons are all the same `surface` rounded rectangles, so nothing has hierarchy, and the focused row gets a thin blue outline that is hard to see from a sofa.
7. **Type without a hierarchy.** Section labels in Settings are small blue SemiBold (`Downloads`, `Content`), page titles and row text are close in size, and muted grey on navy is low-contrast.
8. **Glyphs in dark discs.** Footer hints draw each PlayStation symbol in its own colour inside a navy disc and the shoulder buttons as navy keycaps: busy, and part of the purple cast.

## 2. References

| # | Reference | What it teaches |
|---|---|---|
| 1 | [SST typeface case study, Monotype](https://www.monotype.com/resources/case-studies/one-typeface-93-languages-for-sony) | A humanist sans in few weights carries the whole PlayStation UI. Noto Sans, which we ship, is in the same family of shapes. |
| 2 | [New Xbox Home UI, Pure Xbox](https://purexbox.com/news/2023/07/its-finally-here-the-new-xbox-dashboard-has-arrived) | Smaller UI pushed down to show more background art: the hero pattern of direction B. |
| 3 | [Steam Deck UI replaces Big Picture, PC Gamer](https://pcgamer.com/at-long-last-the-steam-deck-ui-has-replaced-steams-big-picture-mode) | Dense library of large covers flipped through with a stick; one quiet accent; footer hints in one colour. |
| 4 | [Apple HIG: Focus and selection](https://developer.apple.com/design/human-interface-guidelines/focus-and-selection.md) | The focused item lifts (scale plus shadow); the effect should be nearly unnoticeable, never flashy. |
| 5 | [Designing for TV, part 2, Smashing Magazine](https://smashingmagazine.com/2025/09/designing-tv-principles-patterns-practical-guidance/) | 10-foot rules: safe areas, minimum text size, one clear focus, no hover-only affordances. |
| 6 | [gameOS theme for Pegasus](https://github.com/HVR88/gameOS) | An open-source tvOS-style launcher: hero on top, shelves below, no frames on covers. |
| 7 | [PlayOS fullscreen theme for Playnite](https://github.com/Deytron/PlayOS) | Minimal console look with nothing but art, title and a white focus. |
| 8 | [Playnite Xbox-style dashboard theme, Windows Central](https://www.windowscentral.com/gaming/xbox/series-x-s-playnite-dashboard-on-pc-handhelds) | How a launcher reads as "console" through backdrop, focus and footer, not through chrome. |
| 9 | [NSO Menu Interpreted theme for ES-DE](https://github.com/anthonycaccese/nso-menu-interpreted-es-de) | A disciplined Switch-style list: thin rules, one accent, clear focused row. |

## 3. Rules shared by every direction

These fix the problems in section 1 whichever direction is chosen.

- **No purple or violet.** Neutrals are biased warm, neutral or teal, never blue-violet. The generated-cover palette loses its violet entries.
- **Covers without cases.** Square tiles, the art drawn edge to edge with a small corner radius. No platform band, no rim, no shine stripe, no stacked shadow. Platform is said once, by the tab and the page heading. Demos keep a small text tag under the title.
- **Transparent icons on a backing.** Compose `ICON0.PNG` with alpha over the tile's dark backing colour; letterbox (Fit::Contain) the 320x176 icon in a square instead of cropping it when no square cover exists.
- **Tabs are text.** No pill. The active tab is full-strength text with a 4 px bar under it; the others are faint. L1/R1 glyphs stay, drawn as outline keycaps in the muted colour.
- **No chips.** Facts are a muted line of text joined by middle dots ("PS3 · Europe · 431.1 MB"). One coloured word is allowed for state (Installed, Paused, an error).
- **Footer hints in one colour.** PlayStation symbols drawn as outlines in the muted colour, no disc behind them. This also helps the third session's score chips: scores become text ("Metacritic 68"), not badges.
- **Text sizes.** Nothing below 22 px at 1080p. Body 26, labels 24, captions 22.
- **Spacing.** Side margins stay 96 px (safe area). An 8 px grid; tile gaps 36–44 px.

## 4. Direction A · Obsidian (recommended)

Console-style and monochrome. The covers supply all the colour; white is the only focus colour.

**Palette**

| Token | Hex | Use |
|---|---|---|
| bg | `#0B0C0E` | screen base |
| bg_top | `#121418` | top of the vertical gradient |
| surface | `#17191D` | settings rows, unfocused buttons |
| surface_hi | `#22252B` | rules, pressed state |
| text | `#F2F3F5` | primary text |
| muted | `#A4A9B1` | meta lines, captions, footer |
| faint | `#6E737B` | inactive tabs, labels |
| focus / accent | `#FFFFFF` | focus ring, focused button and row fill, progress |
| accent_text | `#0B0C0E` | text on white |
| success | `#3DD68C` | installed, finished |
| warning | `#FFB547` | paused, interrupted |
| error | `#FF5C5C` | failures |

**Type** (Noto Sans, shipped): game title 60 Bold; page title 44 Bold; tabs 28 SemiBold; body 26 Regular; meta and labels 24 Regular; captions 22 Regular. At most two weights on one screen.

**Focus and tiles.** Square covers 252 px, 12 px radius, six a row, 43 px gaps, titles under each in muted 22 px. The focused cover is 8% larger with a 4 px white ring separated by a 6 px dark gap and a soft shadow; its title turns white SemiBold 26 and tickers when long. Focused buttons and settings rows turn solid white with near-black text.

**Screens.** Store: the existing grid, minus cases, with the focused game's blurred cover faintly in the top right (made once per selection, already supported). Details: a full-bleed blurred backdrop at 50% under a left-to-right scrim, a 440 px square cover, title, one meta line, a scores line, a row of buttons, the description and a two-column facts list. Settings: a category list on the left (Downloads, Content, Appearance, Region & time, About) and rows with a description line on the right. Downloads: rows like Settings, a thin white progress bar, state words in success/warning colours. Dialogs: a `surface` panel, 16 px radius, over a 70% `bg` scrim, buttons styled as on the details page.

**Motion.** Focus 120 ms ease-out (scale and ring); rows glide 180 ms; the backdrop cross-fades 250 ms after focus rests 300 ms.

**Why it reads as console.** It follows how console dashboards work: neutral chrome, art-led colour, a white focus that is visible from any distance, and nothing that looks like a form control.

**Cost on the RSX.** Lowest of the three after C: the ring is a rounded-rect stroke in a cached layer, the scrim is one large gradient, the backdrop already exists.

## 5. Direction B · Ember

Cinematic hero on warm graphite with one amber accent, after the Xbox home and tvOS.

**Palette:** bg `#0F0D0B`, bg_top `#17130F`, surface `#1C1814`, surface_hi `#2A241D`, text `#F6F0E7`, muted `#B5AB9C`, faint `#7A7166`, accent `#FFB020` (text on it `#1A1206`), success `#7BD88F`, error `#FF6A5C`.

**Type:** hero title 68–84 Bold; eyebrow 24 SemiBold in amber; meta 26 Regular muted; body 26; shelf label 24 SemiBold.

**Focus and tiles.** The top half of the store is a hero for the focused game: its blurred cover as backdrop, title, meta, one-line description, the main action. Below, two shelves of eight 200 px square covers with no captions (the hero names the focused one). Focus is an amber 4 px ring with a 5 px gap and a 10% lift.

**Motion.** Hero text cross-fades 160 ms; the backdrop changes only after focus rests 300 ms, so fast scrolling only redraws text.

**Trade-offs.** The most striking screenshots, but fewer games on screen (16 versus 18 in A, with smaller covers), and the hero text layer changes on every move, which is one large text layer to re-rasterise per focus change.

## 6. Direction C · Tide

Dense, tool-like library for browsing thousands of titles, after the Steam Deck library and ES-DE list themes.

**Palette:** bg `#0A1113`, bg_top `#0F181B`, surface `#132024`, surface_hi `#1B2C31`, text `#E6EEF0`, muted `#97A7AC`, faint `#5E7076`, accent sea-glass `#5ED6C4` (text on it `#04201C`), warning `#F2C14E`, error `#FF6B6B`.

**Type:** page 32 Bold; strip title 28 Bold; body 26; captions and meta 22–24; tabular figures for counts.

**Focus and tiles.** Eight 176 px square covers a row, three full rows, captions 22 px. A fixed info strip above the footer names the focused game with its ID, size and score. Focus is a 3 px teal ring, 4 px gap, 5% lift. Thin 1 px rules instead of cards; corners 6 px.

**Motion.** Focus 90 ms, rows 140 ms, no backdrop.

**Trade-offs.** Fastest to browse and cheapest to draw. Small covers expose the low resolution of PSN art, and it looks like a utility rather than a store.

## 7. Recommendation

Build **A · Obsidian**. It answers the brief most directly (no purple, no blue pills, no chips, no fake cases), reads most like a console, and is cheap on the RSX because it reuses the current grid, backdrop and layer caching. Its details page already borrows B's full-bleed backdrop.

### User's reference, folded into A

The user pointed to [Mobile App Concept: Online Game Catalogue (Ronas IT, Dribbble)](https://dribbble.com/shots/17869867-Mobile-App-Concept-Online-Game-Catalogue). It is a phone layout on a deep indigo ground, so its colours are out (no purple). What carries over into Obsidian:

- **Title on the art for the focused cover.** A bottom gradient scrim (transparent to `#000000` at 75%) over the lower third of the focused cover, with the title in white 26 SemiBold and one meta line (score, size) on it. Unfocused covers keep the muted caption below.
- **Larger corners on covers:** 16 px instead of 12 px; buttons and rows stay at 12 px.
- **One warm highlight for the main action and scores:** a yellow `#FFD43B` (text on it `#111111`) for the focused Download button and for score stars or numbers. White stays the focus ring and the focus colour for every other button and row.
- **Text tabs with a white active label**, as already in A.

Implementation outline, for the planning stage:

1. `theme.cpp`: replace the Modern palette with A's tokens; drop violet entries from the generated-cover palette.
2. `widgets.cpp`: tabs as text plus underline bar; logo as a white outline mark; footer glyphs as one-colour outlines; replace `draw_game_box` for Modern with a frameless square cover (keep the case look for Arcade if wanted); composite alpha icons on a backing; Fit::Contain for 320x176 icons.
3. `screens.cpp`: grid to square tiles; details page layout with backdrop and meta line instead of chips; Settings with a category column and description lines; Downloads and dialogs on the shared row and button styles.
4. Coordinate with the ratings session: scores as text in the meta line and the details scores line, not chips on tiles.
