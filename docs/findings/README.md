# Findings

What was actually true, as opposed to what the code, its names, or its
documentation claimed. Each document records something discovered during the
fork, with the evidence, so it need not be rediscovered.

Read these before changing the area they describe.

## Start here

| | |
|---|---|
| [0a-thesis-validation.md](0a-thesis-validation.md) | **The bundled sync server works.** 461 tests pass against it. This is the finding the whole project rests on: it made Phase 1 a revival rather than a greenfield build |
| [0b-sanitizers-clean.md](0b-sanitizers-clean.md) | ASan, UBSan and TSan are clean over CoreTests and SyncTests. The first hard evidence for the "high-quality engine" claim, and the baseline Phase 1 will be measured against |

## Before touching sync

| | |
|---|---|
| [0b-protocol-spec-drift.md](0b-protocol-spec-drift.md) | `doc/protocol.md` documents version 1; the code implements 14. Smaller than it sounds: 12 messages are documented and implemented, 7 are obsolete, **0 need writing** |
| [0a-flx-deferred.md](0a-flx-deferred.md) | Why FLX was not removed. ~394 references woven through the session lifecycle, and `test_client_reset.cpp` alone holds 76 |
| [0a-i1-i2-flx-boundary.md](0a-i1-i2-flx-boundary.md) | Core replication is entirely FLX-free; `client_reset` is protocol, not FLX. Bounds the blast radius of removing it |
| [2-asymmetric-tables-and-flx-leftovers.md](2-asymmetric-tables-and-flx-leftovers.md) | **Asymmetric tables work over partition-based sync**: they were refused only because Atlas ingested them only under FLX. The rest of FLX's public API (a validation mode, four error codes, three hook events, `query_version`) is gone |
| [3-a-length-the-peer-chose.md](3-a-length-the-peer-chose.md) | **Anyone who could connect could overflow a heap buffer in the server.** A chunked request named its own size and nothing checked it against the buffer. The existing test used a mocked socket that ignored the size |
| [3-a-changeset-the-server-believed.md](3-a-changeset-the-server-believed.md) | **One client's upload could stop the whole server**, or corrupt its memory in Release, where the assertions guarding eighteen casts are off. Found by the first fuzzer to feed the server anything; both targets now run nightly |
| [3-one-file-by-several-names.md](3-one-file-by-several-names.md) | **A client could stop the server with the path it asked for**: a spelling of an open database it did not recognise, a name too long, or a damaged file |
| [3-tokens-in-the-log.md](3-tokens-in-the-log.md) | **The server logged the credential it was checking**, at the default level when a proxy stripped `Upgrade`. The wire serializer doubled as the log format, so an unauthenticated `CONNECT` could also abort a server logging at `debug` |
| [1-token-user.md](1-token-user.md) | **The object store has a usable user**: `TokenUser`, with token refresh, expiry and client-reset file actions. Its tests are the first object-store tests against a server that checks tokens, and found that a token expiring mid-connection stopped sync for good |
| [1-protocol-v1.md](1-protocol-v1.md) | **The protocol restarts at version 1**, and `docs/protocol.md` now matches the code. The old spec was wrong about version 14 too: the handshake, BIND's token, PING/PONG and a JSON_ERROR key |
| [1-flx-removed.md](1-flx-removed.md) | **FLX is removed.** What went, what was deliberately left (protocol codes, asymmetric tables, progress fields), and three metadata-schema tests that nearly went with it because they lived in the subscription store's test file |
| [0b-base64-empty-input.md](0b-base64-empty-input.md) | `base64_decode("")` aborted the process, and `AccessToken::parse("")` with it. Unreachable only because nothing authenticates; a remote abort the moment something does |
| [0b-tokens-without-tests.md](0b-tokens-without-tests.md) | Fourteen access-token fixtures, six unused, and three tests that all assert nothing goes wrong. A suite that only asserts acceptance cannot tell a system that accepts the right things from one that accepts everything |
| [0b-client-terminates-on-errors.md](0b-client-terminates-on-errors.md) | Twelve protocol errors aborted the client, including the two a server sends to reject a bind. A client could not survive being told its authentication failed |
| [0b-auth-belongs-at-the-handshake.md](0b-auth-belongs-at-the-handshake.md) | The client has always sent a token, as `?baas_at=` on the WebSocket handshake. Upstream moved authentication out of BIND deliberately in 2022. Read this before adding a check to BIND |
| [0b-both-ends-of-the-token.md](0b-both-ends-of-the-token.md) | The client sends an empty token because the server ignores it, and the server ignores it because nothing sends one. Each end justified by the other |
| [0b-server-has-no-auth.md](0b-server-has-no-auth.md) | The sync server accepts a token on every bind, logs it, and never looks at it. 761 lines of access control that nothing calls. Read this before making the server installable |
| [0b-keyless-still-demanded-a-token.md](0b-keyless-still-demanded-a-token.md) | **A server with no public key refused every connection.** Keyless-ness was detected from a parse result, so it was unreachable for a client sending `?baas_at=` empty -- what a client does while its token is refreshing. `ObjectStoreTests` hung on all five platforms until the 60-minute timeout |
| [0b-is-admin-was-inverted.md](0b-is-admin-was-inverted.md) | **`is_admin` returned true for a download-only token.** It treated the *absence* of a path scope as a privilege, so seven of eight fixtures were administrators and a scoped token with upload rights was not. Never called by anything; now deleted |
| [0b-expiry-stops-at-the-handshake.md](0b-expiry-stops-at-the-handshake.md) | **A token expired and the session kept its privileges.** Expiry was checked once, at the WebSocket upgrade, and never again; `AccessControl::can` takes no clock and the server never emitted `token_expired` anywhere. Sessions multiplex, so a lapsed connection could still bind new ones |
| [0b-self-hostable.md](0b-self-hostable.md) | The README promised a self-hostable sync server. The package exports no server target, installs no server header, and there is no server executable. The server exists only inside the build tree |
| [0b-server-installability-cost.md](0b-server-installability-cost.md) | What it would actually take to ship the server: 36 include sites, one header not yet installed, and 761 lines of App Services authentication behind four call sites |
| [0b-private-by-directory-name.md](0b-private-by-directory-name.md) | **The server was kept out of the package by a directory called `noinst`.** Moving it meant choosing a public surface: three headers, not the ten it holds. The include that looked like it would force a utility header into the public API turned out to be unused |
| [0a-app-services.md](0a-app-services.md) | The identity and configuration model Phase 0a removed. Phase 1 must supply a replacement, not repoint a URL |
| [0b-merge-carve.md](0b-merge-carve.md) | How `tessera-merge` was separated, and how its central claim was false for a while |

