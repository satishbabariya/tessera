Tessera sync protocol (version 1)
=================================

This is the wire protocol spoken between the Tessera sync client
(`tessera/sync/client.hpp`) and the Tessera sync server
(`tessera-sync-server`). It covers partition-based ("full") sync only: Tessera
does not carry flexible sync, and nothing in this document describes it.

Version 1 is Tessera's first protocol version. Tessera restarted the numbering
because no peer from before the fork can connect anyway (see
[Protocol version](#protocol-version) below). In upstream realm-sync's terms,
version 1 is realm-sync's version 14 with everything that only flexible sync
used taken out. The version history in `src/tessera/sync/protocol.hpp` lists
what that means change by change, and `docs/findings/1-protocol-v1.md` records
how this document was reconciled with the code.

The codec that implements this document is `src/tessera/sync/noinst/protocol_codec.{hpp,cpp}`.
Where the two disagree, the codec is what peers actually speak, and the
disagreement is a bug in this document.


Message framing
---------------

Every message is carried in one binary WebSocket message. A message is a head
of ASCII tokens separated by single spaces, ending with a newline (`\n`),
followed by a body of zero or more bytes. The first token names the message.
Integers in the head are written in decimal. A body's size is always given in
the head, so the body can hold arbitrary bytes. A peer must reject a message
with bytes left over after its declared body.


Protocol version
----------------

The client lists the protocol versions it supports in the
`Sec-WebSocket-Protocol` header of its WebSocket handshake, as tokens of the
form `io.tessera.sync#<version>` or `io.tessera.sync#<from>-<to>`. The server
picks the newest version both sides support and names it in its handshake
response as `io.tessera.sync#<version>`. If there is none, or the client named
no version, the server refuses the handshake with `400 Bad Request`.

Version 1 is currently the only version, so both peers send and accept
`io.tessera.sync#1`. Tokens with any other prefix are ignored. Upstream's
`com.mongodb.realm-sync#` prefix is not recognised, which is deliberate: a
realm-sync peer cannot speak this protocol, and a mismatch should fail at the
handshake rather than in the middle of a session.


Example
-------

The following is an illustration of the protocol as it looks in two typical
cases. On the left, a new session is started ([BIND](#bind)) for a client side
Realm file that does not already contain a server allocated client file
identifier. In that case the client waits for an [IDENT](#ident-1) message from
the server before it can continue. On the right, a new session is started for a
Realm file where the client file identifier is already present, so the client
can send its [IDENT](#ident) message immediately after the [BIND](#bind) message.
In both cases, the client can send [UPLOAD](#upload) messages immediately after
it has sent the [IDENT](#ident) message, and the server can send
[DOWNLOAD](#download) messages immediately after it has received the
[IDENT](#ident) message.

           NEED CLIENT FILE IDENT                    HAVE CLIENT FILE IDENT

    Client                      Server         Client                      Server
      |  ----- HTTP REQUEST ---->  |             |  ----- HTTP REQUEST ---->  |
      |                            |             |                            |
      |  <---- HTTP RESPONSE ----  |             |  <---- HTTP RESPONSE ----  |
      |                            |             |                            |
      |  --------- BIND -------->  |             |  --------- BIND -------->  |
      |                            |             |                            |
      |  <------- IDENT ---------  |             |  -------- IDENT -------->  |
      |                            |             |                            |
      |  -------- IDENT -------->  |             |  ----.              .----  |
      |                            |             |      |              |      |
      |  ----.              .----  |             |      '--- UPLOAD ------->  |
      |      |              |      |             |                     |      |
      |      '--- UPLOAD ------->  |             |  <------ DOWNLOAD --'      |
      |                     |      |             |                            |
      |  <------ DOWNLOAD --'      |             |  <----- LOG_MESSAGE -----  |
      |                            |
      |  <----- LOG_MESSAGE -----  |


Client --> server
-----------------

### HTTP REQUEST

    GET <service path>?access_token=<access token> HTTP/1.1
    Connection: Upgrade
    Host: <host name>
    Sec-WebSocket-Key: <websocket key>
    Sec-WebSocket-Protocol: io.tessera.sync#<protocol version>
    Sec-WebSocket-Version: 13
    Upgrade: websocket

When the client opens a new connection (TCP or TLS), it must send a HTTP request
before it sends any other message. The client must wait for a
[HTTP RESPONSE](#http-response) message before it sends any other message.

The HTTP request must have the headers above, but it is allowed for the request
to have additional headers.

The HTTP request must also be a valid WebSocket client handshake.

The value of `Sec-WebSocket-Protocol` is a comma separated list of tokens, as
described under [Protocol version](#protocol-version). A client may list
several versions or ranges, and they may overlap.

Param: `<service path>` is the path the server serves sync on. The Tessera
server accepts `/tessera-sync`, optionally followed by a query string or by
`/` and a percent-encoded path. The client takes it from the sync server URL it
was given (`Client::Config::service_identifier`).

Param: `<access token>` is the user's access token. This is where a
connection is authenticated: the server verifies the token before it accepts
the WebSocket handshake, and refuses the handshake with `401 Unauthorized` if
the token is missing, cannot be verified or has expired. A server that was
given no public key verifies nothing and accepts any token, including an empty
one. The token's format is the one `src/tessera/sync/server/access_token.cpp`
parses: either a JWT, or a Base64 JSON document and a Base64 signature joined
by `:`. If `<service path>` already has a query string, the client appends
`&access_token=` instead. (Upstream called this parameter `baas_at`.)

Param: `<host name>` is the host name of the server.

Param: `<websocket key>` is a WebSocket Key as described in RFC 6455.

When the server refuses the handshake, the client sees an HTTP error status or,
once the WebSocket is open, a WebSocket close code. Either way it is reported
to the application as a connection error.


### BIND

    head  =  'bind'  <session ident>  <server path size>  <signed user token size>
                     <need client file ident>  <is subserver>
    body  =  <server path>  <signed user token>

The client sends a BIND message to start a new server side session. A session
binds a client side Realm file to a server side Realm.

If the client side Realm file already contains a server allocated client file
identifier (`<client file ident>`), the client must set `<need client file
ident>` to `0` (false), and then proceed to send an [IDENT](#ident) message to
inform the server of the identity of the client-side Realm file.

If the client side Realm file does not yet contain a server allocated client
file identifier, the client must set `<need client file ident>` to `1`
(true). This instructs the server to allocate a new file identifier, and send it
to the client in an [IDENT](#ident-1) message. When the client receives the
[IDENT](#ident-1) from the server, it must store the new file identifier
persistently in the client side Realm file, and then proceed to send an
[IDENT](#ident) message to the server. Next time the client wants to initiate
a synchronization session for this file, it can send the [IDENT](#ident) message
immediately after sending the BIND message.

Param: `<session ident>` is a session identifier generated by the client. A
session identifier is a non-zero positive integer strictly less than
2^63. Sessions are confined to a particular network connection, and the client
must ensure that different sessions confined to the same network connection use
different session identifiers.

Param: (`<server path size>`, `<server path>`) is a string specifying the
virtual path by which the server identifies the Realm. The syntax of the
server path is described in docs/server_path.md

Param: (`<signed user token size>`, `<signed user token>`) is always empty
(size `0`) in version 1. The connection was already authenticated at the
handshake, by the token in the request URL, and the server authorises each
BIND against that token and `<server path>`. The field is kept so that the
message keeps its shape. (Upstream sent a token here too until realm-core
#5151; see `docs/findings/0b-auth-belongs-at-the-handshake.md`.)

Param: `<is subserver>` is an indication of whether the client acts as a
subserver in a star topology cluster. If the client acts as a subserver with
respect to the specified session, `<is subserver>` must be 1. Otherwise it must
be 0. The server might use this information for auditing / debugging
purposes. The server might place restrictions on which clients are allowed to
declare themselves as subservers. From the point of view of this protocol
specification, a client is allowed to behave as a subserver even though it does
not declare itself as a subserver. That includes the use of delegated client
file identifier allocation. On the other hand, a particular implementation of
the server might choose to grant more rights to subservers than to regular
clients. (Delegated allocation used a pair of ALLOC messages that version 1
does not have.) The client is required to be consistent
in its specification of `<is subserver>`. That is, it is a violation of the
protocol if a client passes `1` in place of `<is subserver>` for a particular
client-side file at one time, and `0` at another time.

It is an error if a client sends a BIND message with a session identifier that
is currently in use by another session associated with the same network
connection. However, a session identifier used in session A may be reused for a
new session associated with the same network connection after the client
receives an [UNBOUND](#unbound) message for A.

The server authorises each BIND against the token the connection was
authenticated with. If that token has expired since the handshake, the session
ends with error 202 (access token expired). A session cannot present a new
token, so the Tessera client answers 202 by closing the connection, getting a
new token, and reconnecting with it. If the token does not grant
`download` access to `<server path>` (its `access` and `path` claims), the
session ends with error 206 (permission denied). Upload access is checked the
same way when an [UPLOAD](#upload) arrives, and an UPLOAD the token does not
allow also ends the session with error 206. A server with no public key
authorises every BIND and UPLOAD.


### IDENT

    head  =  'ident'  <session ident>
             <client file ident>  <client file ident salt>
             <download server version>  <download client version>
             <latest server version>  <latest server version salt>

    body  =  none

The client sends an IDENT message to inform the server about the identity of the
client-side Realm file associated with this session, and to inform the server
about the state of progress of synchronization. The identity consists of a
client file identifier (`<client file ident>`) and an associated salt (`<client
file ident salt>`), which the client must have already obtained, and stored
persistently in the client side Realm file before it sends this message. See the
description of the [BIND](#bind) message for information about the process by
which the client must obtain the client file identifier.

The main purpose of having the client send the client file identifier salt
(`<client file ident salt>`) to the server, is to allow the server to verify
that the associated file identifier (`<client file ident>`) was assigned to the
client, and thereby help prevent identity spoofing.

Param: `<download server version>` is the point in the server's history from
which the client want to resume the download process. This must be zero or a
server version reported to the client by the server. It is an error if it is
less than `<progress client version>` of the last [UPLOAD](#upload) message
that the client has sent to the server. It is also an error if it is greater
than `<server version>` of the last changeset in the last [DOWNLOAD](#download)
message received from the server.

Param: `<download client version>` is zero if `<download server version>` is
zero, otherwise it is the last client version integrated into the server-side
Realm in the snapshot referenced by `<download server version>`. This
information is conveyed to the client through [DOWNLOAD](#download) messages.

Param: `<latest server version>` and `<latest server version salt>` is supposed
to refer to the latest server version known to the client. The presence of the
salt allows the server to verify that its state has not regressed (such as due
to restore of backup) since the the client file was last bound. The client
should used the values passed to it in the last received [DOWNLOAD](#download)
message. If no [DOWNLOAD](#download) messages have been received, it must pass
zero for both the version and the salt.

All version numbers are non-negative integers strictly less than 2^63.

It is an error if the client specifies the same client file identifier for two
different sessions that overlap in time. More specifically, it is an error if
the client sends two IDENT messages with the same client file identifier in the
same network connection unless the second one is sent after the termination of
the session associated with the first one. For this purpose, the session is
considered terminated from the client's point of view when an [UNBIND](#unbind)
message has been sent, or an [UNBOUND](#unbound) message has been received from
the server, whichever comes first.

When the server receives an IDENT message, it will start to accept
[UPLOAD](#upload) message and it will start sending [DOWNLOAD](#download)
messages to the client, and continue to do so until an [UNBIND](#unbind) message
is received, or the connection is closed.

When the client has sent the IDENT message, it is allowed to begin sending
[UPLOAD](#upload) messages. It must send an [UPLOAD](#upload) message for every
non-empty changeset that was produced on the client after
`<latest client version>`, except those that were produced by integration of
downloaded changesets. The client must do this even if some of those changesets
were also uploaded during a previous session. The client is allowed to, but not
obligated to upload empty changesets. Within each session, changesets must be
uploaded in order of increasing client version. A client is not allowed to upload
a changeset multiple times in a single session.

In general, the client version specified in a [DOWNLOAD](#download) message will
be less than, or equal to the client version specified in the last changeset that
was uploaded and received by the server in this session. However, if some of the
uploaded changesets were also uploaded during a previous session, and are
already integrated into the server-side history, the client may receive a
[DOWNLOAD](#download) message specifying a client version that is greater than the
client version produced by the last uploaded changeset. In any such case, the
client is allowed to, but not obligated to skip uploading of changesets that
precede the specified client version.

When the client requests a new file identifier via the [BIND](#bind) message, it
is not allowed to send the IDENT message until it has received an [IDENT](#ident-1)
message from the server for that session. Clients are not allowed to send more than
one IDENT message per session.


### UNBIND

    head  =  'unbind'  <session ident>
    body  =  none

The client sends an UNBIND message when it wants to end a session.

After it has sent the UNBIND message, and until the session is revived (if
ever), the client is not allowed to send any messages carrying the same session
identifier.

The client is allowed to send the UNBIND messages before it has sent an
[IDENT](#ident) message for that session.

If the client receives a session specific [ERROR](#error) message, it is
supposed to respond with an UNBIND message as soon as it gets a chance, and
before sending any other message specific to that session.

The client is also allowed to end the session at other times by sending an
UNBIND message.

After the client has sent the UNBIND message, and if it has not already received
a session specific [ERROR](#error) message, it will eventually receive either
an [UNBOUND](#unbound), or a session specific [ERROR](#error) message for that
session, marking the ultimate end of that session. The client is allowed to ignore
any message it receives after it has sent the UNBIND message, unless it is the
terminating [UNBOUND](#unbound), or session specific [ERROR](#error) message.

The server will never send an [UNBOUND](#unbound) message without having first
received an UNBIND message for that session. Also, the server will never send both
an [UNBOUND](#unbound), and a session specific [ERROR](#error) message for the same
session (unless across session revivals).

From the point of view of the client, the *unbinding process* begins when the
client initiates the sending of the UNBIND message, and ends when the UNBIND
message has been sent and the client has received either an [UNBOUND](#unbound),
or a session specific [ERROR](#error) message. Note that if the UNBIND message is
sent in response to a session specific [ERROR](#error) message, then the unbinding
process ends as soon as the client has sent the UNBIND message.

After the unbinding process has ended, the client is allowed to revive the
session be sending another [BIND](#bind) message carrying the same session identifier,
however, if the unbinding was initiated by a session specific error, the client
should only do so, if there is reason to believe that the session specific
problem has been resolved.


### UPLOAD

    head  =  'upload'  <session ident>  <is body compressed>  <uncompressed body size>
             <compressed body size>  <progress client version>  <progress server version>
             <locked server version>

    body  =  [ <changeset entry> ... ]

    <changeset entry>  =  <client version>  <server version>  <origin timestamp>
                          <origin file ident>  <changeset size>  <changeset>


Param: `<is body compressed>` is 0 or 1. It is 0 if the body in uncompressed,
and 1 if the body is compressed. The compression is zlib deflate().

Param: `<uncompressed body size>` is the size of the uncompressed body, and
`<compressed body size>` is the size of the compressed body. If `<is body
compressed>` is 0, the message body has size `<uncompressed body size>` and
`<compressed body size>` is set to 0. If `<is body compressed>` is 1, the
message body has size `<compressed body size>`.

Param: `<progress client version>` is the position reached by the client in the
client-side history while searching for changesets to be uploaded. It must be
greater than, or equal to `<client version>` of all changesets included in the
UPLOAD message. It must be strictly less than the versions produced by all the
changesets that are not upload skippable, and have not been uploaded yet in this
session. An upload skippable changeset is one that either has nonlocal origin,
or is empty. `<progress client version>` must never decrease from one UPLOAD
message to the next throughout a session.

Param: `<progress server version>` is the last server version integrated into
the client-side Realm in the snapshot referenced by `<progress client version>`.

Param: `<locked server version>` is the highest server version that is less
than, or equal to the base version of the first changeset in the server-side
history that the client requires is retained for future use (recovery). It must
be less than, or equal to `<latest server version>` of the most recently
received [DOWNLOAD](#download) message. It must never decrease from one UPLOAD
message to the next throughout the lifetime of the cliet-side file. Note that
`<progress server version>` introduces a similar requirement of retention of a
part of the server-side history. Collectively, the server is required to retain
all changesets in the main history (not the reciprocal history) producing versions
greater than M, where M is the smaller of `<progress server version>` and
`<locked server version>`.

The body of the UPLOAD message contains one or more changesets. Within a single
session, a client is required to send a changeset at most once, and it must send
changesets in order of increasing client version.

Param: `<client version>` is the client version produced by the changeset
carried in this message.

Param: `<server version>` is a server version reported by the server to the
client via a [DOWNLOAD](#upload) message, or zero. Further more, it must be
greater than or equal to the server version produced by every downloaded changeset
that was integrated into client-side Realm before `<client version>`, and it must be
strictly less than the server version produced by every downloaded changeset
that was not integrated into the client-side Realm before `<client version>`. In
general, the client should specify the latest server version that satisfies
these criteria.

Param: `<timestamp>` is the point in time where these changes were produced by
the client, such as when a transaction is committed, measured as the number of
milliseconds since 2015-01-01T00:00:00Z, not including leap seconds. The client
is allowed to trust its own real-time clock as a source of this information,
even if that clock is badly synchronized. FIXME: This needs to be made more
precise, especially with respect to the *temporal consistency fix*.

Param: `<origin file ident>` must be zero, to indicate a changeset of local
origin, that is, one introduced by the connected client. Upstream also allowed
file identifiers allocated for subordinate clients; version 1 has no way to
allocate those (see [BIND](#bind)), so in practice the value is zero.

The client is not allowed to send UPLOAD messages before it has sent an
[IDENT](#ident) message for that session.


### MARK

    head  =  'mark'  <session ident>  <request ident>
    body  =  none

The client sends a MARK message to the server when it wants to be notified about
temporary completion of the download process. When the server receives a MARK
message, it will send back a [MARK](#mark-1) response message (containing the
same request identifier) when it has sent [DOWNLOAD](#download) messages for all
changesets in the server side history. When the client receives the [MARK](#mark-1)
response message, it knows that it has downloaded all changesets that were present
in the server side history at the time it sent the MARK request. It may have
downloaded more, but it has at least downloaded those.

Param: `<request ident>` is a client assigned nonzero positive integer less than
or equal to 2^63. The server will copy this identifier into the [MARK](#mark-1)
response message.

The client is not allowed to send MARK messages before it has sent an
[IDENT](#ident) message for that session.


### PING

    head  =  'ping'  <timestamp>  <rtt>
    body  =  none

The client must send PING messages to the server at a regular interval. The
server is allowed to use the absence of PING messages from a client as an
indication of a "dead" connection. For that reason, the client is obliged to
send out PING messages at a minimum frequency of one PING message every 10
minutes. If the server sees no PING message from a client for more than 10
minutes, plus a margin, it is allowed to consider the connection dead. The size
of the margin is up to the server, but could, for example, be 20 minutes.

For each received PING message, the server will respond with a [PONG](#pong)
message. The [PONG](#pong) messages will allow the client to meassure round-trip
times, and to detect dead connections.

After sending a PING message, the client is not allowed to send another PING
message until after it has received the [PONG](#pong) message for the first
PING message.

Param: `<timestamp>` is the time at which the client sends the PING message,
meassured in milliseconds since some epoch chosen by the client (the client
should use a monotonic clock to obtain this timestamp). The server copies this
timestamp into the corresponding [PONG](#pong) response message, and makes no
other use of it. The value must be a nonnegative integer strictly less than 2^63.

Param: `<rtt>` is the round trip-time, in milliseconds, based on the previously
sent PING message, or zero if this is the first PING message sent over the
network connection. The server may need these for statistics purposes. The value
must be a nonnegative integer strictly less than 2^63.


### JSON_ERROR

    head  =  'json_error'  <error code>  <message size>  <session ident>
    body  =  <message>

When the client fails to integrate changesets it downloaded in a session, it
sends a JSON_ERROR message for that session. After that it sends no further
UPLOAD or MARK messages in the session; the session stays bound until it is
unbound in the usual way. The client only sends JSON_ERROR after it has sent
[IDENT](#ident).

Param: `<error code>` is one of the [error codes](#error-codes).

Param: `<session ident>` is the session the error concerns.

The body is a JSON object. The client always sets `message`, a human readable
description of the error. The server logs the message; it does not reply.


Server --> client
-----------------

### HTTP RESPONSE

    HTTP/1.1 101 Switching Protocols
    Connection: Upgrade
    Sec-WebSocket-Accept: <websocket accept>
    Sec-WebSocket-Protocol: io.tessera.sync#<protocol version>
    Upgrade: websocket

HTTP RESPONSE is sent in response to a [HTTP REQUEST](#http-request) received from the client.

The server sends a 101 switching protocols HTTP response back to the client if
the server accepts the request to start a sync connection with the client.

Param: `<protocol version>` is the version the server chose; see
[Protocol version](#protocol-version).

Param: `<websocket accept>` is a WebSocket Accept as described in RFC 6455.


### IDENT

    head  =  'ident'  <session ident>  <client file ident>  <client file ident salt>
    body  =  none

The server sends an IDENT message to the client in response to a [BIND](#bind)
message where `<need client file ident>` is `1` (true).

Param: `<client file ident>` is a server assigned file identifier. A file
identifier is a nonzero positive integer strictly less than 2^63. The server
guarantees that all identifiers generated on behalf of a particular server file
are unique with respect to each other. The server is free to generate identical
identifiers for two client files if they are associated with different server
files.

Param: `<client file ident salt>` is a server-assigned cryptic (hard to guess)
nonzero positive integer strictly less than 2^63. The client must store this
salt persistently along with the associated client file identifier (`<client
file ident>`) and present it to the server when initiating future
synchronization sessions (see the client -> server [IDENT](#ident) message).


### DOWNLOAD

    head  =  'download'  <session ident>
             <download server version>  <download client version>
             <latest server version>  <latest server version salt>
             <upload client version>  <upload server version>
             <downloadable bytes>  <is body compressed>
             <uncompressed body size>  <compressed body size>

    body  =  [ <changeset entry> ... ]

    <changeset entry>  =  <server version>  <client version>  <origin timestamp>
                          <origin file ident>  <original changeset size>
                          <changeset size>  <changeset>

The DOWNLOAD message sends 0 or more changesets from the server to the client.
A client only receives non-empty changesets that originated from other clients.

The server must send DOWNLOAD message in chronological order, that is, in the
order that the changesets occur in the server-side history.

The client must integrate changesets received via DOWNLOAD messages in
chronological order, that is, in the order they are received from the server.

The changesets in a single DOWNLOAD message are ordered with the oldest
changeset first.

Param: `<download server version>` is the position in the servers history that
was reached while scanning for changesets to be downloaded. The changesets
contained in this DOWNLOAD message are precisely those that were found in the
range of the servers history lying between `<download server version>` of the
previous and the current DOWNLOAD message. If the client succeeds in integrating
the changesets carried in this DOWNLOAD message, and loses conection to the
server before receiving another DOWNLOAD message, it must ask the server to
resume the download process from `<download server version>` during the next
synchronization session.

Param: `<download client version>` is the client version produced by the last
changeset that was uploaded to, and integrated by the server prior to `<download
server version>`, or zero if no such changeset exists.

Param: `<latest server version>` is the server version produced by the latest
changeset in the server's history at the time the DOWNLOAD message was
generated. The client must persist this value, and present it to the server when
initiating future synchronization sessions (see the client -> server
[IDENT](#ident) message). The latest changeset in the server's history is not
necessarily sent in this DOWNLOAD message. The client can use `<latest server
version>` to estimate progress of the download process.

Param: `<latest server version salt>` is a server-assigned cryptic (hard to
guess) integer value associated with the server version that is specified by
`<latest server version>`. The client must persist this value along with the
corresponding server version, and present it to the server when initiating
future synchronization sessions (see the client -> server [IDENT](#ident)
message). The value is a nonzero positive integer strictly less than 2^63.

Param: `<upload client version>` is the client version produced by the last
changeset that was uploaded to, and integrated by the server, or zero if no such
changeset exists. If the client loses connection to the server, it must resume
the upload process from `<upload client version>` during the next
synchronization session. The client must be prepared for `<upload client
version>` of a received DOWNLOAD message to be greater than `<client version>`
of the last changeset uploaded by the client in this synchronization session
(see the [UPLOAD](#upload) message). This can happen if later changesets were
uploaded to, and integrated by the server during an earlier synchronization
session, but the client never received acknowledgment of those integrations.
When this happens, the client is allowed to advance its upload cursor to the
position specified by `<upload client version>`.

Param: `<upload server version>` is the value of `<server_version>` as it was
specified by the client when it uploaded the changeset that produced `<upload
client version>` on the client (see the [UPLOAD](#upload) message), or zero
if `<upload client version>` is zero. Therefore, `<upload server version>` is
generally the server version produced by the last changeset that was downloaded
and integrated by the client prior to `<upload client version>`.

Param: `<downloadable bytes>` is an estimate of the number of bytes that remain
to be downloaded after the current download message. `downloadable_bytes` can
both increase and decrease from one DOWNLOAD message to the next.
`downloadable_bytes` is an estimate, and there are no guarantees that the sum of
all downloaded changesets will add up to the initial value of
`downloadable_bytes`.  If `downloadable_bytes` is zero, it is guaranteed that
there were no more downloadable changesets at the time of sending the current
DOWNLOAD message.

Param: `<is body compressed>` is 0 or 1. It is 0 if the body in uncompressed,
and 1 if the body is compressed. The compression is zlib deflate().

Param: `<uncompressed body size>` is the size of the uncompressed body, and
`<compressed body size>` is the size of the compressed body. If `<is body
compressed>` is 0, the message body has size `<uncompressed body size>` and
`<compressed body size>` is set to 0. If `<is body compressed>` is 1, the
message body has size `<compressed body size>`.

Param `<changeset entry>` is a changeset and some associated information.  The
associated information is described in the next four paragraphs.

Param `<server version>` is the server version of the changeset. Must be
non-zero.

Param: `<client version>` is the latest client version such that all preceding
changesets in the client-side history have been integrated into the server-side
Realm prior to `<server version>`, or zero if no changesets from the bound
client-side Realm have been integrated prior to `<server version>`.

Param: `<origin timestamp>` is the point in time where these changes originated,
on the client that generated the changes, measured as the number of milliseconds
since 2015-01-01T00:00:00Z, not including leap seconds. A timestamp value must
always be strictly less than 2^63 (giving a range of several hundred million
years).

Param: `<origin file ident>` is the identifier of the file in the context of
which the original (untransformed) changeset was produced. This will never be
the file identifier of the connected client (i.e., it will never be `<client
file ident>` as sent by the connected client in the [IDENT](#ident) message).
The value is always a nonzero positive integer strictly less than 2^63.

Param: `<original changeset size>` is the changeset size prior to log
compaction. Since log compaction is a process that affects a changeset depending
on which other changesets were included in the same DOWNLOAD message, download
progress is tracked using sizes prior to log compaction, which means that
clients must use this number to calculate progress, even though the actual
changeset is smaller.


### MARK

    head  =  'mark'  <session ident>  <request ident>
    body  =  none

See the description of the [MARK](#mark) request message sent from a client to
the server.

Param: `<request ident>` A copy of the request identifier sent in a [MARK](#mark)
request message from the client.


### UNBOUND

    head  =  'unbound'  <session ident>
    body  =  none

When the server receives an [UNBIND](#unbind) message for a particular session,
and it has not already sent a session specific [ERROR](#error) message for that
session, it responds by sending an UNBOUND message. After the server has sent the
UNBOUND message, and before the session is revived (if ever), the server promises
to not send any further messages addressed to this session.


### ERROR

    head  =  'error'  <error_code>  <message size>  <try again>  <session ident>
    body  =  <message>

When the server encounters an error that appears to be caused by the connected
client, it will send an ERROR message to that client.

The ERROR message takes one of two forms corresponding to whether it is session
specific or not. An ERROR message is session specific when, and only when
`<session ident>` is nonzero.

Session specific ERROR messages contain error codes in the range 200
to 299. ERROR messages, that are not session specific, contain error codes in
the range 100 to 199.

When the client receives a session specific ERROR message, it must respond by
sending an [UNBIND](#unbind) message back to the server carrying the same session
identifier. After the client has sent the [UNBIND](#unbind) message, it is not
allowed to send any message, other than [BIND](#bind), carrying the same session
identifier.
After having sent the [UNBIND](#unbind) message, the client is allowed to "revive"
the session by sending another [BIND](#bind) message carrying the same session
identifier, but it should only do so, if there is reason to believe that the
session specific problem has been resolved.

When the client receives an ERROR message that is not session specific, it must
close the connection.

After the server has sent a session specific ERROR message, and until the
session is revised (if ever) the server promises to not send any other message
carrying the same session identifier.

A session specific ERROR message with code 208, 209, 210, 211, 217 or 222 means
that the server and the client-side file no longer have a common history. The
client must then replace the file with a new download before it can synchronize
again, which is known as a client reset.

Code 212 means that the server could not apply what the client has uploaded. It
would refuse the same changes the next time, so a client reset is the way out of
this too, and also if the client cannot apply what it has downloaded. Before it,
the client should find out which of its changes the server has, because it must not
make those again. `<upload client version>` in the first
[DOWNLOAD](#download) message after a new [BIND](#bind) tells that.

Code 222 is what a client gets that was away for longer than the server's
retention period, if it has one: changes that the client had not confirmed were
removed from the history because later ones had replaced them. A client confirms
the changes up to `<progress server version>` when it sends an
[UPLOAD](#upload) message, also one without changesets. A client that is not
allowed to upload confirms the changes up to `<download server version>` when it
sends an [IDENT](#ident) message. It must not go back to an earlier version
later.

After the server has sent an ERROR message, that is not session specific, it
will shut down the sending side of the connection.

Param: `<error_code>` is a numeric code indicating the servers reason to close
the connection. See below for a table of defined [error codes](#error-codes).

Param: (`<message_size`, `message`) An optional human readable description of
the error (UTF-8).

Param: `<try again>` is a recommendation to the client about the reconnect
policy. It is `0` if the client should **not** try to reestablish the connection
later. Otherwise it is `1`.

Param: When `<session ident>` is nonzero, this error is specific to that
session.

### JSON_ERROR

    head  =  'json_error'  <error code>  <message size>  <session ident>
    body  =  <message>

A JSON_ERROR message carries the same information as an [ERROR](#error)
message, plus instructions for the client, in a JSON body. `<error code>`,
`<message size>` and `<session ident>` mean what they mean in ERROR, and the
rules for what the client must do next are the same: after a session-specific
JSON_ERROR, it sends [UNBIND](#unbind) and no other message for that session.

The body is a JSON object with these keys. The first six are required; a
JSON_ERROR without them is a protocol violation.

- `message` (string): a human readable description of the error.
- `tryAgain` (boolean): the same as `<try again>` in ERROR. `false` makes the
  error fatal.
- `isRecoveryModeDisabled` (boolean): if the error leads to a client reset,
  `true` forbids the client from recovering local changes.
- `shouldClientReset` (boolean): whether the error requires a client reset.
- `logURL` (string): a URL for the server's logs about this error. May be
  empty.
- `action` (string): what the client must do. One of `ProtocolViolation`,
  `ApplicationBug`, `Warning`, `Transient`, `DeleteRealm`, `ClientReset`,
  `ClientResetNoRecovery`, `RefreshUser`, `RefreshLocation` and `LogOutUser`.
  The client treats any other value as `ApplicationBug`.
- `backoffIntervalSec`, `backoffMaxDelaySec`, `backoffMultiplier` (integers,
  optional, all three or none): how long the client should wait before it
  reconnects, overriding its own backoff.
- `rejectedUpdates` (array, optional): for error 231 (compensating write), one
  object per write the server undid, each with `reason` (string), `table`
  (string) and `pk` (the Base64-encoded primary key). When it is present,
  `rejectedClientVersion` (integer) is required, and
  `compensatingWriteServerVersion` (integer) is optional.

The Tessera server sends ERROR, not JSON_ERROR; JSON_ERROR is what a server
uses when it needs the client to take a particular action.

### PONG

    head  =  'pong'  <timestamp>
    body  =  none

The server sends a PONG message in response to each received [PING](#ping)
message.

Param: `<timestamp>` is a copy of the timestamp carried by the corresponding
[PING](#ping) message.

### LOG_MESSAGE

    head = 'log_message' <session ident> <message size>
    body = <message>

The log message is a debug message sent by the server that can be received asynchronously at
any time after the websocket ACCEPT response and prints a message from the server in the
client debug logs. The level value in the message JSON data indicates the "severity" of the
message and translates to the debug log level for which this message will be printed in the
client debug log.

Param: `<session ident>` is an integer value that specifies which session should print this
log message. This value can be `0` if the log message applies to the connection.

The body of the message is required and will be in JSON format with the following keys
currently supported:
    - `co_id` is a string value that identifies the connection on the server, so that
      client and server logs can be matched up. This value is optional, but cannot be empty.
      The client puts it in its log when first received and in every subsequent server log
      message output.
    - `level` is a string value that indicates the debug log level for outputting the log
      message by the client. Valid values are: `fatal`, `error`, `warn`, `info`, `detail`,
      `debug`, and `trace`. This value is optional and will default to `debug` if empty or not
      provided.
    - `msg` is a string value containing the server log message to be output in the client
      debug log. This value is optional and nothing will be added to the client debug log if
      empty or not provided.

The Tessera server sends `co_id` in its first LOG_MESSAGE on a connection.

Error codes
-----------

The codes carried by [ERROR](#error) and [JSON_ERROR](#json_error) messages.
They are also `realm_sync_errno_connection` and `realm_sync_errno_session` in
`src/tessera/error_codes.h`, and `ProtocolError` in
`src/tessera/sync/protocol.hpp`.

Some codes are not part of version 1. A server speaking version 1 must not send
them, and the numbers will not be reused for anything else. They are marked
below: *flexible sync* for codes that only flexible sync used, and *obsolete*
for codes whose message or feature no longer exists. The flexible-sync codes
are gone from the code as well, so a Tessera client does not recognise them.

### Connection level and protocol errors

| Code | Description | Version 1
|------|-------------|----------
| 100  | Connection closed (no error) |
| 101  | Other connection level error |
| 102  | Unknown type of input message |
| 103  | Bad syntax in input message head |
| 104  | Limits exceeded in input message |
| 105  | Wrong protocol version | obsolete: versions are negotiated at the handshake
| 106  | Bad session identifier in input message |
| 107  | Overlapping reuse of session identifier (BIND) |
| 108  | Client file bound in other session (IDENT) |
| 109  | Bad input message order |
| 110  | Error in decompression (UPLOAD) |
| 111  | Bad syntax in a changeset header (UPLOAD) |
| 112  | Bad size specified in changeset header (UPLOAD) |
| 113  | Connected with wrong wire protocol, should switch to FLX sync | flexible sync
| 114  | Connected with wrong wire protocol, should switch to PBS | flexible sync

Code 199 is reserved as an "unknown connection error" in tests.

### Session level errors

| Code | Description | Version 1
|------|-------------|----------
| 200  | Session closed (no error) |
| 201  | Other session level error |
| 202  | Access token expired |
| 203  | Bad user authentication (BIND) |
| 204  | Illegal Realm path (BIND) |
| 205  | No such Realm (BIND) |
| 206  | Permission denied (BIND, UPLOAD) |
| 207  | Bad server file identifier (IDENT) | obsolete
| 208  | Bad client file identifier (IDENT) |
| 209  | Bad server version (IDENT, UPLOAD) |
| 210  | Bad client version (IDENT, UPLOAD) |
| 211  | Diverging histories (IDENT) |
| 212  | Bad changeset (UPLOAD) |
| 214  | Partial sync disabled (BIND) | obsolete: query-based sync was removed upstream
| 215  | Unsupported session-level feature |
| 216  | Bad origin file identifier (UPLOAD) |
| 217  | Synchronization no longer possible for client-side file |
| 218  | Server file was deleted while session was bound to it |
| 219  | Client file has been blacklisted (IDENT) |
| 220  | User has been blacklisted (BIND) |
| 221  | Serialized transaction before upload completion | obsolete: there is no TRANSACT message
| 222  | Client file has expired |
| 223  | User mismatch for client file identifier (IDENT) |
| 224  | Too many sessions in connection (BIND) |
| 225  | Invalid schema change (UPLOAD) |
| 226  | Client query is invalid or malformed | flexible sync
| 227  | Client tried to create an object that already exists outside their view (UPLOAD) |
| 228  | Server permissions for this file ident have changed since the last time it was used (IDENT) |
| 229  | Client tried to open a session before initial sync is complete (BIND) |
| 230  | Client attempted a write that is disallowed by permissions; requires client reset (UPLOAD) |
| 231  | Client attempted a write that is disallowed by permissions, and the server undid it; see `rejectedUpdates` in [JSON_ERROR](#json_error) (UPLOAD) |
| 232  | Server migrated from PBS to FLX | flexible sync
| 233  | Bad progress information (ERROR) |
| 234  | Server rolled back to PBS after FLX migration | flexible sync
| 235  | Client opened a session with an invalid schema version | flexible sync
| 236  | Client opened a session with a new schema version | flexible sync

Code 213 is unassigned. Code 299 is reserved as an "unknown session error" in
tests.
