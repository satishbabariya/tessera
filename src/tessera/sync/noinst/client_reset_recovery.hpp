///////////////////////////////////////////////////////////////////////////
//
// Copyright 2022 Realm Inc.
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

#ifndef TESSERA_NOINST_CLIENT_RESET_RECOVERY_HPP
#define TESSERA_NOINST_CLIENT_RESET_RECOVERY_HPP

#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/transaction.hpp>
#include <tessera/util/logger.hpp>

#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace tessera::_impl::client_reset {
struct RecoveredChange {
    util::AppendBuffer<char> encoded_changeset;
    sync::ClientHistory::version_type version;
};

// The changes that a reset loses, each of them once.
class UnrecoveredChanges {
public:
    void add(StringData object_name, Mixed primary_key, StringData property, std::string_view reason);
    // Adds the objects that these changes create, change or erase.
    void add_all(const std::vector<sync::ClientHistory::LocalChange>& changesets, std::string_view reason);

    std::vector<sync::UnrecoveredChangeInfo> release()
    {
        return std::move(m_changes);
    }

private:
    std::vector<sync::UnrecoveredChangeInfo> m_changes;
    std::set<std::tuple<std::string, OwnedMixed, std::string>> m_known;
};

// Applies the changes to `dest_tr`. What cannot be applied, because the data it
// is about is gone, is added to `unrecovered`. Throws ClientResetFailed if the
// changes as a whole cannot be recovered.
std::vector<RecoveredChange>
process_recovered_changesets(Transaction& dest_tr, Transaction& pre_reset_state, util::Logger& logger,
                             const std::vector<sync::ClientHistory::LocalChange>& changesets,
                             UnrecoveredChanges& unrecovered);
} // namespace tessera::_impl::client_reset

#endif // TESSERA_NOINST_CLIENT_RESET_RECOVERY_HPP
