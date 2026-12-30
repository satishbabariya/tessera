////////////////////////////////////////////////////////////////////////////
//
// Copyright 2023 Realm Inc.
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

#include <optional>

namespace tessera {
struct DatabaseConfig;

namespace _impl {
class DatabaseCoordinator;

class ExternalCommitHelper {
public:
    ExternalCommitHelper(DatabaseCoordinator& parent, const DatabaseConfig&);
    ~ExternalCommitHelper();

    void notify_others();

private:
    DatabaseCoordinator& m_parent;
    // The id of the timer that will call on_change(), when one is waiting.
    std::optional<int> m_timer;
};

} // namespace _impl
} // namespace tessera
