#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <tessera/db.hpp>
#include <tessera/history.hpp>
#include <tessera/merge/changeset_encoder.hpp>
#include <tessera/merge/instruction_applier.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/sync/server/server_history.hpp>
#include <tessera/util/file.hpp>

#include "testsettings.hpp"
#include "test.hpp"
#include "sync_fixtures.hpp"
#include "random_writer.hpp"
#include "util/compare_groups.hpp"

using namespace tessera;
using namespace tessera::sync;
using namespace tessera::test_util;
using namespace tessera::fixtures;
using _impl::ServerHistory;
using unit_test::TestContext;
using SizeType = util::File::SizeType;

namespace {

#define TEST_CLIENT_DB(name)                                                                                         \
    SHARED_GROUP_TEST_PATH(name##_path);                                                                             \
    auto name = DB::create(make_client_replication(), name##_path);

class TestClock : public Clock {
public:
    time_point now() const noexcept override
    {
        return time_point{std::chrono::seconds{m_seconds}};
    }

    void advance(std::chrono::seconds duration)
    {
        m_seconds += duration.count();
    }

private:
    std::atomic<std::int64_t> m_seconds = 1'800'000'000;
};

using namespace std::chrono_literals;
constexpr std::chrono::seconds one_day = 24h;

class HistoryContext : public ServerHistory::Context {
public:
    std::int_fast64_t now = 1'800'000'000;

    std::mt19937_64& server_history_get_random() noexcept override
    {
        return m_random;
    }
    std::int_fast64_t server_history_get_time() noexcept override
    {
        return now;
    }

private:
    std::mt19937_64 m_random;
};

// A server's file, opened without a server.
struct ServerFile {
    HistoryContext context;
    ServerHistory history{context};
    DBRef db;

    ServerFile(const std::string& path)
        : db{DB::create(history, path)}
    {
    }

    SaltedVersion get_version()
    {
        VersionInfo version_info;
        bool has_upstream_status;
        file_ident_type partial_file_ident;
        version_type partial_progress_reference_version;
        history.get_status(version_info, has_upstream_status, partial_file_ident, partial_progress_reference_version);
        return version_info.sync_version;
    }

    SaltedFileIdent register_client()
    {
        ServerHistory::FileIdentAllocSlots slots(1);
        slots[0].proxy_file = 0;
        slots[0].client_type = ServerHistory::ClientType::regular;
        VersionInfo version_info;
        history.allocate_file_identifiers(slots, version_info);
        return slots[0].file_ident;
    }

    ServerHistory::BootstrapError bootstrap(SaltedFileIdent ident, version_type download_version)
    {
        UploadCursor upload_progress;
        version_type locked_server_version;
        util::NullLogger logger;
        return history.bootstrap_client_session(ident, {download_version, 0}, get_version(),
                                                ServerHistory::ClientType::regular, upload_progress,
                                                locked_server_version, logger);
    }

    // What the server does with an UPLOAD message. Returns true if it was
    // accepted.
    bool upload(SaltedFileIdent ident, UploadCursor progress, const std::string* changeset = nullptr)
    {
        ServerHistory::IntegratableChangesets changesets;
        ServerHistory::IntegratableChangesetList& list = changesets[ident.ident];
        list.upload_progress = progress;
        if (changeset)
            list.changesets.emplace_back(ident.ident, 1, progress, BinaryData{*changeset});
        VersionInfo version_info;
        bool backup_whole_database;
        ServerHistory::IntegrationResult result;
        util::NullLogger logger;
        history.integrate_client_changesets(changesets, version_info, backup_whole_database, result, logger);
        return result.excluded_client_files.empty();
    }

    void record_access(SaltedFileIdent ident, version_type read_version)
    {
        VersionInfo version_info;
        history.record_client_accesses({{ident.ident, read_version}}, 0, version_info);
    }

    ServerHistory::CompactionResult compact(ServerHistory::CompactionState& state,
                                            const ServerHistory::CompactionParams& params = {})
    {
        VersionInfo version_info;
        util::NullLogger logger;
        return history.compact_history(state, params, version_info, logger);
    }

    std::size_t get_history_size()
    {
        std::size_t num_instructions = 0;
        for (const Changeset& changeset : history.get_parsed_changesets(1, version_type(-1)))
            num_instructions += changeset.size();
        return num_instructions;
    }

    // Check the file, and that a client that downloads all of the history gets
    // the same as the server has.
    bool check(TestContext& test_context)
    {
        db->start_read()->verify();
        SHARED_GROUP_TEST_PATH(copy_path);
        DBRef copy = DB::create(make_in_database_history(), copy_path);
        {
            auto tr = copy->start_write();
            InstructionApplier applier{*tr};
            for (const Changeset& changeset : history.get_parsed_changesets(1, version_type(-1)))
                applier.apply(changeset);
            tr->commit();
        }
        ReadTransaction expected{db};
        ReadTransaction actual{copy};
        return CHECK(compare_groups(expected, actual, *test_context.logger));
    }
};

template <class F>
void write(DB& db, F&& func)
{
    auto tr = db.start_write();
    func(*tr);
    tr->commit();
}

void create_table(Group& group)
{
    TableRef table = group.add_table_with_primary_key("class_table", type_Int, "id");
    table->add_column(type_Int, "value");
    table->create_object_with_primary_key(0);
}

void set_value(DB& db, Int value)
{
    write(db, [&](Group& group) {
        group.get_table("class_table")->get_object_with_primary_key(0).set("value", value);
    });
}

Int get_value(DB& db)
{
    return db.start_read()->get_table("class_table")->get_object_with_primary_key(0).get<Int>("value");
}

void wait_for_all(std::vector<Session>& sessions)
{
    // The second round is for what the others uploaded, and to confirm it
    for (int i = 0; i < 2; ++i) {
        for (Session& session : sessions)
            session.wait_for_upload_complete_or_client_stopped();
        for (Session& session : sessions)
            session.wait_for_download_complete_or_client_stopped();
    }
}

// After each compaction, the server waits for ten times as long as it took before it
// looks again. On a slow machine, that can be longer than all of a test. This makes
// more changes until the server has done what `is_done` looks for.
template <class F, class G>
bool work_until(F&& is_done, G&& work)
{
    auto deadline = std::chrono::steady_clock::now() + 5min;
    while (!is_done()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(10ms);
        work();
    }
    return true;
}

using CompactionResult = ServerHistory::CompactionResult;
using CompactionState = ServerHistory::CompactionState;
using CompactionParams = ServerHistory::CompactionParams;
using BootstrapError = ServerHistory::BootstrapError;

// A client without a network connection, for making many changes in little time.
struct DirectClient {
    ServerFile& file;
    ClientReplication* replication;
    DBRef db;
    SaltedFileIdent ident;
    UploadCursor progress = {0, 0};

    DirectClient(ServerFile& file, const std::string& path)
        : file{file}
        , db{DB::create(make_client_replication(), path)}
        , ident{file.register_client()}
    {
        replication = static_cast<ClientReplication*>(db->get_replication());
    }

    // Upload everything that was written, and confirm all that the server has, or
    // as much as `confirmed_version`
    bool upload(version_type confirmed_version = 0)
    {
        std::vector<ClientHistory::UploadChangeset> changesets;
        version_type locked_server_version;
        UploadCursor cursor = progress;
        version_type end = db->get_version_of_latest_snapshot();
        while (cursor.client_version < end)
            replication->get_history().find_uploadable_changesets(cursor, end, changesets, locked_server_version);
        for (const auto& changeset : changesets) {
            std::string data;
            changeset.changeset.copy_to(m_buffer);
            data.assign(m_buffer.data(), m_buffer.size());
            version_type server_version = confirmed_version ? confirmed_version : file.get_version().version;
            progress = {changeset.progress.client_version, server_version};
            if (!file.upload(ident, progress, &data))
                return false;
        }
        return true;
    }

private:
    util::AppendBuffer<char> m_buffer;
};


// However often something is changed, the file has the same size if there is the
// same data in it.
TEST(HistoryCompaction_NothingGrows)
{
    struct Kind {
        const char* name;
        std::function<void(Group&, int)> change;
    };
    auto object = [](Group& group) {
        return group.get_table("class_table")->get_object_with_primary_key(0);
    };
    const Kind kinds[] = {
        {"property",
         [&](Group& group, int i) {
             object(group).set("value", i);
         }},
        {"increment",
         [&](Group& group, int) {
             object(group).add_int("value", 1);
         }},
        {"object",
         [&](Group& group, int i) {
             TableRef table = group.get_table("class_table");
             table->create_object_with_primary_key(i + 1);
             if (i >= 10)
                 table->get_object_with_primary_key(i - 9).remove();
         }},
        {"dictionary",
         [&](Group& group, int i) {
             Dictionary dictionary = object(group).get_dictionary("dictionary");
             dictionary.insert(StringData{util::format("%1", i)}, i);
             if (i >= 10)
                 dictionary.erase(StringData{util::format("%1", i - 10)});
         }},
        {"set",
         [&](Group& group, int i) {
             auto set = object(group).get_set<Mixed>("set");
             set.insert(Mixed{util::format("%1", i)});
             if (i >= 10)
                 set.erase(Mixed{util::format("%1", i - 10)});
         }},
        {"set of numbers",
         [&](Group& group, int i) {
             auto set = object(group).get_set<Mixed>("set");
             set.insert(Mixed{i});
             if (i >= 10)
                 set.erase(Mixed{i - 10});
         }},
        {"list",
         [&](Group& group, int i) {
             auto list = object(group).get_list<Int>("list");
             list.add(i);
             if (list.size() > 10)
                 list.remove(0);
         }},
        {"increment in embedded object",
         [&](Group& group, int) {
             object(group).get_linked_object("child").add_int("value", 1);
         }},
        // More than what is remembered at a time, see below
        {"many objects",
         [&](Group& group, int i) {
             group.get_table("class_table")->create_object_with_primary_key(i % 100).set("value", i);
         }},
    };
    for (const Kind& kind : kinds) {
        SHARED_GROUP_TEST_PATH(server_path);
        SHARED_GROUP_TEST_PATH(client_path);
        ServerFile file{server_path};
        DirectClient client{file, client_path};
        write(*client.db, [](Transaction& tr) {
            TableRef child = tr.add_table("class_child", Table::Type::Embedded);
            child->add_column(type_Int, "value");
            TableRef table = tr.add_table_with_primary_key("class_table", type_Int, "id");
            table->add_column(type_Int, "value");
            table->add_column_dictionary(type_Int, "dictionary");
            table->add_column_set(type_Mixed, "set");
            table->add_column_list(type_Int, "list");
            table->add_column(*child, "child");
            table->create_object_with_primary_key(0).create_and_set_linked_object(table->get_column_key("child"));
        });
        CompactionState state;
        CompactionParams params;
        if (kind.name == std::string("many objects"))
            params.max_tracked = 60;
        int num_changes = 0;
        auto make_changes = [&](int end) {
            while (num_changes < end) {
                write(*client.db, [&](Transaction& tr) {
                    kind.change(tr, num_changes);
                });
                ++num_changes;
                if (num_changes % 50 == 0) {
                    CHECK(client.upload());
                    while (file.compact(state, params) == CompactionResult::in_progress) {
                    }
                }
            }
            return file.db->start_read()->get_used_space();
        };
        std::size_t size_1 = make_changes(500);
        std::size_t size_2 = make_changes(2500);
        test_context.logger->info("%1: %2 bytes, then %3", kind.name, size_1, size_2);
        if (!CHECK_LESS(size_2, size_1 + 1500))
            test_context.logger->error("Grows: %1", kind.name);
        file.check(test_context);
    }
}


// The server remembers how a client's changes have transformed the history that
// the client has not confirmed. That must still belong to the same versions when
// earlier ones are gone, which happens if the client is not allowed to upload for
// some time.
TEST(HistoryCompaction_TransformedHistoryOfReadOnlyClient)
{
    auto create = [](Group& group) {
        create_table(group);
        group.get_table("class_table")->add_column_list(type_Int, "list");
    };
    auto get_list = [](const Group& group) {
        return group.get_table("class_table")->get_object_with_primary_key(0).get_list<Int>("list");
    };
    auto insert = [&](DirectClient& client, Int value) {
        write(*client.db, [&](Group& group) {
            get_list(group).insert(0, value);
        });
    };
    auto run = [&](ServerFile& file, const std::string& path_1, const std::string& path_2, bool compact) {
        DirectClient client_1{file, path_1};
        DirectClient client_2{file, path_2};
        write(*client_1.db, create);
        CHECK(client_1.upload());
        write(*client_2.db, create);
        CHECK(client_2.upload());
        for (int i = 0; i < 20; ++i)
            set_value(*client_1.db, i);
        CHECK(client_1.upload());
        version_type read_version = file.get_version().version;
        for (int i = 0; i < 4; ++i)
            insert(client_1, i);
        CHECK(client_1.upload());
        version_type version_1 = file.get_version().version;

        // This transforms the insertions of the first client
        for (int i = 10; i < 15; ++i)
            insert(client_2, i);
        CHECK(client_2.upload(2));
        file.record_access(client_2.ident, read_version);
        insert(client_1, 4);
        CHECK(client_1.upload(version_1));
        if (compact) {
            CompactionState state;
            CompactionResult result;
            while ((result = file.compact(state)) == CompactionResult::in_progress) {
            }
            CHECK(result == CompactionResult::complete);
            CHECK_LESS(file.history.get_parsed_changesets(1, read_version + 1).size(), 5);
        }
        write(*client_2.db, [&](Group& group) {
            auto list = get_list(group);
            list.remove(1);
            list.set(2, 100);
        });
        CHECK(client_2.upload(read_version));
        file.db->start_read()->verify();
    };
    SHARED_GROUP_TEST_PATH(server_path_1);
    SHARED_GROUP_TEST_PATH(server_path_2);
    SHARED_GROUP_TEST_PATH(client_path_1);
    SHARED_GROUP_TEST_PATH(client_path_2);
    SHARED_GROUP_TEST_PATH(client_path_3);
    SHARED_GROUP_TEST_PATH(client_path_4);
    ServerFile file_1{server_path_1};
    ServerFile file_2{server_path_2};
    run(file_1, client_path_1, client_path_2, false);
    run(file_2, client_path_3, client_path_4, true);
    file_2.check(test_context);
    ReadTransaction rt_1{file_1.db};
    ReadTransaction rt_2{file_2.db};
    CHECK_EQUAL(get_list(rt_1.get_group()).size(), 9);
    CHECK(compare_groups(rt_1, rt_2, *test_context.logger));
}


// A version stays valid when its entry is removed, and a file from before that was
// done is caught up with.
TEST(HistoryCompaction_RemovedEntries)
{
    SHARED_GROUP_TEST_PATH(server_path);
    SHARED_GROUP_TEST_PATH(client_path);
    ServerFile file{server_path};
    DirectClient client{file, client_path};
    CompactionState state;
    auto compact = [&] {
        while (file.compact(state) == CompactionResult::in_progress) {
        }
    };
    auto num_entries = [&] {
        return file.history.get_history_contents().sync_history.size();
    };
    write(*client.db, create_table);
    for (int i = 0; i < 50; ++i)
        set_value(*client.db, i);
    CHECK(client.upload());
    SaltedVersion version = file.get_version();
    CHECK_EQUAL(version.version, 51);
    CHECK_EQUAL(num_entries(), 51);
    compact();
    // The creation, what was set last before the confirmed version, that version
    // itself, and the last one
    CHECK_LESS_EQUAL(num_entries(), 4);
    CHECK_EQUAL(file.get_version().version, version.version);
    CHECK_EQUAL(file.get_version().salt, version.salt);
    CHECK(file.bootstrap(client.ident, version.version) == BootstrapError::no_error);
    {
        // It does not matter if there is no entry with that version
        UploadCursor upload_progress;
        version_type locked_server_version;
        util::NullLogger logger;
        auto error = file.history.bootstrap_client_session(file.register_client(), {0, 0}, {20, 0},
                                                           ServerHistory::ClientType::regular, upload_progress,
                                                           locked_server_version, logger);
        CHECK(error == BootstrapError::bad_server_version_salt);
    }
    file.check(test_context);
    set_value(*client.db, 100);
    CHECK(client.upload());
    CHECK_EQUAL(file.get_version().version, version.version + 1);
    file.check(test_context);
}


// Clients that make conflicting changes, sometimes while offline, and new ones
// that start with an empty file, while the server compacts all the time.
TEST(HistoryCompaction_ConflictingClients)
{
    const int num_rounds = 2 * TEST_DURATION + 2;
    for (int round = 0; round < num_rounds; ++round) {
        auto seed = std::uint_fast32_t(produce_nondeterministic_random_seed());
        test_context.logger->info("Seed is %1", seed);
        Random random{seed};
        RandomWriter writer{random};

        TEST_DIR(server_dir);
        ClientServerFixture::Config config;
        config.server_enable_download_bootstrap_cache = random.draw_bool();
        ClientServerFixture fixture{server_dir, test_context, std::move(config)};
        fixture.start();

        std::vector<std::unique_ptr<DBTestPathGuard>> paths;
        std::vector<DBRef> dbs;
        auto add_client = [&] {
            std::string suffix = util::format(".client_%1_%2.tess", round, dbs.size());
            paths.push_back(std::make_unique<DBTestPathGuard>(get_test_path(test_context.get_test_name(), suffix)));
            dbs.push_back(DB::create(make_client_replication(), std::string(*paths.back())));
        };
        add_client();
        write(*dbs[0], [&](Group& group) {
            writer.create_schema(group);
        });

        const int num_phases = 16;
        for (int phase = 0; phase < num_phases; ++phase) {
            // Changes made while offline
            std::vector<std::unique_ptr<Session>> online(dbs.size());
            for (std::size_t i = 0; i < dbs.size(); ++i) {
                if (random.draw_bool())
                    online[i] = std::make_unique<Session>(fixture.make_session(dbs[i], "/test"));
            }
            // Few enough at times that their effects are still there at the end
            int num_writes = random.draw_int(1, random.draw_bool() ? 5 : 60);
            for (int i = 0; i < num_writes; ++i) {
                std::size_t j = random.draw_int_mod(dbs.size());
                if (dbs[j]->start_read()->has_table("class_a"))
                    write(*dbs[j], [&](Group& group) {
                        writer.write(group);
                    });
                if (online[j] && random.draw_int_mod(10) == 0)
                    online[j]->wait_for_upload_complete_or_client_stopped();
            }
            online.clear();

            if (phase % 5 == 0) {
                add_client();
                // It may have been used before it is connected the first time
                if (random.draw_bool()) {
                    write(*dbs.back(), [&](Group& group) {
                        writer.create_schema(group);
                        writer.write(group);
                        writer.write(group);
                    });
                }
            }
            // Some clients stay away for longer
            std::vector<DBRef> present;
            for (DBRef& db : dbs) {
                if (phase == num_phases - 1 || db == dbs[0] || random.draw_bool())
                    present.push_back(db);
            }
            std::vector<Session> sessions;
            for (DBRef& db : present)
                sessions.push_back(fixture.make_session(db, "/test"));
            wait_for_all(sessions);

            bool good = true;
            for (std::size_t i = 1; good && i < present.size(); ++i) {
                ReadTransaction expected{present[0]};
                ReadTransaction actual{present[i]};
                good = CHECK(compare_groups(expected, actual, *test_context.logger));
            }
            if (!good) {
                test_context.logger->error("Failed with seed %1", seed);
                return;
            }
        }
        fixture.stop();
        ServerFile file{fixture.map_virtual_to_real_path("/test")};
        file.check(test_context);
        ReadTransaction expected{dbs[0]};
        ReadTransaction actual{file.db};
        CHECK(compare_groups(expected, actual, *test_context.logger));
    }
}


// The compaction is stopped after each of its transactions, and sometimes
// started over by a new process.
TEST(HistoryCompaction_Interrupted)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    TEST_CLIENT_DB(db_3);
    auto seed = std::uint_fast32_t(produce_nondeterministic_random_seed());
    test_context.logger->info("Seed is %1", seed);
    Random random{seed};
    RandomWriter writer{random};
    auto write_some = [&](int n) {
        for (int i = 0; i < n; ++i) {
            write(random.draw_bool() ? *db_1 : *db_2, [&](Group& group) {
                writer.write(group);
            });
        }
    };

    std::string path;
    {
        ClientServerFixture::Config config;
        config.disable_history_compaction = true;
        ClientServerFixture fixture{server_dir, test_context, std::move(config)};
        fixture.start();
        path = fixture.map_virtual_to_real_path("/test");
        write(*db_1, [&](Group& group) {
            writer.create_schema(group);
        });
        std::vector<Session> sessions;
        sessions.push_back(fixture.make_session(db_1, "/test"));
        sessions.push_back(fixture.make_session(db_2, "/test"));
        wait_for_all(sessions);
        write_some(150);
        wait_for_all(sessions);
    }

    {
        auto file = std::make_unique<ServerFile>(path);
        auto state = std::make_unique<CompactionState>();
        std::size_t size_before = file->get_history_size();
        CompactionParams params;
        params.max_step_size = 1000;
        params.max_step_entries = 30;
        params.max_tracked = random.draw_bool() ? 100 : 100'000;
        int num_steps = 0, num_restarts = 0;
        bool new_client = false;
        for (;;) {
            CompactionResult result = file->compact(*state, params);
            ++num_steps;
            if (!file->check(test_context)) {
                test_context.logger->error("Failed with seed %1", seed);
                return;
            }
            if (result == CompactionResult::complete)
                break;
            if (!CHECK(result == CompactionResult::in_progress))
                return;
            if (num_steps == 3) {
                // While a new client has only some of the history, the rest must
                // stay as it is.
                SaltedFileIdent ident = file->register_client();
                CHECK(file->compact(*state, params) == CompactionResult::nothing_to_do);
                CHECK(file->compact(*state, params) == CompactionResult::nothing_to_do);
                CHECK(file->bootstrap(ident, 0) == BootstrapError::no_error);
                CHECK(file->upload(ident, {1, file->get_version().version}));
                new_client = true;
            }
            if (num_restarts < 5 && random.draw_int_mod(4) == 0) {
                ++num_restarts;
                state = std::make_unique<CompactionState>();
                file.reset();
                file = std::make_unique<ServerFile>(path);
            }
        }
        CHECK(new_client);
        CHECK_GREATER(num_steps, 5);
        CHECK_LESS(file->get_history_size(), size_before);
        CHECK(file->compact(*state, params) == CompactionResult::nothing_to_do);
    }

    // The clients go on as if nothing had happened
    write_some(50);
    ClientServerFixture fixture{server_dir, test_context};
    fixture.start();
    std::vector<Session> sessions;
    sessions.push_back(fixture.make_session(db_1, "/test"));
    sessions.push_back(fixture.make_session(db_2, "/test"));
    sessions.push_back(fixture.make_session(db_3, "/test"));
    wait_for_all(sessions);
    ReadTransaction rt_1{db_1};
    ReadTransaction rt_2{db_2};
    ReadTransaction rt_3{db_3};
    CHECK(compare_groups(rt_1, rt_2, *test_context.logger));
    CHECK(compare_groups(rt_1, rt_3, *test_context.logger));
}


// One server with more than one file to compact at the same time, and few that can
// be open. Only one is compacted at a time, and nothing more happens to the others
// while they wait for their turn.
TEST(HistoryCompaction_ManyFiles)
{
    TEST_DIR(server_dir);
    const int num_files = 6;
    ClientServerFixture::Config config;
    config.server_max_open_files = 2;
    // Reached by none of the files before the last change
    config.history_compaction_threshold = 20'000;
    ClientServerFixture fixture{server_dir, test_context, std::move(config)};
    fixture.start();
    std::vector<std::unique_ptr<DBTestPathGuard>> paths;
    std::vector<DBRef> dbs;
    std::vector<Session> sessions;
    for (int i = 0; i < num_files; ++i) {
        std::string suffix = util::format(".client_%1.tess", i);
        paths.push_back(std::make_unique<DBTestPathGuard>(get_test_path(test_context.get_test_name(), suffix)));
        dbs.push_back(DB::create(make_client_replication(), std::string(*paths.back())));
        write(*dbs.back(), [](Group& group) {
            create_table(group);
            group.get_table("class_table")->add_column(type_String, "text");
        });
        sessions.push_back(fixture.make_session(dbs.back(), util::format("/test_%1", i)));
    }
    for (int i = 1; i <= 50; ++i) {
        for (DBRef& db : dbs)
            set_value(*db, i);
        if (i % 5 == 0)
            wait_for_all(sessions);
    }
    auto count_large_files = [&] {
        int n = 0;
        for (int i = 0; i < num_files; ++i) {
            ServerFile file{fixture.map_virtual_to_real_path(util::format("/test_%1", i))};
            n += (file.get_history_size() >= 45);
        }
        return n;
    };
    CHECK_EQUAL(count_large_files(), num_files);

    // The server does not look at a file again right after it has, so one change
    // may not be enough. If files did not wait for their turn, there would have to
    // be about as many changes as files.
    int num_large_files = num_files;
    for (int i = 0; i < 3 && num_large_files != 0; ++i) {
        for (DBRef& db : dbs) {
            write(*db, [&](Group& group) {
                Obj obj = *group.get_table("class_table")->begin();
                obj.set("text", StringData{std::string(30'000, char('a' + i))});
            });
        }
        wait_for_all(sessions);
        for (int j = 0; j < 100 && num_large_files != 0; ++j) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            num_large_files = count_large_files();
        }
    }
    CHECK_EQUAL(num_large_files, 0);

    sessions.clear();
    fixture.stop();
    for (int i = 0; i < num_files; ++i) {
        ServerFile file{fixture.map_virtual_to_real_path(util::format("/test_%1", i))};
        file.check(test_context);
        CHECK_EQUAL(get_value(*file.db), 50);
    }
}


// Replacing the same values again and again must not make the file grow.
TEST(HistoryCompaction_FileSize)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    const int num_objects = 200;
    const int num_rounds = 50;
    // Without compaction the file would hold the data once for every round
    const SizeType growth_without_compaction = SizeType(num_rounds) * num_objects * 1000;
    SizeType growth = 0;
    {
        ClientServerFixture fixture{server_dir, test_context};
        fixture.start();
        std::string path = fixture.map_virtual_to_real_path("/test");
        write(*db_1, [&](Group& group) {
            TableRef table = group.add_table_with_primary_key("class_table", type_Int, "id");
            table->add_column(type_String, "value");
            for (int i = 0; i < num_objects; ++i)
                table->create_object_with_primary_key(i);
        });
        std::vector<Session> sessions;
        sessions.push_back(fixture.make_session(db_1, "/test"));
        sessions.push_back(fixture.make_session(db_2, "/test"));
        // The size levels off. Where, and after how many rounds, depends on the machine:
        // on its page size, and on how far compaction gets behind the clients.
        SizeType size = 0;
        for (int attempt = 0; attempt < 10; ++attempt) {
            for (int i = 0; i < num_rounds; ++i) {
                write(*db_1, [&](Group& group) {
                    std::string value(1000, char('a' + i % 26));
                    for (Obj& obj : *group.get_table("class_table"))
                        obj.set("value", StringData{value});
                });
                wait_for_all(sessions);
            }
            SizeType new_size = util::File::get_size_static(path);
            growth = new_size - size;
            size = new_size;
            if (growth < growth_without_compaction / 10)
                break;
        }
    }
    CHECK_LESS(growth, growth_without_compaction / 10);
}


// Neither must changing collections that are never cleared.
TEST(HistoryCompaction_FileSizeWithCollections)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    const int num_elements = 200;
    const int num_rounds = 50;
    // Without compaction the file would hold the data once for every round
    const SizeType growth_without_compaction = SizeType(num_rounds) * num_elements * 1000;
    SizeType growth = 0;
    {
        ClientServerFixture fixture{server_dir, test_context};
        fixture.start();
        std::string path = fixture.map_virtual_to_real_path("/test");
        write(*db_1, [&](Group& group) {
            TableRef table = group.add_table_with_primary_key("class_table", type_Int, "id");
            table->add_column_list(type_String, "list");
            table->add_column_dictionary(type_String, "dictionary");
            table->create_object_with_primary_key(0);
        });
        std::vector<Session> sessions;
        sessions.push_back(fixture.make_session(db_1, "/test"));
        sessions.push_back(fixture.make_session(db_2, "/test"));
        // See HistoryCompaction_FileSize. On a busy machine, compaction can once be far
        // behind. The file is then larger, but it does not go on growing.
        SizeType size = 0;
        for (int attempt = 0; attempt < 10; ++attempt) {
            for (int i = 0; i < num_rounds; ++i) {
                write(*db_1, [&](Group& group) {
                    std::string value(1000, char('a' + i % 26));
                    Obj obj = *group.get_table("class_table")->begin();
                    auto list = obj.get_list<String>("list");
                    auto dictionary = obj.get_dictionary("dictionary");
                    for (int j = 0; j < num_elements / 2; ++j) {
                        if (list.size() == num_elements / 2)
                            list.remove(0);
                        list.add(StringData{value});
                        dictionary.insert(StringData{util::format("%1", j)}, StringData{value});
                    }
                });
                wait_for_all(sessions);
            }
            SizeType new_size = util::File::get_size_static(path);
            growth = new_size - size;
            size = new_size;
            if (growth < growth_without_compaction / 10)
                break;
        }
    }
    CHECK_LESS(growth, growth_without_compaction / 10);
}


// A file that is mostly free space is made smaller the next time a server opens
// it.
TEST(HistoryCompaction_ShrinkFile)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    std::string path;
    auto set_data = [&](char value) {
        write(*db_1, [&](Group& group) {
            std::string data(1'000'000, value);
            group.get_table("class_table")->get_object_with_primary_key(0).set("data", BinaryData{data});
        });
    };
    auto run = [&](bool compact, auto&& func) {
        ClientServerFixture::Config config;
        config.disable_history_compaction = !compact;
        ClientServerFixture fixture{server_dir, test_context, std::move(config)};
        fixture.start();
        path = fixture.map_virtual_to_real_path("/test");
        std::vector<Session> sessions;
        sessions.push_back(fixture.make_session(db_1, "/test"));
        sessions.push_back(fixture.make_session(db_2, "/test"));
        func();
        wait_for_all(sessions);
        if (!compact)
            return;
        // The value itself, and once more in the history
        auto is_compacted = [&] {
            return ServerFile{path}.db->start_read()->get_used_space() < 3'500'000;
        };
        CHECK(work_until(is_compacted, [&] {
            write(*db_1, [](Group& group) {
                group.get_table("class_table")->get_object_with_primary_key(0).add_int("value", 1);
            });
            wait_for_all(sessions);
        }));
    };
    run(false, [&] {
        write(*db_1, [&](Group& group) {
            create_table(group);
            group.get_table("class_table")->add_column(type_Binary, "data");
        });
        for (int i = 0; i < 12; ++i)
            set_data('a' + i);
    });
    SizeType size_1 = util::File::get_size_static(path);
    CHECK_GREATER(size_1, 12'000'000);
    // Frees the space, but the file is open
    run(true, [&] {
        set_data('x');
    });
    SizeType size_2 = util::File::get_size_static(path);
    CHECK_GREATER_EQUAL(size_2, size_1);
    run(true, [&] {
        set_data('y');
    });
    SizeType size_3 = util::File::get_size_static(path);
    CHECK_LESS(size_3, size_1 / 2);

    ReadTransaction rt_1{db_1};
    ReadTransaction rt_2{db_2};
    CHECK(compare_groups(rt_1, rt_2, *test_context.logger));
    ServerFile{path}.check(test_context);
}


// Without a retention period, a client can be away for any length of time.
TEST(HistoryCompaction_NoRetentionPeriod)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    TestClock clock;
    ClientServerFixture::Config config;
    config.history_clock = &clock;
    ClientServerFixture fixture{server_dir, test_context, std::move(config)};
    fixture.start();
    write(*db_1, create_table);
    Session session_1 = fixture.make_session(db_1, "/test");
    session_1.wait_for_upload_complete_or_client_stopped();
    for (int i = 1; i <= 30; ++i) {
        if (i == 11) {
            Session session_2 = fixture.make_session(db_2, "/test");
            session_2.wait_for_download_complete_or_client_stopped();
            CHECK_EQUAL(get_value(*db_2), 10);
        }
        clock.advance(365 * one_day);
        write(*db_1, [&](Group& group) {
            group.get_table("class_table")->get_object_with_primary_key(0).add_int("value", 1);
        });
        session_1.wait_for_upload_complete_or_client_stopped();
        session_1.wait_for_download_complete_or_client_stopped();
    }
    write(*db_2, [&](Group& group) {
        group.get_table("class_table")->get_object_with_primary_key(0).add_int("value", 1000);
    });
    Session session_2 = fixture.make_session(db_2, "/test");
    session_2.wait_for_upload_complete_or_client_stopped();
    session_2.wait_for_download_complete_or_client_stopped();
    session_1.wait_for_download_complete_or_client_stopped();
    CHECK_EQUAL(get_value(*db_1), 1030);
    CHECK_EQUAL(get_value(*db_2), 1030);
}


