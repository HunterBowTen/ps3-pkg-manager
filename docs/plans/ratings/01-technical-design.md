# Ratings and popularity: technical design

**Status: done (2026-12-04).** Size: M.
Research and data: `tools/ratings-maps.py`, output in `build/ratings/` (ps-store.json, metacritic.json).

## 1. Goal

Sort and filter the catalogue by critic score, user score and popularity, and show the scores on
tiles and the details page, the way PS Deals does. The data is built offline (the games are old, so
it rarely changes) and read by the app. The console makes no extra requests and needs no keys.

What the maps cover today (the owner's GAMES.json, 5306 title IDs): 4607 have some score (87%).
Metacritic has a Metascore for the title's own platform for 2222, a Metascore for another platform
only for 622, and a user score for 2681. The PlayStation Store has a player rating for 3931 of 5450
content IDs.

## 2. Data flow

```
content lists (public PKGi/JSON lists + owner's lists)
        │  tools/ratings-maps.py, run by hand  (cache in build/ratings/cache)
        ▼
ps-store.json + metacritic.json      (full maps, for checking and debugging)
        │  --compact
        ▼
ratings.tsv  (one line per title ID, ~250 KB, ~80 KB gzipped)
        │  shipped in the package: assets/ratings.tsv
        │  (later: newer copy downloaded to <data>/ratings.tsv, newer "generated" wins)
        ▼
store::ratings  →  Item::score (16 bytes per title)  →  sort / filter / tiles / details
```

### 2.1 Compact file

The full maps are JSON with nesting. Building a lib::Json tree from them on the PS3 costs memory and
time for nothing. The app reads one flat, tab-separated file instead. The parser is one pass with no
allocation per field.

```
# pkg-manager-ratings 1	generated=2026-12-02T01:03:00Z	sources=Metacritic,PlayStation Store
# title_id	critic	critic_n	flags	user	user_n	pop	stars	votes	year	genres
NPUB30638	95	73	M	90	3915	97	482	6740	2010	action,open-world
NPEB00596	69	18		52	412	41	431	1290	2010	puzzle,platformer
NPUB31864	0	0	O	62	210	55	0	0	2017	sports
```

| Column | Meaning |
| --- | --- |
| critic | Metascore 0–100 for the title's own platform; when that platform has too few reviews, the lead platform's (flag `O`); 0 = none |
| critic_n | Number of critic reviews behind it |
| flags | `M` must-play, `O` critic score is from another platform, `D` demo, `S` PS Store rating borrowed from another region |
| user | Combined user score 0–100 (2.3); 0 = none |
| user_n | Metacritic user reviews + PS Store votes |
| pop | Popularity 0–100 (2.4) |
| stars | PS Store stars × 100 (482 = 4.82); 0 = none |
| votes | PS Store votes |
| year | Release year (Metacritic, else PS Store); 0 = unknown |
| genres | Up to three of the fixed genre keys (2.5) |

Each title ID appears once: the content IDs of one title share one rating, and other regions'
title IDs already carry the same game's rating (shared when the maps are built).

### 2.2 Which titles

The script takes many lists (`--list`, `--config`): the owner's lists, and the public lists PKG Manager
users load most (the PKGi PS3 game, PSP, PS1 and PS2 lists) when they are added. A title in a
user's list that is not in the file shows no score and sorts last (see 6, on-device matching later).

### 2.3 User score

Metacritic users rate 0–10. PS Store players rate 1–5 stars. Both become 0–100, and they are
combined with a Bayesian average, so a 5.0 from 3 votes does not top the list:

```
user = (mc_user×10 × mc_users + (stars−1)×25 × votes + 65 × 25) / (mc_users + votes + 25)
```

The details page still shows both raw scores.

### 2.4 Popularity

There is no common "players" number. The two counts are comparable within one platform: Metacritic
user reviews and PS Store votes, both a share of the people who played the game. Per platform (PS3,
PS2, PS1, PSP), Metacritic reviews are turned into store votes at the platform's rate (the median
votes per review of the titles that have both: about 37 on PS3 and PS1, 5 on PS2, 72 on PSP) and
added to the votes, an estimate of the audience; a source without the title adds nothing. Popularity
= its log scaled linearly from the platform's lowest (1) to its highest (100); 0 without either
count. It is computed offline (`popularity()` in the script). The Metacritic popularity rank is
left out because it only exists for games listed under their lead platform.

