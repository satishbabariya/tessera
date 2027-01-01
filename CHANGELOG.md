# Changelog

## Unreleased

## 1.3.0 (2027-01-01)

### What 1.3.0 changes for you

**Nothing has to change if you have 1.1.0 or 1.2.0.** Only the downloads, the examples and
the guides are different. The library and the server do what they did in 1.2.0.

**From 1.0.0 or earlier,** read what 1.1.0 changes first: upgrading a server is one-way, so
it needs a backup.

**If you are new here,** start with [docs/getting-started.md](docs/getting-started.md).

### What 1.3.0 still does not promise

- Nothing runs on a real phone. Android runs the tests nightly in an emulator, iOS in a
  simulator, and the web in Chrome. macOS, Linux and Windows run them for every change.
- The files in the Windows and macOS downloads are not signed, so both systems can warn
  about them or refuse to open them at first. The guides say what to do.
- There are no packages for C++, so C++ programs need a Tessera that you build yourself, and
  none in the package managers of other languages.
- A client whose data differs from the server's without being stuck is not repaired,
  because nothing tells it that it differs. Random tests of conflicting changes find no
  more ways to get there, which does not show that there are none.
- A reset client can in rare cases make a change twice, if it was away for longer than the
  server keeps its history.
- A server's file still grows in a few rare cases, such as changes to the schema. And if a
  client never comes back, everything after its last visit is kept, unless you set
  `--history-retention`, which the README explains.

### Enhancements

* **The C library is ready to download,** so using Tessera from another language needs no
  compiler. The release page has `tessera-c-<version>-<platform>` for Linux (x64 and ARM64),
  Macs with Apple silicon, and Windows (x64). It has the library and its header, the
  examples in C and Python, the web page with two phones, and a sync server for them. See
  [docs/c-library.md](docs/c-library.md). The macOS and Windows files are not signed by a
  developer that the system knows; the guide says what to do.
* The web example works with Python 3.8 and 3.9 too. Macs come with 3.9.

### Internal

* Every night, the next version is checked against 1.2.0 too.
* A test of the size of a server's file no longer fails on a busy machine, where compaction
  can once be far behind.

## 1.2.0 (2027-01-01)

### What 1.2.0 changes for you

**Nothing has to change if you have 1.1.0.** Files, clients, servers and the C interface work
together in any order, and C++ code compiles as it is.

**From 1.0.0 or earlier,** read what 1.1.0 changes first: upgrading a server is one-way, so
it needs a backup.

**If you are new here,** start with [docs/getting-started.md](docs/getting-started.md).

### What 1.2.0 still does not promise

- Nothing runs on a real phone. Android runs the tests nightly in an emulator, iOS in a
  simulator, and the web in Chrome. macOS, Linux and Windows run them for every change.
- The programs in the Windows and macOS downloads are not signed, so both systems can warn
  about them or refuse to open them at first. The guides say what to do.
- There are no packages to install for C++ or other languages. You build the library yourself.
- A client whose data differs from the server's without being stuck is not repaired,
  because nothing tells it that it differs. Random tests of conflicting changes find no
  more ways to get there, which does not show that there are none.
- A reset client can in rare cases make a change twice, if it was away for longer than the
  server keeps its history.
- A server's file still grows in a few rare cases, such as changes to the schema. And if a
  client never comes back, everything after its last visit is kept, unless you set
  `--history-retention`, which the README explains.

### Enhancements

* **There is a guide for getting started,** [docs/getting-started.md](docs/getting-started.md),
  with two new examples: a shopping list for the command line in C++, and a web page with two
  phones that share the list, go offline, and agree again. The second is in Python.
* **There is a ready-to-run server for Linux and macOS too**, next to the one for Windows on
  the release page: for Linux on x64 and ARM64, and for Macs with Apple silicon. Each has
  the server, `tessera-token` and a guide, and needs nothing else to be installed. See
  [docs/linux-server.md](docs/linux-server.md) and [docs/macos-server.md](docs/macos-server.md).
  The macOS programs are not signed by a developer that Apple knows, so macOS warns about
  them; the guide says what to do.
* `tessera-token --generate-keys` works in builds that use Apple's crypto as well.

### Fixed

* Opening a database through `<tessera/api.hpp>` without setting `config.scheduler` stopped
  the program on Linux and Windows. It now works, and change notifications come when the
  program calls `refresh()`. The examples in the README did not mention that.
* The guide in the Windows server download gave clients an address that the server answers
  with "Page not found". It ends with `/tessera-sync`, such as
  `ws://localhost:7800/tessera-sync`.

### Internal

* A test of progress reports no longer fails on a busy machine, where one report can stand
  for more than one step.
* Every night, the next version is checked against 1.1.0 too.

## 1.1.0 (2026-12-31)

### What 1.1.0 changes for you

**Upgrading a sync server is one-way. Make a backup first.** A server older than 1.1.0
cannot open a file that 1.1.0 has opened. So stop the server and copy its whole directory
before you start the new version. That copy is the only way back, and it does not have what
clients upload after the upgrade. The same goes for programs that embed the server.

**Nothing else needs to change if you have 1.0.0.** Clients of 1.0.0 and 0.13.0 work with the new server, and
new clients with an old one, so clients can be upgraded at any time or not at all. The files
of clients and of databases without synchronization stay as they are. C++ code compiles as
it is, and programs that use the C interface run without being built again.

**From an older version,** read what the versions in between change first. Coming from 0.13.0,
replace `Object::obj()`, and build programs that use the C interface again on Linux and macOS.
Clients of 0.12.0 and earlier cannot synchronize with this server until they are upgraded.

**The server's files stop growing with every change.** Files made by earlier versions are
cleaned up too, the next time that clients synchronize. The space is used again. A file
of more than 1 MiB gets smaller when a server opens it, more than half of it is free, and no
other program has it open.

### What 1.1.0 still does not promise

- Nothing runs on a real phone. Android runs the tests nightly in an emulator, iOS in a
  simulator, and the web in Chrome. macOS, Linux and Windows run them for every change.
- The programs in the Windows download are not signed, so Windows can warn about them.
- A client whose data differs from the server's without being stuck is not repaired,
  because nothing tells it that it differs. Random tests of conflicting changes find no
  more ways to get there, which does not show that there are none.
- A reset client can in rare cases make a change twice, if it was away for longer than the
  server keeps its history.
- A server's file still grows in a few rare cases, such as changes to the schema. And if a
  client never comes back, everything after its last visit is kept, unless you set
  `--history-retention`. A client that is away for longer than that may have to reset, which
  can cost it changes that it had not uploaded. The README says how to choose.

### Enhancements

* **The sync server's files stop growing with every change.** A record of a few dozen bytes
  stayed for every change that was uploaded, and for every deleted object, every dictionary
  key and every member of a set that was ever used. The server now removes these when every
  client has confirmed them, also from files made by earlier versions. How it works, and the
  little that still grows, is in
  [docs/findings/12-files-that-stop-growing.md](docs/findings/12-files-that-stop-growing.md).
* The server adds up increments of counters inside embedded objects too, instead of keeping
  each one.

### Fixed

* If more than about 250,000 objects of a synchronized database changed again and again, the
  server's file grew with every change, as if history compaction was off. (Since 0.9.0)
* The server compacts one file at a time. A file that had to wait for another one was only
  looked at again after its next change, so on a server with many files some could stay
  large for a long time. Now each one gets its turn. (Since 0.9.0)
* When a new client uploaded changes before it had downloaded anything, the server's file
  needed room for one more entry for every change ever made to the database, until that
  client had caught up.

### Internal

* Every night, the next version is checked against 1.0.0 too: its files, clients, servers,
  C programs and C++ code. Before, that was only checked against 0.13.0.

## 1.0.0 (2026-12-31)

### What 1.0.0 means for you

**What you build on 1.0 keeps working in all 1.x versions:** your files, your clients and
servers together, your C++ code, and programs that use the C interface.
[docs/stability.md](docs/stability.md) says exactly what is covered, what can still change,
and the two exceptions.

**Upgrading from 0.13.0 is easy.** 1.0 opens its files and works with its clients and
servers, so you can upgrade in any order. C++ code compiles as it is, unless it uses
`Object::obj()`. Programs that use the C interface have to be built again once on
Linux and macOS, because the library has another name there now, such as
`libtessera-c.so.1`.

**From an older version,** read what 0.13.0 changes first. Its sync protocol does not work
with that of 0.12.0.

### What 1.0.0 still does not promise

- Nothing runs on a real phone. Android runs the tests nightly in an emulator, iOS in a
  simulator, and the web in Chrome. macOS, Linux and Windows run them for every change.
- The programs in the Windows download are not signed, so Windows can warn about them.
- A client whose data differs from the server's without being stuck is not repaired,
  because nothing tells it that it differs. Random tests of conflicting changes find no
  more ways to get there, which does not show that there are none.
- A reset client can in rare cases make a change twice, if it was away for longer than the
  server keeps its history.
- A server file still grows by a few dozen bytes for every change that is uploaded.

### Breaking changes

* `Object::obj()`, which was deprecated, is gone. Use `Object::get_obj()`.

### Enhancements

* `find_package(Tessera 1.0)` works. The CMake package had no version, so asking for one
  always failed.
* **[docs/stability.md](docs/stability.md) says what stays compatible:** files,
  synchronization, C++ code and programs that use the C interface. It also says what can
  still change.

### Fixed

* Optimized builds let C++ code write a `Timestamp` whose nanoseconds have another sign than
  its seconds, or are a second or more. A synchronized client could then never upload again.
  Writing one to a synchronized database throws `InvalidArgument` now, and the transaction
  can only be rolled back. Debug builds stop in the constructor, as before.
* Automatic client recovery could change, move or erase the wrong element of a list, or fail,
  when others had changed the list too and it was shorter on the server than on the client.
  The same could happen when one side had erased an object that the list links to.

### Internal

* Tests open files that 0.13.0 made, and synchronize them. Every night, this version and
  0.13.0 work with each other's clients, servers and files, and with C and C++ programs that
  were written for 0.13.0.

## 0.13.0 (2026-12-31)

### What 0.13.0 changes for you

**Upgrade clients and servers together.** The sync protocol is version 2, and there is
no version that both 0.12.0 and this release speak. The server refuses other clients
with "400 Bad Request" at the handshake. Changes that were not uploaded yet stay in the
client's file, and are uploaded after the upgrade.

**Your C++ code needs changes.** Most of it is one replacement: `Realm` is `Database`
now, and `realm` is `database`. The rest is under "Breaking changes".

**If you built an earlier version with optimization and a recent Visual Studio, build
this one.** A bug in the compiler made those builds merge conflicting changes wrongly.
Reset clients whose data already differs.

**New: a C interface for other languages, and a server for Windows that you can
download and run.** The download is attached to the release on GitHub an hour or two
after it is published.

The database file format and the server's history format are as they were. So you can go
back to 0.12.0, with clients and servers together again.

### What 0.13.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and clang-18),
  Linux ARM64 (gcc-13) and Windows (MSVC, x64) on every pull request. Android runs the
  tests nightly in an emulator, iOS in a simulator, and the web in Chrome. Nothing runs
  on a real phone.
- The programs in the Windows download are not signed, so Windows can warn about them.
- **A client whose data differs from the server's without being stuck is not
  repaired,** because nothing tells it that it differs. If you know of one, delete
  its local file and let it download again. **Changes that it had not uploaded are
  lost then,** so save them first if you need them.
- If your application ends between a reset and the call of the error handler, the
  list of changes that could not be kept is lost. The log says that there were some,
  but not always which.
- After a reset for another reason, such as a client that was away for longer than
  the server keeps its history, a change can in rare cases be made twice.
- Random tests of conflicting changes find no more differences. That does not show
  that there are none left.
- A server file still grows by a few dozen bytes for every change that is
  uploaded. A client that never returns keeps the history from its last visit on,
  unless you set a retention period.
- The C++ API and the C interface are not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 2 is the only version, and there is still no promise about how long
  it will be accepted.

### Breaking changes

This release removes what the API and the sync protocol had only for MongoDB's App
Services, which Tessera never had.

* The protocol lost the fields that were always empty, and has one message for errors
  instead of two. A message with something left over at its end is refused. See
  [docs/protocol.md](docs/protocol.md).
* The access token is in the header `Authorization: Bearer <token>` of the handshake.
  It was in the URL, which proxies log. It still is in a browser, which cannot set the
  header, and if you set `Authorization` in `custom_http_headers` yourself. A proxy in
  front of the server must pass the header on. If you have your own
  `SyncSocketProvider`, send `WebSocketEndpoint::access_token` as this header, or
  connect to `path_with_access_token()`; `path` does not contain the token any more.
* `SyncError` lost `simple_message` (use `status.reason()`), `logURL` and
  `compensating_writes_info`. The error codes `SyncCompensatingWrite`,
  `SyncServerPermissionsChanged`, `SyncUserMismatch` and `SyncWriteNotAllowed` are gone,
  and so are 25 values of `sync::ProtocolError`. No Tessera server caused them.
  `ProtocolError::illegal_realm_path` is `illegal_server_path`.
* The server URL starts with `ws://` or `wss://`. `realm://` and `realms://`, which
  meant the same, are errors, and `ClientConfig::enable_default_port_hack` is gone.
  `ProtocolEnvelope` has only `ws` (the default) and `wss`.
* `SyncError::server_requests_action` is `action`: the client decides it, not the server.
  `sync::ProtocolErrorInfo::Action` lost `ApplicationBug`, `DeleteRealm` and
  `ClientResetNoRecovery`, which nothing could cause, and `sync::ClientReset` lost its
  `action`.
