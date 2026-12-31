# Files that stop growing

Date: 2026-12-31
Task: what 0.9.0 and 0.10.0 left open about the size of the server's files
Status: done

The server removes changes that later ones have replaced
([4-what-the-server-can-forget.md](4-what-the-server-can-forget.md),
[5-lists-that-keep-changing.md](5-lists-that-keep-changing.md)), and a file still grew
with every change. Measured with 4,000 more changes to the same small amount of data:

| Each change | Growth for each change | Now |
|---|---|---|
| Sets a property, adds to a counter, or adds to a list and removes from it | 15 bytes | 0 |
| Creates an object and deletes another one | 31 bytes | 0 |
| Adds a dictionary key and erases another one | 57 bytes | 0 |
| Adds a member to a set and erases another one | 42 to 47 bytes | 0 |
| Adds to a counter in an embedded object | 52 bytes | 0 |

"0" is a file of the same size, give or take a kilobyte.
`HistoryCompaction_NothingGrows` checks each of these.

## Entries without a change

A changeset of which nothing was left stayed as an empty entry, because the place of
an entry in the history was its version number. Now the part of the history that has
been compacted can have gaps, and a new column says which version an entry belongs to.
Later entries do without that column, as each version after that part has an entry.

An entry says more than the change, and none of it is needed any more:

- The salt of the version, with which the server recognizes a client that comes from
  another copy of the file. A client can only name a version that it has not confirmed
  yet, or the last one it has. So the last entry of the compacted part stays, even if
  it is empty.
- Which of a client's own versions had arrived. All clients have confirmed that.

The transformed copies of the history that the server keeps for a client had one entry
for each version too. A new client that uploads before it downloads made a list as
long as the number of versions there had ever been. It has as many as there are
entries now. If entries are removed from the history, they are removed from these
copies too. That only happens for a client that was allowed to upload before and is
not any more (`HistoryCompaction_TransformedHistoryOfReadOnlyClient`).

## Deletions of nothing

The last deletion of an object was kept, so that a client that made the same object
while offline would learn about it. But that can only be a client that has none of the
history, as the others have all confirmed this part of it. For such a client, there
never was another object: it gets a history in which that object does not exist, and
the server merges its changes with the same one. So its own object stays, for everyone.
That is better than losing it to something deleted long ago.

A deletion cannot go at once. The compactor works from the newest changeset to the
oldest, and can be stopped at any point. Until it has reached the creation of the
object, the deletion is needed. When it has been through everything, each deletion that
is left does nothing in an empty file. They are removed then, together with the empty
entries, from the oldest to the newest.

Sets have one more difficulty. 1 and 1.0 are the same member, and the first one stays.
The compactor had started anew each time it saw a number of another type, so an
insertion could be left that a deletion after it was needed for. It now compares numbers
as a set does. Decimal numbers are the exception: they are not compared exactly with
the others, so where a set has both, deletions of numbers stay.

## More than can be remembered

The compactor remembers what it has seen of up to 500,000 objects, properties and
elements. When there were more, it forgot them all and started anew. That was correct,
but if more than about 250,000 objects changed again and again, each one had changed
only once between two such moments, and nothing was ever removed.

Now it goes on with only half of the objects when it has too many, chosen by a hash of
their keys, and leaves the others alone. After it has been through the history, it does
that again for the next part. That takes longer, but such a file is large, so it is
compacted less often.

## What still grows

- One entry of a few dozen bytes for each client that ever connected. A client that
  resets counts as a new one.
- Schema changes.
- A single object with more than 500,000 properties, keys or elements that change.
- A set in which decimal and other numbers take turns, also when they are not equal.

And everything after the last visit of a client that does not come back, unless there
is a retention period.
