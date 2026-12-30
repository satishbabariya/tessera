# An API shaped by a service that is gone

Date: 2026-12-30
Task: clean up the API before 1.0 promises to keep it
Status: done for App Services; see the changelog for the rest

App Services was removed at the fork ([0a-app-services.md](0a-app-services.md)), and
`TokenUser` replaced its users ([1-token-user.md](1-token-user.md)). The API around
them still had the shape that the service needed. That did no harm, but 1.0 would
have promised to keep it.

What had no other purpose:

- **Looking up the server.** App Services told a client where to connect, so a URL
  could be right or only a guess (`verified`), and a failed connection could mean
  that it had to ask again. A Tessera application configures the URL.
- **BSON partition values.** The partition was a value in a MongoDB document. The
  server used its JSON text as a path, and had to ignore the quotation marks around
  strings for that reason. It is a path, so it is a string now.
- **Errors in the form of HTTP responses.** `TokenUser` had to say "401" to mean that
  a user cannot log in. It is `AuthError` now.
- **The directory layout for the files of many users of many apps**, with three
  older layouts that it looked for. Only its tests used it.
- **More than 60 error codes** that nothing could cause.

There was a bug behind this code. A server that answered "moved permanently" made the
client ask for a new address. `TokenUser` had none to give, so the client tried the
old one again, and nobody was told.

## Options that said they would be removed

The TLS, proxy and header options of `SyncConfig` were marked as deprecated. In App
Services every server had a public certificate. A self-hosted server may have a
private one, or be behind a proxy, so they stay.

## Left alone

- `sync::Server::Config::max_protocol_version` and `max_upload_backlog` look unused
  but work, and are useful to someone who runs a server.
- `src/external/bson` is only used by a test of the JSON output, as a second opinion.
