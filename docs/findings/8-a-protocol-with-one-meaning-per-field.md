# A protocol with one meaning per field

Date: 2026-12-30
Task: clean up the sync protocol before 1.0 promises to keep it
Status: done, as protocol version 2

Version 1 was realm-sync's protocol without flexible sync
([1-protocol-v1.md](1-protocol-v1.md)). It still had parts that no Tessera client or
server used. Someone who writes another client would have to implement those, or find
out that they do not matter.

## What went

- **Fields with only one value.** BIND had a user token that was always empty, and a
  flag for servers that are clients of another server. UPLOAD had the origin of each
  changeset, which was always zero.
- **A second error message.** The client understood `json_error` from App Services,
  which told it what to do. Tessera's server sent `error`, and the client works out
  what to do from the code. The client itself sent `json_error`. Now there is one
  `error`, the same in both directions.
- **Compensating writes.** App Services could undo a write that its rules forbid, and
  report it. Tessera's server refuses the upload.
- **25 error codes** that nothing sent. One of them, 102 for an unknown message, was
  documented, but the server sent 103.
- **The token in the URL**, where a proxy logs it. It is in the `Authorization`
  header, except where the client cannot set that.

## What a peer does with something unknown

This was not written down, and the two sides differed. The client refused a message
with bytes left over, and the server ignored them. Both refuse them now, so that a
field cannot be added by accident. Something new needs a new version, except for keys
in the JSON of LOG_MESSAGE, and error codes.

## What stayed

- **`<locked server version>` in UPLOAD** looks as unused as the others. The server
  stores it, and its history compaction respects it.
- **Two sizes and a flag for a compressed body.** One could be derived from the
  others, but nobody is misled by them.
- **The gaps in the error codes.** New numbers would make old logs say something else.
