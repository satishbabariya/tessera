# Asymmetric tables work over partition-based sync, and the rest of FLX's API is gone

Date: 2026-12-19
Task: Phase 2, the items [1-flx-removed.md](1-flx-removed.md) deliberately left
Status: done

## Asymmetric tables were not FLX's to lose

`1-flx-removed.md` left `SchemaValidationMode::SyncFLX` in place because
removing it decided the fate of asymmetric tables: they were accepted only
under FLX validation, so with FLX gone no synchronized realm could declare one,
and a local realm never could. The type survived in the schema API with no
configuration that accepted it.

The rejection under partition-based sync was upstream's rule, not the engine's.
Upstream allowed asymmetric tables only with flexible sync because Atlas Device
Sync only ingested them there. Nothing in the client or the merge engine is
FLX-specific about them:

- `Table::create_object` removes an asymmetric object once the write commits
  when the history is a sync client's (`table.cpp`), so the client keeps none;
- the changeset carries `is_asymmetric` on `AddTable`, and the transform and
  applier honour it;
- the Tessera server applies the changeset like any other, so it keeps every
  object.

Measured before changing anything, by relaxing the validation and syncing five
objects: the client's table held 0 after commit, the server's file held 5 and
was marked asymmetric, and a second client on the same partition ended with 0.

That last number was the wrong measurement. The second client's table was
empty because a sync client empties an asymmetric table whenever it commits,
including when it commits a download. It had *received* the objects. The
server recorded the uploaded changeset in its history unchanged, and history
is what every other client downloads, so each object went over the wire to
every client on the partition and sat in its file until the download
committed. Counting changesets showed it: a fresh client downloaded two where
the schema alone gives one. (CodeRabbit traced this on the pull request; the
count confirmed it.)

So the server now applies an uploaded changeset in full and records it in its
history without the instructions that target asymmetric tables, judged by the
table's type in the server's own file. A changeset left empty is skipped when
downloads are served, as empty ones already were.

Removing the instructions was not enough when the same transaction also wrote
an ordinary table. `ChangesetEncoder::encode_single` emits every string the
changeset interned, whether or not a remaining instruction uses it, and string
primary keys and dictionary keys are interned. So an asymmetric object with a
string `_id` written beside an ordinary object would have sent that `_id` to
everyone. (CodeRabbit traced this one too.) When the server removes anything,
it now encodes with `encode_single_without_unreferenced_strings`, which emits
only the strings the remaining instructions use, renumbered.
`ChangesetEncoding_WithoutUnreferencedStrings` checks that the removed
strings are absent from the bytes, that `encode_changeset` would have kept
them, and that what remains decodes unchanged. An object-store test writes both
kinds of object in one transaction, checks that the ordinary one arrives
intact through the renumbering, and searches the hex the client logs for each
changeset it downloads: the ordinary object's key is there, the asymmetric
object's `_id` is not. With the server switched back to `encode_single`, that
search fails.

Asymmetric tables are now accepted under `SchemaValidationMode::SyncPBS` and
still refused in a local realm. Tests in
`test/object-store/sync/asymmetric.cpp` hold the behaviour: objects (with
embedded objects) reach the server's file and leave the client's, and a fresh
client downloads exactly as many changesets after the objects were written as
before. Without the server change that test fails with `2 == 1`.

## What went

| | |
|---|---|
| `SchemaValidationMode::SyncFLX` | The value 4 is not reused |
| `ErrorCodes::SubscriptionFailed`, `NoSubscriptionForWrite`, `InvalidSubscriptionQuery`, `SyncSchemaMigrationError` and their `RLM_ERR_*` values (1016, 1026, 1031, 1046) | Nothing raised them. The numbers stay reserved, as the protocol error codes' did |
| `NoSubscriptionForWrite` and `SyncSchemaMigrationFailed` exceptions | Nothing threw them |
| `SyncClientHookEvent::BootstrapMessageProcessed`, `BootstrapProcessed`, `BootstrapBatchAboutToProcess` | Nothing emitted them |
| `query_version` in `sync::Session::ProgressHandler`, `SyncClientHookData` and `SyncProgressNotifier` | Always 0. A progress handler now takes seven arguments, not eight |
| The two "flx streaming/non-streaming notifiers" test sections | They tested the query-version filter, which is gone |

`download_estimate` stays: it is computed from bytes and means what it says.
`DownloadBatchState` stays too: partition-based sync still sends it.

## Not tested

A client that erases an asymmetric table, or a column of one. The erase is
left out of the history like everything else aimed at that table, which is
right for clients that never had the table; nothing tests a client that did.

Client reset of a realm with asymmetric tables. Objects in them never stay on
the client, so there is nothing local to recover except writes not yet
uploaded, which recovery replays like any other. That is an argument, not a
measurement.
