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

#ifndef TESSERA_OS_SYNC_USER_HPP
#define TESSERA_OS_SYNC_USER_HPP

#include <tessera/status.hpp>
#include <tessera/util/functional.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace tessera {
class SyncManager;
class SyncSession;

enum class SyncFileAction {
    // The database files at the given directory will be deleted.
    DeleteDatabase,
    // The database file will be copied to a 'recovery' directory, and the original database files will be deleted.
    BackUpThenDeleteDatabase
};

class SyncUser {
public:
    virtual ~SyncUser() = default;
    bool is_logged_in() const
    {
        return state() == State::LoggedIn;
    }

    enum class State {
        // changing these is a file-format breaking change
        LoggedOut = 0,
        LoggedIn = 1,
        Removed = 2,
    };

    /// Unique id for this user.
    virtual std::string user_id() const noexcept = 0;

    virtual std::string access_token() const = 0;
    virtual State state() const = 0;

    /// Checks the expiry on the access token against the local time and if it is invalid or expires soon, returns
    /// true.
    virtual bool access_token_refresh_required() const = 0;

    /// Whether request_access_token() can get a new token. A browser does not say why a connection failed, so a new
    /// token is asked for each time in case the old one was refused. A user that cannot get one is not logged out
    /// for that, because it may just as well be the network. The session keeps trying with the token that it has.
    virtual bool can_refresh_access_token() const
    {
        return true;
    }

    virtual SyncManager* sync_manager() = 0;

    /// Called with the outcome of request_access_token(). ErrorCodes::AuthError means that this user cannot be
    /// authenticated any more: the user is logged out, and each session's error handler gets the error. Any other
    /// error is taken to be temporary, and the session tries again later.
    using CompletionHandler = util::UniqueFunction<void(Status)>;
    // The sync server has told the client to log out the user
    // No completion handler as the user is already logged out server-side
    virtual void request_log_out() = 0;
    // The sync server has told the client to refresh the user's access token
    virtual void request_access_token(CompletionHandler&&) = 0;

    // if the action is BackUpThenDeleteDatabase, the path where it was backed up is returned
    virtual std::string create_file_action(SyncFileAction action, std::string_view original_path,
                                           std::optional<std::string> requested_recovery_dir) = 0;
};

} // namespace tessera

#endif // TESSERA_OS_SYNC_USER_HPP
