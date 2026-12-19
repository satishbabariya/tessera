# Flexible sync is removed, and what that left behind

Date: 2026-12-19
Task: Phase 1, the first item carried from Phase 0b
Status: done

## What was removed

[0a-flx-deferred.md](0a-flx-deferred.md) put the count at ~394 references and
2,974 lines, woven through the session lifecycle. Both figures held. Removed:

| | |
|---|---|
| `sync/subscriptions.{hpp,cpp}` | `SubscriptionStore`, `SubscriptionSet`, and the installed header -- the package is 200 headers, and `tools/api-entry-points.txt` lists 35 |
| `sync/noinst/migration_store.*` | PBS-to-FLX migration and its rollback |
| `sync/noinst/pending_bootstrap_store.*` | Batched FLX bootstrap download |
| `sync/noinst/sync_schema_migration.*` | Server-driven schema migration, an FLX feature |
| `SyncConfig::FLXSyncEnabled`, `flx_sync_requested`, `flx_bootstrap_batch_size_bytes`, `subscription_initializer`, `rerun_init_subscription_on_open` | The configuration that selected all of the above |
| `Realm::get_latest_subscription_set`, `get_active_subscription_set` | Threw `IllegalOperation` for every realm that was not FLX, which is now every realm |
| `sync::Session`'s two store arguments | `Session(Client&, DBRef, Config&&)`; every caller in the tree passed `nullptr, nullptr` |
| `ProtocolErrorInfo::Action::MigrateToFLX`, `RevertToPBS`, `MigrateSchema` | Client-side handling of three server actions only Atlas sent |
| The `io.tessera.query-sync#` subprotocol, QUERY and QUERY_ERROR messages, the FLX forms of BIND, IDENT and DOWNLOAD | The FLX wire dialect. The client now speaks one dialect |
| `apply-to-state --flx-sync` | A debugging tool's flag for parsing FLX DOWNLOAD headers |

The sync client's session lifecycle is now one path instead of two:
`m_is_flx_sync_session` branched BIND, IDENT, DOWNLOAD, UPLOAD and send
scheduling, and `ServerEndpoint` carried a mode that split connections by
dialect.

## The prediction that held

[0a-i1-i2-flx-boundary.md](0a-i1-i2-flx-boundary.md) said core replication was
entirely FLX-free and that client reset's coupling to it was six lines. Both
true. `perform_client_reset` lost one parameter, which non-FLX callers already
passed as `nullptr`, and the eight lines that marked subscription sets complete
after a reset.

## The coverage that nearly went with it

`test_sync_subscriptions.cpp` held three tests that were not about
subscriptions: `Sync_SyncMetadataSchemaVersionsReader`,
`Sync_SyncMetadataSchemaVersions` and `Sync_SyncMetadataSchemaVersions_LegacyTable`.
They cover the `SyncMetadataSchemaVersions` table. Deleting the file deleted
them, and the suite still passed, because nothing else covers that table.

They were found by listing every removed test name rather than by counting, and
now live in `test/test_sync_metadata_schema.cpp`. A file named for the feature
being removed is not evidence that everything in it belongs to that feature.

**Correction (made after this PR merged, from review).** This section first
said the versions table was used by `PendingResetStore` and so by every client
reset. It is not. `PendingResetStore` uses the generic schema helpers in
`sync_metadata_schema.cpp` (`create_sync_metadata_schema`,
`try_load_sync_metadata_schema`) for its own table, and never touches
`SyncMetadataSchemaVersions`. With the subscription, bootstrap and migration
stores gone, nothing outside its own file and its tests uses that class, and
the `c_flx_subscription_store`, `c_pending_bootstraps` and
`c_flx_migration_store` names beside it are unused too. Keeping the tests did
no harm, but they protect code with no caller. The class, its tests and those
names were removed in a follow-up, together with the now-unused
`c_pending_reset_store` name.

## Deliberately left

The validation mode, asymmetric tables, `query_version`, the bootstrap hook
events and the four error codes below were settled in Phase 2; see
[2-asymmetric-tables-and-flx-leftovers.md](2-asymmetric-tables-and-flx-leftovers.md).

| | Why |
|---|---|
| `ProtocolError` codes 113, 232, 234, 235, 236 and `get_current_protocol_version() == 14` | They are wire protocol, not client behaviour. Choosing Tessera's protocol version and pruning the codes is the next Phase 1 item, done once with `docs/protocol.md` |
| The server's `PBS_FLX_MIGRATION_PROTOCOL_VERSION` | Same: server-side protocol negotiation |
| `SchemaValidationMode::SyncFLX` and asymmetric tables | Asymmetric (`TopLevelAsymmetric`) tables were only accepted under FLX validation. With FLX gone, a synchronized realm can no longer declare one, and the `Asymmetric Object` test case that opened an FLX realm to exercise them was removed. The table type itself is a storage-engine feature and its removal is a separate decision |
| `query_version` and `download_estimate` in progress notification | Plumbed through four layers and the public progress callback signature. Always 0 and computed from bytes now, respectively. Removing them changes a callback type consumers implement |
| `SyncClientHookEvent::Bootstrap*` | Nothing emits them now. They are an enumeration consumers may switch over |
| Error codes `SubscriptionFailed`, `NoSubscriptionForWrite`, `InvalidSubscriptionQuery`, `SyncSchemaMigrationError` | Public error code values; renumbering or removing them is an API decision |
| Metadata group names `flx_subscription_store`, `pending_bootstraps`, `flx_migration_store` | Files written before this change may hold those rows. They are strings, and cost nothing |
| `PendingResetStore` values 3 and 4 | Were `MigrateToFLX` and `RevertToPBS`. A file still carrying either now reads back as no action instead of failing to load |

## Test counts

Removed, by name: 14 subscription store tests, 2 pending bootstrap tests, 3
protocol codec tests for FLX messages, 3 client reset tests about subscription
state (one of them `TEST_TYPES` over two modes), 2 instantiations of
`ClientReset_TrackReset` for the FLX actions, and the `Asymmetric Object` object
store test case. Restored, as above: 3. `ClientReset_Recover_RecoverableChangesOnListsAfterUnrecoverableAreNotDuplicated`
was kept: it used a pending subscription only to put two local writes into
separate recovery passes, and two commits do that on their own.
