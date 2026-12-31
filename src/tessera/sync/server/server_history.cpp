#include <algorithm>
#include <cstring>
#include <stack>

#include <tessera/merge/changeset_encoder.hpp>
#include <tessera/merge/changeset_parser.hpp>
#include <tessera/sync/impl/clamped_hex_dump.hpp>
#include <tessera/merge/instruction_applier.hpp>
#include <tessera/sync/server/server_history.hpp>
#include <tessera/table_view.hpp>
#include <tessera/util/hex_dump.hpp>
#include <tessera/util/input_stream.hpp>
#include <tessera/util/value_reset_guard.hpp>
#include <tessera/version.hpp>

using namespace tessera;
using namespace tessera::sync;
using namespace tessera::util;
using namespace _impl;


/*

Client file            Entry  Client  Identifier  Proxy  Reciprocal   Last seen      Locked server
entry type             index  type    Salt        file   history (1)  timestamp (2)  version
---------------------------------------------------------------------------------------------------
Special (3)            0      0       no          no     YES          no             no
Root (4)               1      0       no          no     no           no             no
Upstream (5)           2+     0       no          no     no           no             no
Self (6)               2+     6       no          no     no           no             no
Indirect client        2+     1       no          YES    no           no             no
Legacy (7)             2+     5       YES         no     YES          YES            YES
Direct regular client  2+     2       YES         no     YES          YES            YES
Direct subserver       2+     4       YES         no     YES          YES            YES
Direct partial view    2+     3       YES         no     YES          YES            YES

1) Entries that may have a reciprocal history may also have nonzero
   `client_version` and nonzero `rh_base_version`. The reciprocal history is
   absent in expired entries.

2) An entry that represents a direct client has expired if and only if this
   timestamp is zero. Here, subservers, partial views, and legacy entries are
   considered to be direct clients.

3) This is a special entry used to represent the upstream server on a subtier
   node of a star topology server cluster. Note that there is no valid client
   file identifier associated with this entry, because a valid client file
   identifier is strictly greater than zero.

4) This entry represents the root of a star topology server cluster. This entry
   is always present. For files that do not function as partial views (or have
   not yet been initialized as such) and do not reside on a subtier node of a
   star topology server cluster (or have not yet been initialized as such), this
   entry represents the file itself.

5) For a nonpartial file on a subtier server, this is an entry for the upstream
   server or for a file reachable via the upstream server. For a partial file,
   this is an entry for the reference file, or a file reachable via the
   reference file.

6) This is the entry that represents the file itself. It is present if if the
   file functions as a partial view (and has been initialized as such), or if it
   resides on a subtier node of a star topology server cluster (and has been
   initialized as such).

7) This is an entry created prior to history schema version 10. The exact type
   of this entry is unknown. However, since the star topology feature has not
   been publicly released yet, it is likely to represent either an immediate
   regular client, an immediate partial view, or a client of an immediate
   partial view.


Abstract history schema
-----------------------

  table client_files:
    int ident_salt
    int client_version
    int rh_base_version (0 if recip_hist is null) (doubles as last server version integrated by client in
`client_version`)
    // recip_hist_index = history_entry_index - (number of history entries up to
    //                    recip_hist_base_version)
    table recip_hist: (nullable)
      string changeset (nullable)
    link proxy_file (references client_files)
    int client_type
    int last_seen (UNIX timestamp)
    int locked_server_version
    // For a client that is not allowed to upload, the version up to which it had
    // downloaded the history when it was last seen. Otherwise zero.
    int read_version

  // Always zero. It was meant for removing the oldest part of the history, which
  // was never done.
  int history_base_version

  // Up to this version, there are entries in `sync_history` only for some of the
  // versions. The others changed nothing, or nothing that is still needed. This
  // can never decrease, and is never more than `compacted_until_version`.
  //
  // `curr_server_version = sparse_until_version + sync_history.size() -
  //                        sync_history.server_version.size()`
  int sparse_until_version

  // Server version until which the history has been compacted. This can never
  // decrease.
  int compacted_until_version

  // When the last compaction finished. Zero if the one that set
  // `compacted_until_version` did not finish.
  int last_compaction_timestamp

  // Salt attached to `history_base_version`, so always zero.
  int base_version_salt

  // History of server versions (one entry per server version, except up to
  // `sparse_until_version`).
  //
  // For entries whose changesets are of local origin, `origin_file` is
  // zero. For other entries, `origin_file` points to the entry in
  // `client_files` representing the file in which the initial untransformed
  // changeset originated.
  //
  // For entries whose changesets are of local origin, `client_version` is
  // always zero. For other entries, the a changeset was produced by integration
  // of a changeset received from a remote peer (client or upstream server), and
  // `client_version` is the version produced on that remote peer by the
  // received changeset.
  //
  // `server_version` exists only for the entries up to `sparse_until_version`,
  // and always for that version itself. After these,
  // `history_entry_index = produced_server_version - sparse_until_version - 1 +
  //                        sync_history.server_version.size()`
  table sync_history:
    int version_salt (random) (formerly known as server_session_ident)
    link origin_file (references client_files)
    int client_version
    int timestamp
    string changeset
    int server_version

  // Continuous transactions history (one entry per database version (snapshot number), trimmed)
  //
  // `ct_history_entry_index = database_version - ct_history_base_version - 1`
  table ct_history:
    link history_entry (nullable) (references sync_history) (null for empty changesets of local origin) // FIXME: This
looks wrong!

  int history_byte_size

  // This object is only present after a successful invocation of
  // ServerHistory::add_upstream_sync_status()
  optional object upstream_status:
    SaltedFileIdent client_file_ident
    SaltedVersion   progress_latest_server_version
    DownloadCursor  progress_download
    UploadCursor    progress_upload

  // This array is only present after a successful invocation of
  // ServerHistory::initiate_as_partial_view()
  optional array partial_sync:
    // A file identifier allocated in the context of both the reference, and the
    // partial database, and with the purpose of identifying changesets in the
    // history of the reference database, that originate from, or via the partial
    // database.
    //
    // At the same time, it is used to identify outgoing changesets in the
    // history of the partial database that originate from, or via the reference
    // database.
    int partial_file_ident
    int partial_file_ident_salt
    int progress_server_version
    int progress_reference_version
    int progress_reference_version_salt



History representation
----------------------

  mixed_array_ref history:
    0 -> mixed_array_ref client_files:
      0 -> int_bptree_ref client_file_ident_salts:
        file_ident -> ident_salt
      1 -> int_bptree_ref client_file_client_versions:
        file_ident -> client_version
      2 -> int_bptree_ref client_file_rh_base_versions:
        file_ident -> rh_base_version
      3 -> mixed_bptree_ref cf_recip_hist_refs:
        file_ident -> nullable_binary_bptree_ref recip_hist:
          recip_hist_index -> changeset
      4 -> int_bptree_ref cf_proxy_files:
        file_ident -> proxy_file_ident
      5 -> int_bptree_ref cf_client_types:
        file_ident -> client_type
      6 -> int_bptree_ref cf_last_seen:
        file_indet -> unix_timestamp
      7 -> int_bptree_ref cf_locked_server_versions:
        file_ident -> locked_server_version
      8 -> int_bptree_ref cf_read_versions:
        file_ident -> read_version
    1 -> tagged_int history_base_version
    2 -> tagged_int base_version_salt
    3 -> mixed_array_ref sync_history:
      0 -> int_bptree_ref sh_version_salts:
        history_entry_index -> server_version_salt
      1 -> int_bptree_ref sh_origin_files:
        history_entry_index -> file_ident
      2 -> int_bptree_ref sh_client_versions:
        history_entry_index -> sync_history.client_version
      3 -> int_bptree_ref sync_history_timestamps:
        history_entry_index -> sync_history.timestamp
      4 -> binary_bptree_ref sh_changesets:
        history_entry_index -> sync_history.changeset
      5 -> int_bptree_ref sh_cumul_byte_sizes:
        history_entry_index -> size of all changesets up to this one
      6 -> int_bptree_ref sh_server_versions:
        history_entry_index -> sync_history.server_version
    4 -> binary_bptree_ref ct_history
      Core history_entry_index -> (changeset in Core's format)
    5 -> tagged_int history_byte_size
    6 -> ref to ObjectIDHistoryState
    7 -> int_array_ref upstream_status:
      0 -> int client_file_ident
      1 -> int client_file_ident_salt
      2 -> int progress_latest_server_version
      3 -> int progress_latest_server_version_salt
      4 -> int progress_download_server_version
      5 -> int progress_download_client_version
      6 -> int progress_upload_client_version
      7 -> int progress_upload_server_version
    8 -> int_array_ref partial_sync:
      0 -> int partial_file_ident
      1 -> int partial_file_ident_salt
      2 -> int progress_server_version
      3 -> int progress_reference_version
      4 -> int progress_reference_version_salt
    9 -> tagged_int compacted_until_version
   10 -> tagged_int last_compaction_at
   11 -> tagged_int sparse_until_version
*/


namespace {

// This is the hard-coded file identifier that represents changes of local
// origin in a file on the root node of a star topology server cluster, or a
// file on a server that is not part of a cluster.
constexpr ServerHistory::file_ident_type g_root_node_file_ident = 1;

// Objects in an asymmetric table are written by one client for the server
// alone: the writer removes them as soon as it commits, and no other client
// should ever receive them. The server applies them to its own file, and this
// removes them from the changeset it records, which is the one every other
// client downloads.
//
// It goes by the table's type in the server's file, after the changeset has
// been applied, so the table exists and an AddTable that created it is
// recognised too. Returns whether it removed anything.
bool remove_asymmetric_instructions(Changeset& changeset, const Group& group)
{
    bool removed = false;
    Group::TableNameBuffer buffer;
    for (auto it = changeset.begin(); it != changeset.end();) {
        sync::Instruction* instruction = *it;
        if (instruction) {
            if (auto table_instr = instruction->get_if<sync::Instruction::TableInstruction>()) {
                if (auto class_name = changeset.try_get_string(table_instr->table)) {
                    ConstTableRef table = group.get_table(Group::class_name_to_table_name(*class_name, buffer));
                    if (table && table->is_asymmetric()) {
                        it = changeset.erase_stable(it);
                        removed = true;
                        continue;
                    }
                }
            }
        }
        ++it;
    }
    return removed;
}


} // unnamed namespace


void ServerHistory::get_status(VersionInfo& version_info, bool& has_upstream_sync_status,
                               file_ident_type& partial_file_ident,
                               version_type& partial_progress_reference_version) const
{
    TransactionRef rt = m_db->start_read(); // Throws
    version_type database_version = rt->get_version();
    const_cast<ServerHistory*>(this)->set_group(rt.get());
    ensure_updated(database_version); // Throws
    version_info.database_version = database_version;
    version_info.sync_version = get_salted_server_version();
    has_upstream_sync_status = (m_acc && m_acc->upstream_status.is_attached());
    bool is_initiated_as_partial_view = (m_acc && m_acc->partial_sync.is_attached());
    if (is_initiated_as_partial_view) {
        partial_file_ident = file_ident_type(m_acc->partial_sync.get(s_ps_partial_file_ident_iip));
        TESSERA_ASSERT(partial_file_ident != 0);
        partial_progress_reference_version =
            version_type(m_acc->partial_sync.get(s_ps_progress_reference_version_iip));
    }
    else {
        partial_file_ident = 0;
        partial_progress_reference_version = 0;
    }
}


void ServerHistory::allocate_file_identifiers(FileIdentAllocSlots& slots, VersionInfo& version_info)
{
    TransactionRef tr = m_db->start_write(); // Throws
    version_type database_version = tr->get_version();
    ensure_updated(database_version); // Throws
    prepare_for_write();           // Throws

    if (TESSERA_UNLIKELY(m_acc->upstream_status.is_attached())) {
        throw util::runtime_error("Cannot allocate new client file identifiers in a file "
                                  "that is associated with an upstream server");
    }

    for (FileIdentAllocSlot& slot : slots)
        slot.file_ident = allocate_file_ident(slot.proxy_file, slot.client_type); // Throws

    version_type new_database_version = tr->commit(); // Throws
    version_info.database_version = new_database_version;
    version_info.sync_version = get_salted_server_version();
}


bool ServerHistory::register_received_file_identifier(file_ident_type received_file_ident,
                                                      file_ident_type proxy_file_ident, ClientType client_type,
                                                      salt_type& file_ident_salt, VersionInfo& version_info)
{
    TransactionRef tr = m_db->start_write(); // Throws
    version_type database_version = tr->get_version();
    ensure_updated(database_version); // Throws
    prepare_for_write();           // Throws

    salt_type salt = 0;
    bool success = try_register_file_ident(received_file_ident, proxy_file_ident, client_type,
                                           salt); // Throws
    if (TESSERA_UNLIKELY(!success))
        return false;

    version_type new_database_version = tr->commit(); // Throws
    file_ident_salt = salt;
    version_info.database_version = new_database_version;
    version_info.sync_version = get_salted_server_version();
    return true;
}


