// A client that can no longer synchronize resets itself.
//
// In these tests, a client gets into that state because something in its file is
// changed without replication. Then its data is not what the server thinks that it
// is, as after a conflict that was not merged correctly.

#include <util/event_loop.hpp>
#include <util/test_file.hpp>
#include <util/test_utils.hpp>
#include <util/sync/sync_test_utils.hpp>

#include <tessera/db.hpp>
#include <tessera/list.hpp>
#include <tessera/merge/instruction_replication.hpp>
#include <tessera/object-store/impl/database_coordinator.hpp>
#include <tessera/object-store/property.hpp>
#include <tessera/object-store/schema.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>
#include <tessera/object-store/thread_safe_reference.hpp>
#include <tessera/sync/noinst/pending_reset_store.hpp>

#include <catch2/catch_all.hpp>

// Note: wait_for_upload() and wait_for_download() return true on *failure*.

#include <atomic>
#include <mutex>

using namespace tessera;

namespace tessera {
class TestHelper {
public:
    static DBRef& get_db(SharedDatabase const& shared_database)
    {
        return Database::Internal::get_db(*shared_database);
    }
};
} // namespace tessera

namespace {

const Schema schema{
    {"object",
     {{"_id", PropertyType::Int, Property::IsPrimary{true}},
      {"count", PropertyType::Int},
      {"ints", PropertyType::Array | PropertyType::Int}}},
};

// What the callbacks use. If a test fails, they can be called after it has ended.
struct ClientState {
    std::string path;
    // While true, the changes that the server sends are lost. An error from the server ends this.
    std::atomic<bool> is_deaf{false};
    std::atomic<int> num_resets{0};
    std::mutex mutex;
    std::vector<SyncError> errors;
};

struct Client {
    std::shared_ptr<ClientState> state = std::make_shared<ClientState>();
    std::shared_ptr<tessera::TokenUser> user; // Windows has another TokenUser
    SyncTestFile config;
    SharedDatabase database;
    std::atomic<bool>& is_deaf = state->is_deaf;
    std::atomic<int>& num_resets = state->num_resets;

    Client(TestSyncManager& tsm, const std::string& name, std::optional<ClientResyncMode> mode = {},
           const Schema& schema = ::schema)
        : user(tessera::TokenUser::create(tsm.sync_manager(), name, "token"))
        , config(user, "partition", schema, [state = state](std::shared_ptr<SyncSession>, SyncError error) {
            std::lock_guard lock(state->mutex);
            state->errors.push_back(std::move(error));
        })
    {
        state->path = config.path;
        if (mode)
            config.sync_config->client_resync_mode = *mode;
        config.sync_config->notify_after_client_reset = [state = state](SharedDatabase, ThreadSafeReference, bool) {
            ++state->num_resets;
        };
        config.sync_config->on_sync_client_event_hook = [state = state](std::weak_ptr<SyncSession> weak_session,
                                                                        const SyncClientHookData& data) {
            // The session that downloads the fresh copy has the same hook
            auto session = weak_session.lock();
            bool is_main = session && session->path() == state->path;
            if (is_main && data.event == SyncClientHookEvent::ErrorMessageReceived)
                state->is_deaf = false;
            return is_main && state->is_deaf && data.event == SyncClientHookEvent::DownloadMessageReceived
                       ? SyncClientHookAction::EarlyReturn
                       : SyncClientHookAction::NoAction;
        };
        database = Database::get_shared_database(config);
    }

    std::vector<SyncError> errors()
    {
        std::lock_guard lock(state->mutex);
        return state->errors;
    }

    void write(util::FunctionRef<void(Table&)> fn)
    {
        database->begin_transaction();
        fn(*database->read_group().get_table("class_object"));
        database->commit_transaction();
    }

    // The server does not get to know about this
    void write_without_sync(util::FunctionRef<void(Table&)> fn)
    {
        auto repl = dynamic_cast<sync::SyncReplication*>(TestHelper::get_db(database)->get_replication());
        REQUIRE(repl);
        repl->set_short_circuit(true);
        write(fn);
        repl->set_short_circuit(false);
    }

    void sync()
    {
        REQUIRE_FALSE(wait_for_upload(*database));
        REQUIRE_FALSE(wait_for_download(*database));
        database->refresh();
    }

    void go_offline()
    {
        database->sync_session()->pause();
    }

    void go_online()
    {
        database->sync_session()->resume();
    }

    Obj object(int64_t id)
    {
        database->refresh();
        auto table = database->read_group().get_table("class_object");
        auto key = table->find_primary_key(id);
        return key ? table->get_object(key) : Obj();
    }

    int64_t count(int64_t id)
    {
        return object(id).get<Int>("count");
    }

