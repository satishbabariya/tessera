/*************************************************************************
 *
 * Copyright 2021 Realm Inc.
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

#ifndef TESSERA_NOINST_CLIENT_RESET_OPERATION_HPP
#define TESSERA_NOINST_CLIENT_RESET_OPERATION_HPP

#include <tessera/db.hpp>
#include <tessera/util/functional.hpp>
#include <tessera/util/logger.hpp>
#include <tessera/sync/client_base.hpp>
#include <tessera/sync/config.hpp>
#include <tessera/sync/protocol.hpp>
#include <tessera/sync/noinst/client_reset.hpp>

#include <optional>

namespace tessera::_impl::client_reset {
using CallbackBeforeType = util::UniqueFunction<VersionID()>;
using CallbackAfterType = util::UniqueFunction<void(VersionID, bool)>;

std::string get_fresh_path_for(const std::string& database_path);
bool is_fresh_path(const std::string& database_path);

// Returns nothing if there was nothing to reset, because the file is new.
std::optional<ClientResetResult> perform_client_reset(util::Logger& logger, DB& db, sync::ClientReset&& reset_config);

} // namespace tessera::_impl::client_reset

#endif // TESSERA_NOINST_CLIENT_RESET_OPERATION_HPP
