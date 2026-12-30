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

#ifndef TESSERA_COORDINATOR_HPP
#define TESSERA_COORDINATOR_HPP

#include <tessera/object-store/database.hpp>

#include <tessera/util/checked_mutex.hpp>
#include <tessera/version_id.hpp>

#include <condition_variable>
#include <mutex>

namespace tessera {
class DB;
class Schema;
class StringData;
class SyncSession;
class Transaction;

namespace _impl {
class CollectionNotifier;
class ExternalCommitHelper;
class WeakDatabaseNotifier;

// DatabaseCoordinator manages the weak cache of Database instances and communication
// between per-thread Database instances for a given file
class DatabaseCoordinator : public std::enable_shared_from_this<DatabaseCoordinator>, DB::CommitListener {
    struct Private {};

public:
    // Get the coordinator for the given path, creating it if neccesary
    static std::shared_ptr<DatabaseCoordinator> get_coordinator(StringData path);
    // Get the coordinator for the given config, creating it if neccesary
    static std::shared_ptr<DatabaseCoordinator> get_coordinator(const Database::Config&);
    // Get the coordinator for the given path, or null if there is none
    static std::shared_ptr<DatabaseCoordinator> get_existing_coordinator(StringData path);

    // Get a shared database with the given configuration
    // If the database is already opened on another thread, validate that the given
    // configuration is compatible with the existing one.
    // If no version is provided a live thread-confined database is returned.
    // Otherwise, a frozen database at the given version is returned. This
    // can be read from any thread.
    std::shared_ptr<Database> get_database(Database::Config config, util::Optional<VersionID> version)
        REQUIRES(!m_database_mutex, !m_schema_cache_mutex);
    std::shared_ptr<Database> get_database(std::shared_ptr<util::Scheduler> = nullptr)
        REQUIRES(!m_database_mutex, !m_schema_cache_mutex);

    // Return a frozen copy of the source database. May return a cached instance
    // if the source database has caching enabled.
    std::shared_ptr<Database> freeze_database(const Database& source_database) REQUIRES(!m_database_mutex);

#if TESSERA_ENABLE_SYNC
    // Get a thread-local shared database with the given configuration
    // If the database is not already present, it will be fully downloaded before being returned.
    // If the database is already on disk, it will be fully synchronized before being returned.
    // Timeouts and interruptions are not handled by this method and must be handled by upper layers.
    std::shared_ptr<AsyncOpenTask> get_synchronized_database(Database::Config config)
        REQUIRES(!m_database_mutex, !m_schema_cache_mutex);

    std::shared_ptr<SyncSession> sync_session() REQUIRES(!m_database_mutex)
    {
        util::CheckedLockGuard lock(m_database_mutex);
        return m_sync_session;
    }
#endif

    // Get the existing cached database if it exists for the specified scheduler or config.scheduler
    std::shared_ptr<Database> get_cached_database(Database::Config const& config,
                                                  std::shared_ptr<util::Scheduler> scheduler = nullptr)
        REQUIRES(!m_database_mutex);
    // Get a database which is not bound to the current execution context
    ThreadSafeReference get_unbound_database() REQUIRES(!m_database_mutex);

    // Bind an unbound database to a specific execution context. The database must
    // be managed by this coordinator.
    void bind_to_context(Database& database) REQUIRES(!m_database_mutex);

    Database::Config get_config() const REQUIRES(!m_database_mutex)
    {
        util::CheckedLockGuard lock(m_database_mutex);
        return m_config;
    }

    uint64_t get_schema_version() const noexcept REQUIRES(!m_schema_cache_mutex);
    const std::string& get_path() const noexcept
    {
        return m_config.path;
    }
    const std::vector<char>& get_encryption_key() const noexcept
    {
        return m_config.encryption_key;
    }
    bool is_in_memory() const noexcept
    {
        return m_config.in_memory;
    }
    // Returns the number of versions in the database file.
    uint_fast64_t get_number_of_versions() const
    {
        return m_db->get_number_of_versions();
    }

