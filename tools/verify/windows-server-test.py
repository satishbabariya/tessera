#!/usr/bin/env python3
"""Checks the packaged Windows server the way somebody who downloaded it uses it.

It follows docs/windows-server.md, including the commands that start the server with
Windows, which it takes from there, and then tries what is different on Windows: how a
program is told to stop, the encoding of its arguments, and who can use a port. What the
server does for clients is checked by authorization-end-to-end.sh and
survives-a-hard-kill.sh, with TESSERA_SERVER_DIR set.

It installs a scheduled task and writes to C:\\Tessera, so only run it on a machine that
is thrown away afterwards, such as a CI runner.

Usage: python tools/verify/windows-server-test.py <directory that the zip was unpacked to>
"""
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HOME = Path("C:/Tessera")
GUIDE = Path(__file__).parents[2] / "docs" / "windows-server.md"
LISTENING = re.compile(r"Listening on localhost:(\d+)")


def check(what, ok, details=""):
    print(f"  {what:<58} {'ok' if ok else 'FAIL'}", flush=True)
    if not ok:
        sys.exit(f"FAIL: {what}\n{details}")


def run(program, *args):
    return subprocess.run([HOME / program, *args], capture_output=True, text=True,
                          encoding="utf-8", errors="replace", timeout=60)


def powershell(*args):
    return subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", *args],
                          capture_output=True, text=True, errors="replace", timeout=120)


def wait_for(condition, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = condition()
        if result:
            return result
        time.sleep(0.2)
    return None


def read(path):
    return path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""


class Server:
    def __init__(self, log, *args):
        self.log = log
        with open(log, "wb") as out:
            self.process = subprocess.Popen(
                [HOME / "tessera-sync-server.exe", *args], stdout=out, stderr=out,
                creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)

    def port(self):
        wait_for(lambda: LISTENING.search(read(self.log)) or self.process.poll() is not None)
        match = LISTENING.search(read(self.log))
        return match[1] if match else None


def main():
    if HOME.exists():
        sys.exit(f"{HOME} exists already; this only runs on a machine without a server")
    shutil.copytree(sys.argv[1], HOME)
    # No single Windows code page has all the characters in this name
    work = Path(tempfile.mkdtemp()) / "données 数据"
    data = work / "root"
    data.mkdir(parents=True)

    refused = run("tessera-sync-server.exe", "--root", data)
    check("it refuses to start without a key",
          refused.returncode == 2 and "no --public-key given" in refused.stderr, refused.stderr)

    keys = [HOME / "private.pem", HOME / "public.pem"]
    made = run("tessera-token.exe", "--generate-keys", *keys)
    check("it makes a key pair", made.returncode == 0 and all(k.exists() for k in keys), made.stderr)
    before = [k.read_bytes() for k in keys]
    again = run("tessera-token.exe", "--generate-keys", *keys)
    check("it does not overwrite a key pair",
          again.returncode == 1 and before == [k.read_bytes() for k in keys], again.stderr)

    half = run("tessera-token.exe", "--generate-keys", work / "half.pem", work / "missing" / "public.pem")
    check("it does not leave half a key pair", half.returncode == 1 and not (work / "half.pem").exists(),
          half.stderr)

    other_keys = [work / "private.pem", work / "public.pem"]
    made = run("tessera-token.exe", "--generate-keys", *other_keys)
    check("paths can have any character", made.returncode == 0 and other_keys[1].exists(), made.stderr)
    token = run("tessera-token.exe", "--key", other_keys[0], "--identity", "alice", "--verify", other_keys[1])
    check("the keys make a token that is accepted",
          token.returncode == 0 and "verified: identity=alice" in token.stderr, token.stderr)

    server = Server(work / "server.log", "--root", data, "--public-key", other_keys[1], "--port", "0")
    port = server.port()
    check("it starts", port, read(server.log))
    second = Server(work / "second.log", "--root", data, "--public-key", other_keys[1], "--port", port)
    check("a second server cannot take the same port",
          second.port() is None and second.process.wait(30) == 1, read(second.log))
    # Ctrl+C cannot be sent to a single process. Ctrl+Break can, and is handled the same.
    server.process.send_signal(signal.CTRL_BREAK_EVENT)
    try:
        status = server.process.wait(30)
    except subprocess.TimeoutExpired:
        server.process.kill()
        status = "none"
    check("it stops when it is asked to", status == 0 and "Stopped" in read(server.log),
          f"exit status {status}\n{read(server.log)}")

    section = GUIDE.read_text(encoding="utf-8").split("\n## Start it with Windows\n")[1]
    commands = re.search(r"```powershell\n(.*?)```", section, re.S)[1]
    script = work / "install.ps1"
    script.write_text("$ErrorActionPreference = 'Stop'\n" + commands, encoding="utf-8-sig")
    installed = powershell("-File", script)
    log = HOME / "log" / "server.log"
    check("the task from the guide starts it",
          installed.returncode == 0 and wait_for(lambda: LISTENING.search(read(log))),
          installed.stdout + installed.stderr + read(log))
    with socket.create_connection(("localhost", 7800), timeout=10):
        pass

    owner = powershell("-Command",
                       "(Get-CimInstance Win32_Process -Filter \"Name='tessera-sync-server.exe'\" | "
                       "Invoke-CimMethod -MethodName GetOwnerSid).Sid")
    check("the task runs it as Local Service", owner.stdout.strip() == "S-1-5-19", owner.stdout + owner.stderr)
    # Also after the guide's commands have given the server access to the directory
    access = subprocess.run(["icacls", keys[0]], capture_output=True, text=True, timeout=60).stdout
    check("only its owner and administrators can read the private key",
          access.count(":(") == 2 and "OWNER RIGHTS:(F)" in access and "Administrators:(F)" in access, access)

    stopped = powershell("-Command", "Stop-ScheduledTask 'Tessera sync server'")

    def port_is_free():
        try:
            with socket.create_connection(("localhost", 7800), timeout=5):
                return False
        except OSError:
            return True
    check("stopping the task stops the server", stopped.returncode == 0 and wait_for(port_is_free),
          stopped.stderr)
    print("PASS: the packaged server works as its guide says")


if __name__ == "__main__":
    # The names above are not in the code page of a redirected output either
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    main()
