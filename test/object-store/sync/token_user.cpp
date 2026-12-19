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
#include <tessera/object-store/impl/realm_coordinator.hpp>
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

void write_object(const SharedRealm& realm, int64_t id)
{
    realm->begin_transaction();
    auto table = realm->read_group().get_table("class_object");
    table->create_object_with_primary_key(id).set("value", id);
    realm->commit_transaction();
}

} // namespace

TEST_CASE("TokenUser: an accepted token syncs", "[sync][token_user]") {
    TestSyncManager tsm({}, verifying_server());
    auto user = TokenUser::create(tsm.sync_manager(), "alice", mint_token("alice", never));

    SyncTestFile config(user, "partition", schema);
    auto realm = Realm::get_shared_realm(config);
    write_object(realm, 1);
    REQUIRE_FALSE(wait_for_upload(*realm));
    REQUIRE_FALSE(wait_for_download(*realm));
    CHECK(user->state() == SyncUser::State::LoggedIn);

    // A second user, on a second file, receives what the first wrote: the
    // tokens let both through, and the data really went via the server.
    auto bob = TokenUser::create(tsm.sync_manager(), "bob", mint_token("bob", never));
    SyncTestFile config_2(bob, "partition", schema);
    auto realm_2 = Realm::get_shared_realm(config_2);
    REQUIRE_FALSE(wait_for_download(*realm_2));
    realm_2->refresh();
    CHECK(realm_2->read_group().get_table("class_object")->size() == 1);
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
    auto realm = Realm::get_shared_realm(config);
    write_object(realm, 1);
    REQUIRE_FALSE(wait_for_upload(*realm));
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
    auto realm = Realm::get_shared_realm(config);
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
    auto realm = Realm::get_shared_realm(config);
    write_object(realm, 1);
    REQUIRE_FALSE(wait_for_upload(*realm));
    CHECK(refreshes >= 2);
    CHECK(user->state() == SyncUser::State::LoggedIn);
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
    auto realm = Realm::get_shared_realm(config);
    REQUIRE_FALSE(wait_for_download(*realm));
    auto session = realm->sync_session();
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
    write_object(realm, 2);
    REQUIRE_FALSE(wait_for_upload(*realm));
}

TEST_CASE("TokenUser: file actions wait for the file to close", "[sync][token_user]") {
    TestSyncManager tsm;
    auto user = TokenUser::create(tsm.sync_manager(), "alice", "token");

    TestFile config;
    config.schema = schema;
    config.persist();
    auto path = config.path;

    SECTION("back up, then delete") {
        auto realm = Realm::get_shared_realm(config);
        write_object(realm, 7);

        std::string recovery = user->create_file_action(SyncFileAction::BackUpThenDeleteRealm, path, std::nullopt);
        CHECK_FALSE(recovery.empty());
        CHECK(recovery.find("recovered-realms") != std::string::npos);
        REQUIRE(user->pending_file_actions().size() == 1);

        // Still open, so nothing happens.
        CHECK_FALSE(user->run_file_action(path));
        CHECK(util::File::exists(path));

        realm->close();
        realm = nullptr;
        _impl::RealmCoordinator::clear_all_caches();
        CHECK(user->run_file_action(path));
        CHECK_FALSE(util::File::exists(path));
        CHECK(user->pending_file_actions().empty());

        // The backup is a real copy of the file, data and all.
        Realm::Config recovered;
        recovered.path = recovery;
        recovered.schema = schema;
        recovered.schema_version = config.schema_version;
        recovered.schema_mode = SchemaMode::Immutable;
        auto recovered_realm = Realm::get_shared_realm(recovered);
        CHECK(recovered_realm->read_group().get_table("class_object")->size() == 1);
    }

    SECTION("delete") {
        Realm::get_shared_realm(config)->close();
        _impl::RealmCoordinator::clear_all_caches();
        CHECK(user->create_file_action(SyncFileAction::DeleteRealm, path, std::nullopt).empty());
        CHECK(user->run_file_action(path));
        CHECK_FALSE(util::File::exists(path));
    }

    SECTION("a later delete does not replace a backup") {
        auto recovery = user->create_file_action(SyncFileAction::BackUpThenDeleteRealm, path, std::nullopt);
        CHECK(user->create_file_action(SyncFileAction::DeleteRealm, path, std::nullopt) == recovery);
        REQUIRE(user->pending_file_actions().size() == 1);
        CHECK(user->pending_file_actions()[0].action == SyncFileAction::BackUpThenDeleteRealm);
    }

    CHECK_FALSE(user->run_file_action("/no/such/action"));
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
    auto realm = Realm::get_shared_realm(config);
    REQUIRE_FALSE(wait_for_download(*realm));
    REQUIRE(refreshes == 0);

    // Now move the server's clock past the expiry, under the open connection.
    // The next UPLOAD is refused with "access token expired", and that must
    // lead to a refresh rather than a dead session.
    tsm.sync_server().advance_clock(std::chrono::seconds(seconds_from_now(7200)));
    write_object(realm, 1);
    REQUIRE_FALSE(wait_for_upload(*realm));
    CHECK(refreshes >= 1);
    CHECK(user->state() == SyncUser::State::LoggedIn);
}