## Before changing the build

| | |
|---|---|
| [0b-windows-invalid-filenames.md](0b-windows-invalid-filenames.md) | Twenty-one files with `<>` in their names made the repository uncloneable on Windows. The hygiene check looked for `.tess` artifacts; the test suite writes `.realm` ones |
| [0a-supply-chain.md](0a-supply-chain.md) | The vendor dependency ran four levels deep and reached downstream consumers. Also records the Android OpenSSL decision and how it resolved |
| [0b-test-resource-race.md](0b-test-resource-race.md) | Three test targets share one resources directory and copied into it concurrently. Invisible until a resource actually changed, because `copy_if_different` writes nothing when nothing differs |
| [0b-header-macro-visibility.md](0b-header-macro-visibility.md) | `RobustMutex::is_robust_on_this_platform` was false in every translation unit, including its own, while the implementation below it compiled full robust-mutex support. Five tests gated on it and none ran |
| [0a-toolchain-rot.md](0a-toolchain-rot.md) | The upstream tree did not compile on a 2026 toolchain. Also why Bison 3.8.2 is not a prerequisite |
| [0b-file-format.md](0b-file-format.md) | A format version is a position in a lineage, not a number. Four constants encoded it, each failing differently |
| [0b-header-tiers.md](0b-header-tiers.md) | The public API is 147 headers; 236 were installed. Why `impl/` is not private, and why the install set was not culled |

