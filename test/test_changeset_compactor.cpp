#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <tessera/dictionary.hpp>
#include <tessera/history.hpp>
#include <tessera/list.hpp>
#include <tessera/set.hpp>
#include <tessera/merge/changeset_encoder.hpp>
#include <tessera/merge/changeset_parser.hpp>
#include <tessera/merge/instruction_applier.hpp>
#include <tessera/sync/server/changeset_compactor.hpp>

#include "testsettings.hpp"
#include "test.hpp"
#include "util/compare_groups.hpp"
#include "util/random.hpp"
#include "peer.hpp"
#include "random_writer.hpp"

using namespace tessera;
using namespace tessera::sync;
using namespace tessera::test_util;
using _impl::ChangesetCompactor;
using unit_test::TestContext;

namespace {

Changeset parse(const std::string& data)
{
    Changeset changeset;
    util::SimpleInputStream in{data};
    parse_changeset(in, changeset);
    return changeset;
}

std::string encode(const Changeset& changeset)
{
    ChangesetEncoder encoder;
    encoder.encode_single_without_unreferenced_strings(changeset);
    return std::string{encoder.buffer().data(), encoder.buffer().size()};
}

// The history of one file. Entry `i` produced version `i + 1`.
struct History {
    std::vector<std::string> entries;

    // Rewrite the newest `num_entries` entries of those before `end`.
    void compact(ChangesetCompactor& compactor, std::size_t end, std::size_t num_entries)
    {
        for (std::size_t i = end; i > end - num_entries; --i) {
            Changeset changeset = parse(entries[i - 1]);
            if (compactor.compact(changeset, i))
                entries[i - 1] = encode(changeset);
        }
        for (const auto& [version, adjustments] : compactor.take_adjustments()) {
            Changeset changeset = parse(entries[version - 1]);
            ChangesetCompactor::apply_adjustments(changeset, adjustments);
            entries[version - 1] = encode(changeset);
        }
    }

    void compact()
    {
        ChangesetCompactor compactor;
        compact(compactor, entries.size(), entries.size());
    }

    std::size_t num_instructions() const
    {
        std::size_t n = 0;
        for (const std::string& entry : entries)
            n += parse(entry).size();
        return n;
    }

    void apply(DB& db) const
    {
        for (const std::string& entry : entries) {
            auto tr = db.start_write();
            InstructionApplier applier{*tr};
            applier.apply(parse(entry));
            tr->commit();
        }
    }
};

struct Fixture {
    TestContext& test_context;
    std::unique_ptr<Peer> peer;
    int num_copies = 0;

    Fixture(TestContext& test_context)
        : test_context{test_context}
        , peer{Peer::create_client(test_context, 2, nullptr)}
    {
    }

    template <class F>
    void write(F&& func)
    {
        peer->create_schema([&](WriteTransaction& tr) {
            func(tr.get_group());
        });
    }

    History get_history() const
    {
        History history;
        for (version_type version = 2; version <= peer->current_version; ++version) {
            HistoryEntry entry;
            peer->history.get_history_entry(version, entry);
            BinaryData data = entry.changeset.get_first_chunk();
            history.entries.emplace_back(data.data(), data.size());
        }
        return history;
    }

    // Check that a file made from the history is the same as the original one
    bool check(const History& history)
    {
        std::string suffix = util::format(".copy_%1.tess", ++num_copies);
        DBTestPathGuard path{get_test_path(test_context.get_test_name(), suffix)};
        DBRef db = DB::create(make_in_realm_history(), path);
        history.apply(*db);
        ReadTransaction expected{peer->shared_group};
        ReadTransaction actual{db};
        return CHECK(compare_groups(expected, actual, *test_context.logger));
    }
};

template <class T>
std::vector<T> get_all(const History& history)
{
    std::vector<T> result;
    for (const std::string& entry : history.entries) {
        Changeset changeset = parse(entry);
        for (Instruction* instr : changeset) {
            if (auto ptr = instr->get_if<T>())
                result.push_back(*ptr);
        }
    }
    return result;
}

TEST(ChangesetCompactor_ReplacedValues)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column(type_String, "text");
        table->create_object_with_primary_key(1);
        table->create_object_with_primary_key(2).set(col, "other");
    });
    for (int i = 0; i < 10; ++i) {
        fixture.write([&](Group& group) {
            Obj obj = group.get_table("class_a")->get_object_with_primary_key(1);
            obj.set(col, util::format("first %1", i));
            obj.set(col, util::format("second %1", i));
        });
    }

    History history = fixture.get_history();
    CHECK_EQUAL(get_all<Instruction::Update>(history).size(), 21);
    history.compact();
    CHECK_EQUAL(get_all<Instruction::Update>(history).size(), 2);
    // The versions stay, with nothing in them
    CHECK_EQUAL(history.entries.size(), 11);
    CHECK_EQUAL(parse(history.entries[5]).size(), 0);
    fixture.check(history);
}

