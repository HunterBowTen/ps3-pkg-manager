#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
version="$1"
pkg="${2:-PKGManager-$version.pkg}"
python3 -I tools/changelog.py notes "$version" --pkg "$pkg"
