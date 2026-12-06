# Contributing to PKG Manager

Thanks for helping. Bug reports, translations, fixes and ideas are all welcome.

## Before you start

- **Questions and help** go to [Discussions](https://github.com/HunterBowTen/ps3-pkg-manager/discussions).
- **Bugs and ideas** go to [Issues](https://github.com/HunterBowTen/ps3-pkg-manager/issues/new/choose). For a bug, attach `pkg-manager.log` and remove any list addresses from it.
- **Security problems** are reported privately: see [SECURITY.md](SECURITY.md).
- For a larger change, open an issue first so we can agree on it before you write the code.

PKG Manager ships no content, no list addresses and no keys. Do not add any, and do not post links to packages or lists in issues or pull requests.

## Ground rules

- PS3 only: nothing for other consoles.
- No comments in code or scripts. Name things so they explain themselves.
- The code must build with Mbed TLS 2.28 and 3.x, and tests must not depend on the machine's timezone, locale or file system case.

## Building and testing

The [developer guide](docs/DEVELOPMENT.md) covers the PS3 toolchain, the desktop build and the tools. The desktop build runs the same interface without a console, which is the fastest way to try a change:

```sh
make host && tools/mac-run.sh
```

Run these before you open a pull request:

```sh
tools/check-layers.sh --check
make host tests && build/host/tests
python3 -I tools/test_changelog.py && python3 -I tools/test_i18n.py && python3 -I tools/i18n.py check
tools/build-ps3.sh pkg          # when you change what ships in the package
```

New or changed interface text needs `python3 -I tools/i18n.py extract` and `update` (see the developer guide's Translations section).

## Pull requests

- One pull request, one purpose. Keep it small.
- Pull requests are squash-merged, so the **title** becomes the commit subject and, for a versioned change, the release note players read. Write what players see or can now do, in one sentence, with no file or function names.
- A change to what ships in the package (`source/`, `assets/`, `third_party/`, `Makefile.ps3`, `mk/`, `sfo.xml`) also sets the next version in `version.json` and starts its title with that version, for example `1.0.1: Fix the Downloads tab after a USB drive is unplugged`. A fix bumps `PATCH`, a new feature or visible change bumps `MINOR`. Tests, tools, CI and docs alone need no version.
- If you can, say how you tested it: the desktop build, RPCS3 or a real PS3, and which firmware.
- The first workflow run of a pull request from outside the repository waits for the owner's approval.

## Translations

The interface is in 19 languages. Most translations are machine drafts that need a native speaker's review, and corrections are very welcome. See the developer guide's [Translations](docs/DEVELOPMENT.md#translations) section.

## Licence

PKG Manager is under the [GNU GPL v3](LICENSE). By contributing, you agree that your contribution is released under the same licence.