TEST(ChangesetCompactor_DefaultValueReplacesNothing)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column(type_Int, "number");
        Obj obj = table->create_object_with_primary_key(1);
        obj.set(col, 1);
        obj.add_int(col, 10);
        obj.set(col, 2, true);
        obj.add_int(col, 20);
    });
    History history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::Update>(history).size(), 2);
    CHECK_EQUAL(get_all<Instruction::AddInteger>(history).size(), 2);
    fixture.check(history);
}

TEST(ChangesetCompactor_DeletedObjects)
{
    Fixture fixture{test_context};
    ColKey col, col_link, col_links;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_String, "pk");
        col = table->add_column(type_Int, "number");
        col_link = table->add_column(*table, "link");
        col_links = table->add_column_list(*table, "links");
        table->create_object_with_primary_key("holder");
    });
    for (int i = 0; i < 5; ++i) {
        fixture.write([&](Group& group) {
            TableRef table = group.get_table("class_a");
            Obj obj = table->create_object_with_primary_key("x");
            obj.set(col, i);
            Obj holder = table->get_object_with_primary_key("holder");
            holder.set(col_link, obj.get_key());
            holder.get_linklist(col_links).add(obj.get_key());
        });
        fixture.write([&](Group& group) {
            group.get_table("class_a")->get_object_with_primary_key("x").remove();
        });
    }

    History history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::CreateObject>(history).size(), 1);
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 1);
    fixture.check(history);

    // An object that was made again after the last deletion stays
    fixture.write([&](Group& group) {
        group.get_table("class_a")->create_object_with_primary_key("x").set(col, 7);
    });
    history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::CreateObject>(history).size(), 2);
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 1);
    fixture.check(history);
}

TEST(ChangesetCompactor_Increments)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column(type_Int, "number");
        table->create_object_with_primary_key(1).set(col, 100);
        table->create_object_with_primary_key(2).set(col, std::numeric_limits<std::int64_t>::max() - 3);
    });
    for (int i = 1; i <= 10; ++i) {
        fixture.write([&](Group& group) {
            TableRef table = group.get_table("class_a");
            table->get_object_with_primary_key(1).add_int(col, i);
            table->get_object_with_primary_key(1).add_int(col, -2 * i);
            table->get_object_with_primary_key(2).add_int(col, 1);
        });
    }

    // Interrupted after every changeset
    History history = fixture.get_history();
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    auto increments = get_all<Instruction::AddInteger>(history);
    if (CHECK_EQUAL(increments.size(), 2)) {
        CHECK_EQUAL(increments[0].value, -55);
        CHECK_EQUAL(increments[1].value, 10);
    }

    // Doing it again when there is more adds up to the same
    for (int i = 0; i < 3; ++i) {
        fixture.write([&](Group& group) {
            group.get_table("class_a")->get_object_with_primary_key(1).add_int(col, 5);
        });
    }
    History longer = fixture.get_history();
    std::copy(history.entries.begin(), history.entries.end(), longer.entries.begin());
    longer.compact();
    CHECK_EQUAL(get_all<Instruction::AddInteger>(longer).size(), 2);
    fixture.check(longer);
}

