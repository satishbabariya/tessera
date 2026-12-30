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
#include <tessera/object-store/database.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/util/hex_dump.hpp>
#include <tessera/util/logger.hpp>

#include <catch2/catch_all.hpp>

#include <atomic>
#include <mutex>
#include <string>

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

// Keeps the changesets the sync client logs at trace level, which it does for
// every changeset it downloads, as hex.
struct ChangesetCapture : util::Logger {
    std::mutex mutex;
    std::string received;
    std::atomic<bool> capturing{false};

    void do_log(const util::LogCategory&, Level, const std::string& message) override
    {
        if (capturing && message.find("Changeset") != std::string::npos) {
            std::lock_guard lock(mutex);
            received += message;
            received += '\n';
        }
    }
};

std::string as_logged_hex(const std::string& s)
{
    return util::hex_dump(s.data(), s.size());
}

} // namespace

TEST_CASE("asymmetric tables: objects reach the server and leave the client", "[sync][asymmetric]") {
    TestSyncManager tsm;
    SyncTestFile config(tsm, "partition", schema);
    auto database = Database::get_shared_database(config);

    database->begin_transaction();
    auto table = database->read_group().get_table("class_reading");
    for (int64_t i = 0; i < 5; ++i) {
        auto obj = table->create_object_with_primary_key(i);
        obj.set("value", i * 10);
        obj.create_and_set_linked_object(table->get_column_key("location")).set("name", "site");
    }
    database->commit_transaction();

    // Removed locally as soon as the write commits...
    CHECK(table->size() == 0);
    CHECK(database->read_group().get_table("class_location")->size() == 0);

    // ...and present on the server once uploaded, embedded objects included.
    REQUIRE_FALSE(wait_for_upload(*database));
    CHECK(objects_on_server(tsm, "partition", "class_reading") == 5);
    CHECK(Group(tsm.sync_server().local_root_dir() + "/partition.tess").get_table("class_location")->size() == 5);
}

TEST_CASE("asymmetric tables: no client downloads them", "[sync][asymmetric]") {
    TestSyncManager tsm;
    SyncTestFile writer_config(tsm, "partition", schema);
    auto writer = Database::get_shared_database(writer_config);
    REQUIRE_FALSE(wait_for_upload(*writer));

    // What a fresh client downloads from this partition: the writer's
    // schema, and the objects if any reached the history. The table is
    // emptied when the download commits, so its size alone could not tell
    // the two apart; the number of changesets received can.
    auto changesets_a_new_client_downloads = [&] {
        SyncTestFile config(tsm, "partition", schema);
        auto changesets = std::make_shared<std::atomic<size_t>>(0);
        config.sync_config->on_sync_client_event_hook = [changesets](std::weak_ptr<SyncSession>,
                                                                     const SyncClientHookData& data) {
            if (data.event == SyncClientHookEvent::DownloadMessageReceived)
                *changesets += data.num_changesets;
            return SyncClientHookAction::NoAction;
        };
        auto database = Database::get_shared_database(config);
        REQUIRE_FALSE(wait_for_download(*database));
        database->refresh();
        CHECK(database->read_group().get_table("class_reading")->size() == 0);
        return changesets->load();
    };
    const size_t schema_only = changesets_a_new_client_downloads();

    writer->begin_transaction();
    auto table = writer->read_group().get_table("class_reading");
    for (int64_t i = 0; i < 5; ++i)
        table->create_object_with_primary_key(i).set("value", i);
    writer->commit_transaction();
    REQUIRE_FALSE(wait_for_upload(*writer));
    REQUIRE(objects_on_server(tsm, "partition", "class_reading") == 5);

    // The objects are on the server, and nothing more is sent.
    CHECK(changesets_a_new_client_downloads() == schema_only);
}

TEST_CASE("asymmetric tables: a transaction that also writes an ordinary table", "[sync][asymmetric]") {
    // The server removes the asymmetric half and keeps the rest, renumbering
    // the strings the changeset interned; the ordinary half must still arrive
    // intact.
    const Schema mixed{
        {"event",
         ObjectSchema::ObjectType::TopLevelAsymmetric,
         {{"_id", PropertyType::String, Property::IsPrimary{true}}, {"detail", PropertyType::String}}},
        {"note", {{"_id", PropertyType::String, Property::IsPrimary{true}}, {"text", PropertyType::String}}},
    };
    TestSyncManager::Config tsm_config;
    tsm_config.start_sync_client = false;
    TestSyncManager tsm(tsm_config);
    auto capture = std::make_shared<ChangesetCapture>();
    capture->set_level_threshold(util::Logger::Level::trace);
    tsm.sync_manager()->set_logger_factory([capture](util::Logger::Level) {
        return capture;
    });
    SyncTestFile writer_config(tsm, "partition", mixed);
    auto writer = Database::get_shared_database(writer_config);
    writer->begin_transaction();
    writer->read_group()
        .get_table("class_event")
        ->create_object_with_primary_key("secret-device-id")
        .set("detail", "secret detail");
    writer->read_group().get_table("class_note")->create_object_with_primary_key("hello").set("text", "world");
    writer->commit_transaction();
    REQUIRE_FALSE(wait_for_upload(*writer));
    REQUIRE(objects_on_server(tsm, "partition", "class_event") == 1);

    capture->capturing = true;
    SyncTestFile reader_config(tsm, "partition", mixed);
    auto reader = Database::get_shared_database(reader_config);
    REQUIRE_FALSE(wait_for_download(*reader));
    reader->refresh();
    auto notes = reader->read_group().get_table("class_note");
    REQUIRE(notes->size() == 1);
    auto note = notes->begin();
    CHECK(note->get_primary_key().get_string() == "hello");
    CHECK(note->get<String>("text") == "world");
    CHECK(reader->read_group().get_table("class_event")->size() == 0);

    // And the bytes it received hold the ordinary object's key and none of
    // the asymmetric object's strings.
    std::lock_guard lock(capture->mutex);
    REQUIRE(capture->received.find(as_logged_hex("hello")) != std::string::npos);
    CHECK(capture->received.find(as_logged_hex("secret-device-id")) == std::string::npos);
    CHECK(capture->received.find(as_logged_hex("secret detail")) == std::string::npos);
}
