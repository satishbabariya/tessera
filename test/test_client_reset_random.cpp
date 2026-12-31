#include <tessera/db.hpp>
#include <tessera/merge/changeset_parser.hpp>
#include <tessera/merge/instruction_applier.hpp>
#include <tessera/sync/history.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/sync/noinst/client_reset.hpp>

#include "random_writer.hpp"
#include "test.hpp"
#include "testsettings.hpp"
#include "util/compare_groups.hpp"

using namespace tessera;
using namespace tessera::test_util;

namespace {

using Kind = RandomWriter::Kind;

void write(DB& db, RandomWriter& writer, int num_transactions)
{
    for (int i = 0; i < num_transactions; ++i) {
        auto wt = db.start_write();
        writer.write(*wt, 4);
        wt->commit();
    }
}

void mark_as_synchronized(DB& db)
{
    auto& history = static_cast<sync::ClientReplication*>(db.get_replication())->get_history();
    sync::version_type current_version;
    sync::SaltedFileIdent file_ident;
    sync::SyncProgress progress;
    history.get_status(current_version, file_ident, progress);
    progress.download.last_integrated_client_version = current_version;
    progress.upload.client_version = current_version;
    progress.upload.last_integrated_server_version = current_version;
    sync::VersionInfo info_out;
    history.set_sync_progress(progress, 0, info_out);
    history.set_client_file_ident({1, 0}, false);
}

// The same data as in `source`, but the objects have other keys, as they do in a
// file that was downloaded.
DBRef create_copy(DB& source, const std::string& path, Random& random, util::Logger& logger)
{
    DBRef db = DB::create(sync::make_client_replication(), path);
    RandomWriter writer{random};
    {
        auto wt = db->start_write();
        writer.create_schema(*wt);
        wt->commit();
    }
    write(*db, writer, 5);
    auto wt = db->start_write();
    _impl::client_reset::transfer_group(*source.start_read(), *wt, logger, false);
    wt->commit();
    mark_as_synchronized(*db);
    return db;
}

// Does with the changes that were kept what the server does with them.
void upload(DB& client, DB& server)
{
    auto& history = static_cast<sync::ClientReplication*>(client.get_replication())->get_history();
    sync::UploadCursor cursor{0, 0};
    sync::version_type end = client.get_version_of_latest_snapshot(), locked;
    while (cursor.client_version < end) {
        std::vector<sync::ClientHistory::UploadChangeset> changesets;
        history.find_uploadable_changesets(cursor, end, changesets, locked);
        auto wt = server.start_write();
        for (auto& changeset : changesets) {
            sync::Changeset parsed;
            ChunkedBinaryInputStream in{changeset.changeset};
            sync::parse_changeset(in, parsed);
            sync::InstructionApplier{*wt}.apply(parsed);
        }
        wt->commit();
    }
}

// If `conflicts` is false, nobody else has changed anything, so all changes that
// were not uploaded must be kept.
bool recovers(unit_test::TestContext& test_context, std::vector<Kind> kinds, bool conflicts, std::uint_fast32_t seed)
{
    SHARED_GROUP_TEST_PATH(path);
    SHARED_GROUP_TEST_PATH(path_fresh);
    SHARED_GROUP_TEST_PATH(path_server);
    SHARED_GROUP_TEST_PATH(path_before);
    auto& logger = *test_context.logger;

    Random random{seed};
    RandomWriter writer{random, kinds};
    DBRef db = DB::create(sync::make_client_replication(), path);
    try {
        {
            auto wt = db->start_write();
            writer.create_schema(*wt);
            wt->commit();
        }
        write(*db, writer, 5);
        mark_as_synchronized(*db);
        auto fresh = create_copy(*db, path_fresh, random, logger);
        write(*db, writer, random.draw_int(1, 6));
        if (conflicts)
            write(*fresh, writer, random.draw_int(1, 6));
        auto server = create_copy(*fresh, path_server, random, logger);
        auto before = create_copy(*db, path_before, random, logger);

        sync::ClientReset config{
            ClientResyncMode::Recover, fresh, {ErrorCodes::SyncClientResetRequired, "Bad client file"}};
        auto result = _impl::client_reset::perform_client_reset_diff(*db, config, logger);
        db->start_read()->verify();

        if (!conflicts && !compare_groups(*before->start_read(), *db->start_read(), logger)) {
            logger.error("Seed %1: Changes were lost", seed);
            return false;
        }
        if (!conflicts && !result.unrecovered.empty()) {
            logger.error("Seed %1: Changes were reported as lost, but were not", seed);
            return false;
        }
        upload(*db, *server);
        if (!compare_groups(*server->start_read(), *db->start_read(), logger)) {
            logger.error("Seed %1: What is uploaded is not what was kept", seed);
            return false;
        }
    }
    catch (const std::exception& e) {
        logger.error("Seed %1: %2", seed, e.what());
        return false;
    }
    return true;
}

} // anonymous namespace

TEST(ClientReset_RandomChanges)
{
    const std::vector<Kind> all_kinds[] = {
        {}, // Everything
        {RandomWriter::kind_Mixed},
        {RandomWriter::kind_Embedded, RandomWriter::kind_EraseObject},
        {RandomWriter::kind_EmbeddedList},
        {RandomWriter::kind_EmbeddedDictionary},
        {RandomWriter::kind_Ints, RandomWriter::kind_LinkList, RandomWriter::kind_EraseObject},
        {RandomWriter::kind_Set, RandomWriter::kind_MixedSet, RandomWriter::kind_LinkSet,
         RandomWriter::kind_Dictionary, RandomWriter::kind_Link, RandomWriter::kind_EraseObject},
    };
    for (auto& kinds : all_kinds) {
        for (bool conflicts : {false, true}) {
            // The log says what is wrong, but is not shown by default
            std::string failed_seeds;
            int runs = 20 * TEST_DURATION + 10;
            for (int i = 0; i < runs; ++i) {
                auto seed = produce_nondeterministic_random_seed();
                if (!recovers(test_context, kinds, conflicts, seed))
                    failed_seeds += util::format("%1 (kinds %2, conflicts %3) ", seed, &kinds - all_kinds, conflicts);
            }
            CHECK_EQUAL(failed_seeds, "");
        }
    }
}
