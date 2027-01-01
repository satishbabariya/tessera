#!/usr/bin/env python3
"""Checks the C library download the way somebody who unpacked it uses it.

It follows docs/c-library.md: it runs the page with two phones, loads the library in
Python, connects over TLS, and builds the C example with CMake and with pkg-config. With
--no-compiler it leaves out the last part, for a machine that has none.

Usage: python3 tools/verify/c-library-test.py [--no-compiler] <directory that the archive was unpacked to>
"""
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
CERTIFICATES = REPOSITORY / "certificate-authority"
WINDOWS = os.name == "nt"
MAC = sys.platform == "darwin"
CONNECTED = 2  # tessera_connection_state_e
TASKS = ["to do: Buy milk", "to do: Write to Bob"]

sys.dont_write_bytecode = True


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


examples_work = load("examples_work", REPOSITORY / "tools" / "verify" / "examples-work.py")
run = examples_work.run
fail = examples_work.fail


def passed(what):
    print(f"  {what:<58} ok", flush=True)


def check_tasks(how, output):
    examples_work.expect(f"the C example ({how})",
                         [line for line in output.splitlines() if line.startswith("to do")], TASKS)
    passed(f"the to-do list works ({how})")


def check_functions(library):
    names = (REPOSITORY / "tools" / "c-interface-symbols.txt").read_text().split()
    missing = [name for name in names if not hasattr(library.library, name)]
    if missing or not names:
        fail(f"the library does not have {missing or 'a list of functions'}")
    passed(f"it has all {len(names)} functions")


def check_tls(home, library, demo, work):
    """The library has its own TLS code on Linux and Windows, which nothing else here uses."""
    log = work / "tls.log"
    (work / "tls-root").mkdir()
    private, public = work / "private.pem", work / "public.pem"
    token_tool = demo.find(home, "bin/tessera-token", "bin/tessera-token*")
    run(token_tool, "--generate-keys", private, public)
    token = subprocess.run([token_tool, "--key", str(private), "--identity", "test"], check=True,
                           stdout=subprocess.PIPE, text=True).stdout.strip()
    with open(log, "w") as out:
        server = subprocess.Popen([demo.find(home, "bin/tessera-sync-server", "bin/tessera-sync-server*"),
                                   "--root", str(work / "tls-root"), "--public-key", str(public), "--port", "0",
                                   "--tls-cert", str(CERTIFICATES / "certs" / "localhost-chain.crt.pem"),
                                   "--tls-key", str(CERTIFICATES / "certs" / "localhost-server.key.pem")],
                                  stdout=out, stderr=out)

    def connects(name, trusted):
        client = library.make("sync_client_new", f"wss://localhost:{port[1]}/tessera-sync".encode())
        user = library.make("user_new", client, b"test", token.encode(), None, None, None, None)
        sync_config = library.make("sync_config_new", user, b"/tls")
        if trusted:
            library.call("sync_config_set_trusted_certificates", sync_config, str(trusted).encode())
        database = demo.tasks.Database(
            library, str(work / name), {"Item": {"_id": (demo.PROPERTY_STRING, demo.PRIMARY_KEY)}},
            lambda config: library.call("config_set_sync", config, sync_config))
        session = library.make("database_get_sync_session", database.handle)
        state = demo.c_int()
        for _ in range(100 if trusted else 20):
            library.call("sync_session_get_connection_state", session, demo.byref(state))
            if state.value == CONNECTED:
                break
            time.sleep(0.1)
        library.call("database_close", database.handle)
        return state.value == CONNECTED

    try:
        port = None
        for _ in range(100):
            port = re.search(r"Listening on localhost:(\d+)", log.read_text())
            if port or server.poll() is not None:
                break
            time.sleep(0.1)
        if not port:
            fail("the server did not start with TLS:\n" + log.read_text())
        if not connects("trusted.tess", CERTIFICATES / "root-ca" / "crt.pem"):
            fail("there is no connection over TLS:\n" + log.read_text())
        if connects("untrusted.tess", None):
            fail("it trusts a certificate that it does not know")
    finally:
        server.terminate()
        server.wait()
    passed("it connects over TLS, and only if it trusts the server")


def check_compiler(home, work):
    source = work / "source"
    source.mkdir()
    shutil.copy(home / "examples" / "c-interface" / "tasks.c", source)
    (source / "CMakeLists.txt").write_text("""\
cmake_minimum_required(VERSION 3.25)
project(tasks C)
find_package(Tessera 1.0 REQUIRED)
add_executable(tasks tasks.c)
target_link_libraries(tasks PRIVATE Tessera::C)
""")
    run("cmake", "-S", source, "-B", work / "build", f"-DCMAKE_PREFIX_PATH={home}", "-DCMAKE_BUILD_TYPE=Release")
    run("cmake", "--build", work / "build", "--config", "Release")
    if WINDOWS:
        program = work / "build" / "Release" / "tasks.exe"
        shutil.copy(home / "bin" / "tessera-c.dll", program.parent)
    else:
        program = work / "build" / "tasks"
    check_tasks("C, built with CMake", run(program, work / "cmake.tess"))

    if WINDOWS:
        return  # The package has nothing for pkg-config there
    if shutil.which("pkg-config"):
        os.environ["PKG_CONFIG_PATH"] = str(home / "lib" / "pkgconfig")
        flags = run("pkg-config", "--cflags", "--libs", "tessera-c").split()
        program = work / "tasks"
        run("cc", source / "tasks.c", "-o", program, *flags, f"-Wl,-rpath,{home / 'lib'}")
        check_tasks("C, built with pkg-config", run(program, work / "pkg-config.tess"))
    elif not MAC:
        fail("this needs pkg-config")


def main():
    arguments = [argument for argument in sys.argv[1:] if argument != "--no-compiler"]
    if len(arguments) != 1:
        sys.exit(__doc__)
    work = Path(tempfile.mkdtemp())
    try:
        # Nothing may depend on where the package was made
        home = work / "tessera"
        shutil.copytree(arguments[0], home, symlinks=True)

        if MAC:  # As a browser leaves it, and then what the guide says to do
            run("xattr", "-wr", "com.apple.quarantine", "0081;00000000;Safari;", home)
            run("xattr", "-dr", "com.apple.quarantine", home)
            if "com.apple.quarantine" in run("xattr", "-lr", home):
                fail("macOS still does not trust the files")

        examples_work.check_together(home, None, work, home / "examples")
        passed("two phones that were offline agree again")

        demo = load("demo", home / "examples" / "shopping-list-web" / "demo.py")
        demo.tasks.FUNCTIONS.update({
            "sync_config_set_trusted_certificates": [demo.c_void_p, demo.c_char_p],
            "sync_session_get_connection_state": [demo.c_void_p, demo.POINTER(demo.c_int)],
        })
        path = demo.find(home, "lib/libtessera-c.so", "lib/libtessera-c.dylib", "bin/tessera-c.dll")
        check_tasks("Python", run(sys.executable, home / "examples" / "c-interface" / "tasks.py", path,
                                  work / "python.tess"))
        library = demo.tasks.Library(path)
        check_functions(library)
        library.call("set_logger", demo.LOG_OFF, None, None, None)
        check_tls(home, library, demo, work)
        if "--no-compiler" not in sys.argv:
            check_compiler(home, work)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("PASS: the C library download works as its guide says")


if __name__ == "__main__":
    main()
