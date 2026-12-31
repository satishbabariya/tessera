# Lists that keep changing

Date: 2026-12-26
Task: 0.10.0, closing what 0.9.0 left open about the size of the server's files
Status: done. The older bugs in merging that it found are fixed since, see
[6-clients-that-ended-with-different-data.md](6-clients-that-ended-with-different-data.md)

0.9.0 removed replaced changes from the server's history, but kept every change to
a list until the list was cleared or replaced
([4-what-the-server-can-forget.md](4-what-the-server-can-forget.md)). A queue, to
which elements are added at one end and removed from at the other, made the file
grow for ever.

## Why lists are different

An instruction about a list says where: "insert at 3, where there are 7". If an
element is erased later, its insertion and its erasure can both go, but then every
instruction in between has the wrong position and the wrong size.

The compactor goes from the newest instruction to the oldest. So when it gets to
an instruction, it knows what happens to each element later. `CompactedList` keeps
two versions of the list at that point: the original one, and the one that the
rewritten later instructions need. Those are the same but for two things:

- Elements that are erased later are not in the rewritten one.
- Elements that are moved later are in their final place in the rewritten one.

Every position is translated from one to the other. No erasure and no movement is
left. An element that is still there has its insertion, in its final place, and at
most one replacement of its value.

Both versions are in one tree, where an operation takes logarithmic time. Elements
that nothing happened to are one entry together, so a long list costs nothing by
being long.

## Stopping half-way

The history is rewritten in small transactions, and the process can end after any
of them. An erased element disappears only when its insertion is reached. If the
work stops before that, the older part of the history still inserts it.

So at the end of each transaction, the differences between the two versions are
written down as ordinary instructions, erasures and movements, in front of the
oldest changeset that was rewritten. The next transaction takes them out again. If
there is no next one, because the process ended, they are as good as any others.

The same is done when too much is remembered and has to be forgotten, and before
the removal of a table or a column.

## A message that was kept for too long

The server can keep the first DOWNLOAD message for the next new client. It used it
again as long as there was no new version, and compaction makes none. That was
harmless as long as only replaced values were removed: the last one wins with or
without the others.

It is not harmless for lists. When a client inserts an element offline, the place
it gets depends on the elements that were there, also on those erased since. The
client would have merged with the old message, and the server with the rewritten
history, and their lists could have had a different order for good. The message is
now thrown away when history is rewritten.
`HistoryCompaction_DownloadCacheAndOfflineChanges` fails without that.

## What still grows

Since 1.1.0, only the last of these, and sets in which decimal and other numbers take
turns. See [12-files-that-stop-growing.md](12-files-that-stop-growing.md).

- A few dozen bytes for each uploaded change, and one instruction for each deleted
  object, dictionary key and set member that was ever used. A client that made the
  same one offline has to learn that it was deleted.
- Increments of integers inside embedded objects. They are added up only for
  properties of objects that are not embedded.
- A set in which numbers of different types take turns, such as 1 and 1.0.
- Schema changes.

## Not fixed here: conflicts that are not merged correctly

Fixed after 0.10.0, see
[6-clients-that-ended-with-different-data.md](6-clients-that-ended-with-different-data.md).

The random test with conflicting clients was given more to do, and
`compare_groups()` now looks into nested collections, which it did not before. It
then found that clients can end up with different data for good, or that the server
refuses an upload with an error such as `ArrayInsert: Invalid prior_size`, after
which that client cannot continue.

Compaction has nothing to do with it. These are the runs that did not pass, each
with several clients that make many changes of one kind to few objects:

| Changes at the same time to | Compaction off | Compaction on |
|---|---|---|
| Lists and dictionaries in `Mixed` properties | 60 of 80 | 59 of 80 |
| Lists of embedded objects, with movements and changes inside the objects | 71 of 80 | not run to the end |
| Sets of links, while linked objects are deleted | 17 of 80 | seen |
| Dictionaries of embedded objects | seen | seen |

Also seen: two clients that insert 1 and 1.0 into the same set end up with a
different one of the two.

Every other kind passed 30 of 30 with compaction off: properties, increments,
lists of integers and links with movements, sets of integers, dictionaries of
values, and embedded objects in properties. The whole mix of these passed 280 of
280 with compaction on.

What is known about the causes:

- Creating an embedded object is merged as something that does nothing if there is
  one, as is true for a property. In a dictionary it replaces the object.
- `ArrayMove to same location`: a movement can be left with nothing to do after the
  elements that it passed were erased, and is refused instead of dropped.

`RandomWriter` left these kinds out when there were conflicts, so that the test
could find other problems.
