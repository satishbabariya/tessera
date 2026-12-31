#!/usr/bin/env bash
# Makes the files in test/resources that test_compatibility.cpp opens with later versions.
# See README.md. Run it once for a version, with a build of exactly that version.
#
# Usage: test/compatibility/make-files.sh <version> <install prefix> <the app, built with it>
set -euo pipefail
cd "$(dirname "$0")/../.."
VERSION="$1"; PREFIX="$2"; APP="$3"
OUT="test/resources/from_$VERSION"
KEY=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
[ ! -e "${OUT}_client.bin" ] || { echo "The files of $VERSION exist, and must stay as they are" >&2; exit 1; }

WORK=$(mktemp -d)
mkdir "$WORK/server"
"$PREFIX/bin/tessera-sync-server" --root "$WORK/server" --authenticate-nobody --port 0 > "$WORK/log" 2>&1 &
SERVER_PID=$!
trap 'kill $SERVER_PID 2> /dev/null || true; wait $SERVER_PID 2> /dev/null || true; rm -rf "$WORK"' EXIT
for _ in $(seq 1 100); do
    PORT=$(grep -oE 'Listening on localhost:[0-9]+' "$WORK/log" | head -1 | grep -oE '[0-9]+$' || true)
    [ -z "$PORT" ] || break
    sleep 0.1
done
[ -n "$PORT" ] || { cat "$WORK/log" >&2; exit 1; }
sync() { "$APP" sync "$WORK/$1.tess" "ws://localhost:$PORT/tessera-sync" token > "$WORK/client.log" 2>&1 || { cat "$WORK/client.log"; exit 1; }; }

edit() { # file, seed, key
    local i
    for i in 1 2 3; do "$APP" edit "$WORK/$1.tess" "$2$i" ${3:+"$3"}; done
}

edit client 1
sync client
edit other 2
sync other
sync client
edit other 3
sync other
# These changes stay in the client's file. The server has others by then.
edit client 4
edit encrypted 5 "$KEY"
edit encrypted 6 "$KEY"
kill "$SERVER_PID"; wait "$SERVER_PID" || true

"$APP" json "$WORK/client.tess" > "${OUT}_client.json"
"$APP" json "$WORK/encrypted.tess" "$KEY" > "${OUT}_encrypted.json"
cp "$WORK/client.tess" "${OUT}_client.bin"
cp "$WORK/encrypted.tess" "${OUT}_encrypted.bin"
cp "$(find "$WORK/server" -name 'compatibility*' -type f ! -name '*.lock' ! -name '*.note')" "${OUT}_server.bin"
ls -l "$OUT"_*
echo "Now add \"$VERSION\" to g_versions in test/test_compatibility.cpp, run the test with a"
echo "build of $VERSION, and put the numbers that it prints into ${OUT}_merged.txt"