TEST(ChangesetCompactor_IncrementsOfRemovedColumn)
{
    Fixture fixture{test_context};
    auto add_column = [](Table& table) {
        ColKey col = table.add_column(type_Int, "number");
        for (Obj& obj : table)
            obj.add_int(col, 3);
        return col;
    };
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        table->create_object_with_primary_key(1);
        ColKey col = add_column(*table);
        table->remove_column(col);
        add_column(*table);
    });
    fixture.write([&](Group& group) {
        TableRef table = group.get_table("class_a");
        table->remove_column(table->get_column_key("number"));
        add_column(*table);
    });
    fixture.write([&](Group& group) {
        TableRef table = group.get_table("class_a");
        table->begin()->add_int(table->get_column_key("number"), 4);
    });
    History history = fixture.get_history();
    history.compact();
    fixture.check(history);
}

TEST(ChangesetCompactor_ClearedCollections)
{
    Fixture fixture{test_context};
    ColKey col_list, col_set, col_dict, col_embedded;
    fixture.write([&](Group& group) {
        TableRef embedded = group.add_table("class_e", Table::Type::Embedded);
        embedded->add_column(type_Int, "number");
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col_list = table->add_column_list(type_Int, "list");
        col_set = table->add_column_set(type_Int, "set");
        col_dict = table->add_column_dictionary(type_Int, "dict");
        col_embedded = table->add_column_list(*embedded, "embedded");
        table->create_object_with_primary_key(1);
    });
    for (int i = 0; i < 10; ++i) {
        fixture.write([&](Group& group) {
            Obj obj = *group.get_table("class_a")->begin();
            obj.get_list<Int>(col_list).clear();
            obj.get_set<Int>(col_set).clear();
            obj.get_dictionary(col_dict).clear();
            obj.get_linklist(col_embedded).clear();
            for (int j = 0; j < 3; ++j) {
                obj.get_list<Int>(col_list).insert(0, i + j);
                obj.get_set<Int>(col_set).insert(i + j);
                obj.get_dictionary(col_dict).insert(util::format("%1", i + j), i);
                obj.get_linklist(col_embedded).create_and_insert_linked_object(0).set("number", i);
            }
        });
    }
    History history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), 6);
    CHECK_EQUAL(get_all<Instruction::SetInsert>(history).size(), 3);
    CHECK_EQUAL(get_all<Instruction::Update>(history).size(), 6);
    CHECK_EQUAL(get_all<Instruction::Clear>(history).size(), 4);
    fixture.check(history);
}

TEST(ChangesetCompactor_RandomHistories)
{
    const int num_rounds = 10 * TEST_DURATION + 10;
    std::size_t num_before = 0, num_after = 0;
    for (int round = 0; round < num_rounds; ++round) {
        auto seed = std::uint_fast32_t(produce_nondeterministic_random_seed());
        Random random{seed};
        Fixture fixture{test_context};
        RandomWriter writer{random};
        fixture.write([&](Group& group) {
            writer.create_schema(group);
        });
        int num_transactions = random.draw_int(1, 150);
        for (int i = 0; i < num_transactions; ++i) {
            fixture.write([&](Group& group) {
                writer.write(group);
            });
        }

        History history = fixture.get_history();
        num_before += history.num_instructions();
        bool good = fixture.check(history);

        // Rewrite growing parts of the history, each in steps of random size,
        // and now and then remember only a few things or stop half-way.
        std::size_t end = 0;
        while (good && end < history.entries.size()) {
            end = random.draw_int(end + 1, history.entries.size());
            ChangesetCompactor compactor{random.draw_int_mod(3) == 0 ? std::size_t(10) : std::size_t(100'000)};
            std::size_t position = end;
            while (good && position > 0) {
                std::size_t n = random.draw_int(std::size_t(1), position);
                history.compact(compactor, position, n);
                position -= n;
                good = fixture.check(history);
                if (random.draw_int_mod(10) == 0)
                    break;
            }
        }
        if (!good) {
            test_context.logger->error("Failed with seed %1", seed);
            break;
        }
        ChangesetCompactor compactor;
        history.compact(compactor, history.entries.size(), history.entries.size());
        fixture.check(history);
        num_after += history.num_instructions();
    }
    CHECK_LESS(num_after, num_before);
}

} // unnamed namespace