bool ServerHistory::integrate_client_changesets(const IntegratableChangesets& integratable_changesets,
                                                VersionInfo& version_info, bool& backup_whole_database,
                                                IntegrationResult& result, util::Logger& logger)
{
    TESSERA_ASSERT(!integratable_changesets.empty());

    // Determine the order in which to process client files. Client files with
    // serialized transactions must be processed first. At most one of the
    // available serialized transactions can succeed.
    //
    // Subordinately, the order in which to process client files is randomized
    // to prevent integer ordering between client file identifiers from giving
    // unfair priority to some client files.
    std::vector<file_ident_type>& client_file_order = m_client_file_order_buffer;
    client_file_order.clear();
    bool has_changesets = false;
    for (const auto& pair : integratable_changesets) {
        file_ident_type client_file_ident = pair.first;
        client_file_order.push_back(client_file_ident);
        const IntegratableChangesetList& list = pair.second;
        if (list.has_changesets())
            has_changesets = true;
    }

    result = {};
    for (;;) {
        if (has_changesets) {
            result.partial_clear();
        }

        bool anything_to_do = (integratable_changesets.size() > result.excluded_client_files.size());
        if (TESSERA_UNLIKELY(!anything_to_do))
            return false;

        file_ident_type current_client_file_ident = 0;
        ExtendedIntegrationError current_error_potential = {};
        std::size_t num_changesets_to_dump = 0;
        bool dump_changeset_info = false;

        try {
            TransactionRef tr = m_db->start_write(); // Throws
            version_type database_version = tr->get_version_of_current_transaction().version;
            ensure_updated(database_version); // Throws
            prepare_for_write();           // Throws

            bool dirty = false;
            bool backup_whole_database_2 = false;
            for (file_ident_type client_file_ident : client_file_order) {
                TESSERA_ASSERT(client_file_ident > 0);
                TESSERA_ASSERT(client_file_ident != g_root_node_file_ident);
                TESSERA_ASSERT(client_file_ident != m_local_file_ident);
                bool excluded =
                    (result.excluded_client_files.find(client_file_ident) != result.excluded_client_files.end());
                if (TESSERA_UNLIKELY(excluded))
                    continue;
                current_client_file_ident = client_file_ident;
                // Verify that the client file entry has not expired
                current_error_potential = ExtendedIntegrationError::client_file_expired;
                std::size_t client_file_index = std::size_t(client_file_ident);
                std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(client_file_index);
                bool expired = (last_seen_timestamp == 0);
                if (TESSERA_UNLIKELY(expired))
                    goto error;
                const IntegratableChangesetList& list = integratable_changesets.find(client_file_ident)->second;
                std::vector<RemoteChangeset> changesets;
                for (const IntegratableChangeset& ic : list.changesets) {
                    TESSERA_ASSERT(ic.client_file_ident == client_file_ident);
                    RemoteChangeset changeset{ic};
                    // Merging with history that was rewritten after the client
                    // read it would leave the two different.
                    if (TESSERA_UNLIKELY(is_rewritten_for_client(client_file_index,
                                                                 ic.upload_cursor.last_integrated_server_version))) {
                        current_error_potential = ExtendedIntegrationError::client_file_expired;
                        goto error;
                    }
                    changesets.push_back(changeset);             // Throws
                    result.integrated_changesets.push_back(&ic); // Throws
                }

                auto integrate = [&](std::size_t begin, std::size_t end, UploadCursor upload_progress) {
                    const RemoteChangeset* changesets_2 = changesets.data() + begin;
                    std::size_t num_changesets = end - begin;
                    num_changesets_to_dump += num_changesets;
                    bool dirty_2 = integrate_remote_changesets(
                        client_file_ident, upload_progress, list.locked_server_version, changesets_2, num_changesets,
                        logger); // Throws
                    if (dirty_2) {
                        dirty = true;
                        bool backup_whole_database_3 =
                            (begin == end || upload_progress.client_version != changesets[end - 1].remote_version ||
                             list.locked_server_version != upload_progress.last_integrated_server_version);
                        if (backup_whole_database_3)
                            backup_whole_database_2 = true;
                    }
                };

                // Note: This value will be read if an exception is thrown
                // below. Clang's static analyzer incorrectly reports it as
                // a dead store.
                current_error_potential = ExtendedIntegrationError::bad_changeset;
                static_cast<void>(current_error_potential);

                std::size_t num_changesets = changesets.size();
                std::size_t aug_num_changesets = num_changesets;
                logger.debug("Integrating %1 changesets from client file %2", aug_num_changesets, client_file_ident);

                integrate(0, num_changesets, list.upload_progress); // Throws
            }

            if (dirty) {
                auto ta = util::make_temp_assign(m_is_local_changeset, false, true);
                version_info.database_version = tr->commit(); // Throws
                version_info.sync_version = get_salted_server_version();
                if (backup_whole_database_2)
                    backup_whole_database = true;
                return true;
            }
            return false;
        }
        catch (BadChangesetError& e) {
            logger.error("Failed to parse, or apply changeset received from client: %1",
                         e.what()); // Throws
            dump_changeset_info = true;
        }
        catch (TransformError& e) {
            logger.error("Failed to transform changeset received from client: %1",
                         e.what()); // Throws
            dump_changeset_info = true;
        }

        if (dump_changeset_info) {
            std::size_t changeset_ndx = 0;
            std::size_t num_parts = num_changesets_to_dump;
            for (std::size_t i = 0; i < num_parts; ++i) {
                // Regular changeset
                const IntegratableChangeset& ic = *result.integrated_changesets[changeset_ndx];
                std::string hex_dump = util::hex_dump(ic.changeset.data(),
                                                      ic.changeset.size()); // Throws
                logger.error("Failed transaction (part %1/%2): Changeset "
                             "(client_file_ident=%3, origin_timestamp=%4, "
                             "client_version=%5, last_integrated_server_version=%6): %7",
                             (i + 1), num_parts, ic.client_file_ident, ic.origin_timestamp,
                             ic.upload_cursor.client_version, ic.upload_cursor.last_integrated_server_version,
                             hex_dump); // Throws
                ++changeset_ndx;
                continue;
            }
        }

    error:
        TESSERA_ASSERT(current_client_file_ident != 0);
        result.excluded_client_files[current_client_file_ident] = current_error_potential; // Throws
    }
}


auto ServerHistory::integrate_backup_idents_and_changeset(
    version_type expected_database_version, salt_type server_version_salt,
    const FileIdentAllocSlots& file_ident_alloc_slots,
    const std::vector<IntegratableChangeset>& integratable_changesets, util::Logger& logger) -> IntegratedBackup
{
    IntegratedBackup result;
    result.success = false;

    try {
        TransactionRef tr = m_db->start_write(); // Throws
        version_type database_version = tr->get_version_of_current_transaction().version;
        ensure_updated(database_version); // Throws
        prepare_for_write();           // Throws

        result.version_info.database_version = database_version;

        if (database_version + 1 != expected_database_version)
            return result;

        // To ensure identity of a server database and its backup, it is necessary
        // to set the server_version_salt of the backup database to the same value
        // as that of the original database.
        m_salt_for_new_server_versions = server_version_salt;

        for (const auto& slot : file_ident_alloc_slots) {
            if (std::uint_fast64_t(slot.file_ident.ident) != m_num_client_files)
                return result;
            add_client_file(slot.file_ident.salt, slot.proxy_file, slot.client_type); // Throws
        }

        std::map<file_ident_type, std::vector<RemoteChangeset>> changesets;

        for (const IntegratableChangeset& ic : integratable_changesets)
            changesets[ic.client_file_ident].push_back(ic);

        for (auto& pair : changesets) {
            file_ident_type client_file_ident = pair.first;
            // FIXME: Backup should also get the proper upload progress and
            // locked server version. This requires extending the backup
            // protocol.
            const auto& back = pair.second.back();
            UploadCursor upload_progress = {back.remote_version, back.last_integrated_local_version};
            version_type locked_server_version = upload_progress.last_integrated_server_version;
            integrate_remote_changesets(client_file_ident, upload_progress, locked_server_version, pair.second.data(),
                                        pair.second.size(), logger); // Throws
        }

        auto ta = util::make_temp_assign(m_is_local_changeset, false, true);
        result.version_info.database_version = tr->commit(); // Throws
        result.version_info.sync_version = get_salted_server_version();
        result.success = true;
    }
    catch (BadChangesetError& e) {
        logger.error("Bad incremental backup", e.what()); // Throws
    }
    catch (TransformError& e) {
        logger.error("Bad incremental backup", e.what()); // Throws
    }

    return result;
}


auto ServerHistory::allocate_file_ident(file_ident_type proxy_file_ident, ClientType client_type) -> SaltedFileIdent
{
    TESSERA_ASSERT(!m_acc->upstream_status.is_attached());

    std::size_t file_index = m_num_client_files;
    salt_type salt = register_client_file_by_index(file_index, proxy_file_ident, client_type); // Throws

    if (uint64_t(file_index) > get_max_file_ident())
        throw util::overflow_error{"File identifier"};

    file_ident_type ident = file_ident_type(file_index);
    return {ident, salt};
}


void ServerHistory::register_assigned_file_ident(file_ident_type file_ident)
{
    file_ident_type proxy_file_ident = 0; // No proxy
    ClientType client_type = ClientType::self;
    salt_type file_ident_salt; // Dummy
    bool success = try_register_file_ident(file_ident, proxy_file_ident, client_type,
                                           file_ident_salt); // Throws
    TESSERA_ASSERT(success);
}


bool ServerHistory::try_register_file_ident(file_ident_type file_ident, file_ident_type proxy_file_ident,
                                            ClientType client_type, salt_type& file_ident_salt)
{
    TESSERA_ASSERT(m_acc->upstream_status.is_attached());
    static_assert(g_root_node_file_ident == 1, "");
    if (TESSERA_UNLIKELY(file_ident < 2))
        return false;
    std::size_t max = std::numeric_limits<std::size_t>::max();
    if (TESSERA_UNLIKELY(std::uint_fast64_t(file_ident) > max))
        throw util::overflow_error{"Client file index"};
    std::size_t file_index = std::size_t(file_ident);
    if (file_index < m_num_client_files)
        return false;
    file_ident_salt = register_client_file_by_index(file_index, proxy_file_ident, client_type); // Throws
    return true;
}


auto ServerHistory::register_client_file_by_index(std::size_t file_index, file_ident_type proxy_file_ident,
                                                  ClientType client_type) -> salt_type
{
    TESSERA_ASSERT(file_index >= m_num_client_files);
    TESSERA_ASSERT(proxy_file_ident == 0 || is_valid_proxy_file_ident(proxy_file_ident));
    bool generate_salt = is_direct_client(client_type);
    salt_type salt = 0;
    if (generate_salt) {
        auto max_salt = 0x0'7FFF'FFFF'FFFF'FFFF;
        std::mt19937_64& random = m_context.server_history_get_random();
        salt = std::uniform_int_distribution<salt_type>(1, max_salt)(random);
    }
    while (file_index > m_num_client_files)
        add_client_file(0, 0, ClientType::upstream);      // Throws
    add_client_file(salt, proxy_file_ident, client_type); // Throws
    return salt;
}


bool ServerHistory::ensure_upstream_file_ident(file_ident_type file_ident)
{
    TESSERA_ASSERT(m_acc->upstream_status.is_attached());

    static_assert(g_root_node_file_ident == 1, "");
    if (TESSERA_UNLIKELY(file_ident < 2))
        return (file_ident == 1);
    std::size_t max = std::numeric_limits<std::size_t>::max();
    if (TESSERA_UNLIKELY(std::uint_fast64_t(file_ident) > max))
        throw util::overflow_error{"Client file index"};
    std::size_t file_index = std::size_t(file_ident);
    if (TESSERA_LIKELY(file_index < m_num_client_files)) {
        auto client_type = m_acc->cf_client_types.get(file_index);
        if (TESSERA_UNLIKELY(client_type != int(ClientType::upstream)))
            return false;
        TESSERA_ASSERT(m_acc->cf_ident_salts.get(file_index) == 0);
        TESSERA_ASSERT(m_acc->cf_proxy_files.get(file_index) == 0);
        return true;
    }
    do
        add_client_file(0, 0, ClientType::upstream); // Throws
    while (file_index >= m_num_client_files);
    return true;
}


void ServerHistory::add_client_file(salt_type file_ident_salt, file_ident_type proxy_file_ident,
                                    ClientType client_type)
{
    switch (client_type) {
        case ClientType::upstream:
        case ClientType::self:
            TESSERA_ASSERT(file_ident_salt == 0);
            TESSERA_ASSERT(proxy_file_ident == 0);
            break;
        case ClientType::indirect:
            TESSERA_ASSERT(file_ident_salt == 0);
            TESSERA_ASSERT(proxy_file_ident != 0);
            break;
        case ClientType::regular:
        case ClientType::subserver:
            TESSERA_ASSERT(file_ident_salt != 0);
            TESSERA_ASSERT(proxy_file_ident == 0);
            break;
        case ClientType::legacy:
            TESSERA_ASSERT(false);
            break;
    }
    std::int_fast64_t client_version = 0;
    std::int_fast64_t recip_hist_base_version = 0;
    ref_type recip_hist_ref = 0;
    std::int_fast64_t last_seen_timestamp = 0;
    std::int_fast64_t locked_server_version = 0;
    if (is_direct_client(client_type)) {
        last_seen_timestamp = m_context.server_history_get_time();
    }
    m_acc->cf_ident_salts.insert(tessera::npos, std::int_fast64_t(file_ident_salt));  // Throws
    m_acc->cf_client_versions.insert(tessera::npos, client_version);                  // Throws
    m_acc->cf_rh_base_versions.insert(tessera::npos, recip_hist_base_version);        // Throws
    m_acc->cf_recip_hist_refs.insert(tessera::npos, recip_hist_ref);                  // Throws
    m_acc->cf_proxy_files.insert(tessera::npos, std::int_fast64_t(proxy_file_ident)); // Throws
    m_acc->cf_client_types.insert(tessera::npos, std::int_fast64_t(client_type));     // Throws
    m_acc->cf_last_seen_timestamps.insert(tessera::npos, last_seen_timestamp);        // Throws
    m_acc->cf_locked_server_versions.insert(tessera::npos, locked_server_version);    // Throws
    m_acc->cf_read_versions.insert(tessera::npos, 0);                                 // Throws
    std::size_t max_size = std::numeric_limits<std::size_t>::max();
    if (m_num_client_files == max_size)
        throw util::overflow_error{"Client file index"};
    ++m_num_client_files;
}


void ServerHistory::save_upstream_sync_progress(const SyncProgress& progress)
{
    Array& us = m_acc->upstream_status;
    us.set(s_us_progress_download_server_version_iip,
           std::int_fast64_t(progress.download.server_version)); // Throws
    us.set(s_us_progress_download_client_version_iip,
           std::int_fast64_t(progress.download.last_integrated_client_version)); // Throws
    us.set(s_us_progress_latest_server_version_iip,
           std::int_fast64_t(progress.latest_server_version.version)); // Throws
    us.set(s_us_progress_latest_server_version_salt_iip,
           std::int_fast64_t(progress.latest_server_version.salt)); // Throws
    us.set(s_us_progress_upload_client_version_iip,
           std::int_fast64_t(progress.upload.client_version)); // Throws
    us.set(s_us_progress_upload_server_version_iip,
           std::int_fast64_t(progress.upload.last_integrated_server_version)); // Throws
}


