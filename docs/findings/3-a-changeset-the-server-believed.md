# The server believed what a changeset said about itself

Date: 2026-12-25
Task: 0.8.0, server safety
Status: done

Found by the first fuzzer that has fed the sync server anything. A client that
may upload to one database could stop the whole server, and in a Release build
could corrupt its memory.

A changeset is a list of instructions such as "set element 3 of list `ints` on
this object". The server checked much of what they say. What it did not check
went one of three ways.

**The database refused, and nothing caught it.** Setting an element past the end
of a list, a dictionary key that starts with `$`, removing a table that is linked
to: the database reports each as a logic error. `integrate_client_changesets`
catches `BadChangesetError` and `TransformError`. Anything else reaches the
worker thread, whose guard responds by stopping the server, and every database it
serves goes with it.

**An assertion refused.** `TESSERA_ASSERT(dynamic_cast<Lst<Mixed>*>(&list))`
stood in front of `static_cast<Lst<Mixed>&>(list)` in eighteen places, or a
variation on it. The type came from the instruction, not from the list. In a
Debug build the assertion ends the process. Assertions are off in Release, so
there the cast went ahead, and a list of integers was used as a list of
something else. A path into a set of Mixed values had no assertion to pass: the
set was read as if it were one of the values.

**The size was believed.** Lengths were allocated before the bytes they described
had arrived:

- a string or binary inside a changeset;
- the decompressed size of an upload, any 64-bit number;
- the payload of a WebSocket frame, up to 4 GB for a 14-byte header;
- HTTP headers, which had a limit per line and none on the number of lines. This
  one needed no token.

## Both ends

The client applies changesets with the same code and reads messages with the same
parsers. A server could make it read past the end of a compressed DOWNLOAD, whose
size was not compared with what had arrived, or look up a key missing from a
JSON error, which is undefined behaviour on a `const` object in the JSON library
used here.

## The fix

- The applier checks the type of a collection where it asserted it.
- A logic error raised while applying a changeset is reported as
  `BadChangesetError`. Other errors, such as a full disk, still pass through:
  they are not the changeset's fault.
- Memory grows with what has arrived. A decompressed size that deflate cannot
  produce from the compressed size is refused, and headers may total 64 KiB.

None of this refuses anything an honest client sends.

## The fuzzers

`test/fuzz_sync/` has two targets. They are built and run on their seeds by every
build, because a fuzzer nothing builds stops working unnoticed: `test/fuzz/`,
inherited, is in no build. The nightly run fuzzes each for ten minutes with
libFuzzer, and runs SyncTests under AddressSanitizer and UBSan, where it ran
under ThreadSanitizer alone.

The message fuzzer was tried against the chunked-encoding overflow of
`3-a-length-the-peer-chose.md`, put back for the purpose. It missed it. Its
stream, like the mock before it, wrote only as many bytes as it had. It now
fills the whole buffer the parser asks for, and finds the overflow in seconds.

## Known and left

Removing a property while another client concurrently increments it, or changes a
list in it, is refused rather than merged. The transform drops a plain `set` on a
removed property and nothing else. It is not reachable through the object store,
which does not remove properties from synced databases.
