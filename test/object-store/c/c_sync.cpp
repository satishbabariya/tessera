/*************************************************************************
 *
 * Copyright 2026 The Tessera Authors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 **************************************************************************/

#include "helpers.hpp"

#include "../util/test_file.hpp"

#include <tessera/util/file.hpp>

#include <atomic>
#include <future>
#include <mutex>
#include <thread>

using namespace tessera::c_test;

namespace {

/// The class and the property that all tests here use.
Owned<tessera_schema_t> make_schema()
{
    Owned<tessera_schema_t> schema;
    REQUIRE_OK(tessera_schema_new(schema.out()));
    REQUIRE_OK(tessera_schema_add_class(schema, "Item", TESSERA_CLASS_TOP_LEVEL));
    REQUIRE_OK(tessera_schema_add_property(schema, "_id", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE,
                                           TESSERA_PROPERTY_PRIMARY_KEY, nullptr));
    REQUIRE_OK(
        tessera_schema_add_property(schema, "count", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE, 0, nullptr));
    return schema;
}

std::string url_of(const SyncServer& server)
{
    return server.base_url() + "/tessera-sync";
}

struct Done {
    std::promise<std::pair<tessera_errno_e, std::string>> promise;

    static void call(void* userdata, tessera_errno_e error, const char* message)
    {
        static_cast<Done*>(userdata)->promise.set_value({error, message});
    }
    std::pair<tessera_errno_e, std::string> get()
    {
        auto future = promise.get_future();
        REQUIRE(future.wait_for(std::chrono::seconds(60)) == std::future_status::ready);
        return future.get();
    }
};

void eventually(const std::function<bool()>& condition)
{
    for (int i = 0; i < 6000 && !condition(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    REQUIRE(condition());
}

Owned<tessera_sync_session_t> session_of(tessera_database_t* database)
{
    Owned<tessera_sync_session_t> session;
    REQUIRE_OK(tessera_database_get_sync_session(database, session.out()));
    return session;
}

void upload(tessera_database_t* database)
{
    Done done;
    REQUIRE_OK(tessera_sync_session_on_uploaded(session_of(database), Done::call, &done, nullptr));
    auto [error, message] = done.get();
    INFO(message);
    REQUIRE(error == TESSERA_ERR_NONE);
}

void download(tessera_database_t* database)
{
    Done done;
    REQUIRE_OK(tessera_sync_session_on_downloaded(session_of(database), Done::call, &done, nullptr));
    auto [error, message] = done.get();
    INFO(message);
    REQUIRE(error == TESSERA_ERR_NONE);
    REQUIRE_OK(tessera_database_refresh(database, nullptr));
}

void write_item(tessera_database_t* database, int64_t id)
{
    tessera_class_key_t item;
    REQUIRE_OK(tessera_database_find_class(database, "Item", &item));
    REQUIRE_OK(tessera_database_begin_write(database));
    Owned<tessera_object_t> object;
    auto key = tessera_int_value(id);
    REQUIRE_OK(tessera_object_create_with_primary_key(database, item, &key, object.out(), nullptr));
    REQUIRE_OK(tessera_database_commit(database));
}

/// SIZE_MAX if that failed. For callbacks of sync too: Catch2's macros are not for several threads at once.
size_t try_count_items(tessera_database_t* database)
{
    tessera_class_key_t item;
    Owned<tessera_results_t> results;
    size_t count;
    if (tessera_database_find_class(database, "Item", &item) != TESSERA_ERR_NONE ||
        tessera_query(database, item, nullptr, nullptr, 0, results.out()) != TESSERA_ERR_NONE ||
        tessera_results_count(results, &count) != TESSERA_ERR_NONE)
        return SIZE_MAX;
    return count;
}

size_t count_items(tessera_database_t* database)
{
    size_t count = try_count_items(database);
    INFO(tessera_last_error_message());
    REQUIRE(count != SIZE_MAX);
    return count;
}

/// Everything that one device has.
struct Device {
    TestFile file;
    Owned<tessera_sync_client_t> client;
    Owned<tessera_user_t> user;
    Owned<tessera_sync_config_t> sync_config;
    Owned<tessera_config_t> config;

    Device(const std::string& url, const char* user_id = "alice", tessera_token_func_t token_callback = nullptr,
           void* userdata = nullptr, const char* file_actions_path = nullptr)
    {
        connect(url, user_id, token_callback, userdata, file_actions_path);
    }

    void connect(const std::string& url, const char* user_id = "alice", tessera_token_func_t token_callback = nullptr,
                 void* userdata = nullptr, const char* file_actions_path = nullptr)
    {
        REQUIRE_OK(tessera_sync_client_new(url.c_str(), client.out()));
        REQUIRE_OK(tessera_sync_client_set_user_agent(client, "c-test/1"));
        REQUIRE_OK(tessera_user_new(client, user_id, "token", token_callback, userdata, nullptr, file_actions_path,
                                    user.out()));
        REQUIRE_OK(tessera_sync_config_new(user, "/items", sync_config.out()));
        REQUIRE_OK(tessera_config_new(file.path.c_str(), config.out()));
        REQUIRE_OK(tessera_config_set_schema(config, make_schema(), 0));
    }

    ~Device()
    {
        config.reset();
        // The files are deleted next
        if (client)
            tessera_sync_client_wait_for_sessions(client);
    }

    Owned<tessera_database_t> open()
    {
        REQUIRE_OK(tessera_config_set_sync(config, sync_config));
        Owned<tessera_database_t> database;
        REQUIRE_OK(tessera_database_open(config, database.out()));
        return database;
    }
};

struct SyncErrors {
    struct Error {
        tessera_errno_e error;
        std::string message;
        bool is_fatal;
        bool is_client_reset;
        std::string recovery_path;
    };
    std::mutex mutex;
    std::vector<Error> errors;
    std::atomic<bool> always_had_session{true};
    std::atomic<int> count{0};

    static void call(void* userdata, tessera_sync_session_t* session, const tessera_sync_error_t* error)
    {
        auto& self = *static_cast<SyncErrors*>(userdata);
        tessera_session_state_e state;
        bool has_session = tessera_sync_session_get_state(session, &state) == TESSERA_ERR_NONE;
        std::lock_guard lock(self.mutex);
        self.always_had_session = self.always_had_session && has_session;
        self.errors.push_back({error->error, error->message, error->is_fatal, error->is_client_reset,
                               error->recovery_path ? error->recovery_path : ""});
        ++self.count;
    }
};

} // namespace

TEST_CASE("C: sync between two devices", "[sync][c]") {
    SyncServer server({});
    Device one(url_of(server)), two(url_of(server), "bob");
    auto database = one.open();
    write_item(database, 1);
    upload(database);
    {
        auto other = two.open();
        download(other);
        CHECK(count_items(other) == 1);
        write_item(other, 2);
        upload(other);
    }
    download(database);
    CHECK(count_items(database) == 2);

    SECTION("state, pause and resume") {
        auto session = session_of(database);
        tessera_session_state_e state;
        tessera_connection_state_e connection;
        REQUIRE_OK(tessera_sync_session_get_state(session, &state));
        CHECK(state == TESSERA_SESSION_ACTIVE);
        REQUIRE_OK(tessera_sync_session_get_connection_state(session, &connection));
        CHECK(connection == TESSERA_CONNECTION_CONNECTED);

        struct Connection {
            std::atomic<int> state{-1};
            std::atomic<int> freed{0};
        } last;
        Owned<tessera_subscription_t> subscription;
        REQUIRE_OK(tessera_sync_session_on_connection_change(
            session,
            [](void* userdata, tessera_connection_state_e, tessera_connection_state_e state) {
                static_cast<Connection*>(userdata)->state = state;
            },
            &last,
            [](void* userdata) {
                ++static_cast<Connection*>(userdata)->freed;
            },
            subscription.out()));
        REQUIRE_OK(tessera_sync_session_pause(session));
        REQUIRE_OK(tessera_sync_session_get_state(session, &state));
        CHECK(state == TESSERA_SESSION_PAUSED);
        CHECK(last.state == TESSERA_CONNECTION_DISCONNECTED);
        REQUIRE_OK(tessera_sync_session_resume(session));
        eventually([&] {
            return last.state == TESSERA_CONNECTION_CONNECTED;
        });
        subscription.reset();
        eventually([&] {
            return last.freed == 1;
        });
        REQUIRE_OK(tessera_sync_client_reconnect(one.client));
    }

    SECTION("progress") {
        struct Progress {
            std::atomic<int> calls{0};
            std::atomic<uint64_t> transferred{0};
            std::atomic<double> estimate{0};
            std::atomic<bool> is_plausible{true};
            std::atomic<int> freed{0};
        } progress;
        Owned<tessera_subscription_t> subscription;
        REQUIRE_OK(tessera_sync_session_on_progress(
            session_of(database), TESSERA_SYNC_UPLOAD,
            [](void* userdata, uint64_t transferred, uint64_t transferable, double estimate) {
                auto& progress = *static_cast<Progress*>(userdata);
                if (transferred > transferable)
                    progress.is_plausible = false;
                progress.transferred = transferred;
                progress.estimate = estimate;
                ++progress.calls;
            },
            &progress,
            [](void* userdata) {
                ++static_cast<Progress*>(userdata)->freed;
            },
            subscription.out()));
        for (int64_t id = 10; id < 20; ++id)
            write_item(database, id);
        upload(database);
        eventually([&] {
            return progress.transferred > 0 && progress.estimate == 1.0;
        });
        subscription.reset();
        eventually([&] {
            return progress.freed == 1;
        });
        CHECK(progress.is_plausible);
    }

    SECTION("a copy can be synchronized") {
        Device three(url_of(server), "carol");
        REQUIRE_OK(tessera_config_set_sync(three.config, three.sync_config));
        REQUIRE_OK(tessera_database_write_copy(database, three.config));
        auto copy = three.open();
        CHECK(count_items(copy) == 2);
        write_item(database, 3);
        upload(database);
        download(copy);
        CHECK(count_items(copy) == 3);
    }
}

TEST_CASE("C: open after downloading", "[sync][c]") {
    SyncServer server({});
    Device one(url_of(server)), two(url_of(server), "bob");
    auto database = one.open();
    write_item(database, 1);
    upload(database);

    struct Opened {
        std::promise<Owned<tessera_reference_t>> reference;
        std::atomic<int> freed{0};
        std::atomic<int> error{-1};
        std::atomic<bool> has_message{false};
    } opened;
    auto callback = [](void* userdata, tessera_reference_t* reference, tessera_errno_e error, const char* message) {
        auto& opened = *static_cast<Opened*>(userdata);
        opened.has_message = message && *message;
        opened.error = error;
        opened.reference.set_value(Owned<tessera_reference_t>(reference));
    };
    auto free = [](void* userdata) {
        ++static_cast<Opened*>(userdata)->freed;
    };
    Owned<tessera_open_task_t> task;

    SECTION("without a sync configuration") {
        CHECK_ERROR(tessera_database_open_synced(two.config, callback, &opened, free, task.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK(opened.freed == 1);
        Owned<tessera_database_t> local;
        REQUIRE_OK(tessera_database_open(two.config, local.out()));
        Owned<tessera_sync_session_t> session;
        CHECK_ERROR(tessera_database_get_sync_session(local, session.out()), TESSERA_ERR_ILLEGAL_OPERATION);
    }

    SECTION("with one") {
        REQUIRE_OK(tessera_config_set_sync(two.config, two.sync_config));
        REQUIRE_OK(tessera_database_open_synced(two.config, callback, &opened, free, task.out()));
        auto future = opened.reference.get_future();
        REQUIRE(future.wait_for(std::chrono::seconds(60)) == std::future_status::ready);
        auto reference = future.get();
        CHECK(opened.error == TESSERA_ERR_NONE);
        CHECK_FALSE(opened.has_message);
        REQUIRE(reference);
        Owned<tessera_object_t> object;
        CHECK_ERROR(tessera_reference_get_object(reference, database, object.out()), TESSERA_ERR_ILLEGAL_OPERATION);
        Owned<tessera_database_t> other;
        REQUIRE_OK(tessera_reference_get_database(reference, nullptr, other.out()));
        CHECK(count_items(other) == 1);
        CHECK_ERROR(tessera_reference_get_database(reference, nullptr, other.out()), TESSERA_ERR_ILLEGAL_OPERATION);
        eventually([&] {
            return opened.freed == 1;
        });
    }

    SECTION("cancelled") {
        server.stop();
        REQUIRE_OK(tessera_config_set_sync(two.config, two.sync_config));
        REQUIRE_OK(tessera_database_open_synced(two.config, callback, &opened, free, task.out()));
        REQUIRE_OK(tessera_open_task_cancel(task));
        REQUIRE_OK(tessera_open_task_cancel(task));
        task.reset();
        eventually([&] {
            return opened.freed == 1;
        });
        CHECK(opened.error != TESSERA_ERR_NONE);
        CHECK((opened.error == -1 || opened.has_message)); // It can be not called at all
    }
}

TEST_CASE("C: access tokens", "[sync][c]") {
    SyncServer::Config server_config;
    server_config.public_key_path = "test_pubkey.pem"; // So it does not accept "token"
    SyncServer server(server_config);

    struct Requests {
        std::mutex mutex;
        std::vector<Owned<tessera_token_request_t>> requests;
        std::atomic<int> count{0};
        std::function<void(tessera_token_request_t*)> answer;
    } requests;
    auto callback = [](void* userdata, tessera_token_request_t* request) {
        auto& self = *static_cast<Requests*>(userdata);
        std::lock_guard lock(self.mutex);
        self.requests.emplace_back(request);
        ++self.count;
        if (self.answer)
            self.answer(request);
    };

    SECTION("no way to get another") {
        SyncErrors errors;
        Device device(url_of(server));
        REQUIRE_OK(tessera_sync_config_set_error_callback(device.sync_config, SyncErrors::call, &errors, nullptr));
        CHECK(tessera_user_is_logged_in(device.user));
        auto database = device.open();
        eventually([&] {
            return errors.count > 0;
        });
        CHECK(errors.errors[0].error == TESSERA_ERR_AUTH_ERROR);
        CHECK(errors.always_had_session);
        CHECK_FALSE(tessera_user_is_logged_in(device.user));
        write_item(database, 1); // Still works
        REQUIRE_OK(tessera_user_log_in(device.user, "another"));
        eventually([&] {
            return errors.count > 1;
        });
    }

    SECTION("the login service refuses") {
        SyncErrors errors;
        Device device(url_of(server), "alice", callback, &requests);
        REQUIRE_OK(tessera_sync_config_set_error_callback(device.sync_config, SyncErrors::call, &errors, nullptr));
        auto database = device.open();
        eventually([&] {
            return requests.count > 0;
        });
        tessera_token_request_t* request = requests.requests[0];
        CHECK_ERROR(tessera_token_request_complete(request, nullptr, TESSERA_ERR_NONE, nullptr),
                    TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_token_request_complete(request, "x", TESSERA_ERR_AUTH_ERROR, nullptr),
                    TESSERA_ERR_INVALID_ARGUMENT);
        REQUIRE_OK(tessera_token_request_complete(request, nullptr, TESSERA_ERR_AUTH_ERROR, "blocked"));
        CHECK_ERROR(tessera_token_request_complete(request, "x", TESSERA_ERR_NONE, nullptr),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        eventually([&] {
            return !tessera_user_is_logged_in(device.user) && errors.count > 0;
        });
        CHECK(errors.errors[0].message.find("blocked") != std::string::npos);
    }

    SECTION("a request is released without an answer, and the next one is answered") {
        requests.answer = [&](tessera_token_request_t*) {
            if (requests.count == 1)
                requests.requests.clear();
        };
        Device device(url_of(server), "alice", callback, &requests);
        auto database = device.open();
        eventually([&] {
            return requests.count > 1;
        });
        CHECK(tessera_user_is_logged_in(device.user));
        REQUIRE_OK(tessera_user_log_out(device.user));
        CHECK_FALSE(tessera_user_is_logged_in(device.user));
        database.reset();
        std::lock_guard lock(requests.mutex);
        requests.requests.clear();
    }
}

TEST_CASE("C: client reset", "[sync][c]") {
    // These come first, as the callbacks use them until the device is gone
    SyncErrors errors;
    struct Reset {
        std::atomic<int> calls{0};
        std::atomic<bool> recovered{false};
        std::atomic<bool> before_is_frozen{false};
        std::atomic<size_t> before{0};
        std::atomic<size_t> after{0};
        std::atomic<int> freed{0};
    } reset;
    Device device("ws://127.0.0.1:1", "alice");
    std::string actions_path = device.file.path + ".actions";
    {
        SyncServer server({});
        device.connect(url_of(server));
        auto database = device.open();
        write_item(database, 1);
        upload(database);
        Owned<tessera_sync_session_t> session = session_of(database);
        REQUIRE_OK(tessera_sync_session_pause(session));
        write_item(database, 2); // Never uploaded
        session.reset();
        database.reset();
        REQUIRE_OK(tessera_sync_client_wait_for_sessions(device.client));
    }
    // This one never heard of that device
    SyncServer server({});
    Device other(url_of(server), "bob");
    auto other_database = other.open();
    write_item(other_database, 3);
    upload(other_database);
    device.connect(url_of(server), "alice", nullptr, nullptr, actions_path.c_str());
    REQUIRE_OK(tessera_sync_config_set_error_callback(device.sync_config, SyncErrors::call, &errors, nullptr));

    auto callback = [](void* userdata, tessera_database_t* before, tessera_database_t* after, bool recovered) {
        auto& reset = *static_cast<Reset*>(userdata);
        reset.before_is_frozen = tessera_database_is_frozen(before);
        reset.before = try_count_items(before);
        reset.after = try_count_items(after);
        reset.recovered = recovered;
        ++reset.calls;
    };
    auto free = [](void* userdata) {
        ++static_cast<Reset*>(userdata)->freed;
    };
    auto set_mode = [&](tessera_client_reset_mode_e mode) {
        return tessera_sync_config_set_client_reset(device.sync_config, mode, callback, &reset, free);
    };

    SECTION("automatic") {
        bool recover = GENERATE(true, false);
        REQUIRE_OK(set_mode(recover ? TESSERA_CLIENT_RESET_RECOVER : TESSERA_CLIENT_RESET_DISCARD));
        auto database = device.open();
        eventually([&] {
            return reset.calls == 1 || errors.count > 0;
        });
        for (auto& error : errors.errors)
            FAIL_CHECK(error.message);
        CHECK(reset.before == 2);
        CHECK(reset.before_is_frozen);
        CHECK(reset.recovered == recover);
        CHECK(reset.after == (recover ? 2 : 1));
        download(database);
        CHECK(count_items(database) == (recover ? 2 : 1));
        database.reset();
        REQUIRE_OK(tessera_sync_config_set_client_reset(device.sync_config, TESSERA_CLIENT_RESET_RECOVER, nullptr,
                                                        nullptr, nullptr));
        CHECK(reset.freed == 0); // The configuration that opened the database still has it
        device.config.reset();
        eventually([&] {
            return reset.freed == 1;
        });
    }

    SECTION("manual") {
        REQUIRE_OK(set_mode(TESSERA_CLIENT_RESET_MANUAL));
        auto database = device.open();
        eventually([&] {
            return errors.count > 0;
        });
        {
            std::lock_guard lock(errors.mutex);
            CHECK(errors.errors[0].is_client_reset);
            CHECK(errors.errors[0].is_fatal);
            CHECK_FALSE(errors.errors[0].recovery_path.empty());
            CHECK_FALSE(errors.errors[0].message.empty());
        }
        CHECK(reset.calls == 0);
        size_t remaining = 0;
        REQUIRE_OK(tessera_user_run_file_actions(device.user, &remaining));
        CHECK(remaining == 1);
        database.reset();
        REQUIRE_OK(tessera_sync_client_wait_for_sessions(device.client));
        REQUIRE_OK(tessera_user_run_file_actions(device.user, &remaining));
        CHECK(remaining == 0);
        CHECK(tessera::util::File::exists(errors.errors[0].recovery_path));
        CHECK_FALSE(tessera::util::File::exists(device.file.path));
        tessera::util::File::try_remove(errors.errors[0].recovery_path);
    }

    tessera::util::File::try_remove(actions_path);
}

TEST_CASE("C: sync mistakes", "[sync][c]") {
    Owned<tessera_sync_client_t> client;
    for (const char* url : {"", "example.com", "http://example.com", "https://example.com", "ws://", "wss:"})
        CHECK_ERROR(tessera_sync_client_new(url, client.out()), TESSERA_ERR_BAD_SERVER_URL);
    CHECK_ERROR(tessera_sync_client_new(nullptr, client.out()), TESSERA_ERR_INVALID_ARGUMENT);
    REQUIRE_OK(tessera_sync_client_new("ws://127.0.0.1:1", client.out()));

    Owned<tessera_user_t> user;
    CHECK_ERROR(tessera_user_new(nullptr, "a", "b", nullptr, nullptr, nullptr, nullptr, user.out()),
                TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_ERROR(tessera_user_new(client, nullptr, "b", nullptr, nullptr, nullptr, nullptr, user.out()),
                TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_FALSE(tessera_user_is_logged_in(nullptr));
    REQUIRE_OK(tessera_user_new(client, "a", "b", nullptr, nullptr, nullptr, nullptr, user.out()));
    CHECK_ERROR(tessera_user_set_access_token(user, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
    REQUIRE_OK(tessera_user_set_access_token(user, "c"));

    Owned<tessera_sync_config_t> config;
    CHECK_ERROR(tessera_sync_config_new(nullptr, "/x", config.out()), TESSERA_ERR_INVALID_ARGUMENT);
    REQUIRE_OK(tessera_sync_config_new(user, "/x", config.out()));
    CHECK_ERROR(tessera_sync_config_set_stop_policy(config, tessera_stop_policy_e(7)), TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_ERROR(
        tessera_sync_config_set_client_reset(config, tessera_client_reset_mode_e(7), nullptr, nullptr, nullptr),
        TESSERA_ERR_INVALID_ARGUMENT);
    REQUIRE_OK(tessera_sync_config_set_stop_policy(config, TESSERA_STOP_IMMEDIATELY));
    REQUIRE_OK(tessera_sync_config_set_http_header(config, "X-Test", "1"));
    REQUIRE_OK(tessera_sync_config_set_trusted_certificates(config, "/nowhere.pem"));
    CHECK_ERROR(tessera_sync_config_set_http_header(config, nullptr, "1"), TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_ERROR(tessera_sync_session_pause(nullptr), TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_ERROR(tessera_open_task_cancel(nullptr), TESSERA_ERR_INVALID_ARGUMENT);
    CHECK_ERROR(tessera_token_request_complete(nullptr, "x", TESSERA_ERR_NONE, nullptr),
                TESSERA_ERR_INVALID_ARGUMENT);
}