auto ServerHistory::do_bootstrap_client_session(SaltedFileIdent client_file_ident, DownloadCursor download_progress,
                                                SaltedVersion server_version, ClientType client_type,
                                                UploadCursor& upload_progress, version_type& locked_server_version,
                                                Logger& logger) const noexcept -> BootstrapError
{
    TESSERA_ASSERT(is_direct_client(client_type));
    TESSERA_ASSERT(client_type != ClientType::legacy);

    // Validate `client_file_ident`
    if (!m_acc)
        return BootstrapError::bad_client_file_ident;
    {
        bool good =
            (client_file_ident.ident >= 1 && util::int_less_than(client_file_ident.ident, m_num_client_files));
        if (!good)
            return BootstrapError::bad_client_file_ident;
    }
    std::size_t client_file_index = std::size_t(client_file_ident.ident);
    {
        auto correct_salt = salt_type(m_acc->cf_ident_salts.get(client_file_index));
        bool good = (correct_salt != 0 && // Prevent (spoofed) match on special entries with no salt
                     client_file_ident.salt == correct_salt);
        if (!good)
            return BootstrapError::bad_client_file_ident_salt;
    }

    // Besides being superfluous, it is also a protocol violation if a client
    // asks to download from a point before the base of its reciprocal history.
    auto recip_hist_base_version = version_type(m_acc->cf_rh_base_versions.get(client_file_index));
    if (download_progress.server_version < recip_hist_base_version) {
        logger.debug("Bad download progress: %1 < %2", download_progress.server_version, recip_hist_base_version);
        return BootstrapError::bad_download_server_version;
    }

    // If the main history has been trimmed or compacted to a point beyond the
    // beginning of the reciprocal history, then the client file entry has
    // expired.
    //
    // NOTE: History trimming (removal of leading history entries) is currently
    // never done on server-side files.
    //
    // NOTE: For an overview of the in-place history compaction mechanism, see
    // ServerHistory::compact_history().
    std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(client_file_index);
    bool expired_due_to_compaction = (last_seen_timestamp == 0);
    if (is_rewritten_for_client(client_file_index, download_progress.server_version))
        expired_due_to_compaction = true;
    if (TESSERA_UNLIKELY(expired_due_to_compaction)) {
        logger.debug("Client expired because history has been compacted");
        return BootstrapError::client_file_expired;
    }

    // Validate `download_progress`
    version_type current_server_version = get_server_version();
    if (download_progress.server_version > current_server_version)
        return BootstrapError::bad_download_server_version;
    auto last_integrated_client_version = version_type(m_acc->cf_client_versions.get(client_file_index));
    if (download_progress.last_integrated_client_version > last_integrated_client_version)
        return BootstrapError::bad_download_client_version;

    // Validate `server_version`
    {
        bool good = (server_version.version >= download_progress.server_version &&
                     server_version.version <= current_server_version);
        if (!good)
            return BootstrapError::bad_server_version;
    }
    {
        // There is no salt for a version whose entry has been removed. No client
        // is at such a version, unless the file was replaced by another one.
        salt_type correct_salt = get_server_version_salt(server_version.version);
        bool good = (server_version.salt == correct_salt && (correct_salt != 0 || server_version.version == 0));
        if (!good)
            return BootstrapError::bad_server_version_salt;
    }

    // Validate client type
    {
        auto client_type_2 = ClientType(m_acc->cf_client_types.get(client_file_index));
        bool good = (client_type_2 == ClientType::legacy || client_type == client_type_2);
        if (!good)
            return BootstrapError::bad_client_type;
    }

    upload_progress.client_version = last_integrated_client_version;
    upload_progress.last_integrated_server_version = recip_hist_base_version;
    locked_server_version = version_type(m_acc->cf_locked_server_versions.get(client_file_index));
    return BootstrapError::no_error;
}


auto ServerHistory::bootstrap_client_session(SaltedFileIdent client_file_ident, DownloadCursor download_progress,
                                             SaltedVersion server_version, ClientType client_type,
                                             UploadCursor& upload_progress, version_type& locked_server_version,
                                             Logger& logger) const -> BootstrapError
{
    TransactionRef tr = m_db->start_read(); // Throws
    auto database_version = tr->get_version();
    const_cast<ServerHistory*>(this)->set_group(tr.get());
    ensure_updated(database_version); // Throws

    BootstrapError error = do_bootstrap_client_session(client_file_ident, download_progress, server_version,
                                                       client_type, upload_progress, locked_server_version, logger);
    return error;
}


bool ServerHistory::fetch_download_info(file_ident_type client_file_ident, DownloadCursor& download_progress,
                                        version_type end_version, UploadCursor& upload_progress,
                                        HistoryEntryHandler& handler,
                                        std::uint_fast64_t& cumulative_byte_size_current,
                                        std::uint_fast64_t& cumulative_byte_size_total,
                                        std::size_t accum_byte_size_soft_limit) const
{
    TESSERA_ASSERT(client_file_ident != 0);
    TESSERA_ASSERT(download_progress.server_version <= end_version);

    TransactionRef tr = m_db->start_read(); // Throws
    version_type database_version = tr->get_version();
    const_cast<ServerHistory*>(this)->set_group(tr.get());
    ensure_updated(database_version); // Throws

    std::size_t client_file_index = std::size_t(client_file_ident);
    {
        auto client_type = ClientType(m_acc->cf_client_types.get(client_file_index));
        TESSERA_ASSERT_RELEASE(is_direct_client(client_type));
        std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(client_file_index);
        bool expired = (last_seen_timestamp == 0);
        if (TESSERA_UNLIKELY(expired))
            return false;
    }

    std::size_t accum_byte_size = 0;
    DownloadCursor download_progress_2 = download_progress;

    std::vector<Changeset> changesets;
    std::vector<std::size_t> original_changeset_sizes;

    for (;;) {
        version_type begin_version = download_progress_2.server_version;
        HistoryEntry entry;
        version_type version = find_history_entry(client_file_ident, begin_version, end_version, entry,
                                                  download_progress_2.last_integrated_client_version);
        if (version == 0) {
            // End of history reached
            download_progress_2.server_version = end_version;
            break;
        }

        download_progress_2.server_version = version;

        entry.remote_version = download_progress_2.last_integrated_client_version;

        if (entry.origin_file_ident == 0)
            entry.origin_file_ident = m_local_file_ident;

        handler.handle(download_progress_2.server_version, entry, entry.changeset.size()); // Throws

        accum_byte_size += entry.changeset.size();

        if (accum_byte_size > accum_byte_size_soft_limit)
            break;
    }

    // Set cumulative byte sizes.
    std::int_fast64_t cumulative_byte_size_current_2 = 0;
    std::int_fast64_t cumulative_byte_size_total_2 = 0;
    if (std::size_t num_entries = count_entries_until(download_progress_2.server_version)) {
        cumulative_byte_size_current_2 = m_acc->sh_cumul_byte_sizes.get(num_entries - 1);
        TESSERA_ASSERT(cumulative_byte_size_current_2 >= 0);
    }
    if (m_history_size > 0) {
        std::size_t end_ndx = m_history_size - 1;
        cumulative_byte_size_total_2 = m_acc->sh_cumul_byte_sizes.get(end_ndx);
    }
    TESSERA_ASSERT(cumulative_byte_size_current_2 <= cumulative_byte_size_total_2);

    version_type upload_client_version = version_type(m_acc->cf_client_versions.get(client_file_index));
    version_type upload_server_version = version_type(m_acc->cf_rh_base_versions.get(client_file_index));

    download_progress = download_progress_2;
    cumulative_byte_size_current = std::uint_fast64_t(cumulative_byte_size_current_2);
    cumulative_byte_size_total = std::uint_fast64_t(cumulative_byte_size_total_2);
    upload_progress = UploadCursor{upload_client_version, upload_server_version};

    return true;
}


void ServerHistory::add_upstream_sync_status()
{
    TransactionRef tr = m_db->start_write(); // Throws
    version_type database_version = tr->get_version();
    ensure_updated(database_version); // Throws
    prepare_for_write();           // Throws

    TESSERA_ASSERT(!m_acc->upstream_status.is_attached());
    TESSERA_ASSERT(m_local_file_ident == g_root_node_file_ident);

    // An upstream status cannot be added to a file from which new client file
    // identifiers have already been allocated, since in a star topology server
    // cluster, all file identifiers must be allocated by the root node.
    static_assert(g_root_node_file_ident == 1, "");
    if (TESSERA_UNLIKELY(m_num_client_files > 2)) {
        throw util::runtime_error("database file has registered client file identifiers, "
                                  "so can no longer be associated with upstream server "
                                  "(star topology server cluster)");
    }

    bool context_flag_no = false;
    std::size_t size = s_upstream_status_size;
    m_acc->upstream_status.create(Array::type_Normal, context_flag_no, size); // Throws
    _impl::ShallowArrayDestroyGuard adg{&m_acc->upstream_status};
    m_acc->upstream_status.update_parent(); // Throws
    adg.release();                          // Ref ownership transferred to parent array
    tr->commit();                           // Throws
}

std::vector<sync::Changeset> ServerHistory::get_parsed_changesets(version_type begin, version_type end) const
{
    TransactionRef rt = m_db->start_read(); // Throws
    version_type database_version = rt->get_version();
    const_cast<ServerHistory*>(this)->set_group(rt.get());
    ensure_updated(database_version);

    TESSERA_ASSERT(begin > 0);
    if (end == version_type(-1)) {
        end = get_server_version() + 1;
    }
    TESSERA_ASSERT(begin <= end);

    std::vector<sync::Changeset> changesets;
    std::size_t begin_ndx = count_entries_until(begin - 1);
    std::size_t end_ndx = count_entries_until(end - 1);
    changesets.reserve(end_ndx - begin_ndx); // Throws
    for (std::size_t ndx = begin_ndx; ndx < end_ndx; ++ndx) {
        Changeset changeset;

        auto binary = ChunkedBinaryData{m_acc->sh_changesets, ndx};
        ChunkedBinaryInputStream stream{binary};
        parse_changeset(stream, changeset); // Throws

        // Add the attributes for the changeset.
        changeset.last_integrated_remote_version = m_acc->sh_client_versions.get(ndx);
        changeset.origin_file_ident = m_acc->sh_origin_files.get(ndx);
        changeset.origin_timestamp = m_acc->sh_timestamps.get(ndx);
        changeset.version = get_entry_version(ndx);
        changesets.emplace_back(std::move(changeset));
    }
    return changesets;
}


// It has one entry for each entry of the main history after the base version, as
// far as there have been any transformations.
class ServerHistory::ReciprocalHistory : private ArrayParent {
public:
    ReciprocalHistory(const ServerHistory& history, std::size_t remote_file_index)
        : m_history{history}
        , m_cf_recip_hist_refs{history.m_acc->cf_recip_hist_refs}
        , m_remote_file_index{remote_file_index}
        , m_base_version{version_type(history.m_acc->cf_rh_base_versions.get(remote_file_index))}
        , m_base_ndx{history.count_entries_until(m_base_version)}
    {
        auto& cf_recip_hist_refs = m_cf_recip_hist_refs;
        if (ref_type ref = to_ref(cf_recip_hist_refs.get(remote_file_index))) {
            init(ref);                     // Throws
            m_size = m_changesets->size(); // Relatively expensive
        }
    }

    std::size_t remote_file_index() const noexcept
    {
        return m_remote_file_index;
    }

    version_type base_version() const noexcept
    {
        return m_base_version;
    }

    std::size_t size() const noexcept
    {
        return m_size;
    }

    // Returns true iff the reciprocal history has been instantiated
    explicit operator bool() const noexcept
    {
        return bool(m_changesets);
    }

    void ensure_instantiated()
    {
        if (m_changesets)
            return;

        // Instantiate the reciprocal history
        Allocator& alloc = m_cf_recip_hist_refs.get_alloc();
        BinaryColumn recip_hist(alloc);
        recip_hist.create();
        auto ref = recip_hist.get_ref();
        DeepArrayRefDestroyGuard adg{ref, alloc};
        m_cf_recip_hist_refs.set(m_remote_file_index, ref); // Throws
        adg.release();                                      // Ref ownership transferred to parent array
        init(ref);                                          // Throws
    }

    // The reciprocal history must have been instantiated (see
    // ensure_instantiated()).
    bool get(version_type server_version, ChunkedBinaryData& transform) const noexcept
    {
        TESSERA_ASSERT(server_version > m_base_version);
        return get_by_ndx(m_history.get_entry_ndx(server_version) - m_base_ndx, transform);
    }

    bool get_by_ndx(std::size_t i, ChunkedBinaryData& transform) const noexcept
    {
        TESSERA_ASSERT(m_changesets);
        if (i < m_size) {
            ChunkedBinaryData transform_2{*m_changesets, i};
            if (!transform_2.is_null()) {
                transform = transform_2;
                return true;
            }
        }
        return false;
    }

    // The reciprocal history must have been instantiated (see
    // ensure_instantiated()).
    void set(version_type server_version, BinaryData transform)
    {
        TESSERA_ASSERT(m_changesets);
        TESSERA_ASSERT(server_version > m_base_version);
        std::size_t i = m_history.get_entry_ndx(server_version) - m_base_ndx;
        while (m_size <= i) {
            m_changesets->add({}); // Throws
            m_size++;
        }
        // FIXME: BinaryColumn::set() currently interprets BinaryData(0,0) as
        // null. It should probably be changed such that BinaryData(0,0) is
        // always interpreted as the empty string. For the purpose of setting
        // null values, BinaryColumn::set() should accept values of type
        // util::Optional<BinaryData>().
        BinaryData transform_2 = (transform.is_null() ? BinaryData{"", 0} : transform);
        m_changesets->set(i, transform_2); // Throws
    }

    // Requires that new_base_version > base_version()
    void trim(version_type new_base_version)
    {
        TESSERA_ASSERT(new_base_version > m_base_version);
        std::size_t new_base_ndx = m_history.count_entries_until(new_base_version);
        std::size_t n = new_base_ndx - m_base_ndx;
        m_base_version = new_base_version;
        m_base_ndx = new_base_ndx;
        if (n >= m_size) {
            if (m_changesets)
                m_changesets->clear(); // Throws
            m_size = 0;
            return;
        }
        TESSERA_ASSERT(m_changesets);
        for (std::size_t i = 0; i < n; ++i)
            m_changesets->erase(0); // Throws
        m_size -= n;
    }

    // Must be called when an entry is removed from the main history
    void on_history_entry_erased(std::size_t history_entry_ndx)
    {
        if (history_entry_ndx < m_base_ndx) {
            --m_base_ndx;
        }
        else if (history_entry_ndx - m_base_ndx < m_size) {
            m_changesets->erase(history_entry_ndx - m_base_ndx); // Throws
            --m_size;
        }
    }

    void update_child_ref(std::size_t child_ndx, ref_type new_ref) override final
    {
        m_cf_recip_hist_refs.set(child_ndx, new_ref); // Throws
    }

    ref_type get_child_ref(std::size_t child_ndx) const noexcept override final
    {
        return m_cf_recip_hist_refs.get(child_ndx);
    }

private:
    const ServerHistory& m_history;
    BPlusTree<ref_type>& m_cf_recip_hist_refs;
    const std::size_t m_remote_file_index;
    version_type m_base_version;
    // Number of entries in the main history up to the base version
    std::size_t m_base_ndx;
    std::size_t m_size = 0;
    util::Optional<BinaryColumn> m_changesets;

