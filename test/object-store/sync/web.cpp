// Runs in a browser only, against a server that was started for it:
// tools/verify/web-tests.sh. The other sync tests start the server in their own
// process, which a page cannot do, so without this nothing would run the
// WebSocket code for browsers.

#include "util/event_loop.hpp"
#include "util/test_file.hpp"

#include <tessera/object-store/object_schema.hpp>
#include <tessera/object-store/property.hpp>
#include <tessera/object-store/schema.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>

#include <catch2/catch_all.hpp>

#include <chrono>
#include <cstdlib>
#include <memory>
#include <optional>

using namespace tessera;
using namespace tessera::util;

namespace {

const Schema schema{
    {"object", {{"_id", PropertyType::Int, Property::IsPrimary{true}}, {"text", PropertyType::String}}},
};

template <typename Predicate>
void wait_until(Predicate&& predicate)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    bool in_time = true;
    EventLoop::main().run_until([&] {
        in_time = std::chrono::steady_clock::now() < deadline;
        return predicate() || !in_time;
    });
    REQUIRE(in_time);
}

struct Client {
    SyncTestFile config;
    SharedDatabase database;

    // Each client has its own connection to the server
    Client(const char* name, const char* server_url, const char* token)
        : config(
              [&] {
                  auto manager = SyncManager::create(SyncClientConfig());
                  manager->set_server_url(server_url);
                  return tessera::TokenUser::create(manager, name, token);
              }(),
              "/web", schema)
        , database(Database::get_shared_database(config))
    {
    }

    void write(int64_t id, const std::string& text)
    {
        database->begin_transaction();
        auto table = database->read_group().get_table("class_object");
        table->create_object_with_primary_key(id).set(table->get_column_key("text"), text);
        database->commit_transaction();
    }

    void sync()
    {
        // When waiting takes too long, the callback is called after this has returned
        auto wait = [](auto&& start) {
            auto result = std::make_shared<std::optional<Status>>();
            start([result](Status status) {
                *result = status;
            });
            wait_until([&] {
                return result->has_value();
            });
            REQUIRE(**result == Status::OK());
        };
        auto session = database->sync_session();
        wait([&](auto done) {
            session->wait_for_upload_completion(std::move(done));
        });
        wait([&](auto done) {
            session->wait_for_download_completion(std::move(done));
        });
        database->refresh();
    }

    std::string text(int64_t id)
    {
        auto table = database->read_group().get_table("class_object");
        auto key = table->find_primary_key(id);
        return key ? std::string(table->get_object(key).get<StringData>("text")) : "(missing)";
    }
};

} // anonymous namespace

TEST_CASE("web: a user stays logged in when there is no server", "[web]") {
    const char* server_url = std::getenv("UNITTEST_SYNC_SERVER");
    if (!server_url)
        SKIP("UNITTEST_SYNC_SERVER says where the server is");

    // To a page, a server that refuses a connection looks the same as none at all
    Client client("a", (std::string(server_url) + "/nothing-here").c_str(), "token");
    auto session = client.database->sync_session();
    int num_failures = 0;
    session->register_connection_change_callback([&](auto, SyncSession::ConnectionState state) {
        if (state == SyncSession::ConnectionState::Disconnected)
            ++num_failures;
    });
    wait_until([&] {
        return num_failures >= 2;
    });
    CHECK(session->user()->state() == SyncUser::State::LoggedIn);
    CHECK(session->state() == SyncSession::State::Active);
}

TEST_CASE("web: two clients exchange changes through a server", "[web]") {
    const char* server_url = std::getenv("UNITTEST_SYNC_SERVER");
    const char* token = std::getenv("UNITTEST_SYNC_TOKEN");
    if (!server_url || !token)
        SKIP("UNITTEST_SYNC_SERVER and UNITTEST_SYNC_TOKEN say where the server is");

    Client a("a", server_url, token);
    Client b("b", server_url, token);

    a.write(1, "from a");
    a.sync();
    b.sync();
    CHECK(b.text(1) == "from a");

    // Larger than one frame, and than what a socket takes at once
    const std::string large(1'000'000, 'x');
    b.write(2, large);
    b.sync();
    a.sync();
    CHECK((a.text(2) == large)); // The parentheses keep Catch from printing it

    // The server also sends what a client did not ask for
    a.write(3, "without asking");
    wait_until([&] {
        b.database->refresh();
        return b.text(3) == "without asking";
    });
}
