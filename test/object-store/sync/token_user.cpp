// TokenUser against a sync server that verifies tokens, as a deployed one does.
//
// Every other object-store sync test runs against a server with no public key,
// which authenticates nobody, so none of them can tell a user whose token is
// accepted from one whose token is ignored. These tests give the server the
// suite's public key and mint tokens with the matching private key.

#include <util/event_loop.hpp>
#include <util/test_file.hpp>
#include <util/test_utils.hpp>
#include <util/sync/session_util.hpp>
#include <util/sync/sync_test_utils.hpp>

#include "../util/test_path.hpp"

#include <tessera/db.hpp>
#include <tessera/object-store/impl/database_coordinator.hpp>
#include <tessera/object-store/property.hpp>
#include <tessera/object-store/schema.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>
#include <tessera/sync/server/crypto_server.hpp>
#include <tessera/util/base64.hpp>
#include <tessera/util/file.hpp>

#include <catch2/catch_all.hpp>

// Note: wait_for_upload() and wait_for_download() return true on *failure*.

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>

using namespace tessera;

namespace {

constexpr int64_t never = -1;

std::string to_base64(const char* data, size_t size)
{
    std::string out;
    out.resize(util::base64_encoded_size(size));
    util::base64_encode(StringData{data, size}, out);
    return out;
}

// Mints a token the way `tessera-token` does, signed with the key whose public
// half the test server is given.
std::string mint_token(const std::string& identity, int64_t expires)
{
    std::string payload = "{\"identity\":\"" + identity + "\",\"access\":[\"download\",\"upload\"]";
    payload += ",\"expires\":" + (expires == never ? std::string("null") : std::to_string(expires)) + "}";
    auto key = sync::PKey::load_private(test_util::get_test_resource_path() + "test.pem");
    util::Buffer<unsigned char> signature;
    key.sign(BinaryData{payload.data(), payload.size()}, signature);
    return to_base64(payload.data(), payload.size()) + ":" +
           to_base64(reinterpret_cast<const char*>(signature.data()), signature.size());
}

int64_t seconds_from_now(int64_t seconds)
{
    using namespace std::chrono;
    return duration_cast<std::chrono::seconds>(system_clock::now().time_since_epoch()).count() + seconds;
}

SyncServer::Config verifying_server()
{
    SyncServer::Config config;
    config.public_key_path = "test_pubkey.pem";
    return config;
}

const Schema schema{
    {"object", {{"_id", PropertyType::Int, Property::IsPrimary{true}}, {"value", PropertyType::Int}}},
};

void write_object(const SharedDatabase& database, int64_t id)
{
    database->begin_transaction();
    auto table = database->read_group().get_table("class_object");
    table->create_object_with_primary_key(id).set("value", id);
    database->commit_transaction();
}

} // namespace

TEST_CASE("TokenUser: an accepted token syncs", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", never));

    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);
    write_object(database, 1);
    REQUIRE_FALSE(wait_for_upload(*database));
    REQUIRE_FALSE(wait_for_download(*database));
    CHECK(user->state() == SyncUser::State::LoggedIn);

    // A second user, on a second file, receives what the first wrote: the
    // tokens let both through, and the data really went via the server.
    auto bob = TokenUser::create(tsm.sync_manager(), "bob", mint_token("bob", never));
    SyncTestFile config_2(bob, "partition", schema);
    auto database_2 = Database::get_shared_database(config_2);
    REQUIRE_FALSE(wait_for_download(*database_2));
    database_2->refresh();
    CHECK(database_2->read_group().get_table("class_object")->size() == 1);
}

TEST_CASE("TokenUser: a refused token is refreshed", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    // The server's clock starts at zero; move it past the first token's expiry
    // so that the handshake refuses it with 401.
    tsm.sync_server().advance_clock(std::chrono::seconds(2000));

    std::atomic<int> refreshes{0};
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", 1000), [&](auto done) {
        ++refreshes;
        done(mint_token("alice", never));
    });
    // The client's own clock says the token expired long ago; with a refresher
    // that alone is reason to refresh before connecting.
    CHECK(user->access_token_refresh_required());

    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);
    write_object(database, 1);
    REQUIRE_FALSE(wait_for_upload(*database));
    CHECK(refreshes >= 1);
    CHECK(user->state() == SyncUser::State::LoggedIn);
    CHECK_FALSE(user->access_token_refresh_required());
}