Changed 2026-12-03 from the higher of the two counts' percentile ranks: those ranked different sets
of titles, and the percentile put the top 1% of each platform at 100 (28 PS3 titles tied first, the
order among them then set by the raw vote count). Averaging the two standardised logs was tried and
dropped: a title strong in one source and weak or missing in the other fell (Minecraft, 2 million
votes and 406 reviews, below games with no votes at all).

### 2.5 Genres

Metacritic has ~90 fine genres; the PS Store has ~30, some in Japanese. Offline they map to 14 keys:
`action, adventure, shooter, rpg, racing, sports, fighting, platformer, puzzle, strategy,
simulation, music, party, horror` (e.g. "2D Platformer" → platformer, "JRPG" → rpg,
"Vertical Shoot-'Em-Up" → shooter, "対戦格闘" → fighting). On the console they become a 16-bit mask.

## 3. App changes

### 3.1 store::ratings (new: source/store/ratings.h/.cpp)

```cpp
namespace store {
struct Score {               // 16 bytes, in Item
    uint8_t critic = 0;      // 0 = none
    uint8_t user = 0;        // 0 = none
    uint8_t pop = 0;
    uint8_t flags = 0;       // kMustPlay, kOtherPlatform, kDemo, kBorrowed
    uint16_t stars = 0;      // ×100
    uint16_t year = 0;
    uint16_t genres = 0;     // bit per genre key
    uint16_t critic_n = 0;
    uint32_t user_n = 0;
};
bool load_ratings(const std::string& path);          // parse ratings.tsv
void apply_ratings(std::vector<Item>& items);       // fill Item::score by title_id
const char* genre_name(int bit);                    // "Action" ...
}
```

- It loads in `Catalog::load`: the assets copy, or `<data>/ratings.tsv`
  when that one's `generated` is newer. The title ID → Score table is a sorted vector with binary
  search (~5–10k entries, ~150 KB), freed once the items are filled.
- `Item` gets `Score score;` (16 bytes × 20,000 titles = 320 KB).
- A title not in the table keeps the default Score: unrated.

### 3.2 Sort (screens.cpp rebuild_order, Sort & filter menu)

- `Config::sort` gets `critic`, `user`, `popularity`, `year`. The menu cycles through
  Name / Size / Region / Title ID / Critic score / User score / Popularity / Release year.
- When a score sort is picked, the order switches to Descending (best first). Order still flips it.
- Unrated titles always go last, in either order. Ties fall back to name, as now.
- The comparator reads `Item::score` only: no allocation, same cost as Size.
- Header: "Sorted by critic score".

### 3.3 Filters (Sort & filter menu, saved under FILTERING in config.json)

| Item | Values | Config key |
| --- | --- | --- |
| Min critic score | Any, 50+, 60+, 70+, 80+, 90+ | `FILTERING.MIN_CRITIC` |
| Min user score | Any, 50+, 60+, 70+, 80+, 90+ | `FILTERING.MIN_USER` |
| Genre | Any + the 14 genres that have titles | `FILTERING.GENRE` |
| Demos | Show / Hide | `FILTERING.DEMOS` |
| Only rated | Off / On | `FILTERING.ONLY_RATED` |

A score filter hides unrated titles. The title row shows the count after the filters, as it does now.

### 3.4 Tiles

A small score chip in the top-right corner of the cover, in Metacritic colours: green 75+, yellow
50–74, red below 50. It shows the critic score, or the user score when the sort is User score, or
none when the title has no score. It is drawn when Settings › "Scores on covers" is On (default:
On while sorting by a score, otherwise Off). A chip from another platform's Metascore is drawn
outlined, not filled.

### 3.5 Details page

One line under the publisher/genre row:

