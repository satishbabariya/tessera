#!/usr/bin/env bash
# Runs a test executable in an iOS simulator, and exits with its exit status.
#
# Usage: tools/run-in-simulator.sh <app bundle> [args...]
#   e.g. tools/run-in-simulator.sh build-ios/test/tessera-tests.app
#
# UNITTEST_* variables are passed on. Uses the simulator that is running, or else
# starts the newest iPhone, and leaves it running for the next suite.
#
# The executable is started inside the simulator without being installed. An
# installed app would have to start a user interface within twenty seconds, and
# simctl does not say how it ended.
set -euo pipefail

APP="$1"; shift
EXECUTABLE="$(cd "$APP" && pwd)/$(basename "$APP" .app)"

# The list has a "-- iOS 26.2 --" heading before the devices of each kind
booted() { xcrun simctl list devices booted | sed -n '/^-- iOS /,/^-- [^i]/p' | grep -oE '[0-9A-F]{8}-([0-9A-F]{4}-){3}[0-9A-F]{12}' | head -n 1; }

DEVICE="$(booted || true)"
if [ -z "$DEVICE" ]; then
    # Runtimes are listed from the oldest to the newest
    DEVICE="$(xcrun simctl list devices available iPhone \
        | grep -oE '[0-9A-F]{8}-([0-9A-F]{4}-){3}[0-9A-F]{12}' | tail -n 1)"
    xcrun simctl boot "$DEVICE"
fi
xcrun simctl bootstatus "$DEVICE" -b >&2

# The tests write to Documents in the home directory
SIMULATED_HOME="$(mktemp -d)"
mkdir "$SIMULATED_HOME/Documents" "$SIMULATED_HOME/tmp"
trap 'rm -rf "$SIMULATED_HOME"' EXIT

while IFS='=' read -r name value; do
    export "SIMCTL_CHILD_$name=$value"
done < <(env | grep '^UNITTEST_' || true)
export SIMCTL_CHILD_CFFIXED_USER_HOME="$SIMULATED_HOME"
export SIMCTL_CHILD_HOME="$SIMULATED_HOME"
export SIMCTL_CHILD_TMPDIR="$SIMULATED_HOME/tmp/"

xcrun simctl spawn "$DEVICE" "$EXECUTABLE" "$@"