* `AuditConfig`, `AuditInterface` and `RealmConfig::audit_config` are gone. Setting
  `audit_config` ended the process, because the only implementation was for App Services.
  The constructors of `Object` no longer take the parent that only this used.
* **The class `tessera::Realm` is `tessera::Database`.** Every name in the API that had
  `Realm` or `realm` in it has `Database` or `database` now: `SharedDatabase`,
  `DatabaseConfig`, `Database::get_shared_database()`, `make_in_database_history()`,
  `ErrorCodes::ClosedDatabase`, `LogCategory::database`. Replacing `Realm` with `Database`
  and `realm` with `database` in your code is all there is to do, except for the header:
  `object-store/shared_db.hpp` is `object-store/database.hpp`. The default directory for the
  copies that a client reset makes is `recovered-databases`, and `tessera-apply-to-state`
  takes `--database` (`-d`).
* The constants in `tessera/error_codes.h` start with `TESSERA_`: `RLM_ERR_RUNTIME` is
  `TESSERA_ERR_RUNTIME`, and `realm_errno_e` is `tessera_errno_e`. The names for
  WebSocket errors have underscores between the words, and
  `realm_sync_socket_callback_result_e`, which nothing used, is gone. Except for the two
  below, the values are as they were.
* `SchemaValidationMode::SyncPBS` is `SchemaValidationMode::Sync`.
* `SyncManager::set_sync_route(url, verified)` is `set_server_url(url)`, and
  `sync_route()` is `server_url()`. There is no `verified` any more: the client
  behaves as it did with `true`. `SyncSession::full_realm_url()` is `server_url()`,
  and `realm_url_verified()` is gone.
* `SyncConfig::partition_value` is `server_path`, a plain string, and the
  constructor that took a BSON value is gone. Pass the path of the database on the
  server, such as `"/teams/42"`. The server no longer ignores quotation marks in a
  path. The error for a bad path is `BadServerPath` (`TESSERA_ERR_BAD_SERVER_PATH`); it
  was `BadSyncPartitionValue`.
* `SyncUser::CompletionHandler` takes a `Status`. `AuthError` means that the user
  cannot be authenticated any more. Every other error is temporary.
  `request_refresh_location()`, `track_realm()` and `legacy_identities()` are gone
  from `SyncUser`. `TokenUser` is used as before.
* Gone: `app::AppError`, `app::GenericNetworkTransport` and its request and response
  types, `RealmJWT`, `SyncFileManager`, the `tessera/util/bson/` headers, and the
  error codes that only App Services could cause. `TESSERA_ERR_AUTH_ERROR` and
  `TESSERA_ERR_MALFORMED_JSON` have new values.
* `sync::Session::Config::realm_identifier` is `server_path`, and `server_verified`
  is gone. `get_appservices_connection_id()` is `get_connection_id()`, and
  `WebSocketInterface::get_appservices_request_id()` is gone.
* `authorization_header_name`, which did nothing, is gone from `SyncConfig`,
  `sync::Session::Config` and `sync::Server::Config`.
* Gone from `sync::Server`: `Config::id`, `start(address, port)`,
  `stop_sync_and_wait_for_backup_completion()` and `get_workunit_timers()`. Set
  `Config::listen_address` and `listen_port`, and call `start()`. The server program
  no longer has `--id`.

### Enhancements

* **A server for Windows that you can download and run.** Each release has
  `tessera-server-<version>-windows-x64.zip` attached, with `tessera-sync-server.exe`,
  `tessera-token.exe` and a guide. Nothing else has to be installed. See
  [docs/windows-server.md](docs/windows-server.md).
* `tessera-token --generate-keys PRIVATE.pem PUBLIC.pem` makes the key pair that the
  server and `tessera-token` need, so that you do not need the `openssl` program. Builds
  that use Apple's crypto do not have it.
* **Tessera has a C interface, so other languages can use it.** The shared library
  `tessera-c` (`Tessera::C` in CMake, `tessera-c` in pkg-config) has the database, live
  queries, change notifications and sync, in 166 functions with one header,
  `tessera/tessera.h`. [docs/c-interface.md](docs/c-interface.md) is the guide, and
  `examples/c-interface/` has the same program in C and in Python. It is not Realm's C
  API, which was removed, and can still change until 1.0.
* The TLS, proxy and custom header options of `SyncConfig` are not deprecated any
  more. A self-hosted server can need them.

### Fixed

* **Optimized builds with a recent Visual Studio merged wrongly.** After conflicting
  changes, clients ended with different data. The cause is a bug in Microsoft's compiler,
  seen with MSVC 14.52. With MSVC 14.51 or later, Tessera now builds with the switch
  `/d2SSAOptimizer-`, which avoids it. If you built an earlier version like this, build
  this one, and reset clients that already differ. The bug can hit your own code too
  ([details](docs/findings/11-a-compiler-that-skipped-a-change.md)).
* On Windows, a second server cannot listen on a port that another one is using. Both
  seemed to work, and clients reached either of them. `Server::Config::reuse_address` has
  no effect there any more.
* A server that cannot listen on the first of several addresses, such as the IPv6 one of
  "localhost", tries the next one. If the port is in use, it says so and stops. In both
  cases, it tried the first address again for ever.
* A client whose server answers with 301 or 308 (moved permanently) reports a fatal
  `SyncConnectFailed` that says so. It told nobody. As after other refusals, it still
  tries again, with a growing delay.
* `SyncManager::reconnect()` can no longer dead-lock with pausing or stopping a session on
  another thread.
* `Results::clear()` and `TableView::clear()` work for a query on a list that has an object
  more than once. They threw `KeyNotFound`.
* Opening a synchronized database before the server URL is set throws an error. It ended the process.
* A client no longer takes an unknown error of the connection for a violation of the
  protocol. It does what the server says about trying again.
* `DB::create_in_memory()` works with more than 32 versions in use at once. It ended the
  process. The limit is 1024 now, and beyond it a commit throws `LimitExceeded`.
* On the web (WASM), where CI had only compiled Tessera
  ([details](docs/findings/9-a-web-build-that-had-never-run.md)):
  * Opening a database works. It always failed, with "No support for process-shared
    mutexes".
  * An application that uses the object store links.
  * A commit no longer aborts the page when a notification is registered.
  * Losing the connection no longer logs out a user that has no refresher. A page is not
    told whether the server refused the token, so such a user keeps trying. If you have
    your own `SyncUser` that cannot get a new token, return `false` from the new
    `can_refresh_access_token()`.
  * Closing the last `SyncManager` no longer freezes the page. If you have your own
    `SyncSocketProvider` for the web, implement the new `run_posted_handlers()`.
  * Opening a database file for writing with `DB::create()`, and asynchronous writes, are
    errors (`NotSupported`). The first lost data and the second aborted the page.
* With OpenSSL 3.4 or later, writing to a TLS connection that the other side closed reports
  `broken_pipe` or `connection_reset` again, not an unknown error.
* Two threads that notify a database at the same moment no longer end an Android app.
* A server embedded in an iOS app can check access tokens. Loading its key ended the
  process.
* On Apple platforms, a key from `PKey::load_private()` can verify signatures too. `verify()`
  threw.

### Internal

* The core and object store tests run on the web every night, in Chrome, and two clients
  in a page sync through a real server.

* The three test suites run every night in an Android emulator (x86-64) and in an iOS
  simulator. Both platforms were only compiled
  ([details](docs/findings/10-what-the-phones-had-to-say.md)).

* The three test suites run on Windows on every pull request, not only at night.

## 0.12.0 (2026-12-30)

### What 0.12.0 changes for you

**A client that can no longer upload or download resets itself and keeps the changes
that it had not uploaded.** You do not have to do anything, and you no longer have to
delete its file. This also frees clients that got stuck with an earlier version,
once they are upgraded. If the changes cannot be made again at all, the client stops
with `AutoClientResetFailed` and keeps the file.

**Your error handler can get a new error, `SyncChangesNotRecovered`.** Some changes
cannot be kept, such as one to an object that somebody else has deleted. The error
lists them, so that your application can tell its user or make them again.

**If your application handles client resets itself, set
`SyncConfig::client_resync_mode` to `Manual`.** This was the default. The default is
now `Recover`.

**Upgrade the server first.** An older server can take changes that it has refused
for changes that it has. A client that resets itself then believes it, and those
changes are lost without an error.

You can go back to 0.11.0: the sync protocol, the database file format and the
server's history format are as they were.

### What 0.12.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested: for iOS and WASM only the database
  without sync, and Android for arm64-v8a only.
- **A client whose data differs from the server's without being stuck is not
  repaired,** because nothing tells it that it differs. If you know of one, delete
  its local file and let it download again. **Changes that it had not uploaded are
  lost then,** so save them first if you need them.
- If your application ends between a reset and the call of the error handler, the
  list of changes that could not be kept is lost. The log says that there were some,
  but not always which.
- After a reset for another reason, such as a client that was away for longer than
  the server keeps its history, a change can in rare cases be made twice.
- Random tests of conflicting changes find no more differences. That does not show
  that there are none left.
- A server file still grows by a few dozen bytes for every change that is
  uploaded. A client that never returns keeps the history from its last visit on,
  unless you set a retention period.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Breaking changes

* `SyncConfig::client_resync_mode` is `Recover` by default. It was `Manual`. Set it
  to `Manual` if your application handles client resets itself.
* A changeset that cannot be applied, by the client or by the server, is a fatal
  error that asks for a client reset (`is_client_reset_requested()` is true).
  Before, the client reported it and stopped synchronizing.

### Added

* **A client that cannot go on synchronizing resets itself and keeps its changes.**
  If it cannot apply what it downloads, or if the server refuses what it uploads,
  it downloads the data again and then makes the changes again that the server does
  not have. Before, the only way out was to delete the file, and those changes with
  it. See `docs/findings/7-a-client-that-gets-itself-unstuck.md`.
* If a client reset cannot keep a change, the error handler gets
  `SyncChangesNotRecovered`, with the object, the property and the reason in
  `SyncError::unrecovered_changes_info`. Before, such changes were only in the log.
* `ClientResyncMode::RecoverOrDiscard` discards the changes in the same reset if
  they cannot be recovered.

### Fixed

* **After the server had refused an upload, it could ignore what the same client
  uploaded next**, and tell nobody. It took the refused changes for changes that it
  has. This lasted until the server had something else to do for that file.
* Recovering changes to nested lists and dictionaries, embedded objects and sets of
  links in a client reset could lose some of them.
* A client reset did not notice that a value differed only in its type, such as 1
  and 1.0 in a `Mixed`.
* If something was written just before a client reset started, the database that
  `notify_after_client_reset` got did not have it, or the reset failed.
* `wait_for_download_completion()` could report success after a download that could
  not be applied, and a client could abort at that moment.

## 0.11.0 (2026-12-27)

### What 0.11.0 changes for you

**Clients that change the same data at the same time end up with the same data,**
also in lists and dictionaries in `Mixed` properties, lists and dictionaries of
embedded objects, and sets of `Mixed`. In every earlier version they could differ
for good, or one could become unable to upload or download.

**Upgrade clients and servers together if you use any of these.** Old and new
versions still work with each other, but merge conflicts in these by different
rules. With a new server and old clients, conflicts in lists and dictionaries in
`Mixed` can leave different data, or stop an old client from downloading, somewhat
more often than before.

**Upgrading does not always free a client that is already stuck.** If a client
still cannot upload or download after the upgrade, delete its local file and let
it download again. **Changes that it had not uploaded are lost then,** so save them
first if you need them. The same is true for a client whose data already differs:
it is not repaired.

You can go back to 0.10.0: the sync protocol, the database file format and the
server's history format are as they were.

### What 0.11.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- Random tests of conflicting changes find no more differences. That does not show
  that there are none left.
- A server file still grows by a few dozen bytes for every change that is
  uploaded. A client that never returns keeps the history from its last visit on,
  unless you set a retention period.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Fixed

* **Clients that changed the same data at the same time could end up with
  different data for good, or become unable to upload.** This affected lists and
  dictionaries in `Mixed` properties, lists and dictionaries of embedded objects,
  and links to deleted objects. In a set, one client could have 1 where another had
  1.0, and strings that two clients erased could stay. Every earlier version does
  this. Data that already differs is not repaired. See
  `docs/findings/6-clients-that-ended-with-different-data.md`.
* Replacing a list or dictionary that is inside another one in a `Mixed` property
  kept the backlinks of the links in it. This and the next two do not need sync.
* Clearing a list of `Mixed` could lose space in the file.
* In rare cases, a list or dictionary inside another one could not be opened, or
  another element was found in its place.
* Setting an element to a link to a deleted object that it already had could fail
  with `Target object not found`.

### Internal

* A random test of conflicting changes with several clients runs without a network.
* The object-store test `Get database using Async Open` could abort on a busy
  machine, because it did not wait for the thread of the sync client.

## 0.10.0 (2026-12-26)

### What 0.10.0 changes for you

**Upgrade clients and servers if you move elements of lists in `Mixed`
properties.** Moving or swapping a list or dictionary that is inside such a list
damaged the file, in every earlier version, with and without sync.

**Upgrade if your program or server can be killed while it uses a file.** On Linux,
the next one to open the file could then wait for ever, in rare cases.

**Upgrade the server if clients you do not control can connect to it.** An upload
could stop it.

**Your server's files stop growing with every change to a list, set or
dictionary.** 0.9.0 did this for values that are replaced, and for collections
only when they were cleared. You do not have to do anything. Space that becomes
free in a file that has already grown is used again, and given back when the
server opens the file the next time, such as after a restart, if more than half of
it is free.

