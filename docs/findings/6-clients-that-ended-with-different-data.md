# Clients that ended with different data

Date: 2026-12-26
Task: the conflicts that 0.10.0 listed as not merged correctly
Status: done

[5-lists-that-keep-changing.md](5-lists-that-keep-changing.md) found that for four
kinds of data, clients that change the same thing at the same time can have
different data for good, or can no longer upload. There was no single cause. This
is what was wrong, and what found it.

## The test

`Transform_RandomConflicts` runs a server and three clients in one process,
without a network, and lets them change the same few objects while they are not up
to date. It makes thousands of runs a minute, so a failure that happens once in
10,000 is found, and its seed repeats it. It can also be limited to a few kinds of
changes. Of 1,000 such runs for each kind, before and after:

| Changes at the same time to | Before | After |
|---|---|---|
| Lists and dictionaries in `Mixed` | 147 | 0 |
| Lists of embedded objects | 163 | 0 |
| Dictionaries of embedded objects | 887 | 0 |
| Sets of `Mixed` with numbers of different types | 439 | 0 |
| Everything together | 64 | 0 |

After the fixes, none of 85,000 runs in 17 combinations failed.

Sets of links did not fail here before the fixes either. The comparison in the
tests was wrong about links: it compared object keys, which mean something only
inside one file. It now compares the primary keys. That can be why sets of links
were on the list.

## In the merge rules

- **An instruction inside an element that another client moved** went to the wrong
  element. Two arguments of `merge_get_vs_move()` were in the wrong order. This is
  also where `ArrayMove to same location` came from.
- **Two clients create a list, a dictionary or an embedded object in the same
  place.** They become one, so both instructions were kept as harmless. But if one
  client replaces it with something else afterwards, the late instruction of the
  other one makes an empty one there again. Now both are dropped: each side has it
  already.
- **Clearing a list inside a list** ignored that the other client had inserted,
  moved or erased elements of the outer list. A comment said that the instruction
  has no index in its path, which was true before lists could be nested.
- **Erasing from a set** compared strings by their number in the changeset. Those
  of two changesets have nothing to do with each other, so erasing "a" here and
  "b" there could count as the same.
- **1 and 1.0** are one element of a set, but were merged as two.

## In what is sent

- A new embedded object in a dictionary, in the place of an older one, was not
  told apart from creating one where there was none. It now sends an erasure
  first, as lists and properties always did.
- Setting a list where there is one already does nothing, but was sent, and undid
  what another client had put there instead.

## In the storage

These need no sync. The random changes found them because they nest deeper and
have links in `Mixed`.

- Replacing a list or dictionary inside another one left behind the backlinks of
  the links in it. The linked object then said that it was linked to from an
  object that does not.
- Clearing a list of `Mixed` lost the space of some arrays that no element used
  anymore.
- An element with a nested collection has a random key, and 0 means none. In rare
  cases the key was 0, and then another element was found in its place.
- An object that was deleted elsewhere is kept as long as there are links to it.
  Setting the same link again removed the old one first, and with it the object,
  and failed.

## Old and new versions together

Nothing changes in the protocol or in the files. But two sides that merge by
different rules can come to different results, so clients and servers should be
upgraded together. The same test, with old merge rules on one side (runs that
failed, of 1,000):

| | Old with old | New server, old clients | Old server, new clients |
|---|---|---|---|
| Lists and dictionaries in `Mixed` | 147 | 184 | 128 |
| Lists of embedded objects | 163 | 127 | 110 |
| Dictionaries of embedded objects | 887 | 676 | 711 |
| Sets of `Mixed` | 439 | 423 | 417 |
| Everything together | 64 | 27 | 38 |
| Lists of integers, sets of integers, dictionaries of values, links | 0 | 0 | 0 |

A failed run is one where the data differs, or where one side could not apply what
it got. An example of the second: one client erases a key, and another one clears
the list there later. An old server refuses that upload. A new one accepts it, and
the list comes back empty, but an old client that has erased the key cannot apply
that, and downloads nothing more. A new client can.

The first row is worse than before with a new server and old clients. It comes
from the rule for two clients that create the same collection. Without that rule,
107 of 2,000 runs still fail when all are new.

## Upgrading a client that is stuck

Date: 2026-12-27

The example above suggests that a client that is stuck only needs the new version.
That is true for the example, but often not otherwise. Clients of 0.10.0 made
random changes offline, and synced with a server over a connection. Those that
could no longer upload or download were opened again with the new version:

| | Runs | Clients stuck | Not stuck after the upgrade |
|---|---|---|---|
| New server, old clients, dictionaries of embedded objects | 210 | 19 | 5 |
| New server, old clients, lists and dictionaries in `Mixed` | 255 | 4 | 0 |
| New server, old clients, other kinds and everything together | 215 | 0 | |
| Old server, old clients, dictionaries of embedded objects | 80 | 24 | 16 |
| New server, new clients, the first two kinds | 80 | 0 | |

In the fourth row the server was upgraded too, before the clients.

The new version does not repair what the old one has merged or is about to upload.
If the data of the client already differs, the next changes can still not fit. Some
of the clients that did go on got stuck again later.

The server was never damaged: a new file could be downloaded in every run in which
a client got stuck. So what helps is to delete the local file and to download it
again. Changes that the client had not uploaded are lost then.
