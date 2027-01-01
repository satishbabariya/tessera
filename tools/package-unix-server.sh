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
    cp "$BUILD/src/tessera/sync/server/$name" "$OUT/$NAME/$name"
    # On macOS that would damage the signature
    [ "$PLATFORM" = macos-arm64 ] || strip "$OUT/$NAME/$name"
done
tools/verify/needs-only-the-system.sh "$OUT/$NAME"/tessera-*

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
