# Fuzzing what the sync server reads

| Target | Feeds |
|---|---|
| `fuzz_server_upload` | Two concurrent changesets, from different clients, to the server's integration code: parsing, transform, application and re-encoding |
| `fuzz_messages` | The HTTP request and response parsers, the WebSocket frame reader, and the client's and server's sync protocol parsers |

Each target is an ordinary program, built with the tests on every platform.
`ctest` runs it on its seeds, which it generates, and which must be accepted.

    cmake -B build -G Ninja -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined"
    cmake --build build --target fuzz_messages
    cd build/test/fuzz_sync
    ./fuzz_messages                      # run the seeds
    ./fuzz_messages --mutate 100000 7    # random mutations of them, seeded with 7
    ./fuzz_messages FILE...              # replay inputs
    ./fuzz_messages --write-seeds DIR    # write a starting corpus

`--mutate` needs nothing but the compiler. If it crashes, the input is in
`$TMPDIR/fuzz_messages.last`.

With clang and `-DTESSERA_LIBFUZZER=ON` there is also `fuzz_messages-libfuzzer`,
which is guided by coverage and finds more. The nightly run gives each target
ten minutes. When it fails it prints the input in base64; decode it to a file and
replay that.

A crash, a sanitizer report, an escaped exception or an allocation far larger
than the input is a bug. So is refusing a seed. Refusing anything else is not.
