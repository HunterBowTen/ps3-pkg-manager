#!/usr/bin/env bash
# Builds the vanilla desktop app (SDL) and packs it for a release:
#   linux    PKGManager-<version>-linux-<arch>.tar.gz    (needs SDL2 and libcurl from the system)
#   windows  PKGManager-<version>-windows-<arch>.zip     (MSYS2 UCRT64 shell; DLLs included)
#   macos    PKGManager-<version>-macos-<arch>.zip       (PKG Manager.app; SDL2 included, ad-hoc signed)
# Vanilla means: no built-in keys (the keys file is cleared and not read), no config.json (the app writes its
# defaults on first start), and nothing from a side build such as PSVault. The build stops if any of that leaks in.
# Usage: tools/desktop-package.sh [linux|windows|macos]   (default: this machine). Output in dist/desktop/.
set -euo pipefail
cd "$(dirname "$0")/.."

case "$(uname -s)" in
  Linux) here=linux ;;
  Darwin) here=macos ;;
  MINGW* | MSYS* | CYGWIN*) here=windows ;;
  *) here=unknown ;;
esac
os="${1:-$here}"
if [ "$os" != "$here" ]; then
  echo "desktop-package: build $os on $os (this is $here)" >&2
  exit 1
fi
case "$(uname -m)" in
  x86_64 | amd64) arch=x86_64 ;;
  arm64 | aarch64) arch=arm64 ;;
  *) arch="$(uname -m)" ;;
esac
version="$(python3 -c 'import json;print(json.load(open("version.json"))["app_version"])')"
name="PKGManager-$version-$os-$arch"
stage="build/desktop/$name"
out="dist/desktop"
jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
# macOS: the app's own code runs on macOS 11 and later; the bundled SDL2 may ask for more (see Info.plist).
[ "$os" = macos ] && export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-11.0}"

say() { echo "desktop-package: $*" >&2; }
fail() { echo "::error::desktop-package: $*" >&2; exit 1; }
sha256() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# 1. Vanilla build: clear the built-in keys and point the keys lookup at nothing, then rebuild the key table.
python3 -I tools/make-builtin-keys.py --clear
export PKGM_KEYS_FILE="$PWD/build/no-keys-for-desktop-releases"
rm -f "$PKGM_KEYS_FILE"
rm -rf build/host/obj build/host/pkg-manager-sdl build/host/pkg-manager-sdl.exe
make -j"$jobs" sdl APP_VERSION="$version"
[ ! -e build/generated/ps3_keys_builtin.inc ] || fail "built-in keys are present (build/generated/ps3_keys_builtin.inc)"

bin=build/host/pkg-manager-sdl
[ "$os" = windows ] && bin="$bin.exe"
[ -f "$bin" ] || fail "no $bin after the build"
python3 -I - "$bin" <<'PY'
import sys
from pathlib import Path

binary = Path(sys.argv[1]).read_bytes()
imported_title_tag = b"\0(PSVault)\0"
if b"psvault" in binary.replace(imported_title_tag, b"\0").lower():
    sys.exit("Unexpected PSVault data in " + sys.argv[1] + ". Build from a clean checkout.")
