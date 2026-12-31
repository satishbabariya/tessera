#!/usr/bin/env bash
# Makes the archive that somebody on Linux or macOS can unpack and run a server from: the
# two programs, a guide, and the licenses of everything that is linked into them.
#
# It fails if a program needs a library that a machine may not have, or a newer system than
# docs/linux-server.md or docs/macos-server.md says.
#
# Usage: tools/package-unix-server.sh <build-dir> <new-output-dir> [<dir with more licenses>]
set -euo pipefail
BUILD="$1"; OUT="$2"; LICENSES="${3:-}"
cd "$(dirname "$0")/.."

GLIBC=2.28  # also in docs/linux-server.md, and set by the container in the workflow
MACOS=14.0  # also in docs/macos-server.md, and set in the workflow

case "$(uname -s)-$(uname -m)" in
    Linux-x86_64)  PLATFORM=linux-x64;   GUIDE=docs/linux-server.md ;;
    Linux-aarch64) PLATFORM=linux-arm64; GUIDE=docs/linux-server.md ;;
    Darwin-arm64)  PLATFORM=macos-arm64; GUIDE=docs/macos-server.md ;;
    *) echo "FAIL: there is no download for $(uname -s) on $(uname -m)"; exit 1 ;;
esac
VERSION=$(sed -n 's/^VERSION: *//p' dependencies.yml)
NAME="tessera-server-$VERSION-$PLATFORM"
mkdir "$OUT" # Fails if it exists, so nothing from an earlier build can end up in the package
mkdir -p "$OUT/$NAME/licenses"

for name in tessera-sync-server tessera-token; do
    program="$OUT/$NAME/$name"
    cp "$BUILD/src/tessera/sync/server/$name" "$program"
    if [ "$PLATFORM" = macos-arm64 ]; then
        needs=$(otool -L "$program" | tail -n +2 | awk '{print $1}')
        extra=$(grep -vE '^(/usr/lib/|/System/Library/)' <<< "$needs" || true)
        system=$(vtool -show-build "$program" | awk '$1 == "minos" {print $2}')
        [ "$system" = "$MACOS" ] || { echo "FAIL: $name needs macOS '$system', not $MACOS"; exit 1; }
        # Apple silicon only runs signed programs. The linker does that, without saying who
        # made them, which is why macOS warns about them.
        codesign --verify --strict "$program"
    else
        strip "$program"
        needs=$(readelf -d "$program" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
        extra=$(grep -vE '^(lib(c|m|dl|rt|pthread)\.so\.[0-9]+|ld-linux-.*)$' <<< "$needs" || true)
        newest=$( (readelf --version-info "$program" | grep -oE 'GLIBC_[0-9.]+' | cut -d_ -f2
                   echo "$GLIBC") | sort -V | tail -1)
        [ "$newest" = "$GLIBC" ] || { echo "FAIL: $name needs glibc $newest, not $GLIBC"; exit 1; }
    fi
    [ -n "$needs" ] || { echo "FAIL: could not tell which libraries $name needs"; exit 1; }
    [ -z "$extra" ] || { echo "FAIL: $name needs these, which not every machine has:"; echo "$extra"; exit 1; }
done

cp "$GUIDE" "$OUT/$NAME/README.md"
cp LICENSE "$OUT/$NAME/licenses/tessera.txt"
cp THIRD-PARTY-NOTICES "$OUT/$NAME/licenses/third-party-notices.txt"
if [ "$PLATFORM" != macos-arm64 ]; then
    cp "$LICENSES/openssl.txt" "$LICENSES/zlib.txt" "$OUT/$NAME/licenses/"
fi

cd "$OUT"
# macOS puts extended attributes in extra files, unless it is told not to
COPYFILE_DISABLE=1 tar czf "$NAME.tar.gz" "$NAME"
shasum -a 256 "$NAME.tar.gz" > "$NAME.tar.gz.sha256"
cat "$NAME.tar.gz.sha256"
