#ifndef TESSERA_OS_SYNC_TOKEN_USER_HPP
#define TESSERA_OS_SYNC_TOKEN_USER_HPP

#include <tessera/object-store/sync/sync_user.hpp>
#include <tessera/status_with.hpp>
#include <tessera/util/checked_mutex.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tessera {

/// A user of a Tessera sync server, identified by an access token.
///
/// Upstream's object store got its users from Atlas App Services (`app::User`),
/// which logged in, refreshed tokens and found the server for you. Tessera has
/// no such service: the application obtains a token however it likes -- from
/// its own login endpoint, or from `tessera-token` -- and hands it to a
/// TokenUser. The sync server verifies the token at the WebSocket handshake.
///
///     auto manager = SyncManager::create(SyncClientConfig{});
///     manager->set_server_url("wss://sync.example.com/tessera-sync");
///     auto user = TokenUser::create(manager, "alice", token);
///     config.sync_config = std::make_shared<SyncConfig>(user, "/teams/42");
///
/// When the server refuses the token (it has expired, or was never valid),
/// sync calls the refresher, if one was given, for a new token. A user with no
/// refresher, or whose refresher reports ErrorCodes::AuthError, is logged out,
/// its sessions stop, and each session's error handler gets an AuthError.
/// Any other error from the refresher is treated as transient: sync keeps the
/// current token and retries with its usual backoff.
///
/// A web page is not told why a connection failed, so there a refused token
/// looks like a lost connection. The refresher is called in both cases, and a
/// user with no refresher stays logged in while sync keeps trying.
///
/// The application can also replace the token at any time with
/// set_access_token(), for example when its own session is renewed.
///
/// All member functions are thread-safe.
class TokenUser final : public SyncUser, public std::enable_shared_from_this<TokenUser> {
public:
    /// Called on a sync thread when a new access token is needed. It must call
    /// `done` exactly once, from any thread, with the new token or an error.
    /// It must not block waiting for sync.
    using Refresher = std::function<void(util::UniqueFunction<void(StatusWith<std::string>)> done)>;

    /// `file_actions_path` names a file in which to keep pending file actions,
    /// so that they survive the end of the process; see pending_file_actions().
    /// It is created when there is an action to keep. Each user needs a file of
    /// its own. If it is empty, pending actions are forgotten with the user.
    static std::shared_ptr<TokenUser> create(std::shared_ptr<SyncManager> sync_manager, std::string user_id,
                                             std::string access_token, Refresher refresher = {},
                                             std::string file_actions_path = {});

    /// Replace the access token. Sessions for this user reconnect with it. If
    /// the user was logged out, this does not log it back in; use log_in().
    void set_access_token(std::string access_token) REQUIRES(!m_mutex);

    /// Stop every session for this user. They resume after log_in().
    void log_out() REQUIRES(!m_mutex);

    /// Log back in, with a new access token, and resume this user's sessions.
    void log_in(std::string access_token) REQUIRES(!m_mutex);

    /// A file a client reset said must be deleted, or backed up and then
    /// deleted, before it is opened again. Sync records these through
    /// create_file_action() while the file is still open, so it cannot act on
    /// them itself.
    ///
    /// With a `file_actions_path`, actions recorded by an earlier run of the
    /// application are here from the start. That is the best time to carry them
    /// out, because nothing has opened the files yet:
    ///
    ///     for (auto& action : user->pending_file_actions())
    ///         user->run_file_action(action.original_path);
    struct FileAction {
        SyncFileAction action;
        std::string original_path;
        /// Where the file will be copied to. Empty for DeleteDatabase.
        std::string recovery_path;
    };
    std::vector<FileAction> pending_file_actions() const REQUIRES(!m_mutex);

    /// Carry out the pending action for `original_path`, once every database open
    /// on it has been closed. Returns false, and leaves the action pending, if
    /// there is no action for that path, the file is still open, or the change
    /// could not be recorded in `file_actions_path`.
    bool run_file_action(std::string_view original_path) REQUIRES(!m_mutex);

    /// When the current token expires, if the token says. Both token formats
    /// the Tessera server accepts are understood: a JWT (`exp`), and the
    /// `base64(JSON):base64(signature)` form that `tessera-token` mints
    /// (`expires`). Empty if the token carries no expiry or cannot be read.
    std::optional<std::chrono::system_clock::time_point> access_token_expiry() const REQUIRES(!m_mutex);

    /// How long before expiry a token counts as needing a refresh. Sync checks
    /// this before it connects, so that it does not open a connection the
    /// server is about to refuse.
    static constexpr std::chrono::seconds refresh_margin{30};

    // SyncUser
    std::string user_id() const noexcept override;
    std::string access_token() const override REQUIRES(!m_mutex);
    State state() const override REQUIRES(!m_mutex);
    bool access_token_refresh_required() const override REQUIRES(!m_mutex);
    bool can_refresh_access_token() const override;
    SyncManager* sync_manager() override;
    void request_log_out() override REQUIRES(!m_mutex);
    void request_access_token(CompletionHandler&&) override REQUIRES(!m_mutex);
    std::string create_file_action(SyncFileAction action, std::string_view original_path,
                                   std::optional<std::string> requested_recovery_dir) override REQUIRES(!m_mutex);

private:
    struct Private {};

public:
    TokenUser(Private, std::shared_ptr<SyncManager> sync_manager, std::string user_id, std::string access_token,
              Refresher refresher, std::string file_actions_path);

private:
    void load_file_actions() REQUIRES(m_mutex);
    bool save_file_actions(const std::vector<FileAction>&) const noexcept;
    void change_state(State new_state, std::string new_token) REQUIRES(!m_mutex);

    const std::shared_ptr<SyncManager> m_sync_manager;
    const std::string m_user_id;
    const Refresher m_refresher;
    const std::string m_file_actions_path;

    mutable util::CheckedMutex m_mutex;
    std::string m_access_token GUARDED_BY(m_mutex);
    State m_state GUARDED_BY(m_mutex) = State::LoggedIn;
    std::vector<FileAction> m_file_actions GUARDED_BY(m_mutex);
};

} // namespace tessera

#endif // TESSERA_OS_SYNC_TOKEN_USER_HPP
