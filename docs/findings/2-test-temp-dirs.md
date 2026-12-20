# The object-store tests no longer leave temporary directories behind

Date: 2026-12-19
Task: Phase 2; carried since [0a-flaky-and-slow-tests.md](0a-flaky-and-slow-tests.md)
Status: done

`0a-flaky-and-slow-tests.md` found a `TMPDIR` holding 48,207 entries and a test
that ran four orders of magnitude slower because of it. The answer then was a
fresh `TMPDIR` for every CI run. That stopped the slowdown but not the leak, and
local runs still accumulated.

## Where it came from

All three suites were run against one empty `TMPDIR`, which held 142 entries
afterwards. ObjectStoreTests on its own left the same 142, so CoreTests and
SyncTests leak nothing and every entry came from the object-store suite:

| Entries | What | Why |
|---|---|---|
| 95, the rest | Sync server root directories, empty or holding `default.tess`, `partition.tess` and similar | The test `SyncServer` made a directory with `make_temp_dir()` and never removed it |
| 40 | A `TestFile` directory holding a realm | `TestFile::persist()` keeps the file on purpose, for tests that reopen it, and nothing removed it later |
| 6 | `file-manager` directories | Left by sync-manager tests |
| 1 | An empty directory | A static in `sync/sync_manager.cpp` made a temporary directory at program start, before `main`, and nothing used it |

The last one was found because, once the rest were fixed, exactly one empty
directory remained after every run. A debugger break on `mkdtemp` placed it in
a global initializer.

## What changed

- `SyncServer` removes its root directory when it is destroyed, if it made it.
- The object-store test `main` makes one directory for the run, points
  `TMPDIR` (`TMP` and `TEMP` on Windows) into it, and removes it when the run
  ends. A persisted `TestFile`, and anything else a test keeps, goes with it.
  Set `TESSERA_KEEP_TEST_FILES` to keep the directory; the run then prints
  where it is.
- The unused static is gone.

After this, a full ObjectStoreTests run leaves 0 entries. The CI step now
fails if that stops being true, because the leak went unnoticed for months
once the fresh `TMPDIR` hid it.
