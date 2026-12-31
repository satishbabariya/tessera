#!/usr/bin/env bash
# Prints the path to tessera-sync-server, tessera-token or tessera-load-test in a build
# directory. Debug builds append -dbg to the name, and Visual Studio puts each
# configuration in a directory of its own. If TESSERA_SERVER_DIR is set, the first two are
# taken from there, to check a package rather than the build it was made from.
#
# Usage: tools/verify/server-binary.sh <build-dir> <name>
set -euo pipefail
BUILD="$1"; NAME="$2"

case "$NAME" in
    tessera-load-test) dir="$BUILD/test/benchmark-sync" ;;
    *)                 dir="${TESSERA_SERVER_DIR:-$BUILD/src/tessera/sync/server}" ;;
esac
for candidate in "$dir/$NAME" "$dir/$NAME-dbg" \
                 "$dir/$NAME.exe" "$dir/Release/$NAME.exe" "$dir/Debug/$NAME-dbg.exe"; do
    if [ -x "$candidate" ] && [ -f "$candidate" ]; then
        echo "$candidate"
        exit 0
    fi
done
echo "error: no $NAME in $dir" >&2
exit 1
