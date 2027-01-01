# The C interface

`tessera-c` is a shared library with a plain C interface to all of Tessera: the
database, live queries, change notifications and sync. Use it from C, or from any
language that can call C: Python, Go, Rust, C#, Ruby, Swift, Dart and so on.

* The header is [`<tessera/tessera.h>`](../src/tessera/tessera.h). It is C99, needs only
  `tessera/error_codes.h` next to it, and describes every function.
* The library exports the functions of that header and nothing else, so it does not matter
  what other C++ code a program has, or which compiler built it.
* Two complete examples do the same thing: [tasks.c](../examples/c-interface/tasks.c), and
  [tasks.py](../examples/c-interface/tasks.py), which needs nothing but Python itself.

C++ programs are better served by `<tessera/api.hpp>`.

## Getting it

Releases have it ready to use since 1.3.0, as `tessera-c-<version>-<platform>` on
[the release page](https://github.com/satishbabariya/tessera/releases/latest), for Linux
(x64 and ARM64), Macs with Apple silicon, and Windows (x64). The library, its header, the
examples and a sync server are in it, and [its guide](c-library.md) says how to use them.
For everything else, build it.

## Building and linking

It is built and installed with everything else:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local
cc tasks.c -o tasks $(pkg-config --cflags --libs tessera-c)
```

With CMake, `find_package(Tessera)` and link `Tessera::C`. On iOS and on the web, where a
program is one file, that target is a static library, and defines `TESSERA_C_STATIC`.

To load it at run time, the file is `libtessera-c.so`, `libtessera-c.dylib` or
`tessera-c.dll` (`tessera-c-dbg.dll` for a debug build on Windows).

## The rules

**Errors.** A function that can fail returns a `tessera_errno_e`, and 0 means that it
worked. `tessera_last_error_message()` says what went wrong in the last call that failed on
this thread. After an error, the out parameters are as they were. A wrong `NULL`, index,
type or thread is an error too, not a crash. What cannot be checked is a pointer to
something else, or to a handle that was released.

```c
tessera_errno_e error = tessera_database_open(config, &database);
if (error != TESSERA_ERR_NONE)
    fprintf(stderr, "%s: %s\n", tessera_error_name(error), tessera_last_error_message());
```

**Handles.** Whatever comes back through a pointer to a pointer is yours, and
`tessera_release()` frees it, whatever kind it is. Any order is fine: an object keeps its
database alive. In a language with a garbage collector, call it in the finalizer. It may run
on any thread. While something still has a handle, though, the file stays open, so call
`tessera_database_close()` if it matters when that ends.

**Threads.** A database and everything from it belongs to one thread. Open the file again
on each thread that needs it, which is cheap. To hand over an object or results, make a
reference with `tessera_reference_new()`. To read the same data on many threads, use
`tessera_database_freeze()`.

If your language moves work between threads by itself, as Go and .NET do, make a scheduler
whose `is_on_thread` returns true wherever your code makes sure that nobody else uses the
database. Tessera then trusts you.

**Strings.** Values have a pointer and a size, and can contain zeros. What you pass in is
copied. What you get points into the database, so copy it before you do anything else with
that database than read.

**Callbacks.** Each takes a function, a `userdata`, and a `free_userdata` that is called once
when the function is not needed any more, also if registering it failed. So `userdata` can be
a reference to an object of your language, and `free_userdata` gives it up.

## Values

`tessera_value_t` is a type and a union, 24 bytes in total. It is used wherever there is a
value: properties, lists, query arguments. The type must be the one of the property: an
integer is not converted to a double. `tessera_int_value()`, `tessera_string_value()` and
others at the end of the header are shorthands for C, and are not in the library, so a
binding fills in the structure itself.

A link to another object is a value too, `TESSERA_VALUE_LINK`. `tessera_object_get()` turns it
into a handle.

## Changes

`tessera_results_on_change()` and its siblings call you after a change with what was
added, deleted and modified, which is what a list on a screen needs. The library works that out
on a thread of its own, and then has to get back to yours. There are two ways:

* **You have an event loop.** Give the database a scheduler. Its `notify` function is
  called, on any thread, when there is work. Have it wake up your loop (`uv_async_send`,
  `dispatch_async`, `PostMessage`, `call_soon_threadsafe`), and call
  `tessera_scheduler_run()` from there.
* **You do not.** Call `tessera_database_run_pending()` from time to time, or
  `tessera_database_refresh()` when you want the newest data.

On the web, both only work after your code has returned to the event loop of the page.

A transaction that you begin yourself delivers what is waiting, too.

## Sync

```c
static void on_error(void* userdata, tessera_sync_session_t* session, const tessera_sync_error_t* error)
{
    fprintf(stderr, "sync: %s\n", error->message);
}

tessera_sync_client_new("wss://sync.example.com/tessera-sync", &client);
tessera_user_new(client, "ada", access_token, NULL, NULL, NULL, NULL, &user);
tessera_sync_config_new(user, "/teams/42", &sync_config);
tessera_sync_config_set_error_callback(sync_config, on_error, NULL, NULL);
tessera_config_set_sync(config, sync_config);
tessera_database_open(config, &database); /* and use it as before */
```

One client is enough for a program. Access tokens come from your own login service; see
[Self-hosting](../README.md#self-hosting). Give `tessera_user_new()` a function to get a new one
when a token expires. `tessera_database_open()` opens the file at once and downloads in the
background. `tessera_database_open_synced()` downloads first.

Callbacks of sync come on a thread of the client, not on yours. Handles of sync can be used on
every thread.

If the library was built with `-DTESSERA_ENABLE_SYNC=OFF`, these functions are not in it.

## What is promised

A program that was built against one version works with all later ones of the
same major version, without being compiled again. On iOS and on the web, where the library is
part of the program, link it again. Functions and enum values can be added, so
treat a value that you do not know, such as an error code, as "something else".
[stability.md](stability.md) has the details. The number in `libtessera-c.so.1`
is the major version, so a program never loads one that does not fit. A program that was
built with 0.13.0 looks for `libtessera-c.so.0.13`, so build it again.

`tools/c-interface-symbols.txt` lists what the library exports, and CI fails if that is not
exactly what it has.

## What it does not have yet

* Asynchronous write transactions, and a callback that decides about compacting at opening
* Geospatial query arguments, and names for properties that differ from those in the file
* References to a list or dictionary that is inside another one
* For sync: a proxy, your own network code, changing timeouts, and a callback before a client
  reset
* The sync server. Run [`tessera-sync-server`](../README.md#self-hosting) instead.

It has nothing to do with the C API of Realm, which Tessera removed: that one had functions
for services that are gone, and other rules for memory. `realm.h` programs have to be
rewritten.
