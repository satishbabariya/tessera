# One database went by several names

Date: 2026-12-25
Task: 0.8.0, server safety
Status: done

Found while checking `docs/server_path.md` against the code that parses server
paths. A client whose token is not limited to one path could stop the server with
the path it asked for.

**`/db`, `db` and `"db"` are one file.** A client that syncs by partition value
sends the value as JSON, so a string arrives in quotation marks and without a
slash. The parser dropped the marks and added the slash to find the file. The
server kept its table of open databases by the path as it was written, so a
second spelling opened the file a second time, which the database refuses, and
the error ended the server. The directories for `"dir"/db` were created with the marks in
their names, and then the file was looked for without them.

**An error opening the file ended the server.** The server opens a database when
a client binds to it, on the network thread, with nothing to catch a failure. A
name longer than the file system allows was enough. So was a damaged database,
which took down the healthy ones with it each time a client asked for it.

## The fix

`canonical_virtual_path()` gives the one spelling, with a slash and no marks. The
server uses it for its table, for the directories and for the log, and compares a
token's path with it. A token for `/db` therefore now also covers `"db"`, which
is the same database.

A database that cannot be opened is refused with "other session error", and the
reason goes to the server's log. The client is not told to try again.

## Known and left

The worker thread opens databases as well, and evicts and reopens them. A
database that becomes unreadable while it is in use still stops the server.
