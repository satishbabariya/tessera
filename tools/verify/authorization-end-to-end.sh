#!/usr/bin/env bash
# Checks the authorization model through the shipped binaries, over a socket.
#
# The test suite covers all of this in-process, through fixtures. None of it had
# been exercised end to end -- a real server, a real token minted by
# tessera-token, a real client over a real socket -- until this script. That gap
# is the same one that hid every other finding in docs/findings: a thing verified
# in one configuration and never in the one people actually use.
#
# Three properties, each with its complement, because a server that refuses
# everything would satisfy the refusals alone:
#
#   a token scoped to /allowed          works on /allowed
#   the same token                      is refused on /denied
#   a download-only token               is refused when it uploads
#   a token past its expiry             is refused at the handshake
#
# and then the same thing again over TLS, because --tls-cert was verified with an
# openssl s_client handshake, which proves the server speaks TLS and not that a
# sync client can complete a session over it.
#
# Usage: tools/verify/authorization-end-to-end.sh [build-dir]
set -euo pipefail
BUILD="${1:-build.ossl}"
cd "$(dirname "$0")/../.."

SRV=$(tools/verify/server-binary.sh "$BUILD" tessera-sync-server) &&
    TK=$(tools/verify/server-binary.sh "$BUILD" tessera-token) &&
    LT=$(tools/verify/server-binary.sh "$BUILD" tessera-load-test) ||
    { echo "SKIP: not built"; exit 0; }
command -v openssl > /dev/null || { echo "SKIP: openssl not on PATH"; exit 0; }

# The load test must accept the flags this script passes it. When it does not,
# it prints its usage and exits non-zero, and the script that invoked it reports
# the property as broken -- which is a lie about the code under test. A
# build.release left over from before those flags existed produced exactly that:
# "FAIL: the deployed path does not hold", followed by a usage message, for a
# server that was behaving correctly.
#
# So the flags are checked first, against the binary's own usage text, and a
# mismatch says which flag and that the binary is stale rather than blaming a
# property that was never exercised.
require_flags() {
    local help
    help=$("$LT" --help 2>&1 || true)
    local f
    for f in "$@"; do
        case "$help" in
            *"$f"*) ;;
            *)  echo "FAIL: $LT does not accept $f"
                echo "  This script needs it. The binary predates the flag -- rebuild the"
                echo "  build directory rather than trusting what follows; a load test that"
                echo "  rejects its arguments makes every property below look broken."
                exit 1 ;;
        esac
    done
}
require_flags --contend --converge --tls --tls-trust

# Git's bash on Windows rewrites arguments that look like paths, such as /allowed and
# some tokens, to paths below its own directory. Without that, the programs need paths
# that Windows knows. They also end lines with a carriage return.
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'
make_temp_dir() {
    if command -v cygpath > /dev/null; then cygpath -m "$(mktemp -d)"; else mktemp -d; fi
}
mint() { "$TK" --key "$@" | tr -d '\r'; }

WORK=$(make_temp_dir)
SERVER_PID=""
cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2> /dev/null || true
        wait "$SERVER_PID" 2> /dev/null || true
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

mkdir -p "$WORK/srv"
openssl genrsa -out "$WORK/private.pem" 2048 2> /dev/null
openssl rsa -in "$WORK/private.pem" -pubout -out "$WORK/public.pem" 2> /dev/null
# A second key the server is also given, and a third it is not.
for name in next stranger; do
    openssl genrsa -out "$WORK/$name.pem" 2048 2> /dev/null
    openssl rsa -in "$WORK/$name.pem" -pubout -out "$WORK/$name-public.pem" 2> /dev/null
done

SCOPED=$(mint "$WORK/private.pem" --identity scoped --path /allowed --expires-in 3600)
NEXT=$(mint "$WORK/next.pem" --identity next --expires-in 3600)
STRANGER=$(mint "$WORK/stranger.pem" --identity stranger --expires-in 3600)
READONLY=$(mint "$WORK/private.pem" --identity readonly --access download --expires-in 3600)

# Port 0 lets the OS choose, so this cannot collide with anything else on the
# machine. The server prints what it got.
"$SRV" --root "$WORK/srv" --public-key "$WORK/next-public.pem" --public-key "$WORK/public.pem" \
    --port 0 --log-level debug \
    > "$WORK/srv.log" 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 40); do
    PORT=$(grep -oE 'Listening on localhost:[0-9]+' "$WORK/srv.log" 2> /dev/null \
           | head -1 | grep -oE '[0-9]+$' || true)
    [ -n "${PORT:-}" ] && break
    sleep 0.5
done
[ -n "${PORT:-}" ] || { echo "FAIL: the server never reported a port"; cat "$WORK/srv.log"; exit 1; }

# The positive case runs to completion and is judged by its exit status: a
# permitted client finishes quickly and exits 0. Nothing is timed.
permitted() {
    local path="$1" token="$2" dir status=0
    dir=$(make_temp_dir)
    "$LT" --root "$dir" --port "$PORT" --path "$path" --clients 1 --transactions 2 \
          --token "$token" > "$dir/out" 2>&1 || status=$?
    rm -rf "$dir"
    return "$status"
}

