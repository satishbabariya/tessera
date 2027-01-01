#!/usr/bin/env python3
"""Checks the packaged Linux or macOS server the way somebody who downloaded it uses it.

It follows docs/linux-server.md or docs/macos-server.md, and takes the commands that start
the server with the system from there: with systemd or launchd, then with TLS for other
machines, then an upgrade. What the server does for clients is checked by
authorization-end-to-end.sh and survives-a-hard-kill.sh, with TESSERA_SERVER_DIR set.

It installs a system service with sudo, so only run it on a machine that is thrown away
afterwards, such as a CI runner.

Usage: python3 tools/verify/unix-server-test.py <directory that the archive was unpacked to>
"""
import os
import re
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
MAC = sys.platform == "darwin"
GUIDE = REPOSITORY / "docs" / ("macos-server.md" if MAC else "linux-server.md")
SERVICE_FILE = Path("/Library/LaunchDaemons/tessera-sync-server.plist" if MAC
                    else "/etc/systemd/system/tessera-sync-server.service")
SERVICE_USER = "daemon" if MAC else "tessera"
CERTIFICATES = REPOSITORY / "certificate-authority"
LISTENING = re.compile(r"Listening on localhost:(\d+)")


def check(what, ok, details=""):
    print(f"  {what:<58} {'ok' if ok else 'FAIL'}", flush=True)
    if not ok:
        sys.exit(f"FAIL: {what}\n{details}")


def run(*args, cwd=None):
    return subprocess.run(args, capture_output=True, text=True, timeout=120, cwd=cwd)