You can go back to 0.9.0: the sync protocol, the database file format and the
server's history format are as they were. 0.10.0 works with 0.7, 0.8 and 0.9
clients and servers.

### What 0.10.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- **Clients that change the same data at the same time can end up with different
  data for good, or one can become unable to upload,** if the data is one of
  these: lists and dictionaries in `Mixed` properties, lists or dictionaries of
  embedded objects, and sets of links whose objects are deleted. In a set, one
  client can also have 1 where another has 1.0. This is not new.
  Other properties and collections are not affected as far as the tests show. See
  `docs/findings/5-lists-that-keep-changing.md`.
- A server file still grows by a few dozen bytes for every change that is
  uploaded. A client that never returns keeps the history from its last visit on,
  unless you set a retention period.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Changed

* **Lists, sets and dictionaries that keep changing no longer make the sync
  server's files grow without limit.** The server now also removes list elements
  that were erased, movements of elements, and replaced elements, dictionary
  values and set members, once every client has them. Before, it did so only when
  the whole collection was cleared or replaced. This includes collections inside
  other collections and embedded objects. A small record stays for every
  dictionary key and every member of a set that was ever used.
* **A server embedded in a program on Windows also makes its files smaller when it
  opens them**, as it does elsewhere since 0.9.0. `DB::compact()` is now safe there
  if the process or the system crashes, on NTFS, and keeps the file's permissions.

### Fixed

* **Moving or swapping a list or dictionary inside a list in a `Mixed` property
  damaged the file.** The moved collection was destroyed, but still referred to.
  Every earlier version does this, with and without sync. A file where that
  happened can stay damaged after the upgrade.
* **Opening a file could wait for ever after another process that used it had been
  killed**, on Linux. It happened if that process was opening, closing or
  compacting the file at that moment, and others still had it open, or the system
  had not released its locks yet. That can take a moment if a monitoring tool is
  looking at the process. Every earlier version does this.
* **Opening a file could use wrong versions of its data if a process had been killed
  during `DB::compact()`**, in the same rare case that its locks were not released
  yet. That could crash the program or damage the file. Every earlier version does
  this.
* **A client could stop the server** with an upload that treats a list as a
  dictionary while another client changes the list. The server now refuses the
  upload.
* A debug build, or one with `TESSERA_ENABLE_ASSERTIONS`, could not open a file any
  more if the process had ended just as `DB::compact()` finished, or while a file
  made by `DB::write_copy()` was opened for the first time. Other release builds
  were not affected.

### Internal

* A sanitizer run in the nightly that does not end now says what its threads wait
  for.
* The comparison of databases in tests also compares what is inside collections in
  `Mixed` values, and embedded objects in dictionaries.

## 0.9.0 (2026-12-25)

### What 0.9.0 changes for you

**Make a backup of the server's files before you upgrade the server.** 0.9.0
upgrades each file when it opens it, and an older server cannot open that file
afterwards. Clients' files are not affected.

**Your server's files grow much less.** The server now removes changes that later
ones have replaced, once every client has them. You do not have to turn anything
on, and nothing is removed that a client still needs.

**Decide what to do about clients that never come back.** A lost phone or a
reinstalled application keeps the history from its last visit on from getting
smaller. By default the server waits for ever, as before. If you set
`--history-retention`, a client that has been away for longer has to reset, and
may lose changes it had not uploaded. 90 days is a reasonable start. Update
clients to 0.8.0 or later first, because older ones cannot get through a reset.

**Upgrade clients too if you keep lists, sets or dictionaries in `Mixed`
properties.** Every earlier version can crash or damage the file when it adds or
deletes objects in such a class. This is not only about sync: it affects local
files as well.

The sync protocol and the database file format are as they were, so 0.9.0 works
with 0.7 and 0.8 clients and servers.

### What 0.9.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- A server file still grows by a few dozen bytes for every change that is
  uploaded, and by more if it is changed in ways that nothing replaces. A
  list that is added to and removed from for ever, and never cleared, is the
  main case. So is a client that never returns, unless you set a retention
  period.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Added

* **The sync server's files grow much less.** The server removes changes that
  later ones have replaced, once every client has confirmed that it has them,
  and uses the space again. A small record stays for every change that was
  uploaded. This is on by default, no client can tell, and no client has to do
  anything. `tessera-sync-server --no-history-compaction` or
  `Server::Config::history_compaction` turns it off.
* **The sync server gives unused space back.** When it opens a file of at least 1
  MiB of which more than half is free, it makes the file smaller, except on
  Windows. The option above does not change this.
* **You can limit how long the server waits for a client that is away.** One that
  never comes back keeps the history from its last visit on from being made
  smaller. With `tessera-sync-server --history-retention DAYS`, or
  `Server::Config::history_retention`, a client that has been away for longer
  has to reset when it returns. There is no limit unless you set one. The README
  has the advice.

### Changed

* `DB::compact()` gives the new file the permissions of the old one. Before, it got
  the default ones, so a file that only its owner could read became readable by
  others.
* **A server older than this one cannot open a file that this one has opened.**
  Make a backup before you upgrade if you may want to go back. Clients are not
  affected, and the sync protocol is the same.

### Fixed

* **A list, set or dictionary in a `Mixed` property could crash the program or
  damage the file.** Once one object had a collection in such a property, adding
  or deleting objects stored after it in the same block of up to 256 wrote past
  the end of an array. Release builds crashed, or carried on with damaged memory;
  debug builds stopped at an assertion. Every version before this one is
  affected.

### Internal

* The server's history schema is version 21. Files are upgraded when the server
  opens them.

## 0.8.0 (2026-12-25)

### What 0.8.0 changes for you

**Update your clients before 0.9.0.** When a server no longer knows a client's
file, the client has to reset, and until now it stopped with an error instead.
0.9.0 is planned to let a server forget old history, which will make resets an
ordinary event. Clients older than 0.8.0 will not get through one.

**You can change the server's key without cutting anyone off.** Give it the old
and the new public key together, and drop the old one when its last token has
expired. The README has the steps, and what to do if a key leaks.

**A manual client reset survives a restart**, if you give `TokenUser` a file to
keep pending actions in.

**One small API removal.** `sync::DownloadBatchState`,
`SyncClientHookData::batch_state` and `sync::DownloadableProgress` are gone. They
described flexible sync, which Tessera does not have.

The sync protocol, the file format and the history format are as they were, so
0.8.0 works with 0.7 clients and servers in any order of upgrade. If you run a
server older than 0.7.2, upgrade it now: 0.7.2 fixed three security holes.

### What 0.8.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- A server file still grows with every change and never shrinks. Limiting that
  is what 0.9.0 is for.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Added

* **The sync server can verify tokens with more than one public key**, so keys
  can be changed without cutting off every client that holds a token from the
  old one. `tessera-sync-server` takes `--public-key` more than once, and
  `Server` and `AccessControl` have `add_public_key()`. A token is accepted if
  any one of the keys verifies it.
* **`TokenUser` can keep pending file actions across restarts.** Give
  `TokenUser::create()` a `file_actions_path`, and what a client reset asked for
  is still in `pending_file_actions()` the next time the application runs. Without
  it they are forgotten when the process ends, as before.

### Fixed

* **Automatic client reset now works with Tessera's server.** When the server did
  not recognise a client's file, for instance after being restored from a backup,
  the session stopped with an error whatever `client_resync_mode` was, and
  `Manual` mode left no file action. The client waited for an instruction that
  only MongoDB's server sent. It now recovers, discards or reports, as the mode
  says.

### Removed

* **What was left of flexible and query-based sync in the client.**
  `sync::DownloadBatchState` and `SyncClientHookData::batch_state` are gone,
  because a download from Tessera's server is never one of a batch.
  `sync::DownloadableProgress`, which could also hold a fraction, is now a
  `uint64_t` number of bytes. `docs/permissions.md` and `docs/server_path.md`
  described query-based sync; they now describe what the server does.

## 0.7.2 (2026-12-25)

### What 0.7.2 changes for you

**This is a security release. Upgrade any sync server that others can reach.**
Every version from 0.1.0 has these holes:

- Anyone who could reach the port could overflow a heap buffer in the server,
  without a token.
- A client allowed to upload to one database could crash the server, and in
  Release builds corrupt its memory, with a malformed changeset.
- A client whose token was not limited to one path could stop the server with
  the path it asked for.

**Your server's logs may hold access tokens.** Since 0.3.0 the server could
write one to its log at the default level. Treat the tokens in older logs as
exposed until they expire.

**Upgrade clients too, when you can.** They parse HTTP responses and apply
changesets with the same code, so a hostile server could do the same to them.
The server is the urgent part.

The sync protocol, the file format and the history format are as they were, so
0.7.2 works with 0.7.1 clients and servers in any order of upgrade.

### What 0.7.2 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- The nightly run now fuzzes what a client can send the server. That finds
  mistakes; it does not show there are none left.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Fixed

* **An HTTP request from anyone could overflow a heap buffer in the sync
  server.** A request with `Transfer-Encoding: chunked` named the size of each
  chunk, and the server read that many bytes into an 8 KiB buffer without
  checking. This happened before the access token was looked at, in the default
  configuration, over TLS or not. A chunk line with no size on it aborted the
  server. Sync clients parse responses with the same code, so a hostile server
  or proxy could do the same to them. **Every version from 0.1.0 is affected:
  upgrade any server that others can reach.** Inherited from realm-core. See
  `docs/findings/3-a-length-the-peer-chose.md`.
* **A malformed upload could stop the sync server, or corrupt its memory.** A
  client allowed to upload to one database could send a changeset that the
  server's checks missed, such as one setting an element past the end of a list,
  and take down the server and every database on it. In Release builds, a
  changeset that treated a list as one of another type was applied to it anyway.
  Such changesets are now refused, and only the client that sent them is
  affected. Sync clients apply downloaded changesets with the same code.
  **Every version from 0.1.0 is affected.** Inherited from realm-core. See
  `docs/findings/3-a-changeset-the-server-believed.md`.
* **A client could stop the sync server with the path of a database.** A path
  that the file system refuses, such as a very long one, ended the server, as did
  opening a damaged database. So did writing the path of an open database in
  another way: `/db`, `db` and `"db"` are one file, and the server opened it once
  for each. It now knows them for the same database, also when it checks which
  path a token is for, and a database it cannot open is refused with an error to
  that client alone. **Every version from 0.1.0 is affected.** A token
  limited to one path did not let its holder do this. Inherited from realm-core.
  See `docs/findings/3-one-file-by-several-names.md`.
* **The sync server no longer allocates memory on a peer's word.** A few bytes
  could claim a multi-gigabyte upload or WebSocket frame, and the server
  allocated it at once. Without a token, HTTP headers could be sent without end;
  they may now total 64 KiB.
* A malicious server could make a sync client read past the end of a compressed
  message.
* **The sync server no longer writes access tokens to its log.** A handshake
  that arrived without its `Upgrade` or `Connection` header, as when a proxy
  strips them, was logged whole at `error` level, so the token in its URL
  reached the log at the default level. At `debug` every handshake did, and the
  client did the same at `trace`. So did a program that accepts connections with
  `websocket::Socket` itself, at `error`. Credentials now print as `<redacted>`,
  and control characters are escaped, so a request cannot disguise itself. If you
  keep server logs from an earlier version, treat the tokens in them as exposed
  until they expire. See `docs/findings/3-tokens-in-the-log.md`. (since v0.3.0)
* **One request could abort a sync server logging at `debug` or below.** An
  HTTP `CONNECT` with no `Host` header, from anyone who could reach the port,
  failed an assertion in the code that printed it. (since v0.3.0)

## 0.7.1 (2026-12-22)

### What 0.7.1 changes for you

**Nothing in the library.** No source file under `src/` or `test/` changed
since 0.7.0, so the API, the sync protocol, the file format and the history
format are as they were, and 0.7.1 and 0.7.0 clients and servers talk to each
other. This is a patch release because what changed is the documentation and
the build coverage around the library.

**The build instructions describe this build.** `how-to-build.md` was still
upstream's: old packages, old toolchains and option names that no longer exist.
It now gives the steps CI uses on Linux, macOS, Windows, iOS, Android and WASM,
and the install layout you actually get. The README and ARCHITECTURE.md stop
saying the sync server is not installed and the nightly run tests nothing.

**Android now compiles with sync and encryption.** The nightly run builds
OpenSSL for arm64-v8a and every Tessera library against it, where before it
built storage only. `how-to-build.md` gives the same steps.

### What 0.7.1 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested; Android is compiled for arm64-v8a
  only.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors.
- 201 headers install and all of them are reachable from the 36 declared entry
  points, which is a statement about reachability, not about stability.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Added

* **Android builds with sync and encryption in CI.** The nightly
  `compile android` job cross-compiles OpenSSL 3.5.10 for arm64-v8a from a
  pinned, digest-checked release and builds every library against it. Until
  now the Android job turned sync and encryption off, because the NDK ships no
  OpenSSL, so neither was known to compile for Android. `how-to-build.md`
  gives the same steps, including the `CMAKE_FIND_ROOT_PATH` the NDK's
  toolchain file needs before `find_package` will see an OpenSSL outside the
  sysroot. Still compiled, not tested.

### Fixed

* The documentation says what is true now. The README said the sync server was
  not in the installed package and that the nightly jobs ran no tests; both
  stopped being true, in 0.3.0 and 0.7.0. ARCHITECTURE.md said the same about
  the server. `how-to-build.md` was still upstream's: Ubuntu 18.04 packages,
  Visual Studio 2019, NDK r10e, `REALM_*` options that no longer exist and an
  install layout of `librealm` and `realm-trawler`. It now describes this
  build, the way CI runs it, on each platform.
