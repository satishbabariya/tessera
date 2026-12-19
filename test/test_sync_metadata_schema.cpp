#include <tessera/transaction.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/sync/noinst/sync_metadata_schema.hpp>

#include "test.hpp"
#include "util/test_path.hpp"

// These tests lived in test_sync_subscriptions.cpp, which was deleted with the
// flexible sync subscription store. The metadata schema versions table they
// cover is not part of flexible sync -- PendingResetStore, which client reset
// uses, keeps its version there too -- so they were moved here rather than
// deleted along with their neighbours.
//
// The group names below (flx_subscription_store, pending_bootstraps,
// flx_migration_store) are rows that files written before flexible sync was
// removed may still hold. They are used here as arbitrary group names.

namespace tessera::sync {

// Copied from sync_metadata_schema.cpp
constexpr static std::string_view c_flx_metadata_table("flx_metadata");
constexpr static std::string_view c_meta_schema_version_field("schema_version");

static void create_legacy_metadata_schema(DBRef db, int64_t version)
{
    // Create the legacy table
    TableKey legacy_table_key;
    ColKey legacy_version_key;
    std::vector<SyncMetadataTable> legacy_table_def{
        {&legacy_table_key, c_flx_metadata_table, {{&legacy_version_key, c_meta_schema_version_field, type_Int}}}};
    auto tr = db->start_write();
    create_sync_metadata_schema(*tr, &legacy_table_def);
    tr->commit_and_continue_writing();
    auto legacy_meta_table = tr->get_table(legacy_table_key);
    auto legacy_object = legacy_meta_table->create_object();
    // Set the legacy version, which will be converted to the flx subscription store version
    legacy_object.set(legacy_version_key, version);
    tr->commit();
}

TEST(Sync_SyncMetadataSchemaVersionsReader)
{
    SHARED_GROUP_TEST_PATH(sub_store_path)
    DBRef db = DB::create(make_client_replication(), sub_store_path);
    std::string schema_group_name = "schema_group_name";
    int64_t version = 123;
    int64_t legacy_version = 345;

    {
        auto tr = db->start_read();
        // Verify opening a reader on an unitialized versions table returns uninitialized
        SyncMetadataSchemaVersionsReader reader(tr);
        auto schema_version = reader.get_version_for(tr, schema_group_name);
        CHECK(!schema_version);
    }

    {
        auto tr = db->start_read();
        // Initialize the schema versions table and set a schema version
        SyncMetadataSchemaVersions schema_versions(tr);
        tr->promote_to_write();
        schema_versions.set_version_for(tr, schema_group_name, version);
        tr->commit_and_continue_as_read();
        auto schema_version = schema_versions.get_version_for(tr, schema_group_name);
        CHECK(schema_version);
        CHECK(*schema_version == version);
    }

    {
        auto tr = db->start_read();
        // Verify opening a reader on an initialized versions table returns initialized
        SyncMetadataSchemaVersionsReader reader(tr);
        auto schema_version = reader.get_version_for(tr, schema_group_name);
        CHECK(schema_version);
        CHECK(*schema_version == version);
    }

    // Create the legacy metadata schema table
    create_legacy_metadata_schema(db, legacy_version);
    {
        auto tr = db->start_read();
        // Verify opening a reader with legacy data returns uninitialized
        SyncMetadataSchemaVersionsReader reader(tr);
        auto schema_version = reader.get_version_for(tr, schema_group_name);
        CHECK(!schema_version);
    }

    // Test case where both tables exist in database
    {
        auto tr = db->start_read();
        // Initialize the schema versions table and verify the converted flx subscription store version
        SyncMetadataSchemaVersions schema_versions(tr);
        auto schema_version = schema_versions.get_version_for(tr, internal_schema_groups::c_flx_subscription_store);
        CHECK(schema_version);
        CHECK(*schema_version == legacy_version);
        // Verify the legacy table has been deleted after the conversion
        CHECK(!tr->has_table(c_flx_metadata_table));
    }
}

TEST(Sync_SyncMetadataSchemaVersions)
{
    SHARED_GROUP_TEST_PATH(sub_store_path)
    DBRef db = DB::create(make_client_replication(), sub_store_path);
    int64_t flx_version = 234, flx_version2 = 77777;
    int64_t btstrp_version = 567, btstrp_version2 = 888888;
    int64_t mig_version = 890, mig_version2 = 9999999;

    auto check_version = [this, &db](SyncMetadataSchemaVersionsReader& schema_versions,
                                     const std::string_view& group_name, int64_t expected_version) {
        auto tr = db->start_read();
        auto schema_version = schema_versions.get_version_for(tr, group_name);
        CHECK(schema_version);
        CHECK(*schema_version == expected_version);
    };

    {
        // Initialize the table and write values
        auto tr = db->start_read();
        SyncMetadataSchemaVersions schema_versions(tr);
        tr->promote_to_write();
        schema_versions.set_version_for(tr, internal_schema_groups::c_flx_subscription_store, flx_version);
        schema_versions.set_version_for(tr, internal_schema_groups::c_pending_bootstraps, btstrp_version);
        schema_versions.set_version_for(tr, internal_schema_groups::c_flx_migration_store, mig_version);
        tr->commit();

        check_version(schema_versions, internal_schema_groups::c_flx_subscription_store, flx_version);
        check_version(schema_versions, internal_schema_groups::c_pending_bootstraps, btstrp_version);
        check_version(schema_versions, internal_schema_groups::c_flx_migration_store, mig_version);
    }

    {
        // Re-read the data and verify the values
        auto tr = db->start_read();
        SyncMetadataSchemaVersions schema_versions(tr);

        check_version(schema_versions, internal_schema_groups::c_flx_subscription_store, flx_version);
        check_version(schema_versions, internal_schema_groups::c_pending_bootstraps, btstrp_version);
        check_version(schema_versions, internal_schema_groups::c_flx_migration_store, mig_version);
    }

    {
        // Write new values and verify the values
        auto tr = db->start_read();
        SyncMetadataSchemaVersions schema_versions(tr);
        tr->promote_to_write();
        schema_versions.set_version_for(tr, internal_schema_groups::c_flx_subscription_store, flx_version2);
        tr->commit_and_continue_writing();
        schema_versions.set_version_for(tr, internal_schema_groups::c_pending_bootstraps, btstrp_version2);
        tr->commit_and_continue_writing();
        schema_versions.set_version_for(tr, internal_schema_groups::c_flx_migration_store, mig_version2);
        tr->commit();

        check_version(schema_versions, internal_schema_groups::c_flx_subscription_store, flx_version2);
        check_version(schema_versions, internal_schema_groups::c_pending_bootstraps, btstrp_version2);
        check_version(schema_versions, internal_schema_groups::c_flx_migration_store, mig_version2);
    }

    {
        // Re-read the data and verify the new values with a reader
        auto tr = db->start_read();
        SyncMetadataSchemaVersionsReader schema_versions(tr);

        check_version(schema_versions, internal_schema_groups::c_flx_subscription_store, flx_version2);
        check_version(schema_versions, internal_schema_groups::c_pending_bootstraps, btstrp_version2);
        check_version(schema_versions, internal_schema_groups::c_flx_migration_store, mig_version2);
    }
}

TEST(Sync_SyncMetadataSchemaVersions_LegacyTable)
{
    SHARED_GROUP_TEST_PATH(sub_store_path)
    DBRef db = DB::create(make_client_replication(), sub_store_path);
    int64_t version = 678;

    // Create the legacy metadata schema table
    create_legacy_metadata_schema(db, version);
    {
        auto tr = db->start_read();
        // Converts the legacy table to the unified table
        SyncMetadataSchemaVersions schema_versions(tr);
        auto schema_version = schema_versions.get_version_for(tr, internal_schema_groups::c_flx_subscription_store);
        CHECK(schema_version);
        CHECK(*schema_version == version);
        // Verify the legacy table has been deleted after the conversion
        CHECK(!tr->has_table(c_flx_metadata_table));
    }
}

} // namespace tessera::sync