// With one, a client that has been away for longer has to reset, and one that
// stays connected does not, even if it never does anything.
TEST_TYPES(HistoryCompaction_ExpiredClient, std::true_type, std::false_type)
{
    constexpr bool recover = TEST_TYPE::value;
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    TEST_CLIENT_DB(db_3);
    TestClock clock;
    ClientServerFixture::Config config;
    config.history_clock = &clock;
    config.history_retention = 30 * one_day;
    ClientServerFixture fixture{server_dir, test_context, std::move(config)};
    fixture.start();
    fixture.allow_server_errors(1);
    write(*db_1, create_table);
    Session session_1 = fixture.make_session(db_1, "/test");
    session_1.wait_for_upload_complete_or_client_stopped();
    Session session_3 = fixture.make_session(db_3, "/test");
    {
        Session session_2 = fixture.make_session(db_2, "/test");
        session_2.wait_for_download_complete_or_client_stopped();
        session_2.wait_for_upload_complete_or_client_stopped();
    }
    session_3.wait_for_download_complete_or_client_stopped();
    auto work = [&](int begin, int end) {
        for (int i = begin; i < end; ++i) {
            set_value(*db_1, i);
            session_1.wait_for_upload_complete_or_client_stopped();
            session_1.wait_for_download_complete_or_client_stopped();
        }
    };

    // Not away for long enough
    clock.advance(20 * one_day);
    work(1, 20);
    {
        Session session_2 = fixture.make_session(db_2, "/test");
        session_2.wait_for_download_complete_or_client_stopped();
        CHECK_EQUAL(get_value(*db_2), 19);
    }

    // The time counts from the last contact. Make sure that the server has recorded
    // it before the time passes: If it is still busy with work from before, it does
    // not know about it yet. In reality, that does not take days.
    work(20, 21);
    clock.advance(20 * one_day);
    work(21, 40);
    {
        Session session_2 = fixture.make_session(db_2, "/test");
        session_2.wait_for_download_complete_or_client_stopped();
        CHECK_EQUAL(get_value(*db_2), 39);
    }

    write(*db_2, [&](Group& group) {
        group.get_table("class_table")->create_object_with_primary_key(2);
    });
    // Make sure that the server is done with that session before the time passes
    work(40, 42);
    clock.advance(31 * one_day);
    // A client expires only when there is enough to gain from it
    int end = 120;
    work(42, end);
    {
        ServerFile file{fixture.map_virtual_to_real_path("/test")};
        auto is_compacted = [&] {
            return file.get_history_size() < 40;
        };
        CHECK(work_until(is_compacted, [&] {
            work(end, end + 1);
            ++end;
        }));
    }
    {
        auto pf = util::make_promise_future<SessionErrorInfo>();
        Session::Config session_config;
        session_config.connection_state_change_listener =
            [promise = util::CopyablePromiseHolder(std::move(pf.promise))](
                ConnectionState, const util::Optional<SessionErrorInfo>& error) mutable {
                if (error)
                    promise.get_promise().emplace_value(*error);
            };
        Session session_2 = fixture.make_session(db_2, "/test", std::move(session_config));
        SessionErrorInfo error = pf.future.get();
        CHECK_EQUAL(error.raw_error_code, int(ProtocolError::client_file_expired));
        CHECK(error.action == ProtocolErrorInfo::Action::ClientReset);
    }
    CHECK_EQUAL(get_value(*db_2), 39);

    SHARED_GROUP_TEST_PATH(fresh_path);
    {
        Session::Config session_config;
        session_config.fresh_database_download = true;
        Session session = fixture.make_session(fresh_path, "/test", std::move(session_config));
        session.wait_for_download_complete_or_client_stopped();
    }
    {
        Session::Config session_config;
        session_config.client_reset_config =
            Session::Config::ClientReset{recover ? ClientResyncMode::Recover : ClientResyncMode::DiscardLocal,
                                         DB::create(make_client_replication(), fresh_path),
                                         {ErrorCodes::SyncClientResetRequired, "expired"}};
        Session session_2 = fixture.make_session(db_2, "/test", std::move(session_config));
        session_2.wait_for_upload_complete_or_client_stopped();
        session_2.wait_for_download_complete_or_client_stopped();
        CHECK_EQUAL(get_value(*db_2), end - 1);
        session_1.wait_for_download_complete_or_client_stopped();
        CHECK_EQUAL(db_1->start_read()->get_table("class_table")->size(), recover ? 2 : 1);
    }

    session_3.wait_for_download_complete_or_client_stopped();
    ReadTransaction rt_1{db_1};
    ReadTransaction rt_3{db_3};
    CHECK(compare_groups(rt_1, rt_3, *test_context.logger));
}


