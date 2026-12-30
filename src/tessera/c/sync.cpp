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

#include <tessera/c/internal.hpp>

#include <tessera/object-store/sync/async_open_task.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>
#include <tessera/sync/config.hpp>
#include <tessera/util/uri.hpp>

using namespace tessera;
using namespace tessera::c;

struct tessera_sync_client : HandleBase {
    std::shared_ptr<SyncManager> manager;
};

struct tessera_user : HandleBase {
    std::shared_ptr<tessera::TokenUser> user;
};

struct tessera_sync_config : HandleBase {
    std::shared_ptr<SyncConfig> config;
};

struct tessera_sync_session : HandleBase {
    explicit tessera_sync_session(std::shared_ptr<SyncSession> session)
        : session(std::move(session))
    {
    }
    const std::shared_ptr<SyncSession> session;
};

struct tessera_open_task : HandleBase {
    std::shared_ptr<AsyncOpenTask> task;
};

struct tessera_token_request : HandleBase {
    using Done = util::UniqueFunction<void(StatusWith<std::string>)>;

    explicit tessera_token_request(Done done)
        : m_done(std::move(done))
    {
    }

    /// Sync waits for an answer, so it must get one.
    ~tessera_token_request() override
    {
        try {
            complete(Status(ErrorCodes::OperationAborted, "The token request was released without an answer"));
        }
        catch (...) {
        }
    }

    /// False if it was completed already.
    bool complete(StatusWith<std::string> result)
    {
        Done done;
        {
            std::lock_guard lock(m_mutex);
            done = std::exchange(m_done, nullptr);
        }
        if (!done)
            return false;
        done(std::move(result));
        return true;
    }

private:
    std::mutex m_mutex;
    Done m_done;
};

namespace {

static_assert(int(SyncSessionStopPolicy::Immediately) == TESSERA_STOP_IMMEDIATELY);
static_assert(int(SyncSessionStopPolicy::LiveIndefinitely) == TESSERA_STOP_NEVER);
static_assert(int(SyncSessionStopPolicy::AfterChangesUploaded) == TESSERA_STOP_AFTER_UPLOAD);
static_assert(int(ClientResyncMode::Manual) == TESSERA_CLIENT_RESET_MANUAL);
static_assert(int(ClientResyncMode::DiscardLocal) == TESSERA_CLIENT_RESET_DISCARD);
static_assert(int(ClientResyncMode::Recover) == TESSERA_CLIENT_RESET_RECOVER);
static_assert(int(ClientResyncMode::RecoverOrDiscard) == TESSERA_CLIENT_RESET_RECOVER_OR_DISCARD);
static_assert(int(SyncSession::State::Active) == TESSERA_SESSION_ACTIVE);
static_assert(int(SyncSession::State::Dying) == TESSERA_SESSION_DYING);
static_assert(int(SyncSession::State::Inactive) == TESSERA_SESSION_INACTIVE);
static_assert(int(SyncSession::State::WaitingForAccessToken) == TESSERA_SESSION_WAITING_FOR_TOKEN);
static_assert(int(SyncSession::State::Paused) == TESSERA_SESSION_PAUSED);
static_assert(int(SyncSession::ConnectionState::Disconnected) == TESSERA_CONNECTION_DISCONNECTED);
static_assert(int(SyncSession::ConnectionState::Connecting) == TESSERA_CONNECTION_CONNECTING);
static_assert(int(SyncSession::ConnectionState::Connected) == TESSERA_CONNECTION_CONNECTED);

/// The client reads the URL only when the first database is opened, or even later on a thread of its own.
void check_server_url(const std::string& url)
{
    util::Uri uri(url);
    if ((uri.get_scheme() != "ws:" && uri.get_scheme() != "wss:") || uri.get_auth().size() <= 2)
        throw InvalidArgument(
            ErrorCodes::BadServerUrl,
            util::format("The URL of a server begins with ws:// or wss://, and '%1' does not", url));
}

void call_done(tessera_done_func_t callback, const Userdata& userdata, const Status& status)
{
    callback(userdata.get(), tessera_errno_e(status.code()), status.is_ok() ? "" : status.reason().c_str());
}

void report_error(tessera_sync_error_func_t callback, const Userdata& userdata, std::shared_ptr<SyncSession> session,
                  const SyncError& error)
{
    std::vector<tessera_lost_change_t> lost_changes;
    lost_changes.reserve(error.unrecovered_changes_info.size());
    for (auto& change : error.unrecovered_changes_info) {
        lost_changes.push_back(
            {change.object_name.c_str(), to_c(change.primary_key), change.property.c_str(), change.reason.c_str()});
    }
    auto recovery_path = error.user_info.find(SyncError::c_recovery_file_path_key);

    tessera_sync_error_t info{};
    info.error = tessera_errno_e(error.status.code());
    info.message = error.status.is_ok() ? "" : error.status.reason().c_str();
    info.is_fatal = error.is_fatal;
    info.is_client_reset = error.is_client_reset_requested();
    info.recovery_path = recovery_path == error.user_info.end() ? nullptr : recovery_path->second.c_str();
    info.lost_changes = lost_changes.data();
    info.lost_change_count = lost_changes.size();

    tessera_sync_session handle(std::move(session));
    callback(userdata.get(), &handle, &info);
}

SyncSession& deref_session(const tessera_sync_session_t* session)
{
    return *TESSERA_C_DEREF(session).session;
}

} // namespace