`Metacritic 95 (73 critics) · Users 9.0 (3,915) · PS Store ★ 4.8 (6,740) · Must-play`

With the `O` flag: `Metacritic 61 on another platform (12 critics)`. At the bottom: "Scores: Metacritic,
PlayStation Store (2026-12-02)".

## 4. Build and delivery

- `tools/ratings-maps.py --compact assets/ratings.tsv` writes the file. Running it again from the cache
  takes ~1 minute; a run from scratch takes ~25 minutes (≈13k requests at 4–6 per second).
- CI (owner's decision, 2026-12-03, replacing "no CI" of 2026-12-02): `.github/workflows/ratings.yml`
  runs on the 1st of each month and by hand. It reads the content lists from the secret
  `RATINGS_LISTS` (their addresses, one per line; the lists stay out of the repository), keeps the
  answer cache between runs on the branch `ratings-cache` (one commit replaced each run; Actions
  caches are dropped after 7 days unused), asks for new titles and again for answers older than
  about 180 days (`--max-age`: each URL 0.5–1.5 times it, so a share is renewed each month), and
  opens a pull request with the new `assets/ratings.tsv` and what changed (`tools/ratings-diff.py`).
  Nothing is pushed to main; the package gets the new file at the next release. Not on every merge:
  merges are code, and finding which scores changed means asking for every title again.
- The build copies the committed file into the package (Makefile.ps3 `pkg`) and stays offline.
- Shipping in the package works offline and avoids the PS3's HTTPS problems (api.github.com never
  answered on the console). Downloading a newer copy is a later option.

## 5. Tests

- Script: unit tests for name normalisation, edition stripping, region groups (the wrong groups
  found while building: Qore episodes, God of War Directors Live Part 1/2, the Japanese "the Best"
  re-releases), the Bayesian user score and popularity.
- App: `tests/test_ratings.cpp`: parse a small ratings.tsv (header, missing columns, bad lines);
  apply by title ID; sort by each score with unrated last in both orders; each filter.
- Host run (`tools/mac-run.sh` with LISTS=~/PS3/pkgs): sort and filter in the menu, chips, details
  line; on the console: load time and memory with a 20,000-title list.

## 6. Later

- On-device matching by name for titles not in the file (disc games, other lists): export a name
  index per platform and port `norm()` to C++.
- Download a newer ratings.tsv from the project's hosting.
- "Recently added" sort (when a title first appeared in a list), like PS Deals' new deals.

## 7. Plan and effort

| Step | Work | Size |
| --- | --- | --- |
| 1 | Script: `--compact`, genre map, user score, popularity, tests (`tools/test_ratings_maps.py`) — done 2026-12-02: 4611 title IDs, 221 KB (68 KB gzipped) from the owner's GAMES.json | S (1–2 days) |
| 2 | store::ratings + Item::score + sorts + unrated last + tests — done 2026-12-02 (`tests/test_ratings.cpp`; host run: 4767 of 5479 titles scored in 1 ms) | S (1–2 days) |
| 3 | Filters, tile chip, details rows, "Scores on covers" — done 2026-12-02 (checked on the desktop build only; not yet on the console) | S–M (2–3 days) |
| 4 | CI workflow: monthly refresh as a pull request (`.github/workflows/ratings.yml`, owner 2026-12-03; dropped on 2026-12-02 at first) | S |

Steps 2 and 3 touch `screens.cpp`, `app.cpp` and the drawing code, where the RSX renderer work is
under way: start them after that lands, or agree the touch points with that session.

## 8. Open questions

1. ~~Delivery of the Metacritic data~~ Decided by the owner (2026-12-02): ship ratings.tsv in the
   package as is, Metacritic data included, knowing Metacritic's terms forbid automated collection.
2. Which lists should the file cover: only the owner's, or the public PKGi lists too?
3. User score: one combined score (as above), or Metacritic users and PS Store as two separate sorts?
4. Score chips on covers: always, only while sorting by a score, or a setting?
5. Should a Metascore from another platform count in the critic sort and filter, or only show on the
   details page?
