#!/usr/bin/env bash
# Fails if a program or shared library of a download needs a library that a machine may not
# have, or a newer system than the guides in docs/ say. The scripts that make the downloads
# run this.
#
# Usage: tools/verify/needs-only-the-system.sh <program or library>...
set -euo pipefail

GLIBC=2.28  # also in docs/linux-server.md and docs/c-library.md, and set by the container in the workflow
MACOS=14.0  # also in docs/macos-server.md and docs/c-library.md, and set in the workflow

[ $# -gt 0 ] || { echo "usage: $0 <program or library>..." >&2; exit 2; }
for file in "$@"; do
    name=$(basename "$file")
    [ -f "$file" ] || { echo "FAIL: there is no $file"; exit 1; }
    case "$(uname -s)" in
    Darwin)
        # The first line is the file, and a library then has its own name
        own=$(otool -D "$file" | tail -n +2)
        needs=$(otool -L "$file" | tail -n +2 | awk '{print $1}' | grep -vxF "${own:-none}" || true)
        extra=$(grep -vE '^(/usr/lib/|/System/Library/)' <<< "$needs" || true)
        system=$(vtool -show-build "$file" | awk '$1 == "minos" {print $2}')
        [ "$system" = "$MACOS" ] || { echo "FAIL: $name needs macOS '$system', not $MACOS"; exit 1; }
        # Apple silicon only runs signed programs. The linker does that, without saying who
        # made them, which is why macOS warns about them.
        codesign --verify --strict "$file"
        ;;
    Linux)
        needs=$(readelf -d "$file" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
        extra=$(grep -vE '^(lib(c|m|dl|rt|pthread)\.so\.[0-9]+|ld-linux-.*)$' <<< "$needs" || true)
        newest=$( (readelf --version-info "$file" | grep -oE 'GLIBC_[0-9.]+' | cut -d_ -f2
                   echo "$GLIBC") | sort -V | tail -1)
        [ "$newest" = "$GLIBC" ] || { echo "FAIL: $name needs glibc $newest, not $GLIBC"; exit 1; }
        ;;
    *)
        # On Windows, the names of the libraries that a program needs are in it as plain text
        needs=$(grep -aoiE '[a-z0-9_-]+\.dll' "$file" || true)
        extra=$(grep -iE '^(vcruntime|msvcp|libcrypto|libssl|zlib)' <<< "$needs" || true)
        ;;
    esac
    [ -n "$needs" ] || { echo "FAIL: could not tell which libraries $name needs"; exit 1; }
    [ -z "$extra" ] || { echo "FAIL: $name needs these, which not every machine has:"; echo "$extra"; exit 1; }
done