* `tools/coverage.sh` produced an uninstrumented report. It configured with
  `REALM_COVERAGE` and `REALM_MAX_BPNODE_SIZE`, which nothing reads since the
  rename; it now passes `TESSERA_COVERAGE` and `TESSERA_MAX_BPNODE_SIZE`.

## 0.7.0 (2026-12-20)

### What 0.7.0 changes for you

**Asymmetric tables work over partition-based sync.** Write objects to a
`TopLevelAsymmetric` table and they go to the server and leave the client: a
write-only channel for telemetry, logs and events. No other client downloads
them, and in a transaction that mixes them with ordinary objects their strings
are stripped from what other clients receive. Under 0.6.0 such a schema was
refused.

**The last of flexible sync's API is gone.** `SchemaValidationMode::SyncFLX`,
four error codes, two exceptions, three hook events and the always-zero
`query_version` argument to progress callbacks. Code that named any of them
stops compiling; the entries below say what to use instead. The sync protocol,
the file format and the history format are unchanged from 0.6.0, so a 0.7.0
client and a 0.6.0 server talk to each other.

**Windows and Linux on ARM are now tested.** Every pull request runs the whole
suite on Linux ARM64, and the nightly run builds and tests on Windows, which
found and fixed a test-harness bug that had kept the core and sync suites from
running there at all.

### What 0.7.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64), Linux x86-64 (gcc-13 and
  clang-18) and Linux ARM64 (gcc-13) on every pull request, and on Windows
  (MSVC, Debug) nightly. Windows and Linux ARM64 do not gate merges. iOS,
  Android and WASM are compiled, not tested.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors, and this release uses that.
- 201 headers install and all of them are reachable from the 36 declared entry
  points, which is a statement about reachability, not about stability.
- Protocol version 1 is still the only version, and there is still no promise
  about how long it will be accepted.

### Added

* **Asymmetric tables work over partition-based sync.** Objects written to a
  `TopLevelAsymmetric` table are uploaded to the server and removed from the
  client, so the server collects them and no client downloads them: write-only
  ingest, for telemetry, logs and the like. The server keeps the objects in its
  own file and leaves them out of the history other clients download, so they
  never cross the wire to anyone but the server. Upstream accepted these tables
  only under flexible sync, because only Atlas ingested them. A local realm
  still refuses them. See
  `docs/findings/2-asymmetric-tables-and-flx-leftovers.md`.
* **Every pull request builds and tests on Linux ARM64.** A new
  `ubuntu-24.04-arm gcc Debug` job runs the whole suite, with gcc and glibc, on
  a 64-bit ARM host. Until now ARM was covered only by the macOS jobs (clang and
  libc++) and by the Android cross-compile, which runs no tests.
* **The nightly run tests on Windows.** It used to build the library there
  and nothing else. It now builds and runs the core, object-store and sync
  suites. Windows still does not gate merges.

### Removed

* The rest of flexible sync's public API, none of which anything used:
  - `SchemaValidationMode::SyncFLX`. Use `SyncPBS`, which now accepts
    asymmetric tables;
  - `ErrorCodes::SubscriptionFailed`, `NoSubscriptionForWrite`,
    `InvalidSubscriptionQuery` and `SyncSchemaMigrationError`, their
    `RLM_ERR_*` values (1016, 1026, 1031, 1046, which stay reserved) and the
    `NoSubscriptionForWrite` and `SyncSchemaMigrationFailed` exceptions;
  - `SyncClientHookEvent::BootstrapMessageProcessed`, `BootstrapProcessed`
    and `BootstrapBatchAboutToProcess`;
  - the `query_version` argument, always 0, from
    `sync::Session::ProgressHandler` (which now takes seven arguments), from
    `SyncClientHookData` and from `SyncProgressNotifier`.

  This breaks source compatibility for code that named any of them.

### Fixed

* The object-store test suite no longer leaves temporary directories behind.
  It left 142 a run, which over time slows some tests by orders of magnitude.
  CI now fails if it leaves any. See `docs/findings/2-test-temp-dirs.md`.

* The core and sync test suites can run when built with Visual Studio. Their
  `resources/` directory was staged in `build/test`, but a multi-config
  generator puts the executables in `build/test/Debug`, and the runner looks
  for `resources/` beside itself: every test that read a resource failed, 14 in
  the core suite and every sync test that loads the test key.

## 0.6.0 (2026-12-19)

### What 0.6.0 changes for you

**Sync is now Tessera's own protocol, version 1, and it does not talk to
0.5.0.** The handshake carries the access token as `?access_token=` where
0.5.0 sent `?baas_at=`, so a 0.6.0 client and a 0.5.0 server (or the reverse)
refuse each other. Upgrade the server and its clients together. Data does not
change: the file format and the history format are what they were.
`docs/protocol.md` now describes what is actually on the wire.

**The object store has a user you can use.** `TokenUser` takes a user id and
an access token from your own login, and refreshes the token through a
function you give it. Before this, object-store sync meant writing your own
`SyncUser` against an interface written for Atlas. README's "Connecting a
client" shows the whole setup.

**A token that expires while connected no longer stops sync for good.** The
client reconnects with a fresh token instead of failing the session.

**Flexible sync is gone,** with everything that existed only for it:
subscriptions, its config fields, its server actions, its error codes and its
WebSocket dialect. None of it could run against a Tessera server. Code that
named any of it stops compiling, and the entries below say what went.

### What 0.6.0 still does not promise

- Verified by CI on macOS (Apple clang, arm64) and Linux x86-64 (gcc-13 and
  clang-18), in Debug and Release. Windows, Linux on ARM, iOS, Android and WASM
  are not verified.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors, and this release uses that.
- 201 headers install and all of them are reachable from the 36 declared entry
  points, which is a statement about reachability, not about stability.
- Protocol version 1 is the first version, not a frozen one. The next version
  will be negotiated, but there is no promise yet about how long version 1 will
  be accepted.

### Added

* **`TokenUser`** (`tessera/object-store/sync/token_user.hpp`), the first
  `SyncUser` the library ships. Give it a user id, an access token and,
  optionally, a function that fetches a new token; sync calls that function
  when the server refuses the token or it is about to expire, logs the user
  out if it cannot get one, and keeps client-reset file actions so that
  `run_file_action()` can carry them out once the file is closed. Until now an
  application had to write its own `SyncUser`. The package installs 201
  headers, and `tools/api-entry-points.txt` declares 36. See
  `docs/findings/1-token-user.md`.

### Changed

* `SyncUser` no longer declares `app_id()` or `refresh_token()`. Nothing
  called either; they were App Services' fields. An implementation that
  overrides them must drop the `override`.

* **The sync protocol is version 1.** It was upstream's version 14; Tessera
  restarted the numbering because the `io.tessera.sync#` prefix already ruled
  out talking to any realm-sync peer. Client and server both support exactly
  version 1. The server no longer accepts the old `io.tessera.sync/` prefix
  (nothing sent it), and no longer sends the `X-Appservices-Request-Id`
  handshake header, which only clients older than upstream's version 10 used;
  LOG_MESSAGE's `co_id` replaces it. The handshake carries the access token
  as `?access_token=` instead of upstream's `?baas_at=`.

* `docs/protocol.md` now describes version 1 as the code speaks it. Seven
  messages no peer parses are gone, and errors that were wrong even for
  version 14 are fixed: the handshake path and where the token goes, BIND's
  empty token field, the `ping` and `pong` tokens, and `isRecoveryModeDisabled`
  in JSON_ERROR. See `docs/findings/1-protocol-v1.md`.

### Removed

* What flexible sync left behind, now that nothing can use it:
  - the seven protocol error codes only flexible sync used (113, 114, 226,
    232, 234, 235, 236), from `ProtocolError` and from the
    `realm_sync_errno_*` enums in `error_codes.h`. The numbers stay reserved;
  - `sync::Session::send_test_command`, `SyncSession::send_test_command` and
    the TEST_COMMAND message, which only MongoDB's server answered and the
    Tessera server cannot parse;
  - `SyncMetadataSchemaVersions`, its reader and the schema group names
    beside it, which only the subscription, bootstrap and migration stores
    used. A file that an older client wrote may still hold its
    `sync_internal_schemas` table; nothing reads it.

* **Flexible sync (FLX) is gone.** It was the client half of a protocol only
  MongoDB Atlas spoke; Tessera's server never implemented it, so none of it
  could run. Removed: `tessera/sync/subscriptions.hpp` (`SubscriptionStore`,
  `SubscriptionSet`), the PBS-to-FLX migration store, the pending bootstrap
  store, server-driven schema migration, `SyncConfig::FLXSyncEnabled` and the
  `flx_sync_requested`, `flx_bootstrap_batch_size_bytes`,
  `subscription_initializer` and `rerun_init_subscription_on_open` fields,
  `Realm::get_latest_subscription_set` and `get_active_subscription_set`, the
  `MigrateToFLX`, `RevertToPBS` and `MigrateSchema` server actions, and the
  `io.tessera.query-sync#` WebSocket subprotocol with its QUERY and QUERY_ERROR
  messages.

  This breaks source compatibility. `sync::Session` is now
  `Session(Client&, DBRef, Config&&)`, without the two store pointers every
  caller passed as `nullptr`. One installed header went with it.

  Asymmetric tables were accepted only under FLX schema validation, so a
  synchronized realm can no longer declare one.

  See `docs/findings/1-flx-removed.md` for what was deliberately left, and
  why.

### Fixed

* A token that expired while connected stopped sync for good. The server
  refuses the next BIND or UPLOAD with error 202, which the client treated as
  a fatal session error; a session cannot present a new token on the same
  connection anyway. The client now closes the connection and asks the user
  for a new token, as it does for a 401 at the handshake.

* The Linux CI jobs run on `ubuntu-24.04` rather than `ubuntu-latest`.
  GitHub moved `ubuntu-latest` to 26.04, which carries no clang-18, so the
  required `ubuntu-latest clang Debug` check failed at configure on every pull
  request. The job names still say `ubuntu-latest`, because the required checks
  are matched by name; the nightly sanitizer and fuzzer jobs are pinned too.

## 0.5.0 (2026-09-04)

### What 0.5.0 changes for you

**The installed package is 42 headers smaller: 243 to 201.** Code that compiled
against 0.4.0 may not compile against 0.5.0. Every removed header was one no
declared entry point reached -- utilities, implementation details, a serializer
with no implementation anywhere and no include guard -- but "nothing should have
been using it" is a claim about intent, not about your code. If a build breaks,
the header you are missing is listed in the 0.5.0 entries below, and
`tools/api-entry-points.txt` says what to include instead.

**The macOS and Linux packages are now identical.** They differed by two headers,
because one internal header included two that exist only under `if(APPLE)`.
Code that compiled against the macOS package and not the Linux one no longer
has that reason to.

**The package can be built for Emscripten.** It previously installed a header
that included, under `#ifdef __EMSCRIPTEN__`, a file the package did not
contain.

**A test suite that reported success while a test failed now reports the
failure.** This does not change the library. It changes what a green build
means: with more than one thread, the unit-test framework discarded one thread's
failures, and CI runs the largest suite with two. If you build Tessera from
source and rely on its tests passing, they were telling you less than you
thought.

### What 0.5.0 still does not promise

Unchanged from 0.4.0, and worth repeating:

- Verified by CI on macOS (Apple clang, arm64) and Linux x86-64 (gcc-13 and
  clang-18), in Debug and Release. Windows, Linux on ARM, iOS, Android and WASM
  are not verified.
- The API is stable in shape but not frozen; breaking changes are allowed in 0.x
  minors, and this release uses that.
- 201 headers install and all of them are reachable from the 36 declared entry
  points, which is a statement about reachability, not about stability. A
  reachable header is not thereby good API.


### Added

* `main` requires its six checks to pass before a pull request can merge, and
  `CONTRIBUTING.md` says which six and how the rule is configured. Until now the
  checks were advisory: a pull request merged the instant it was asked to,
  without waiting for the CI its rebase had invalidated. Branches need not be up
  to date before merging, administrators are not bound by the rule, and the
  review bot is not among the required checks -- each of those would cost more
  than it protects. Force-pushing to `main` and deleting it are blocked.

* `tools/api-entry-points.txt` declares the 36 headers a consumer is expected to
  include, grouped by exported target, and
  `tools/check-surface-is-reachable.sh` requires that every installed header is
  either declared there or reached from one -- compiling each entry point alone,
  which also proves each is self-contained.

  It retired 22 headers on its first run. `util/base64.hpp`, `util/uri.hpp`,
  `util/compression.hpp`, `util/sha_crypto.hpp`, `util/hex_dump.hpp`,
  `util/priority_queue.hpp`, `group_writer.hpp`, `merge/integer_codec.hpp`,
  `sync/network/websocket.hpp` and thirteen more shipped as public API with no
  public header mentioning them: a consumer could only have found them by
  listing the include directory. They are build inputs now, in the internal
  header list of their own CMakeLists.

  The installed package is 201 headers, down from the 243 this work started at.
  All 201 are reachable from a declared entry point; before, 160 were.

* `tools/check-repo-hygiene.sh` checks that every `tools/check-*.sh` and
  `tools/test-*.sh` is invoked by a workflow. CI names them one per line rather
  than globbing, because the pre-configure step has no install tree for the two
  that need one, so a script added to `tools/` and not to the workflow would run
  nowhere.

