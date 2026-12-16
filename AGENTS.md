# Instructions for coding agents

PKG Manager is a PS3-only homebrew app (C++17, PSL1GHT), written from scratch. The owner is
 HunterBowTen. Read `docs/DEVELOPMENT.md` for the build, the layers and the tools.

## Ground rules

- PS3 only. Add nothing for other consoles (no PS4 or PS5 code, data, docs or plans).
- No comments in code or scripts. Name things so they explain themselves.
- Older projects are named only in the README, in its "Inspired by" line under the intro and in
  its Credits section: FPKGi+ (whose interface layout PKG Manager keeps) and PKGi (which inspired
  it). Nowhere else (code, data, other docs, in-app
  text). PKGi-PS3 also appears as a list format and as the app whose lists can be imported.
  Third-party licences stay in `NOTICE` and `licenses/`.
- The code must build with Mbed TLS 2.28 (Ubuntu, used by CI's desktop jobs) and 3.x (the Mac and
  the PS3 build), and tests must not depend on the machine's timezone, locale or file system case.

## Changes, versions and release notes

Every change is one small commit with one purpose. A change that alters the package also gets
its own version in that same commit. Write release notes in `changelog/<version>.md` for GitHub and the in-app update log.

### Writing for players

- Lead with changes that require action. Use the button and menu names players see on screen.
- Keep each change on one `* ` line. Aim for fewer than 150 words for a routine release.
- Use plain language. Skip promotional labels, implementation details and absolute promises.
- Reserve bold for controls and settings. Keep setup details in the guides.
- The generator adds Changes and Install. The updater reads the Changes section, so keep
  those headings intact. Preview both outputs with `tools/release-notes.sh <version>` and
  `python3 -I tools/changelog.py app-log`.

### Does it need a version?

- **Yes:** anything that changes what ships in the `.pkg`: `source/`, `assets/`, `third_party/`,
  `Makefile.ps3`, `mk/`, `sfo.xml`.
- **No:** tests, tools, CI workflows and docs alone. Commit them without a version, with a
  plain subject (no version prefix).

### Which number

Versions are `MAJOR.MINOR.PATCH` in `version.json`. PARAM.SFO allows `MINOR` and `PATCH` only
from 0 to 9, and `MAJOR` up to 99.

| Change | Bump | Example |
|---|---|---|
| A fix | `PATCH` | 0.0.1 → 0.0.2 |
| A fix when `PATCH` is 9 | `MINOR`, `PATCH` to 0 | 0.0.9 → 0.1.0 |
| A new feature or a visible change in behaviour | `MINOR`, `PATCH` to 0 | 0.0.4 → 0.1.0 |
| `MINOR` would pass 9, or a major change | ask the owner | |

Never reuse, skip or lower a version, and never reword a commit that was already released.

### Steps for a versioned change

1. Make the change, with a test where practical.
2. Set the new version in `version.json` and write `changelog/<version>.md`.
3. Run the checks below and `python3 -I tools/changelog.py check-notes <version>`.
4. When asked to commit, include the change, version and notes together. Use the subject
   `<version>: <what changed>`, for example `0.0.2: Fix the Downloads tab after a USB drive is unplugged`.
5. Push only when asked. Pull requests preview the notes. A push to `main` updates the nightly build.
   The owner publishes a stable release with **Actions → release → Run workflow** on `main`.
   Running it on another branch creates a pre-release for testers.

Do not tag, create, edit or delete releases by hand; the workflow does that.

### Checks before every commit

```sh
tools/check-layers.sh --check
make host tests && build/host/tests
python3 -I tools/test_changelog.py && python3 -I tools/test_site.py
python3 -I tools/test_i18n.py && python3 -I tools/i18n.py check
tools/build-ps3.sh pkg          # for versioned changes
tools/smoke.sh --ps3            # when PS3 code, the toolchain or the package changed
```

New or changed interface text needs `python3 -I tools/i18n.py extract` and `update` (see
`docs/DEVELOPMENT.md`, Translations).

### Commits

- Author: ` HunterBowTen <16805093+ HunterBowTen@users.noreply.github.com>`. Agents add their
  `Co-Authored-By` trailer.
- The owner commits straight to `main`. Everyone else opens a pull request into `main`, which
  is squash-merged, so its title becomes the commit subject and follows the rules above.
- Agents commit and push only when the owner asks. The owner's own agent settings take
  precedence over this file.

## CI

- Every job runs on GitHub's Ubuntu runners; the PS3 jobs use the Docker image with ccache.
  The repository is public: never register a self-hosted runner for it, because a pull request
  can change a workflow to run on one. The workflows still honour `PS3_RUNNER=mac`, but the
  variable and the Mac runner were removed on 2026-12-06.
- Workflow runs from anyone outside the repository wait for the owner's approval. Read a pull
  request that touches `.github/workflows/` before approving its run.
- Pages publishes the website from `main`.

## Testing

The release test plan is the owner's local `private/TEST-PLAN.md` (not in the repository). Log
results there, fix each bug as described above, and rerun the failed case on the new build.
