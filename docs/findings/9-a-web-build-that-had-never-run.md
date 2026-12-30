# A web build that had never run

Date: 2026-12-30
Task: run the tests on the web, where CI only compiled the storage engine
Status: done. Core and object store tests run in Chrome every night

CI said that Tessera supports the web because `Storage` compiled for it. No database
could be opened there. The first test that opened one ended with "No support for
process-shared mutexes", and nobody could have used the object store, because no
program linked.

## What was broken

| Problem | What an application saw |
|---|---|
| Every database asks for mutexes that work between processes, which a web page does not have | Opening a database failed, always |
| CMake chose the Linux implementation of change notifications, because Emscripten has `epoll.h` | An application that uses the object store did not link |
| The notifier was called in the middle of a commit. The other platforms call it from another thread, which has to wait for the commit | The page aborted in some commits while a notification was registered |
| An in-memory database had room for 32 versions, and an assertion where a file grows | The page aborted when more than 32 frozen or pinned versions were in use |
| A browser does not say why a connection failed, so the client asked for a new token each time. A user with no way to get one was logged out | The first interruption of the network ended sync until the user logged in again |
| Stopping the sync client waits for work that the event loop has to do, and in a page the loop does not run while something waits | Closing the last `SyncManager` froze the page for ever |
| Asynchronous writes need a thread | The page aborted. It is now an error, `NotSupported` |

The fourth one is not only for the web: `DB::create_in_memory()` had the same limit
everywhere.

## What cannot work there

- **Database files.** `mmap()` in Emscripten makes a copy, so two mappings of a file
  do not see each other's writes. Opening a file for writing is an error now. The
  object store always used an in-memory database on the web, so nothing is lost for it,
  but **nothing is kept when the page is closed**, except on the server.
- **Threads.** Tessera's web builds have none.

## How the tests run

`tools/verify/web-tests.sh` runs them in a headless Chrome, and the nightly job
`test web` calls it.

- In the core tests, a test that asks for a file or a thread is counted as not
  supported, and the number is in the summary: 290 of about 1,670, and 70 more are
  switched off by their conditions. A test in which a check failed before that has
  failed.
- In the object store tests, the section that needs one calls `skip_without_threads()`,
  `skip_without_files()` or `skip_without_async_writes()`.
- The sync tests run a server in a thread, so none of them can run. Two clients in a
  page sync through a server from a native build instead, once with a change larger
  than what a socket takes at once.
- The script fails when far fewer tests ran than expected.

## What is still not tested

Other browsers than Chrome, a `wss://` server, and a page that runs Tessera in a web
worker. The tests need JavaScript Promise Integration to wait for the event loop. An
application does not.
