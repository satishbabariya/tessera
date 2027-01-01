////////////////////////////////////////////////////////////////////////////
//
// Copyright 2020 Realm Inc.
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

#ifndef TESSERA_OS_UTIL_SCHEDULER
#define TESSERA_OS_UTIL_SCHEDULER

#include <tessera/util/features.h>
#include <tessera/util/functional.hpp>
#include <tessera/version_id.hpp>

#include <memory>
#include <mutex>
#include <vector>

#if TESSERA_PLATFORM_APPLE
#include <CoreFoundation/CoreFoundation.h>
#endif

#if (defined(TESSERA_HAVE_UV) && TESSERA_HAVE_UV && !TESSERA_PLATFORM_APPLE) ||                                            \
    (defined(TESSERA_PLATFORM_NODE) && TESSERA_PLATFORM_NODE)
#define TESSERA_USE_UV 1
#else
#define TESSERA_USE_UV 0
#endif

#if !defined(TESSERA_USE_CF) && TESSERA_PLATFORM_APPLE
#define TESSERA_USE_CF 1
#elif !defined(TESSERA_USE_ALOOPER) && TESSERA_ANDROID
#define TESSERA_USE_ALOOPER 1
#endif

namespace tessera::util {

// A Scheduler combines two related concepts related to our implementation of
// thread confinement: checking if we are currently on the correct thread, and
// sending a notification to a thread-confined object from another thread.
class Scheduler {
public:
    virtual ~Scheduler();

    // Invoke the given function on the scheduler's thread.
    //
    // This function can be called from any thread.
    virtual void invoke(util::UniqueFunction<void()>&&) = 0;

    // Check if the caller is currently running on the scheduler's thread.
    //
    // This function can be called from any thread.
    virtual bool is_on_thread() const noexcept = 0;

    // Checks if this scheduler instance wraps the same underlying instance.
    // This is up to the platforms to define, but if this method returns true,
    // caching may occur.
    virtual bool is_same_as(const Scheduler* other) const noexcept = 0;

    // Check if this scehduler actually can support invoke(). Invoking may be
    // either not implemented, not applicable to a scheduler type, or simply not
    // be possible currently (e.g. if the associated event loop is not actually
    // running).
    //
    // This function is not thread-safe.
    virtual bool can_invoke() const noexcept = 0;

    /// Create a new instance of the scheduler type returned by the default
    /// scheduler factory. By default, the factory function is
    /// `Scheduler::make_platform_default()`.
    static std::shared_ptr<Scheduler> make_default();

    /// Create a new instance of the default scheduler for the current platform.
    /// This normally will be a thread-confined scheduler using the current
    /// thread which supports notifications via an event loop.
    ///
    /// This function is the default factory for `make_default()`.
    ///
    /// In builds where `TESSERA_USE_UV=1` (such as Node.js builds), regardless of
    /// target platform, this calls `make_uv()`.
    ///
    /// On Apple platforms, this calls `make_runloop(NULL)`.
    ///
    /// On Android platforms, this calls `make_alooper()`.
    ///
    /// On the web, this uses the event loop of the page.
    ///
    /// Elsewhere, as on Linux and Windows, this calls `make_generic()`. Programs
    /// with an event loop there should have a scheduler of their own, in
    /// `DatabaseConfig::scheduler` or with `set_default_factory()`.
    static std::shared_ptr<Scheduler> make_platform_default();

    /// Create a generic scheduler for the current thread. The generic scheduler
    /// cannot deliver notifications by itself: they come when the program calls
    /// `Database::refresh()`. What is given to invoke() is never run, so
    /// asynchronous transactions and EventLoopDispatcher need another one.
    static std::shared_ptr<Scheduler> make_generic();

    /// Create a scheduler for frozen databases. This scheduler does not support
    /// notifications and does not perform any thread checking.
    static std::shared_ptr<Scheduler> make_frozen(VersionID version);

    /// Create a dummy scheduler which does not support any scheduler
    /// functionality. This should be used only for databases opened internally
    /// and not exposed in SDKs.
    static std::shared_ptr<Scheduler> make_dummy();

#if TESSERA_PLATFORM_APPLE
    /// Create a scheduler which is bound to the given run loop. Pass NULL to
    /// get a scheduler for the current thread's run loop.
    static std::shared_ptr<Scheduler> make_runloop(CFRunLoopRef);
    /// Create a scheduler which is bound to the given dispatch queue.
    static std::shared_ptr<Scheduler> make_dispatch(void*);
#endif

#if defined(TESSERA_HAVE_UV) && TESSERA_HAVE_UV
    static std::shared_ptr<Scheduler> make_uv();
#endif

#if TESSERA_ANDROID
    static std::shared_ptr<Scheduler> make_alooper();
#endif

    /// Register a factory function which can produce custom schedulers when
    /// `Scheduler::make_default()` is called. This function is not thread-safe
    /// and must be called before any schedulers are created.
    static void set_default_factory(std::shared_ptr<Scheduler> (*factory)());
};

// A thread-safe queue of functions to invoke, used in the implemenation of
// some of the schedulers
class InvocationQueue {
public:
    void push(util::UniqueFunction<void()>&&);
    void invoke_all();

private:
    std::mutex m_mutex;
    std::vector<util::UniqueFunction<void()>> m_functions;
};

} // namespace tessera::util

#endif // TESSERA_OS_UTIL_SCHEDULER
