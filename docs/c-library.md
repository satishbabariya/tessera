# Tessera for other languages

This folder has Tessera as a library that every language that can call C can use, such as
Python, Go, Rust, C#, Ruby or Dart. There is nothing to compile, and nothing else has to be
installed.

    lib, bin     the library: lib/libtessera-c.so on Linux, lib/libtessera-c.dylib on macOS,
                 and bin\tessera-c.dll on Windows
    include      its header, tessera/tessera.h, which describes every function
    examples     a to-do list in C and in Python, and a web page with two phones
    bin          a sync server, tessera-sync-server, and tessera-token, which makes the
                 access tokens that clients need

It works on

* Linux on 64-bit PCs (`linux-x64`) and 64-bit ARM (`linux-arm64`), with glibc 2.28 or later,
  such as Debian 10, Ubuntu 20.04, Red Hat Enterprise Linux 8, Amazon Linux 2023, or anything
  newer. That leaves out Alpine Linux.
* Macs with Apple silicon (`macos-arm64`) and macOS 14 or later
* 64-bit Windows 10, Windows Server 2016 or later (`windows-x64`), for 64-bit programs

C++ programs are better served by Tessera's C++ interface, which you have to build:
https://github.com/satishbabariya/tessera/blob/main/docs/getting-started.md

## Before you start

On Linux there is nothing to do. On macOS and Windows, the files are not signed by a
developer that the system knows. If you downloaded them with a browser, the system can
refuse to open them. To check your download, compare its SHA-256 checksum with the one in the
`.sha256` file next to it on the release page: `shasum -a 256` shows it on macOS, and
`Get-FileHash` on Windows. Then say that you trust the files, in this folder. On macOS:

```sh
xattr -dr com.apple.quarantine .
```

And in PowerShell on Windows:

```powershell
Get-ChildItem -Recurse | Unblock-File
```

## See it work

With Python 3.8 or later, in this folder:

```sh
python3 examples/shopping-list-web/demo.py .
```

On Windows, the command is `python` instead of `python3`. It opens a page with two phones that
share a shopping list. Take them offline, change the list on both, and go online again: they
agree, and no change is lost. Ctrl+C stops it and removes its files.

## Use it from your language

Load the library by its full path, and declare the functions that you need, as the header
describes them. `examples/c-interface/tasks.py` does that with what Python comes with, in a
way that other languages can copy. Run it with the library and a file for the data. On macOS
that is:

```sh
python3 examples/c-interface/tasks.py lib/libtessera-c.dylib tasks.tess
```

The rules for errors, memory, threads and sync are here:
https://github.com/satishbabariya/tessera/blob/main/docs/c-interface.md

## Use it from C

With CMake, set `CMAKE_PREFIX_PATH` to this folder, and then:

```cmake
find_package(Tessera 1.0 REQUIRED)
target_link_libraries(myapp PRIVATE Tessera::C)
```

Or with pkg-config, on Linux and macOS:

```sh
export PKG_CONFIG_PATH="$PWD/lib/pkgconfig"
cc examples/c-interface/tasks.c -o tasks $(pkg-config --cflags --libs tessera-c) -Wl,-rpath,"$PWD/lib"
./tasks tasks.tess
```

On Windows, a program finds `tessera-c.dll` if it is in the same folder as the program.

## Give it to others

Your program needs only the library, and the licenses in the `licenses` folder. Of the
files in `lib`, take the one that the others are links to, and give it the name that your
program looks for: `libtessera-c.so.1` or `libtessera-c.1.dylib` if it was linked with it.

A later 1.x version can take its place without compiling your program again.

The server is here so that you can try sync. How to run one for other people is in
https://github.com/satishbabariya/tessera#self-hosting, and there is a download with only
the server.

The changelog, the source code and the rest of the documentation are at
https://github.com/satishbabariya/tessera.
