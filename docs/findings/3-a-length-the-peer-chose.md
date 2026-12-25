# The server read as many bytes as it was told to

Date: 2026-12-25
Task: 0.8.0, server safety
Status: done

Found while reading the HTTP parser to decide what to fuzz.

`HTTPParser::read_body` handled `Transfer-Encoding: chunked` by reading the
chunk's size from the peer, as up to six hexadecimal digits, and then reading
that many bytes into `m_read_buffer`, which is 8,192 bytes long. Nothing compared
the two. The branch beside it, for `Content-Length`, did.

It runs before anything else the server does with a request. The path has not
been looked at and neither has the token, so the peer needs only to be able to
connect. AddressSanitizer reports a heap buffer overflow, with the peer choosing
the length and the contents.

Three smaller faults sat in the same few lines:

- the size line was assumed to end in CRLF, and two was subtracted from its
  length. A bare newline made that wrap around, and the exception ended the
  process;
- read errors other than an abort were ignored, so a peer that hung up inside a
  chunk left the parser working on whatever the buffer held;
- chunks accumulated without limit.

`HTTPClient` uses the same parser, so a client was exposed to whatever answered
its handshake.

## Why nothing noticed

`HTTPParser_ChunkedEncoding` tests this code, against a mocked socket whose
`async_read` ignores the size of the read. The mock could not overrun a buffer,
so the test could not see that the real one would. The new test,
`HTTPParser_HostileChunkedEncoding`, sends bytes over a real socket.

The sync suite did not run under AddressSanitizer either. It would not have
helped on its own: no test sent a chunk larger than the buffer. Both have since
changed; see `3-a-changeset-the-server-believed.md`.

## The fix

A chunk must fit the buffer, a chunked body may total 1 MiB, the size line must
be a hexadecimal number and nothing else, and read errors are reported.