## Before running or trusting the tests

| | |
|---|---|
| [0b-format-rejection-untested.md](0b-format-rejection-untested.md) | The fork's central promise -- that Tessera opens no other format -- was asserted in two documents and tested nowhere. A missing test that something fails looks exactly like a passing suite |
| [0b-what-does-not-run.md](0b-what-does-not-run.md) | A count of every test that does not run: 31 disabled by `TEST_IF`, 10 inside `#if 0`, 0 never compiled. Before today the honest answer was that nobody knew |
| [0b-green-by-absence.md](0b-green-by-absence.md) | **Zero failures is not a pass.** Twice the merge stack read as healthy when it was stopped: once with no build matrix, once with cancelled runs. Both times a poll counted failures and absence counted as zero |
| [0b-a-check-a-contributor-cannot-fail.md](0b-a-check-a-contributor-cannot-fail.md) | **CONTRIBUTING.md documented the copyright check feeding itself its own output**, so it passed whatever it found -- delete ten notices and it reports `PASS: 550 intact`. CI always passed the literal 560. The wrong invocation was the one aimed at outside contributors, on the same page that says removing a notice gets a patch rejected |
| [0b-a-test-that-asked-the-internet.md](0b-a-test-that-asked-the-internet.md) | **A merge-gate test resolved `invalid.com`, a registered domain**, getting SERVFAIL in 0.2-10s (once 680.6s, failing) while asserting the `Host not found` that only NXDOMAIN produces. `host.invalid` is reserved by RFC 6761: 0.06-0.08s, five for five. The comment about the flakiness sat on the wrong suite and claimed an exclusion that never existed |
| [0b-where-the-ci-minutes-go.md](0b-where-the-ci-minutes-go.md) | **SyncTests passes on 4 and 8 threads, 3x faster, and stays at 1.** The step is 2.9 min of a 21-min job whose build is 13.6; two minutes is not worth a concurrency change to the merge gate on one platform's evidence. No compiler cache exists anywhere -- recorded as the next lever, with its tradeoff, rather than taken quietly. Also: this suite's check count varies 3.2x, traced to one test that checks once per socket read completion while moving 64 MiB -- so the count is the kernel's to decide, and pinning the random seed does not fix it |
| [0b-the-rename-scanned-only-source.md](0b-the-rename-scanned-only-source.md) | **The rename check scanned C++ and CMake; binaries are named in scripts.** Eighteen survivors across eight files -- a tool that could not run, a `.gitignore` that stopped ignoring the test binaries, a Windows manifest pointing at nothing. The new scan then passed three canaries because `grep` lacked `-E` |
| [0b-a-failure-that-was-not-counted.md](0b-a-failure-that-was-not-counted.md) | **The suite printed "All 1660 tests passed" and exited 0 with a failing test in it**, on two runs out of four at two threads. One thread's concurrent-phase counters -- checks *and* failures -- were discarded before being folded into the totals the exit status reads. CoreTests runs at two threads in the merge gate |
| [0b-a-hang-should-look-like-a-failure.md](0b-a-hang-should-look-like-a-failure.md) | **A timed-out job is reported as `cancelled`** -- the same word as a concurrency cancellation. A hanging `ObjectStoreTests` hid behind that for two hours. A *step*-level timeout reports `failure` instead; measured, then applied |
| [0b-hooks-nobody-runs.md](0b-hooks-nobody-runs.md) | **The `pre-push` hook rejected this repository.** Inherited from realm-sync, it whitelisted four `realm-sync` remotes and aborted on anything else -- every push, not just pushes to main. Nothing installed it, so it had never run once |
| [0b-uncompiled-test-file.md](0b-uncompiled-test-file.md) | `test_util_enum.cpp` was in no CMakeLists and had never run. A test file left out of the build does not fail, does not show as skipped, and does not break anything |
| [0b-a-load-test-that-never-built.md](0b-a-load-test-that-never-built.md) | **The load test could never have compiled.** It included a `load_tester.hpp` that exists nowhere in the repository or its history, and `CMakeLists.txt` never named it -- so the file that would have failed was never built. The fourth thing found in that state |
| [0b-copying-a-live-database.md](0b-copying-a-live-database.md) | **`cp -R` of a live data directory yields an openable snapshot.** Five copies taken a second apart under continuous write load all opened, none corrupt, each holding a prefix of the writes. Measured, because the engine's design only made it plausible |
| [0b-a-signature-nothing-could-produce.md](0b-a-signature-nothing-could-produce.md) | **`can_sign()` returned true for a key that could not sign.** The private-key half of `PKey` -- `load_private` and `sign` -- was declared and implemented by no shipping backend, so a caller who checked before signing got a link error. v0.3.0 could verify tokens and never issue one |
| [0b-a-number-that-named-nothing.md](0b-a-number-that-named-nothing.md) | **A check reported a subtraction instead of a name.** "expected 231, found 230" is true and useless: the check held both lists when it counted them, so finding which header took five CI runs and four wrong hypotheses. Replaced with a manifest -- whose canary then caught `comm` misreporting, because the lists were sorted in one locale and compared in another |
| [0b-the-apple-surface-came-from-one-header.md](0b-the-apple-surface-came-from-one-header.md) | **The macOS package's extra headers were not a platform difference.** One internal header, `sync/impl/sync_client.hpp`, dragged two Apple-only headers into the public surface; nothing installed included it. Removing it and its closure makes the surface identical on both platforms -- and fixes a package that could never be built for Emscripten |
| [0b-a-header-that-could-not-be-used.md](0b-a-header-that-could-not-be-used.md) | **A shipped public header with no include guard, no implementation, and no includers.** `audit_serializer.hpp` could not be included twice or linked against, and was the only reason a vendored nlohmann/json was published at `include/external/json/` -- into every consumer's include namespace. The check meant to catch that read one CMakeLists, not the tree |
| [0b-eighty-three-headers-nobody-was-told-about.md](0b-eighty-three-headers-nobody-was-told-about.md) | **Of 243 installed headers, a consumer could reach 160.** The other 83 were public API no public header mentioned. The last 22 were only findable once the entry points were written down at all -- nothing said what a consumer of `Merge`, `Sync` or `QueryParser` should include, so "is this reachable?" had no answer. 201 install now, all reachable |
| [2-test-temp-dirs.md](2-test-temp-dirs.md) | **The object-store suite no longer leaks temp directories.** It left 142 a run, mostly sync-server roots nothing removed. CI now fails if it leaves any |
| [0a-flaky-and-slow-tests.md](0a-flaky-and-slow-tests.md) | `reports DNS error` is network-flaky (0.011s to 680s across four runs). The suites leak temp directories, and a large `TMPDIR` degrades some tests 40,000x |
| [0b-certificate-expiry.md](0b-certificate-expiry.md) | The SSL tests' certificates were 57 days from expiry, and had lapsed five times before. The failure would have shown as a cluster of socket tests failing on every platform with no commit to blame |
| [4-a-key-array-shorter-than-its-elements.md](4-a-key-array-shorter-than-its-elements.md) | **One list in a `Mixed` property, and adding rows crashed.** `ArrayMixed` keeps a key only for elements up to the last that has one, and three functions assumed one for each. The existing tests put one object in the table |
| [4-what-the-server-can-forget.md](4-what-the-server-can-forget.md) | **What the server may remove from its history, and when**: which clients still need it, why it can stop half-way, and what the tests missed until the code was broken on purpose |
| [5-lists-that-keep-changing.md](5-lists-that-keep-changing.md) | **How to remove a list element from history without a trace**, although every later position counts it, and a cached message that would have made clients differ. Also: four kinds of conflicting changes did not merge correctly, with or without this, which 6-clients-that-ended-with-different-data.md is about |
| [5-moving-a-list-in-a-list.md](5-moving-a-list-in-a-list.md) | **Moving a nested list or dictionary freed it and kept a reference to it.** Swapping two elements was two calls of `set()`, and replacing a collection destroys it. In every version since 0.1.0 |
| [5-shrinking-files-on-windows.md](5-shrinking-files-on-windows.md) | **Compaction is crash safe on Windows now**: one rename was the reason it was not. The test that kills the process failed on Linux instead, where a debug build could not open the file any more |
| [5-locks-that-outlive-a-process.md](5-locks-that-outlive-a-process.md) | **A killed process can keep its file locks for a moment**, if something is reading its memory map. Then the lock file is not initialized again, and opening the file waited for ever, or used the versions of a file that compaction had replaced. A sanitizer run that did not end showed it |
| [6-clients-that-ended-with-different-data.md](6-clients-that-ended-with-different-data.md) | **Why conflicting changes to nested collections and embedded objects did not merge**: five merge rules, two instructions that were sent wrongly, and four storage bugs, found by thousands of random runs a minute without a network. Upgrade clients and servers together |
| [7-a-client-that-gets-itself-unstuck.md](7-a-client-that-gets-itself-unstuck.md) | **A stuck client resets itself and keeps its changes**: how it avoids making a change twice, what it cannot keep, and the server bug that made it ignore a client whose upload it had refused |
| [8-an-api-shaped-by-a-service-that-is-gone.md](8-an-api-shaped-by-a-service-that-is-gone.md) | **What the API still had only for App Services**: asking for the server's address, BSON partition values, errors in the form of HTTP responses, more than 60 error codes. Also a bug behind it, and why the TLS and proxy options stay |
| [8-a-protocol-with-one-meaning-per-field.md](8-a-protocol-with-one-meaning-per-field.md) | **What sync protocol version 2 left out**: fields that were always empty, a second error message that only another server sent, a token in the URL. Also what a peer does with something it does not know, and what stays although it looks unused |
| [9-a-web-build-that-had-never-run.md](9-a-web-build-that-had-never-run.md) | **CI compiled Tessera for the web, and no database could be opened there.** Seven problems that the first test run found, what a page cannot do, and how the tests run in Chrome |
| [10-what-the-phones-had-to-say.md](10-what-the-phones-had-to-say.md) | **The first test run on Android and iOS found three bugs**: two threads could end an Android app, TLS errors had no name with a new OpenSSL, and a server in an iOS app could not load its key. Also what an emulator and a simulator do not show |
| [11-a-compiler-that-skipped-a-change.md](11-a-compiler-that-skipped-a-change.md) | **Optimized Windows builds did not merge conflicting changes**, because of a bug in MSVC 14.51 and later. CI had only tested unoptimized ones. How it was found, the switch that avoids it, and what to do in your own code |
| [12-files-that-stop-growing.md](12-files-that-stop-growing.md) | **Why a server's file still grew with every change** after replaced changes were removed: empty entries, deletions of things that no client had any more, counters in embedded objects, and a memory limit that turned compaction off for more than 250,000 changing objects |
| [0a-include-hygiene.md](0a-include-hygiene.md) | An include can be unused by its host file and load-bearing for its consumers. Seven such dependencies have had to be made explicit |
| [0b-identity-strings.md](0b-identity-strings.md) | The rename renamed the code, not what the code says. The product name, the sync User-Agent, the HTTP Server header, a WebSocket subprotocol, five error categories and six tools' help text still said realm |
| [0b-report-it-to-whom.md](0b-report-it-to-whom.md) | **A crash told the user to report it to realm-core.** Shipped in v0.3.0; the rename check could not see it because it is a URL, not an identifier. The new check refuses Realm URLs in strings and keeps them in comments, and two versions of it passed against the defect before the canary caught them |
| [0b-rename-blind-spots.md](0b-rename-blind-spots.md) | What a code-identifier rename cannot see: message strings, a wire identifier, a Keychain item, a log-category API, and comments it turned into false claims |
| [0a-existing-documentation.md](0a-existing-documentation.md) | `doc/` was not cruft. It holds a 1,126-line protocol specification and the formal merge algebra |

