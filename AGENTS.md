# Instructions for coding agents

PKG Manager is a PS3-only homebrew app (C++17, PSL1GHT), written from scratch. The owner is
AndriiKr. Read `docs/DEVELOPMENT.md` for the build, the layers and the tools.

## Ground rules

- PS3 only. Add nothing for other consoles (no PS4 or PS5 code, data, docs or plans).
- No comments in code or scripts. Name things so they explain themselves.
- No credits or references to older projects this app replaced. PKGi-PS3 appears only as a list
  format. Third-party licences stay in `NOTICE` and `licenses/`.
- The code must build with Mbed TLS 2.28 (Ubuntu, used by CI's desktop jobs) and 3.x (the Mac and
  the PS3 build), and tests must not depend on the machine's timezone, locale or file system case.

## Changes, versions and the changelog

Every change is one small commit with one purpose. A change that alters the package also gets
its own version and changelog entry in that same commit.

### Does it need a version?

- **Yes:** anything that changes what ships in the `.pkg`: `source/`, `assets/`, `third_party/`,
  `Makefile.ps3`, `mk/`, `sfo.xml`.
- **No:** tests, tools, CI workflows and docs alone. Commit them without a version or changelog
  entry.

### Which number

Versions are `MAJOR.MINOR.PATCH` in `version.json`. PARAM.SFO allows `MINOR` and `PATCH` only
from 0 to 9, and `MAJOR` up to 99.

| Change | Bump | Example |
|---|---|---|
| A fix | `PATCH` | 0.0.1 → 0.0.2 |
| A fix when `PATCH` is 9 | `MINOR`, `PATCH` to 0 | 0.0.9 → 0.1.0 |
| A new feature or a visible change in behaviour | `MINOR`, `PATCH` to 0 | 0.0.4 → 0.1.0 |
| `MINOR` would pass 9, or a major change | ask the owner | |

Never reuse, skip or lower a version, and never edit a section that was already released.

### Steps for a versioned change

1. Make the change, with a test where practical.
2. Add one bullet to `CHANGELOG.md` under `## [Unreleased]()`, in `### Added`, `### Fixed` or
   `### Misc`. Write for players: what they see or can now do, in one or two sentences, with no
   file, function or internal names.
3. Run `python3 -I tools/changelog.py release <version>`. It moves the bullets under the new
   version, sets `version.json` and rewrites `assets/changelog.txt`.
4. Run the checks below.
5. Commit the change together with `CHANGELOG.md`, `version.json` and `assets/changelog.txt`.
   Subject: `<version>: <what changed>`, for example `0.0.2: Fix the Downloads tab after a USB
   drive is unplugged`.
6. Push that commit on its own and let the release workflow finish before pushing the next
   version. Every push to `main` with a new version publishes `v<version>` with its package. A
   push that carries several new versions releases only the last one, and the others are lost.

Do not tag, create, edit or delete releases by hand; the workflow does that.

### Checks before every commit

```sh
tools/check-layers.sh --check
make host tests && build/host/tests
python3 -I tools/test_changelog.py && python3 -I tools/test_i18n.py && python3 -I tools/i18n.py check
python3 -I tools/changelog.py app-log --check
tools/build-ps3.sh pkg          # for versioned changes
tools/smoke.sh --ps3            # when PS3 code, the toolchain or the package changed
```

New or changed interface text needs `python3 -I tools/i18n.py extract` and `update` (see
`docs/DEVELOPMENT.md`, Translations).

### Commits

- Author: `AndriiKr <16805093+AndriiKr@users.noreply.github.com>`. Agents add their
  `Co-Authored-By` trailer.
- Commit straight to `main`; there are no feature branches while the owner works alone.
- Agents commit and push only when the owner asks. The owner's own agent settings take
  precedence over this file.

## CI

- The PS3 jobs (`build` > `ps3`, `release` > `publish`) run natively on the owner's self-hosted
  Mac runner while the repository variable `PS3_RUNNER` is `mac`, and on GitHub's Ubuntu runners
  (Docker image with ccache) otherwise. Pull requests never run on the Mac.
- The desktop and test jobs always run on GitHub's Ubuntu runners.
- Pages is off while the repository is private.

## Testing

The release test plan is the owner's local `private/TEST-PLAN.md` (not in the repository). Log
results there, fix each bug as described above, and rerun the failed case on the new build.
