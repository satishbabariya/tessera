// Asymmetric tables over partition-based sync, against the Tessera server.
//
// An asymmetric table is write-only from the client's side: objects created in
// it are uploaded and then removed locally, so the server accumulates them and
// no client ever downloads them. Upstream allowed these only under flexible
// sync, because only Atlas ingested them. The Tessera server stores them like
// any other table, so they work over partition-based sync too.

#include <util/test_file.hpp>
#include <util/test_utils.hpp>
#include <util/sync/sync_test_utils.hpp>

#include <tessera/group.hpp>
#include <tessera/object-store/property.hpp>
#include <tessera/object-store/schema.hpp>
#include <tessera/object-store/shared_db.hpp>

#include <catch2/catch_all.hpp>

// Note: wait_for_upload() and wait_for_download() return true on *failure*.

using namespace tessera;

namespace {

const Schema schema{
    {"reading",
     ObjectSchema::ObjectType::TopLevelAsymmetric,
     {{"_id", PropertyType::Int, Property::IsPrimary{true}},
      {"value", PropertyType::Int},
      {"location", PropertyType::Object | PropertyType::Nullable, "location"}}},
    {"location", ObjectSchema::ObjectType::Embedded, {{"name", PropertyType::String}}},
};

// Reads the server's copy of a partition directly from its file.
size_t objects_on_server(TestSyncManager& tsm, const std::string& partition, StringData table_name)
{
    Group group(tsm.sync_server().local_root_dir() + "/" + partition + ".tess");
    auto table = group.get_table(table_name);
    REQUIRE(table);
    CHECK(table->is_asymmetric());
    return table->size();
}

} // namespace

TEST_CASE("asymmetric tables: objects reach the server and leave the client", "[sync][asymmetric]") {
    TestSyncManager tsm;
    SyncTestFile config(tsm, "partition", schema);
    auto realm = Realm::get_shared_realm(config);

    realm->begin_transaction();
    auto table = realm->read_group().get_table("class_reading");
    for (int64_t i = 0; i < 5; ++i) {
        auto obj = table->create_object_with_primary_key(i);
        obj.set("value", i * 10);
        obj.create_and_set_linked_object(table->get_column_key("location")).set("name", "site");
    }
    realm->commit_transaction();

    // Removed locally as soon as the write commits...
    CHECK(table->size() == 0);
    CHECK(realm->read_group().get_table("class_location")->size() == 0);

    // ...and present on the server once uploaded, embedded objects included.
    REQUIRE_FALSE(wait_for_upload(*realm));
    CHECK(objects_on_server(tsm, "partition", "class_reading") == 5);
    CHECK(Group(tsm.sync_server().local_root_dir() + "/partition.tess").get_table("class_location")->size() == 5);
}

TEST_CASE("asymmetric tables: no client downloads them", "[sync][asymmetric]") {
    TestSyncManager tsm;
    {
        SyncTestFile config(tsm, "partition", schema);
        auto realm = Realm::get_shared_realm(config);
        realm->begin_transaction();
        realm->read_group().get_table("class_reading")->create_object_with_primary_key(int64_t(1));
        realm->commit_transaction();
        REQUIRE_FALSE(wait_for_upload(*realm));
    }
    REQUIRE(objects_on_server(tsm, "partition", "class_reading") == 1);

    SyncTestFile config(tsm, "partition", schema);
    auto realm = Realm::get_shared_realm(config);
    REQUIRE_FALSE(wait_for_download(*realm));
    realm->refresh();
    CHECK(realm->read_group().get_table("class_reading")->size() == 0);
}