## The pattern these share

Three failure modes recur across almost every document here, and they are worth
stating on their own because none of them is specific to this codebase.

**An inherited name describes history, not structure.** Six times, a label did
not match the code beneath it: the `REALM_APP_SERVICES` guard contained core sync
types; `audit.hpp` was a cross-platform interface with one platform-specific
implementation; `src/external/s2` is a downstream fork that calls into this
project; `upgrade_file_format` also upgraded history schemas; `impl/` is not
private; `protocol.hpp` held three plain integers the merge engine needed. Each
was found by reading the body or by a failing build. None by trusting the name.

**A check verifies what it was written to look for, and silently approves
everything else.** The vendor-host check searched URLs and missed a
vendor-owned CI action, then missed a git remote. The test gate covered one
suite, then one target, then one configuration, then ran against a stale binary.
The merge dependency check read `#include` directives while claiming build
independence. The consumer smoke test installed from a local build tree while
claiming a stranger could use the package. The rename check scanned code
identifiers and reported clean while the product name, the sync `User-Agent` and
a WebSocket subprotocol still said `realm`. And a check added *in response to all
of this* was first called `check-tests-compiled.sh`, which greps for a filename
in a `CMakeLists` -- it establishes that a file is visible to the build, not that
anything compiles it, and it was renamed before it merged. In every case the property being
asserted was *adjacent to* the property being inspected, and the defect lived in
the gap.

