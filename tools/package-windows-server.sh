#!/usr/bin/env bash
# Makes the zip file that somebody on Windows can unpack and run a server from: the two
# programs, a guide, and the licenses of everything that is linked into them.
#
# The build has to be a static one (vcpkg's x64-windows-static), so that the programs
# need nothing that is not part of Windows. This fails if they do.
#
# Usage: tools/package-windows-server.sh <build-dir> <vcpkg-installed-dir> <new-output-dir>
#   e.g. tools/package-windows-server.sh build "$VCPKG_INSTALLATION_ROOT/installed/x64-windows-static" out
set -euo pipefail
BUILD="$1"; VCPKG="$2"; OUT="$3"
cd "$(dirname "$0")/.."

VERSION=$(sed -n 's/^VERSION: *//p' dependencies.yml | tr -d '\r')
NAME="tessera-server-$VERSION-windows-x64"
mkdir "$OUT" # Fails if it exists, so nothing from an earlier build can end up in the package
mkdir -p "$OUT/$NAME/licenses"

for program in tessera-sync-server tessera-token; do
    exe="$BUILD/src/tessera/sync/server/Release/$program.exe"
    tools/verify/needs-only-the-system.sh "$exe"
    cp "$exe" "$OUT/$NAME/"
done

# Notepad opens these when somebody double-clicks them
cp docs/windows-server.md "$OUT/$NAME/README.txt"
cp LICENSE "$OUT/$NAME/licenses/tessera.txt"
cp THIRD-PARTY-NOTICES "$OUT/$NAME/licenses/third-party-notices.txt"
cp "$VCPKG/share/openssl/copyright" "$OUT/$NAME/licenses/openssl.txt"
cp "$VCPKG/share/zlib/copyright" "$OUT/$NAME/licenses/zlib.txt"

cd "$OUT"
7z a -tzip -bso0 "$NAME.zip" "$NAME"
sha256sum "$NAME.zip" | tr -d '*' > "$NAME.zip.sha256"
cat "$NAME.zip.sha256"