    // To avoid having to re-read and validate the file's schema every time a
    // new read transaction is begun, DatabaseCoordinator maintains a cache of the
    // most recently seen file schema and the range of transaction versions
    // which it applies to. Note that this schema may not be identical to that
    // of any Database instances managed by this coordinator, as individual databases
    // may only be using a subset of it.

    // Get the latest cached schema and the transaction version which it applies
    // to. Returns false if there is no cached schema.
    bool get_cached_schema(Schema& schema, uint64_t& schema_version, uint64_t& transaction) const noexcept
        REQUIRES(!m_schema_cache_mutex);

    // Cache the state of the schema at the given transaction version
    void cache_schema(Schema const& new_schema, uint64_t new_schema_version, uint64_t transaction_version)
        REQUIRES(!m_schema_cache_mutex);
    // If there is a schema cached for transaction version `previous`, report
    // that it is still valid at transaction version `next`
    void advance_schema_cache(uint64_t previous, uint64_t next) REQUIRES(!m_schema_cache_mutex);
    void clear_schema_cache_and_set_schema_version(uint64_t new_schema_version) REQUIRES(!m_schema_cache_mutex);


    // Asynchronously call notify() on every Database instance for this coordinator's
    // path, including those in other processes
    void send_commit_notifications(Database&);
    void wake_up_notifier_worker();

    // Clear the weak database cache for all paths
    // Should only be called in test code, as continuing to use the previously
    // cached instances will have odd results
    static void clear_cache();

    // Clears all caches on existing coordinators
    static void clear_all_caches();

    // Verify that there are no databases open for any paths
    static void assert_no_open_databases() noexcept;

    explicit DatabaseCoordinator(Private);
    DatabaseCoordinator(const DatabaseCoordinator&) = delete;
    DatabaseCoordinator& operator=(const DatabaseCoordinator&) = delete;
    ~DatabaseCoordinator();

    // Called by Database's destructor to ensure the cache is cleaned up promptly
    // Do not call directly
    void unregister_database(Database* database) REQUIRES(!m_database_mutex, !m_notifier_mutex);

    // Called by m_notifier when there's a new commit to send notifications for
    void on_change() REQUIRES(!m_database_mutex, !m_notifier_mutex, !m_running_notifiers_mutex);

    static void register_notifier(std::shared_ptr<CollectionNotifier> notifier);

    TransactionRef begin_read(VersionID version = {}, bool frozen_transaction = false);

    // Returns true if there are any versions after the database's read version
    bool can_advance(Database& database);

    // Advance the database to the most recent transaction version which all async
    // work is complete for
    void advance_to_ready(Database& database) REQUIRES(!m_notifier_mutex);

    // Advance the database to the most recent transaction version, running the
    // async notifiers if they aren't ready for that version
    // returns true if actually changed the version
    bool advance_to_latest(Database& database) REQUIRES(!m_notifier_mutex, !m_running_notifiers_mutex);

    // Deliver any notifications which are ready for the database's version
    void process_available_async(Database& database) REQUIRES(!m_notifier_mutex);

    // Deliver notifications for the database, blocking if some aren't ready yet
    // The calling database must be in a write transaction
    void promote_to_write(Database& database) REQUIRES(!m_notifier_mutex);

    // Commit a database's current write transaction and send notifications to all
    // other Database instances for that path, including in other processes
    void commit_write(Database& database, bool commit_to_disk = true) REQUIRES(!m_notifier_mutex);

    void enable_wait_for_change();
    bool wait_for_change(std::shared_ptr<Transaction> tr);
    void wait_for_change_release();

    void close();
    bool compact();
    void write_copy(std::string_view path, const char* key);

    // Close the DB, delete the file, and then reopen it. This operation is *not*
    // implemented in a safe manner and will only work in fairly specific circumstances
    void delete_and_reopen() REQUIRES(!m_database_mutex);

