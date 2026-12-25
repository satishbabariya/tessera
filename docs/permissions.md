# Permissions

What a client may do is decided by the access token it connects with, and applies
to a whole database. There are no permissions on single objects or classes.

A token carries:

| Claim | Meaning |
|---|---|
| `access` | A list of `"download"` and `"upload"`. A client needs `download` to connect to a database at all, and `upload` to change it |
| `path` | The one database the token is for. Without it, the token is good for every database on the server |
| `expires` | When the token stops working, in seconds since 1970. `null` means never |
| `identity` | Whom the token is for. The server does not use it |

The server checks:

- the signature and the expiry, when a client connects;
- the expiry again, and `download` and `path`, when it asks for a database;
- the expiry again, and `upload` and `path`, for each upload.

A client that may upload may change anything in the database, including its
schema. To let users see different data, put it in different databases and give
each user tokens for theirs.

The format also accepts `"manage"` in `access`, for tokens made for realm-core's
server. The server does not check it anywhere.

`tessera-token` makes tokens; see [the README](../README.md#issuing-a-token). A
server started without a public key checks nothing.

Earlier versions of this file described permissions on objects and classes. They
belonged to query-based sync, which realm-core removed before Tessera began.
