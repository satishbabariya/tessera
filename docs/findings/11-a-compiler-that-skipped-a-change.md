# A compiler that skipped a change

Date: 2026-12-30
Task: make a server for Windows that can be downloaded
Status: avoided with a compiler switch. All tests run in an optimized Windows build now

The first run of the packaged Windows server failed one check: four clients that change
the same 20 values ended with different data. It happened in every run. On Linux, about
2,000 runs of the same check found nothing.

## What was wrong

To merge, Tessera lists which instructions touch which object
(`ChangesetIndex::add_changeset()`). In an optimized build with MSVC 14.52, the loop over
the instructions added the one before the current one. The first was added twice and the
last never. An instruction that is not in the list is not merged. Creating an object and
setting its value are two instructions, so the value was the one that was missing.

The machine code shows it. The compiler keeps the iterator twice: in `rdi` to read the
instruction, and in `rbx` to pass it on. This is the end of the loop:

```
mov  rbx,rdi     ; the copy to pass on, taken too early
xor  r15d,r15d
add  rdi,78h     ; go to the next instruction
```

The source has no undefined behavior that would allow this, as far as we can tell: the
loop is an ordinary `for` with an iterator, passed by value. The sanitizers have nothing
to say about it.

| Build of `changeset_index.cpp` | Merge tests |
|---|---|
| `/O2` | 37 of 104 fail |
| `/O2 /Ob1` | 37 of 104 fail |
| `/O1` | pass |
| `/O2 /d2SSAOptimizer-` | pass |
| `/O2`, with optimization off for `add_changeset()` only | pass |

Whether the bug also hit something outside merging is not known: the other tests did not
run in an optimized Windows build without the switch.

## Others have seen this optimizer fail

- Unreal Engine [stopped using MSVC 14.51](https://speedrun.ci/en/blog/last-week-in-unreal-sep-28-oct-4-2026)
  because of memory corruption.
- Qt 5 [reads a null pointer](https://github.com/espotek-org/Labrador/issues/456) in
  `QMap::upperBound()` when built with 14.51.

The same switch helped both. These may be different bugs in the same optimizer.

## What we do

- `CMakeLists.txt` sets `/d2SSAOptimizer-` for MSVC 14.51 and later. It is for everything
  and not for one file, because nobody would notice the next loop. Microsoft does not
  document the switch. We know of no version with a fix.
- The Windows server's OpenSSL and zlib are built with it too.
- The workflow `windows server` runs all three test suites in an optimized build, on every
  pull request. `build.yml` tests Windows without optimization, which is why nobody saw
  this.

## If you use Tessera on Windows

The switch does not apply to your own code. If you build that with MSVC 14.51 or later,
think about setting it there too. Versions before 14.51 are not tested here.

If clients have synchronized with an optimized build from before this fix, their data can
differ from the server's, and stays so. Reset them: see
[7-a-client-that-gets-itself-unstuck.md](7-a-client-that-gets-itself-unstuck.md).
