#!/usr/bin/env bash
# Runs a test executable. If it is not done after a number of minutes, prints what
# every thread of it is doing, stops it, and fails. Without this, a test that waits
# for ever uses up the job's six hours and leaves nothing to look into.
#
# Usage: tools/verify/run-or-explain.sh <minutes> <executable> [args...]
#
# Linux only. Uses gdb if it is there.
set -uo pipefail
MINUTES="$1"; shift

"$@" &
PID=$!
DEADLINE=$((SECONDS + MINUTES * 60))
while kill -0 "$PID" 2>/dev/null; do
    if [ "$SECONDS" -ge "$DEADLINE" ]; then
        echo "error: not done after $MINUTES minutes: $*" >&2
        ps -ef --forest >&2
        # Tests can start processes of their own
        for p in $(pgrep -P "$PID") "$PID"; do
            echo "=== Process $p ===" >&2
            # An unrelated process may not be looked into without sudo
            sudo -n gdb -p "$p" -batch -ex "thread apply all backtrace 40" >&2 2>&1 || true
        done
        pkill -KILL -P "$PID"
        kill -KILL "$PID"
        exit 1
    fi
    sleep 1
done
wait "$PID"