TEST_CASE("TokenUser: a 401 with no way to refresh logs the user out", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());

    // Signed with nothing the server trusts, so the handshake refuses it
    // whatever the clocks say. Expiry is never, so the client does not try to
    // refresh before connecting: the refusal has to come from the server.
    std::string bad_token = mint_token("alice", never);
    bad_token.back() = bad_token.back() == 'A' ? 'B' : 'A';

    std::optional<TokenUser::Refresher> refresher;
    std::string expected_reason;
    SECTION("no refresher") {
        expected_reason = "no way to refresh";
    }
    SECTION("the refresher reports AuthError") {
        refresher = [](auto done) {
            done(Status{ErrorCodes::AuthError, "account disabled"});
        };
        expected_reason = "account disabled";
    }

    auto user = TokenUser::create(tsm.sync_manager(), "alice", bad_token, refresher.value_or(nullptr));

    std::mutex mutex;
    std::optional<SyncError> error;
    SyncTestFile config(user, "partition", schema, [&](std::shared_ptr<SyncSession>, SyncError e) {
        std::lock_guard lock(mutex);
        if (!error)
            error = std::move(e);
    });
    auto database = Database::get_shared_database(config);
    timed_wait_for([&] {
        std::lock_guard lock(mutex);
        return error.has_value();
    });
    std::lock_guard lock(mutex);
    REQUIRE(error);
    CHECK(error->status == ErrorCodes::AuthError);
    CHECK_THAT(error->status.reason(), Catch::Matchers::ContainsSubstring(expected_reason));
    CHECK(user->state() == SyncUser::State::LoggedOut);
}

TEST_CASE("TokenUser: a transient refresh failure keeps the user logged in", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    tsm.sync_server().advance_clock(std::chrono::seconds(2000));

    // The first refresh fails as a network outage would; the second succeeds.
    std::atomic<int> refreshes{0};
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", 1000), [&](auto done) {
        if (++refreshes == 1)
            done(Status{ErrorCodes::ConnectionClosed, "offline"});
        else
            done(mint_token("alice", never));
    });

    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);
    write_object(database, 1);
    REQUIRE_FALSE(wait_for_upload(*database));
    CHECK(refreshes >= 2);
    CHECK(user->state() == SyncUser::State::LoggedIn);
}

// A browser reports every failed connection in the same way, also when the network is
// only away for a moment.
TEST_CASE("TokenUser: a lost connection does not log out a user with no refresher", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", never));
    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);

    sync::SessionErrorInfo error{Status{ErrorCodes::ConnectionClosed, "abnormal closure"}, sync::IsFatal{false}};
    error.action = sync::ProtocolErrorInfo::Action::RefreshUser;
    SyncSession::OnlyForTesting::handle_error(*database->sync_session(), std::move(error));
    CHECK(user->state() == SyncUser::State::LoggedIn);

    write_object(database, 1);
    REQUIRE_FALSE(wait_for_upload(*database));
}

