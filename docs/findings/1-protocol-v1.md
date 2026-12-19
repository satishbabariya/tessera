# The sync protocol restarts at version 1, and its specification matches the code

Date: 2026-12-19
Task: Phase 1, the second item carried from Phase 0b
Status: done

This closes the work `0b-protocol-spec-drift.md` described under "What Phase 1
should actually do".

## The version decision

Tessera's sync protocol is **version 1**. It was upstream realm-sync's
version 14.

Starting again at 1 costs nothing, because the fork already broke wire
compatibility in Phase 0b when the WebSocket subprotocol prefix changed from
`com.mongodb.realm-sync#` to `io.tessera.sync#`. No realm-sync peer can
complete a handshake with a Tessera peer, so no version number Tessera picks
can mean anything to one. Keeping 14 would have implied a lineage of thirteen
earlier Tessera versions that never existed, five of them for flexible sync.

Both the client and the server now support exactly 1 to 1. The negotiation
code is kept unchanged: it already handles ranges, and the next version will
need it.

What version 1 is, upstream version by upstream version, is in the comment
above `get_current_protocol_version()` in `src/tessera/sync/protocol.hpp`.
In short: 2, 3, 4, 5, 7, 8, 10 (server LOG_MESSAGE) and 13 are in; 9, 11, 12
and 14 were flexible sync and are out; 6 (asymmetric tables) needed no wire
change.

## Code that only existed for old versions

With 1 as the oldest version the server accepts, three version gates in the
server could never be false, and were removed:

- `PBS_FLX_MIGRATION_PROTOCOL_VERSION` (8) chose between the old
  `io.tessera.sync/` prefix and `io.tessera.sync#`. The old prefix, and the
  server's acceptance of it, are gone. Nothing ever sent it: the client has
  only ever used `#`.
- `SERVER_LOG_PROTOCOL_VERSION` (10), checked in two places, made the server
  log locally instead of sending LOG_MESSAGE to clients older than 10.
- The same constant added an `X-Appservices-Request-Id` header to the
  handshake response for clients older than 10. LOG_MESSAGE's `co_id`
  replaced it, so the header is no longer sent.

One wire change rides along, while version 1 has never been released: the
handshake's token parameter is `access_token` rather than upstream's
`baas_at` (BaaS being the Atlas service it was named for). Client and server
changed together, so the tests cannot see it -- the same blind spot
`0b-protocol-spec-drift.md` describes for the prefix -- and it is safe for
the same reason the version restart is: no peer outside this tree exists.

## The specification

`docs/protocol.md` is now titled for version 1 and describes what the codec
and server actually do. Every message format was checked against
`protocol_codec.{hpp,cpp}`, and every behavioural claim that changed against
the client or server code that implements it.

Removed: the sections for the seven messages no peer parses, ALLOC (both
directions), STATE_REQUEST, STATE, CLIENT_VERSION_REQUEST, CLIENT_VERSION and
TRANSACT (both directions), and references to them from other sections.

Corrected, because the old text was wrong about version 14, not just about
version 1:

- **The handshake.** The spec showed `GET /realm-sync/<path>` with an
  `Authorization: Realm-Access-Token ...` header. The client actually connects
  to `<service path>?baas_at=<access token>`, and the server authenticates the
  connection there, before the WebSocket upgrade. It now also says what the
  server answers when it refuses: `400` for no common version, `401` for a
  bad or expired token.
- **BIND's token field.** The spec described a signed JSON document. The field
  has been empty since upstream moved the credential to the transport
  (realm-core #5151). The section now says so, and describes the
  authorisation the server does at BIND and UPLOAD instead.
- **PING and PONG** were documented without their `ping` and `pong` tokens.
- **JSON_ERROR from the server** documented `isRecoveryModeEnabled`; the codec
  reads `isRecoveryModeDisabled`. It also omitted which keys are required
  (the client rejects the message without them), the list of `action` values,
  the backoff keys, and `rejectedUpdates` for compensating writes.
- **JSON_ERROR from the client** said the connection closes after it. The
  client sends it after failing to integrate a download, then stops uploading
  in that session; the connection stays open.
- **The error code table** stopped at 234. It now runs to 236, drops 213
  (which no enum defines), and marks codes that version 1 does not use:
  113, 114, 226, 232, 234, 235 and 236 as flexible sync; 105, 207, 214 and 221
  as obsolete.

Added: a section on message framing, and one on version negotiation.

## Deliberately left

- **The flexible-sync and obsolete error codes still exist** in
  `ProtocolError`, `error_codes.h` and their client-side mappings. The
  specification says a version 1 server must not send them and that their
  numbers will not be reused. Removing them from the code changes a public C
  header and the client's error mapping, so it is separate work. *(Done in the
  next PR for the seven flexible-sync codes; the four obsolete ones stay.)*
- **TEST_COMMAND.** The client can still send a `test_command` message
  (`Session::send_test_command`), but the Tessera server does not parse it,
  and nothing in the tree calls it. It is not in the specification. It should
  be removed with the error codes. *(Done in the same follow-up.)*
- **The `is subserver` flag and `origin file ident`** stay in the message
  formats although version 1 has no way to allocate identifiers for
  subordinate clients. Removing them would change the message shapes for no
  gain, and they cost one integer each.

## Verification

Linux, clang-18, Debug:

- `tessera-sync-tests`: all 453 tests pass.
- `tessera-object-store-tests`: all 341 test cases pass.
