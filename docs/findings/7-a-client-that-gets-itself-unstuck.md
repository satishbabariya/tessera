# A client that gets itself unstuck

Date: 2026-12-27
Task: a stuck client resets itself and tries to keep its unsent changes
Status: done

A client that cannot apply a download gets the same one the next time, and a
server that refuses an upload refuses it again.
[6-clients-that-ended-with-different-data.md](6-clients-that-ended-with-different-data.md)
measured that upgrading often does not help, and that downloading into a new file
always does. So that is what the client does now: a client reset, which existed for
clients that the server does not know anymore. The protocol and the file formats
do not change.

## Not making a change twice

A reset downloads the data into a new file and makes the changes again that were
not uploaded. What the client believes about that can be out of date: the server
may have a change and not have confirmed it. Adding 5 to a number again, or adding
an element to a list again, is wrong then. The server confirms in DOWNLOAD
messages, which are exactly what a stuck client does not get any further with.

So the client asks first:

- **If it cannot apply a download**, it goes on uploading, and reads from the
  DOWNLOAD messages only what the server has. It resets when the server has
  everything. Usually nothing is left to make again then.
- **If the server refuses an upload**, it binds again without uploading. The first
  DOWNLOAD message tells what the server has. The rest is made again.

## What it cannot keep

A change to an object that somebody else has deleted has no place to go. The same
is true for a list that somebody else has replaced with a number, and so on. The
normal merge drops such changes as well. The difference is that after a reset the
application gets a list of them, in the error `SyncChangesNotRecovered`.

If recovering does not work at all, for instance because the application has
removed a property that the server has, the mode `Recover` stops with
`AutoClientResetFailed` and keeps the file. `RecoverOrDiscard` drops the changes
and reports them.

## Recovering lost changes

A new random test, `ClientReset_RandomChanges`, resets a file while nobody else has
changed anything. Nothing may be lost then, but in 100 runs for each of seven kinds
of changes, up to 10 lost something. The causes:

- To recover a change inside a list, the list is sometimes copied as a whole. That
  was done at the first such change and not again for later ones, and what was
  remembered about a list stayed when the list was replaced.
- Two lists could count as the same or not depending on the order in which they
  were compared: the order of the paths was not a strict one.
- Object keys were compared across files. They mean something only inside one file.
- 1 and 1.0 counted as the same value.

After the fixes, none of 15,400 runs failed.

## The server took refused changes for changes that it has

When a client connects, the server adds to what is in the file what it is still
working on. It did not remove refused changesets from that, so until it had
something else to do for the same file, it told the next session of that client
that it has them. It then ignored them when they came again, in every version up to
0.11.0, and nobody got to know. A client that seemed to have got unstuck by
connecting again could in fact have lost its changes.

Only the test with real clients found this, because the tests in the suite never
connected again after a refusal.

## Real clients

Two clients of 0.10.0 and a new one made random changes offline and synced through
a new server. Each time that an old one got stuck, its file was opened with the new
version. Afterwards it was compared with a new download, and every transaction had
to be there, which was marked with an object of its own.

| Changes at the same time to | Stuck | Not stuck after the upgrade, without a reset | After a reset | of these, with losses reported |
|---|---|---|---|---|
| Dictionaries of embedded objects | 46 | 0 | 46 | 1 |
| Lists and dictionaries in `Mixed` | 45 | 7 | 38 | 15 |
| Lists of embedded objects | 32 | 29 | 3 | 0 |
| Other kinds, and everything together | 0 | | | |

These are 1,000 runs. In all 123, the client could go on in both directions, had
the same data as a new download, and none of its transactions was missing.

## What is left

- A client whose data differs without being stuck is not repaired. Nothing tells it
  that it differs.
- Resets for other reasons, such as a client that was away for too long, do not ask
  first, because the server refuses to talk to such a client. If a confirmation was
  lost just before that, a change can still be made twice.
- If the application ends between the reset and the call of the error handler, the
  list of lost changes is gone. The log says that there were some, but not always
  which.
- A client whose own file was replaced with an older copy still stops, with
  `SyncProtocolInvariantFailed`, if the server has more from it than the copy has.