def wait_for(condition, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = condition()
        if result:
            return result
        time.sleep(0.2)
    return None


def service_log():
    if MAC:
        return run("sudo", "cat", "/usr/local/tessera/log/server.log").stdout
    return run("sudo", "journalctl", "-u", "tessera-sync-server", "--no-pager").stdout


def service_pid():
    found = run("pgrep", "-U", SERVICE_USER, "-f", "tessera-sync-server")
    return found.stdout.strip()


def accepts_connections():
    try:
        with socket.create_connection(("localhost", 7800), timeout=5):
            return True
    except OSError:
        return False


def tls_handshake():
    context = ssl.create_default_context(cafile=str(CERTIFICATES / "root-ca" / "crt.pem"))
    # The test certificates are older than what Python has become strict about
    context.verify_flags &= ~ssl.VERIFY_X509_STRICT
    try:
        with socket.create_connection(("localhost", 7800), timeout=5) as raw:
            with context.wrap_socket(raw, server_hostname="localhost") as connection:
                return connection.version()
    except OSError as error:
        print(f"    {error}", flush=True)
        return None


def main():
    if SERVICE_FILE.exists():
        sys.exit(f"{SERVICE_FILE} exists already; this only runs on a machine without a server")
    work = Path(tempfile.mkdtemp()) / "données 数据"
    home = work / "tessera"
    shutil.copytree(sys.argv[1], home)
    server, token_tool = home / "tessera-sync-server", home / "tessera-token"
    data = work / "root"
    data.mkdir()

    refused = run(server, "--root", data)
    check("it refuses to start without a key",
          refused.returncode == 2 and "no --public-key given" in refused.stderr, refused.stderr)

    keys = [home / "private.pem", home / "public.pem"]
    made = run(token_tool, "--generate-keys", *keys)
    check("it makes a key pair", made.returncode == 0 and all(k.exists() for k in keys), made.stderr)
    check("only its owner can read the private key", keys[0].stat().st_mode & 0o777 == 0o600,
          oct(keys[0].stat().st_mode))
    before = [k.read_bytes() for k in keys]
    again = run(token_tool, "--generate-keys", *keys)
    check("it does not overwrite a key pair",
          again.returncode == 1 and before == [k.read_bytes() for k in keys], again.stderr)
    half = run(token_tool, "--generate-keys", work / "half.pem", work / "missing" / "public.pem")
    check("it does not leave half a key pair", half.returncode == 1 and not (work / "half.pem").exists(),
          half.stderr)
    # A Mac makes keys without OpenSSL, and a server elsewhere reads them with it
    derived = run("openssl", "rsa", "-in", keys[0], "-pubout")
    public = run("openssl", "rsa", "-pubin", "-in", keys[1], "-pubout")
    check("openssl reads the keys, and they belong together",
          derived.returncode == 0 and public.returncode == 0 and derived.stdout == public.stdout
          and "BEGIN PUBLIC KEY" in keys[1].read_text(), derived.stderr + public.stderr)
    size = run("openssl", "rsa", "-in", keys[0], "-noout", "-text")
    check("they have 2048 bits", "2048 bit" in size.stdout, size.stdout + size.stderr)
    token = run(token_tool, "--key", keys[0], "--identity", "alice", "--verify", keys[1])
    check("they make a token that is accepted",
          token.returncode == 0 and "verified: identity=alice" in token.stderr, token.stderr)

    log = work / "server.log"
    with open(log, "wb") as out:
        process = subprocess.Popen([server, "--root", data, "--public-key", keys[1], "--port", "0"],
                                   stdout=out, stderr=out)
    wait_for(lambda: LISTENING.search(log.read_text()) or process.poll() is not None)
    match = LISTENING.search(log.read_text())
    check("it starts", match, log.read_text())
    second = run(server, "--root", data, "--public-key", keys[1], "--port", match[1])
    check("a second server cannot take the same port", second.returncode == 1, second.stderr)
    process.send_signal(signal.SIGINT)
    try:
        status = process.wait(30)
    except subprocess.TimeoutExpired:
        process.kill()
        status = "none"
    check("it stops when it is asked to", status == 0 and "Stopped" in log.read_text(),
          f"exit status {status}\n{log.read_text()}")

    # The rest is the guide's own commands. The certificate is one for localhost.
    guide = GUIDE.read_text(encoding="utf-8")
    section = guide.split(f"\n## Start it with {'macOS' if MAC else 'Linux'}\n")[1].split("\n## ")[0]
    commands = re.findall(r"```sh\n(.*?)```", section, re.S)
    if MAC:
        install, stop, add_certificate = commands
        start = install.strip().splitlines()[-1]
        restart = stop + start
    else:
        install, add_certificate, restart = commands
    tls_options = re.search(r"```(?:text|xml)\n(.*?)```", section, re.S)[1].rstrip("\n")
    upgrade = re.search(r"```sh\n(.*?)```", guide.split("\n## Upgrade it\n")[1], re.S)[1]

    def follow(what, script, condition):
        done = run("bash", "-e", "-c", script, cwd=home)
        ok = done.returncode == 0 and wait_for(condition)
        check(what, ok, "" if ok else done.stdout + done.stderr + service_log())

    follow("the guide's service starts it", install, accepts_connections)
    check("it runs as a restricted user", wait_for(service_pid), run("ps", "aux").stdout)
    databases = "/usr/local/tessera/data" if MAC else "/var/lib/tessera"
    access = run("ls", databases)
    check("other users cannot read the databases", access.returncode != 0, access.stdout)

    shutil.copy(CERTIFICATES / "certs" / "localhost-chain.crt.pem", home / "certificate-chain.pem")
    shutil.copy(CERTIFICATES / "certs" / "localhost-server.key.pem", home / "certificate-key.pem")
    lines = []
    for line in SERVICE_FILE.read_text().splitlines():
        if not MAC and line.startswith("ExecStart="):
            line += " " + tls_options
        lines.append(line)
        if MAC and "public.pem" in line:
            lines.append(tls_options)
    changed = work / "service"
    changed.write_text("\n".join(lines) + "\n")
    add_certificate += f"sudo install -m 644 '{changed}' {SERVICE_FILE}\n"
    follow("the guide's service serves other machines over TLS", add_certificate + restart, tls_handshake)

    old_pid = service_pid()
    follow("the guide's upgrade replaces it", upgrade,
           lambda: service_pid() not in ("", old_pid) and tls_handshake())

    stopped = run("bash", "-e", "-c", stop if MAC else "sudo systemctl stop tessera-sync-server")
    check("stopping the service stops the server",
          stopped.returncode == 0 and wait_for(lambda: not accepts_connections()), stopped.stderr)
    # Being killed looks the same from outside
    check("it had the time to stop properly", len(re.findall(r"Stopped$", service_log(), re.M)) >= 3, service_log())
    print("PASS: the packaged server works as its guide says")


if __name__ == "__main__":
    main()