    void init(ref_type ref)
    {
        Allocator& alloc = m_cf_recip_hist_refs.get_alloc();
        m_changesets.emplace(alloc); // Throws
        m_changesets->init_from_ref(ref);
        m_changesets->set_parent(this, m_remote_file_index);
    }
};


class ServerHistory::TransformHistoryImpl : public TransformHistory {
public:
    TransformHistoryImpl(file_ident_type remote_file_ident, ServerHistory& history,
                         ReciprocalHistory& recip_hist) noexcept
        : m_remote_file_ident{remote_file_ident}
        , m_history{history}
        , m_recip_hist{recip_hist}
    {
    }

    version_type find_history_entry(version_type begin_version, version_type end_version,
                                    HistoryEntry& entry) const noexcept override final
    {
        return m_history.find_history_entry(m_remote_file_ident, begin_version, end_version, entry);
    }

    ChunkedBinaryData get_reciprocal_transform(version_type server_version,
                                               bool& is_compressed) const noexcept override final
    {
        is_compressed = false;
        ChunkedBinaryData transform;
        if (m_recip_hist.get(server_version, transform))
            return transform;
        HistoryEntry entry = m_history.get_history_entry(server_version);
        return entry.changeset;
    }

    void set_reciprocal_transform(version_type server_version, BinaryData transform) override final
    {
        m_recip_hist.set(server_version, transform); // Throws
    }

private:
    const file_ident_type m_remote_file_ident; // Zero for server
    ServerHistory& m_history;
    ReciprocalHistory& m_recip_hist;
};


bool ServerHistory::integrate_remote_changesets(file_ident_type remote_file_ident, UploadCursor upload_progress,
                                                version_type locked_server_version, const RemoteChangeset* changesets,
                                                std::size_t num_changesets, util::Logger& logger)
{
    std::size_t remote_file_index = std::size_t(remote_file_ident);
    TESSERA_ASSERT(remote_file_index < m_num_client_files);
    bool from_downstream = (remote_file_ident != 0);
    if (from_downstream) {
        auto client_type = ClientType(m_acc->cf_client_types.get(remote_file_index));
        TESSERA_ASSERT_RELEASE(is_direct_client(client_type));
        std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(remote_file_index);
        bool expired = (last_seen_timestamp == 0);
        TESSERA_ASSERT_RELEASE(!expired);
    }
    version_type orig_client_version = version_type(m_acc->cf_client_versions.get(remote_file_index));
    version_type recip_hist_base_version = version_type(m_acc->cf_rh_base_versions.get(remote_file_index));
    ReciprocalHistory recip_hist(*this, remote_file_index); // Throws

    {
        UploadCursor prev_upload_cursor = {orig_client_version, recip_hist_base_version};
        for (std::size_t i = 0; i < num_changesets; ++i) {
            // Note: remote_file_ident may be different from
            // changeset.origin_file_ident in a cluster setup.
            TESSERA_ASSERT(changesets[i].origin_file_ident > 0);
            UploadCursor upload_cursor = {changesets[i].remote_version, changesets[i].last_integrated_local_version};
            TESSERA_ASSERT(upload_cursor.client_version > prev_upload_cursor.client_version);
            TESSERA_ASSERT(are_mutually_consistent(upload_cursor, prev_upload_cursor));
            prev_upload_cursor = upload_cursor;
        }
    }

    if (num_changesets > 0) {
        recip_hist.ensure_instantiated(); // Throws

        // Parse the changesets
        std::vector<Changeset> parsed_transformed_changesets;
        parsed_transformed_changesets.resize(num_changesets);
        for (std::size_t i = 0; i < num_changesets; ++i)
            parse_remote_changeset(changesets[i], parsed_transformed_changesets[i]); // Throws

        // Transform the changesets
        version_type current_server_version = get_server_version();
        Group& group = *m_group;
        Transaction& transaction = dynamic_cast<Transaction&>(group);
        auto apply = [&](const Changeset* c) -> bool {
            TempShortCircuitReplication tdr{*this}; // Short-circuit while integrating changes
            InstructionApplier applier{transaction};
            applier.apply(*c);
            reset(); // Reset the instruction encoder
            return true;
        };
        // Merge with causally unrelated changesets, and resolve the
        // conflicts if there are any.
        TransformHistoryImpl transform_hist{remote_file_ident, *this, recip_hist};
        Transformer transformer;
        transformer.transform_remote_changesets(transform_hist, m_local_file_ident, current_server_version,
                                                parsed_transformed_changesets, apply, logger); // Throws

        for (std::size_t i = 0; i < num_changesets; ++i) {
            TESSERA_ASSERT(get_instruction_encoder().buffer().size() == 0);
            const Changeset& changeset = parsed_transformed_changesets[i];

            HistoryEntry entry;
            entry.origin_timestamp = changeset.origin_timestamp;
            entry.origin_file_ident = changeset.origin_file_ident;
            entry.remote_version = changeset.version;

            ChangesetEncoder::Buffer changeset_buffer;
            if (remove_asymmetric_instructions(parsed_transformed_changesets[i], group)) {
                // The changeset still holds the strings the removed
                // instructions interned -- a string primary key, a dictionary
                // key -- and encode_changeset() would send every one of them.
                ChangesetEncoder encoder;
                encoder.encode_single_without_unreferenced_strings(parsed_transformed_changesets[i]); // Throws
                changeset_buffer = encoder.release();
            }
            else {
                encode_changeset(parsed_transformed_changesets[i], changeset_buffer); // Throws
            }
            entry.changeset = BinaryData{changeset_buffer.data(), changeset_buffer.size()};

            add_sync_history_entry(entry); // Throws
        }
    }

    bool dirty = (num_changesets > 0);

    if (update_upload_progress(orig_client_version, recip_hist, upload_progress)) // Throws
        dirty = true;

    if (from_downstream) {
        version_type orig_version = version_type(m_acc->cf_locked_server_versions.get(remote_file_index));
        if (locked_server_version > orig_version) {
            m_acc->cf_locked_server_versions.set(remote_file_index,
                                                 std::int_fast64_t(locked_server_version)); // Throws
            dirty = true;
        }
    }

    if (from_downstream && dirty) {
        m_acc->cf_last_seen_timestamps.set(remote_file_index, m_context.server_history_get_time()); // Throws
        // From here on, the versions that it confirms are what counts, unless
        // it is still behind the compacted part of the history.
        auto confirmed_version = version_type(m_acc->cf_rh_base_versions.get(remote_file_index));
        if (m_acc->cf_read_versions.get(remote_file_index) != 0 &&
            !is_rewritten_for_client(remote_file_index, confirmed_version))
            m_acc->cf_read_versions.set(remote_file_index, 0); // Throws
    }

    return dirty;
}


bool ServerHistory::update_upload_progress(version_type orig_client_version, ReciprocalHistory& recip_hist,
                                           UploadCursor upload_progress)
{
    UploadCursor orig_upload_progress = {orig_client_version, recip_hist.base_version()};
    TESSERA_ASSERT(upload_progress.client_version >= orig_upload_progress.client_version);
    TESSERA_ASSERT(are_mutually_consistent(upload_progress, orig_upload_progress));
    std::size_t client_file_index = recip_hist.remote_file_index();
    bool update_client_version = (upload_progress.client_version > orig_upload_progress.client_version);
    if (update_client_version) {
        auto value_1 = std::int_fast64_t(upload_progress.client_version);
        m_acc->cf_client_versions.set(client_file_index, value_1); // Throws
        bool update_server_version =
            (upload_progress.last_integrated_server_version > orig_upload_progress.last_integrated_server_version);
        if (update_server_version) {
            recip_hist.trim(upload_progress.last_integrated_server_version); // Throws
            auto value_2 = std::int_fast64_t(upload_progress.last_integrated_server_version);
            m_acc->cf_rh_base_versions.set(client_file_index, value_2); // Throws
        }
        return true;
    }
    return false;
}


// Overriding member in Replication
void ServerHistory::initialize(DB& sg)
{
    TESSERA_ASSERT(!m_db);
    SyncReplication::initialize(sg); // Throws
    m_db = &sg;
}


// Overriding member in Replication
auto ServerHistory::get_history_type() const noexcept -> HistoryType
{
    return hist_SyncServer;
}


// Overriding member in Replication
int ServerHistory::get_history_schema_version() const noexcept
{
    return get_server_history_schema_version();
}


// Overriding member in Replication
bool ServerHistory::is_upgradable_history_schema(int stored_schema_version) const noexcept
{
    if (stored_schema_version >= 20) {
        return true;
    }
    return false;
}


// Overriding member in Replication
void ServerHistory::upgrade_history_schema(int stored_schema_version)
{
    // upgrade_history_schema() is called only when there is a need to upgrade
    // (`stored_schema_version < get_server_history_schema_version()`), and only
    // when is_upgradable_history_schema() returned true (`stored_schema_version
    // >= 1`).
    TESSERA_ASSERT(stored_schema_version < get_server_history_schema_version());
    TESSERA_ASSERT(stored_schema_version >= 1);
    int orig_schema_version = stored_schema_version;
    int schema_version = orig_schema_version;
    if (schema_version < 21) {
        migrate_to_schema_version_21(); // Throws
        schema_version = 21;
    }
    if (schema_version < 22) {
        migrate_to_schema_version_22(); // Throws
        schema_version = 22;
    }
    // NOTE: Future migration steps go here.

    TESSERA_ASSERT(schema_version == get_server_history_schema_version());

    // Record migration event
    record_current_schema_version(); // Throws

    // The steps above went around the accessors
    discard_accessors();
    update_from_parent(m_db->get_version_of_latest_snapshot()); // Throws
}


void ServerHistory::migrate_to_schema_version_21()
{
    using gf = _impl::GroupFriend;
    Allocator& alloc = gf::get_alloc(*m_group);
    ref_type ref = gf::get_history_ref(*m_group);
    TESSERA_ASSERT(ref != 0);
    Array root{alloc};
    gf::set_history_parent(*m_group, root);
    root.init_from_ref(ref);
    Array client_files{alloc};
    client_files.set_parent(&root, s_client_files_iip);
    client_files.init_from_parent();
    TESSERA_ASSERT_RELEASE(client_files.size() == 8);

    BPlusTree<int64_t> last_seen_timestamps{alloc};
    last_seen_timestamps.set_parent(&client_files, s_cf_last_seen_timestamps_iip);
    last_seen_timestamps.init_from_parent();
    std::size_t num_client_files = last_seen_timestamps.size();

    client_files.add(0); // Throws
    BPlusTree<int64_t> read_versions{alloc};
    read_versions.set_parent(&client_files, s_cf_read_versions_iip);
    read_versions.create(); // Throws

    // When a client was last seen is not known, so its time starts now
    std::int_fast64_t now = m_context.server_history_get_time();
    for (std::size_t i = 0; i < num_client_files; ++i) {
        if (last_seen_timestamps.get(i) != 0)
            last_seen_timestamps.set(i, now); // Throws
        read_versions.add(0);                 // Throws
    }
}


void ServerHistory::migrate_to_schema_version_22()
{
    using gf = _impl::GroupFriend;
    Allocator& alloc = gf::get_alloc(*m_group);
    ref_type ref = gf::get_history_ref(*m_group);
    TESSERA_ASSERT(ref != 0);
    Array root{alloc};
    gf::set_history_parent(*m_group, root);
    root.init_from_ref(ref);
    TESSERA_ASSERT_RELEASE(root.size() == 11);
    root.add(0); // Throws

    Array sync_history{alloc};
    sync_history.set_parent(&root, s_sync_history_iip);
    sync_history.init_from_parent();
    TESSERA_ASSERT_RELEASE(sync_history.size() == 6);
    sync_history.add(0); // Throws
    BPlusTree<int64_t> server_versions{alloc};
    server_versions.set_parent(&sync_history, s_sh_server_versions_iip);
    server_versions.create(); // Throws
}


// Overriding member in Replication
_impl::History* ServerHistory::_get_history_write()
{
    return this;
}

// Overriding member in Replication
std::unique_ptr<_impl::History> ServerHistory::_create_history_read()
{
    auto server_hist = std::make_unique<ServerHistory>(m_context); // Throws
    server_hist->initialize(*m_db);                                // Throws
    return std::unique_ptr<_impl::History>(server_hist.release());
}


// Overriding member in Replication
auto ServerHistory::prepare_changeset(const char* data, std::size_t size,
                                      version_type database_version) -> version_type
{
    ensure_updated(database_version);
    prepare_for_write(); // Throws

    bool nonempty_changeset_of_local_origin = (m_is_local_changeset && size != 0);

    if (nonempty_changeset_of_local_origin) {
        auto& buffer = get_instruction_encoder().buffer();
        BinaryData changeset{buffer.data(), buffer.size()};
        HistoryEntry entry;
        entry.origin_timestamp = sync::generate_changeset_timestamp();
        entry.origin_file_ident = 0; // Of local origin
        entry.remote_version = 0;    // Of local origin on server-side
        entry.changeset = changeset;

        add_sync_history_entry(entry); // Throws
    }

    // Add the standard ct changeset.
    // This is done for changes of both local and remote origin.
    BinaryData core_changeset{data, size};
    add_core_history_entry(core_changeset); // Thows

    return m_ct_base_version + m_ct_history_size; // New snapshot number
}


// Overriding member in _impl::History
void ServerHistory::update_from_parent(version_type database_version)
{
    using gf = _impl::GroupFriend;
    ref_type ref = gf::get_history_ref(*m_group);
    update_from_ref_and_version(ref, database_version); // Throws
}


// Overriding member in _impl::History
void ServerHistory::get_changesets(version_type begin_version, version_type end_version,
                                   BinaryIterator* iterators) const noexcept
{
    TESSERA_ASSERT(begin_version <= end_version);
    TESSERA_ASSERT(begin_version >= m_ct_base_version);
    TESSERA_ASSERT(end_version <= m_ct_base_version + m_ct_history_size);
    std::size_t n = to_size_t(end_version - begin_version);
    TESSERA_ASSERT(n == 0 || m_acc);
    std::size_t offset = to_size_t(begin_version - m_ct_base_version);
    for (std::size_t i = 0; i < n; ++i) {
        iterators[i] = BinaryIterator(&m_acc->ct_history, offset + i);
    }
}


// Overriding member in _impl::History
void ServerHistory::set_oldest_bound_version(version_type database_version)
{
    TESSERA_ASSERT(database_version >= m_version_of_oldest_bound_snapshot);
    if (database_version > m_version_of_oldest_bound_snapshot) {
        m_version_of_oldest_bound_snapshot = database_version;
        trim_cont_transact_history(); // Throws
    }
}


