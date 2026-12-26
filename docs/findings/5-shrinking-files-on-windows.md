# Shrinking files on Windows

Date: 2026-12-26
Task: 0.10.0, closing what 0.9.0 left open about the size of the server's files
Status: done

`DB::compact()` writes the data to a new file and puts that in the place of the
original. A comment inherited from realm-core said that this is not crash safe on
Windows, so the server did not shrink its files there.

## What was wrong

The comment was right about the code of that time, and pointed to an issue in a
repository that is not maintained any more. Of the steps, all but one were as safe
on Windows as elsewhere: The new file is synced before it replaces the original,
and nothing else can open the database in between.

The one was `File::move()`. It makes no promise about a crash on Windows, and does
not say when the new name is on the disk. `File::replace()` uses `MoveFileEx` with
`MOVEFILE_WRITE_THROUGH`, and does not allow it to copy. That is a rename, which
NTFS records in its log as a whole, so a crash leaves the one file or the other.
Microsoft's documentation of the function does not promise it; that metadata
changes such as a rename are atomic on NTFS is said by
[one of its developers](https://learn.microsoft.com/en-us/archive/blogs/adioltean/how-to-do-atomic-writes-in-a-file).
On FAT and network drives, there is no such promise.

`Shared_CompactKilled` kills a process that writes and compacts all the time, on
every platform that can start one. That shows what happens when the process ends.
It cannot show what happens when the power fails.

## What the test found instead

It failed on Linux at once. The file that `compact()` writes ends with a footer
that says where the data is, and that is moved to the header when the file is
opened, in two steps with a sync between them. If the process ended between the
two, the next one to open the file found the first step done, and an assertion
said that this cannot be.

Opening the file does the right thing without the assertion: It uses the footer
and does both steps again. So a release build was not affected, unless it was
built with `TESSERA_ENABLE_ASSERTIONS`. A debug build could not open the file any
more.

## Two more differences

- The new file had the permissions that new files in the directory get, not those
  of the original. It now gets a copy of the original's access control list before
  anything is written to it.
- Windows does not replace a file that a program has open. A backup or a virus
  scanner can do that at the wrong moment. `compact()` then throws, removes the new
  file and leaves the original as it was. The server logs a warning, goes on with
  the original, and tries again the next time it opens the file.
