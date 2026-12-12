#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:?usage: build.sh <work folder>}"
: "${PS3DEV:?set PS3DEV}" "${PSL1GHT:?set PSL1GHT}"
PREFIX="${PORTLIBS_PREFIX:-$PS3DEV/pkgm-portlibs}"
JOBS="$( (nproc || sysctl -n hw.ncpu) 2>/dev/null || echo 4)"

ZLIB_VERSION=1.4
ZLIB_SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
MBEDTLS_VERSION=3.6.8
MBEDTLS_SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
CURL_VERSION=8.24.0
CURL_SHA256=879678355aba249bff88332d297dae28c606dbd435720faa52d166c2abf15ef4

CC=ppu-gcc AR=ppu-ar RANLIB=ppu-ranlib
CFLAGS_PS3="-O2 -mcpu=cell -std=gnu17"
INC_PS3="-I$PSL1GHT/ppu/include -I$PREFIX/include"
mkdir -p "$WORK" "$PREFIX/lib" "$PREFIX/include"
cd "$WORK"

sha256() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
fetch() {
  local file="${1##*/}"
  [ -f "$file" ] && [ "$(sha256 "$file")" = "$2" ] && return 0
  curl -fsSL --retry 3 -o "$file" "$1"
  [ "$(sha256 "$file")" = "$2" ] || { echo "ps3-portlibs: SHA-256 mismatch for $file" >&2; exit 1; }
}

echo "== zlib $ZLIB_VERSION"
fetch "https://github.com/madler/zlib/releases/download/v$ZLIB_VERSION/zlib-$ZLIB_VERSION.tar.gz" "$ZLIB_SHA256"
rm -rf "zlib-$ZLIB_VERSION" && tar -xzf "zlib-$ZLIB_VERSION.tar.gz"
( cd "zlib-$ZLIB_VERSION"
  CC=$CC AR=$AR RANLIB=$RANLIB CFLAGS="$CFLAGS_PS3" CHOST=powerpc64-ps3-elf \
    ./configure --prefix="$PREFIX" --static
  make -j"$JOBS" libz.a
  make install-libs-only install-headers 2>/dev/null || {
    cp libz.a "$PREFIX/lib/"; cp zlib.h zconf.h "$PREFIX/include/"; } )

echo "== mbedTLS $MBEDTLS_VERSION"
fetch "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VERSION/mbedtls-$MBEDTLS_VERSION.tar.bz2" "$MBEDTLS_SHA256"
rm -rf "mbedtls-$MBEDTLS_VERSION" && tar -xjf "mbedtls-$MBEDTLS_VERSION.tar.bz2"
( cd "mbedtls-$MBEDTLS_VERSION"
  cfg() { python3 scripts/config.py "$@"; }
  cfg set MBEDTLS_NO_PLATFORM_ENTROPY
  cfg set MBEDTLS_ENTROPY_HARDWARE_ALT
  cfg set MBEDTLS_PLATFORM_MS_TIME_ALT
  cfg unset MBEDTLS_NET_C
  cfg unset MBEDTLS_TIMING_C
  cfg unset MBEDTLS_HAVE_ASM
  cfg set MBEDTLS_THREADING_C
  cfg set MBEDTLS_THREADING_PTHREAD
  cfg unset MBEDTLS_PSA_CRYPTO_STORAGE_C
  cfg unset MBEDTLS_PSA_ITS_FILE_C
  make -C library -j"$JOBS" CC=$CC AR=$AR \
    CFLAGS="$CFLAGS_PS3 $INC_PS3" static
  $CC $CFLAGS_PS3 -Wall -Werror -Iinclude $INC_PS3 -c "$HERE/platform_ps3.c" -o library/platform_ps3.o
  $AR rs library/libmbedcrypto.a library/platform_ps3.o
  rm -rf "$PREFIX/include/mbedtls" "$PREFIX/include/psa"
  cp -R include/mbedtls include/psa "$PREFIX/include/"
  cp library/libmbedtls.a library/libmbedx509.a library/libmbedcrypto.a "$PREFIX/lib/"
  cp LICENSE "$PREFIX/include/mbedtls/LICENSE" )

echo "== libcurl $CURL_VERSION"
fetch "https://github.com/curl/curl/releases/download/curl-${CURL_VERSION//./_}/curl-$CURL_VERSION.tar.gz" "$CURL_SHA256"
rm -rf "curl-$CURL_VERSION" && tar -xzf "curl-$CURL_VERSION.tar.gz"
( cd "curl-$CURL_VERSION"
  patch -p1 < "$HERE/curl-ps3-nonblock.patch"
  mkdir build-ppu && cd build-ppu
  CC=$CC AR=$AR RANLIB=$RANLIB \
  CFLAGS="$CFLAGS_PS3" \
  CPPFLAGS="$INC_PS3 -DSOCK_CLOEXEC=0" \
  LDFLAGS="-L$PSL1GHT/ppu/lib -L$PREFIX/lib" \
  LIBS="-lnet -lsysutil -lsysmodule -lrt -llv2 -lm" \
  PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" \
    ../configure --host=powerpc64-ps3-elf --prefix="$PREFIX" \
      --disable-shared --enable-static \
      --with-mbedtls="$PREFIX" --with-zlib="$PREFIX" \
      --enable-http --disable-ftp --disable-file --disable-ldap --disable-ldaps --disable-rtsp \
      --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smb \
      --disable-smtp --disable-gopher --disable-mqtt --disable-websockets --disable-ipfs \
      --disable-ipv6 --disable-threaded-resolver --disable-ntlm --disable-kerberos-auth \
      --disable-unix-sockets --disable-socketpair --disable-docs --disable-manual --disable-libcurl-option \
      --without-libpsl --without-brotli --without-zstd --without-nghttp2 --without-nghttp3 \
      --without-ngtcp2 --without-libidn2 --without-libssh2 --without-librtmp \
      --without-ca-bundle --without-ca-path --without-ca-fallback
  make -C lib -j"$JOBS"
  make -C lib install
  make -C ../include install 2>/dev/null || make -C include install )
echo "ps3-portlibs: zlib $ZLIB_VERSION, mbedTLS $MBEDTLS_VERSION, libcurl $CURL_VERSION in $PREFIX"
