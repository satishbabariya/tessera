#!/usr/bin/env bash
# Builds everything for the Linux downloads, with OpenSSL, zlib and the C++ library linked
# into the programs and into the C library. All that they then need from the machine they
# run on is glibc, and the scripts that package them fail if that is not so.
#
# glibc works with programs built against an older one and not the other way around, so
# this has to run on the oldest distribution to support. The workflow runs it in a
# container of AlmaLinux 8, which has glibc 2.28.
#
# The two libraries are pinned and digest-checked, as in nightly.yml. Updating one means
# changing its version and digest here.
#
# Usage: tools/build-linux-server.sh <build-dir> <new-dependencies-dir>
set -euo pipefail
BUILD="$1"; mkdir "$2"; DEPS="$(cd "$2" && pwd)"
cd "$(dirname "$0")/.."

OPENSSL_VERSION=3.5.10
OPENSSL_SHA256=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
ZLIB_VERSION=1.4
ZLIB_SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
HARDENING="-fstack-protector-strong -D_FORTIFY_SOURCE=2"
LINKING="-static-libstdc++ -static-libgcc -Wl,-z,relro,-z,now"

fetch() {
    curl -fsSL --retry 5 -o "$DEPS/$1.tar.gz" "$2"
    echo "$3  $DEPS/$1.tar.gz" | sha256sum -c -
    mkdir "$DEPS/$1"
    tar xzf "$DEPS/$1.tar.gz" -C "$DEPS/$1" --strip-components=1
}
fetch openssl "https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL_VERSION/openssl-$OPENSSL_VERSION.tar.gz" "$OPENSSL_SHA256"
fetch zlib "https://github.com/madler/zlib/releases/download/v$ZLIB_VERSION/zlib-$ZLIB_VERSION.tar.gz" "$ZLIB_SHA256"

mkdir -p "$DEPS/licenses"
cp "$DEPS/openssl/LICENSE.txt" "$DEPS/licenses/openssl.txt"
cp "$DEPS/zlib/LICENSE" "$DEPS/licenses/zlib.txt"

# Without no-autoload-config, it would read the settings of the machine's own OpenSSL,
# which can name things that this one does not have.
(cd "$DEPS/openssl"
 ./Configure "linux-$(uname -m)" no-shared no-module no-tests no-docs no-apps no-autoload-config \
     --prefix="$DEPS/installed" --libdir=lib --openssldir=/etc/ssl
 make -s -j"$(nproc)" build_libs
 make -s install_dev)
(cd "$DEPS/zlib"
 CFLAGS="-O3 -fPIC $HARDENING" ./configure --static --prefix="$DEPS/installed"
 make -s -j"$(nproc)" libz.a
 make -s install)

cmake -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$DEPS/installed" -DOPENSSL_ROOT_DIR="$DEPS/installed" \
      -DOPENSSL_USE_STATIC_LIBS=TRUE -DZLIB_USE_STATIC_LIBS=ON \
      -DZLIB_LIBRARY="$DEPS/installed/lib/libz.a" -DZLIB_INCLUDE_DIR="$DEPS/installed/include" \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
      -DCMAKE_C_FLAGS="$HARDENING" -DCMAKE_CXX_FLAGS="$HARDENING" \
      -DCMAKE_EXE_LINKER_FLAGS="-pie $LINKING" -DCMAKE_SHARED_LINKER_FLAGS="$LINKING"
cmake --build "$BUILD" --parallel
