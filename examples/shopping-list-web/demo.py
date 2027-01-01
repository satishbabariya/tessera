"""Two phones that share a shopping list, on one web page, with their own sync server.

    python3 demo.py /where/tessera/is

That is where the C library download was unpacked to, or where you installed Tessera to.

Take a phone offline, change the list on both, and go online again. Each phone is a
database file and a sync client of its own. They only meet at the server.

It needs nothing but Python, 3.8 or later. Like tasks.py, from which it takes the basics,
it uses the C interface of Tessera; see docs/c-interface.md.
"""

import json
import queue
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
from ctypes import CFUNCTYPE, POINTER, byref, c_bool, c_char_p, c_int, c_int64, c_uint32, c_void_p
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "c-interface"))
import tasks  # noqa: E402
from tasks import PRIMARY_KEY, PROPERTY_BOOL, PROPERTY_INT, PROPERTY_STRING, Value, to_value  # noqa: E402

CONNECTED = 2  # tessera_connection_state_e
LOG_OFF = 8  # tessera_log_level_e

Notify = CFUNCTYPE(None, c_void_p)
OnConnectionChange = CFUNCTYPE(None, c_void_p, c_int, c_int)

# What this needs besides the functions in tasks.py
tasks.FUNCTIONS.update({
    "set_logger": [c_int, c_void_p, c_void_p, c_void_p],
    "object_add_int": [c_void_p, c_int64, c_int64],
    "object_delete": [c_void_p],
    "object_find": [c_void_p, c_uint32, POINTER(Value), POINTER(c_void_p)],
    "scheduler_new": [Notify, c_void_p, c_void_p, c_void_p, POINTER(c_void_p)],
    "scheduler_run": [c_void_p],
    "config_set_scheduler": [c_void_p, c_void_p],
    "config_set_sync": [c_void_p, c_void_p],
    "sync_client_new": [c_char_p, POINTER(c_void_p)],
    "user_new": [c_void_p, c_char_p, c_char_p, c_void_p, c_void_p, c_void_p, c_char_p, POINTER(c_void_p)],
    "sync_config_new": [c_void_p, c_char_p, POINTER(c_void_p)],
    "database_close": [c_void_p],
    "database_get_sync_session": [c_void_p, POINTER(c_void_p)],
    "sync_session_pause": [c_void_p],
    "sync_session_resume": [c_void_p],
    "sync_session_on_connection_change": [c_void_p, OnConnectionChange, c_void_p, c_void_p, POINTER(c_void_p)],
})


class Phone(threading.Thread):
    """A database belongs to one thread. This is that thread: others give it work with do()."""

    def __init__(self, library, path, server_url, token, on_change):
        super().__init__()
        self.library, self.path, self.server_url, self.token = library, path, server_url, token
        self.on_change = on_change
        self.work = queue.Queue()
        self.offline = False
        self.connected = False
        self.state = None

    def do(self, function, *arguments):
        self.work.put((function, arguments))

    def stop(self):
        self.work.put(None)
        self.join()

    def run(self):
        library = self.library

        # Tessera calls notify() on a thread of its own when something has changed, here or on
        # the server. scheduler_run() then calls our functions on this thread.
        notify = Notify(lambda _: self.do(library.call, "scheduler_run", scheduler))
        scheduler = library.make("scheduler_new", notify, None, None, None)

        client = library.make("sync_client_new", self.server_url.encode())
        user = library.make("user_new", client, b"demo", self.token.encode(), None, None, None, None)
        sync_config = library.make("sync_config_new", user, b"/shopping-list")

        def configure(config):
            library.call("config_set_scheduler", config, scheduler)
            library.call("config_set_sync", config, sync_config)

        # The same as in ../shopping-list-cpp, so that program can join in
        self.database = tasks.Database(library, self.path, {
            "Item": {"_id": (PROPERTY_STRING, PRIMARY_KEY), "quantity": (PROPERTY_INT, 0),
                     "bought": (PROPERTY_BOOL, 0)},
        }, configure)
        self.items = self.database.query("Item", "TRUEPREDICATE SORT(_id ASC)")
        changes = self.items.on_change(lambda added, modified: self.publish())

        self.session = library.make("database_get_sync_session", self.database.handle)
        on_connection = OnConnectionChange(lambda _, old, new: self.do(self.set_connected, new == CONNECTED))
        connection = library.make("sync_session_on_connection_change", self.session, on_connection, None, None)
        self.publish()

        while (work := self.work.get()) is not None:
            function, arguments = work
            try:
                function(*arguments)
            except tasks.TesseraError as error:
                print(error, file=sys.stderr)

        del changes, connection, self.session
        library.call("database_close", self.database.handle)

    def set_connected(self, connected):
        self.connected = connected
        self.publish()

    def set_offline(self, offline):
        self.offline = offline
        self.library.call("sync_session_pause" if offline else "sync_session_resume", self.session)
        self.publish()

    def publish(self):
        names = ("_id", "quantity", "bought")
        items = [{name: self.items.get(index, name) for name in names} for index in range(len(self.items))]
        self.state = {"items": items, "offline": self.offline, "connected": self.connected}
        self.on_change()

    def property(self, name):
        return self.database.properties["Item", name]

    def add(self, name, amount):
        """Add to the quantity. When both phones do this at the same time, both count."""
        value, _data = to_value(name)
        with self.database:
            # This is the item with that name, if there is one
            item = c_void_p()
            self.library.call("object_create_with_primary_key", self.database.handle, self.database.classes["Item"],
                              byref(value), byref(item), None)
            item = tasks.Handle(self.library, item.value)
            self.library.call("object_add_int", item, self.property("quantity"), amount)

    def set_bought(self, name, bought):
        with self.database:
            if item := self.find(name):
                value, _data = to_value(bought)
                self.library.call("object_set_value", item, self.property("bought"), byref(value))

    def remove(self, name):
        with self.database:
            if item := self.find(name):
                self.library.call("object_delete", item)

    def find(self, name):
        value, _data = to_value(name)
        item = c_void_p()
        self.library.call("object_find", self.database.handle, self.database.classes["Item"], byref(value),
                          byref(item))
        return tasks.Handle(self.library, item.value) if item else None


