#include "peer.hpp"
#include "random_writer.hpp"
#include "test.hpp"
#include "testsettings.hpp"

using namespace tessera;
using namespace tessera::test_util;

namespace {

using Kind = RandomWriter::Kind;

struct Params {
    std::vector<Kind> kinds;
    int num_clients = 3;
    int num_steps = 30;
    int max_changes = 4;
};

// Clients that change the same few objects, and are often not up to date, end up
// with the same data as the server. There is no network, and the history of the
// server is not compacted, so this is only about merging.
bool converges(unit_test::TestContext& test_context, const Params& params, std::uint_fast32_t seed)
{
    Random random{seed};
    RandomWriter writer{random, params.kinds};
    std::string suffix = util::format(".%1", seed);
    auto server = Peer::create_server(test_context, nullptr, suffix);
    std::vector<std::unique_ptr<Peer>> clients;
    for (int i = 0; i < params.num_clients; ++i)
        clients.push_back(Peer::create_client(test_context, 2 + i, nullptr, suffix));

    auto upload = [&](Peer& client, std::size_t max) {
        std::size_t n = std::min(max, server->count_outstanding_changesets_from(client));
        for (std::size_t i = 0; i < n; ++i)
            server->integrate_next_changeset_from(client);
    };
    auto download = [&](Peer& client, std::size_t max) {
        client.integrate_next_changesets_from(*server,
                                              std::min(max, client.count_outstanding_changesets_from(*server)));
    };

    try {
        clients[0]->transaction([&](Peer& client) {
            writer.create_schema(*client.group);
        });
        upload(*clients[0], 1);
        for (auto& client : clients)
            download(*client, 1);

        for (int step = 0; step < params.num_steps; ++step) {
            Peer& client = *clients[random.draw_int_mod(clients.size())];
            switch (random.draw_int_mod(5)) {
                case 0:
                    upload(client, random.draw_int(1, 5));
                    break;
                case 1:
                    download(client, random.draw_int(1, 5));
                    break;
                default:
                    // The clocks do not agree, and one can be set back
                    client.history.set_time(step + random.draw_int(0, 10));
                    client.transaction([&](Peer& client) {
                        writer.write(*client.group, params.max_changes);
                        client.group->verify();
                    });
                    break;
            }
        }
        for (auto& client : clients)
            upload(*client, std::size_t(-1));
        for (auto& client : clients)
            download(*client, std::size_t(-1));
    }
    catch (const std::exception& e) {
        test_context.logger->error("Seed %1: %2", seed, e.what());
        return false;
    }
    ReadTransaction expected{server->shared_group};
    for (auto& client : clients) {
        ReadTransaction actual{client->shared_group};
        if (!compare_groups(expected, actual, *test_context.logger)) {
            test_context.logger->error("Seed %1: Client %2 differs from the server", seed, client->local_file_ident);
            return false;
        }
    }
    return true;
}

} // anonymous namespace

TEST(Transform_RandomConflicts)
{
    const Params all_params[] = {
        {{}}, // Everything
        {{RandomWriter::kind_Mixed}},
        {{RandomWriter::kind_Mixed, RandomWriter::kind_EraseObject}},
        {{RandomWriter::kind_EmbeddedList}},
        {{RandomWriter::kind_EmbeddedDictionary}},
        {{RandomWriter::kind_MixedSet, RandomWriter::kind_EraseObject}},
        {{RandomWriter::kind_LinkSet, RandomWriter::kind_EraseObject}},
    };
    for (const Params& params : all_params) {
        for (int i = 0; i < 20 * TEST_DURATION + 10; ++i)
            CHECK(converges(test_context, params, std::uint_fast32_t(produce_nondeterministic_random_seed())));
    }
}