* The release gate runs `tools/verify/authorization-end-to-end.sh` and
  `tools/verify/survives-a-hard-kill.sh`. CI ran both on every pull request, so
  nothing looked wrong, and the gate that decides whether to tag a build checked
  neither the authorization model nor crash durability -- five of the seven
  properties verified through the shipped binaries.

* `tools/check-repo-hygiene.sh` also checks that every document in
  `docs/findings/` is listed in that directory's `README.md`, and that no row
  there points at a file that does not exist. The index is the only way anyone
  finds those documents, so one written and not indexed is one nobody reads, and
  a dangling row sends a reader to nothing while reading as evidence that a
  question was settled somewhere. Added after a document was nearly committed
  unindexed; all forty-three then present were listed, so it records a property
  the repository already had.

* `tools/check-install-surface.sh` fails when the set of installed headers
  differs from `tools/install-surface.txt`, naming every header that appeared or
  disappeared. Every installed header is a promise, and thirteen were published
  because one CMake list fed both `add_library` and an install rule -- so a
  header added for the build became a header shipped to consumers, silently.

  A manifest that has to be edited by hand turns that into a question somebody
  answers, and the diff of that manifest is the answer, reviewable. The manifest
  marks the two headers that only install under `if(APPLE)` with an `apple:`
  prefix rather than keeping a second list, so the Apple package's extra surface
  is recorded in the same place as the rest. It fires in both directions: a header appearing is a widened promise,
  and one disappearing is a break. It makes no claim about the sixty-five
  installed headers that are not reachable from the documented entry points;
  that needs per-header judgment, and a pattern-based guess at it broke the
  package once already.

  Its first CI run found something: **the installed surface is
  platform-dependent.** Linux ships 229 headers and macOS 231. Two are appended
  under `if(APPLE)` -- `sync/impl/apple/network_reachability_observer.hpp` and
  `sync/impl/apple/system_configuration.hpp` -- and both are included by an
  installed header, so they are not removable. Code that compiles against the
  macOS package may not compile against the Linux one, which nobody had
  written down.


### Changed

* Four more headers no longer install, taking the package from 243 headers to
  223.

  `tessera/sync/impl/clock.hpp` and `tessera/sync/impl/clamped_hex_dump.hpp`
  were installed to `include/tessera/impl/` -- not `include/tessera/sync/impl/`,
  which is how every includer in the repository spells them. The installed
  copies sat at a path no include directive names, inside a directory belonging
  to the storage engine's own `impl/` headers. Nothing in the installed set
  includes either, and `impl/` means internal everywhere else in the package.

  `tessera/object-store/util/aligned_union.hpp` and
  `.../util/tagged_string.hpp` are included by nothing in the repository at all.
  They stay in the tree as removal candidates; what stops is publishing them as
  API nobody asked for.

* `tessera/object-store/audit_serializer.hpp` and the vendored
  `external/json/json.hpp` no longer install. The serializer is included by
  nothing in the repository, declares `AuditObjectSerializer` with no definition
  anywhere and no symbol in the built library, and has no include guard -- so it
  could not be linked against and could not be included twice. It was also the
  only installed header needing the vendored json, which was published as
  `include/external/json/json.hpp` and put a directory named `external` into
  every consumer's include namespace.

  `audit.hpp` still installs. Audit is an inert extension point --
  `make_audit_context` terminates, since the Apple-only App Services
  implementation was deleted -- but the extension point is documented. A
  serializer for a backend that no longer exists is not.

  `external/mpark/variant.hpp` still installs: it is reached from five installed
  headers, so removing it is an API change rather than a packaging one.

* Seven `sync/impl/` headers no longer install. `sync_client.hpp` and
  `sync_file.hpp` were included by no installed header -- only by four `.cpp`
  files in the library and one test helper, which compile against the source
  tree -- and `network_reachability.hpp`, the two Apple headers under
  `if(APPLE)`, and the two Emscripten headers were reachable only through them.

  The installed surface is now identical on macOS and Linux. It had differed
  solely because `sync_client.hpp` included
  `sync/impl/apple/network_reachability_observer.hpp`, so an internal header was
  publishing its platform's implementation details; no manifest line carries the
  `apple:` prefix any more.

  This also fixes a package that could not be built for Emscripten:
  `sync_client.hpp` includes `sync/impl/emscripten/socket_provider.hpp` under
  `#ifdef __EMSCRIPTEN__`, and that header installs only on Emscripten builds,
  so every other platform's package referred to a file it did not contain. No CI
  job builds that target.

* Thirteen `object-store/impl/` headers are no longer installed. The package
  shipped 243 headers; 165 are reachable from the documented entry points of the
  five exported targets, and thirteen of the rest are implementation headers
  under a directory called `impl` that no installed header includes --
  `realm_coordinator.hpp`, `results_notifier.hpp`, `transact_log_handler.hpp`,
  the platform `external_commit_helper.hpp` variants, and so on.

  Shipping them advertised machinery that changes without notice as part of the
  API. 231 headers now install.

  Three impl headers stay, because they are genuinely reachable:
  `object.hpp` includes `impl/collection_notifier.hpp`, and
  `collection_change_builder.hpp` and `deep_change_checker.hpp` arrive the same
  way. Excluding the directory wholesale breaks the package, which is how that
  was found.

  The cause was one list serving two purposes: `HEADERS` feeds `add_library`,
  where listing every header is correct, and was also driving the install, where
  it is not.


### Fixed

* `docs/RELEASING.md` no longer tells you to `git push origin main` when cutting
  a release. That stopped working when `main` became a protected branch, in the
  same batch of work: the version bump and changelog move go through a pull
  request, and the tag is then created against `origin/main`, which also means it
  names the commit that merged rather than whatever the working tree was on.

* The README no longer says that anything not reachable from `api.hpp` and
  `engine.hpp` carries no stability promise. That was wrong in both directions:
  it disowned the sync, server, merge and parser entry points the same README
  tells you to include, and it said nothing useful about headers that installed
  with no entry point reaching them. It now points at `tools/api-entry-points.txt`,
  the 36 declared entry points, which `tools/check-surface-is-reachable.sh`
  enforces against the installed package on every build.

* `tools/check-include-root-is-clean.sh` checks the installed tree when given an
  install prefix, and CI passes it the one the install-surface step builds. It
  had been reading `install(FILES ...)` declarations out of `src/CMakeLists.txt`
  and reporting "only tessera.hpp installs to the include root" while the tree
  had an `external/` directory at top level, installed from a rule in a
  different CMakeLists.

* Both scripts check that the load test in the build directory accepts the flags
  they pass it, and name the missing flag when it does not. Run against a
  `build.release` that predated `--converge`, they reported `FAIL: the deployed
  path does not hold` for a server behaving correctly: the load test printed its
  usage, and the script blamed the property it had never exercised.

* The fuzzing rationale in `nightly.yml` sat on the clean-clone job, two
  comments having run together, so the reason for fuzzing was filed under
  cloning and the fuzzers job had no stated reason at all. The clean-clone note
  also said the script "has never run in CI" while attached to the job that runs
  it.

* The `reports DNS error` test resolves `host.invalid` instead of
  `invalid.com`. RFC 6761 reserves the `.invalid` TLD and guarantees names under
  it do not exist, so resolvers answer NXDOMAIN immediately; `invalid.com` is a
  registered domain that answered SERVFAIL in 0.21s, 3.87s and 9.98s on three
  consecutive attempts, and one recorded run of the suite took 680.6 seconds and
  failed. The section asserts the error reason starts with "Host not found",
  which NXDOMAIN produces and SERVFAIL does not, so the test had been asserting
  a DNS outcome it did not arrange to get. Five runs after the change: 0.06 to
  0.08 seconds, all passing.

  The note describing that flakiness sat on the SyncTests step, while the test
  is in ObjectStoreTests, and said the suite was "excluded from the merge gate".
  Neither suite was ever excluded.

* **The unit-test framework could report success while a test failed.** With
  more than one thread, the thread that goes on to run the nonconcurrent tests
  returned from `run()` without calling `finalize()`, and `nonconcur_run()` then
  called `clear_counters()` -- discarding that thread's concurrent-phase
  `num_checks`, `num_failed_checks` and `num_failed_tests`. The suite's exit
  status is `shared_context.num_failed_tests == 0`, so a failure on that thread
  was not counted.

  Measured with one deliberately failing test at `UNITTEST_THREADS=2`: two runs
  out of four printed `All 1660 tests passed` and exited 0. With the fix, six
  out of six exit 1.

  CI runs `CoreTests` with two threads, so that job could have been green with a
  failing test. `SyncTests` runs at one thread there and the nightly jobs at one
  thread, where every test is nonconcurrent and nothing is discarded;
  `ObjectStoreTests` uses Catch2 and is unaffected.

  `test/test_unit_test_framework.cpp` guards it -- the first test here aimed at
  the framework rather than the code under test. It runs an inner `TestList`
  containing one failing test at 1, 2 and 4 threads and requires the run to be
  reported as a failure. Verified by reintroducing the bug: it fails at 2 and 4
  threads and passes at 1, which is what the mechanism predicts.

  Check counts were the visible symptom and are now correct too: CoreTests at
  two threads went from 10,188,745-93,027,810 to 99,637,487-99,837,290, against
  a true 99,505,110 measured at one thread.

* `<engine.hpp>` is no longer installed at the root of the include path.
  `install(FILES tessera.hpp tessera/engine.hpp DESTINATION include)` put a
  second, byte-identical copy of `tessera/engine.hpp` there. Nothing referenced
  it -- the README names the entry point as `<tessera/engine.hpp>` and every
  test uses that -- so it was a duplicate occupying an extremely generic name in
  the include path of everyone who links Tessera, where a collision with
  somebody else's `engine.hpp` would be diagnosed from their side, with nothing
  pointing back here.

  `tessera.hpp` stays: it is the documented umbrella, retained because it
  predates the tier split, and says so in its own docstring.
  `tools/check-include-root-is-clean.sh` keeps the root to that one file.


### Fixed

* The client runs in `tools/verify/survives-a-hard-kill.sh` are bounded. A sync
  client that cannot get what it needs does not fail -- it retries, by design,
  because the server it wants may be coming back. Pointed at a server whose
  directory has been wiped, it hangs, so the check's own canary hung instead of
  failing, and in CI that would have spent the step timeout and then reported a
  timeout rather than data loss.

  Bounded with a watchdog rather than a poll: polling with `kill -0` and then
  calling `wait` misreports the status once the child is reaped, which failed a
  scenario that works and looked like a defect in the server rather than in the
  harness.


### Added

* `SECURITY.md`. Reports go through GitHub's private vulnerability reporting, so
  no address has to be published or monitored. It says what is in scope --
  the server's authorization model, token handling, the file format as untrusted
  input, the sync protocol, TLS -- and what is not, including that a server
  started with `--authenticate-nobody` authenticating nobody is the documented
  behaviour of the flag. It also lists the six security problems already found
  and fixed, because the shape of those is where to look: most were a check
  declared and never executed.

* `CONTRIBUTING.md` no longer documents a copyright check that cannot fail. It
  said to run

  ```sh
  tools/check-copyright-notices.sh $(tools/check-copyright-notices.sh | cut -d' ' -f1)
  ```

  and the bare script prints how many notices it found, so feeding that back as
  the expected count passes whatever it finds: delete ten notices and it reports
  `PASS: 550 copyright notices intact`. CI has always passed the literal 560.
  The invocation that was wrong was the one aimed at outside contributors, on the
  same page that says removing a notice gets a patch rejected under Apache 2.0
  section 4(b).

  That block also enumerated five of the sixteen checks. It is the same glob as
  `docs/RELEASING.md` now, with an install prefix handed to each one.
* Every GitHub Action is pinned to a full commit SHA, with its version in a
  trailing comment, and `tools/check-actions-are-pinned.sh` fails if one is not.

  A tag is a mutable pointer: `actions/checkout@v4` means whatever `v4` points at
  when the job runs, and whoever controls that repository can move it -- so a tag
  reference is a standing grant to run code that does not exist yet, and for a
  third-party action it is that grant to a stranger. `nightly.yml` ran
  `mymindstorm/setup-emsdk@v14` on those terms.

  The practice already existed here: `check-changelog.yml` pinned both of its
  actions by SHA. It was applied in one workflow out of three, which is how this
  project pins dependency tarballs by measured digest while granting its CI to a
  movable tag. Each pinned SHA was verified to resolve in its own repository.
* `docs/RELEASING.md` records that assertion counts were unusable as a
  pre-release baseline and are usable again now that the framework defect behind
  the instability is fixed -- within a tolerance rather than exactly: CoreTests
  at two threads spreads 0.5% across five runs, SyncTests at four threads 1.7%.
  Previously it treated them as a baseline they could not support. It recorded one Debug and one Release sample per suite and drew
  inferences from the differences; measured as repeat runs of a single binary in
  one configuration, CoreTests ranges over 10,188,745 to 93,027,810 checks -- a
  factor of 9.1 -- and SyncTests over 39,039 to 125,116, with every test passing
  every time. For CoreTests the cause is the thread count: at
  `UNITTEST_THREADS=1` the same binary reports 99,442,447 / 99,508,221 /
  99,655,290, stable to 0.2%, and CI runs it with two. At one thread the total is
  exactly right -- the suite's 1626 concurrent and 33 nonconcurrent tests measure
  98,356,931 and 1,148,179 checks separately, summing to 99,505,110 -- while at
  two threads up to 89 million checks go uncounted. Why is not established. The Debug-to-Release ratios the document asked someone to explain
  are inside that noise, and its recorded Release figures are above every run
  measured. Test counts are stable at 1659 / 476 / 343 and are the ones to check.

