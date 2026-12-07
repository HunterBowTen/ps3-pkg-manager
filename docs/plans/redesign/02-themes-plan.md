# Switchable themes: implementation plan

Decision (user, 2026-12-02): Settings → Theme switches between five themes:
**Modern** (today's, unchanged), **Retro arcade** (unchanged), and the three new ones from
[01-design-proposal.md](01-design-proposal.md): **Obsidian**, **Ember**, **Tide**.
**Status: done (2026-12-04).**
**Since 2026-12-06:** the Modern and Retro arcade themes are removed; Wave in its Blue colours is the default, and a saved theme that is no longer offered opens as Wave in Blue.

History:
Status (2026-12-02): built, steps 1 and 2 both. `make tests` passes (71 tests, `tests/test_themes.cpp` new);
checked on the desktop build at 1080p and 720p with real covers (store, details, Downloads, Settings, quit dialog;
Arcade and Modern unchanged). Not yet run on the PS3 or RPCS3.

What differs from the plan below: Ember's covers have square corners (the blurred picture behind its shelf would
show around painted corner masks); Obsidian and Tide always draw the plain background behind the grid for the same
reason, and every new theme draws the cover's blurred picture behind a details page whatever config.json says.
A config without a theme opens in Obsidian.

## Where themes live today

| Place | What it does |
|---|---|
| `source/ui/theme.h/.cpp` | `enum class ThemeId { Modern, Arcade }`, one `Theme` palette per id, `arcade()` helper. |
| `source/store/catalog.h:102`, `catalog.cpp:801,854` | `config().theme` is `"modern"` or `"arcade"`, saved to the config JSON. Anything else is read as modern. |
| `source/ui/screens.cpp:2646`, `:3161` | Load and the Settings row map the string to a `ThemeId`; the row toggles between the two. |
| `source/ui/widgets.cpp` | `draw_header` (pill tab), `draw_button_glyph` (navy discs), `draw_footer`, `draw_logo`, `draw_chip`, `draw_game_box` (plastic case). |
| `source/ui/screens.cpp` | Store grid (`kBoxW 232`, `kColPitch 288`, `kRowPitch 362`, `kCols 6`, `box_height`), store side panel chips (`:1310`), details chips (`:1526–1532`), downloads rows (`:2287`), arcade list mode (`arcade()` checks). |

## Design of the change

### 1. Theme ids and config

- `ThemeId { Modern, Arcade, Obsidian, Ember, Tide }`.
- Config string: `"modern" | "arcade" | "obsidian" | "ember" | "tide"`; unknown strings read as `"modern"`, so old configs keep their look. A fresh config defaults to `"obsidian"`.
- One helper `ThemeId theme_from_name(const std::string&)` and `const char* theme_name(ThemeId)` replace the two copies of the mapping in `screens.cpp`.
- Settings → Theme becomes a ‹ › cycle over the five, labelled Modern, Obsidian, Ember, Tide, Retro arcade.

### 2. A `Style` next to the palette

The palette (`Theme`) stays as it is, with the new themes' hex values from the proposal. Shape decisions go into a second struct, so `widgets.cpp` asks the style instead of checking theme ids:

```cpp
struct Style {
    bool case_frames;      // Modern: plastic cases; new themes: frameless square covers
    int cover_radius;      // 16 Obsidian, 10 Ember, 6 Tide
    int ring, ring_gap;    // focus ring: 4/6 Obsidian, 4/5 Ember, 3/4 Tide
    float focus_scale;     // 1.08, 1.10, 1.05
    bool tab_pill;         // Modern: pill; new: text with a 4 px bar
    bool glyph_discs;      // Modern: coloured symbols in navy discs; new: one-colour outlines
    bool chips;            // Modern: chips; new: "a · b · c" meta lines
    bool solid_focus;      // focused button/row filled with the focus colour (all new themes)
    Color cta, cta_text;   // main action: white (Tide teal), Obsidian yellow #FFD43B from the user's reference
    int grid_cols;         // 6, 8 (Ember shelves), 8 (Tide)
};
const Style& style();
```

Arcade keeps its own code paths (`arcade()` stays), Modern gets a `Style` that reproduces today's look exactly.

### 3. Widgets

