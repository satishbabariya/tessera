# What stays compatible

From 1.0 on, Tessera's version numbers follow [semantic versioning](https://semver.org).
Every 1.x version works with what you built, stored and deployed with an earlier 1.x
version. Something that breaks this waits for 2.0.

## What you can rely on

**Your files.** Every 1.x version opens the database files and the server files of all
earlier 1.x versions, encrypted ones too. It can change a file to a newer format when it
opens it, and then an older version may not open it any more. The changelog says so when
that happens. Make a backup first if you may want to go back.

**Synchronization.** Every 1.x server works with the clients of all 1.x versions, and
every 1.x client with the servers of all 1.x versions. So you can upgrade in any order,
and never have to upgrade everything at once.

**C++ code.** Code that uses the following compiles with every later 1.x version, and
does the same. You have to compile it again for each version, because Tessera's C++
libraries are not binary compatible.

* `<tessera/api.hpp>`, the high-level API
* `<tessera/engine.hpp>`: databases, transactions, tables, objects, queries and
  collections
* the query parser, the sync client and the sync server, with the headers listed for them
  in [tools/api-entry-points.txt](../tools/api-entry-points.txt)
* the CMake targets of the package

**Programs that use the C interface.** They run with the `tessera-c` library of every
later 1.x version without being compiled again. Where that library is static, on iOS and on
the web, link them again. The values of its constants and the
layout of its structs do not change. See [the guide](c-interface.md).

**Commands.** The options of `tessera-sync-server` and `tessera-token` keep working.

## What can change in any version

* Headers in `tessera/merge/`, and everything in a directory or namespace called `impl`,
  `_impl` or `noinst`.
* How the engine stores data: arrays, nodes, clusters, B+-trees, allocators and
  replication. The public headers include these because C++ needs it, not because you
  should use them.
* Whatever a comment in a header calls internal or for testing.
* The text of error messages and logs, and the output of the inspector tools.
* Speed, the size of files, and the order of results that you did not sort.
* The compilers and operating system versions that you need.

New functions, options, error codes and enum values can appear in any minor version. So
treat a value that you do not know as "something else". A new function can have the name
of one of yours, if you put `using namespace tessera;` in your code.

## The exceptions

**Security.** A hole can force a change that breaks something. It is then as small as
possible, and at the top of the changelog.

**Wrong merging.** Clients end up with the same data only if they and the server resolve
conflicts by the same rules. If a rule turns out to be wrong, the fix changes the rule.
Until clients and servers all have the fix, exactly those conflicts can still leave
different data, or make an older client start over. The changelog says so.

## When something is going to be removed

It is marked as deprecated in a 1.x version, with what to use instead, and removed in 2.0
at the earliest.

## How this is checked

* The tests open files that older versions made, and synchronize them: for every change on
  Linux, macOS and Windows, and every night on Android and iOS.
* Every night, `tools/verify/works-with-older-version.sh` builds an older version from its
  tag. The two versions use each other's clients and servers with conflicting changes, and
  this version opens the older one's files, compiles its code and runs its C programs.
* `tools/check-c-interface.sh` and `tools/check-surface-is-reachable.sh` stop functions and
  headers from appearing or disappearing unnoticed.

If something broke anyway, that is a bug. Please
[report it](https://github.com/satishbabariya/tessera/issues).

## Before 1.0

Versions 0.x promise none of this. 1.0 opens the files of 0.13.0 and works with its clients
and servers.
