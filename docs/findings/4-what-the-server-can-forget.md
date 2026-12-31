# What the server can forget

Date: 2026-12-25
Task: 0.9.0, limiting how large the server's files grow
Status: done

The server kept every change ever made to a database. The history had fields for
compaction, `compacted_until_version` and `last_seen_timestamps`, and code that
checked them, but nothing wrote them: `last_seen_timestamps` always held 1.

## Which history a client still needs

The server merges a client's changes with everything in the history after the
version they were based on. That version never goes backwards for a client, and
the server stores it as `rh_base_version`. Up to there, the client needs nothing.

So the history up to the lowest such version of all clients can be rewritten, as
long as applying it to an empty database still gives the same result. That is for
clients that have not connected yet. A new client starts at version zero, and
rewriting stops until it has confirmed what it downloaded.

What does not work is to rewrite history that some client has only partly.
Increments show it best: if the client has the first of two, and the second is
replaced by their sum, the client counts the first one twice.

Two kinds of client do not fit:

- **A client that is not allowed to upload** has no way to confirm anything,
  because that is part of UPLOAD. The version that it asks to continue from in
  IDENT says the same, so the server stores that, in the new column
  `read_versions`. If the client is given permission to upload later, changes
  based on an older version than that cannot be merged any more, and it has to
  reset.
- **A client that never comes back** stops everything after its last visit. Only
  whoever runs the server can know how long to wait, so there is a retention
  period, and no default for it.

## What is removed

`ChangesetCompactor` goes from the newest entry to the oldest, since only what
comes later can make a change redundant. It removes replaced values, everything
about deleted objects but the last deletion, contents of collections that were
cleared, and all but the last of a row of increments. Entries can become empty,
but they stay, so that no version number changes. So a file still grows by a few
dozen bytes for every change that is uploaded. (Not since 1.1.0, see
[12-files-that-stop-growing.md](12-files-that-stop-growing.md).)

It does not remove schema changes. In 0.9.0 it did not try to understand lists
either, so a list that was changed for ever without being cleared or replaced
still made a file grow. [5-lists-that-keep-changing.md](5-lists-that-keep-changing.md)
is about how that was solved.

## It can stop anywhere

A write transaction blocks uploads, so the work is done in transactions that read
4 MiB each, and other work goes in between. The order makes that safe: the entries
from any point on are complete, and those before it are as they were.

The first transaction stores how far the rewriting will go, and marks clients that
are left behind as expired. If the process ends after that, the next one sees that
`last_compaction_timestamp` is zero and starts over. That repeats work, but the
result is the same.

One compaction reads the whole history, so the next one does not start until there
is half as much new history as the last one left. The time spent is then in
proportion to what is written.

## When a client was last seen

The time is stored about once an hour, so it can be two hours too early. A client
can also come back while the server is already working on the file. The server
therefore waits three hours longer than the retention period before it lets a
client expire.

## What the tests missed at first

Every sync test now runs against a server that compacts as often as it can. All
of them passed at once, and so did a new test with random conflicting clients.
Then the check for what clients still need was taken out on purpose, and that
random test went on passing. Clients did end up with wrong sums, but with 60
changes between comparisons, a later write or deletion nearly always hid them.

It now makes only a few changes some of the time, and
`HistoryCompaction_NoRetentionPeriod` counts increments across a client's absence,
which fails every time without the check.