PY
for f in assets/config.json assets/*.json; do [ -e "$f" ] && fail "$f would ship a config"; done

# 2. Files every bundle carries: assets (with the fonts and the changelog), licences.
rm -rf "$stage" && mkdir -p "$stage" "$out"
put_assets() {
  local dest="$1"
  mkdir -p "$dest"
  cp -RL assets/. "$dest/"
  rm -rf "$dest/fonts" && cp -RL third_party/fonts "$dest/fonts"
  python3 -I tools/changelog.py app-log --out "$dest/changelog.txt" || say "no changelog (no git history)"
}
put_licences() {
  local dest="$1"
  mkdir -p "$dest"
  cp LICENSE NOTICE "$dest/"
  cp -R licenses "$dest/licenses"
}

case "$os" in
  linux)
    cp "$bin" "$stage/pkg-manager"
    strip "$stage/pkg-manager" || true
    put_assets "$stage/assets"
    put_licences "$stage"
    cp packaging/desktop/icon.png "$stage/pkg-manager.png"
    cat > "$stage/README.txt" <<EOF
PKG Manager $version for Linux ($arch)

Run ./pkg-manager from this folder. It needs SDL2 and libcurl from your distribution:
  Debian/Ubuntu: sudo apt install libsdl2-2.0-0 libcurl4t64   (libcurl4 on older releases)
  Fedora:        sudo dnf install SDL2 libcurl
  Arch:          sudo pacman -S sdl2 curl
Settings and lists live in ~/.local/share/HunterBowTen/PKG Manager/; downloads go to ~/Downloads/PKG Manager/.
Keyboard: arrows move, Enter opens, Esc goes back, S searches, Space sorts, Q/E switch tabs, Tab downloads.
EOF
    say "libraries the Linux build needs:"
    ldd "$stage/pkg-manager" | sed 's/^/  /' >&2 || true
    tar -C build/desktop -czf "$out/$name.tar.gz" "$name"
    file="$name.tar.gz"
    ;;
  windows)
    cp "$bin" "$stage/PKGManager.exe"
    strip "$stage/PKGManager.exe" || true
    put_assets "$stage/assets"
    put_licences "$stage"
    mkdir -p "$stage/licenses/msys2"
    # The MinGW DLLs the program loads, and the licences of the MSYS2 packages they come from.
    ldd "$stage/PKGManager.exe" | awk '{print $3}' | grep -i -E '^/(ucrt64|mingw64|clang64)/bin/.*\.dll$' | sort -u |
      while read -r dll; do
        cp "$dll" "$stage/"
        pkg="$(pacman -Qoq "$dll" 2>/dev/null || true)"
        base="${pkg#mingw-w64-ucrt-x86_64-}"
        base="${base#mingw-w64-x86_64-}"
        for dir in "/ucrt64/share/licenses/$base" "/mingw64/share/licenses/$base"; do
          if [ -n "$base" ] && [ -d "$dir" ]; then cp -R "$dir" "$stage/licenses/msys2/$base"; break; fi
        done
      done
    # An SDL2 that is sdl2-compat loads SDL3.dll at start; ldd cannot see that.
    if LC_ALL=C grep -a -q -i "SDL3.dll" "$stage/SDL2.dll" 2>/dev/null; then
      sdl3="$(dirname "$(command -v sdl2-config)")/SDL3.dll"
      [ -f "$sdl3" ] || fail "SDL2.dll is sdl2-compat but $sdl3 is missing (install mingw-w64-ucrt-x86_64-sdl3)"
      cp "$sdl3" "$stage/"
      say "bundled SDL3.dll for sdl2-compat"
    fi
    still="$(ldd "$stage/PKGManager.exe" | grep -i -E '/(ucrt64|mingw64|clang64)/' || true)"
    [ -z "$still" ] || say "DLLs still loaded from MSYS2 (check the bundle): $still"
    cat > "$stage/README.txt" <<EOF
PKG Manager $version for Windows ($arch)

Run PKGManager.exe from this folder (keep the DLLs and the assets folder next to it).
Windows may warn that the program is from an unknown publisher: choose More info > Run anyway.
Settings and lists live in %APPDATA%\\HunterBowTen\\PKG Manager\\; downloads go to Downloads\\PKG Manager\\.
Keyboard: arrows move, Enter opens, Esc goes back, S searches, Space sorts, Q/E switch tabs, Tab downloads.
EOF
    (cd build/desktop && rm -f "$name.zip" && zip -qr "$name.zip" "$name")
    mv "build/desktop/$name.zip" "$out/$name.zip"
    file="$name.zip"
    ;;
  macos)
    app="$stage/PKG Manager.app"
    mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" "$app/Contents/Frameworks"
    cp "$bin" "$app/Contents/MacOS/pkg-manager"
    put_assets "$app/Contents/Resources/assets"
    put_licences "$app/Contents/Resources"
    # Icon from the 1024 px PNG.
    iconset="build/desktop/AppIcon.iconset"
    rm -rf "$iconset" && mkdir -p "$iconset"
    for s in 16 32 128 256 512; do
      sips -z $s $s packaging/desktop/icon.png --out "$iconset/icon_${s}x${s}.png" >/dev/null
      sips -z $((s * 2)) $((s * 2)) packaging/desktop/icon.png --out "$iconset/icon_${s}x${s}@2x.png" >/dev/null
    done
    iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"
    # Copy every non-system library (Homebrew's SDL2 and what it pulls in) and point the program at the copies.
    queue=("$app/Contents/MacOS/pkg-manager")
    while [ ${#queue[@]} -gt 0 ]; do
      target="${queue[0]}"
      queue=("${queue[@]:1}")
      while read -r dep; do
        case "$dep" in /usr/lib/* | /System/*) continue ;; esac
        [ -f "$dep" ] || continue
        lib="$(basename "$dep")"
        if [ ! -f "$app/Contents/Frameworks/$lib" ]; then
          cp -L "$dep" "$app/Contents/Frameworks/$lib"
          chmod u+w "$app/Contents/Frameworks/$lib"
          install_name_tool -id "@executable_path/../Frameworks/$lib" "$app/Contents/Frameworks/$lib"
          cp "$(dirname "$(readlink -f "$dep")")/../share/doc/"*/LICENSE* "$app/Contents/Resources/licenses/" 2>/dev/null || true
          queue+=("$app/Contents/Frameworks/$lib")
        fi
        install_name_tool -change "$dep" "@executable_path/../Frameworks/$lib" "$target"
      done < <(otool -L "$target" | tail -n +2 | awk '{print $1}')
    done
    # The oldest macOS the bundle runs on: the highest minimum of the program and the libraries it carries.
    min_macos="$(for f in "$app/Contents/MacOS/pkg-manager" "$app/Contents/Frameworks/"*; do
      vtool -show-build "$f" 2>/dev/null | awk '/minos/{print $2}'; done | sort -V | tail -n 1)"
    sed -e "s/@VERSION@/$version/g" -e "s/@MIN_MACOS@/${min_macos:-11.0}/g" packaging/desktop/Info.plist.in > "$app/Contents/Info.plist"
    say "runs on macOS ${min_macos:-11.0} and later"
    # Homebrew's sdl2 is sdl2-compat, which loads SDL3 at start from next to itself (@loader_path/libSDL3.dylib).
    if LC_ALL=C grep -a -q "libSDL3.dylib" "$app/Contents/Frameworks/libSDL2-2.0.0.dylib" 2>/dev/null; then
      sdl3="$(brew --prefix sdl3)/lib/libSDL3.0.dylib"
      [ -f "$sdl3" ] || fail "the bundled SDL2 is sdl2-compat but SDL3 is missing ($sdl3): brew install sdl3"
      cp -L "$sdl3" "$app/Contents/Frameworks/libSDL3.dylib"
      chmod u+w "$app/Contents/Frameworks/libSDL3.dylib"
      install_name_tool -id "@loader_path/libSDL3.dylib" "$app/Contents/Frameworks/libSDL3.dylib"
      [ -f "$(brew --prefix sdl3)/LICENSE.txt" ] && cp "$(brew --prefix sdl3)/LICENSE.txt" "$app/Contents/Resources/licenses/SDL3-LICENSE.txt"
      say "bundled SDL3 for sdl2-compat"
    fi
    sdl_licence="$(brew --prefix sdl2 2>/dev/null)/LICENSE.txt"
    [ -f "$sdl_licence" ] && cp "$sdl_licence" "$app/Contents/Resources/licenses/SDL2-LICENSE.txt"
    left="$(otool -L "$app/Contents/MacOS/pkg-manager" "$app/Contents/Frameworks/"* | grep -E '/opt/homebrew|/usr/local' || true)"
    [ -z "$left" ] || fail "libraries still point at Homebrew: $left"
    codesign --force --deep --sign - "$app"
    cat > "$stage/README.txt" <<EOF
PKG Manager $version for macOS ($arch)

Drag "PKG Manager.app" to Applications. The app is not notarized: the first time, right-click it and choose Open
(or run: xattr -dr com.apple.quarantine "/Applications/PKG Manager.app").
Settings and lists live in ~/Library/Application Support/HunterBowTen/PKG Manager/; downloads go to ~/Downloads/PKG Manager/.
Keyboard: arrows move, Enter opens, Esc goes back, S searches, Space sorts, Q/E switch tabs, Tab downloads.
EOF
    (cd "$stage" && rm -f "../$name.zip" && ditto -c -k --sequesterRsrc --keepParent "PKG Manager.app" "../$name.zip" && \
      zip -q "../$name.zip" README.txt)
    mv "build/desktop/$name.zip" "$out/$name.zip"
    file="$name.zip"
    ;;
  *)
    fail "unknown OS $os"
    ;;
esac

(cd "$out" && sha256 "$file" > "$file.sha256" && cat "$file.sha256")
say "$out/$file"
