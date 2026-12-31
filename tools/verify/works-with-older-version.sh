#!/usr/bin/env bash
# Checks what docs/stability.md promises, against an older version that is built from its
# tag: this version opens its files, synchronizes with its clients and servers, compiles
# the code that was written for it, and runs the C programs that were built with it.
#
# Everything goes through installed packages and separate programs, as it would for a
# stranger. Two builds of Tessera do not fit into one program anyway.
#
# Usage: tools/verify/works-with-older-version.sh <build-dir> <tag or commit> [work-dir]
#
# With a work-dir, what is built of the older version is kept there for the next time.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -ge 2 ] || { echo "usage: $0 <build-dir> <tag or commit> [work-dir]" >&2; exit 2; }
BUILD="$1"
OLD_REVISION="$2"
JOBS=$(getconf _NPROCESSORS_ONLN)
ROUNDS="${ROUNDS:-12}"

TEMP=$(mktemp -d)
WORK="${3:-$TEMP/work}"
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)
SERVER_PID=""
stop_server() {
    [ -n "$SERVER_PID" ] || return 0
    kill "$SERVER_PID" 2> /dev/null || true
    wait "$SERVER_PID" 2> /dev/null || true
    SERVER_PID=""
}
trap 'stop_server; rm -rf "$TEMP"' EXIT

fail() { echo "FAIL: $*"; exit 1; }
quietly() { # what it does, the command
    local what="$1"; shift
    "$@" > "$TEMP/log" 2>&1 || { tail -40 "$TEMP/log"; fail "$what"; }
}

OLD_COMMIT=$(git rev-parse --verify --quiet "$OLD_REVISION^{commit}") \
    || fail "there is no $OLD_REVISION here (a shallow clone does not have it)"
SOURCE="$WORK/source-$OLD_COMMIT"
OLD="$WORK/old-$OLD_COMMIT"
NEW="$TEMP/new"

if [ ! -f "$OLD/complete" ]; then
    echo "building $OLD_REVISION"
    rm -rf "$SOURCE" "$OLD"
    mkdir -p "$SOURCE"
    git archive "$OLD_COMMIT" | tar -x -C "$SOURCE"
    quietly "$OLD_REVISION does not configure" \
        cmake -S "$SOURCE" -B "$SOURCE/build" -DCMAKE_BUILD_TYPE=Release -DTESSERA_NO_TESTS=ON
    quietly "$OLD_REVISION does not build" cmake --build "$SOURCE/build" -j"$JOBS"
    quietly "$OLD_REVISION does not install" cmake --install "$SOURCE/build" --prefix "$OLD"
    rm -rf "$SOURCE/build"
    touch "$OLD/complete"
fi
quietly "this version does not install" cmake --install "$BUILD" --prefix "$NEW"

# --- Source code -------------------------------------------------------------------------

build_app() { # source file, prefix, build directory
    mkdir -p "$3"
    cat > "$3/CMakeLists.txt" <<CM
cmake_minimum_required(VERSION 3.25)
project(Compatibility CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(Tessera REQUIRED)
add_executable(app "$1")
target_link_libraries(app PRIVATE Tessera::ObjectStore Tessera::Sync)
CM
    cmake -S "$3" -B "$3/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$2" \
        && cmake --build "$3/build"
}
APP="$PWD/test/compatibility/app.cpp"
quietly "test/compatibility/app.cpp does not compile with this version" \
    build_app "$APP" "$NEW" "$TEMP/app-new"
quietly "test/compatibility/app.cpp does not compile with $OLD_REVISION, so it uses something newer" \
    build_app "$APP" "$OLD" "$TEMP/app-old"
if [ -f "$SOURCE/test/compatibility/app.cpp" ]; then
    quietly "the application of $OLD_REVISION does not compile with this version any more" \
        build_app "$SOURCE/test/compatibility/app.cpp" "$NEW" "$TEMP/app-unchanged"
fi
app_old="$TEMP/app-old/build/app"
app_new="$TEMP/app-new/build/app"

without_comments() { grep -v '^#' "$1" | grep -v '^[[:space:]]*$' | sort -u; }
for list in api-entry-points.txt c-interface-symbols.txt; do
    gone=$(comm -23 <(without_comments "$SOURCE/tools/$list") <(without_comments "tools/$list"))
    [ -z "$gone" ] || fail "tools/$list lost: $gone"
done
echo "  source code: ok"

# --- The C interface ---------------------------------------------------------------------

# The values of all constants, and the layout of all structs, are part of every C program
tools/verify/c-interface-constants.py "$OLD/include" > "$TEMP/constants-old"
tools/verify/c-interface-constants.py "$NEW/include" > "$TEMP/constants-new"
changed=$(comm -23 "$TEMP/constants-old" "$TEMP/constants-new")
[ -z "$changed" ] || fail "the C interface had these constants and struct layouts, and they are gone or different:
$changed"

library_directory() { dirname "$(find "$1" -name 'libtessera-c.so' -o -name 'libtessera-c.dylib' | head -1)"; }
quietly "the C example of $OLD_REVISION does not compile with it" \
    cc -std=c99 -I"$OLD/include" "$SOURCE/examples/c-interface/tasks.c" -o "$TEMP/tasks" \
    -L"$(library_directory "$OLD")" -ltessera-c
soname() { # the name that a program asks for at run time
    if command -v otool > /dev/null; then otool -D "$1" | tail -1 | sed 's|.*/||'
    else objdump -p "$1" | awk '$1 == "SONAME" { print $2 }'; fi
}
old_soname=$(soname "$(library_directory "$OLD")/$(basename "$(find "$OLD" -name 'libtessera-c.so' -o -name 'libtessera-c.dylib' | head -1)")")
new_libraries=$(library_directory "$NEW")
if [ ! -e "$new_libraries/$old_soname" ]; then
    # Only 1.0 may have another name than the version before it, because 0.x promised
    # nothing. The program itself must still work.
    case "$(sed -n 's/^VERSION: *//p' "$SOURCE/dependencies.yml")" in
        0.*) ;;
        *) fail "a C program that was built with $OLD_REVISION looks for $old_soname, which this version does not have" ;;
    esac
    mkdir -p "$TEMP/renamed"
    ln -sf "$(find "$new_libraries" -name 'libtessera-c.so' -o -name 'libtessera-c.dylib' | head -1)" "$TEMP/renamed/$old_soname"
    new_libraries="$TEMP/renamed"
