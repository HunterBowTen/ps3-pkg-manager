#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

pin() { sed -n "s/^ARG $1=//p" tools/ps3-build.Dockerfile; }
PS3DEV_TAG="${PS3DEV_TAG:-$(pin PS3DEV_TAG)}"
PSL1GHT_COMMIT="$(pin PSL1GHT_COMMIT)"
PS3LIBRARIES_COMMIT="$(pin PS3LIBRARIES_COMMIT)"
PORTLIB_STEPS="32"
PORTLIBS_HASH="$(cat tools/ps3-portlibs/* | shasum -a 256 | cut -c1-16)"
TOP="${PS3_TOOLCHAIN_DIR:-$HOME/.cache/pkg-manager-ps3dev}"
DEST="$TOP/$PS3DEV_TAG/ps3dev"
STAMP_NAME=.pkg-manager-toolchain
STAMP_TEXT="tag=$PS3DEV_TAG psl1ght=$PSL1GHT_COMMIT ps3libraries=$PS3LIBRARIES_COMMIT steps=$PORTLIB_STEPS portlibs=$PORTLIBS_HASH"

current() { [ -f "$DEST/$STAMP_NAME" ] && [ "$(cat "$DEST/$STAMP_NAME")" = "$STAMP_TEXT" ]; }
case "${1:-}" in
  --path) echo "$DEST"; exit 0 ;;
  --check) current && { echo "$DEST"; exit 0; }
           [ -d "$DEST" ] && echo "ps3-toolchain: $DEST is out of date (tools/ps3-toolchain.sh installs the current one)" >&2
           exit 1 ;;
  --force) rm -f "$DEST/$STAMP_NAME" ;;
  "") ;;
  *) echo "usage: tools/ps3-toolchain.sh [--force|--check|--path]" >&2; exit 2 ;;
esac
if current; then
  echo "PS3 toolchain is current: $DEST"
  exit 0
fi

[ "$(uname -s)" = Darwin ] || { echo "ps3-toolchain: macOS only (elsewhere tools/build-ps3.sh uses Docker)" >&2; exit 2; }
case "$(uname -m)" in
  arm64) ASSET=ps3dev-macos-ARM64.tar.gz ;;
  x86_64) ASSET=ps3dev-macos-X64.tar.gz ;;
  *) echo "ps3-toolchain: no ps3toolchain build for $(uname -m)" >&2; exit 2 ;;
esac
command -v brew >/dev/null || { echo "ps3-toolchain: needs Homebrew (https://brew.sh)" >&2; exit 2; }
missing=()
for f in gmp libelf wget automake autoconf pkgconf openssl@3 make; do
  brew list --versions "$f" >/dev/null 2>&1 || missing+=("$f")
done
if [ ${#missing[@]} -gt 0 ]; then
  echo "ps3-toolchain: install these first:  brew install ${missing[*]}" >&2
  exit 2
fi

WORK="$TOP/.work-$$"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK"
export PS3DEV="$WORK/ps3dev" PSL1GHT="$WORK/ps3dev"
export PATH="$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin"
LOG="$WORK/log"
step() { echo "== $*"; }
fail() { echo "ps3-toolchain: $1 failed; the last lines of its log:" >&2; tail -25 "$LOG" >&2; exit 1; }

step "1/3 compilers: $ASSET of $PS3DEV_TAG"
URL="https://github.com/ps3dev/ps3toolchain/releases/download/$PS3DEV_TAG/$ASSET"
WANT="$(gh api "repos/ps3dev/ps3toolchain/releases/tags/$PS3DEV_TAG" \
  --jq ".assets[] | select(.name == \"$ASSET\") | .digest" 2>/dev/null | sed 's/^sha256://' || true)"
[ -n "$WANT" ] || WANT="$(curl -fsSL "https://api.github.com/repos/ps3dev/ps3toolchain/releases/tags/$PS3DEV_TAG" \
  | python3 -c 'import json,sys; a=[x for x in json.load(sys.stdin)["assets"] if x["name"]==sys.argv[1]]; print((a[0].get("digest") or "").removeprefix("sha256:") if a else "")' "$ASSET")"
curl -fL --progress-bar -o "$WORK/$ASSET" "$URL"
GOT="$(shasum -a 256 "$WORK/$ASSET" | cut -d' ' -f1)"
echo "   sha256 $GOT"
if [ -n "$WANT" ]; then
  [ "$GOT" = "$WANT" ] || { echo "ps3-toolchain: SHA-256 mismatch (GitHub says $WANT)" >&2; exit 1; }
else
  echo "   (GitHub gave no digest to check against)"
fi
tar -xzf "$WORK/$ASSET" -C "$WORK"
rm "$WORK/$ASSET"
ppu-gcc --version | head -1

step "2/3 PSL1GHT at ${PSL1GHT_COMMIT:0:8}"
git clone -q https://github.com/ps3dev/PSL1GHT.git "$WORK/psl1ght"
git -C "$WORK/psl1ght" -c advice.detachedHead=false checkout -q "$PSL1GHT_COMMIT"
JOBS="$(sysctl -n hw.ncpu)"
( cd "$WORK/psl1ght" && make install-ctrl && make -j"$JOBS" && make install ) >"$LOG" 2>&1 || fail PSL1GHT

step "3/3 libraries: pthread-emb (ps3libraries ${PS3LIBRARIES_COMMIT:0:8}), zlib, mbedTLS, libcurl"
git clone -q https://github.com/ps3dev/ps3libraries.git "$WORK/ps3libraries"
git -C "$WORK/ps3libraries" -c advice.detachedHead=false checkout -q "$PS3LIBRARIES_COMMIT"
# shellcheck disable=SC2086
"$WORK/ps3libraries/libraries.sh" $PORTLIB_STEPS >"$LOG" 2>&1 || fail ps3libraries
tools/ps3-portlibs/build.sh "$WORK/portlibs" >"$LOG" 2>&1 || fail ps3-portlibs
for lib in libz.a libmbedtls.a libmbedx509.a libmbedcrypto.a libcurl.a; do
  [ -f "$PS3DEV/portlibs/ppu/lib/$lib" ] || { echo "ps3-toolchain: $lib is missing after the build" >&2; fail ps3-portlibs; }
done

find "$PS3DEV" -type l | while IFS= read -r l; do
  t="$(readlink "$l")"
  case "$t" in "$WORK/ps3dev"/*) ln -sfn "$DEST${t#"$WORK/ps3dev"}" "$l" ;; esac
done
echo "$STAMP_TEXT" >"$PS3DEV/$STAMP_NAME"
rm -rf "$DEST"
mkdir -p "$(dirname "$DEST")"
mv "$PS3DEV" "$DEST"
echo "PS3 toolchain installed: $DEST"