// A client that is not allowed to upload cannot confirm what it has. It must not
// stop the compaction, and get no history that does not fit with what it has.
TEST(HistoryCompaction_ReadOnlyClient)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_2);
    ClientServerFixture fixture{server_dir, test_context};
    fixture.start();
    write(*db_1, create_table);
    Session session_1 = fixture.make_session(db_1, "/test");
    session_1.wait_for_upload_complete_or_client_stopped();

    ServerFile file{fixture.map_virtual_to_real_path("/test")};
    std::size_t max_size = 0;
    for (int i = 1; i <= 100; ++i) {
        for (int j = 0; j < 3; ++j) {
            write(*db_1, [&](Group& group) {
                group.get_table("class_table")->get_object_with_primary_key(0).add_int("value", 1);
            });
            session_1.wait_for_upload_complete_or_client_stopped();
            session_1.wait_for_download_complete_or_client_stopped();
        }
        Session session_2 = fixture.make_bound_session(db_2, "/test", g_signed_test_user_token_readonly);
        session_2.wait_for_download_complete_or_client_stopped();
        if (!CHECK_EQUAL(get_value(*db_2), 3 * i))
            break;
        max_size = std::max(max_size, file.get_history_size());
    }
    CHECK_LESS(max_size, 150);
}


// The read-only client is then allowed to upload.
TEST(HistoryCompaction_ReadVersion)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db);
    std::string path;
    {
        ClientServerFixture::Config config;
        config.disable_history_compaction = true;
        ClientServerFixture fixture{server_dir, test_context, std::move(config)};
        fixture.start();
        path = fixture.map_virtual_to_real_path("/test");
        write(*db, create_table);
        Session session = fixture.make_session(db, "/test");
        for (int i = 0; i < 30; ++i) {
            set_value(*db, i);
            session.wait_for_upload_complete_or_client_stopped();
            session.wait_for_download_complete_or_client_stopped();
        }
        session.wait_for_upload_complete_or_client_stopped();
    }

    ServerFile file{path};
    version_type end = file.get_version().version;
    SaltedFileIdent client_1 = file.register_client();
    SaltedFileIdent client_2 = file.register_client();
    CompactionState state;
    CHECK(file.compact(state) == CompactionResult::nothing_to_do);
    file.record_access(client_1, 10);
    CHECK(file.compact(state) == CompactionResult::nothing_to_do);
    file.record_access(client_2, 15);
    std::string data;
    {
        Changeset changeset = file.history.get_parsed_changesets(20, 21)[0];
        ChangesetEncoder encoder;
        encoder.encode_single(changeset);
        data.assign(encoder.buffer().data(), encoder.buffer().size());
    }
    while (file.compact(state) == CompactionResult::in_progress) {
    }
    file.check(test_context);

    // Compacted up to version 10. A client does not go backwards, unless the
    // file has been replaced by an older copy.
    CHECK(file.bootstrap(client_1, 9) == BootstrapError::client_file_expired);
    CHECK(file.bootstrap(client_1, 10) == BootstrapError::no_error);
    CHECK(file.bootstrap(client_2, 9) == BootstrapError::client_file_expired);
    CHECK(file.bootstrap(client_2, 12) == BootstrapError::no_error);

    // A change that was made before that cannot be merged
    CHECK_NOT(file.upload(client_1, {2, 9}, &data));
    CHECK_EQUAL(file.get_version().version, end);
    CHECK(file.upload(client_1, {2, 10}, &data));
    CHECK_EQUAL(file.get_version().version, end + 1);
    // Now it is this that counts
    file.record_access(client_2, end);
    CHECK(file.compact(state) == CompactionResult::nothing_to_do);
    CHECK(file.upload(client_1, {3, end}));
    CHECK(file.compact(state) != CompactionResult::nothing_to_do);
    file.check(test_context);
}


