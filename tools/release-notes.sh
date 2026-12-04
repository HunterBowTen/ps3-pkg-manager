#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
version="$1"
pkg="${2:-PKGManager-$version.pkg}"
prev="$(git tag --list 'v[0-9]*' --sort=-v:refname --merged HEAD | grep -vx "v$version" | head -1 || true)"
python3 -I tools/changelog.py notes "$version" --pkg "$pkg" \
  --fallback <(git log --no-merges --format='* %s' ${prev:+"$prev..HEAD"})