TEST_CASE("TokenUser: reads the expiry the token claims", "[sync][token_user]") {
    TestSyncManager tsm;
    auto refresher = [](auto done) {
        done(std::string("unused"));
    };

    auto soon = TokenUser::create(tsm.sync_manager(), "a", mint_token("a", seconds_from_now(10)), refresher);
    REQUIRE(soon->access_token_expiry());
    CHECK(soon->access_token_refresh_required()); // inside the 30 second margin

    auto later = TokenUser::create(tsm.sync_manager(), "a", mint_token("a", seconds_from_now(3600)), refresher);
    REQUIRE(later->access_token_expiry());
    CHECK_FALSE(later->access_token_refresh_required());

    auto forever = TokenUser::create(tsm.sync_manager(), "a", mint_token("a", never), refresher);
    CHECK_FALSE(forever->access_token_expiry());
    CHECK_FALSE(forever->access_token_refresh_required());

    auto garbage = TokenUser::create(tsm.sync_manager(), "a", "not a token", refresher);
    CHECK_FALSE(garbage->access_token_expiry());
    CHECK_FALSE(garbage->access_token_refresh_required());

    // A JWT is base64url without padding, so try each length the last group can have, and characters that differ
    // from those of plain base64.
    for (std::string filler : {"", "a", "ab", "abc", "???~~~>>>"}) {
        std::string payload = util::format(R"({"exp":2000000000,"sub":"%1"})", filler);
        std::string encoded(util::base64_encoded_size(payload.size()), '\0');
        util::base64_encode(payload, encoded);
        std::replace(encoded.begin(), encoded.end(), '+', '-');
        std::replace(encoded.begin(), encoded.end(), '/', '_');
        encoded.resize(encoded.find('=') == std::string::npos ? encoded.size() : encoded.find('='));
        auto jwt = TokenUser::create(tsm.sync_manager(), "a", "eyJhbGciOiJSUzI1NiJ9." + encoded + ".c2ln", refresher);
        CAPTURE(encoded);
        REQUIRE(jwt->access_token_expiry());
        CHECK(std::chrono::system_clock::to_time_t(*jwt->access_token_expiry()) == 2000000000);
    }

    // Without a refresher there is nothing to ask, so an expired token is left
    // for the server to refuse.
    auto no_refresher = TokenUser::create(tsm.sync_manager(), "a", mint_token("a", seconds_from_now(-10)));
    CHECK_FALSE(no_refresher->access_token_refresh_required());

    soon->set_access_token(mint_token("a", seconds_from_now(3600)));
    CHECK_FALSE(soon->access_token_refresh_required());
}

TEST_CASE("TokenUser: log_out stops sessions and log_in resumes them", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", never));

    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);
    REQUIRE_FALSE(wait_for_download(*database));
    auto session = database->sync_session();
    REQUIRE(sessions_are_active(*session));

    user->log_out();
    CHECK(user->state() == SyncUser::State::LoggedOut);
    timed_wait_for([&] {
        return sessions_are_inactive(*session);
    });

    user->log_in(mint_token("alice", never));
    CHECK(user->state() == SyncUser::State::LoggedIn);
    timed_wait_for([&] {
        return sessions_are_active(*session);
    });
    write_object(database, 2);
    REQUIRE_FALSE(wait_for_upload(*database));
}

TEST_CASE("TokenUser: file actions wait for the file to close", "[sync][token_user]") {
    TestSyncManager tsm;
    auto user = TokenUser::create(tsm.sync_manager(), "alice", "token");

    TestFile config;
    config.schema = schema;
    config.persist();
    auto path = config.path;

    SECTION("back up, then delete") {
        auto database = Database::get_shared_database(config);
        write_object(database, 7);

        std::string recovery = user->create_file_action(SyncFileAction::BackUpThenDeleteDatabase, path, std::nullopt);
        CHECK_FALSE(recovery.empty());
        CHECK(recovery.find("recovered-databases") != std::string::npos);
        REQUIRE(user->pending_file_actions().size() == 1);

        // Still open, so nothing happens.
        CHECK_FALSE(user->run_file_action(path));
        CHECK(util::File::exists(path));

        database->close();
        database = nullptr;
        _impl::DatabaseCoordinator::clear_all_caches();
        CHECK(user->run_file_action(path));
        CHECK_FALSE(util::File::exists(path));
        CHECK(user->pending_file_actions().empty());

        // The backup is a real copy of the file, data and all.
        Database::Config recovered;
        recovered.path = recovery;
        recovered.schema = schema;
        recovered.schema_version = config.schema_version;
        recovered.schema_mode = SchemaMode::Immutable;
        auto recovered_database = Database::get_shared_database(recovered);
        CHECK(recovered_database->read_group().get_table("class_object")->size() == 1);
    }

    SECTION("delete") {
        Database::get_shared_database(config)->close();
        _impl::DatabaseCoordinator::clear_all_caches();
        CHECK(user->create_file_action(SyncFileAction::DeleteDatabase, path, std::nullopt).empty());
        CHECK(user->run_file_action(path));
        CHECK_FALSE(util::File::exists(path));
    }

    SECTION("a later delete does not replace a backup") {
        auto recovery = user->create_file_action(SyncFileAction::BackUpThenDeleteDatabase, path, std::nullopt);
        CHECK(user->create_file_action(SyncFileAction::DeleteDatabase, path, std::nullopt) == recovery);
        REQUIRE(user->pending_file_actions().size() == 1);
        CHECK(user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteDatabase);
    }

    CHECK_FALSE(user->run_file_action("/no/such/action"));
}