* `test/CMakeLists.txt` records why `CombinedTests` exists and why no workflow
  runs it: three binaries already run exactly those tests, and it is the only
  target that links `ObjectStoreTestLib`, `CoreTestLib` and `SyncTestLib`
  together, so building it is what catches a collision between them. Run
  directly it passes -- 2135 core and sync tests, then 343 object-store cases --
  which had never been checked.

* `SyncTests` keeps `UNITTEST_THREADS=1` in the merge gate, now as a recorded
  decision rather than an inheritance. Twelve runs on macOS pass all 476 tests
  at 1, 4 and 8 threads, and 4 threads is three times faster -- but the step is
  2.9 minutes of a 21-minute job whose build alone is 13.6, so the prize is two
  minutes and the cost is a concurrency change to the merge gate on one
  platform's evidence.

  The same twelve runs produced check-count totals from 39,039 to 125,116 with
  every test passing. It is one test: `Network_RepeatedCancelAndRestartRead`,
  about 70% of the suite's checks, which pushes 64 MiB through a socket pair and
  checks once per read completion -- so its count is however many reads the
  kernel and the scheduler decide to complete. Pinning `UNITTEST_RANDOM_SEED`
  fixes the write sizes and not that, which is why it was measured and did not
  help. A check-count baseline for this suite is therefore meaningless, though
  one excluding that test would work. See
  `docs/findings/0b-where-the-ci-minutes-go.md`.

* `tools/check-rename-residue.sh` scans shell scripts, workflows, manifests,
  ignore files and Markdown for pre-rename binary names. Its two existing scans
  covered C++ and CMake only, and a binary is named in a script -- so eighteen
  occurrences across eight files survived the rename.

  `tools/run-tests-on-exfat.sh`, which mounts an exFAT image to exercise a
  filesystem without proper locking, tested three hardcoded paths for the
  pre-rename core-test binary and exited "Run this script from the build
  directory after building tests" wherever it was run. `test/.gitignore` listed
  the old binary name and no current suite, so a built test binary showed up as
  untracked. `test/Package.appxmanifest` declared a Windows entry point under the
  old name. The rest were `valgrind` invocations in comments.
* A documented answer to how to back the server up. `cp -R` of a live `--root`
  directory yields an openable database holding committed writes up to some
  point: five copies taken a second apart under continuous write load all opened,
  none corrupt, each holding a prefix of the writes.

  The engine being copy-on-write and multi-version made that plausible; it had
  never been measured. It is a snapshot rather than a fence -- writes in flight
  when the copy began may or may not be included -- and if a definite cut is
  wanted, `SIGTERM` stops the server cleanly first. See
  `docs/findings/0b-copying-a-live-database.md`.


### Added

* `tessera-load-test --contend`, and a conflicting-writes case in
  `tools/verify/authorization-end-to-end.sh`. Every client writes the *same*
  keys with a different value, so the merge engine has to reconcile them and the
  clients have to end up holding the same thing.

  A convergence test where each client owns a disjoint key range never reaches
  that case, which is the one the engine exists for. Tessera's headline is
  convergent sync; until now nothing had made two clients disagree about an
  object through the deployed path.

  The check compares payload sums as well as row counts, because two clients can
  hold the same number of rows and disagree about every value in them -- which
  is exactly what a merge engine that did not converge would look like. Four,
  eight and sixteen clients contending on fifty keys all converge, on both count
  and sum.


### Added

* `tools/verify/survives-a-hard-kill.sh`. The engine has crash-safety tests and
  CI asserts they ran; none of that covered the server. This writes 200 rows,
  sends `SIGKILL` rather than `SIGTERM`, restarts on the same directory and
  requires that a fresh client still sees them.

  A clean shutdown proves much less: `tessera-sync-server` stops on `SIGTERM` by
  waiting in `sigwait` and calling `Server::stop()`, which flushes. `SIGKILL`
  gives it no such chance, and that is the case a machine losing power
  resembles. 201 rows survive. Canaried by wiping the directory between the kill
  and the restart, which reports `1 rows survived the kill, expected at least
  201`.


### Added

* An expiry case in `tools/verify/authorization-end-to-end.sh`: a token minted
  with a one-second life and used after it is refused at the handshake with "The
  access token has expired", which the server distinguishes from a malformed
  one. That is the last of the security properties to be checked through the
  binaries rather than only in-process.

* `tessera-load-test --tls` and `--tls-trust`, and a TLS case in
  `tools/verify/authorization-end-to-end.sh`. `--tls-cert` was verified with an
  `openssl s_client` handshake, which proves the server speaks TLS and not that a
  sync client can complete a session over it. Two clients now converge over TLS
  against the deployed server in CI, so authentication, authorization,
  encryption and convergence are exercised in one path.

  The trust anchor is `root-ca/crt.pem`, not `signing-ca/crt.pem`: the test
  resources copy the root, and handing the client the signing CA does not fail --
  it retries a handshake it can never complete. The TLS client run is therefore
  bounded by hand, because an unbounded one would spend the job's whole step
  timeout and report a timeout rather than a bad trust anchor.


### Added

* `tools/verify/authorization-end-to-end.sh` checks the authorization model
  through the shipped binaries, over a socket, in CI. A real server, a token
  minted by `tessera-token`, a real client: a token scoped to `/allowed` works
  there, the same token is refused on `/denied`, and a download-only token is
  refused when it uploads.

  All of that was covered in-process by the test suite and none of it end to end,
  which is the same gap that hid every finding in `docs/findings/`: a thing
  verified in one configuration and never in the one people use.

  It binds port 0 so it cannot collide, and polls the server log rather than
  sleeping -- a fixed sleep long enough on a laptop is not necessarily long
  enough on a loaded runner, and a gate that fails for unrelated reasons is one
  everybody learns to ignore. Under two seconds. Each assertion canaried
  separately: removing path scoping fails only that one, removing upload
  privilege fails only its own.


### Added

* `tessera-load-test --converge` checks that the data arrives. Uploading proves
  the server accepted a write; it does not prove anyone else will ever see it,
  which is the entire promise of a sync engine and had never been checked
  against a deployed server -- only in-process, by the test suite. With the flag,
  every client waits for every other client's uploads, then for its own
  downloads, and asserts it can see all `clients x transactions` rows.

  Verified at 4, 8 and 16 clients: sixteen clients each confirming they hold all
  800 rows written by all sixteen. Canaried by expecting one row too many, which
  reports `client 0: sees 20 rows, expected 21` -- a convergence check that has
  never failed is not a check.


### Fixed

* **Withdrawn, and corrected below.** An entry here said the 0.4.0 load numbers
  measure cold start, and that ten rounds against one long-lived server showed a
  steady state roughly twice the published figure. That was one confounded
  experiment.

  The load test wrote primary keys of `index * 1000000 + i`, identical on every
  run, so a second run against the same server path rewrote the first run's rows
  instead of inserting new ones. The "steady state" was the cost of updating
  eight hundred existing objects.

* `tessera-load-test --key-base N` offsets the primary keys, which separates
  three cases that had been one. Against a fresh server the rate is flat at about
  2,300/s, repeatably. Against a server whose database is growing, insert
  throughput *declines* -- 1,097/s to 400/s across four thousand rows -- and each
  new client must download everything already there. A figure quoted without
  saying which of those it measured is not a figure about the server. See
  `docs/findings/0b-a-load-test-that-never-built.md`.


### Fixed

* `tools/pr-status.sh` says when a pull request's checks are stale. After a
  force-push the previous head's checks stay attached until the new run reports,
  so the tool showed seven green checks for a commit that was no longer at the
  head of `release/v0.4.0`, minutes before it would have been tagged. `ready`
  was true of a commit that no longer existed there.

  It now compares the newest build run's `headSha` against the pull request head
  and says so when they differ. Every failure path in that comparison returns
  success with no output, because "cannot tell" is not "stale" -- and because
  the first version returned non-zero, which under `set -e` killed the caller and
  stopped the test suite halfway through with no message.


## 0.4.0 (2026-09-02)

### Added

* **Signing on Apple's Security framework**, so `tessera-token` builds and works
  wherever the server does rather than only on OpenSSL builds. `PKey::Impl`
  already carried a `private_key` member that nothing assigned -- a field
  declared for a capability never implemented, one level below the missing
  `sign` itself.

  `SecItemImport` needed a correction a symmetric reading of the public loader
  would have got wrong: naming the format exactly rejects the PKCS#1 "BEGIN RSA
  PRIVATE KEY" that `openssl genrsa` writes by default, with
  `errSecUnknownFormat` (-25257). Those parameters are in/out hints, so leaving
  them unknown lets `SecItemImport` identify the key, covering PKCS#1 and PKCS#8
  alike; the returned type is then checked so a public key handed to `--key` is
  still refused.

  Both backends sign SHA-256 over the same bytes, so a token minted on either
  verifies on both -- checked with an Apple-minted token against an
  OpenSSL-built server, which is the case that matters when people mint on a Mac
  and serve from Linux.


### Added

* **`tessera-token`, and the signing it needs.** v0.3.0 shipped a server that
  refuses to start without a public key and nothing that could produce a token
  for it, so standing one up left you unable to let anybody in.

  The reason was that the private-key half of `PKey` -- `load_private`,
  `can_sign`, `sign` -- was declared in `crypto_server.hpp` and implemented by
  no shipping backend. The Apple backend says it cannot sign, honestly. The
  OpenSSL backend's `can_sign()` returned true whenever a private key was
  loaded, and there was no `sign` to call, so a caller who checked first got a
  link error rather than a runtime failure. Nothing called it, so nothing
  linked it. `load_private` and `sign` are now implemented for OpenSSL, using
  SHA-256 to match `verify` beside them.

  `tessera-token --key private.pem --identity alice --access download,upload
  --expires-in 86400 --verify public.pem` mints a token and runs it back through
  the server's own `AccessControl` before printing it. Signing requires the
  OpenSSL backend; on macOS configure with `-DTESSERA_FORCE_OPENSSL=ON`. See
  `docs/findings/0b-a-signature-nothing-could-produce.md`.


### Fixed

* `tools/pr-status.sh` says when a pull request conflicts. A conflicting pull
  request gets no workflow runs at all -- GitHub cannot compute the merge ref a
  `pull_request` event builds, so nothing triggers -- and the tool reported that
  as `NO BUILD MATRIX`, which is true and useless: it named a symptom whose
  cause was one query away. #45 sat in that state, and the missing build looked
  like a CI fault rather than a rebase.

* A crash told the user to report it to a different project. Tessera's terminate
  handler ended every abort with "Please report this at
  https://github.com/realm/realm-core/issues/new/choose", which shipped in
  v0.3.0. `tools/check-rename-residue.sh` could not see it: that check looks for
  pre-rename identifiers and identity strings, and this is a URL, which survived
  a tree-wide rename precisely because the rename had no reason to touch it.

  One URL had been touched and wrongly -- `sync_manager.hpp` cited
  `realm-sync/blob/develop/src/tessera/sync/client.hpp`, a path realm-sync never
  had, because the rename rewrote the path inside a citation. Restored.

  `tools/check-no-upstream-urls-in-output.sh` refuses a Realm URL in a string
  literal and ignores one in a comment, because the comment is provenance and
  the string is something a user can be shown. Two versions of that check passed
  against the defect before the canary caught them, both because a URL contains
  `//` and is very good at looking like a comment. See
  `docs/findings/0b-report-it-to-whom.md`.


### Fixed

* The checkout step has a timeout. #37 gave every step that does work its own
  `timeout-minutes`, because a job killed by the job-level timeout reports as
  `cancelled` -- indistinguishable from a concurrency cancellation -- while a
  step killed by its own timeout reports `failure`. It did not cover
  `actions/checkout`, and that is where the next hang landed: one job sat in
  checkout for 32 minutes while the other four finished, and would have run to
  the job's 60 and reported `cancelled`. The steps that do the work were
  guarded; the step that fetches the work was not.
### Added

* **A load test that compiles.** `test/benchmark-sync/load_test.cpp` included a
  `load_tester.hpp` that exists nowhere in this repository or its history, so it
  could never have built -- and nothing noticed, because
  `test/benchmark-sync/CMakeLists.txt` named only `bench_transform.cpp`. It sat
  in a directory called `benchmark-sync` while the release notes correctly said
  no load testing had been done, and the two facts never met.

  The replacement drives N concurrent sessions against a running server over a
  real socket using only the installed public API, each committing M write
  transactions with primary keys unique per client, and prints the count beside
  the rate because a rate without its denominator cannot be checked. It exits
  non-zero if any client fails or any transaction goes missing.

  First numbers, against `tessera-sync-server` on loopback: **1,821
  transactions/second at 16 clients in Release**, easing to 1,659/s at 32. The
  Debug figures are lower and fall sharply at 32 clients, which is the build and
  not the server -- see `docs/findings/0b-a-load-test-that-never-built.md`, where
  both tables are kept because the pair is the point.


## 0.3.0 (2026-09-02)

### Added

* **TLS for `tessera-sync-server`.** `--tls-cert PATH` and `--tls-key PATH` take
  a PEM certificate chain and its key; the binary previously exposed none of
  `Server::Config`'s TLS fields, so serving over TLS meant writing your own
  `main`. Verified with a real handshake -- TLSv1.2,
  ECDHE-RSA-AES256-GCM-SHA384 -- rather than by trusting the startup line.

