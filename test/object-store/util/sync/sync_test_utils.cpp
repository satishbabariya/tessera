////////////////////////////////////////////////////////////////////////////
//
// Copyright 2016 Realm Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
////////////////////////////////////////////////////////////////////////////

#include <util/sync/sync_test_utils.hpp>

#include <util/test_file.hpp>

#include <tessera/object-store/binding_context.hpp>
#include <tessera/object-store/object_store.hpp>
#include <tessera/object-store/impl/object_accessor_impl.hpp>
#include <tessera/object-store/sync/async_open_task.hpp>

#include <tessera/sync/client_base.hpp>
#include <tessera/sync/protocol.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/sync/noinst/client_reset.hpp>

#include <chrono>

namespace tessera {

bool ReturnsTrueWithinTimeLimit::match(util::FunctionRef<bool()> condition) const
{
    const auto wait_start = std::chrono::steady_clock::now();
    const auto delay = TEST_TIMEOUT_EXTRA > 0 ? m_max_ms + std::chrono::seconds(TEST_TIMEOUT_EXTRA) : m_max_ms;
    bool predicate_returned_true = false;
    util::EventLoop::main().run_until([&] {
        if (std::chrono::steady_clock::now() - wait_start > delay) {
            util::format("ReturnsTrueWithinTimeLimit exceeded %1 ms", delay.count());
            return true;
        }
        auto ret = condition();
        if (ret) {
            predicate_returned_true = true;
        }
        return ret;
    });

    return predicate_returned_true;
}

void timed_wait_for(util::FunctionRef<bool()> condition, std::chrono::milliseconds max_ms)
{
    const auto wait_start = std::chrono::steady_clock::now();
    const auto delay = TEST_TIMEOUT_EXTRA > 0 ? max_ms + std::chrono::seconds(TEST_TIMEOUT_EXTRA) : max_ms;
    util::EventLoop::main().run_until([&] {
        if (std::chrono::steady_clock::now() - wait_start > delay) {
            throw std::runtime_error(util::format("timed_wait_for exceeded %1 ms", delay.count()));
        }
        return condition();
    });
}

void timed_sleeping_wait_for(util::FunctionRef<bool()> condition, std::chrono::milliseconds max_ms,
                             std::chrono::milliseconds sleep_ms)
{
    const auto wait_start = std::chrono::steady_clock::now();
    const auto delay = TEST_TIMEOUT_EXTRA > 0 ? max_ms + std::chrono::seconds(TEST_TIMEOUT_EXTRA) : max_ms;
    while (!condition()) {
        if (std::chrono::steady_clock::now() - wait_start > delay) {
            throw std::runtime_error(util::format("timed_sleeping_wait_for exceeded %1 ms", delay.count()));
        }
        std::this_thread::sleep_for(sleep_ms);
    }
}

#if TESSERA_ENABLE_SYNC

void wait_for_advance(Database& database)
{
    struct Context : BindingContext {
        Database& database;
        DB::version_type target_version;
        bool& done;
        Context(Database& database, bool& done)
            : database(database)
            , target_version(*database.latest_snapshot_version())
            , done(done)
        {
            // Are we already there...
            if (database.read_transaction_version().version >= target_version) {
                done = true;
            }
        }

        void did_change(std::vector<ObserverState> const&, std::vector<void*> const&, bool) override
        {
            if (database.read_transaction_version().version >= target_version) {
                done = true;
            }
        }
    };

    bool done = false;
    database.m_binding_context = std::make_unique<Context>(database, done);
    timed_wait_for([&] {
        return done;
    });
    database.m_binding_context = nullptr;
}

StatusWith<std::shared_ptr<Database>> async_open_database(const Database::Config& config)
{
    auto task = Database::get_synchronized_database(config);
    auto sw = task->start().get_no_throw();
    if (sw.is_ok())
        return Database::get_shared_database(std::move(sw.get_value()));
    return sw.get_status();
}

std::shared_ptr<Database> successfully_async_open_database(const Database::Config& config)
{
    auto status = async_open_database(config);
    REQUIRE(status.is_ok());
    return status.get_value();
}

#endif // TESSERA_ENABLE_SYNC

class TestHelper {
public:
    static DBRef& get_db(SharedDatabase const& shared_database)
    {
        return Database::Internal::get_db(*shared_database);
    }
};

namespace reset_utils {

Obj create_object(Database& database, StringData object_type, util::Optional<ObjectId> primary_key,
                  util::Optional<Partition> partition)
{
    auto table = tessera::ObjectStore::table_for_object_type(database.read_group(), object_type);
    REQUIRE(table);
    FieldValues values = {};
    if (partition) {
        ColKey col = table->get_column_key(partition->property_name);
        TESSERA_ASSERT(col);
        values.insert(col, Mixed{partition->value});
    }
    return table->create_object_with_primary_key(primary_key ? *primary_key : ObjectId::gen(), std::move(values));
}

namespace {

TableRef get_table(Database& database, StringData object_type)
{
    return tessera::ObjectStore::table_for_object_type(database.read_group(), object_type);
}

// Run through the client reset steps manually without involving a sync server.
// Useful for speed and when integration testing is not available on a platform.
struct FakeLocalClientReset : public TestClientReset {
    FakeLocalClientReset(const Database::Config& local_config, const Database::Config& remote_config)
        : TestClientReset(local_config, remote_config)
    {
        TESSERA_ASSERT(m_local_config.sync_config);
        m_mode = m_local_config.sync_config->client_resync_mode;
        TESSERA_ASSERT(m_mode == ClientResyncMode::DiscardLocal || m_mode == ClientResyncMode::Recover);
        // Turn off real sync. But we still need a SyncClientHistory for recovery mode so fake it.
        m_local_config.sync_config = {};
        m_remote_config.sync_config = {};
        m_local_config.force_sync_history = true;
        m_remote_config.force_sync_history = true;
        m_local_config.in_memory = true;
        m_local_config.encryption_key = std::vector<char>();
        m_remote_config.in_memory = true;
        m_remote_config.encryption_key = std::vector<char>();
    }

