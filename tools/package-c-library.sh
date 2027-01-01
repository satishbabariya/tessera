#!/usr/bin/env bash
# Makes the archive with which somebody can use Tessera from a language other than C++
# without building it: the C library and its header, the examples that use them, a guide,
# and a sync server to try them with. It has the layout of an installed Tessera, so what
# works with one works with the other.
#
# It goes next to the archive of the server and takes the programs and the licenses from
# there, so run package-unix-server.sh or package-windows-server.sh first.
#
# Usage: tools/package-c-library.sh <build-dir> <output-dir of the script above>
set -euo pipefail
BUILD="$(cd "$1" && pwd)"; OUT="$(cd "$2" && pwd)"
cd "$(dirname "$0")/.."

SERVER=$(find "$OUT" -mindepth 1 -maxdepth 1 -type d -name 'tessera-server-*')
[ -d "$SERVER" ] || { echo "FAIL: $OUT does not have exactly one unpacked server"; exit 1; }
NAME="$(basename "$SERVER" | sed 's/^tessera-server-/tessera-c-/')"
TO="$OUT/$NAME"
mkdir "$TO" "$TO/bin" "$TO/lib" # Fails if it exists

cp -R "$SERVER/licenses" "$TO/licenses"
mkdir -p "$TO/include/tessera" "$TO/examples" "$TO/share/cmake/Tessera"
cp src/tessera/tessera.h src/tessera/error_codes.h "$TO/include/tessera/"
cp -R examples/c-interface examples/shopping-list-web "$TO/examples/"
rm -rf "$TO"/examples/*/__pycache__ # If somebody ran them
cp tools/cmake/TesseraConfig-c-library.cmake "$TO/share/cmake/Tessera/TesseraConfig.cmake"
cp "$BUILD/TesseraConfigVersion.cmake" "$TO/share/cmake/Tessera/"

case "$NAME" in
*-windows-*)
    cp "$SERVER"/*.exe "$TO/bin/"
    cp "$BUILD/src/tessera/c/Release/tessera-c.dll" "$TO/bin/"
    cp "$BUILD/src/tessera/c/Release/tessera-c.lib" "$TO/lib/"
    library="$TO/bin/tessera-c.dll"
    cp docs/c-library.md "$TO/README.txt" # Notepad opens it when somebody double-clicks it
    ;;
*)
    cp "$SERVER/tessera-sync-server" "$SERVER/tessera-token" "$TO/bin/"
    # With the links from the name without a version to the one with it
    cp -P "$BUILD"/src/tessera/c/libtessera-c.* "$TO/lib/"
    library=$(find "$TO/lib" -type f)
    case "$NAME" in *-linux-*) strip --strip-unneeded "$library" ;; esac
    mkdir "$TO/lib/pkgconfig"
    cp "$BUILD/src/tessera/c/tessera-c.pc" "$TO/lib/pkgconfig/"
    tools/check-c-interface.sh "$library"
    cp docs/c-library.md "$TO/README.md"
    ;;
esac
tools/verify/needs-only-the-system.sh "$library"

cd "$OUT"
case "$NAME" in
*-windows-*)
    7z a -tzip -bso0 "$NAME.zip" "$NAME"
    sha256sum "$NAME.zip" | tr -d '*' > "$NAME.zip.sha256"
    ;;
*)
    COPYFILE_DISABLE=1 tar czf "$NAME.tar.gz" "$NAME"
    shasum -a 256 "$NAME.tar.gz" > "$NAME.tar.gz.sha256"
    ;;
esac
cat "$NAME".*.sha256