* The server refuses to bind a non-loopback address without TLS unless
  `--allow-cleartext` is given by name. A client sends its access token in the
  WebSocket URL, `?baas_at=<token>`, which is how the server authenticates it at
  all, so a connection without TLS carries the credential across the network in
  the clear. On loopback that is a process talking to itself; on any other
  interface it is not. `tools/verify/consumer-smoke-test.sh` asserts the refusal.

* **A server you can run.** `tessera-sync-server` is installed to `bin` beside
  the inspector tools. It takes `--root`, `--public-key`, `--listen`, `--port`,
  `--id` and `--log-level`, and stops cleanly on `SIGINT` or `SIGTERM` -- the
  signal is taken by a thread waiting in `sigwait` rather than by a handler,
  because `Server::stop()` takes locks.

  It refuses to start without `--public-key` unless `--authenticate-nobody` is
  given by name, exiting 2 and saying why. A keyless server verifies no
  signature, demands no token and applies no permissions; a binary that entered
  that mode silently, on a port, would put back at the command line exactly what
  the authentication work took out of the server.
  `tools/verify/consumer-smoke-test.sh` asserts the refusal against the
  installed binary.

* **The sync server is installable.** `src/tessera/sync/noinst/server/` is now
  `src/tessera/sync/server/`, and `find_package(Tessera)` exports
  `Tessera::SyncServer` alongside the five existing targets. Three headers are
  installed -- `server.hpp`, `clock.hpp`, `crypto_server.hpp` -- which is the
  whole closure needed to compile the API. The other seven stay private:
  publishing a header is a promise about it.

  `server.hpp`'s include of `tessera/util/time.hpp` is deleted rather than
  promoted. It looked like the rename would force a utility header into the
  public API; the include is simply unused.

  `tools/verify/consumer-smoke-test.sh` now builds a program outside the tree
  that calls `find_package`, includes the server header, constructs a `Server`
  and links the target. See `docs/findings/0b-private-by-directory-name.md`.

* **Token expiry outlives the handshake.** The server checked
  `AccessToken::expired` once, while deciding whether to upgrade the WebSocket,
  and never again -- a connection accepted with a token expiring a second later
  kept every privilege that token had for as long as the socket stayed open.
  `AccessControl::can` compares paths and access bits and takes no clock, and
  `ProtocolError::token_expired` was never emitted by the server anywhere. There
  is no `REFRESH` message to re-present a credential on; upstream removed it in
  realm-core #5151 and moved the credential onto the WebSocket URL.

  BIND and UPLOAD now consult expiry where they consult privileges, via
  `SyncConnection::access_token_expired()`. This is reachable rather than
  theoretical: sessions are multiplexed, so a connection whose token has lapsed
  can still be asked to bind a new session, which the handshake cannot see. See
  `docs/findings/0b-expiry-stops-at-the-handshake.md`.

* **The sync server authenticates connections.** It reads the credential the
  client already carries on the WebSocket handshake -- `?baas_at=<token>`,
  appended by `ClientImpl::Connection::get_http_request_path` -- verifies it
  against the public key given to the `Server` constructor, and answers HTTP 401
  before upgrading the connection if the token is missing, malformed, unverifiable
  or expired.

  A server given no public key can verify nothing, so it authenticates nobody and
  does not demand a token either -- including from a client that sends
  `?baas_at=` with an empty value, which is what a client does while its access
  token is being refreshed.

  Until now it read nothing: `verify_access_token` and `AccessControl::can` were
  never called and the public key was never used, so anyone able to reach the port
  could bind to any database path. See `docs/findings/0b-server-has-no-auth.md`.

  A server constructed with no public key still accepts unsigned tokens, which is
  the documented keyless mode `Sync_RunServerWithoutPublicKey` covers. It now says
  so in the log once per connection rather than silently.

  Checked at the handshake rather than at BIND: that is where the token is, it
  costs one check per connection instead of one per session, it can refuse with an
  HTTP status before any protocol state exists, and BIND's token field was emptied
  upstream on purpose. See `docs/findings/0b-auth-belongs-at-the-handshake.md`.
  **Authorisation is separate and follows below.** `AccessControl::can` is still
  never called at that point: the handshake settles *who* is connected, and the
  path being asked for is not known until BIND.

* **The sync server authorises access to a path.** The token verified at the
  handshake is carried on the connection, and `AccessControl::can` is consulted
  at BIND with the requested path -- the first call that function has had since
  upstream removed its caller in realm-core #5151. A token scoped to one path is
  refused for any other, with `permission_denied`.

  `Privilege::Download` is the floor for binding: a session that cannot download
  cannot usefully bind, since even an upload-only client receives the server's
  history.

* **A read-only token cannot write.** `Privilege::Upload` is checked where an
  UPLOAD message arrives rather than at bind, because refusing it at bind would
  lock out read-only sessions -- which have every right to connect and receive
  history, and may only not send changesets.
  `g_signed_test_user_token_readonly` grants `["download"]`, and until now a
  session presenting it could write freely.

* `Sync_Auth_HandshakeRejectsABadSignature`, `...RejectsAnExpiredToken` and
  `...AcceptsAValidToken`. The third is not redundant: without it the first two
  would pass against a server that refused every connection.
* `Sync_Auth_APathScopedTokenIsRefusedElsewhere` and `...WorksOnItsOwnPath`.
  `g_signed_test_user_token_for_path` carries `"path": "/valid"` and had sat in
  `sync_fixtures.hpp` with no test to belong to.
* `Sync_Auth_AReadOnlyTokenCannotUpload` and `...MayStillBindAndDownload`. The
  second is what makes the first mean something: a server that refused read-only
  sessions outright would pass the first and fail this one.

### Fixed

* Three defects in the sync install rules. `set(SYNC_HEADERS
  ${IMPL_INSTALL_HEADESR} ...)` was a typo, so the `Sync` target's source list
  silently omitted the impl headers; an `install(FILES ${SYNC_INSTALL_HEADERS}
  DESTINATION include/tessera/sync)` rule appeared twice verbatim; and
  `install(FILES ${UTIL_INSTALL_HEADERS} ...)` referenced a variable defined
  nowhere in the project, installing an empty list. All three are the same
  failure mode -- CMake expands an undefined variable to nothing without
  complaint, so a misspelling is a silent omission rather than an error.
  Verified with `cmake --install` to a clean prefix before and after: the same
  260 files, so the removed rules were shipping nothing.
* The README said the server had no authentication and no authorization. That
  stopped being true with #29, #30, #31 and #35, and a README that understates
  what a server does is as wrong as one that overstates it -- someone reading it
  would conclude a public key was pointless. It now states what the server
  checks and where, and says plainly that a server given no public key
  authenticates nobody and authorizes nothing, which is a test mode and not a
  configuration to run anything real on. The stale test counts (461) are
  corrected to the 477 the sync suite runs today.

* A hanging test now reports as a failure rather than a cancellation. GitHub
  reports a job killed by `timeout-minutes` as `cancelled` -- the same word it
  uses when `concurrency.cancel-in-progress` supersedes a run -- so an
  `ObjectStoreTests` deadlock read as "still running" for about two hours. A
  *step*-level timeout is reported as `failure` instead, which was measured with
  a throwaway workflow rather than assumed, so every long step in `build.yml`
  now carries its own cap several times its observed duration. The job-level 60
  stays as a backstop.

* `tools/pr-status.sh` no longer announces `NO BUILD MATRIX` for a pull request
  whose build has not registered yet. Right after a push the changelog check can
  be green while the matrix is still being created, and nothing is pending, so a
  verdict drawn from the check list alone called the build absent. It now asks
  whether a build run exists for the head commit and reports the two cases
  differently. See `docs/findings/0b-a-hang-should-look-like-a-failure.md`.

* The `pre-push` hook no longer rejects this repository. Inherited from
  realm-sync, it compared the push destination against four permitted
  `realm-sync` remotes and aborted otherwise, so it refused every push to
  `satishbabariya/tessera` -- not just pushes to `main`. Nothing installs the
  hooks and `tools/README.md` did not list them, so the file had never been
  executed once. It now enforces the rule the project actually has: changes
  reach `main` through a pull request, with `TESSERA_ALLOW_MAIN_PUSH=1` for the
  deliberate exception. `tools/install-hooks.sh` installs the hooks and
  `tools/test-pre-push.sh` covers them in CI. See
  `docs/findings/0b-hooks-nobody-runs.md`.

* `tools/pr-status.sh` reports pull-request checks by outcome instead of counting
  failures. The poll it replaces printed `5 of 7` for a stack whose runs had been
  *cancelled* -- a terminal state -- which is the same string it prints for a
  stack still building, so two pull requests waited two hours on runs that would
  never finish. It also covers the case #32 fixed: checks containing no build job
  at all now say so rather than reading as green. See
  `docs/findings/0b-green-by-absence.md`.
* Removed `AccessControl::is_admin`, which was inverted. It treated the absence
  of a path scope as evidence of administrator status, so a token whose entire
  grant was `["download"]` -- one that `can()` correctly refuses permission to
  upload anything anywhere -- came back as an administrator, while a token
  scoped to a path and holding upload rights within it did not. Seven of the
  suite's eight token fixtures are unscoped and so were all administrators. The
  function was called by nothing, which is why it survived; its own comment read
  "It is not safe since it might be too liberal". Tessera implements no
  administrator concept, so nothing is preserved by keeping a broken
  implementation of one. `AccessToken::admin` and `admin_field` stay -- they are
  parsed token data. See `docs/findings/0b-is-admin-was-inverted.md`.

* CI runs on every pull request, not only those targeting `main`. A stacked pull
  request -- one whose base is another feature branch -- got no build matrix at
  all, so `gh pr checks` reported two green checks and nothing else. Two passing
  checks and seven passing checks look identical if you count failures rather
  than reading the list.

* A server could terminate any client connected to it. `sync/protocol.cpp` mapped
  `ProtocolError` values onto `ErrorCodes`, and twelve of them fell through to
  `TESSERA_UNREACHABLE()`, which aborts the process. Two are what a server sends
  when it refuses a bind -- `token_expired` and `bad_authentication` -- so a
  client could not survive being told its authentication had failed. They now map
  to `AuthError`, `SyncPermissionDenied`, `SyncServerPermissionsChanged` and
  `SyncProtocolInvariantFailed`. Nothing sent them, because nothing
  authenticates, which is why this survived. See
  `docs/findings/0b-client-terminates-on-errors.md`.

### Changed

* ~~The sync client sends the token it was given.~~ Reverted before release. The
  token was never absent: the client carries it on the WebSocket handshake as
  `?baas_at=`, and upstream emptied the BIND field deliberately in 2022. Sending
  it on BIND as well put a second copy of the credential on the wire once per
  session. See `docs/findings/0b-auth-belongs-at-the-handshake.md`.

  The original entry follows, struck through rather than deleted because it
  describes a change that briefly existed on `main`.

* The sync client sends the token it was given. `Session::Config::signed_user_token`
  reached the connection and was used for the WebSocket handshake request, but
  `send_bind_message` sent a local variable named `empty_access_token` --
  "discarded since it's ignored by the server". The server does ignore it, partly
  because nothing sent one. This changes nothing on its own: the server still does
  not read it. It is the half of authentication that can land without the other
  half, and it must land first, or adding server-side verification fails every
  bind in the suite. See `docs/findings/0b-both-ends-of-the-token.md`.

### Fixed

* `util::base64_decode("")` terminated the process. Its guard against
  overlapping input and output buffers called `Span::back()`, which asserts on an
  empty span, and an empty input produces a zero-length output buffer.
  `AccessToken::parse("")` inherited it. Unreachable today because nothing on the
  server parses a token, and a remote abort the moment anything does -- an empty
  token is what a client with no credentials sends.

### Added

* `Sync_Auth_MalformedTokensAreRejectedNotFatal` covers six malformed tokens.
  `Sync_Auth_TheSuitesOwnTokenVerifiesAgainstTheSuitesOwnKey` and
  `Sync_Auth_AWrongKeyRejectsTheToken` establish that the suite's own token
  verifies against the suite's own key, and that a different key rejects it --
  neither of which anything had checked, because the server never verifies.

### Fixed

* The `Self-hosting` section of `README.md`, shipped in 0.2.0, described an
  authentication model the sync server does not have. It said the server
  "requires a parseable signed JWT on every bind" and parses without verifying
  when no public key is configured. In fact the server accepts a token on bind,
  logs it, and never refers to it again: `verify_access_token` and
  `AccessControl::can` are never called, the public key passed to the `Server`
  constructor is never read, and `Config::authorization_header_name` is used only
  to log its own value at startup. **The server performs no authentication and no
  authorization.**

  Nothing is exposed by this. The server is not in the installed package -- there
  is no `Tessera::SyncServer` target, no installed header and no executable -- so
  it cannot be reached from outside a build tree. It does mean that making the
  server installable must come after adding authentication rather than before.
  See `docs/findings/0b-server-has-no-auth.md`.

### Added

* `tools/check-server-not-shipped-unauthenticated.sh`, run in CI, fails if the
  sync server acquires an `install(TARGETS)` rule or an executable while
  `server.cpp` still consults no token. A conjunction on purpose: either half
  alone is fine, and only the pairing of reachable and unauthenticated is
  refused.

## 0.2.0 — 2026-08-29

### Breaking

Tessera is 0.x and promises no compatibility between versions. These are the
changes that actually break something, stated plainly rather than left for a
reader to infer from the entries below.