// Overriding member in _impl::History
void ServerHistory::verify() const
{
#ifdef TESSERA_DEBUG
    // The size of the continuous transactions history can only be zero when the
    // database is in the initial empty state where top-ref is null.
    version_type initial_database_version = 1;
    TESSERA_ASSERT(m_ct_history_size != 0 || m_ct_base_version == initial_database_version);

    if (!m_acc) {
        TESSERA_ASSERT(m_local_file_ident == g_root_node_file_ident);
        TESSERA_ASSERT(m_num_client_files == 0);
        TESSERA_ASSERT(m_history_size == 0);
        TESSERA_ASSERT(m_server_version_salt == 0);
        TESSERA_ASSERT(m_sparse_until_version == 0);
        TESSERA_ASSERT(m_num_sparse_entries == 0);
        TESSERA_ASSERT(m_ct_history_size == 0);
        return;
    }

    m_acc->root.verify();
    m_acc->client_files.verify();
    m_acc->sync_history.verify();
    if (m_acc->upstream_status.is_attached())
        m_acc->upstream_status.verify();
    if (m_acc->partial_sync.is_attached())
        m_acc->partial_sync.verify();
    m_acc->cf_ident_salts.verify();
    m_acc->cf_client_versions.verify();
    m_acc->cf_rh_base_versions.verify();
    m_acc->cf_recip_hist_refs.verify();
    m_acc->cf_proxy_files.verify();
    m_acc->cf_client_types.verify();
    m_acc->cf_last_seen_timestamps.verify();
    m_acc->cf_locked_server_versions.verify();
    m_acc->cf_read_versions.verify();
    m_acc->sh_version_salts.verify();
    m_acc->sh_origin_files.verify();
    m_acc->sh_client_versions.verify();
    m_acc->sh_timestamps.verify();
    m_acc->sh_changesets.verify();
    m_acc->sh_cumul_byte_sizes.verify();
    m_acc->sh_server_versions.verify();
    m_acc->ct_history.verify();

    TESSERA_ASSERT(m_acc->root.get_as_ref_or_tagged(s_history_base_version_iip).get_as_int() == 0);
    TESSERA_ASSERT(m_acc->root.get_as_ref_or_tagged(s_base_version_salt_iip).get_as_int() == 0);

    TESSERA_ASSERT(m_acc->cf_ident_salts.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_client_versions.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_rh_base_versions.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_recip_hist_refs.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_proxy_files.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_client_types.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_last_seen_timestamps.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_locked_server_versions.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_read_versions.size() == m_num_client_files);

    TESSERA_ASSERT(m_acc->sh_version_salts.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_origin_files.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_client_versions.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_timestamps.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_changesets.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_cumul_byte_sizes.size() == m_history_size);

    salt_type server_version_salt =
        (m_history_size == 0 ? 0 : salt_type(m_acc->sh_version_salts.get(m_history_size - 1)));
    TESSERA_ASSERT(m_server_version_salt == server_version_salt);

    TESSERA_ASSERT(m_local_file_ident > 0 && std::uint_fast64_t(m_local_file_ident) < m_num_client_files);

    // Check history entries
    std::int_fast64_t accum_byte_size = 0;
    // The sizes are corrected at the end of a compaction, so until then they
    // are those from before it, and say nothing about single entries.
    bool compaction_unfinished =
        (get_compacted_until_version() != 0 &&
         m_acc->root.get_as_ref_or_tagged(s_last_compaction_timestamp_iip).get_as_int() == 0);
    TESSERA_ASSERT(get_compacted_until_version() <= get_server_version());
    TESSERA_ASSERT(m_sparse_until_version ==
                   version_type(m_acc->root.get_as_ref_or_tagged(s_sparse_until_version_iip).get_as_int()));
    TESSERA_ASSERT(m_sparse_until_version <= get_compacted_until_version());
    TESSERA_ASSERT(m_num_sparse_entries == m_acc->sh_server_versions.size());
    TESSERA_ASSERT(m_num_sparse_entries <= m_history_size);
    for (std::size_t i = 0; i < m_num_sparse_entries; ++i) {
        TESSERA_ASSERT(get_entry_version(i) > (i == 0 ? 0 : get_entry_version(i - 1)));
        TESSERA_ASSERT(get_entry_version(i) <= m_sparse_until_version);
    }
    struct ClientFile {
        version_type last_integrated_client_version;
    };
    std::unordered_map<file_ident_type, ClientFile> client_files;
    for (std::size_t i = 0; i < m_history_size; ++i) {
        auto salt = m_acc->sh_version_salts.get(i);
        TESSERA_ASSERT(salt > 0 && salt <= 0x0'7FFF'FFFF'FFFF'FFFF);
        file_ident_type origin_file_ident = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(m_acc->sh_origin_files.get(i), origin_file_ident));
        TESSERA_ASSERT(origin_file_ident != m_local_file_ident);
        std::size_t origin_file_index = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(origin_file_ident, origin_file_index));
        TESSERA_ASSERT(origin_file_index < m_num_client_files);
        version_type client_version = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(m_acc->sh_client_versions.get(i), client_version));
        bool of_local_origin = (origin_file_ident == 0);
        if (of_local_origin) {
            TESSERA_ASSERT(client_version == 0);
        }
        else {
            file_ident_type client_file_ident = 0;
            bool from_reference_file = (origin_file_ident == m_local_file_ident);
            if (!from_reference_file) {
                auto client_type = m_acc->cf_client_types.get(origin_file_index);
                bool good_client_type = false;
                switch (ClientType(client_type)) {
                    case ClientType::upstream:
                        good_client_type = true;
                        break;
                    case ClientType::indirect: {
                        auto proxy_file = m_acc->cf_proxy_files.get(origin_file_index);
                        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(proxy_file, client_file_ident));
                        good_client_type = true;
                        break;
                    }
                    case ClientType::self:
                        break;
                    case ClientType::legacy:
                    case ClientType::regular:
                    case ClientType::subserver:
                        client_file_ident = origin_file_ident;
                        good_client_type = true;
                        break;
                }
                TESSERA_ASSERT(good_client_type);
            }
            ClientFile& client_file = client_files[client_file_ident];
            if (from_reference_file) {
                TESSERA_ASSERT(client_version >= client_file.last_integrated_client_version);
            }
            else {
                TESSERA_ASSERT(client_version > client_file.last_integrated_client_version);
            }
            client_file.last_integrated_client_version = client_version;
        }

        std::size_t changeset_size = ChunkedBinaryData(m_acc->sh_changesets, i).size();
        accum_byte_size += changeset_size;
        TESSERA_ASSERT(compaction_unfinished || m_acc->sh_cumul_byte_sizes.get(i) == accum_byte_size);
    }

    // Check client file entries
    version_type current_server_version = get_server_version();
    TESSERA_ASSERT(m_num_client_files >= 2);
    bool found_self = false;
    for (std::size_t i = 0; i < m_num_client_files; ++i) {
        file_ident_type client_file_ident = file_ident_type(i);
        auto j = client_files.find(client_file_ident);
        ClientFile* client_file = (j == client_files.end() ? nullptr : &j->second);
        version_type last_integrated_client_version = 0;
        if (client_file)
            last_integrated_client_version = client_file->last_integrated_client_version;
        auto ident_salt = m_acc->cf_ident_salts.get(i);
        auto client_version = m_acc->cf_client_versions.get(i);
        auto rh_base_version = m_acc->cf_rh_base_versions.get(i);
        auto recip_hist_ref = m_acc->cf_recip_hist_refs.get(i);
        auto proxy_file = m_acc->cf_proxy_files.get(i);
        auto client_type = m_acc->cf_client_types.get(i);
        auto last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(i);
        auto locked_server_version = m_acc->cf_locked_server_versions.get(i);
        version_type client_version_2 = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(client_version, client_version_2));
        file_ident_type proxy_file_2 = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(proxy_file, proxy_file_2));
        version_type locked_server_version_2 = 0;
        TESSERA_ASSERT(!util::int_cast_with_overflow_detect(locked_server_version, locked_server_version_2));
        if (client_file_ident == 0) {
            // Special entry
            TESSERA_ASSERT(ident_salt == 0);
            TESSERA_ASSERT(proxy_file_2 == 0);
            TESSERA_ASSERT(client_type == 0);
            TESSERA_ASSERT(last_seen_timestamp == 0);
            TESSERA_ASSERT(locked_server_version_2 == 0);
            // Upstream server
            TESSERA_ASSERT(client_version_2 >= last_integrated_client_version);
        }
        else if (client_file_ident == g_root_node_file_ident) {
            // Root node's entry
            TESSERA_ASSERT(ident_salt == 0);
            TESSERA_ASSERT(client_version_2 == 0);
            TESSERA_ASSERT(rh_base_version == 0);
            TESSERA_ASSERT(recip_hist_ref == 0);
            TESSERA_ASSERT(proxy_file_2 == 0);
            TESSERA_ASSERT(client_type == 0);
            TESSERA_ASSERT(last_seen_timestamp == 0);
            TESSERA_ASSERT(locked_server_version_2 == 0);
            TESSERA_ASSERT(!client_file);
            if (m_local_file_ident == g_root_node_file_ident)
                found_self = true;
        }
        else if (client_file_ident == m_local_file_ident) {
            // Entry representing the database file itself
            TESSERA_ASSERT(ident_salt == 0);
            TESSERA_ASSERT(client_version_2 == 0);
            TESSERA_ASSERT(rh_base_version == 0);
            TESSERA_ASSERT(recip_hist_ref == 0);
            TESSERA_ASSERT(proxy_file_2 == 0);
            TESSERA_ASSERT(client_type == int(ClientType::self));
            TESSERA_ASSERT(last_seen_timestamp == 0);
            TESSERA_ASSERT(locked_server_version_2 == 0);
            TESSERA_ASSERT(!client_file);
            found_self = true;
        }
        else if (ident_salt == 0) {
            if (proxy_file_2 == 0) {
                // This entry represents a file reachable via the upstream
                // server.
                TESSERA_ASSERT(client_version_2 == 0);
                TESSERA_ASSERT(rh_base_version == 0);
                TESSERA_ASSERT(recip_hist_ref == 0);
                TESSERA_ASSERT(client_type == int(ClientType::upstream));
                TESSERA_ASSERT(last_seen_timestamp == 0);
                TESSERA_ASSERT(locked_server_version_2 == 0);
                TESSERA_ASSERT(!client_file);
            }
            else {
                // This entry represents a client of a direct client, such as
                // client of a partial view, or a client of a subserver.
                TESSERA_ASSERT(client_version_2 == 0);
                TESSERA_ASSERT(rh_base_version == 0);
                TESSERA_ASSERT(recip_hist_ref == 0);
                TESSERA_ASSERT(client_type == int(ClientType::indirect));
                TESSERA_ASSERT(last_seen_timestamp == 0);
                TESSERA_ASSERT(locked_server_version_2 == 0);
                TESSERA_ASSERT(is_valid_proxy_file_ident(proxy_file_2));
                TESSERA_ASSERT(!client_file);
            }
        }
        else {
            // This entry represents a direct client, which can be a regular
            // client, a subserver, or a partial view.
            bool expired = (last_seen_timestamp == 0);
            TESSERA_ASSERT(ident_salt > 0 && ident_salt <= 0x0'7FFF'FFFF'FFFF'FFFF);
            TESSERA_ASSERT(client_version_2 >= last_integrated_client_version);
            TESSERA_ASSERT(!expired || (recip_hist_ref == 0));
            TESSERA_ASSERT(proxy_file_2 == 0);
            TESSERA_ASSERT(is_direct_client(ClientType(client_type)));
            TESSERA_ASSERT(locked_server_version_2 <= current_server_version);
        }
    }
    TESSERA_ASSERT(found_self);

    TESSERA_ASSERT(m_ct_history_size >= 1); // See comment above
    TESSERA_ASSERT(m_acc->ct_history.size() == m_ct_history_size);
#endif // TESSERA_DEBUG
}

void ServerHistory::discard_accessors() const noexcept
{
    m_acc = util::none;
}


class ServerHistory::DiscardAccessorsGuard {
public:
    DiscardAccessorsGuard(const ServerHistory& sh) noexcept
        : m_server_history{&sh}
    {
    }
    ~DiscardAccessorsGuard() noexcept
    {
        if (TESSERA_UNLIKELY(m_server_history))
            m_server_history->discard_accessors();
    }
    void release() noexcept
    {
        m_server_history = nullptr;
    }

private:
    const ServerHistory* m_server_history;
};


// Overriding member in _impl::History
void ServerHistory::update_from_ref_and_version(ref_type ref, version_type database_version)
{
    if (ref == 0) {
        // No history schema yet
        m_local_file_ident = g_root_node_file_ident;
        m_num_client_files = 0;
        m_sparse_until_version = 0;
        m_num_sparse_entries = 0;
        m_history_size = 0;
        m_server_version_salt = 0;
        m_ct_base_version = database_version;
        m_ct_history_size = 0;
        discard_accessors();
        return;
    }
    if (TESSERA_LIKELY(m_acc)) {
        m_acc->init_from_ref(ref); // Throws
    }
    else {
        Allocator& alloc = _impl::GroupFriend::get_alloc(*m_group);
        m_acc.emplace(alloc);
        DiscardAccessorsGuard dag{*this};
        m_acc->init_from_ref(ref);
        _impl::GroupFriend::set_history_parent(*m_group, m_acc->root);

        if (m_acc->upstream_status.is_attached()) {
            TESSERA_ASSERT(m_acc->upstream_status.size() == s_upstream_status_size);
        }
        if (m_acc->partial_sync.is_attached()) {
            TESSERA_ASSERT(m_acc->partial_sync.size() == s_partial_sync_size);
        }
        dag.release();
    }

    if (m_acc->upstream_status.is_attached()) {
        file_ident_type file_ident = m_group->get_sync_file_id();
        m_local_file_ident = (file_ident == 0 ? g_root_node_file_ident : file_ident);
    }
    else {
        m_local_file_ident = g_root_node_file_ident;
    }

    m_num_client_files = m_acc->cf_ident_salts.size();
    TESSERA_ASSERT(m_acc->cf_client_versions.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_rh_base_versions.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_recip_hist_refs.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_proxy_files.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_client_types.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_last_seen_timestamps.size() == m_num_client_files);
    TESSERA_ASSERT(m_acc->cf_locked_server_versions.size() == m_num_client_files);
    TESSERA_ASSERT(!m_acc->cf_read_versions.is_attached() || m_acc->cf_read_versions.size() == m_num_client_files);

    if (m_acc->sh_server_versions.is_attached()) {
        m_sparse_until_version =
            version_type(m_acc->root.get_as_ref_or_tagged(s_sparse_until_version_iip).get_as_int());
        m_num_sparse_entries = m_acc->sh_server_versions.size();
    }
    else {
        m_sparse_until_version = 0;
        m_num_sparse_entries = 0;
    }
    m_history_size = m_acc->sh_changesets.size();
    TESSERA_ASSERT(m_acc->sh_version_salts.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_origin_files.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_client_versions.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_timestamps.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_cumul_byte_sizes.size() == m_history_size);

    m_server_version_salt = (m_history_size > 0 ? salt_type(m_acc->sh_version_salts.get(m_history_size - 1)) : 0);

    m_ct_history_size = m_acc->ct_history.size();
    m_ct_base_version = database_version - m_ct_history_size;
}


