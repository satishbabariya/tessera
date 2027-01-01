# Tessera

An embedded, local-first database with built-in sync.

Tessera runs inside your process and stores data in a single file. No server, no
daemon, no connection string. It is a fork of
[realm-core](https://github.com/realm/realm-core), the storage engine behind the
Realm mobile databases, continued as an independent project after MongoDB wound
the originals down. See [FORK.md](FORK.md).

**Status: stable.** Files, synchronization, the C++ API and the C interface stay compatible
in all 1.x versions; [docs/stability.md](docs/stability.md) says exactly what that covers.
Tessera is still young, and few people have used it so far. Keep backups of data that you
cannot regenerate.

## Why you might want it

- **Zero-copy reads.** The file is memory-mapped and queries return lazy views
  over it. There is no deserialisation step and no buffer pool.
- **Crash safety by construction.** Commits write new nodes and swap a single
  root pointer. There is no write-ahead log to replay, because there is nothing
  to replay.
- **Reactive queries.** Results stay live and tell you which rows and fields
  changed, not merely that something did.
- **Convergent sync.** A production-tested operational-transform engine and a
  sync client and a sync server, all installable today, with no cloud account
  and no vendor. The server authenticates and authorizes when given a public
  key, and ships as a library and as `tessera-sync-server`, with a
  download for Windows, Linux and macOS -- see [Self-hosting](#self-hosting).
- **Encryption at rest.** Optional AES-256, applied per page below the engine.

The trade-off worth knowing up front: **one write transaction at a time**, across
all threads and processes. Reads are unaffected and never block. This suits an
application writing its own data; it is not a high-write-concurrency server
database. [ARCHITECTURE.md](ARCHITECTURE.md) explains why.

## Try it

[Getting started](docs/getting-started.md) takes you from nothing to two clients that share
a shopping list, go offline, and agree again. To see that, a download and Python are enough.
Writing a C++ program against it takes about fifteen minutes, most of which is the compiler's
work.

[![Two phones with the same shopping list, both offline and with different changes](docs/shopping-list.png)](docs/getting-started.md)

## Building

Requires CMake 3.25+, a C++20 compiler (GCC 13+ or Clang 18+), OpenSSL and zlib
from your system package manager.

Every pull request builds and runs all three test suites on **macOS (Apple
clang, arm64)** and **Linux x86-64 (gcc-13 and clang-18)**, in Debug and
Release, on **Linux ARM64 (gcc-13)** in Debug, and on **Windows (MSVC)** in both. A
nightly run runs the suites under three sanitizers, in an **Android** emulator and in an
**iOS** simulator, and runs the core and object store tests for the **web (WASM)** in
Chrome.

The caveats worth stating rather than implying: nothing is tested on a phone. The
Android emulator is x86-64, and the arm64-v8a build that phones need is only compiled.
The iOS simulator is arm64, but uses the Mac's kernel and file system. On the web a database is only in memory, so what was not
synced is gone when the page is closed.

```sh
git clone --recursive https://github.com/satishbabariya/tessera
cd tessera
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(getconf _NPROCESSORS_ONLN)"
```

`--recursive` fetches Catch2, which the test suites need. Without it the library
still builds and the tests are skipped with a warning.

Nothing is downloaded at configure time. See [how-to-build.md](how-to-build.md)
for platform specifics and cross-compilation.

## Using it

```cmake
find_package(Tessera 1.0 REQUIRED)
target_link_libraries(myapp PRIVATE Tessera::Storage)
```

```cpp
#include <tessera/engine.hpp>
#include <tessera/history.hpp>

auto db = tessera::DB::create(tessera::make_in_database_history(), "app.tess");

{
    auto wt = db->start_write();
    if (!wt->has_table("Person")) {
        auto table = wt->add_table("Person");
        table->add_column(tessera::type_String, "name");
        table->add_column(tessera::type_Int, "age");
    }
    auto table = wt->get_table("Person");
    table->create_object()
        .set(table->get_column_key("name"), "Ada")
        .set(table->get_column_key("age"), 36);
    wt->commit();
}

auto rt = db->start_read();
auto table = rt->get_table("Person");
auto results = table->where().greater(table->get_column_key("age"), 30).find_all();
```

### From other languages

Tessera also has a C interface, for C programs and for every language that can load a
shared library: Python, Go, Rust, C#, Ruby and others. It covers the database, live
queries, change notifications and sync. Here in Python, with nothing installed but the
library:

```sh
python3 examples/c-interface/tasks.py build/src/tessera/c/libtessera-c.so tasks.tess
```

See [docs/c-interface.md](docs/c-interface.md). There are no ready-made packages for these
languages yet.

## Self-hosting

Sync needs a server, and Tessera's is the one Realm shipped: it lives in
`src/tessera/sync/server/`, is built as a static library, and the whole sync
test suite runs against it, including in-process client-server round trips.

Both of the things that stood in the way are now done.

**The server authenticates and authorizes, provided you give it a public key.**
It reads the credential the client carries on the WebSocket handshake, in the
header `Authorization: Bearer <token>` (or `?access_token=<token>` from a
browser, which cannot set that header), verifies it against the key passed to the `Server` constructor, and answers
HTTP 401 before upgrading the connection if the token is missing, malformed,
unverifiable or expired. At BIND it requires `Privilege::Download` for the path
being asked for; at UPLOAD it requires `Privilege::Upload`. Both re-check
expiry, because the handshake can only answer for the moment it ran and sessions
are multiplexed over a connection that may outlive its token.

**A server given no public key authenticates nobody and authorizes nothing.** It
can verify no signature, so it demands no token and stores none, and the checks
above are skipped in their entirety. That is the documented test mode -- see
`Sync_RunServerWithoutPublicKey` -- and it is not a configuration to run
anything real on.

It is installable. `find_package(Tessera)` exports `Tessera::SyncServer`
alongside `Tessera::Storage`, `Tessera::Sync`, `Tessera::Merge`,
`Tessera::ObjectStore`, `Tessera::QueryParser` and `Tessera::C`, and three
headers come with it:

```cpp
#include <tessera/sync/server/server.hpp>   // Server, its Config, start/stop
#include <tessera/sync/server/clock.hpp>    // Config::token_expiration_clock
#include <tessera/sync/server/crypto_server.hpp>  // PKey, for the constructor
```

Three rather than the eleven the directory holds. The other eight are the history
format and its compaction, the file-access cache, the on-disk directory layout and the
access-control internals -- nothing a caller names, and the things most likely
to change. Publishing a header is a promise about it.

`tools/verify/consumer-smoke-test.sh` builds a program outside the tree that
does exactly this: `find_package`, include, construct a `Server`, link. It runs
on every pull request, so the claim on this line is checked rather than
asserted.

And there is a server you can run, with **nothing to build**. Releases have it attached as
`tessera-server-<version>-<platform>`:

| Platform | File | Since | How to set it up |
|---|---|---|---|
| Windows, x64 | `windows-x64.zip` | 0.13.0 | [docs/windows-server.md](docs/windows-server.md) |
| Linux, x64 and ARM64 | `linux-x64.tar.gz`, `linux-arm64.tar.gz` | 1.2.0 | [docs/linux-server.md](docs/linux-server.md) |
| macOS, Apple silicon | `macos-arm64.tar.gz` | 1.2.0 | [docs/macos-server.md](docs/macos-server.md) |

The downloads called `tessera-c-<version>-<platform>` have the server too, next to
[the C library](docs/c-library.md), for trying both together.

If you build Tessera yourself, `tessera-sync-server` is installed to `bin` alongside the inspector tools, except in a
`TESSERA_BUILD_LIB_ONLY` build:

```console
$ tessera-sync-server --root /srv/tessera --public-key /etc/tessera/pub.pem
Tessera.Sync.Server - database sync server started ([tessera-0.2.0])
... twenty lines of configuration ...
Tessera.Sync.Server - Listening on ::1:7800 (max backlog is 128, non-TLS)
Tessera - Listening on localhost:7800
```

`SIGINT` or `SIGTERM` stops it cleanly -- the signal is taken by a thread
waiting in `sigwait` rather than by a handler, because `Server::stop()` takes
locks. On Windows, Ctrl+C, Ctrl+Break and closing the window do.

It refuses to start without a key unless you say so by name:

```console
$ tessera-sync-server --root /srv/tessera
tessera-sync-server: no --public-key given.

Without one this server cannot verify a signature, so it would accept
every connection, require no token from anyone, and apply no
permissions to any database it serves.

Pass --public-key PATH to authenticate clients, or
--authenticate-nobody if that is genuinely what you want.
```

A keyless server is a real mode and a useful one for tests, but a binary that
entered it silently, on a port, would put back at the command line exactly what
the sections above took out of the server. The smoke test asserts the refusal.

It refuses a second thing for the same reason. A client sends its access token
in the WebSocket handshake, which is how the server
authenticates it at all, so a connection without TLS carries the credential
across the network in the clear:

```console
$ tessera-sync-server --root /srv/tessera --public-key pub.pem --listen 0.0.0.0
tessera-sync-server: refusing to bind 0.0.0.0 without TLS.

Clients send their access token in the WebSocket handshake, so a connection
without TLS puts credentials on the wire in the clear. On loopback that
is a process talking to itself; on 0.0.0.0 it is not.

Pass --tls-cert PATH --tls-key PATH to serve over TLS, or
--allow-cleartext if that is genuinely what you want.
```

`--tls-cert` and `--tls-key` take a PEM certificate chain and its private key,
and are what you want for anything reachable from another machine.

### Issuing a token

The server verifies tokens; `tessera-token` mints them. Generate a key pair,
give the public half to the server and keep the private half wherever you issue
credentials from:

```console
$ tessera-token --generate-keys private.pem public.pem

$ tessera-token --key private.pem --identity alice \
      --access download,upload --expires-in 86400 --verify public.pem
verified: identity=alice path=<any> expires=1788327484
eyJpZGVudGl0eSI6ImFsaWNlIiwiYWNjZXNzIjpbImRvd25sb2FkIiwidXBsb2FkIl0s...
```

If you prefer OpenSSL: `openssl genrsa -out private.pem 2048`, and then
`openssl rsa -in private.pem -pubout -out public.pem`.

`--path /some/db` restricts a token to one database; without it the token is
valid for every path the server serves. `--verify` runs the result back through
the server's own `AccessControl`, so the tool can say the token was *accepted*
rather than merely printed.

To change keys, give the server both public halves for a while. A token is
accepted if any one of the keys verifies it:

```console
$ tessera-sync-server --root /srv/tessera \
      --public-key old-public.pem --public-key new-public.pem
```

Issue tokens with the new private key from then on, and restart without the old
public key once the last token it signed has expired. A token minted without
`--expires-in` never does, so give those clients a new one first: dropping the
old key refuses whatever is left.

If a private key has leaked, do not keep both. Restart at once with the new
public key as the only one, and every token signed with the leaked key stops
working. Never leave the server without a key: a program that embeds it and adds
none authenticates nobody, as `--authenticate-nobody` does. Such a program calls
`Server::add_public_key()` before `start()`.

Signing works on both crypto backends -- OpenSSL and Apple's Security
framework -- so `tessera-token` is built wherever the server is and one of
those backends is in use. A token minted
on one verifies on the other: the two sign SHA-256 over the same bytes, which is
what lets you mint on a Mac and serve from Linux.

See [docs/findings/0b-server-has-no-auth.md](docs/findings/0b-server-has-no-auth.md)
for what was missing and
[docs/findings/0b-keyless-still-demanded-a-token.md](docs/findings/0b-keyless-still-demanded-a-token.md)
for why the keyless case is a branch of its own.

### How large the server's files get

A server keeps the changes made to a database, because a client that has been
away needs the ones it missed. When every client has confirmed that it has a
change, and a later change has replaced it, the server removes it and uses the
space again. So the size of a file follows how much data there is, and not how
often it was changed. A few dozen bytes stay for every client that ever
connected, and a few rare kinds of change still add up, such as changes to the
schema. They are listed in
[docs/findings/12-files-that-stop-growing.md](docs/findings/12-files-that-stop-growing.md#what-still-grows).
It costs no client anything, and `--no-history-compaction` turns it off.

A client that never comes back, such as a lost phone, never confirms anything.
Nothing after its last visit can be removed, and the file grows from then on. To
prevent that, say how long a client can be away:

```console
$ tessera-sync-server --root /srv/tessera --public-key public.pem \
      --history-retention 90
```

A client that has been away for more than 90 days may then have to reset. It gets
the database anew, and does what its `client_resync_mode` says with the changes
it had not uploaded: `Recover`, the default, keeps them. There is no limit unless you set one,
because the choice can cost a client its changes. 90 days is a good start for
applications that people use every month. Clients need version 0.8.0 or later; an
older one stops with an error instead of resetting. A client that stays connected
never expires, and the server waits a few hours longer than you say.

Space inside a file is used again but not given back while the file is open. When
a server opens a file of which more than half is free, it makes the file smaller,
so a restart is what shrinks a file that has become much too large. That needs
room on the disk for a copy of the data. On Windows, it also needs that no other
program has the file open at that moment; otherwise the server logs a warning and
tries again the next time.

Removed changes cannot be brought back, and **a server older than 0.9.0 cannot
open a file that 0.9.0 has opened, nor one older than 1.1.0 a file that 1.1.0
has opened**. Make a backup of the directory before you
upgrade if you may want to go back.

A program that embeds the server sets `history_retention` and
`history_compaction` in `Server::Config`. See
[docs/findings/4-what-the-server-can-forget.md](docs/findings/4-what-the-server-can-forget.md)
for how it works.

### Connecting a client

An application gives the object store a `TokenUser`: a user id, the token, and
optionally a function that fetches a new one. Point the `SyncManager` at the
server and open a synchronized database with that user:

```cpp
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/token_user.hpp>

auto manager = tessera::SyncManager::create(tessera::SyncClientConfig{});
manager->set_server_url("wss://sync.example.com/tessera-sync");

auto user = tessera::TokenUser::create(manager, "alice", token, [](auto done) {
    // Ask your own login service for a new token, then:
    done(fetch_new_token()); // or done(tessera::Status{tessera::ErrorCodes::AuthError, "..."})
});

tessera::Database::Config config;
config.path = "alice.tess";
config.sync_config = std::make_shared<tessera::SyncConfig>(user, "/teams/42");
auto database = tessera::Database::get_shared_database(config);
```

`/teams/42` names the database on the server. Every client that uses the same
[server path](docs/server_path.md) gets the same data.

When the server refuses the token, at the handshake or because it expired
while connected, sync calls the refresher and reconnects with what it returns.
With no refresher, or if the refresher reports `AuthError`, the user is logged
out and each session's error handler gets an `AuthError`.

A client can come to a point where it cannot go on: the server no longer knows
its file, for instance because the server was restored from a backup, or it cannot
apply what it downloads, or the server refuses what it uploads.
`client_resync_mode` decides what happens then:

- `Recover`, the default, downloads the database again and makes the changes again
  that the server does not have.
- `RecoverOrDiscard` does the same, but drops them all if that is impossible.
- `DiscardLocal` always drops them.
- `Manual` reports the error and leaves the file to you.

Some changes cannot be kept, such as one to an object that somebody else has
deleted. The error handler then gets `SyncChangesNotRecovered`, which is not fatal,
with the object, the property and the reason for each in
`unrecovered_changes_info`. `notify_after_client_reset` gets the database as it was
before, so the application can look up the values:

```cpp
config.sync_config->error_handler = [](auto session, tessera::SyncError error) {
    for (auto& lost : error.unrecovered_changes_info)
        tell_the_user(lost.object_name, lost.primary_key, lost.property, lost.reason);
};
```

If `Recover` does not work at all, the error handler gets `AutoClientResetFailed`,
and nothing is dropped. Then, and with `Manual`, a copy of the file is kept when
you carry out `user->pending_file_actions()` with `run_file_action()`, once the
file is closed. With a `file_actions_path` in `TokenUser::create()`, the actions are
still there when the application starts the next time, and it can carry them out
before it opens the file. See
[docs/findings/1-token-user.md](docs/findings/1-token-user.md) and
[docs/findings/7-a-client-that-gets-itself-unstuck.md](docs/findings/7-a-client-that-gets-itself-unstuck.md).

### Backing it up

`cp -R` of the server's `--root` directory, while it is running, gives an
openable database holding committed writes up to some point. Five copies taken a
second apart under continuous write load all opened with no corruption, each
holding a prefix of the writes; see
[docs/findings/0b-copying-a-live-database.md](docs/findings/0b-copying-a-live-database.md).

It is a snapshot, not a fence. Writes in flight when the copy began may or may
not be in it. If you need a definite cut, stop the server first -- `SIGTERM`
stops it cleanly -- and copy then.

So "self-hostable" now means what it says: install the package, run
`tessera-sync-server`, and you have your own sync server, with no cloud account
and no vendor. Link `Tessera::SyncServer` instead if you would rather embed it.

## What you can include

```cpp
#include <tessera/api.hpp>      // schemas, typed objects, live results, notifications
#include <tessera/engine.hpp>   // DB, Transaction, Table, Query, Obj
```

Tier 1 (`api.hpp`) is the high-level API most applications want: declare a schema,
work with typed objects, subscribe to changes. Tier 2 (`engine.hpp`) is direct
access to the storage engine for binding authors and anyone with unusual needs.
Both are supported, and both can be used in the same program. Code that uses
them keeps working in every 1.x version: [docs/stability.md](docs/stability.md) says what
exactly stays compatible, also of files, synchronization and the C interface.

Those two cover the database. The package also exports `Sync`, `SyncServer`,
`Merge` and `QueryParser`, and each has its own entry points -- the sync server
headers used under [Self-hosting](#self-hosting) are not reachable from either
tier, and never were.

The full list of headers you are meant to include is
[`tools/api-entry-points.txt`](tools/api-entry-points.txt): 35 of them, grouped
by target, with the extension points marked as such. It is not documentation
that can drift, because `tools/check-surface-is-reachable.sh` compiles every
entry in it against the installed package on every build and fails if any
installed header is neither listed there nor reached from something that is.

**Anything the package installs but that list does not reach carries no
stability promise.** That used to be phrased as "not reachable from these two
headers", which was wrong in both directions: it disowned the sync, server,
merge and parser APIs this README tells you to use, and it said nothing useful
about the headers that installed without any entry point reaching them at all.

Forty-two of those have since been withdrawn -- the package went from 243
installed headers to 201 -- and the rest turned out to be genuine API that no
document had ever named, which is what writing the list down settled. One more
went with flexible sync, which Tessera's server never spoke, one arrived with
`TokenUser`, and eight went with what was left of App Services. The header of the C
interface came last: 194 install now.

## Documentation

| | |
|---|---|
| [docs/getting-started.md](docs/getting-started.md) | From nothing to an application that synchronizes |
| [examples/](examples/README.md) | Small complete programs, in C++, C and Python |
| [ARCHITECTURE.md](ARCHITECTURE.md) | How the engine works: storage layout, MVCC, sync |
| [FORK.md](FORK.md) | Lineage, licensing, and what changed from Realm |
| [how-to-build.md](how-to-build.md) | Platform-specific build instructions |
| [docs/stability.md](docs/stability.md) | What stays compatible in all 1.x versions, and what can change |
| [docs/c-interface.md](docs/c-interface.md) | Using Tessera from C, Python and other languages |
| [docs/protocol.md](docs/protocol.md) | The sync wire protocol, message by message |
| [docs/algebra_of_changesets.md](docs/algebra_of_changesets.md) | Why concurrent edits converge |
| [CONTRIBUTING.md](CONTRIBUTING.md) | How to contribute |

## Licence

Apache 2.0. See [LICENSE](LICENSE) and [THIRD-PARTY-NOTICES](THIRD-PARTY-NOTICES).

Copyright notices from Realm Inc. are retained throughout, as Apache 2.0 §4(b)
requires. Do not remove them.
