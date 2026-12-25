# Server path

The server path names a database on the server. It is what a client asks for, and
what the `path` claim of an access token limits a client to.

A path is one or more segments, each preceded by `/`, such as `/app/users/alice`.
A segment:

- is not empty;
- contains only `A-Z`, `a-z`, `0-9`, `_`, `-` and `.`;
- does not start with `.`;
- does not end with `.tess`, `.tess.lock` or `.tess.management`.

The first `/` can be left out, and quotation marks are ignored, because a client
that syncs by partition value sends a string as JSON. So `/users`, `users` and
`"users"` are one database.

These rules exist because the path is also where the database is stored:
`/app/users/alice` is the file `app/users/alice.tess` under the server's root
directory. That makes the file system's limits apply as well, such as 255 bytes
for a file name on most of them. The server refuses a path that breaks the rules
with error 204, and one that the file system does not take with error 201.