    void run() override
    {
        m_did_run = true;
        auto local_database = Database::get_shared_database(m_local_config);
        if (m_on_setup) {
            local_database->begin_transaction();
            m_on_setup(local_database);
            local_database->commit_transaction();

            // Update the sync history to mark this initial setup state as if it
            // has been uploaded so that it doesn't replay during recovery.
            auto history_local = dynamic_cast<sync::ClientHistory*>(
                local_database->read_group().get_replication()->_get_history_write());
            TESSERA_ASSERT(history_local);
            sync::version_type current_version;
            sync::SaltedFileIdent file_ident;
            sync::SyncProgress progress;
            history_local->get_status(current_version, file_ident, progress);
            progress.upload.client_version = current_version;
            progress.upload.last_integrated_server_version = current_version;
            sync::VersionInfo info_out;
            history_local->set_sync_progress(progress, 0, info_out);
        }
        {
            local_database->begin_transaction();
            auto obj = create_object(*local_database, "object", m_pk_driving_reset);
            auto col = obj.get_table()->get_column_key("value");
            obj.set(col, 1);
            obj.set(col, 2);
            obj.set(col, 3);
            local_database->commit_transaction();

            local_database->begin_transaction();
            obj.set(col, 4);
            if (m_make_local_changes) {
                m_make_local_changes(local_database);
            }
            local_database->commit_transaction();
            if (m_on_post_local) {
                m_on_post_local(local_database);
            }
        }

        {
            auto remote_database = Database::get_shared_database(m_remote_config);
            remote_database->begin_transaction();
            if (m_on_setup) {
                m_on_setup(remote_database);
            }

            // fake a sync by creating an object with the same pk
            create_object(*remote_database, "object", m_pk_driving_reset);

            for (int i = 0; i < 2; ++i) {
                auto table = get_table(*remote_database, "object");
                auto col = table->get_column_key("value");
                table->begin()->set(col, i + 5);
            }

            if (m_make_remote_changes) {
                m_make_remote_changes(remote_database);
            }
            remote_database->commit_transaction();

            auto local_db = TestHelper::get_db(local_database);
            auto logger = util::Logger::get_default_logger();
            sync::ClientReset reset_config{m_mode,
                                           TestHelper::get_db(remote_database),
                                           {ErrorCodes::SyncClientResetRequired, "Bad client file ident"}};

            using _impl::client_reset::perform_client_reset_diff;
            perform_client_reset_diff(*local_db, reset_config, *logger);

            remote_database->close();
            if (m_on_post_reset) {
                m_on_post_reset(local_database);
            }
        }
    }

private:
    ClientResyncMode m_mode;
};
} // anonymous namespace

#if TESSERA_ENABLE_SYNC


#endif // TESSERA_ENABLE_SYNC


TestClientReset::TestClientReset(const Database::Config& local_config, const Database::Config& remote_config)
    : m_local_config(local_config)
    , m_remote_config(remote_config)
{
}
TestClientReset::~TestClientReset()
{
    // make sure we didn't forget to call run()
    TESSERA_ASSERT(m_did_run || !(m_make_local_changes || m_make_remote_changes || m_on_post_local || m_on_post_reset));
}

TestClientReset* TestClientReset::setup(Callback&& on_setup)
{
    m_on_setup = std::move(on_setup);
    return this;
}
TestClientReset* TestClientReset::make_local_changes(Callback&& changes_local)
{
    m_make_local_changes = std::move(changes_local);
    return this;
}
TestClientReset* TestClientReset::populate_initial_object(InitialObjectCallback&& callback)
{
    m_populate_initial_object = std::move(callback);
    return this;
}

TestClientReset* TestClientReset::make_remote_changes(Callback&& changes_remote)
{
    m_make_remote_changes = std::move(changes_remote);
    return this;
}
TestClientReset* TestClientReset::on_post_local_changes(Callback&& post_local)
{
    m_on_post_local = std::move(post_local);
    return this;
}
TestClientReset* TestClientReset::on_post_reset(Callback&& post_reset)
{
    m_on_post_reset = std::move(post_reset);
    return this;
}
TestClientReset* TestClientReset::set_development_mode(bool)
{
    return this;
}

void TestClientReset::set_pk_of_object_driving_reset(const ObjectId& pk)
{
    m_pk_driving_reset = pk;
}

ObjectId TestClientReset::get_pk_of_object_driving_reset() const
{
    return m_pk_driving_reset;
}

void TestClientReset::disable_wait_for_reset_completion()
{
    m_wait_for_reset_completion = false;
}

std::unique_ptr<TestClientReset> make_fake_local_client_reset(const Database::Config& local_config,
                                                              const Database::Config& remote_config)
{
    return std::make_unique<FakeLocalClientReset>(local_config, remote_config);
}

} // namespace reset_utils

} // namespace tessera
