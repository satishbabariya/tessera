#!/usr/bin/env bash
# Fails when tessera-c exports anything but the functions of <tessera/tessera.h>,
# or when those differ from tools/c-interface-symbols.txt.
#
# Programs in other languages find these functions by name at run time, where a
# missing one is not a compile error but a crash on somebody's machine. And any
# other symbol, above all from the C++ standard library, can take the place of
# one in the program that loads the library.
#
# Usage: tools/check-c-interface.sh <install-prefix or path to the shared library>
#        tools/check-c-interface.sh --update
set -euo pipefail
export LC_ALL=C
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LIST="$ROOT/tools/c-interface-symbols.txt"

# Every declaration starts with TESSERA_C_API, and has the name before the first
# parenthesis, possibly on the next line.
declared=$(grep -v '^#' "$ROOT/src/tessera/tessera.h" | tr '\n' ' ' \
    | grep -oE 'TESSERA_C_API [^(;]*\(' | grep -oE 'tessera_[a-z0-9_]+\($' | tr -d '(' | sort)

if [ "${1:-}" = "--update" ]; then
    printf '%s\n' "$declared" > "$LIST"
    echo "wrote $(printf '%s\n' "$declared" | wc -l | tr -d ' ') functions to $LIST"
    exit 0
fi

LIBRARY="${1:-}"
if [ -d "$LIBRARY" ]; then
    LIBRARY=$(find "$LIBRARY" \( -name libtessera-c.so -o -name libtessera-c.dylib \) | head -1)
fi
[ -f "$LIBRARY" ] || { echo "usage: $0 <install-prefix or path to the shared library>" >&2; exit 2; }

report() { # title, expected, actual
    local differences
    differences=$(diff <(printf '%s\n' "$2") <(printf '%s\n' "$3") | grep '^[<>]' || true)
    [ -z "$differences" ] && return 0
    echo "FAIL: $1"
    printf '%s\n' "$differences" | sed 's/^</  missing:   /; s/^>/  unexpected:/'
    return 1
}

FAIL=0
report "the header differs from tools/c-interface-symbols.txt" "$(cat "$LIST")" "$declared" || {
    echo
    echo "  Removing or changing a function breaks programs that are already built."
    echo "  If that is intended, or if functions were added, write a CHANGELOG entry"
    echo "  and run: $0 --update"
    FAIL=1
}

if [ "$(uname -s)" = "Darwin" ]; then
    exported=$(nm -gU "$LIBRARY" | awk '{print $NF}' | sed 's/^_//' | sort)
else
    # A small letter is a local symbol, except for u, v and w. On ARM, thread-local
    # variables are in this list as such. "A" is the name of a version.
    exported=$(nm -D --defined-only "$LIBRARY" | awk '$2 ~ /^[B-Zuvw]$/ {print $NF}' | sed 's/@.*//' | sort)
fi
report "the library does not export exactly the functions of its header" "$declared" "$exported" || FAIL=1

[ "$FAIL" -eq 0 ] || exit 1
echo "PASS: tessera-c exports the $(printf '%s\n' "$declared" | wc -l | tr -d ' ') functions of its header, and nothing else"
