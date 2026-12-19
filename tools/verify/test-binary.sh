#!/usr/bin/env bash
# Prints the path to a test executable, which differs by platform: on macOS the
# targets are built as .app bundles, with Visual Studio they sit in a
# per-configuration directory, and elsewhere they are plain executables.
#
# Usage: tools/verify/test-binary.sh <build-dir> <name>
#   e.g. tools/verify/test-binary.sh build tessera-tests
set -euo pipefail
BUILD="$1"; NAME="$2"

for candidate in \
    "$BUILD/test/$NAME" \
    "$BUILD/test/$NAME.app/Contents/MacOS/$NAME" \
    "$BUILD/test/object-store/$NAME" \
    "$BUILD/test/object-store/$NAME.app/Contents/MacOS/$NAME" \
    "$BUILD/test/Debug/$NAME.exe" \
    "$BUILD/test/Release/$NAME.exe" \
    "$BUILD/test/object-store/Debug/$NAME.exe" \
    "$BUILD/test/object-store/Release/$NAME.exe"; do
    if [ -x "$candidate" ] && [ -f "$candidate" ]; then
        echo "$candidate"
        exit 0
    fi
done

echo "error: no executable named '$NAME' under '$BUILD'" >&2
echo "  looked in test/ and test/object-store/, as a plain binary, an .app bundle and a Visual Studio .exe" >&2
exit 1
