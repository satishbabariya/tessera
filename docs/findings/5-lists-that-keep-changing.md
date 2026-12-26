# Lists that keep changing

Date: 2026-12-26
Task: 0.10.0, closing what 0.9.0 left open about the size of the server's files
Status: done, with one older bug found and not fixed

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

- A few dozen bytes for each uploaded change, and one instruction for each deleted
  object, dictionary key and set member that was ever used. A client that made the
  same one offline has to learn that it was deleted.
- Increments of integers inside embedded objects. They are added up only for
  properties of objects that are not embedded.
- Schema changes.

## Not fixed: embedded objects in dictionaries

The random test with conflicting clients was given more to do: embedded objects in
dictionaries, and sets that hold numbers of different types. It failed, and it
failed just as often with compaction turned off, so this is older.

- When two clients put an embedded object under the same key of a dictionary at the
  same time, or one does while another changes the object that is there, they can
  end up with different data. The server can also refuse an upload with
  `ArrayInsert: Index out of bounds`, and that client cannot continue. Merging
  regards creating an embedded object as something that does nothing if there is
  one, as is true for a property. Applying it to a dictionary replaces the object.
- Two clients that insert 1 and 1.0 into the same set at the same time can end up
  with a different one of the two.

`RandomWriter` leaves both out when there are conflicts, so that the test can find
other problems.

The tests had not seen any of this because `compare_groups()` did not look into
these collections. It does now.