// A server that has lost its data, or been restored from a backup, does not know
// the client's file and says so with an error code and nothing else.
TEST_CASE("client reset when the server refuses the client's file", "[sync][client reset]") {
    TestFile file;
    auto open = [&](TestSyncManager& tsm, ClientResyncMode mode) {
        auto user = TokenUser::create(tsm.sync_manager(), "alice", "token");
        Database::Config config = file;
        config.schema = schema;
        config.schema_mode = SchemaMode::AdditiveExplicit;
        config.sync_config = std::make_shared<SyncConfig>(user, "partition");
        config.sync_config->stop_policy = SyncSessionStopPolicy::Immediately;
        config.sync_config->client_resync_mode = mode;
        return config;
    };
    auto ids = [](const SharedDatabase& database) {
        database->refresh();
        std::vector<int64_t> ids;
        for (auto& obj : *database->read_group().get_table("class_object"))
            ids.push_back(obj.get<Int>("value"));
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    {
        TestSyncManager old_server;
        auto config = open(old_server, ClientResyncMode::Manual);
        auto database = Database::get_shared_database(config);
        write_object(database, 1);
        REQUIRE_FALSE(wait_for_upload(*database));
        REQUIRE_FALSE(wait_for_download(*database));
        database->sync_session()->pause();
        write_object(database, 2); // Never reaches the old server
    }
    _impl::DatabaseCoordinator::clear_all_caches();

    TestSyncManager new_server;
    {
        SyncTestFile other(TokenUser::create(new_server.sync_manager(), "bob", "token"), "partition", schema);
        auto database = Database::get_shared_database(other);
        write_object(database, 3);
        REQUIRE_FALSE(wait_for_upload(*database));
    }

    std::promise<SyncError> error;
    auto set_error = [&, once = std::make_shared<std::atomic<bool>>(false)](std::shared_ptr<SyncSession>,
                                                                            SyncError e) {
        if (!once->exchange(true))
            error.set_value(std::move(e));
    };

    SECTION("recover applies the unsent changes to the new copy") {
        auto config = open(new_server, ClientResyncMode::Recover);
        config.sync_config->error_handler = set_error;
        auto database = Database::get_shared_database(config);
        REQUIRE_FALSE(wait_for_download(*database));
        REQUIRE_FALSE(wait_for_upload(*database));
        CHECK(ids(database) == std::vector<int64_t>{2, 3});
    }

    SECTION("discard local keeps only what the server has") {
        auto config = open(new_server, ClientResyncMode::DiscardLocal);
        config.sync_config->error_handler = set_error;
        auto database = Database::get_shared_database(config);
        REQUIRE_FALSE(wait_for_download(*database));
        CHECK(ids(database) == std::vector<int64_t>{3});
    }

    SECTION("manual leaves a file action for the application") {
        auto config = open(new_server, ClientResyncMode::Manual);
        config.sync_config->error_handler = set_error;
        // Qualified, because windows.h has an enumerator of the same name.
        auto user = std::static_pointer_cast<tessera::TokenUser>(config.sync_config->user);
        auto database = Database::get_shared_database(config);
        auto future = error.get_future();
        REQUIRE(future.wait_for(std::chrono::seconds(60)) == std::future_status::ready);
        auto e = future.get();
        CHECK(e.status == ErrorCodes::SyncClientResetRequired);
        CHECK(e.is_client_reset_requested());
        REQUIRE(user->pending_file_actions().size() == 1);
        CHECK(user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteDatabase);
        CHECK(user->pending_file_actions()[0].original_path == file.path);
    }
}

TEST_CASE("TokenUser: pending file actions survive a restart", "[sync][token_user]") {
    TestSyncManager tsm;
    TestFile config;
    config.schema = schema;
    config.persist();
    const auto path = config.path;
    const auto actions_path = util::File::resolve("alice-file-actions.json", util::File::parent_dir(path));
    // Each call stands for a new run of the application.
    auto start = [&](std::string file = {}) {
        return TokenUser::create(tsm.sync_manager(), "alice", "token", {}, file.empty() ? actions_path : file);
    };
    write_object(Database::get_shared_database(config), 7);
    _impl::DatabaseCoordinator::clear_all_caches();
    util::File::try_remove(actions_path);

    SECTION("an action is carried out by the next run, once") {
        CHECK(start()->pending_file_actions().empty());
        CHECK_FALSE(util::File::exists(actions_path));
        auto recovery = start()->create_file_action(SyncFileAction::BackUpThenDeleteDatabase, path, std::nullopt);

        auto user = start();
        REQUIRE(user->pending_file_actions().size() == 1);
        CHECK(user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteDatabase);
        CHECK(user->pending_file_actions()[0].original_path == path);
        CHECK(user->pending_file_actions()[0].recovery_path == recovery);
        CHECK(user->run_file_action(path));
        CHECK_FALSE(util::File::exists(path));
        CHECK(util::File::exists(recovery));

        CHECK(start()->pending_file_actions().empty());
        CHECK_FALSE(start()->run_file_action(path));
    }

    SECTION("the files can move between runs, as they do on iOS") {
        const std::string root = util::make_temp_dir();
        const std::string old_dir = util::File::resolve("old", root), new_dir = util::File::resolve("new", root);
        util::make_dir(old_dir);
        const auto old_actions = util::File::resolve("actions.json", old_dir);
        start(old_actions)
            ->create_file_action(SyncFileAction::DeleteDatabase, util::File::resolve("app.tess", old_dir),
                                 std::nullopt);
        start(old_actions)->create_file_action(SyncFileAction::DeleteDatabase, path, std::nullopt);
        util::File::move(old_dir, new_dir);

        auto actions = start(util::File::resolve("actions.json", new_dir))->pending_file_actions();
        REQUIRE(actions.size() == 2);
        CHECK(actions[0].original_path == util::File::resolve("app.tess", new_dir));
        CHECK(actions[1].original_path == path);
        util::try_remove_dir_recursive(root);
    }

    SECTION("a file that cannot be read is ignored, and replaced") {
        for (std::string text :
             {"", "{", "[]", "{\"actions\": [{}]}", "{\"actions\": [{\"action\": \"explode\"}]}"}) {
            CAPTURE(text);
            {
                util::File file(actions_path, util::File::mode_Write);
                file.write(0, text);
            }
            CHECK(start()->pending_file_actions().empty());
        }
        start()->create_file_action(SyncFileAction::DeleteDatabase, path, std::nullopt);
        CHECK(start()->pending_file_actions().size() == 1);
    }

    SECTION("the file is kept if finishing the action cannot be recorded") {
        auto user = start(util::File::resolve("missing/actions.json", util::File::parent_dir(path)));
        user->create_file_action(SyncFileAction::DeleteDatabase, path, std::nullopt);
        CHECK(user->pending_file_actions().size() == 1);
        CHECK_FALSE(user->run_file_action(path));
        CHECK(util::File::exists(path));
        CHECK(user->pending_file_actions().size() == 1);
    }
    util::File::try_remove(actions_path);
}

TEST_CASE("TokenUser: a token that expires mid-session is refreshed", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());

    // Good for an hour by the client's clock, so it connects without
    // refreshing first. The server's clock starts at zero, so it agrees.
    std::atomic<int> refreshes{0};
    auto user =
        TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", seconds_from_now(3600)), [&](auto done) {
            ++refreshes;
            done(mint_token("alice", never));
        });

    SyncTestFile config(user, "partition", schema);
    auto database = Database::get_shared_database(config);
    REQUIRE_FALSE(wait_for_download(*database));
    REQUIRE(refreshes == 0);

    // Now move the server's clock past the expiry, under the open connection.
    // The next UPLOAD is refused with "access token expired", and that must
    // lead to a refresh rather than a dead session.
    tsm.sync_server().advance_clock(std::chrono::seconds(seconds_from_now(7200)));
    write_object(database, 1);
    REQUIRE_FALSE(wait_for_upload(*database));
    CHECK(refreshes >= 1);
    CHECK(user->state() == SyncUser::State::LoggedIn);
}