The practical consequence: **the checks you can run where you are cannot see the
conditions of somewhere else.** What found real defects was a foreign toolchain,
a fresh clone, and an unusual build configuration -- not better reasoning about
the tree from inside it.

**A stale result is indistinguishable from a fresh one.** This one cost more
time in a single day than the other two combined, in four different disguises.

`make` treats a source file that is not *newer* than its object as up to date,
and its timestamps have one-second granularity. An edit-build-test cycle fast
enough to land inside one second silently runs the previous binary. Four
measurements in this project were taken that way, including one that was written
into a pull request as evidence. Reproducible in eight lines:

    cmake -S . -B b -G "Unix Makefiles" && cmake --build b   # main returns 1
    python3 -c "open('src/main.cpp','w').write('int main(){return 7;}')"
    cmake --build b && ./b/app                               # still returns 1

`test/CMakeLists.txt` copies the certificate fixtures into the test bundle at
*build* time. Regenerating them and running the suite without rebuilding tests
the old certificates. That produced "SSL suite 21/21, sync suite 461/461" for
certificates that in fact broke five tests -- real numbers, measured against the
files the bundle already held.

GitHub does not create workflow runs for a pull request that cannot be merged,
and goes on displaying the checks from before the conflict. Two commits were
pushed to a branch and neither was ever built, while `gh pr checks` reported
everything green.

And a test that was never compiled reports exactly what a passing test reports:
nothing. `1662 tests passed` is the same sentence whether the 1663rd ran, was
switched off, or never existed.

The common shape is that freshness is not part of the result. A number, a green
tick and a passing suite all look the same regardless of what produced them, so
the question "is this measuring the thing I just changed?" has to be asked
separately every time -- and answered by evidence, not by having intended it.
