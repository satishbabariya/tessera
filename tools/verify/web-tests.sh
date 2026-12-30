#!/usr/bin/env bash
# Runs the tests of a web build in a browser.
#
# Usage: tools/verify/web-tests.sh <web-build-dir> [native-build-dir]
#
# Three things are run:
#
#   the core tests           all but the few that a web build cannot have, which
#                            need a database file or a second thread
#   the object store tests   the same, except those tagged [sync], most of
#                            which run a server in a thread
#   two clients that sync    through a real server, which is the one in the
#                            native build. Left out when no native build is given.
#
# CHROME says which browser to use. See tools/run-in-browser.mjs.
set -euo pipefail
WEB="${1:?Usage: tools/verify/web-tests.sh <web-build-dir> [native-build-dir]}"
NATIVE="${2:-}"
RUN="$(cd "$(dirname "$0")/.." && pwd)/run-in-browser.mjs"

find_one() {
    local found
    for found in "$1" "$1-dbg"; do
        [ -x "$found" ] && { echo "$found"; return; }
    done
    echo "FAIL: $1 is not built" >&2
    return 1
}

WORK=$(mktemp -d)
SERVER_PID=""
cleanup() {
    [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2> /dev/null || true
    rm -rf "$WORK"
}
trap cleanup EXIT

# A suite that runs hardly anything also passes, so the number of tests that ran
# has to be plausible too.
at_least() {
    local what="$1" minimum="$2" actual="$3"
    if [ "${actual:-0}" -lt "$minimum" ]; then
        echo "FAIL: only ${actual:-0} $what ran, expected at least $minimum"
        exit 1
    fi
}

js_of() {
    local found
    for found in "$1.js" "$1-dbg.js"; do
        [ -f "$found" ] && { echo "$found"; return; }
    done
    echo "FAIL: $1.js is not built" >&2
    return 1
}

CORE=$(js_of "$WEB/test/tessera-tests")
OBJECT_STORE=$(js_of "$WEB/test/object-store/tessera-object-store-tests")

echo "== Core tests"
"$RUN" "$CORE" | tee "$WORK/core.log"

at_least "core tests" 1250 "$(sed -nE 's/.*All ([0-9]+) tests passed.*/\1/p' "$WORK/core.log")"

echo "== Object store tests"
"$RUN" "$OBJECT_STORE" --colour-mode none '~[sync]' | tee "$WORK/object-store.log"
at_least "object store tests" 200 "$(sed -nE 's/^test cases:.* ([0-9]+) passed.*/\1/p' "$WORK/object-store.log")"

if [ -z "$NATIVE" ]; then
    echo "SKIP: no native build given, so syncing with a server was not tested"
    exit 0
fi

echo "== Two clients and a server"
SERVER=$(find_one "$NATIVE/src/tessera/sync/server/tessera-sync-server")
TOKEN=$(find_one "$NATIVE/src/tessera/sync/server/tessera-token")
mkdir "$WORK/server"
openssl genrsa -out "$WORK/private.pem" 2048 2> /dev/null
openssl rsa -in "$WORK/private.pem" -pubout -out "$WORK/public.pem" 2> /dev/null
"$SERVER" --root "$WORK/server" --public-key "$WORK/public.pem" --port 0 > "$WORK/server.log" 2>&1 &
SERVER_PID=$!
for _ in $(seq 1 40); do
    PORT=$(grep -oE 'Listening on localhost:[0-9]+' "$WORK/server.log" 2> /dev/null \
           | head -1 | grep -oE '[0-9]+$' || true)
    [ -n "${PORT:-}" ] && break
    sleep 0.5
done
[ -n "${PORT:-}" ] || { echo "FAIL: the server never reported a port"; cat "$WORK/server.log"; exit 1; }

UNITTEST_SYNC_SERVER="ws://localhost:$PORT/tessera-sync" \
UNITTEST_SYNC_TOKEN=$("$TOKEN" --key "$WORK/private.pem" --identity web --expires-in 3600) \
TIMEOUT=300 "$RUN" "$OBJECT_STORE" --colour-mode none '[web]' | tee "$WORK/sync.log" \
    || { echo "== The server's log"; tail -50 "$WORK/server.log"; exit 1; }