// The first DOWNLOAD message is kept for the next new client, also when the
// history has been rewritten since. The two must have the same effect.
TEST(HistoryCompaction_DownloadCache)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    ClientServerFixture::Config config;
    config.server_enable_download_bootstrap_cache = true;
    ClientServerFixture fixture{server_dir, test_context, std::move(config)};
    fixture.start();
    write(*db_1, create_table);
    Session session_1 = fixture.make_session(db_1, "/test");
    for (int i = 1; i <= 20; ++i) {
        for (int j = 0; j < 3; ++j) {
            write(*db_1, [&](Group& group) {
                group.get_table("class_table")->get_object_with_primary_key(0).add_int("value", 1);
            });
            session_1.wait_for_upload_complete_or_client_stopped();
        }
        session_1.wait_for_download_complete_or_client_stopped();
        for (int j = 0; j < 2; ++j) {
            std::string suffix = util::format(".client_%1_%2.tess", i, j);
            DBTestPathGuard path{get_test_path(test_context.get_test_name(), suffix)};
            DBRef db_2 = DB::create(make_client_replication(), std::string(path));
            Session session_2 = fixture.make_session(db_2, "/test");
            session_2.wait_for_download_complete_or_client_stopped();
            CHECK_EQUAL(get_value(*db_2), 3 * i);
            session_2.wait_for_upload_complete_or_client_stopped();
        }
    }
}


