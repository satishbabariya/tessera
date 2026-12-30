# Building Tessera

This file explains how to build, test and install Tessera.

## Prerequisites

CMake 3.25 or newer, a C++20 compiler (GCC 13+ or Clang 18+ on Linux, Apple
clang on macOS, MSVC on Windows), and a build tool such as Ninja. OpenSSL 3 and
zlib come from the environment through `find_package`; the library downloads
nothing at configure time. The object-store tests need libuv on Linux and
Windows: install it, or CMake fetches libuv from GitHub when it finds no system
copy, which needs network access (`-DTESSERA_FETCH_MISSING_DEPENDENCIES=OFF`
makes a missing libuv an error instead).

The test suites use Catch2, which is a git submodule:

    git submodule update --init --recursive

Without it the library still builds and the tests are skipped with a warning.

### Linux (Ubuntu 24.04)

This is what CI installs:

    sudo apt-get install build-essential gcc-13 g++-13 clang-18 cmake ninja-build \
        libssl-dev zlib1g-dev libcurl4-openssl-dev libuv1-dev

### macOS

Xcode's command-line tools provide Apple clang. With Homebrew:

    brew install cmake ninja

### Windows

Visual Studio with the C++ workload, and vcpkg for the two dependencies. This
is what the Windows job of every pull request does:

    vcpkg install zlib:x64-windows openssl:x64-windows
    cmake -B build -DCMAKE_TOOLCHAIN_FILE="%VCPKG_INSTALLATION_ROOT%/scripts/buildsystems/vcpkg.cmake" ^
          -DVCPKG_TARGET_TRIPLET=x64-windows
    cmake --build build --config Debug --parallel

    ctest --test-dir build -C Debug

With the Visual Studio generator the test executables are in
`build/test/Debug/` and `build/test/object-store/Debug/`.

## Configure, build and test

On Linux and macOS:

    cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
    cmake --build build --parallel
    ctest --test-dir build

`ctest` runs the three suites: `tessera-tests` (the storage engine),
`tessera-sync-tests` and `tessera-object-store-tests`. On macOS they are built
as `.app` bundles; `tools/verify/test-binary.sh <build-dir> <name>` prints the
path to the executable on any platform. Each suite can be run directly, which
is how CI runs them:

    TMPDIR="$(mktemp -d)/" "$(tools/verify/test-binary.sh build tessera-tests)"

Use a fresh `TMPDIR`: some tests slow down by orders of magnitude in a
temporary directory that has grown large.

## Running a subset of the tests

The core and sync suites take no flags; environment variables customise the
run instead. For example, here is how to run only the `Foo` test and those whose
names start with `Bar`, then how to run all tests whose names start with `Foo`,
except `Foo2` and those whose names end with an `X`:

    UNITTEST_FILTER="Foo Bar*" ./tessera-tests
    UNITTEST_FILTER="Foo* - Foo2 *X" ./tessera-tests

These are the available variables:

 - `UNITTEST_FILTER` can be used to exclude one or more tests from a particular
   run. For more information about the syntax, see the documentation of
   `tessera::test_util::unit_test::create_wildcard_filter()` in
   `test/util/unit_test.hpp`.

 - Set `UNITTEST_PROGRESS` to a non-empty value to enable reporting of progress
   (write the name of each test as it is executed).

 - If you set `UNITTEST_SHUFFLE` to a non-empty value, the tests will be
   executed in a random order. This requires, of course, that all executed tests
   are independent of each other. This is the default when testing with more
   than one thread, since the testing is non-deterministic anyway.

 - You may set `UNITTEST_RANDOM_SEED` to some unsigned integer
   (at least 32 bits will be accepted). If you specify `random`, or don't
   specify a value for this environment variable, the global
   pseudorandom number generator will be seeded with a non-deterministic value
   (one that generally will be different in each successive run). If you specify
   an integer, it will be seeded with that integer.

 - Set `UNITTEST_REPEAT` to the number of times you want to execute the tests
   selected by the filter. It defaults to 1.

 - Set `UNITTEST_THREADS` to the number of test threads to use. The default
   is to use the number of cores. Using more than one thread requires that
   all executed tests are thread-safe and independent of each other or are
   tagged with `NONCONCURRENT_TEST`.

 - Set `UNITTEST_KEEP_FILES` to a non-empty value to disable automatic removal
   of test files.

 - Set `UNITTEST_XML` to a non-empty value to dump the test results to a JUnit
   XML file. For details, see
   `tessera::test_util::unit_test::create_junit_reporter()` in
   `test/util/unit_test.hpp`.

 - Set `UNITTEST_LOG_LEVEL` to adjust the log level threshold for custom intra
   test logging. Valid values are `all`, `trace`, `debug`, `info`, `warn`,
   `error`, `fatal`, `off`. The default threshold is `off` meaning that nothing
   is logged.

 - Set `UNITTEST_LOG_TO_FILES` to a non-empty value to redirect log messages
   (including progress messages) to log files. One log file will be created per
   test thread (`UNITTEST_THREADS`). The files will be named
   `test_logs_%1/thread_%2_.log` where `%1` is a timestamp and `%2` is the test
   thread number.

 - Set `UNITTEST_ABORT_ON_FAILURE` to a non-empty value to termination of the
   testing process as soon as a check fails or an unexpected exception is thrown
   in a test.

The object-store suite uses Catch2's own command line, for example
`tessera-object-store-tests "[sync]"`. It removes every file it creates unless
`TESSERA_KEEP_TEST_FILES` is set.

