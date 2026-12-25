#include <tessera/object-store/sync/token_user.hpp>

#include <tessera/db.hpp>
#include <tessera/object-store/sync/generic_network_transport.hpp>
#include <tessera/object-store/sync/impl/sync_file.hpp>
#include <tessera/object-store/sync/jwt.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/sync/network/http.hpp>
#include <tessera/util/base64.hpp>
#include <tessera/util/file.hpp>

#include <external/json/json.hpp>

#include <algorithm>

namespace tessera {

namespace {

// The expiry the token claims, in seconds since the epoch, or 0 if it claims
// none. Mirrors the two formats AccessToken::parse accepts on the server.
int64_t read_token_expiry(std::string_view token) noexcept
{
    if (token.empty())
        return 0;
    try {
        if (token.find(':') == std::string_view::npos && RealmJWT::validate(token))
            return RealmJWT(token).expires_at;

        std::string_view payload = token.substr(0, token.find(':'));
        std::vector<char> buffer(util::base64_decoded_size(payload.size()));
        auto size = util::base64_decode(payload, buffer);
        if (!size)
            return 0;
        auto json = nlohmann::json::parse(std::string_view(buffer.data(), *size));
        if (!json.is_object())
            return 0;
        for (const char* key : {"expires", "exp"}) {
            auto it = json.find(key);
            if (it != json.end() && it->is_number())
                return it->get<int64_t>();
        }
    }
    catch (...) {
        // An unreadable token is the server's to reject, not ours.
    }
    return 0;
}

template <class Actions>
auto find_action(Actions& actions, std::string_view original_path)
{
    return std::find_if(actions.begin(), actions.end(), [&](const TokenUser::FileAction& a) {
        return a.original_path == original_path;
    });
}

// Paths below the directory of the file they are kept in are stored relative to
// it. An application's directory can move between one run and the next: on iOS
// it does whenever the application is updated.
nlohmann::json path_to_json(const std::string& path, const std::string& dir)
{
    if (!dir.empty() && path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 &&
        (path[dir.size()] == '/' || path[dir.size()] == '\\'))
        return {{"below", path.substr(dir.size())}};
    return {{"at", path}};
}

std::string path_from_json(const nlohmann::json& json, const std::string& dir)
{
    if (auto it = json.find("below"); it != json.end())
        return dir + it->get<std::string>();
    return json.at("at").get<std::string>();
}

} // namespace

std::shared_ptr<TokenUser> TokenUser::create(std::shared_ptr<SyncManager> sync_manager, std::string user_id,
                                             std::string access_token, Refresher refresher,
                                             std::string file_actions_path)
{
    TESSERA_ASSERT_RELEASE(sync_manager);
    return std::make_shared<TokenUser>(Private{}, std::move(sync_manager), std::move(user_id),
                                       std::move(access_token), std::move(refresher), std::move(file_actions_path));
}

TokenUser::TokenUser(Private, std::shared_ptr<SyncManager> sync_manager, std::string user_id,
                     std::string access_token, Refresher refresher, std::string file_actions_path)
    : m_sync_manager(std::move(sync_manager))
    , m_user_id(std::move(user_id))
    , m_refresher(std::move(refresher))
    , m_file_actions_path(std::move(file_actions_path))
    , m_access_token(std::move(access_token))
{
    util::CheckedLockGuard lock(m_mutex);
    load_file_actions();
}

void TokenUser::change_state(State new_state, std::string new_token)
{
    State old_state;
    {
        util::CheckedLockGuard lock(m_mutex);
        old_state = m_state;
        m_state = new_state;
        if (!new_token.empty())
            m_access_token = new_token;
    }
    // A session only takes a new token while its user is logged in, so a
    // logged-out user's token is stored and nothing else.
    if (new_state != State::LoggedIn)
        new_token.clear();
    m_sync_manager->update_sessions_for(*this, old_state, new_state, new_token);
}

void TokenUser::set_access_token(std::string access_token)
{
    State state;
    {
        util::CheckedLockGuard lock(m_mutex);
        state = m_state;
    }
    change_state(state, std::move(access_token));
}

void TokenUser::log_out()
{
    change_state(State::LoggedOut, {});
}

void TokenUser::log_in(std::string access_token)
{
    change_state(State::LoggedIn, std::move(access_token));
}

std::vector<TokenUser::FileAction> TokenUser::pending_file_actions() const
{
    util::CheckedLockGuard lock(m_mutex);
    return m_file_actions;
}

std::optional<std::chrono::system_clock::time_point> TokenUser::access_token_expiry() const
{
    int64_t expires = read_token_expiry(access_token());
    if (expires <= 0)
        return std::nullopt;
    return std::chrono::system_clock::time_point{std::chrono::seconds{expires}};
}

std::string TokenUser::user_id() const noexcept
{
    return m_user_id;
}

std::string TokenUser::access_token() const
{
    util::CheckedLockGuard lock(m_mutex);
    return m_access_token;
}

SyncUser::State TokenUser::state() const
{
    util::CheckedLockGuard lock(m_mutex);
    return m_state;
}

bool TokenUser::access_token_refresh_required() const
{
    // Only worth asking for when something can answer.
    if (!m_refresher)
        return false;
    auto expiry = access_token_expiry();
    return expiry && *expiry - refresh_margin <= std::chrono::system_clock::now();
}

SyncManager* TokenUser::sync_manager()
{
    return m_sync_manager.get();
}

void TokenUser::request_log_out()
{
    log_out();
}

void TokenUser::request_refresh_location(CompletionHandler&& completion)
{
    // There is no location service to ask: the route is what the application
    // gave SyncManager::set_sync_route. Completing without an error restarts
    // the session against it.
    completion(std::nullopt);
}

void TokenUser::request_access_token(CompletionHandler&& completion)
{
    // SyncSession speaks upstream's App Services errors. An HTTPError carrying
    // 401 is what it treats as "this user cannot be authenticated": it logs the
    // user out and reports an AuthError to each session's error handler. A
    // CustomError, which is neither a client error nor a 401, is what it
    // treats as transient.
    auto unauthorized = [](std::string message) {
        return app::AppError(ErrorCodes::HTTPError, std::move(message), "",
                             static_cast<int>(sync::HTTPStatus::Unauthorized));
    };
    if (!m_refresher) {
        completion(unauthorized("The server refused the access token, and this user has no way to refresh it"));
        return;
    }
    m_refresher([self = shared_from_this(), completion = std::move(completion),
                 unauthorized](StatusWith<std::string> result) mutable {
        if (!result.is_ok()) {
            if (result.get_status() == ErrorCodes::AuthError) {
                completion(unauthorized(result.get_status().reason()));
            }
            else {
                completion(app::AppError(ErrorCodes::CustomError, result.get_status().reason()));
            }
            return;
        }
        // The session pulls the token from the user when the completion runs,
        // so store it without pushing it to the sessions a second time.
        {
            util::CheckedLockGuard lock(self->m_mutex);
            self->m_access_token = std::move(result.get_value());
        }
        completion(std::nullopt);
    });
}

void TokenUser::track_realm(std::string_view)
{
    // Upstream's app::User recorded these so that removing a user could delete
    // its files. A TokenUser is not removed, and the application chose the
    // paths itself, so there is nothing to record.
}

std::string TokenUser::create_file_action(SyncFileAction action, std::string_view original_path,
                                          std::optional<std::string> requested_recovery_dir)
{
    std::string recovery_path;
    if (action == SyncFileAction::BackUpThenDeleteRealm) {
        std::string dir = requested_recovery_dir.value_or(
            util::File::resolve("recovered-realms", util::File::parent_dir(std::string(original_path))));
        util::try_make_dir(dir);
        recovery_path = util::reserve_unique_file_name(dir, util::create_timestamped_template("recovered_realm"));
    }

    util::CheckedLockGuard lock(m_mutex);
    auto it = find_action(m_file_actions, original_path);
    if (it != m_file_actions.end()) {
        // A second reset before the first was acted on. Keep the stronger
        // action: a backup is never downgraded to a plain delete.
        if (it->action == SyncFileAction::BackUpThenDeleteRealm)
            return it->recovery_path;
        m_file_actions.erase(it);
    }
    m_file_actions.push_back({action, std::string(original_path), recovery_path});
    save_file_actions(m_file_actions); // Logs if it fails. The action is still pending in this process.
    return recovery_path;
}

bool TokenUser::run_file_action(std::string_view original_path)
{
    FileAction action;
    {
        util::CheckedLockGuard lock(m_mutex);
        auto it = find_action(m_file_actions, original_path);
        if (it == m_file_actions.end())
            return false;
        action = *it;
    }

    // Record that the action is done before the file is deleted, not after. If
    // the process ends in between, the file is still there and the next client
    // reset asks again. In the other order the action would outlive the file,
    // and be carried out on whatever the application had created there since,
    // copying it over the backup.
    auto forget = [&] {
        util::CheckedLockGuard lock(m_mutex);
        auto remaining = m_file_actions;
        auto it = find_action(remaining, original_path);
        if (it != remaining.end())
            remaining.erase(it);
        if (!save_file_actions(remaining))
            return false;
        m_file_actions = std::move(remaining);
        return true;
    };

    bool done = false;
    DB::call_with_lock(action.original_path, [&](const std::string& path) {
        if (action.action == SyncFileAction::BackUpThenDeleteRealm && util::File::exists(path)) {
            if (!util::File::copy(path, action.recovery_path))
                return;
        }
        if (!forget())
            return;
        try {
            DB::delete_files(path);
        }
        catch (...) {
            util::CheckedLockGuard lock(m_mutex);
            m_file_actions.push_back(action);
            save_file_actions(m_file_actions);
            throw;
        }
        done = true;
    });
    return done;
}

void TokenUser::load_file_actions()
{
    if (m_file_actions_path.empty() || !util::File::exists(m_file_actions_path))
        return;
    try {
        util::File file(m_file_actions_path);
        std::string text(size_t(file.get_size()), '\0');
        text.resize(file.read(0, text.data(), text.size()));

        const std::string dir = util::File::parent_dir(m_file_actions_path);
        std::vector<FileAction> actions;
        const auto json = nlohmann::json::parse(text);
        for (auto& entry : json.at("actions")) {
            FileAction action;
            action.original_path = path_from_json(entry.at("original_path"), dir);
            if (entry.at("action") == "delete") {
                action.action = SyncFileAction::DeleteRealm;
            }
            else if (entry.at("action") == "back_up_then_delete") {
                action.action = SyncFileAction::BackUpThenDeleteRealm;
                action.recovery_path = path_from_json(entry.at("recovery_path"), dir);
            }
            else {
                throw std::runtime_error("unknown action");
            }
            actions.push_back(std::move(action));
        }
        m_file_actions = std::move(actions);
    }
    catch (const std::exception& e) {
        // Not worth refusing to create the user over. The server asks for a
        // client reset again if the file still needs one.
        m_sync_manager->get_logger()->error("Ignoring the pending file actions in '%1': %2", m_file_actions_path,
                                            e.what());
    }
}

bool TokenUser::save_file_actions(const std::vector<FileAction>& actions) const noexcept
{
    if (m_file_actions_path.empty())
        return true;
    try {
        const std::string dir = util::File::parent_dir(m_file_actions_path);
        auto entries = nlohmann::json::array();
        for (const FileAction& action : actions) {
            nlohmann::json entry;
            entry["original_path"] = path_to_json(action.original_path, dir);
            if (action.action == SyncFileAction::BackUpThenDeleteRealm) {
                entry["action"] = "back_up_then_delete";
                entry["recovery_path"] = path_to_json(action.recovery_path, dir);
            }
            else {
                entry["action"] = "delete";
            }
            entries.push_back(std::move(entry));
        }
        std::string text = nlohmann::json{{"actions", std::move(entries)}}.dump(2);

        // Replaced whole, so that it is never seen half written.
        const std::string new_path = m_file_actions_path + ".new";
        {
            util::File file(new_path, util::File::mode_Write);
            file.write(0, text);
            file.sync();
        }
        util::File::move(new_path, m_file_actions_path);
        return true;
    }
    catch (const std::exception& e) {
        m_sync_manager->get_logger()->error("Could not save pending file actions in '%1': %2", m_file_actions_path,
                                            e.what());
        return false;
    }
}

} // namespace tessera