void ServerHistory::Accessors::init_from_ref(ref_type ref)
{
    root.init_from_ref(ref);
    client_files.init_from_parent();
    sync_history.init_from_parent();

    {
        ref_type ref_2 = upstream_status.get_ref_from_parent();
        if (ref_2 != 0) {
            upstream_status.init_from_ref(ref_2);
        }
        else {
            upstream_status.detach();
        }
    }

    cf_ident_salts.init_from_parent();            // Throws
    cf_client_versions.init_from_parent();        // Throws
    cf_rh_base_versions.init_from_parent();       // Throws
    cf_recip_hist_refs.init_from_parent();        // Throws
    cf_proxy_files.init_from_parent();            // Throws
    cf_client_types.init_from_parent();           // Throws
    cf_last_seen_timestamps.init_from_parent();   // Throws
    cf_locked_server_versions.init_from_parent(); // Throws
    // The column is missing until the file has been migrated to schema version 21
    if (client_files.size() > s_cf_read_versions_iip)
        cf_read_versions.init_from_parent();      // Throws
    sh_version_salts.init_from_parent();          // Throws
    sh_origin_files.init_from_parent();           // Throws
    sh_client_versions.init_from_parent();        // Throws
    sh_timestamps.init_from_parent();             // Throws
    sh_changesets.init_from_parent();             // Throws
    sh_cumul_byte_sizes.init_from_parent();       // Throws
    // The column is missing until the file has been migrated to schema version 22
    if (sync_history.size() > s_sh_server_versions_iip)
        sh_server_versions.init_from_parent();    // Throws
    ct_history.init_from_parent();                // Throws

    // Note: If anything throws above, then accessors will be left in an
    // undefined state. However, all IntegerBpTree accessors will still have
    // a root array, and all optional BinaryColumn accessors will still
    // exist, so it will be safe to call update_from_ref() again.
}


void ServerHistory::create_empty_history()
{
    using gf = _impl::GroupFriend;

    TESSERA_ASSERT(m_local_file_ident == g_root_node_file_ident);
    TESSERA_ASSERT(m_num_client_files == 0);
    TESSERA_ASSERT(m_sparse_until_version == 0);
    TESSERA_ASSERT(m_history_size == 0);
    TESSERA_ASSERT(m_server_version_salt == 0);
    TESSERA_ASSERT(m_ct_history_size == 0);
    TESSERA_ASSERT(!m_acc);
    Allocator& alloc = m_db->get_alloc();
    m_acc.emplace(alloc);
    DiscardAccessorsGuard dag{*this};
    gf::prepare_history_parent(*m_group, m_acc->root, Replication::hist_SyncServer,
                               get_server_history_schema_version(), m_local_file_ident); // Throws
    m_acc->create();                                                                     // Throws
    dag.release();

    // Add the special client file entry (index = 0), and the root servers entry
    // (index = 1).
    static_assert(g_root_node_file_ident == 1, "");
    TESSERA_ASSERT(m_num_client_files == 0);
    for (int i = 0; i < 2; ++i) {
        m_acc->cf_ident_salts.insert(tessera::npos, 0);            // Throws
        m_acc->cf_client_versions.insert(tessera::npos, 0);        // Throws
        m_acc->cf_rh_base_versions.insert(tessera::npos, 0);       // Throws
        m_acc->cf_recip_hist_refs.insert(tessera::npos, 0);        // Throws
        m_acc->cf_proxy_files.insert(tessera::npos, 0);            // Throws
        m_acc->cf_client_types.insert(tessera::npos, 0);           // Throws
        m_acc->cf_last_seen_timestamps.insert(tessera::npos, 0);   // Throws
        m_acc->cf_locked_server_versions.insert(tessera::npos, 0); // Throws
        m_acc->cf_read_versions.insert(tessera::npos, 0);          // Throws
        ++m_num_client_files;
    }
}

void ServerHistory::Accessors::create()
{
    // Note: `Array::create()` does *NOT* call `Node::update_parent()`, while
    // `BPlusTree<T>::create()` *DOES* update its parent in an exception-safe
    // way. This means that we need destruction guards for arrays, but not
    // BPlusTrees/BinaryColumns.

    // Note: The arrays `upstream_status` and `partial_sync` are created
    // on-demand instead of here.

    bool context_flag_no = false;
    root.create(Array::type_HasRefs, context_flag_no, s_root_size); // Throws
    _impl::DeepArrayDestroyGuard destroy_guard(&root);

    client_files.create(Array::type_HasRefs, context_flag_no, s_client_files_size); // Throws
    client_files.update_parent();                                                   // Throws

    sync_history.create(Array::type_HasRefs, context_flag_no, s_sync_history_size); // Throws
    sync_history.update_parent();                                                   // Throws

    schema_versions.create(Array::type_HasRefs, context_flag_no, s_schema_versions_size); // Throws
    schema_versions.update_parent();
    Allocator& alloc = schema_versions.get_alloc();
    for (int i = 0; i < s_schema_versions_size; i++) {
        MemRef mem = Array::create_empty_array(Array::type_Normal, context_flag_no, alloc);
        ref_type ref = mem.get_ref();
        schema_versions.set_as_ref(i, ref);
    }

    cf_ident_salts.create();            // Throws
    cf_client_versions.create();        // Throws
    cf_rh_base_versions.create();       // Throws
    cf_recip_hist_refs.create();        // Throws
    cf_proxy_files.create();            // Throws
    cf_client_types.create();           // Throws
    cf_last_seen_timestamps.create();   // Throws
    cf_locked_server_versions.create(); // Throws
    cf_read_versions.create();          // Throws

    sh_version_salts.create();    // Throws
    sh_origin_files.create();     // Throws
    sh_client_versions.create();  // Throws
    sh_timestamps.create();       // Throws
    sh_changesets.create();       // Throws
    sh_cumul_byte_sizes.create(); // Throws
    sh_server_versions.create();  // Throws

    ct_history.create(); // Throws

    destroy_guard.release();
    root.update_parent(); // Throws
}


auto ServerHistory::get_server_version_salt(version_type server_version) const noexcept -> salt_type
{
    TESSERA_ASSERT(server_version <= get_server_version());
    std::size_t num_entries = count_entries_until(server_version);
    if (num_entries == 0 || get_entry_version(num_entries - 1) != server_version)
        return 0;
    return salt_type(m_acc->sh_version_salts.get(num_entries - 1));
}


std::size_t ServerHistory::count_entries_until(version_type server_version) const noexcept
{
    TESSERA_ASSERT(server_version <= get_server_version());
    if (server_version >= m_sparse_until_version)
        return m_num_sparse_entries + to_size_t(server_version - m_sparse_until_version);
    std::size_t begin = 0, end = m_num_sparse_entries;
    while (begin < end) {
        std::size_t mid = begin + (end - begin) / 2;
        if (version_type(m_acc->sh_server_versions.get(mid)) <= server_version)
            begin = mid + 1;
        else
            end = mid;
    }
    return begin;
}


std::size_t ServerHistory::get_entry_ndx(version_type server_version) const noexcept
{
    std::size_t num_entries = count_entries_until(server_version);
    TESSERA_ASSERT_RELEASE(num_entries != 0 && get_entry_version(num_entries - 1) == server_version);
    return num_entries - 1;
}


bool ServerHistory::is_valid_proxy_file_ident(file_ident_type file_ident) const noexcept
{
    static_assert(g_root_node_file_ident == 1, "");
    TESSERA_ASSERT(file_ident >= 2);
    TESSERA_ASSERT(std::uint_fast64_t(file_ident) < m_num_client_files);
    std::size_t i = std::size_t(file_ident);
    auto client_type = m_acc->cf_client_types.get(i);
    return is_direct_client(ClientType(client_type));
}


void ServerHistory::add_core_history_entry(BinaryData changeset)
{
    TESSERA_ASSERT(m_acc->ct_history.size() == m_ct_history_size);

    if (changeset.is_null())
        changeset = BinaryData("", 0);

    m_acc->ct_history.add(changeset); // Throws
    ++m_ct_history_size;
}


void ServerHistory::add_sync_history_entry(const HistoryEntry& entry)
{
    TESSERA_ASSERT(m_acc->sh_version_salts.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_origin_files.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_client_versions.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_timestamps.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_changesets.size() == m_history_size);
    TESSERA_ASSERT(m_acc->sh_cumul_byte_sizes.size() == m_history_size);

    std::int_fast64_t client_file = std::int_fast64_t(entry.origin_file_ident);
    std::int_fast64_t client_version = std::int_fast64_t(entry.remote_version);
    std::int_fast64_t timestamp = std::int_fast64_t(entry.origin_timestamp);

    // FIXME: BinaryColumn::set() currently interprets BinaryData(0,0) as
    // null. It should probably be changed such that BinaryData(0,0) is
    // always interpreted as the empty string. For the purpose of setting
    // null values, BinaryColumn::set() should accept values of type
    // Optional<BinaryData>().
    BinaryData changeset("", 0);
    if (!entry.changeset.is_null())
        changeset = entry.changeset.get_first_chunk();

    m_acc->sh_version_salts.insert(tessera::npos, m_salt_for_new_server_versions); // Throws
    m_acc->sh_origin_files.insert(tessera::npos, client_file);                     // Throws
    m_acc->sh_client_versions.insert(tessera::npos, client_version);               // Throws
    m_acc->sh_timestamps.insert(tessera::npos, timestamp);                         // Throws
    m_acc->sh_changesets.add(changeset);                                         // Throws

    // Update the cumulative byte size.
    std::int_fast64_t previous_history_byte_size =
        (m_history_size == 0 ? 0 : m_acc->sh_cumul_byte_sizes.get(m_history_size - 1));
    std::int_fast64_t history_byte_size = previous_history_byte_size + changeset.size();
    m_acc->sh_cumul_byte_sizes.insert(tessera::npos, history_byte_size);

    ++m_history_size;
    m_server_version_salt = m_salt_for_new_server_versions;
}


void ServerHistory::trim_cont_transact_history()
{
    TESSERA_ASSERT(m_acc->ct_history.size() == m_ct_history_size);

    // `m_version_of_oldest_bound_snapshot` is not updated by transactions
    // occuring through other DB objects than the one associated with
    // this history object. For that reason, it can sometimes happen that it
    // precedes the beginning of the history, even though it seems
    // nonsensical. It would happen if the history was already trimmed via one
    // of the other DB objects. In such a case, no trimming can be done
    // yet.
    if (m_version_of_oldest_bound_snapshot > m_ct_base_version) {
        std::size_t num_entries_to_erase = std::size_t(m_version_of_oldest_bound_snapshot - m_ct_base_version);
        // The new changeset is always added before
        // set_oldest_bound_version() is called. Therefore, the trimming
        // operation can never leave the history empty.
        TESSERA_ASSERT(num_entries_to_erase < m_ct_history_size);
        for (std::size_t i = 0; i < num_entries_to_erase; ++i) {
            std::size_t j = num_entries_to_erase - i - 1;
            m_acc->ct_history.erase(j);
        }
        m_ct_base_version += num_entries_to_erase;
        m_ct_history_size -= num_entries_to_erase;
    }
}


std::int_fast64_t ServerHistory::Context::server_history_get_time() noexcept
{
    return std::int_fast64_t(std::time(nullptr));
}


auto ServerHistory::get_compacted_until_version() const noexcept -> version_type
{
    return version_type(m_acc->root.get_as_ref_or_tagged(s_compacted_until_version_iip).get_as_int());
}


// The client never needs history up to this version again.
auto ServerHistory::get_history_confirmed_by_client(std::size_t client_file_index) const noexcept -> version_type
{
    auto confirmed_version = version_type(m_acc->cf_rh_base_versions.get(client_file_index));
    // Zero means that the client does not use this
    auto locked_server_version = version_type(m_acc->cf_locked_server_versions.get(client_file_index));
    if (locked_server_version != 0)
        confirmed_version = std::min(confirmed_version, locked_server_version);
    // A client that is not allowed to upload never confirms anything
    auto read_version = version_type(m_acc->cf_read_versions.get(client_file_index));
    return std::max(confirmed_version, read_version);
}


bool ServerHistory::is_client_active(std::size_t client_file_index, const CompactionParams& params,
                                     std::int_fast64_t now) const noexcept
{
    if (!params.retention_seconds)
        return true;
    std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(client_file_index);
    return now - last_seen_timestamp < *params.retention_seconds;
}


// Whether the client is at a version that was compacted because of its
// `read_version`, and so may have been compacted after the client read it. It
// happens if the client was given permission to upload changes it had made
// before, or if its file was replaced by an older copy.
//
// Any other client that is not expired either has confirmed every compacted
// version, or was registered after the compaction, which cannot go further until
// that client has confirmed the versions.
bool ServerHistory::is_rewritten_for_client(std::size_t client_file_index, version_type version) const noexcept
{
    auto read_version = version_type(m_acc->cf_read_versions.get(client_file_index));
    return version < std::min(read_version, get_compacted_until_version());
}


auto ServerHistory::find_compaction_limit(const CompactionParams& params,
                                          std::int_fast64_t now) const noexcept -> version_type
{
    version_type limit = get_server_version();
    for (std::size_t i = 0; i < m_num_client_files; ++i) {
        if (m_acc->cf_last_seen_timestamps.get(i) == 0)
            continue; // Expired, or not a direct client
        version_type confirmed_version = get_history_confirmed_by_client(i);
        if (confirmed_version < limit && is_client_active(i, params, now))
            limit = confirmed_version;
    }
    return limit;
}