    using NotifierVector = std::vector<std::shared_ptr<_impl::CollectionNotifier>>;
    // Called by NotifierPackage in the cases where we don't know what version
    // we need notifiers for until after we begin advancing (e.g. when
    // starting a write transaction). Will return a Transaction at the packaged
    // version if any notifiers were packaged, and null otherwise.
    TransactionRef package_notifiers(NotifierVector& notifiers, VersionID::version_type)
        REQUIRES(!m_notifier_mutex, !m_running_notifiers_mutex);

    // testing hook only to verify that notifiers are not being run at times
    // they shouldn't be
    std::unique_lock<std::mutex> block_notifier_execution() REQUIRES(!m_running_notifiers_mutex)
    {
        return std::move(util::CheckedUniqueLock(m_running_notifiers_mutex).native_handle());
    }

    void async_request_write_mutex(Database& database);

    bool try_claim_sync_agent()
    {
        return m_db->try_claim_sync_agent();
    }

private:
    friend Database::Internal;
    Database::Config m_config;
    std::shared_ptr<DB> m_db;

    util::CheckedMutex m_schema_cache_mutex;
    util::Optional<Schema> m_cached_schema GUARDED_BY(m_schema_cache_mutex);
    uint64_t m_schema_version GUARDED_BY(m_schema_cache_mutex) = -1;
    uint64_t m_schema_transaction_version_min GUARDED_BY(m_schema_cache_mutex) = 0;
    uint64_t m_schema_transaction_version_max GUARDED_BY(m_schema_cache_mutex) = 0;

    util::CheckedMutex m_database_mutex;
    std::vector<WeakDatabaseNotifier> m_weak_database_notifiers GUARDED_BY(m_database_mutex);

    util::CheckedMutex m_notifier_mutex;
    NotifierVector m_new_notifiers GUARDED_BY(m_notifier_mutex);
    NotifierVector m_notifiers GUARDED_BY(m_notifier_mutex);
    TransactionRef m_notifier_skip_version GUARDED_BY(m_notifier_mutex);

    util::CheckedMutex m_running_notifiers_mutex;
    // Transaction used for actually running async notifiers
    // Will be non-null iff m_notifiers is non-empty
    std::shared_ptr<Transaction> m_notifier_transaction;
    // Transaction used to pin the version which notifiers are currently ready
    // to deliver to
    std::shared_ptr<Transaction> m_notifier_handover_transaction;

    std::unique_ptr<_impl::ExternalCommitHelper> m_notifier;

#if TESSERA_ENABLE_SYNC
    std::shared_ptr<SyncSession> m_sync_session;
#endif


    // returns true the first time the database is opened, false otherwise.
    bool open_db() REQUIRES(m_database_mutex);

    void set_config(const Database::Config&) REQUIRES(m_database_mutex, !m_schema_cache_mutex);
    void init_external_helpers() REQUIRES(m_database_mutex);
    void on_commit(DB::version_type) override;
    std::shared_ptr<Database> do_get_cached_database(Database::Config const& config,
                                                     std::shared_ptr<util::Scheduler> scheduler = nullptr)
        REQUIRES(m_database_mutex);
    void do_get_database(Database::Config&& config, std::shared_ptr<Database>& database,
                         util::Optional<VersionID> version, util::CheckedUniqueLock& database_lock)
        REQUIRES(m_database_mutex);
    void run_async_notifiers() REQUIRES(!m_notifier_mutex, m_running_notifiers_mutex);
    void clean_up_dead_notifiers() REQUIRES(m_notifier_mutex);

    NotifierVector notifiers_for_database(Database&) REQUIRES(m_notifier_mutex);
};

void translate_file_exception(StringData path, bool immutable = false);

} // namespace _impl
} // namespace tessera

#endif /* TESSERA_COORDINATOR_HPP */