# A refused client retries forever, so it cannot be waited on. It is started, the
# log is polled for the rejection, and it is stopped as soon as that appears.
#
# Polling rather than sleeping is deliberate. A fixed sleep that is long enough
# on this laptop is not necessarily long enough on a loaded CI runner, and a gate
# that fails for reasons unrelated to the change is one everybody learns to
# ignore -- which is why SyncTests is already excluded from the merge gate over a
# DNS-dependent test.
refused_with() {
    local path="$1" token="$2" pattern="$3" dir pid found=1
    dir=$(make_temp_dir)
    "$LT" --root "$dir" --port "$PORT" --path "$path" --clients 1 --transactions 2 \
          --token "$token" > /dev/null 2>&1 &
    pid=$!
    for _ in $(seq 1 60); do
        if grep -q "$pattern" "$WORK/srv.log"; then found=0; break; fi
        sleep 0.5
    done
    kill -9 "$pid" 2> /dev/null || true
    wait "$pid" 2> /dev/null || true
    rm -rf "$dir"
    return "$found"
}

failures=0
say() { printf '  %-52s %s\n' "$1" "$2"; }

if permitted /allowed "$SCOPED"; then
    say "scoped token on its own path" "accepted"
else
    say "scoped token on its own path" "FAIL: refused"; failures=1
fi

if permitted /next "$NEXT"; then
    say "token signed with the server's other key" "accepted"
else
    say "token signed with the server's other key" "FAIL: refused"; failures=1
fi

if refused_with /stranger "$STRANGER" "The access token was missing or could not be verified"; then
    say "token signed with a key the server does not have" "refused"
else
    say "token signed with a key the server does not have" "FAIL: not refused"; failures=1
fi

if refused_with /denied "$SCOPED" "Rejected: BIND(path='/denied')"; then
    say "scoped token on another path" "refused"
else
    say "scoped token on another path" "FAIL: accepted"; failures=1
fi

if refused_with /rw "$READONLY" "Rejected: UPLOAD"; then
    say "download-only token uploading" "refused"
else
    say "download-only token uploading" "FAIL: accepted"; failures=1
fi

if [ "$failures" -ne 0 ]; then
    echo "FAIL: the authorization model does not hold through the binaries"
    exit 1
fi

# Expiry. Minted with a one-second life and used after it, so this is the token
# being past its expiry rather than malformed -- the server distinguishes them
# and says which, and the assertion is on that wording.
EXPIRED=$(mint "$WORK/private.pem" --identity shortlived --expires-in 1)
sleep 2
if refused_with /expiry "$EXPIRED" "The access token has expired"; then
    say "a token past its expiry" "refused"
else
    say "a token past its expiry" "FAIL: accepted"; failures=1
fi

# Conflicting writes. Every client writes the same keys with a different value,
# so the merge engine has to reconcile them and the clients have to end up
# holding the same thing. A convergence test where each client owns a disjoint
# range never reaches that case, which is the one the engine exists for.
contend_dir=$(make_temp_dir)
if "$LT" --root "$contend_dir" --port "$PORT" --clients 4 --transactions 20 \
         --token "$SCOPED" --path /allowed --contend --converge > "$contend_dir/out" 2>&1; then
    say "four clients contending on one key range" \
        "$(grep -o 'every client sees [0-9]* rows summing [0-9-]*' "$contend_dir/out" || echo ok)"
else
    say "four clients contending on one key range" "FAIL"
    cat "$contend_dir/out"
    failures=1
fi
rm -rf "$contend_dir"

# So far, only the client has connected. It must have kept its token out of the
# URL, where proxies would log it.
if ! grep -qi 'Authorization: <redacted>' "$WORK/srv.log"; then
    say "the token is in the Authorization header" "FAIL: no such header"; failures=1
elif grep -q 'access_token=' "$WORK/srv.log"; then
    say "the token is in the Authorization header" "FAIL: it is in the URL"; failures=1
else
    say "the token is in the Authorization header" "yes"
fi

# Requests the server logs rather than serves. The first is a handshake whose
# Upgrade header went missing, as behind a misconfigured proxy, which is logged
# at error level. The second is a CONNECT with no Host, which used to fail an
# assertion in the code that printed it and take the server down.
raw_request() {
    ( exec 3<> "/dev/tcp/localhost/$PORT" && printf "$@" >&3 && timeout_read <&3 ) > /dev/null 2>&1 || true
}
timeout_read() { read -r -t 5 _ || true; }
raw_request 'GET /tessera-sync?access_token=%s HTTP/1.1\r\nHost: localhost\r\nSec-WebSocket-Protocol: io.tessera.sync#2\r\n\r\n' "$SCOPED"
raw_request 'CONNECT x HTTP/1.1\r\n\r\n'

