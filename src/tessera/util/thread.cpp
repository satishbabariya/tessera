/*************************************************************************
 *
 * Copyright 2016 Realm Inc.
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

#include <tessera/util/thread.hpp>
#include <tessera/util/backtrace.hpp>

#include <cstring>
#include <stdexcept>
#include <system_error>

#if !defined _WIN32
#include <unistd.h>
#endif

// The detection that used to live here now lives in thread.hpp, which this file
// includes above. It has to: the constant it feeds,
// RobustMutex::is_robust_on_this_platform, is declared in that header, and a
// header cannot see a macro defined by one of its includers.


using namespace tessera;
using namespace tessera::util;

void Thread::set_name(const std::string& name)
{
#if TESSERA_PLATFORM_APPLE
    int r = pthread_setname_np(name.data());
    if (TESSERA_UNLIKELY(r != 0))
        throw std::system_error(r, std::system_category(), "pthread_setname_np() failed");
#elif TESSERA_HAVE_PTHREAD_SETNAME || (!defined(TESSERA_HAVE_PTHREAD_SETNAME) && defined(_GNU_SOURCE))
// Look for the HAVE_ macro defined by CMake. If building outside CMake and the macro wasn't explicitly defined, fall
// back to assuming this is available on Unix-y systems.
#if defined(__linux__)
    // Thread names on Linux can only be 16 characters long, including the null terminator
    const size_t max = 16;
    size_t n = name.size();
    if (n > max - 1)
        n = max - 1;
    char name_2[max];
    std::copy(name.data(), name.data() + n, name_2);
    name_2[n] = '\0';
#else
    const char* name_2 = name.c_str();
#endif
    pthread_t id = pthread_self();
    int r = pthread_setname_np(id, name_2);
    if (TESSERA_UNLIKELY(r != 0))
        throw std::system_error(r, std::system_category(), "pthread_setname_np() failed");
#else
    static_cast<void>(name);
#endif
}


bool Thread::get_name(std::string& name) noexcept
{
// Look for the HAVE_ macro defined by CMake. If building outside CMake and the macro wasn't explicitly defined, fall
// back to assuming this is available on Unix-y systems.
#if TESSERA_HAVE_PTHREAD_GETNAME ||                                                                                    \
    (!defined(TESSERA_HAVE_PTHREAD_GETNAME) && (defined(_GNU_SOURCE) || TESSERA_PLATFORM_APPLE))
    const size_t max = 64;
    char name_2[max];
    pthread_t id = pthread_self();
    int r = pthread_getname_np(id, name_2, max);
    if (TESSERA_UNLIKELY(r != 0)) {
        return false;
    }
    name_2[max - 1] = '\0';              // Eliminate any risk of buffer overrun in strlen().
    name.assign(name_2, strlen(name_2)); // Throws
    return true;
#else
    static_cast<void>(name);
    return false;
#endif
}


void Mutex::init_as_process_shared(bool robust_if_available)
{
#ifdef TESSERA_HAVE_PTHREAD_PROCESS_SHARED
    pthread_mutexattr_t attr;
    int r = pthread_mutexattr_init(&attr);
    if (TESSERA_UNLIKELY(r != 0))
        attr_init_failed(r);
    r = pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
    TESSERA_ASSERT(r == 0);
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    if (robust_if_available) {
        r = pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST);
        TESSERA_ASSERT(r == 0);
    }
#else // !TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    static_cast<void>(robust_if_available);
#endif
    r = pthread_mutex_init(&m_impl, &attr);
    int r2 = pthread_mutexattr_destroy(&attr);
    TESSERA_ASSERT(r2 == 0);
    if (TESSERA_UNLIKELY(r != 0))
        init_failed(r);
#elif defined(__EMSCRIPTEN__)
    // Nothing but this program can see its memory, so there is no process to
    // share the mutex with, and none that can die while it holds it.
    static_cast<void>(robust_if_available);
    init_as_regular();
#else // !TESSERA_HAVE_PTHREAD_PROCESS_SHARED
    static_cast<void>(robust_if_available);
    throw util::runtime_error("No support for process-shared mutexes");
#endif
}

TESSERA_NORETURN void Mutex::init_failed(int err)
{
    switch (err) {
        case ENOMEM:
            throw util::bad_alloc();
        default:
            throw std::system_error(err, std::system_category(), "pthread_mutex_init() failed");
    }
}

TESSERA_NORETURN void Mutex::attr_init_failed(int err)
{
    switch (err) {
        case ENOMEM:
            throw util::bad_alloc();
        default:
            throw std::system_error(err, std::system_category(), "pthread_mutexattr_init() failed");
    }
}

TESSERA_NORETURN void Mutex::destroy_failed(int err) noexcept
{
    if (err == EBUSY)
        TESSERA_TERMINATE("Destruction of mutex in use");
    TESSERA_TERMINATE("pthread_mutex_destroy() failed");
}


TESSERA_NORETURN void Mutex::lock_failed(int err) noexcept
{
    switch (err) {
        case EDEADLK:
            TESSERA_TERMINATE("pthread_mutex_lock() failed: Recursive locking of mutex (deadlock)");
        case EINVAL:
            TESSERA_TERMINATE("pthread_mutex_lock() failed: Invalid mutex object provided");
        case EAGAIN:
            TESSERA_TERMINATE("pthread_mutex_lock() failed: Maximum number of recursive locks exceeded");
        default:
            TESSERA_TERMINATE("pthread_mutex_lock() failed");
    }
}


bool RobustMutex::low_level_lock()
{
#ifdef _WIN32
    TESSERA_ASSERT_RELEASE(false);
#else
    int r = pthread_mutex_lock(&m_impl);
    if (TESSERA_LIKELY(r == 0))
        return true;
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    if (r == EOWNERDEAD)
        return false;
    if (r == ENOTRECOVERABLE)
        throw NotRecoverable();
#endif
    lock_failed(r);
#endif // _WIN32
}

int RobustMutex::try_low_level_lock()
{
#ifdef _WIN32
    TESSERA_ASSERT_RELEASE(false);
#else
    int r = pthread_mutex_trylock(&m_impl);
    if (TESSERA_LIKELY(r == 0))
        return 1;
    if (r == EBUSY)
        return 0;
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    if (r == EOWNERDEAD)
        return -1;
    if (r == ENOTRECOVERABLE)
        throw NotRecoverable();
#endif
    lock_failed(r);
#endif // _WIN32
}

bool RobustMutex::is_valid() noexcept
{
#ifdef _WIN32
    TESSERA_ASSERT_RELEASE(false);
#else
    int r = pthread_mutex_trylock(&m_impl);
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    if (r == EOWNERDEAD) {
        // This thread has the lock now. If it kept it, its next attempt to lock
        // would wait for ever.
        mark_as_consistent();
        r = 0;
    }
#endif
    if (r == 0) {
        r = pthread_mutex_unlock(&m_impl);
        TESSERA_ASSERT(r == 0);
        return true;
    }
    return r != EINVAL;
#endif
}


void RobustMutex::mark_as_consistent() noexcept
{
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
    int r = pthread_mutex_consistent(&m_impl);
    TESSERA_ASSERT(r == 0);
#endif
}


CondVar::CondVar(process_shared_tag)
{
#ifdef TESSERA_HAVE_PTHREAD_PROCESS_SHARED
    pthread_condattr_t attr;
    int r = pthread_condattr_init(&attr);
    if (TESSERA_UNLIKELY(r != 0))
        attr_init_failed(r);
    r = pthread_condattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
    TESSERA_ASSERT(r == 0);
    r = pthread_cond_init(&m_impl, &attr);
    int r2 = pthread_condattr_destroy(&attr);
    TESSERA_ASSERT(r2 == 0);
    if (TESSERA_UNLIKELY(r != 0))
        init_failed(r);
#elif defined(__EMSCRIPTEN__)
    // See Mutex::init_as_process_shared()
    int r = pthread_cond_init(&m_impl, nullptr);
    if (TESSERA_UNLIKELY(r != 0))
        init_failed(r);
#else
    throw util::runtime_error("No support for process-shared condition variables");
#endif
}

TESSERA_NORETURN void CondVar::init_failed(int err)
{
    switch (err) {
        case ENOMEM:
            throw util::bad_alloc();
        default:
            throw std::system_error(err, std::system_category(), "pthread_cond_init() failed");
    }
}

void CondVar::handle_wait_error(int err)
{
    switch (err) {
#ifdef TESSERA_HAVE_ROBUST_PTHREAD_MUTEX
        case ENOTRECOVERABLE:
            throw RobustMutex::NotRecoverable();
        case EOWNERDEAD:
            return;
#endif
        case EINVAL:
            TESSERA_TERMINATE("pthread_cond_wait()/pthread_cond_timedwait() failed: Invalid argument provided");
        case EPERM:
            TESSERA_TERMINATE("pthread_cond_wait()/pthread_cond_timedwait() failed:"
                            "Mutex not owned by calling thread");
        default:
            TESSERA_TERMINATE("pthread_cond_wait()/pthread_cond_timedwait() failed");
    }
}

TESSERA_NORETURN void CondVar::attr_init_failed(int err)
{
    switch (err) {
        case ENOMEM:
            throw util::bad_alloc();
        default:
            throw std::system_error(err, std::system_category(), "pthread_condattr_init() failed");
    }
}

TESSERA_NORETURN void CondVar::destroy_failed(int err) noexcept
{
    if (err == EBUSY)
        TESSERA_TERMINATE("Destruction of condition variable in use");
    TESSERA_TERMINATE("pthread_cond_destroy() failed");
}