- `draw_header`: underline tab when `!tab_pill`; logo as an outline mark in the theme's `logo` colour.
- `draw_button_glyph` / `draw_footer`: outline glyphs in `muted` when `!glyph_discs`; shoulder buttons as outline keycaps.
- New `draw_cover(c, r, art, title, focused)`: square, `cover_radius`, art composited on a dark backing (fixes transparent `ICON0.PNG`), `Fit::Contain` for 320x176 icons. Focused: ring with gap, and for Obsidian a bottom scrim with the title on the art.
- `draw_meta_line(c, x, y, parts)`: replaces chips when `!chips`; one part may carry a state colour.
- Rows and buttons: `solid_focus` fills the focused row or button with `focus` and draws its text in `accent_text`.

### 4. Screens, in two steps

**Step 1 (all three new themes share one layout):** the store grid with square covers (cols from `style().grid_cols`, pitches derived from it), details page with full-bleed backdrop, meta line and the new buttons, Settings rows with descriptions, Downloads rows, dialogs. This already makes Obsidian complete and Ember/Tide differ by palette, density and focus.

**Step 2 (layouts specific to a theme):** Ember's hero plus two shelves on the store; Tide's info strip above the footer and Settings with a section column. Each is a branch in the store and Settings screens, not new screens.

### 5. Ratings

Scores from the ratings session draw as a chip on Modern (its existing look) and as text in the meta line or the Obsidian scrim on the new themes. Coordinate the exact call (`screens.cpp:1249` today) once that session is done.

## Tests

- Unit: `theme_from_name`/`theme_name` round trip; unknown string reads as Modern; config save and load keep each of the five.
- Golden draws (`tests/test_draw_golden.cpp`): header, footer, a cover (focused and not) and a settings row for each theme.
- Desktop runner screenshots at 1080p and 720p for every theme: store, details, Downloads, Settings, quit dialog, arcade untouched.
- Performance on the RSX path: frame time while scrolling the grid on each theme, compared with Modern.

## Covers: sharper sources and tiles in the tab's shape (2026-12-02)

- GameTDB: `coverM` (350 x 408) before `cover` (160 x 184). PSN titles have no `coverM` there and ask for the small
  cover last, after the package icon.
- Package icons (ICON0, 320 x 176) are made into a 320 x 320 cover: no longer blown up to the cache size and shrunk again.
- The cover cache is 512 pixels on the desktop and stays 420 on the PS3 (512 doubled the decode time and the memory
  per cover there, measured on RPCS3).
- Title covers have a new cache version (`|v3` in `cache_key`): each is fetched once more; the old files stay in
  `<data>/Covers` unused.
- The new themes' tiles take the shape of the tab's covers (`cover_aspect`): PS2 1:1.42 and PSP 1:1.73 (libretro box
  art), PS1 and PS3 square. A taller tile keeps the theme's columns and shows fewer whole rows (the next one shows in part below). Obsidian has five covers a row, 304 wide (the user, 2026-12-02: six were too small); the focused cover of the top row grows downwards, so a tall one stays clear of the title row.
  Art of another shape is shown whole, the bands beside it filled with its edge colour darkened (a blurred copy per
  cover cost a second sized image each, made on the PPU: up to 3 s on RPCS3); art within 4% of the tile's shape
  fills it. The details page draws the cover in the same shape, 440 tall at most.

## Smoothness (2026-12-02)

- Holding a direction: once a move comes within the zoom's time of the last one, the focus snaps instead of
  animating, so a held pad never waits on the zoom.
- Obsidian's on-art name and Tide's strip are drawn after a layer flush, so a changing caption does not re-rasterise
  the whole grid layer.
- A cover not loaded yet (the generated one: a gradient and the title) is drawn as separate layers on the GPU path:
  the gradient (eight colours, nearly always cached), the title's words, and the case or corner ring every cover
  shares. Together they were one layer per title, made on the PPU for every placeholder scrolled past. Held scrolling
  through a tab whose covers were loading rasterised 64 megapixels in 10 s (1.1 s of the UI thread); now 13 (0.3 s),
  on Modern and Obsidian alike (RPCS3, 1080p).
- Startup crash fixed: the PS3 toolchain (GCC 7, PSL1GHT) does not guard a function-local static's first use, so two
  threads reaching one at once abort with `recursive_init_error`. The ones worker threads reach (`free_space`'s module
  load, the clock's start, the CA path, the release words) moved to namespace scope or a lock.