if ! grep -q 'The HTTP request with the error is' "$WORK/srv.log" \
    || ! grep -q 'CONNECT x HTTP/1.1' "$WORK/srv.log"; then
    say "requests the server logs" "FAIL: they never reached the log"; failures=1
elif ! kill -0 "$SERVER_PID" 2> /dev/null; then
    say "a CONNECT with no Host header" "FAIL: the server died"; failures=1
else
    say "a CONNECT with no Host header" "survived"
fi

# The server ran at debug level throughout, so if any token it was handed can
# reach the log, it has by now. The redaction marker has to be there too: a log
# with no requests in it would pass the first half for the wrong reason.
leaked=0
for t in "$SCOPED" "$READONLY" "$EXPIRED"; do
    if grep -qF "${t:0:40}" "$WORK/srv.log"; then leaked=1; fi
done
if [ "$leaked" -ne 0 ]; then
    say "access tokens in the server log" "FAIL: found"; failures=1
elif ! grep -q 'access_token=<redacted>' "$WORK/srv.log"; then
    say "access tokens in the server log" "FAIL: no request was logged"; failures=1
else
    say "access tokens in the server log" "redacted"
fi

# TLS. The certificates come from certificate-authority/, which already holds a
# chain issued for localhost -- test_sync.cpp uses the same ones. A self-signed
# CN=Test certificate is refused by the client, correctly, and using one here
# tests the client's certificate validation rather than the server's TLS.
CA_DIR="certificate-authority"
TLS_CERT="$CA_DIR/certs/localhost-chain.crt.pem"
TLS_KEY="$CA_DIR/certs/localhost-server.key.pem"
# The root CA, not the signing CA. The test resources copy root-ca/crt.pem, and
# handing the client the signing CA instead makes it hang retrying a handshake
# it can never complete rather than failing outright.
TLS_TRUST="$CA_DIR/root-ca/crt.pem"

if [ -r "$TLS_CERT" ] && [ -r "$TLS_KEY" ] && [ -r "$TLS_TRUST" ]; then
    kill "$SERVER_PID" 2> /dev/null || true
    wait "$SERVER_PID" 2> /dev/null || true
    mkdir -p "$WORK/tlssrv"
    "$SRV" --root "$WORK/tlssrv" --public-key "$WORK/public.pem" --port 0 \
           --tls-cert "$TLS_CERT" --tls-key "$TLS_KEY" > "$WORK/tls.log" 2>&1 &
    SERVER_PID=$!

    TLS_PORT=""
    for _ in $(seq 1 40); do
        TLS_PORT=$(grep -oE 'Listening on localhost:[0-9]+' "$WORK/tls.log" 2> /dev/null \
                   | head -1 | grep -oE '[0-9]+$' || true)
        [ -n "$TLS_PORT" ] && break
        sleep 0.5
    done
    [ -n "$TLS_PORT" ] || { echo "FAIL: the TLS server never reported a port"; cat "$WORK/tls.log"; exit 1; }

    grep -q '(TLS)' "$WORK/tls.log" || { echo "FAIL: the server did not report TLS"; exit 1; }

    ANY=$(mint "$WORK/private.pem" --identity tls --expires-in 3600)
    # Bounded, because a client that cannot verify the chain does not fail --
    # it retries the handshake forever. Handing it the signing CA instead of the
    # root CA did exactly that, and an unbounded run would spend the job's whole
    # step timeout on it and then report a timeout rather than a bad trust
    # anchor. `timeout` is not on macOS by default, so this is done by hand.
    tlsdir=$(make_temp_dir)
    "$LT" --root "$tlsdir" --port "$TLS_PORT" --clients 2 --transactions 5 \
          --token "$ANY" --tls --tls-trust "$TLS_TRUST" --converge > "$tlsdir/out" 2>&1 &
    tlspid=$!
    tlsdone=1
    for _ in $(seq 1 120); do
        kill -0 "$tlspid" 2> /dev/null || { tlsdone=0; break; }
        sleep 0.5
    done
    if [ "$tlsdone" -ne 0 ]; then
        # Job-control notices ("Killed: 9 ...") would otherwise land in the
        # middle of the failure output, which is the moment it most needs to be
        # readable.
        kill -9 "$tlspid" 2> /dev/null || true
        wait "$tlspid" 2> /dev/null || true
        say "two clients converging over TLS" "FAIL: still running after 60s"
        grep -iE 'tls|certificate' "$tlsdir/out" | head -2 || true
        failures=1
    elif wait "$tlspid"; then
        say "two clients converging over TLS" "$(grep -o 'every client sees [0-9]* rows' "$tlsdir/out" || echo ok)"
    else
        say "two clients converging over TLS" "FAIL"
        cat "$tlsdir/out"
        failures=1
    fi
    rm -rf "$tlsdir"
else
    say "two clients converging over TLS" "skipped: certificate-authority/ not readable"
fi

if [ "$failures" -ne 0 ]; then
    echo "FAIL: the deployed path does not hold"
    exit 1
fi

echo "PASS: path scoping, upload privilege, expiry, conflict convergence, log redaction and TLS sync hold end to end"