bool ServerHistory::record_client_accesses(const std::vector<ClientAccess>& accesses,
                                           std::int_fast64_t granularity_seconds, VersionInfo& version_info)
{
    TransactionRef tr = m_db->start_write(); // Throws
    version_type database_version = tr->get_version();
    ensure_updated(database_version); // Throws
    prepare_for_write();           // Throws

    bool dirty = false;
    std::int_fast64_t now = m_context.server_history_get_time();
    for (const ClientAccess& access : accesses) {
        std::size_t i = std::size_t(access.client_file_ident);
        TESSERA_ASSERT(i < m_num_client_files);
        std::int_fast64_t last_seen_timestamp = m_acc->cf_last_seen_timestamps.get(i);
        bool expired = (last_seen_timestamp == 0);
        if (expired)
            continue;
        if (now - last_seen_timestamp > granularity_seconds) {
            m_acc->cf_last_seen_timestamps.set(i, now); // Throws
            dirty = true;
        }
        if (access.read_version > get_history_confirmed_by_client(i)) {
            m_acc->cf_read_versions.set(i, std::int_fast64_t(access.read_version)); // Throws
            dirty = true;
        }
    }
    if (!dirty)
        return false;

    version_info.database_version = tr->commit(); // Throws
    version_info.sync_version = get_salted_server_version();
    return true;
}


auto ServerHistory::compact_history(CompactionState& state, const CompactionParams& params, VersionInfo& version_info,
                                    util::Logger& logger) -> CompactionResult
{
    TransactionRef tr = m_db->start_write(); // Throws
    version_type database_version = tr->get_version();
    ensure_updated(database_version); // Throws
    prepare_for_write();           // Throws

    // Not supported in a star topology server cluster
    if (m_acc->upstream_status.is_attached())
        return CompactionResult::nothing_to_do;

    bool proceed = (state.in_progress() ? continue_compaction(state, params, logger)
                                        : begin_compaction(state, params, logger)); // Throws
    if (!proceed)
        return CompactionResult::nothing_to_do;

    version_info.database_version = tr->commit(); // Throws
    version_info.sync_version = get_salted_server_version();
    return (state.in_progress() ? CompactionResult::in_progress : CompactionResult::complete);
}


// The clients that are left behind have to be marked before the history they need
// is changed.
void ServerHistory::expire_clients_behind(version_type limit, const CompactionParams& params, std::int_fast64_t now,
                                          util::Logger& logger)
{
    Allocator& alloc = m_acc->root.get_alloc();
    for (std::size_t i = 0; i < m_num_client_files; ++i) {
        if (m_acc->cf_last_seen_timestamps.get(i) == 0 || get_history_confirmed_by_client(i) >= limit)
            continue;
        TESSERA_ASSERT_RELEASE(!is_client_active(i, params, now));
        logger.info("Client file %1 expired: It needs history after version %2, and was last seen at %3", i,
                    get_history_confirmed_by_client(i), m_acc->cf_last_seen_timestamps.get(i)); // Throws
        m_acc->cf_last_seen_timestamps.set(i, 0);                                               // Throws
        if (ref_type ref = to_ref(m_acc->cf_recip_hist_refs.get(i))) {
            m_acc->cf_recip_hist_refs.set(i, 0); // Throws
            Array::destroy_deep(ref, alloc);
        }
    }
}


bool ServerHistory::begin_compaction(CompactionState& state, const CompactionParams& params, util::Logger& logger)
{
    version_type compacted_until_version = get_compacted_until_version();
    version_type current_version = get_server_version();

    // An empty changeset takes up space too
    const std::uint_fast64_t entry_overhead = 40;
    auto get_size = [&](version_type begin, version_type end) -> std::uint_fast64_t {
        auto cumul_byte_size = [&](version_type version) {
            std::size_t num_entries = count_entries_until(version);
            return num_entries == 0 ? 0 : m_acc->sh_cumul_byte_sizes.get(num_entries - 1);
        };
        return std::uint_fast64_t(cumul_byte_size(end) - cumul_byte_size(begin)) +
               entry_overhead * (count_entries_until(end) - count_entries_until(begin));
    };

    // Versions before 1.1.0 left the empty entries
    bool unfinished = (compacted_until_version != 0 &&
                       (m_acc->root.get_as_ref_or_tagged(s_last_compaction_timestamp_iip).get_as_int() == 0 ||
                        m_sparse_until_version < compacted_until_version));

    // Each compaction reads the whole history, so the time it takes is in
    // proportion to the writes only if there is less and less often one as the
    // history gets longer.
    std::uint_fast64_t min_size = 0;
    if (!unfinished) {
        min_size = std::max<std::uint_fast64_t>(params.min_size, get_size(0, compacted_until_version) / 2);
        // Avoid looking at every client when there cannot be enough
        if (current_version == compacted_until_version ||
            get_size(compacted_until_version, current_version) < min_size)
            return false;
    }

    // The time may pass the end of a client's retention period at any moment, so
    // look at it only once.
    std::int_fast64_t now = m_context.server_history_get_time();
    version_type limit = find_compaction_limit(params, now);
    if (limit < compacted_until_version)
        return false;
    if (!unfinished && (limit == compacted_until_version || get_size(compacted_until_version, limit) < min_size))
        return false;

    expire_clients_behind(limit, params, now, logger); // Throws

    m_acc->root.set(s_compacted_until_version_iip, RefOrTagged::make_tagged(limit)); // Throws
    m_acc->root.set(s_last_compaction_timestamp_iip, RefOrTagged::make_tagged(0));   // Throws

    state.m_limit = limit;
    state.m_position = count_entries_until(limit);
    state.m_num_entries_before = state.m_position;
    state.m_size_before = get_size(0, limit) - entry_overhead * state.m_num_entries_before;
    state.m_compactor = ChangesetCompactor{params.max_tracked};                        // Throws
    logger.debug("Compacting history up to version %1 of %2", limit, current_version); // Throws
    return true;
}


bool ServerHistory::continue_compaction(CompactionState& state, const CompactionParams& params, util::Logger& logger)
{
    TESSERA_ASSERT_RELEASE(state.m_limit == get_compacted_until_version());

    bool changes_history = (state.m_position != 0 || m_sparse_until_version < state.m_limit ||
                            state.m_num_entries_done < m_num_sparse_entries);
    if (!changes_history)
        return finish_compaction(state, params, logger); // Throws

    // A client that was registered after the last step has to have the same
    // history as the server until it has confirmed it.
    std::int_fast64_t now = m_context.server_history_get_time();
    if (find_compaction_limit(params, now) < state.m_limit)
        return false;
    expire_clients_behind(state.m_limit, params, now, logger); // Throws

    if (state.m_position == 0)
        return finish_compaction(state, params, logger); // Throws

    if (state.m_num_pending != 0) {
        modify_changeset(state.m_oldest_version, [&](Changeset& changeset) {
            ChangesetCompactor::remove_pending(changeset, state.m_num_pending); // Throws
        });                                                                     // Throws
        state.m_num_pending = 0;
    }
    auto add_pending = [&] {
        if (!state.m_compactor.has_pending()) // Throws
            return;
        modify_changeset(state.m_oldest_version, [&](Changeset& changeset) {
            state.m_num_pending = state.m_compactor.add_pending(changeset); // Throws
        });                                                                 // Throws
    };

    std::size_t size = 0;
    std::size_t begin_position = state.m_position;
    while (state.m_position > 0 && size < params.max_step_size &&
           begin_position - state.m_position < params.max_step_entries) {
        std::size_t history_entry_ndx = --state.m_position;
        version_type version = get_entry_version(history_entry_ndx);
        ChunkedBinaryData data{m_acc->sh_changesets, history_entry_ndx};
        if (data.size() == 0)
            continue;
        size += data.size();
        Changeset changeset;
        try {
            ChunkedBinaryInputStream in{data};
            parse_changeset(in, changeset); // Throws
        }
        catch (const BadChangesetError& e) {
            // It is up to the clients to complain about it. What it does to
            // the earlier ones is unknown.
            logger.error("Could not read the changeset of version %1: %2", version, e.what()); // Throws
            add_pending();                                                                     // Throws
            state.m_num_pending = 0;                                                           // They stay
            state.m_compactor.forget();
            continue;
        }
        if (state.m_compactor.compact(changeset, version)) // Throws
            set_changeset(version, changeset);             // Throws
        if (ChangesetCompactor::has_leftovers(changeset))
            state.m_leftover_versions.push_back(version); // Throws
        state.m_oldest_version = version;
    }

    for (const auto& entry : state.m_compactor.take_adjustments()) {
        modify_changeset(entry.first, [&](Changeset& changeset) {
            ChangesetCompactor::apply_adjustments(changeset, entry.second); // Throws
        });                                                                 // Throws
    }
    add_pending(); // Throws

    // The rest is for the next transaction
    if (state.m_position == 0 && state.m_compactor.next_pass()) {
        state.m_position = count_entries_until(state.m_limit);
        state.m_leftover_versions.clear();
        state.m_num_pending = 0;
    }
    return true;
}


// Goes from the oldest entry to the newest. Until this is done, the sums are too
// large, but never smaller than an earlier one, so they can be used for estimating
// the progress of a download.
bool ServerHistory::finish_compaction(CompactionState& state, const CompactionParams& params, util::Logger& logger)
{
    // A client that is not allowed to upload can have transformations that belong
    // to entries that will be removed, from when it was.
    std::vector<std::unique_ptr<ReciprocalHistory>> recip_hists;
    if (m_sparse_until_version < state.m_limit || state.m_num_entries_done < m_num_sparse_entries) {
        for (std::size_t i = 0; i < m_num_client_files; ++i) {
            if (m_acc->cf_recip_hist_refs.get(i) != 0 &&
                version_type(m_acc->cf_rh_base_versions.get(i)) < state.m_limit)
                recip_hists.push_back(std::make_unique<ReciprocalHistory>(*this, i)); // Throws
        }
    }

    std::size_t& i = state.m_num_entries_done;
    for (std::size_t n = 0; n < params.max_step_entries && i < m_history_size; ++n) {
        version_type version = get_entry_version(i);
        if (version <= state.m_limit) {
            if (!state.m_leftover_versions.empty() && state.m_leftover_versions.back() == version) {
                state.m_leftover_versions.pop_back();
                modify_changeset(version, [&](Changeset& changeset) {
                    state.m_compactor.remove_leftovers(changeset, version); // Throws
                });                                                         // Throws
            }
            bool is_dense = (i >= m_num_sparse_entries);
            bool is_empty = (ChunkedBinaryData(m_acc->sh_changesets, i).size() == 0);
            // The last one stays for its salt. A client can be at this version.
            if (is_empty && version != state.m_limit) {
                erase_sync_history_entry(i); // Throws
                for (const auto& recip_hist : recip_hists)
                    recip_hist->on_history_entry_erased(i); // Throws
                continue;
            }
            if (is_dense) {
                m_acc->sh_server_versions.add(std::int_fast64_t(version)); // Throws
                ++m_num_sparse_entries;
                m_sparse_until_version = version;
            }
        }
        state.m_cumul_byte_size += ChunkedBinaryData(m_acc->sh_changesets, i).size();
        if (m_acc->sh_cumul_byte_sizes.get(i) != state.m_cumul_byte_size)
            m_acc->sh_cumul_byte_sizes.set(i, state.m_cumul_byte_size); // Throws
        ++i;
        if (version == state.m_limit) {
            state.m_size_after = std::uint_fast64_t(state.m_cumul_byte_size);
            state.m_num_entries_after = i;
        }
    }
    m_acc->root.set(s_sparse_until_version_iip, RefOrTagged::make_tagged(m_sparse_until_version)); // Throws
    if (i < m_history_size)
        return true;

    m_acc->root.set(s_last_compaction_timestamp_iip,
                    RefOrTagged::make_tagged(m_context.server_history_get_time())); // Throws
    logger.info("Compacted history up to version %1 from %2 entries with %3 bytes to %4 entries with %5 bytes",
                state.m_limit, state.m_num_entries_before, state.m_size_before, state.m_num_entries_after,
                state.m_size_after); // Throws
    state = {};
    return true;
}


void ServerHistory::erase_sync_history_entry(std::size_t history_entry_ndx)
{
    TESSERA_ASSERT(history_entry_ndx <= m_num_sparse_entries && history_entry_ndx + 1 < m_history_size);
    version_type version = get_entry_version(history_entry_ndx);
    m_acc->sh_version_salts.erase(history_entry_ndx);    // Throws
    m_acc->sh_origin_files.erase(history_entry_ndx);     // Throws
    m_acc->sh_client_versions.erase(history_entry_ndx);  // Throws
    m_acc->sh_timestamps.erase(history_entry_ndx);       // Throws
    m_acc->sh_changesets.erase(history_entry_ndx);       // Throws
    m_acc->sh_cumul_byte_sizes.erase(history_entry_ndx); // Throws
    --m_history_size;
    if (history_entry_ndx < m_num_sparse_entries) {
        m_acc->sh_server_versions.erase(history_entry_ndx); // Throws
        --m_num_sparse_entries;
    }
    else {
        m_sparse_until_version = version;
    }
}


void ServerHistory::modify_changeset(version_type server_version, util::FunctionRef<void(Changeset&)> func)
{
    Changeset changeset;
    ChunkedBinaryData data = get_changeset(server_version);
    if (data.size() != 0) {
        ChunkedBinaryInputStream in{data};
        parse_changeset(in, changeset); // Throws
    }
    func(changeset);                          // Throws
    set_changeset(server_version, changeset); // Throws
}


void ServerHistory::set_changeset(version_type server_version, const Changeset& changeset)
{
    ChangesetEncoder encoder;
    if (!changeset.empty() && changeset.size() != 0)
        encoder.encode_single_without_unreferenced_strings(changeset); // Throws
    // BinaryColumn::set() takes a null pointer to mean null
    BinaryData data{"", 0};
    if (encoder.buffer().size() != 0)
        data = BinaryData{encoder.buffer().data(), encoder.buffer().size()};
    m_acc->sh_changesets.set(get_entry_ndx(server_version), data); // Throws
}


ChunkedBinaryData ServerHistory::get_changeset(version_type server_version) const noexcept
{
    return ChunkedBinaryData(m_acc->sh_changesets, get_entry_ndx(server_version));
}


// Skips history entries with empty changesets, and history entries produced by
// integration of changes received from the specified remote file.
//
// Pass zero for `remote_file_ident` if the remote file is on the upstream
// server, or the reference file.
//
// Returns zero if no history entry was found. Otherwise it returns the version
// produced by the changeset of the located history entry.
auto ServerHistory::find_history_entry(file_ident_type remote_file_ident, version_type begin_version,
                                       version_type end_version, HistoryEntry& entry,
                                       version_type& last_integrated_remote_version) const noexcept -> version_type
{
    TESSERA_ASSERT(remote_file_ident != g_root_node_file_ident);
    TESSERA_ASSERT(begin_version <= end_version);
    std::size_t end_ndx = count_entries_until(end_version);
    for (std::size_t i = count_entries_until(begin_version); i < end_ndx; ++i) {
        // FIXME: Find a way to avoid dynamically allocating a buffer for, and
        // copying the changeset for all the skipped history entries.
        HistoryEntry entry_2 = get_history_entry_by_ndx(i);
        bool received_from_client = received_from(entry_2, remote_file_ident);
        if (received_from_client) {
            last_integrated_remote_version = entry_2.remote_version;
            continue;
        }
        if (entry_2.changeset.size() == 0)
            continue; // Empty
        // These changes were not received from the specified client, and the
        // changeset was not empty.
        entry = entry_2;
        return get_entry_version(i);
    }
    return 0;
}


