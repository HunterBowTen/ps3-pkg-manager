## What it changes

One purpose per pull request. The title becomes the commit subject: what players see or can now do, in one sentence. A change to the package starts with its new version, for example `1.0.1: Fix ...`.

## How it was tested

- [ ] Desktop build
- [ ] RPCS3
- [ ] Real PS3 (firmware: )

## Checklist

- [ ] `tools/check-layers.sh --check`
- [ ] `make host tests && build/host/tests`
- [ ] `python3 -I tools/test_changelog.py && python3 -I tools/test_i18n.py && python3 -I tools/i18n.py check`
- [ ] `tools/build-ps3.sh pkg` (changes to what ships in the package)
- [ ] `version.json` set and the title starts with the version (changes to what ships in the package)
- [ ] No list addresses, package links, keys or content added
