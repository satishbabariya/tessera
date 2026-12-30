#!/usr/bin/env bash
# Runs a test executable on the Android device or emulator that adb is connected
# to, and exits with its exit status.
#
# Usage: tools/run-on-android.sh <executable> [args...]
#   e.g. tools/run-on-android.sh build-android/test/tessera-tests
#
# UNITTEST_* variables are passed on. The resources/ directory beside the
# executable is copied too. The tests write beside the executable.
#
# The tests make named pipes, which SELinux does not let adb's user do. On an
# emulator, run `adb shell su 0 setenforce 0` first.
set -euo pipefail

EXECUTABLE="$1"; shift
NAME="$(basename "$EXECUTABLE")"
REMOTE="/data/local/tmp/$NAME.dir"

adb shell "rm -rf $REMOTE && mkdir -p $REMOTE/tmp"
trap 'adb shell "rm -rf $REMOTE"' EXIT
adb push "$EXECUTABLE" "$REMOTE/$NAME" >&2
if [ -d "$(dirname "$EXECUTABLE")/resources" ]; then
    adb push "$(dirname "$EXECUTABLE")/resources" "$REMOTE/" >&2
fi

SETTINGS="TMPDIR=$REMOTE/tmp"
while IFS= read -r setting; do
    SETTINGS="$SETTINGS $(printf '%q' "$setting")"
done < <(env | grep '^UNITTEST_' || true)

ARGUMENTS=""
[ "$#" -eq 0 ] || ARGUMENTS="$(printf ' %q' "$@")"
# adb shell exits with the status of the command
adb shell "cd $REMOTE && chmod 755 $NAME && env $SETTINGS ./$NAME$ARGUMENTS"
