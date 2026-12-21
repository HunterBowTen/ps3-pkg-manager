#!/usr/bin/env bash
# Builds a static mbedTLS 3.6 LTS for the desktop release (the licence signer needs mbedTLS 2 or 3, and system
# packages may be 4.x or 2.x). Prints the install prefix; pass it to the build as
# HOST_CRYPTO_LIBS=<prefix>/lib/libmbedcrypto.a and MBEDTLS_PREFIX=<prefix>.
set -euo pipefail
cd "$(dirname "$0")/.."

MBEDTLS_VERSION=3.6.8
MBEDTLS_SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b

work="build/deps"
prefix="$PWD/$work/mbedtls-$MBEDTLS_VERSION-install"
show() { if command -v cygpath >/dev/null; then cygpath -m "$1"; else echo "$1"; fi; }
if [ -f "$prefix/lib/libmbedcrypto.a" ]; then
  show "$prefix"
  exit 0
fi
mkdir -p "$work"
tarball="$work/mbedtls-$MBEDTLS_VERSION.tar.bz2"
if [ ! -f "$tarball" ]; then
  curl -fsSL --retry 3 -o "$tarball.part" \
    "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VERSION/mbedtls-$MBEDTLS_VERSION.tar.bz2"
  mv "$tarball.part" "$tarball"
fi
if command -v sha256sum >/dev/null; then sum="$(sha256sum "$tarball" | cut -d' ' -f1)"; else sum="$(shasum -a 256 "$tarball" | cut -d' ' -f1)"; fi
if [ "$sum" != "$MBEDTLS_SHA256" ]; then
  echo "mbedTLS $MBEDTLS_VERSION: SHA-256 $sum does not match $MBEDTLS_SHA256" >&2
  rm -f "$tarball"
  exit 1
fi
rm -rf "$work/mbedtls-$MBEDTLS_VERSION"
tar -xjf "$tarball" -C "$work"
cmake -S "$work/mbedtls-$MBEDTLS_VERSION" -B "$work/mbedtls-build" -G "${CMAKE_GENERATOR:-Ninja}" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON \
  -DMBEDTLS_FATAL_WARNINGS=OFF >&2
cmake --build "$work/mbedtls-build" --parallel "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)" >&2
cmake --install "$work/mbedtls-build" >&2
show "$prefix"
