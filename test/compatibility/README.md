# Working with older versions

[docs/stability.md](../../docs/stability.md) promises that a new version works with the
files, clients, servers and programs of older ones. Two things here check it.

**`app.cpp`** is an application that uses only what the package installs.
`tools/verify/works-with-older-version.sh` builds it with an older version and with this
one, every night, and lets them work with each other.

**`../resources/from_<version>_*`** are files that the version in their name made.
`../test_compatibility.cpp` opens them, with every change on
Linux, macOS and Windows, and every night on Android and iOS.
`make-files.sh` made them, with `app.cpp`:

| | |
|---|---|
| `client.bin` | a synchronized client's file, with changes that were not uploaded |
| `server.bin` | the server's file, with changes from another client that the first one does not have |
| `encrypted.bin` | an encrypted file without synchronization |
| `*.json` | what is in them |
| `merged.txt` | some numbers about the data after the two were synchronized: the id of each object, its `int` and `counter`, and the sizes of its four collections |

**Never make them again.** Add new ones when a version changes a file format, so that the
last version with the old format and the first one with the new format are both there. If a
test fails, the change breaks what people have. Find another way, or wait for 2.0.
