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

#if defined(__EMSCRIPTEN_PTHREADS__) || defined(__EMSCRIPTEN_WASM_WORKERS__)
#error "This ExternalCommitHelper implementation is not compatible with multi-threaded WebAssembly."
#endif

#include <tessera/object-store/impl/external_commit_helper.hpp>
#include <tessera/object-store/impl/database_coordinator.hpp>

#include <emscripten/eventloop.h>

using namespace tessera;
using namespace tessera::_impl;

ExternalCommitHelper::ExternalCommitHelper(DatabaseCoordinator& parent, const DatabaseConfig&)
    : m_parent(parent)
{
}

ExternalCommitHelper::~ExternalCommitHelper()
{
    if (m_timer)
        emscripten_clear_timeout(*m_timer);
}

void ExternalCommitHelper::notify_others()
{
    // This is called in the middle of a commit, while the coordinator holds a lock and
    // has not yet recorded which notifications the commit should skip. The other
    // platforms call on_change() from another thread, which has to wait for that lock.
    // There is no other thread here, so call it once the commit has returned to the
    // event loop. One call is enough for any number of commits.
    if (m_timer)
        return;
    m_timer = emscripten_set_timeout(
        [](void* ptr) {
            auto& self = *static_cast<ExternalCommitHelper*>(ptr);
            self.m_timer.reset();
            self.m_parent.on_change();
        },
        0, this);
}
