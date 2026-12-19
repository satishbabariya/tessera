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
was marked asymmetric, and a second client on the same partition downloaded 0.
That is exactly the write-only ingest the table type exists for.

So asymmetric tables are now accepted under `SchemaValidationMode::SyncPBS` and
still refused in a local realm. Two tests in
`test/object-store/sync/asymmetric.cpp` hold the behaviour: objects (with
embedded objects) reach the server's file and leave the client's, and a fresh
client downloads none of them.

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

Client reset of a realm with asymmetric tables. Objects in them never stay on
the client, so there is nothing local to recover except writes not yet
uploaded, which recovery replays like any other. That is an argument, not a
measurement.