## Cross-compiling

### Android

Sync and encryption need OpenSSL, which the NDK does not ship, so build it
first. This is what the nightly `compile android` job does, for arm64-v8a:

    export PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
    cd openssl-3.5.10      # from a release tarball whose SHA-256 you checked
    ./Configure android-arm64 -D__ANDROID_API__=24 no-shared no-tests no-docs no-apps \
        --prefix="$HOME/openssl-android" --libdir=lib
    make -j build_libs && make install_dev
    cd -

    cmake -B build -DCMAKE_BUILD_TYPE=Release -DTESSERA_NO_TESTS=ON \
          -DTESSERA_ENABLE_SYNC=ON -DTESSERA_ENABLE_ENCRYPTION=ON \
          -DOPENSSL_ROOT_DIR="$HOME/openssl-android" -DOPENSSL_USE_STATIC_LIBS=TRUE \
          -DCMAKE_FIND_ROOT_PATH="$HOME/openssl-android" \
          -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" \
          -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24
    cmake --build build --parallel --target Storage Sync SyncServer ObjectStore QueryParser

`CMAKE_FIND_ROOT_PATH` is needed as well as `OPENSSL_ROOT_DIR`: the NDK's
toolchain file only lets `find_package` search the sysroot and the find root
path, so without it OpenSSL is not found. Other ABIs take the matching
OpenSSL target (`android-arm`, `android-x86`, `android-x86_64`). To build
without OpenSSL, pass `-DTESSERA_ENABLE_SYNC=OFF -DTESSERA_ENABLE_ENCRYPTION=OFF`
and build only `Storage`.

To run the tests, leave out `-DTESSERA_NO_TESTS=ON`, build the targets `CoreTests`,
`SyncTests` and `ObjectStoreTests`, and connect a device or start an emulator with the
same ABI. The tests make named pipes, which only apps may do as long as SELinux is
enforcing, so the emulator needs an image that has `su`, such as `aosp_atd`:

    adb shell su 0 setenforce 0
    tools/run-on-android.sh build/test/tessera-tests
    tools/run-on-android.sh build/test/tessera-sync-tests
    tools/run-on-android.sh build/test/object-store/tessera-object-store-tests

### iOS

    cmake -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DTESSERA_NO_TESTS=ON
    cmake --build build-ios --target Storage --parallel

`tools/cross_compile.sh` wraps this for packaging; run it with no arguments
for its options.

To run the tests in a simulator, on a Mac with Apple silicon:

    cmake -B build-sim -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_SYSTEM_NAME=iOS \
          -DCMAKE_OSX_SYSROOT=iphonesimulator -DCMAKE_OSX_ARCHITECTURES=arm64
    cmake --build build-sim --target CoreTests SyncTests ObjectStoreTests
    tools/run-in-simulator.sh build-sim/test/tessera-tests.app
    tools/run-in-simulator.sh build-sim/test/tessera-sync-tests.app
    tools/run-in-simulator.sh build-sim/test/object-store/tessera-object-store-tests.app

### Web (WASM)

With [Emscripten](https://emscripten.org) 7.0.5 or later on the path:

    emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release -DTESSERA_ENABLE_ASSERTIONS=ON
    cmake --build build-wasm --parallel --target CoreTests ObjectStoreTests
    tools/verify/web-tests.sh build-wasm

The last command runs the tests in Chrome or Chromium. Given a native build as well, it
also starts the server from that build, and syncs two clients in the page through it:

    tools/verify/web-tests.sh build-wasm build

To run some of the tests:

    UNITTEST_FILTER="Table_*" tools/run-in-browser.mjs build-wasm/test/tessera-tests.js

A web build has no threads and no asynchronous writes, and a database is only in
memory. See [the finding](docs/findings/9-a-web-build-that-had-never-run.md).

## Install

    cmake --install build --prefix /your/prefix

This installs the headers under `include/tessera/` (and `include/tessera.hpp`),
the static libraries (`libtessera`, `libtessera-sync`, `libtessera-server`,
`libtessera-object-store`, `libtessera-parser`, `libtessera-merge`), the shared
library for C and other languages (`libtessera-c`, see
[docs/c-interface.md](docs/c-interface.md)), the command-line tools, and a CMake
package. `tessera-sync-server` and
`tessera-token` are among the tools except on Windows and in a
`TESSERA_BUILD_LIB_ONLY` build; `tessera-token` also needs OpenSSL or Apple's
crypto. A consumer writes

    find_package(Tessera REQUIRED)
    target_link_libraries(app PRIVATE Tessera::ObjectStore)

Debug builds append `-dbg` to library and program names, except for
`libtessera-c`.
`tools/verify/consumer-smoke-test.sh` builds a program against the installed
package on every pull request. Which headers make up the public API is listed
in `tools/api-entry-points.txt`; see the README for what that does and does not
promise.

## Memory debugging

Tessera can write uninitialised bytes into a database file. That is not an
error, but Valgrind reports it. Configure with
`-DTESSERA_ENABLE_ALLOC_SET_ZERO=ON` to zero every allocation and silence those
reports.

The nightly run builds and tests under AddressSanitizer, UndefinedBehaviorSanitizer
and ThreadSanitizer; see `.github/workflows/nightly.yml` for the flags.

## Measuring test coverage

Configure with `-DTESSERA_COVERAGE=ON`, run the suites, then use gcovr or lcov,
or run `tools/coverage.sh`.
