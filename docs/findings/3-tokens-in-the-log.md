# The server logged the credential it was checking

Date: 2026-12-25
Task: 0.8.0, server safety
Status: done

A client sends its access token in the WebSocket URL, as
`?access_token=<token>`. The server printed requests with
`operator<<(std::ostream&, const HTTPRequest&)`, which is also what serializes a
request onto the wire, so whatever it logged carried the token in full. A token
is a bearer credential: reading the log was enough to use it until it expired.

## Where it happened

| Where | Level | When |
|---|---|---|
| server, "HTTP request received" | `debug` | every connection |
| server, "The HTTP request with the error is" | **`error`** | a handshake missing its `Upgrade`, `Connection`, version or key header |
| a program that accepts WebSockets with `websocket::Socket` itself | **`error`** | the same handshakes; the shipped server does not use this path |
| client, "HTTP request =" | `trace` | every connection |

The second is the one that mattered. It needs no debug logging, and its usual
cause is a reverse proxy that does not forward `Upgrade`, which is exactly the
mistake someone makes while first deploying a server. Reproduced against the
built `tessera-sync-server` at its default level, with one `curl`.

## Logging a request could abort the server

The wire serializer asserts, in release builds too, that a `CONNECT` request has
a `Host` header. That is right for a request we are about to send. The server
used the same function to log requests it had *received*, so at `debug`

    CONNECT x HTTP/1.1

with no headers, from an unauthenticated peer, ended the process. Also
reproduced against the built server.

## The fix

`LoggableHTTPRequest` prints a request for a log: the token parameter and the
`Authorization`, `Proxy-Authorization` and `Cookie` headers become `<redacted>`,
the body becomes its size, control characters are escaped, and nothing is
asserted. The wire form is unchanged,
and its comment now says not to log it. A malformed header line is reported by
its length, because it may be a mangled `Authorization`.

`tools/verify/authorization-end-to-end.sh` greps the server's log for the tokens
it handed out, so the property is checked against the shipped binary on every
pull request, and `HTTP_LoggableRequestHidesCredentials` covers the formatting.