    std::vector<int64_t> ints(int64_t id)
    {
        auto list = object(id).get_list<Int>("ints");
        std::vector<int64_t> values;
        for (size_t i = 0; i < list.size(); ++i)
            values.push_back(list.get(i));
        return values;
    }
};

using Ints = std::vector<int64_t>;

void add_int(Table& table, int64_t id, int64_t value)
{
    table.get_object_with_primary_key(id).get_list<Int>("ints").add(value);
}

void add_to_count(Table& table, int64_t id, int64_t value)
{
    table.get_object_with_primary_key(id).add_int(table.get_column_key("count"), value);
}

void remove_first_int(Table& table)
{
    table.get_object_with_primary_key(1).get_list<Int>("ints").remove(0);
}

} // namespace

TEST_CASE("client recovery", "[sync][client reset]") {
    TestSyncManager tsm;
    Client other(tsm, "other");
    other.write([](Table& table) {
        for (int id : {1, 2, 3})
            table.create_object_with_primary_key(id);
        for (int value : {10, 11, 12})
            add_int(table, 1, value);
    });
    other.sync();

    auto check_that_sync_works = [&](Client& client) {
        client.write([](Table& table) {
            add_int(table, 3, 100);
        });
        client.sync();
        other.sync();
        CHECK(other.ints(3) == Ints{100});
        for (int id : {1, 2, 3}) {
            REQUIRE(bool(client.object(id)) == bool(other.object(id)));
            if (!client.object(id))
                continue;
            CHECK(client.ints(id) == other.ints(id));
            CHECK(client.count(id) == other.count(id));
        }
        CHECK_FALSE(sync::PendingResetStore::has_pending_reset(*TestHelper::get_db(client.database)->start_frozen()));
        CHECK(client.user->pending_file_actions().empty());
    };

    SECTION("the server refuses an upload") {
        // Recovery is the default
        Client client(tsm, "client");
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        client.write([](Table& table) {
            add_int(table, 1, 13);
            add_to_count(table, 2, 5);
        });
        client.go_online();
        client.sync();

        CHECK(client.num_resets == 1);
        CHECK(client.errors().empty());
        CHECK(client.ints(1) == Ints{10, 11, 13, 12});
        CHECK(client.count(2) == 5);
        check_that_sync_works(client);
        CHECK(client.num_resets == 1);
    }

    SECTION("a download cannot be applied") {
        Client client(tsm, "client");
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        // If this were uploaded and then recovered as well, it would count twice
        client.write([](Table& table) {
            add_to_count(table, 2, 5);
            add_int(table, 2, 1);
        });
        other.write([](Table& table) {
            add_int(table, 1, 13);
            add_to_count(table, 2, 1);
        });
        other.sync();
        client.go_online();
        client.sync();

        CHECK(client.num_resets == 1);
        CHECK(client.errors().empty());
        CHECK(client.ints(1) == Ints{10, 11, 12, 13});
        CHECK(client.ints(2) == Ints{1});
        CHECK(client.count(2) == 6);
        check_that_sync_works(client);
        CHECK(client.num_resets == 1);
    }

    SECTION("a download cannot be applied, and nothing was changed offline") {
        Client client(tsm, "client");
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        other.write([](Table& table) {
            add_int(table, 1, 13);
        });
        other.sync();
        // The server answers this after the client has given up
        std::atomic<bool> is_download_complete{false};
        client.database->sync_session()->wait_for_download_completion([&](Status status) {
            CHECK(status.is_ok());
            CHECK(client.num_resets == 1);
            is_download_complete = true;
        });
        client.go_online();
        timed_wait_for([&] {
            return is_download_complete.load();
        });

        CHECK(client.errors().empty());
        CHECK(client.ints(1) == Ints{10, 11, 12, 13});
        check_that_sync_works(client);
        CHECK(client.num_resets == 1);
    }

    SECTION("changes that the server has, but has not confirmed, are not made twice") {
        Client client(tsm, "client");
        client.sync();
        client.is_deaf = true;
        client.write([](Table& table) {
            add_to_count(table, 2, 5);
        });
        timed_wait_for([&] {
            return other.count(2) == 5;
        });
        client.is_deaf = false;
        client.write_without_sync(remove_first_int);
        client.write([](Table& table) {
            add_int(table, 1, 13);
            add_to_count(table, 2, 1);
        });
        client.sync();

        CHECK(client.num_resets == 1);
        CHECK(client.errors().empty());
        CHECK(client.count(2) == 6);
        check_that_sync_works(client);
    }

    SECTION("the application gets to know what is lost") {
        Client client(tsm, "client");
        client.sync();
        client.is_deaf = true;
        other.write([](Table& table) {
            table.get_object_with_primary_key(2).remove();
        });
        other.sync();
        client.write_without_sync(remove_first_int);
        client.write([](Table& table) {
            add_int(table, 1, 13);
            table.get_object_with_primary_key(2).set("count", 5);
            add_int(table, 2, 1);
        });
        timed_wait_for([&] {
            return client.num_resets == 1;
        });
        client.sync();

        CHECK(client.num_resets == 1);
        CHECK(client.ints(1) == Ints{10, 11, 13, 12});
        CHECK_FALSE(client.object(2));
        timed_wait_for([&] {
            return !client.errors().empty();
        });
        auto errors = client.errors();
        REQUIRE(errors.size() == 1);
        CHECK(errors[0].status == ErrorCodes::SyncChangesNotRecovered);
        CHECK_FALSE(errors[0].is_fatal);
        CHECK_FALSE(errors[0].is_client_reset_requested());
        auto& lost = errors[0].unrecovered_changes_info;
        REQUIRE(lost.size() == 2);
        CHECK(lost[0].object_name == "object");
        CHECK(lost[0].primary_key == Mixed(2));
        CHECK(lost[0].property == "count");
        CHECK(lost[0].reason == "The object was deleted");
        CHECK(lost[1].property == "ints");
        check_that_sync_works(client);
    }

    SECTION("the connection is lost before the server has confirmed what it has") {
        Client client(tsm, "client");
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        client.write([](Table& table) {
            add_to_count(table, 2, 5);
        });
        other.write([](Table& table) {
            add_int(table, 1, 13);
        });
        other.sync();
        struct Counts {
            std::atomic<int> uploads{0}, disconnects{0};
        };
        auto counts = std::make_shared<Counts>();
        client.database->close();
        client.database = nullptr;
        client.config.sync_config->on_sync_client_event_hook =
            [counts, path = client.config.path](std::weak_ptr<SyncSession> weak_session,
                                                const SyncClientHookData& data) {
                auto session = weak_session.lock();
                if (!session || session->path() != path)
                    return SyncClientHookAction::NoAction;
                if (data.event == SyncClientHookEvent::UploadMessageSent)
                    ++counts->uploads;
                // The first message after an upload is what confirms it
                if (data.event == SyncClientHookEvent::DownloadMessageReceived && counts->uploads == 1 &&
                    ++counts->disconnects == 1)
                    return SyncClientHookAction::TriggerReconnect;
                return SyncClientHookAction::NoAction;
            };
        client.database = Database::get_shared_database(client.config);
        client.sync();
        CHECK(counts->disconnects > 0);
        CHECK(client.num_resets == 1);
        CHECK(client.errors().empty());
        CHECK(client.count(2) == 5);
        check_that_sync_works(client);
    }

    SECTION("in the mode DiscardLocal, the changes are discarded") {
        Client client(tsm, "client", ClientResyncMode::DiscardLocal);
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        client.write([](Table& table) {
            add_int(table, 1, 13);
            add_to_count(table, 2, 5);
        });
        client.go_online();
        client.sync();
        CHECK(client.num_resets == 1);
        CHECK(client.errors().empty());
        CHECK(client.ints(1) == Ints{10, 11, 12});
        CHECK(client.count(2) == 0);
        check_that_sync_works(client);
    }

    SECTION("in the mode Manual, the application decides") {
        Client client(tsm, "client", ClientResyncMode::Manual);
        client.sync();
        client.go_offline();
        client.write_without_sync(remove_first_int);
        bool upload = GENERATE(true, false);
        if (upload) {
            client.write([](Table& table) {
                add_int(table, 1, 13);
            });
        }
        else {
            other.write([](Table& table) {
                add_int(table, 1, 13);
            });
            other.sync();
        }
        client.go_online();
        timed_wait_for([&] {
            return !client.errors().empty();
        });
        auto errors = client.errors();
        REQUIRE(errors.size() == 1);
        CHECK(errors[0].status == ErrorCodes::BadChangeset);
        CHECK(errors[0].is_client_reset_requested());
        CHECK(client.num_resets == 0);
        REQUIRE(client.user->pending_file_actions().size() == 1);
        CHECK(client.user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteDatabase);
    }

    SECTION("nothing is lost if recovery is impossible") {
        // The server refuses the same thing again after the reset, because the
        // types of the property are not the same.
        Schema other_schema = {{"object",
                                {{"_id", PropertyType::Int, Property::IsPrimary{true}},
                                 {"count", PropertyType::String},
                                 {"ints", PropertyType::Array | PropertyType::Int}}}};
        Client client(tsm, "client", ClientResyncMode::Recover, other_schema);
        timed_wait_for([&] {
            return !client.errors().empty();
        });
        auto errors = client.errors();
        REQUIRE(errors.size() == 1);
        CHECK(errors[0].status == ErrorCodes::AutoClientResetFailed);
        CHECK(errors[0].is_client_reset_requested());
        REQUIRE(client.user->pending_file_actions().size() == 1);
        CHECK(client.user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteDatabase);
    }
}
