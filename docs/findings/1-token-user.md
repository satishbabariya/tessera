# The object store gets a user it can actually use: TokenUser

Date: 2026-12-19
Task: Phase 1, the third item carried from Phase 0b
Status: done

`0a-app-services.md` ended with a debt: removing Atlas App Services left
`SyncManager` and `SyncSession` intact but "without the identity and
configuration model they were built to consume", and Phase 1 had to supply a
Tessera-native one. This is that.

## What was there

`SyncUser` is an abstract class. The library shipped no implementation of
it. Upstream's was `app::User`, deleted with App Services; the only one left
was `TestUser` in the object-store test utilities, which returned constants
and did nothing when asked to refresh, log out or handle a client reset. So an
application wanting object-store sync had to write its own `SyncUser`, against
an interface whose comments described Atlas.

The object-store tests could not have noticed anything wrong with that,
because **every one of them ran against a server with no public key**, which
authenticates nobody. A user whose token was accepted and a user whose token
was ignored looked the same.

## What was added

`tessera/object-store/sync/token_user.hpp`: `TokenUser`, a concrete
`SyncUser` that holds a user id and an access token, and optionally a
*refresher*, a function sync calls for a new token.

- **Refusal leads to a refresh.** When the server answers the handshake with
  401, sync calls the refresher and reconnects with the new token. With no
  refresher, or when the refresher reports `ErrorCodes::AuthError`, the user is
  logged out and each session's error handler gets an `AuthError`. Any other
  refresher error is transient: sync keeps the old token and retries with
  backoff, rather than logging the user out because the network was down.
- **Expiry is read from the token.** Both formats the server accepts (a JWT's
  `exp`, and the `expires` in the `base64(JSON):signature` form `tessera-token`
  mints) are understood, so a token within 30 seconds of expiry is refreshed
  before connecting rather than after a refused handshake.
- **`set_access_token`, `log_out`, `log_in`** for an application whose own
  session changes.
- **Client-reset file actions are kept, and can be carried out.** When a
  client reset says a file must be backed up and deleted, `SyncSession` asks the
  user to record that while the file is still open. `TestUser` returned an
  empty recovery path and forgot it, and so would any implementation that
  copied it. `TokenUser` records the action with a real recovery path, lists
  pending actions, and `run_file_action()` carries one out once the file is
  closed, refusing while it is still open.
- **`request_refresh_location`** completes at once: there is no location
  service, and the route is whatever the application gave
  `SyncManager::set_sync_route`.

`SyncUser` lost `app_id()` and `refresh_token()`, which nothing called.

## A bug the new tests found: a token expiring mid-connection killed sync

The token belongs to the connection; the server verifies it once, at the
handshake. When it expires while the connection is open, the server refuses
the next BIND or UPLOAD with error 202 (access token expired), which it marks
as not worth retrying. The client treated that as a fatal *session* error, and
the object store had no action telling it to refresh. The session stopped and
stayed stopped. Rebinding would not have helped either, because a session
cannot present a new token on the same connection.

The client now answers 202 by closing the connection with an `AuthError`
asking for a refresh, exactly as it answers a 401 at the handshake. The
reconnect carries the new token. `test_sync_auth.cpp`'s tests of mid-session
expiry still pass: they assert that the expired session fails, which it
still does, first.

## Verification

`test/object-store/sync/token_user.cpp`, 8 test cases, run against a test
server that is given the suite's public key, with tokens minted in-test from
the matching private key, exactly as `tessera-token` mints them:

- an accepted token syncs, and a second user receives what the first wrote;
- a token the server's clock says has expired is refreshed, and sync proceeds;
- a token the server cannot verify, with no refresher or one that reports
  `AuthError`, logs the user out with an `AuthError`;
- a transient refresher failure does not log the user out;
- a token that expires under an open connection is refreshed (this failed
  before the client fix);
- expiry is read correctly, including tokens that never expire and garbage;
- `log_out` stops sessions and `log_in` resumes them;
- file actions wait for the file to close, back up real data, and a later
  delete does not replace a pending backup.

Linux, clang-18, Debug: `tessera-sync-tests` 453 pass;
`tessera-object-store-tests` all 349 test cases pass.

## Deliberately left

- **SyncManager still has no notion of a server URL in its config.**
  `set_sync_route` does the job and has the right shape; a config field would
  be a second way to say the same thing.
- **Users are not persisted.** Upstream kept users in a metadata Realm so an
  app could restart logged in. An application that wants that already stores
  its own credentials, and can create the `TokenUser` again from them.
- **Pending file actions are not persisted either.** If the process exits
  before `run_file_action()`, the action is lost and the file is opened again
  as it was. The next client reset will ask again.