// ---- Client and user

TESSERA_C_API tessera_errno_e tessera_sync_client_new(const char* server_url, tessera_sync_client_t** out_client)
{
    return guard([&] {
        std::string url = TESSERA_C_STRING(server_url);
        auto& out = TESSERA_C_DEREF(out_client);
        check_server_url(url);
        auto handle = std::make_unique<tessera_sync_client>();
        handle->manager = SyncManager::create(SyncClientConfig());
        handle->manager->set_server_url(std::move(url));
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_client_set_user_agent(tessera_sync_client_t* client,
                                                                 const char* user_agent)
{
    return guard([&] {
        TESSERA_C_DEREF(client).manager->set_user_agent(TESSERA_C_STRING(user_agent));
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_client_reconnect(tessera_sync_client_t* client)
{
    return guard([&] {
        TESSERA_C_DEREF(client).manager->reconnect();
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_client_wait_for_sessions(tessera_sync_client_t* client)
{
    return guard([&] {
        TESSERA_C_DEREF(client).manager->wait_for_sessions_to_terminate();
    });
}

TESSERA_C_API tessera_errno_e tessera_user_new(tessera_sync_client_t* client, const char* user_id,
                                               const char* access_token, tessera_token_func_t token_callback,
                                               void* userdata, tessera_free_userdata_func_t free_userdata,
                                               const char* file_actions_path, tessera_user_t** out_user)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& manager = TESSERA_C_DEREF(client).manager;
        TESSERA_C_STRING(user_id);
        TESSERA_C_STRING(access_token);
        auto& out = TESSERA_C_DEREF(out_user);
        tessera::TokenUser::Refresher refresher;
        if (token_callback) {
            refresher = [token_callback, data](tessera_token_request::Done done) {
                token_callback(data.get(), new tessera_token_request(std::move(done)));
            };
        }
        auto handle = std::make_unique<tessera_user>();
        handle->user = tessera::TokenUser::create(manager, user_id, access_token, std::move(refresher),
                                                  file_actions_path ? file_actions_path : "");
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_token_request_complete(tessera_token_request_t* request,
                                                             const char* access_token, tessera_errno_e error,
                                                             const char* message)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(request);
        if (bool(access_token) == (error != TESSERA_ERR_NONE))
            throw InvalidArgument("Give either an access token or an error");
        auto result = access_token ? StatusWith<std::string>(std::string(access_token))
                                   : StatusWith<std::string>(Status(ErrorCodes::Error(error),
                                                                    message ? message : tessera_error_name(error)));
        if (!target.complete(std::move(result)))
            throw IllegalOperation("The token request was completed already");
    });
}

TESSERA_C_API tessera_errno_e tessera_user_set_access_token(tessera_user_t* user, const char* access_token)
{
    return guard([&] {
        TESSERA_C_DEREF(user).user->set_access_token(TESSERA_C_STRING(access_token));
    });
}

TESSERA_C_API tessera_errno_e tessera_user_log_out(tessera_user_t* user)
{
    return guard([&] {
        TESSERA_C_DEREF(user).user->log_out();
    });
}

TESSERA_C_API tessera_errno_e tessera_user_log_in(tessera_user_t* user, const char* access_token)
{
    return guard([&] {
        TESSERA_C_DEREF(user).user->log_in(TESSERA_C_STRING(access_token));
    });
}

TESSERA_C_API bool tessera_user_is_logged_in(const tessera_user_t* user)
{
    return user && user->user->state() == SyncUser::State::LoggedIn;
}

TESSERA_C_API tessera_errno_e tessera_user_run_file_actions(tessera_user_t* user, size_t* out_remaining)
{
    return guard([&] {
        auto& target = *TESSERA_C_DEREF(user).user;
        size_t remaining = 0;
        for (auto& action : target.pending_file_actions()) {
            if (!target.run_file_action(action.original_path))
                ++remaining;
        }
        if (out_remaining)
            *out_remaining = remaining;
    });
}

// ---- Configuration

TESSERA_C_API tessera_errno_e tessera_sync_config_new(const tessera_user_t* user, const char* server_path,
                                                      tessera_sync_config_t** out_config)
{
    return guard([&] {
        auto& owner = TESSERA_C_DEREF(user).user;
        std::string path = TESSERA_C_STRING(server_path);
        auto& out = TESSERA_C_DEREF(out_config);
        auto handle = std::make_unique<tessera_sync_config>();
        handle->config = std::make_shared<SyncConfig>(owner, std::move(path));
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_config_set_error_callback(tessera_sync_config_t* config,
                                                                     tessera_sync_error_func_t callback,
                                                                     void* userdata,
                                                                     tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& target = TESSERA_C_DEREF(config).config->error_handler;
        if (!callback) {
            target = nullptr;
            return;
        }
        target = [callback, data](std::shared_ptr<SyncSession> session, const SyncError& error) {
            report_error(callback, data, std::move(session), error);
        };
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_config_set_client_reset(tessera_sync_config_t* config,
                                                                   tessera_client_reset_mode_e mode,
                                                                   tessera_after_client_reset_func_t callback,
                                                                   void* userdata,
                                                                   tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& target = *TESSERA_C_DEREF(config).config;
        if (mode < TESSERA_CLIENT_RESET_MANUAL || mode > TESSERA_CLIENT_RESET_RECOVER_OR_DISCARD)
            throw InvalidArgument(util::format("Unknown client reset mode: %1", int(mode)));
        target.client_resync_mode = ClientResyncMode(mode);
        if (!callback) {
            target.notify_after_client_reset = nullptr;
            return;
        }
        target.notify_after_client_reset = [callback, data](SharedDatabase before, ThreadSafeReference after,
                                                            bool recovered) {
            tessera_database before_handle(std::move(before));
            tessera_database after_handle(
                Database::get_shared_database(std::move(after), std::make_shared<Scheduler>()));
            callback(data.get(), &before_handle, &after_handle, recovered);
        };
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_config_set_stop_policy(tessera_sync_config_t* config,
                                                                  tessera_stop_policy_e policy)
{
    return guard([&] {
        auto& target = *TESSERA_C_DEREF(config).config;
        if (policy < TESSERA_STOP_IMMEDIATELY || policy > TESSERA_STOP_AFTER_UPLOAD)
            throw InvalidArgument(util::format("Unknown stop policy: %1", int(policy)));
        target.stop_policy = SyncSessionStopPolicy(policy);
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_config_set_trusted_certificates(tessera_sync_config_t* config,
                                                                           const char* path)
{
    return guard([&] {
        TESSERA_C_DEREF(config).config->ssl_trust_certificate_path = TESSERA_C_STRING(path);
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_config_set_http_header(tessera_sync_config_t* config, const char* name,
                                                                  const char* value)
{
    return guard([&] {
        TESSERA_C_DEREF(config).config->custom_http_headers[TESSERA_C_STRING(name)] = TESSERA_C_STRING(value);
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_sync(tessera_config_t* config,
                                                      const tessera_sync_config_t* sync_config)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(config).config;
        if (!sync_config) {
            target.sync_config = nullptr;
            return;
        }
        target.sync_config = std::make_shared<SyncConfig>(*sync_config->config);
        target.schema_mode = SchemaMode::AdditiveExplicit;
    });
}

// ---- Open after a download

TESSERA_C_API tessera_errno_e tessera_database_open_synced(const tessera_config_t* config,
                                                           tessera_opened_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata,
                                                           tessera_open_task_t** out_task)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto copy = TESSERA_C_DEREF(config).config;
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_task);
        if (!copy.sync_config)
            throw IllegalOperation("The configuration has no sync configuration: use tessera_config_set_sync()");
        auto path = copy.path;
        auto handle = std::make_unique<tessera_open_task>();
        auto task = Database::get_synchronized_database(std::move(copy));
        handle->task = task;
        out = handle.get(); // The callback may come before start() returns, and want the task
        task->start([callback, data = std::move(data), path = std::move(path)](ThreadSafeReference reference,
                                                                               std::exception_ptr error) {
            std::unique_ptr<tessera_reference> opened;
            auto code = guard([&] {
                if (error)
                    std::rethrow_exception(error);
                opened = std::make_unique<tessera_reference>(std::move(reference), path);
            });
            std::string message = code == TESSERA_ERR_NONE ? "" : tessera_last_error_message();
            callback(data.get(), opened.release(), code, message.c_str());
        });
        static_cast<void>(handle.release()); // Which may be gone already, if the callback released it
    });
}

TESSERA_C_API tessera_errno_e tessera_open_task_cancel(tessera_open_task_t* task)
{
    return guard([&] {
        TESSERA_C_DEREF(task).task->cancel();
    });
}

// ---- Session

TESSERA_C_API tessera_errno_e tessera_database_get_sync_session(const tessera_database_t* database,
                                                                tessera_sync_session_t** out_session)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_session);
        check_database(source);
        auto session = source.sync_session();
        if (!session)
            throw IllegalOperation("The database is not synchronized");
        out = new tessera_sync_session(std::move(session));
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_get_state(const tessera_sync_session_t* session,
                                                             tessera_session_state_e* out_state)
{
    return guard([&] {
        auto& source = deref_session(session);
        auto& out = TESSERA_C_DEREF(out_state);
        out = tessera_session_state_e(source.state());
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_get_connection_state(const tessera_sync_session_t* session,
                                                                        tessera_connection_state_e* out_state)
{
    return guard([&] {
        auto& source = deref_session(session);
        auto& out = TESSERA_C_DEREF(out_state);
        out = tessera_connection_state_e(source.connection_state());
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_pause(tessera_sync_session_t* session)
{
    return guard([&] {
        deref_session(session).pause();
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_resume(tessera_sync_session_t* session)
{
    return guard([&] {
        deref_session(session).resume();
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_on_uploaded(tessera_sync_session_t* session,
                                                               tessera_done_func_t callback, void* userdata,
                                                               tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = deref_session(session);
        TESSERA_C_DEREF(callback);
        source.wait_for_upload_completion([callback, data = std::move(data)](const Status& status) {
            call_done(callback, data, status);
        });
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_on_downloaded(tessera_sync_session_t* session,
                                                                 tessera_done_func_t callback, void* userdata,
                                                                 tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = deref_session(session);
        TESSERA_C_DEREF(callback);
        source.wait_for_download_completion([callback, data = std::move(data)](const Status& status) {
            call_done(callback, data, status);
        });
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_on_progress(tessera_sync_session_t* session,
                                                               tessera_sync_direction_e direction,
                                                               tessera_progress_func_t callback, void* userdata,
                                                               tessera_free_userdata_func_t free_userdata,
                                                               tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = deref_session(session);
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        if (direction != TESSERA_SYNC_UPLOAD && direction != TESSERA_SYNC_DOWNLOAD)
            throw InvalidArgument(util::format("Unknown direction: %1", int(direction)));
        auto token = source.register_progress_notifier(
            [callback, data = std::move(data)](uint64_t transferred, uint64_t transferable, double estimate) {
                auto keep_alive = data; // The callback can release the subscription, and this with it
                callback(keep_alive.get(), transferred, transferable, estimate);
            },
            direction == TESSERA_SYNC_UPLOAD ? SyncSession::ProgressDirection::upload
                                             : SyncSession::ProgressDirection::download,
            true);
        out = new tessera_subscription([weak = std::weak_ptr(session->session), token] {
            if (auto session = weak.lock())
                session->unregister_progress_notifier(token);
        });
    });
}

TESSERA_C_API tessera_errno_e tessera_sync_session_on_connection_change(tessera_sync_session_t* session,
                                                                        tessera_connection_func_t callback,
                                                                        void* userdata,
                                                                        tessera_free_userdata_func_t free_userdata,
                                                                        tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = deref_session(session);
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        auto token = source.register_connection_change_callback([callback, data = std::move(data)](
                                                                    SyncSession::ConnectionState old_state,
                                                                    SyncSession::ConnectionState new_state) {
            auto keep_alive = data; // The callback can release the subscription, and this with it
            callback(keep_alive.get(), tessera_connection_state_e(old_state), tessera_connection_state_e(new_state));
        });
        out = new tessera_subscription([weak = std::weak_ptr(session->session), token] {
            if (auto session = weak.lock())
                session->unregister_connection_change_callback(token);
        });
    });
}