fi
output=$(LD_LIBRARY_PATH="$new_libraries" DYLD_LIBRARY_PATH="$new_libraries" \
    "$TEMP/tasks" "$TEMP/tasks.tess" 2>&1) || fail "the C example of $OLD_REVISION, with this library: $output"
case "$output" in
    *"to do: Buy milk"*"to do: Write to Bob"*) ;;
    *) fail "the C example of $OLD_REVISION, with this library, printed: $output" ;;
esac
echo "  C interface: ok"

# --- Files -------------------------------------------------------------------------------

KEY=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
for seed in 1 2 3 4 5; do
    for key in "" "$KEY"; do
        file="$TEMP/file-$seed-${#key}.tess"
        "$app_old" edit "$file" "$seed" ${key:+"$key"}
        "$app_old" dump "$file" ${key:+"$key"} > "$TEMP/written"
        [ -s "$TEMP/written" ] || fail "there is nothing in the file"
        "$app_new" dump "$file" ${key:+"$key"} > "$TEMP/read"
        diff "$TEMP/written" "$TEMP/read" || fail "this version reads something else in a file of $OLD_REVISION"
        "$app_new" edit "$file" "$((seed + 100))" ${key:+"$key"}
        "$app_new" dump "$file" ${key:+"$key"} > /dev/null
    done
done
echo "  files: ok"

# --- Synchronization ---------------------------------------------------------------------

start_server() { # prefix, directory
    "$1/bin/tessera-sync-server" --root "$2" --authenticate-nobody --port 0 > "$TEMP/server.log" 2>&1 &
    SERVER_PID=$!
    PORT=""
    for _ in $(seq 1 100); do
        PORT=$(grep -oE 'Listening on localhost:[0-9]+' "$TEMP/server.log" | head -1 | grep -oE '[0-9]+$' || true)
        [ -z "$PORT" ] || return 0
        sleep 0.1
    done
    cat "$TEMP/server.log"
    fail "the server did not start"
}

# Four clients change the same six objects while they are offline, and then synchronize.
# They must end with the same data. The first two belong to one version and the others to
# the other. Halfway, the server is upgraded, and one of the old clients.
SEED=1000
all_converge() { # programs of the clients
    local programs=("$@") i pass
    for i in 0 1 2 3; do
        SEED=$((SEED + 1))
        "${programs[$i]}" edit "$TEMP/client-$i.tess" "$SEED"
    done
    # The first pass uploads everything, and the second one downloads the rest
    for pass in 1 2; do
        for i in 0 1 2 3; do
            "${programs[$i]}" sync "$TEMP/client-$i.tess" "ws://localhost:$PORT/tessera-sync" token \
                > "$TEMP/client.log" 2>&1 || { tail -n 20 "$TEMP/server.log"; tail -n 20 "$TEMP/client.log"; fail "client $i, round $round, pass $pass"; }
        done
    done
    for i in 0 1 2 3; do
        "${programs[$i]}" dump "$TEMP/client-$i.tess" > "$TEMP/dump-$i"
        diff "$TEMP/dump-0" "$TEMP/dump-$i" || fail "clients 0 and $i differ after round $round"
    done
    [ -s "$TEMP/dump-0" ] || fail "there is nothing left to compare"
}

mkdir "$TEMP/server"
start_server "$OLD" "$TEMP/server"
for round in $(seq 1 "$ROUNDS"); do
    all_converge "$app_old" "$app_old" "$app_new" "$app_new"
done
stop_server
start_server "$NEW" "$TEMP/server"
for round in $(seq "$((ROUNDS + 1))" "$((2 * ROUNDS))"); do
    all_converge "$app_old" "$app_new" "$app_new" "$app_new"
done
stop_server
echo "  synchronization: ok"

echo "PASS: this version works with $OLD_REVISION: its source code, its C programs, its"
echo "      files, and its clients and server in $((2 * ROUNDS)) rounds of conflicting changes"
