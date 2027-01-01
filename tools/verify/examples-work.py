#!/usr/bin/env python3
"""Checks that the examples of docs/getting-started.md do what the guide says.

It builds examples/shopping-list-cpp against an installed package, and uses it alone.
Then it starts examples/shopping-list-web, does what the page tells people to do through
the requests that the page sends, and lets the C++ program join in.

Usage: tools/verify/examples-work.py <build-dir> [config]
"""

import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
EXAMPLES = ROOT / "examples"
WINDOWS = os.name == "nt"


def fail(message):
    sys.exit(f"FAIL: {message}")


def run(*command):
    result = subprocess.run([str(part) for part in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, timeout=600)
    if result.returncode:
        fail(f"{' '.join(map(str, command))} returned {result.returncode}:\n{result.stdout}")
    return result.stdout


def expect(what, actual, expected):
    if actual != expected:
        fail(f"{what}: expected {expected!r}, got {actual!r}")


def install_and_build(build, config, work):
    installed = work / "installed"
    extra = ["--config", config] if config else []
    run("cmake", "--install", build, "--prefix", installed, *extra)

    arguments = [f"-DCMAKE_PREFIX_PATH={installed}"]
    for line in (Path(build) / "CMakeCache.txt").read_text().splitlines():
        # Build it in the same way as the package
        if re.match(r"(CMAKE_TOOLCHAIN_FILE|VCPKG_TARGET_TRIPLET|CMAKE_CXX_COMPILER|CMAKE_BUILD_TYPE):.*=.", line):
            arguments.append("-D" + line)
    app = work / "app"
    run("cmake", "-S", EXAMPLES / "shopping-list-cpp", "-B", app, *arguments)
    run("cmake", "--build", app, *extra)
    return installed, next(path for path in app.rglob("shopping-list*")
                           if path.is_file() and path.name in ("shopping-list", "shopping-list.exe"))


def check_alone(program, file):
    run(program, file, "add", "Milk", "2")
    run(program, file, "add", "Milk")
    run(program, file, "add", "Bread")
    run(program, file, "bought", "Bread")
    run(program, file, "add", "Eggs")
    run(program, file, "remove", "Eggs")
    expect("the list", run(program, file, "list"), "[x] 1 Bread\n[ ] 3 Milk\n")


class Page:
    """What page.html does."""

    def __init__(self, address):
        self.address = address
        self.changes = urllib.request.urlopen(address + "changes", timeout=30)

    def send(self, phone, action, *arguments):
        body = json.dumps({"phone": phone, "action": action, "arguments": arguments}).encode()
        urllib.request.urlopen(self.address, data=body, timeout=10).close()

    def wait_until(self, what, condition):
        deadline = time.monotonic() + 30
        phones = None
        while time.monotonic() < deadline:
            line = self.changes.readline().decode()
            if line.startswith("data: "):
                phones = json.loads(line[6:])
                if None not in phones and condition(*phones):
                    return
        fail(f"{what} did not happen. The phones have {phones}")

    def wait_for_items(self, what, *expected):
        def has(phone, items):
            return [(item["_id"], item["quantity"], item["bought"]) for item in phone["items"]] == items
        self.wait_until(what, lambda *phones: all(map(has, phones, expected)))


def check_together(installed, program, work, examples=EXAMPLES):
    """Without a program, it is only the two phones."""
    options = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP} if WINDOWS else {}
    demo = subprocess.Popen([sys.executable, str(examples / "shopping-list-web" / "demo.py"), "--no-browser",
                             str(installed)], stdout=subprocess.PIPE, text=True, **options)
    try:
        address = re.search(r"http://\S+", demo.stdout.readline())
        if not address:
            fail("the demo did not start")
        page = Page(address.group())
        with urllib.request.urlopen(page.address, timeout=10) as response:
            if b"</html>" not in response.read():
                fail("the demo has no page")
        if program:
            join = next(line.split() for line in demo.stdout if "--server" in line)
            join = [program, work / "carol.tess", *join[2:-1]]

        page.send(0, "add", "Milk", 1)
        page.wait_for_items("Milk on both phones", [("Milk", 1, False)], [("Milk", 1, False)])

        for phone in (0, 1):
            page.send(phone, "offline", True)
        page.wait_until("going offline", lambda ada, bob: ada["offline"] and bob["offline"])
        for phone in (0, 1):
            page.send(phone, "add", "Milk", 1)
        page.send(0, "bought", "Milk", True)
        page.send(1, "add", "Tea", 1)
        page.wait_for_items("changes while offline", [("Milk", 2, True)], [("Milk", 2, False), ("Tea", 1, False)])
        for phone in (0, 1):
            page.send(phone, "offline", False)
        both = [("Milk", 3, True), ("Tea", 1, False)]
        page.wait_for_items("the changes of both phones on both", both, both)

        if program:
            expect("the list of a third client", run(*join, "list"), "[x] 3 Milk\n[ ] 1 Tea\n")
            run(*join, "remove", "Milk")
        else:
            page.send(0, "remove", "Milk")
        page.wait_for_items("Milk gone again", both[1:], both[1:])

    finally:
        # Ctrl+C, or what comes closest to it on Windows. The demo then stops its server.
        demo.send_signal(signal.CTRL_BREAK_EVENT if WINDOWS else signal.SIGINT)
        try:
            code = demo.wait(timeout=30)
        except subprocess.TimeoutExpired:
            demo.kill()
            fail("the demo did not stop")
    expect("the exit code of the demo", code, 0)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work:
        work = Path(work)
        installed, program = install_and_build(sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else None, work)
        check_alone(program, work / "alone.tess")
        check_together(installed, program, work)
    print("PASS: the shopping list works alone, and two phones and a third client that were offline agree again")


if __name__ == "__main__":
    main()
