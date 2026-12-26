# Locks that outlive a process

Date: 2026-12-26
Task: 0.10.0, a nightly run that did not end
Status: done

`CoreTests` under AddressSanitizer ran for 100 minutes instead of 10 on the release
commit of 0.10.0, before the release was published. The log did not say which test
it was. Twelve runners then ran the suites over and over, with a script that prints
all stacks after 20 minutes. Two of the six for `CoreTests` stopped in
`Shared_CompactKilled`, both in `DB::open()`, waiting for the control mutex.

## The lock file is not always initialized again

`DB::open()` initializes the lock file if it gets an exclusive lock on it, which
means that nobody else has it open. After a process was killed and waited for, that
looks certain. It is not. A `flock()` belongs to the open file, and a memory map
keeps the file open. Whatever reads `/proc/<pid>/smaps`, `cmdline` or the like holds
on to the memory of the process for that time, and so to its locks, also after the
process has gone.

Two loops that read `smaps` of the processes that the test starts make it fail in
the first run. Without them, it passed 13,000 kills. The test now holds a shared
lock on the lock file itself in every second round, which does the same every time,
on every platform.

## What went wrong then

- **It waited for ever.** `RobustMutex::is_valid()` tries to lock the mutex. If the
  owner has died, that succeeds with `EOWNERDEAD`, and the function returned without
  unlocking. The `lock()` that follows waited for its own thread. A comment
  inherited from realm-core described this, and said that it cannot be fixed because
  the next `lock()` has to learn about the death. Nobody needs that: the only caller
  ignores it. The same happens without any late locks if yet another process still
  has the file open.
- **It used the wrong versions.** The lock file says where the newest version is in
  the database file. `compact()` replaces the database file first and the version
  after that. With the first problem fixed, a process killed in between left a lock
  file that described the old file, and the test failed in nearly every run with
  `Assertion failed: has_refs()`. A release build has no such assertion there.
  `SharedInfo::replacing_file` now marks that time. Who finds it set while holding
  the control mutex knows that the process has died, and waits until the lock file
  can be initialized again. After 30 seconds, it throws `IncompatibleLockFile`.

The mark uses a byte that was not used, so the layout has the same version. An older
version that has the file open at the same time ignores it.

## Two tests that relied on a fast machine

The same runs showed two tests of the server's history that failed or waited for
ever on a slow machine. The server waits after each compaction for ten times as long
as it took. `HistoryCompaction_ShrinkFile` and `HistoryCompaction_ExpiredClient`
expected the next one before the test ends. The latter also let 20 days pass on its
clock while the server could still be busy with work from before.