// The same, where the new client has made changes already. How they are merged
// with the history depends on elements that are not in the list any more.
TEST(HistoryCompaction_DownloadCacheAndOfflineChanges)
{
    TEST_DIR(server_dir);
    TEST_CLIENT_DB(db_1);
    TEST_CLIENT_DB(db_away);
    TEST_CLIENT_DB(db_new);
    TEST_CLIENT_DB(db_offline);
    ClientServerFixture::Config config;
    config.server_enable_download_bootstrap_cache = true;
    ClientServerFixture fixture{server_dir, test_context, std::move(config)};
    fixture.start();
    auto create_list = [](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_table", type_Int, "id");
        table->add_column_list(type_Int, "list");
        table->create_object_with_primary_key(0);
    };
    auto get_list = [](const Group& group) {
        return group.get_table("class_table")->begin()->get_list<Int>("list");
    };
    auto synchronize = [&](DBRef& db) {
        Session session = fixture.make_session(db, "/test");
        session.wait_for_upload_complete_or_client_stopped();
        session.wait_for_download_complete_or_client_stopped();
        session.wait_for_upload_complete_or_client_stopped();
    };
    write(*db_1, create_list);
    synchronize(db_1);
    // Nothing is compacted before this one has confirmed the rest
    synchronize(db_away);

    // Insertions in the same place are ordered by the time they were made
    auto replace_element = [&](Int value) {
        write(*db_1, [&](Group& group) {
            auto list = get_list(group);
            list.insert(0, value);
            if (list.size() > 1)
                list.remove(1);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    };
    replace_element(1);
    write(*db_offline, [&](Group& group) {
        create_list(group);
        get_list(group).add(2);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    replace_element(3);
    synchronize(db_1);

    synchronize(db_new); // Makes the message
    synchronize(db_away);
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // Compacts the history
    synchronize(db_offline);
    synchronize(db_1);
    synchronize(db_offline);
    ReadTransaction rt_1{db_1};
    ReadTransaction rt_2{db_offline};
    CHECK_EQUAL(get_list(rt_1.get_group()).size(), 2);
    CHECK(compare_groups(rt_1, rt_2, *test_context.logger));
}


// The file was made by version 0.8.0. One client replaced
// the values of five objects 20 times, and another then incremented them.
TEST(HistoryCompaction_MigrateFromSchemaVersion20)
{
    SHARED_GROUP_TEST_PATH(path);
    util::File::copy(get_test_resource_path() + "server_history_schema_20.bin", path);
    ServerFile file{path};
    version_type end = file.get_version().version;
    std::size_t size_before = file.get_history_size();
    file.check(test_context);

    // The time that clients were last seen starts at the upgrade
    CompactionState state;
    CompactionParams params;
    params.retention_seconds = 100;
    SaltedFileIdent ident = file.register_client();
    file.context.now += 99;
    CHECK(file.compact(state, params) == CompactionResult::nothing_to_do);
    CHECK(file.upload(ident, {1, end}));
    file.context.now += 1;
    while (file.compact(state, params) == CompactionResult::in_progress) {
    }
    CHECK_LESS(file.get_history_size(), size_before);
    file.check(test_context);
    CHECK_EQUAL(file.get_version().version, end);
}


// The file was made by version 1.0.0, which had compacted all of it, but left the
// empty entries and the deletions. 51 values were set, and nine objects created and
// deleted.
TEST(HistoryCompaction_MigrateFromSchemaVersion21)
{
    SHARED_GROUP_TEST_PATH(path);
    util::File::copy(get_test_resource_path() + "server_history_schema_21.bin", path);
    ServerFile file{path};
    SaltedVersion version = file.get_version();
    CHECK_EQUAL(version.version, 54);
    CHECK_EQUAL(file.history.get_history_contents().sync_history.size(), 54);
    file.check(test_context);

    // It does not wait for more history
    CompactionState state;
    CompactionParams params;
    params.min_size = 1'000'000;
    CompactionResult result;
    while ((result = file.compact(state, params)) == CompactionResult::in_progress)
        file.check(test_context);
    CHECK(result == CompactionResult::complete);
    CHECK_LESS_EQUAL(file.history.get_history_contents().sync_history.size(), 5);
    CHECK_EQUAL(file.get_version().version, version.version);
    CHECK_EQUAL(file.get_version().salt, version.salt);
    file.check(test_context);
    CHECK_EQUAL(get_value(*file.db), 50);
    CHECK(file.compact(state, params) == CompactionResult::nothing_to_do);
}

} // unnamed namespace
