////////////////////////////////////////////////////////////////////////////
//
// Copyright 2015 Realm Inc.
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

#ifndef TESSERA_WEAK_DB_NOTIFIER_HPP
#define TESSERA_WEAK_DB_NOTIFIER_HPP

#include <memory>
#include <thread>

namespace tessera {
class Database;

namespace util {
class Scheduler;
}

namespace _impl {
// WeakDatabaseNotifier stores a weak reference to a Database instance, along with all of
// the information about a database that needs to be accessed from other threads.
// This is needed to avoid forming strong references to the Database instances on
// other threads, which can produce deadlocks when the last strong reference to
// a Database instance is released from within a function holding the cache lock.
class WeakDatabaseNotifier {
public:
    WeakDatabaseNotifier(const std::shared_ptr<Database>& database, bool cache);
    ~WeakDatabaseNotifier();

    // Get a strong reference to the cached database
    std::shared_ptr<Database> database() const
    {
        return m_database.lock();
    }

    // Has the Database instance been destroyed?
    bool expired() const
    {
        return m_database.expired();
    }

    // Is this a WeakDatabaseNotifier for the given Database instance?
    bool is_for_database(Database* database) const
    {
        return database == m_database_key;
    }
    bool is_cached_for_scheduler(std::shared_ptr<util::Scheduler> scheduler) const;
    bool scheduler_is_on_thread() const;

    // Invoke m_database.notify() on the database's thread via the scheduler.
    void notify();

    // Bind this notifier to the database's scheduler.
    void bind_to_scheduler();

private:
    std::weak_ptr<Database> m_database;
    void* m_database_key;
    bool m_cache = false;
    std::shared_ptr<util::Scheduler> m_scheduler;
};

} // namespace _impl
} // namespace tessera

#endif // TESSERA_WEAK_DB_NOTIFIER_HPP