* **Two versions must not open the same database file.** On Windows the
  interprocess write mutex is a named object derived from the file path, and its
  prefix changed from `realm_named_intermutex_` to `tessera_named_intermutex_`.
  A 0.1.x process and a 0.2.0 process would take different mutexes for the same
  file and both believe they held the single writer lock. On POSIX the write lock
  is file-based and unaffected, but the change-notification FIFO was renamed, so
  the two would not see each other's commits.
* **Two versions must not sync with each other.** The WebSocket subprotocol a
  server offers changed from `realm.io` to `io.tessera`, and the `User-Agent` and
  HTTP `Server` headers from `RealmSync/` to `TesseraSync/`.
* **Error category names changed** from `realm.*` to `tessera.*`:
  `basic_system`, `util.misc_ext`, `simulated_failure`, `sync.network.resolve`,
  `sync.network.ssl`. Code matching on `std::error_code::category().name()`
  breaks.
* **`TESSERA_PRODUCT_NAME` is now `tessera`**, so `TESSERA_VER_CHUNK` -- printed
  on abort and logged at sync startup -- reads `[tessera-0.2.0]` rather than
  `[realm-core-...]`.
* `TESSERA_VERSION` in the generated `config.h` was `""`. `config.h.in`
  interpolated `@VERSION@`, a CMake variable that does not exist; the one that
  does is `TESSERA_VERSION`, holding the `git describe` output. It now reads
  e.g. `v0.1.1-29-g47c8d3fdf`. No C++ code used it, so nothing behaved
  differently -- a generated header simply stated a version it did not have.
* **The command-line tools' CMake target names changed** to match the binaries
  they have always produced: `RealmTrawler` is `TesseraTrawler`, `Realm2JSON` is
  `Tessera2JSON`, and so on. The installed binary names are unchanged.

The file format is unchanged at version 1. A database written by 0.1.x opens in
0.2.0.

### Fixed

* `test/test_util_enum.cpp` is now in the build. It was in no `CMakeLists.txt`,
  compiled into no target and had never run, though it covers
  `tessera/util/enum.hpp`, which is installed as public API. It compiled and
  passed unchanged.
* `test/test_file_format.cpp`. README.md and ARCHITECTURE.md both state that
  Tessera rejects any file whose format is not its own, which is the fork's
  central promise, and nothing tested it. Five tests write a real database, patch
  its 24-byte header on disk and reopen: a `T-DB` mnemonic is refused, so is any
  other, format versions 2, 10, 24 and 255 are refused, and the error names the
  version it rejected. Each was confirmed to fail against a deliberately broken
  engine.
* `DB::upgrade_history_schema` calls `start_write()`, which is annotated
  `REQUIRES(!m_mutex)`, and carried no annotation of its own. Clang's
  thread-safety analysis could not prove the caller does not hold the lock and
  warned at the call site. It is annotated now, so the contract is documented and
  the compiler enforces it -- adding the annotation produced no new warning at
  the caller, which is the evidence that the lock is genuinely not held there.
* The `SynchronousTestTransport` barrier in `sync_test_utils.hpp` acquires a lock
  in `block()` and releases it in `unblock()`, which clang's analysis cannot
  follow across functions. It produced two warnings per translation unit, 22 of
  the 23 `-Wthread-safety-analysis` warnings in a full build, and that noise is
  why the one real warning was not visible. Both are annotated
  `NO_THREAD_SAFETY_ANALYSIS` with the reason.
* `Shared_RobustAgainstDeathDuringWrite`, the only test of the crash-safety
  claim, had never executed its body. Three guards made that impossible:
  `!TESSERA_ENABLE_ENCRYPTION` excluded every configuration built or tested here,
  `TESSERA_PLATFORM_APPLE` admitted Apple only, and the runtime check requires
  robust POSIX mutexes, which Apple does not provide. Compiled in with encryption
  off it reported "All 1 tests passed (0 checks)" in 20 microseconds. It now
  compiles wherever `fork()` exists and is gated on the runtime capability check
  alone.
* That test now uses `TEST_IF` rather than returning early, so the framework
  reports it as excluded where it does not apply instead of as a pass over zero
  checks, and is `NONCONCURRENT`, because it calls `fork()` from a runner full of
  worker threads and then does real work in the child.
* `RobustMutex::is_robust_on_this_platform` was `false` in every translation
  unit, on every platform, including `thread.cpp`'s own. The platform detection
  was in `thread.cpp`, which includes `thread.hpp` twelve lines *before* defining
  any of it, so the constant was evaluated with the macros undefined -- while the
  implementation further down the same file compiled full robust-mutex support,
  because its `#ifdef` appears after the defines. A class whose implementation
  supported robust mutexes and whose public constant denied it. The detection now
  lives in the header that declares the constant. Five tests gate on it.
* The test framework computed `num_disabled_tests` and never printed it, so a
  test switched off by its `TEST_IF` condition was invisible: absent from the
  pass count and absent from every other number reported. There are 32 of them on
  macOS.
* The CI build job had no `timeout-minutes`. A dead-locking test would have held
  a runner for GitHub's six-hour default.
* The library called itself `realm-core`. `TESSERA_PRODUCT_NAME` still held the
  old name, so crash reports and the sync client and server startup logs all
  identified the process as `[realm-core-<version>]`.
* Three identifiers went out over the network unchanged: the `User-Agent` on
  every sync connection and the HTTP `Server` header both read `RealmSync/`, and
  the sync server echoed `realm.io` as the negotiated WebSocket subprotocol to a
  client that offered none. Client and server are built from one tree, so no test
  could observe any of them.
* Five error categories reported themselves as `realm.*` through
  `std::error_code::category().name()`.
* The six command-line tools install as `tessera-*` but their `--help` told the
  user to run `realm-trawler`, `realm2json` and so on. Their CMake targets were
  also still named `RealmTrawler`, `Realm2JSON` and so on.
* Cross-process coordination files and Windows named objects used a `realm_`
  prefix.
* The symbol planted in crash backtraces to direct users where to report pointed
  at `github/realm/realm-core`.
* The README claimed "a self-hostable sync server, included". The installed
  package exports no `Tessera::SyncServer` target, installs no server header, and
  the project contains no server executable. The server is real and 461 tests run
  against it, but it exists only inside the build tree. The README now says so,
  and a new `Self-hosting` section explains what making it installable requires.
* The TLS certificates the SSL tests use expired on 25 October 2026. They are
  re-issued for 825 days from the existing keys and signing CA. Since the tests
  complete a real handshake against them, the whole suite would have begun
  failing on every platform at once, reported as certificate-verification errors
  inside tests named for the socket behaviour they cover.
* `Sync_SSL_Certificate_Verify_Callback_2` and `_3` asserted the contents of the
  test certificates by pinning `pem_size` and individual base64 characters
  (`pem_data[1667] == 'J'`). Re-issuing a certificate changes every base64 byte
  while every length stays the same, so the tests broke on one character and
  never said which certificate had arrived. They now compare against the
  certificate the server was configured with.
* Three test executables share one `resources/` directory and each ran its own
  POST_BUILD `copy_if_different` into it, which raced under `--parallel` and
  failed the build. It was unreachable until a test resource actually changed,
  because the copy writes nothing when nothing differs. One target now copies the
  union and the executables depend on it.
* `consumer-smoke-test.sh` asserts the package's exported target set against a
  literal list, which the README names as well, and compiles `<tessera/api.hpp>`
  and `<tessera/engine.hpp>` on their own. The README calls those two the public
  API, but the smoke test had only ever included `db.hpp` and friends, so nothing
  verified they were installed or self-contained.

### Changed

* The test binaries reject an argument beginning with `-` instead of treating it
  as a path prefix, and print what they do accept. `tessera-tests --help` used to
  set the prefix to `--help` and write its temporary databases into the working
  directory.

### Added

* `check-repo-hygiene.sh` rejects any tracked path that is not a legal filename
  on Windows, and its runtime-artifact rule now covers `.realm` and `.mx` as well
  as `.tess` -- the test suite names its files `.realm`, so the rule had been
  looking for artifacts the engine produces while the tests produce different
  ones.
* `.gitignore` covers the databases the test suite leaves behind.

* `tools/check-test-sources-listed.sh`, run in CI, fails if any test source is
  not named by the `CMakeLists.txt` that should compile it. It establishes that a
  file is visible to the build, not that any particular configuration compiles it
  -- 26 test files here are correctly conditional on `TESSERA_ENABLE_SYNC`.
  A test file left out of the build does not fail, does not appear as skipped and
  does not break anything, and the suite total is no help because nobody knows
  what it should be.
* `tools/analyse-zero-check-tests.sh` reports tests that run and execute no
  checks. Analysis rather than a gate: of 106 such tests, 105 are regression
  tests that assert by not crashing.
* Four more in the same file for README's other claim about the bytes on disk,
  "Encryption at rest. Optional AES-256, applied per page below the engine".
  `test_encrypted_file_mapping.cpp` covers the cryptor, page IVs and concurrent
  mappings in thirteen tests, none of which answers whether the data is on the
  disk in the clear. These write a distinctive string, confirm it is findable in
  an unencrypted file and absent from an encrypted one -- along with the table
  name, since "below the engine" means the engine's own structures too -- and
  check that an encrypted file is refused without the key and with a key that is
  one byte wrong.
* `tools/check-header-macros.sh`, run in CI, fails when a header decides
  something on a `TESSERA_` macro that only a `.cpp` defines. It checks 287
  macros and found exactly one instance, the robust-mutex constant above.
* `tools/check-cert-expiry.sh`, run in CI, fails when any test certificate is
  within 180 days of expiry, and when any leaf certificate is issued for more
  than 825 days. The signing CA's issuance database shows the certificates lapsed
  in 2018, 2020, 2021, 2022 and 2024; the next lapse now arrives as a sentence
  naming the file and the date. The 825-day ceiling is Apple's: its Security
  framework rejects longer-lived server certificates with
  `errSSLXCertChainInvalid` and no explanation, while OpenSSL accepts them.
* `certificate-authority/regenerate-server-certs.sh` replaces six blocks of
  manual `openssl` invocation in a markdown file.

## 0.1.1 — 2026-08-29

### Added

* Build-and-test CI on Linux (gcc-13, clang-18) and macOS, in Debug and
  Release. Until now only a changelog bot had ever run, so every claim the
  project made about itself was macOS/arm64 only.

### Fixed

* The installed CMake package no longer exports `-fuse-ld=lld` (or `gold`).
  Tessera selects a faster linker for its own build, and that flag was applied
  as a plain `PUBLIC` link option, so it was baked into the exported target: a
  consumer inherited whichever linker happened to exist on the machine that
  built Tessera. Building Tessera with clang and consuming it with gcc failed
  with `collect2: fatal error: cannot find 'ld'`. Affects v0.1.0 when built on
  a system where lld or gold is available, which does not include macOS.

## 0.1.0 — 2026-08-29

### The fork

First release of Tessera, forked from
[realm-core](https://github.com/realm/realm-core) v14.14.0 (`f8752e180`).
See [FORK.md](FORK.md) for lineage and licensing.

**This release is about removal and clarification, not new features.** The
storage engine is Realm's, lightly modernised. What changed is everything around
it.

#### New identity and file format

* The project, namespace (`tessera::`), macro prefix (`TESSERA_`), library names
  and CMake package are renamed. Apache 2.0 grants no trademark rights, so this
  was a licence requirement rather than a preference.
* New file format: magic mnemonic `TESS`, format version 1. **Tessera cannot open
  Realm files** and rejects any format that is not its own rather than upgrading
  it. Export with Realm and import with Tessera if you need to migrate.
* All 560 upstream copyright notices are retained, as Apache 2.0 §4(b) requires.

#### A documented, stable public API

* Two supported surfaces: `<tessera/api.hpp>` for the high-level API and
  `<tessera/engine.hpp>` for direct engine access. Both stable from v1.0.
* The README no longer disclaims having a stable public API.
* The installed CMake package is verified consumable end to end: `find_package`,
  link, include, run.

#### The merge engine is a standalone library

* `tessera-merge` — changesets, instructions and operational transform — is
  carved out of the sync monolith and depends only on the storage engine. It was
  previously impossible to use without a websocket stack.

#### The bundled sync server is a first-class target

* The self-hostable sync server at `sync/noinst/server/` was marked
  `EXCLUDE_FROM_ALL` upstream and never built by default. It builds and ships
  now. 461 sync tests pass against it, including randomised concurrent-edit
  convergence.

#### No vendor dependencies

* The build no longer downloads prebuilt OpenSSL or cross-compile toolchains
  from `static.realm.io`, and neither do downstream consumers of the installed
  package. Dependencies come from the environment.
* Removed: Atlas App Services (App, MongoDB remote access, push notifications,
  JWT auth), the Atlas-coupled audit backend, the BAAS test infrastructure, the
  generated C API and its binding generator, MongoDB's CI configuration, and the
  file-format upgrade machinery for versions 10 through 23.

#### Toolchain

* C++20 (from C++17), CMake 3.25+ (from 3.22), GCC 13+ / Clang 18+.
* The upstream tree did not compile on a 2026 toolchain; three fixes were needed.

#### Known limitations

* **One write transaction at a time**, across all threads and processes. Reads
  are unaffected. See [ARCHITECTURE.md](ARCHITECTURE.md).
* Flexible sync (FLX) remains in the tree but is unused and unsupported, pending
  removal.
* The `Realm` class name is unchanged inside `namespace tessera`; renaming it is
  an API decision deferred to a later release.
* Verified by CI on macOS (Apple clang, arm64) and Linux x86-64 (gcc-13 and
  clang-18), in Debug and Release. Windows, Linux on ARM, iOS, Android and WASM
  are not verified.
