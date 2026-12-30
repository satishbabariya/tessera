# What the phones had to say

Date: 2026-12-30
Task: run the tests on Android and iOS, where CI only compiled Tessera
Status: done. All three suites run on both every night

Android and iOS were compiled every night and never run. On 2026-12-30 the three test
suites ran on both for the first time, in an x86-64 Android emulator and in an iOS
simulator. They found three bugs in Tessera.

## Two threads could end an Android app

`ALooperScheduler` makes the pipe that wakes up its thread when it is first used. It noted
that this was done before it had done it. When a second thread used the scheduler in
between, it wrote to file descriptor -1, and the exception for that ended the process.

A commit and a change notification are enough: each comes from its own thread. The object
store suite hit it once in its first complete run. With a stand-in for Android's looper on
Linux, two threads that start at the same time hit it in more than half of 20,000 rounds,
and never since the pipe is made under `std::call_once`.

The looper's callback had a similar hole. When it ran while another thread destroyed the
scheduler, `shared_from_this()` threw, where the code expected an empty pointer. This was
found by reading, and no test shows it.

## TLS errors had no name with a new OpenSSL

OpenSSL 3.4.0 also puts `errno` on its own error queue when a write fails, packed with
where it came from. 3.3.0 does not. Tessera took the whole number for `errno`, so a
connection that the other side had closed was "Unknown error -2147483616" and not
`broken_pipe`. This is not about Android: that build only has a newer OpenSSL (3.5) than
the others in CI. The same tests fail on Linux when they run with 3.5.

## A server in an iOS app could not load its key

Loading an RSA key was "unreachable code" on everything from Apple except macOS, because
`SecItemImport()` is only there. A server that checks access tokens ended the process. The
tests knew: they were compiled out. `SecKeyCreateWithData()` is on all of them, but takes
only the innermost part of what is in a PEM file, so Tessera unwraps it.

A server on iOS still cannot use TLS. It refuses a certificate with
`ENOTSUP`, because that code is written for a macOS keychain. The tests of it are off.

## What was not a bug

* 1,005 errors in the first Android run were "Permission denied" for named pipes. SELinux
  lets an app make them in its own directory, but not a program that `adb` starts. The
  nightly job turns that off in the emulator.
* Two tests took every Linux without glibc for one with musl. Android has its own library.

## What this does not cover

Nothing runs on a phone. The emulator is x86-64, and the arm64-v8a build is only compiled.
The simulator uses the Mac's kernel and file system.