class Changes:
    """Lets the page wait until there is something new to show."""

    def __init__(self):
        self.condition = threading.Condition()
        self.number = 0

    def announce(self):
        with self.condition:
            self.number += 1
            self.condition.notify_all()

    def wait(self, seen):
        with self.condition:
            self.condition.wait_for(lambda: self.number > seen, timeout=15)
            return self.number


def make_handler(phones, changes):
    actions = {"add": Phone.add, "bought": Phone.set_bought, "remove": Phone.remove, "offline": Phone.set_offline}

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/":
                self.reply(200, "text/html; charset=utf-8", (HERE / "page.html").read_bytes())
            elif self.path == "/changes":
                self.send_changes()
            else:
                self.reply(404, "text/plain", b"Not found")

        def do_POST(self):
            """The body is such as {"phone": 0, "action": "add", "arguments": ["Milk", 1]}."""
            request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            phone = phones[request["phone"]]
            phone.do(actions[request["action"]], phone, *request["arguments"])
            self.reply(204, "text/plain", b"")

        def send_changes(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            seen = 0
            try:
                while True:
                    seen = changes.wait(seen)
                    state = json.dumps([phone.state for phone in phones])
                    self.wfile.write(f"data: {state}\n\n".encode())
            except OSError:
                pass  # The page was closed

        def reply(self, status, content_type, body):
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    return Handler


def find(directory, *patterns):
    for pattern in patterns:
        for path in sorted(Path(directory).glob(pattern)):
            return str(path.resolve())
    sys.exit(f"There is no {patterns[0]} in {directory}. Give the directory that the C library download\n"
             "was unpacked to, or the one that Tessera was installed to.")


def start_server(installed, directory):
    """A sync server on a free port, and an access token for it."""
    token_tool = find(installed, "bin/tessera-token", "bin/tessera-token*")
    private_key, public_key = str(directory / "private.pem"), str(directory / "public.pem")
    subprocess.run([token_tool, "--generate-keys", private_key, public_key], check=True, stdout=subprocess.DEVNULL)
    token = subprocess.run([token_tool, "--key", private_key, "--identity", "demo", "--expires-in", "86400"],
                           check=True, stdout=subprocess.PIPE, text=True).stdout.strip()

    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    (directory / "server").mkdir()
    with open(directory / "server.log", "w") as log:
        server = subprocess.Popen([find(installed, "bin/tessera-sync-server", "bin/tessera-sync-server*"),
                                   "--root", str(directory / "server"), "--public-key", public_key,
                                   "--listen", "127.0.0.1", "--port", str(port)], stdout=log, stderr=log)
    for _ in range(100):
        if server.poll() is not None:
            break
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", port)) == 0:
                return server, f"ws://127.0.0.1:{port}/tessera-sync", token
        time.sleep(0.1)
    server.kill()
    sys.exit("The server did not start:\n" + (directory / "server.log").read_text())


def main():
    arguments = sys.argv[1:]
    show_page = "--no-browser" not in arguments
    arguments = [argument for argument in arguments if argument != "--no-browser"]
    if len(arguments) != 1:
        sys.exit(f"usage: {sys.argv[0]} [--no-browser] <where Tessera is>")
    installed = arguments[0]
    library = tasks.Library(find(installed, "lib/libtessera-c.so", "lib/libtessera-c.dylib", "bin/tessera-c*.dll",
                                 "lib*/**/libtessera-c.so"))
    library.call("set_logger", LOG_OFF, None, None, None)

    directory = Path(tempfile.mkdtemp(prefix="tessera-demo-"))
    try:
        server, server_url, token = start_server(installed, directory)
        (directory / "token").write_text(token)

        changes = Changes()
        phones = [Phone(library, str(directory / f"{name}.tess"), server_url, token, changes.announce)
                  for name in ("ada", "bob")]
        for phone in phones:
            phone.start()
        web = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(phones, changes))
        web.daemon_threads = True

        page = f"http://127.0.0.1:{web.server_port}/"
        print(f"Open {page} in a browser. Ctrl+C stops it.\n")
        if (HERE.parent / "shopping-list-cpp").exists():  # Not in the C library download
            print("The program in examples/shopping-list-cpp can join in from another terminal:\n")
            print(f"  shopping-list carol.tess --server {server_url} --token {directory / 'token'} watch")
        sys.stdout.flush()
        if show_page:
            webbrowser.open(page)
        if hasattr(signal, "SIGBREAK"):  # Ctrl+Break, and closing the window on Windows
            signal.signal(signal.SIGBREAK, signal.default_int_handler)
        try:
            web.serve_forever()
        except KeyboardInterrupt:
            print()
        finally:
            for phone in phones:
                phone.stop()
            server.terminate()
            server.wait()
    finally:
        shutil.rmtree(directory, ignore_errors=True)


if __name__ == "__main__":
    main()