auto ServerHistory::get_history_entry(version_type server_version) const noexcept -> HistoryEntry
{
    return get_history_entry_by_ndx(get_entry_ndx(server_version));
}


auto ServerHistory::get_history_entry_by_ndx(std::size_t history_entry_ndx) const noexcept -> HistoryEntry
{
    auto origin_file = m_acc->sh_origin_files.get(history_entry_ndx);
    auto client_version = m_acc->sh_client_versions.get(history_entry_ndx);
    auto timestamp = m_acc->sh_timestamps.get(history_entry_ndx);
    ChunkedBinaryData chunked_changeset(m_acc->sh_changesets, history_entry_ndx);
    HistoryEntry entry;
    entry.origin_file_ident = file_ident_type(origin_file);
    entry.remote_version = version_type(client_version);
    entry.origin_timestamp = timestamp_type(timestamp);
    entry.changeset = chunked_changeset;
    return entry;
}


// Returns true if, and only if the specified history entry was produced by
// integratrion of a changeset that was received from the specified remote
// file. Use `remote_file_ident = 0` to specify the upstream server when on a
// subtier node of a star topology server cluster, or to specify the reference
// file when in a partial view.
bool ServerHistory::received_from(const HistoryEntry& entry, file_ident_type remote_file_ident) const noexcept
{
    file_ident_type origin_file_ident = entry.origin_file_ident;
    std::size_t origin_file_index = std::size_t(origin_file_ident);
    bool from_upstream_server = (remote_file_ident == 0);
    if (!from_upstream_server) {
        std::size_t remote_file_index = std::size_t(remote_file_ident);
        TESSERA_ASSERT(is_direct_client(ClientType(m_acc->cf_client_types.get(remote_file_index))));
        if (origin_file_ident == remote_file_ident)
            return true;
        file_ident_type proxy_file = file_ident_type(m_acc->cf_proxy_files.get(origin_file_index));
        return (proxy_file == remote_file_ident);
    }
    bool of_local_origin = (origin_file_ident == 0);
    if (of_local_origin)
        return false;
    ClientType client_type = ClientType(m_acc->cf_client_types.get(origin_file_index));
    return (client_type == ClientType::upstream);
}


auto ServerHistory::get_history_contents() const -> HistoryContents
{
    HistoryContents hc;

    TransactionRef tr = m_db->start_read(); // Throws
    version_type database_version = tr->get_version();
    const_cast<ServerHistory*>(this)->set_group(tr.get());
    ensure_updated(database_version); // Throws

    util::AppendBuffer<char> buffer;
    hc.client_files = {};
    for (std::size_t i = 0; i < m_num_client_files; ++i) {
        HistoryContents::ClientFile cf;
        cf.ident_salt = m_acc->cf_ident_salts.get(i);
        cf.client_version = m_acc->cf_client_versions.get(i);
        cf.rh_base_version = m_acc->cf_rh_base_versions.get(i);
        cf.proxy_file = m_acc->cf_proxy_files.get(i);
        cf.client_type = m_acc->cf_client_types.get(i);
        cf.locked_server_version = m_acc->cf_locked_server_versions.get(i);
        cf.reciprocal_history = {};
        ReciprocalHistory recip_hist(*this, i); // Throws
        std::size_t recip_hist_size = recip_hist.size();
        for (std::size_t j = 0; j < recip_hist_size; ++j) {
            ChunkedBinaryData transform;
            if (recip_hist.get_by_ndx(j, transform)) {
                transform.copy_to(buffer);
                cf.reciprocal_history.push_back(std::string{buffer.data(), buffer.size()});
            }
            else {
                cf.reciprocal_history.push_back(util::none);
            }
        }
        hc.client_files.push_back(cf);
    }

    hc.history_base_version = m_acc->root.get_as_ref_or_tagged(s_history_base_version_iip).get_as_int();
    hc.base_version_salt = m_acc->root.get_as_ref_or_tagged(s_base_version_salt_iip).get_as_int();

    hc.sync_history = {};
    for (size_t i = 0; i < m_history_size; ++i) {
        HistoryContents::HistoryEntry he;
        he.version_salt = m_acc->sh_version_salts.get(i);
        he.client_file_ident = m_acc->sh_origin_files.get(i);
        he.client_version = m_acc->sh_client_versions.get(i);
        he.timestamp = m_acc->sh_timestamps.get(i);
        he.cumul_byte_size = m_acc->sh_cumul_byte_sizes.get(i);
        ChunkedBinaryData chunked_changeset(m_acc->sh_changesets, i);
        chunked_changeset.copy_to(buffer);
        he.changeset = std::string(buffer.data(), buffer.size());
        hc.sync_history.push_back(he);
    }

    hc.servers_client_file_ident = m_local_file_ident;

    return hc;
}


void ServerHistory::fixup_state_and_changesets_for_assigned_file_ident(Transaction& group, file_ident_type file_ident)
{
    // Must be in write transaction!

    TESSERA_ASSERT(file_ident != 0);
    TESSERA_ASSERT(file_ident != g_root_node_file_ident);
    TESSERA_ASSERT(m_acc->upstream_status.is_attached());
    TESSERA_ASSERT(m_local_file_ident == g_root_node_file_ident);
    using Instruction = tessera::sync::Instruction;

    auto promote_global_key = [&](GlobalKey& oid) {
        TESSERA_ASSERT(oid.hi() == 0); // client_file_ident == 0
        oid = GlobalKey{uint64_t(file_ident), oid.lo()};
    };

    auto promote_primary_key = [&](Instruction::PrimaryKey& pk) {
        mpark::visit(overload{[&](GlobalKey& key) {
                                  promote_global_key(key);
                              },
                              [](auto&&) {}},
                     pk);
    };

    auto get_table_for_class = [&](StringData class_name) -> ConstTableRef {
        Group::TableNameBuffer buffer;
        return group.get_table(Group::class_name_to_table_name(class_name, buffer));
    };

    // Fix up changesets in history. We know that all of these are of our own
    // creation.
    for (std::size_t i = 0; i < m_acc->sh_changesets.size(); ++i) {
        ChunkedBinaryData changeset{m_acc->sh_changesets, i};
        ChunkedBinaryInputStream in{changeset};
        Changeset log;
        parse_changeset(in, log);

        auto last_class_name = sync::InternString::npos;
        ConstTableRef selected_table;
        for (auto instr : log) {
            if (!instr)
                continue;

            if (auto obj_instr = instr->get_if<Instruction::ObjectInstruction>()) {
                // Cache the TableRef
                if (obj_instr->table != last_class_name) {
                    StringData class_name = log.get_string(obj_instr->table);
                    last_class_name = obj_instr->table;
                    selected_table = get_table_for_class(class_name);
                }

                // Fix up instructions using GlobalKey to identify objects.
                promote_primary_key(obj_instr->object);

                // Fix up the payload for Set and ArrayInsert.
                Instruction::Payload* payload = nullptr;
                if (auto set_instr = instr->get_if<Instruction::Update>()) {
                    payload = &set_instr->value;
                }
                else if (auto list_insert_instr = instr->get_if<Instruction::ArrayInsert>()) {
                    payload = &list_insert_instr->value;
                }

                if (payload && payload->type == Instruction::Payload::Type::Link) {
                    promote_primary_key(payload->data.link.target);
                }
            }
        }

        ChangesetEncoder::Buffer modified;
        encode_changeset(log, modified);
        BinaryData result = BinaryData{modified.data(), modified.size()};
        m_acc->sh_changesets.set(i, result);
    }
}

void ServerHistory::record_current_schema_version()
{
    using gf = _impl::GroupFriend;
    Allocator& alloc = gf::get_alloc(*m_group);
    auto ref = gf::get_history_ref(*m_group);
    TESSERA_ASSERT(ref != 0);
    Array root{alloc};
    gf::set_history_parent(*m_group, root);
    root.init_from_ref(ref);
    Array schema_versions{alloc};
    schema_versions.set_parent(&root, s_schema_versions_iip);
    schema_versions.init_from_parent();
    version_type snapshot_version = m_db->get_version_of_latest_snapshot();
    record_current_schema_version(schema_versions, snapshot_version); // Throws
}


void ServerHistory::record_current_schema_version(Array& schema_versions, version_type snapshot_version)
{
    static_assert(s_schema_versions_size == 4, "");
    TESSERA_ASSERT(schema_versions.size() == s_schema_versions_size);

    Allocator& alloc = schema_versions.get_alloc();
    {
        Array sv_schema_versions{alloc};
        sv_schema_versions.set_parent(&schema_versions, s_sv_schema_versions_iip);
        sv_schema_versions.init_from_parent();
        int schema_version = get_server_history_schema_version();
        sv_schema_versions.add(schema_version); // Throws
    }
    {
        Array sv_library_versions{alloc};
        sv_library_versions.set_parent(&schema_versions, s_sv_library_versions_iip);
        sv_library_versions.init_from_parent();
        const char* library_version = TESSERA_VERSION_STRING;
        std::size_t size = std::strlen(library_version);
        Array value{alloc};
        bool context_flag = false;
        value.create(Array::type_Normal, context_flag, size); // Throws
        _impl::ShallowArrayDestroyGuard adg{&value};
        using uchar = unsigned char;
        for (std::size_t i = 0; i < size; ++i)
            value.set(i, std::int_fast64_t(uchar(library_version[i]))); // Throws
        sv_library_versions.add(std::int_fast64_t(value.get_ref()));    // Throws
        adg.release();                                                  // Ownership transferred to parent array
    }
    {
        Array sv_snapshot_versions{alloc};
        sv_snapshot_versions.set_parent(&schema_versions, s_sv_snapshot_versions_iip);
        sv_snapshot_versions.init_from_parent();
        sv_snapshot_versions.add(std::int_fast64_t(snapshot_version)); // Throws
    }
    {
        Array sv_timestamps{alloc};
        sv_timestamps.set_parent(&schema_versions, s_sv_timestamps_iip);
        sv_timestamps.init_from_parent();
        std::time_t timestamp = std::time(nullptr);
        sv_timestamps.add(std::int_fast64_t(timestamp)); // Throws
    }
}


std::ostream& _impl::operator<<(std::ostream& out, const ServerHistory::HistoryContents& hc)
{
    out << "client files:\n";
    for (std::size_t i = 0; i < hc.client_files.size(); ++i) {
        out << "\n";
        out << "  client_file_ident = " << i << "\n";
        out << "  ident_salt = " << hc.client_files[i].ident_salt << "\n";
        out << "  client_version = " << hc.client_files[i].client_version << "\n";
        out << "  rh_base_version = " << hc.client_files[i].rh_base_version << "\n";
        out << "  proxy_file = " << hc.client_files[i].proxy_file << "\n";
        out << "  client_type = " << hc.client_files[i].client_type << "\n";
        out << "  locked_server_version = " << hc.client_files[i].locked_server_version << "\n";
        out << "  reciprocal history:\n";
        for (const util::Optional<std::string>& transform : hc.client_files[i].reciprocal_history) {
            if (transform) {
                out << "    " << util::hex_dump((*transform).data(), (*transform).size()) << "\n";
            }
            else {
                out << "    NULL\n";
            }
        }
        out << "\n";
    }
    out << "\n";

    out << "history_base_version = " << hc.history_base_version << "\n";
    out << "base_version_salt = " << hc.base_version_salt << "\n";
    out << "\n";

    out << "history entries:\n";
    for (std::size_t i = 0; i < hc.sync_history.size(); ++i) {
        out << "\n";
        out << "  version_salt = " << hc.sync_history[i].version_salt << "\n";
        out << "  client_file_ident = " << hc.sync_history[i].client_file_ident << "\n";
        out << "  client_version = " << hc.sync_history[i].client_version << "\n";
        out << "  timestamp = " << hc.sync_history[i].timestamp << "\n";
        out << "  cumul_byte_size = " << hc.sync_history[i].cumul_byte_size << "\n";
        const std::string& changeset = hc.sync_history[i].changeset;
        out << "  changeset = " << util::hex_dump(changeset.data(), changeset.size()) << "\n";
        out << "\n";
    }
    out << "\n";

    out << "servers_client_file_ident = " << hc.servers_client_file_ident << "\n";

    return out;
}

bool _impl::operator==(const ServerHistory::HistoryContents& hc_1, const ServerHistory::HistoryContents& hc_2)
{
    if (hc_1.client_files.size() != hc_2.client_files.size())
        return false;

    for (std::size_t i = 0; i < hc_1.client_files.size(); ++i) {
        ServerHistory::HistoryContents::ClientFile cf_1 = hc_1.client_files[i];
        ServerHistory::HistoryContents::ClientFile cf_2 = hc_2.client_files[i];

        bool partially_equal =
            (cf_1.ident_salt == cf_2.ident_salt && cf_1.client_version == cf_2.client_version &&
             cf_1.rh_base_version == cf_2.rh_base_version && cf_1.proxy_file == cf_2.proxy_file &&
             cf_1.client_type == cf_2.client_type && cf_1.locked_server_version == cf_2.locked_server_version &&
             cf_1.reciprocal_history.size() == cf_2.reciprocal_history.size());
        if (!partially_equal)
            return false;

        for (std::size_t j = 0; j < cf_1.reciprocal_history.size(); ++j) {
            if (cf_1.reciprocal_history[j] != cf_2.reciprocal_history[j])
                return false;
        }
    }

    bool same_base_version =
        (hc_1.history_base_version == hc_2.history_base_version && hc_1.base_version_salt == hc_2.base_version_salt);
    if (!same_base_version)
        return false;

    if (hc_1.sync_history.size() != hc_2.sync_history.size())
        return false;

    for (std::size_t i = 0; i < hc_1.sync_history.size(); ++i) {
        ServerHistory::HistoryContents::HistoryEntry sh_1 = hc_1.sync_history[i];
        ServerHistory::HistoryContents::HistoryEntry sh_2 = hc_2.sync_history[i];
        bool equal = (sh_1.version_salt == sh_2.version_salt && sh_1.client_file_ident == sh_2.client_file_ident &&
                      sh_1.client_version == sh_2.client_version && sh_1.timestamp == sh_2.timestamp &&
                      sh_1.cumul_byte_size == sh_2.cumul_byte_size);
        if (!equal)
            return false;
    }

    if (hc_1.servers_client_file_ident != hc_2.servers_client_file_ident)
        return false;

    return true;
}
