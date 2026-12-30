///////////////////////////////////////////////////////////////////////////
//
// Copyright 2021 Realm Inc.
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

#ifndef TESSERA_NOINST_CLIENT_RESET_HPP
#define TESSERA_NOINST_CLIENT_RESET_HPP

#include <tessera/util/logger.hpp>
#include <tessera/sync/client_base.hpp>
#include <tessera/sync/config.hpp>
#include <tessera/sync/protocol.hpp>

#include <optional>

namespace tessera {

std::ostream& operator<<(std::ostream& os, const ClientResyncMode& mode);

namespace sync {

// The reset fails if there seems to be conflict between the
// instructions and state.
//
// After failure the processing stops and the client reset will
// drop all local changes.
//
// Failure is triggered by:
// 1. Destructive schema changes.
// 2. Creation of an already existing table with another type.
// 3. Creation of an already existing column with another type.
struct ClientResetFailed : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

} // namespace sync

namespace _impl::client_reset {

// transfer_group() transfers all tables, columns, objects and values from the src
// group to the dst group and deletes everything in the dst group that is absent in
// the src group. An update is only performed when a comparison shows that a
// change is needed. In this way, the continuous transaction history of changes
// is minimal.
//
// The result is that src group is unchanged and the dst group is equal to src
// when this function returns.
void transfer_group(const Transaction& tr_src, Transaction& tr_dst, util::Logger& logger,
                    bool allow_schema_additions);

// preform_client_reset_diff() takes the database performs a client reset on
// the database in 'path_local' given the database 'path_fresh' as the source of truth.
// If the fresh path is not provided, discard mode is assumed and all data in the local
// database is removed.
// If the fresh path is provided, the local database is changed such that its state is equal
// to the fresh database. Then the local database will have its client file ident set to
// the file ident from the fresh database
struct ClientResetResult {
    // False if the changes that were not uploaded have been discarded
    bool did_recover;
    // What was lost, unless the mode is DiscardLocal
    std::vector<sync::UnrecoveredChangeInfo> unrecovered;
    // The state that was reset, with everything that was written until then
    TransactionRef frozen_before;
};
ClientResetResult perform_client_reset_diff(DB& db, sync::ClientReset& reset_config, util::Logger& logger);

} // namespace _impl::client_reset
} // namespace tessera

#endif // TESSERA_NOINST_CLIENT_RESET_HPP
