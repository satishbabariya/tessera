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

    // What the compactor added at the beginning of an entry. Must be zero when
    // starting with a new compactor.
    std::size_t num_pending = 0;

    // Rewrite the newest `num_entries` entries of those before `end`, where all
    // after `end` were passed to the compactor before.
    void compact(ChangesetCompactor& compactor, std::size_t end, std::size_t num_entries)
    {
        if (num_pending != 0) {
            Changeset changeset = parse(entries[end]);
            ChangesetCompactor::remove_pending(changeset, num_pending);
            entries[end] = encode(changeset);
        }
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
        std::string& oldest = entries[end - num_entries];
        Changeset changeset = parse(oldest);
        num_pending = compactor.add_pending(changeset);
        oldest = encode(changeset);
    }

    void compact(ChangesetCompactor compactor = ChangesetCompactor{})
    {
        do {
            compact(compactor, entries.size(), entries.size());
            TESSERA_ASSERT(num_pending == 0);
        } while (compactor.next_pass());
        remove_leftovers(compactor, entries.size());
    }

    // `end` is the number of entries that were passed to the compactor
    void remove_leftovers(const ChangesetCompactor& compactor, std::size_t end)
    {
        for (std::size_t i = 0; i < end; ++i) {
            Changeset changeset = parse(entries[i]);
            if (!ChangesetCompactor::has_leftovers(changeset))
                continue;
            compactor.remove_leftovers(changeset, i + 1);
            entries[i] = encode(changeset);
        }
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
        DBRef db = DB::create(make_in_database_history(), path);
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
    // Nothing is left that the deletion could delete
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 0);
    fixture.check(history);

    // The deletion must stay if the older part of the history is not rewritten
    history = fixture.get_history();
    ChangesetCompactor compactor;
    history.compact(compactor, history.entries.size(), 5);
    fixture.check(history);
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 3);

    // Or if it was forgotten that it was seen
    history = fixture.get_history();
    history.compact(compactor = ChangesetCompactor{}, history.entries.size(), 5);
    compactor.forget();
    history.num_pending = 0;
    history.compact(compactor, history.entries.size() - 5, history.entries.size() - 5);
    history.remove_leftovers(compactor, history.entries.size());
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 1);
    fixture.check(history);

    // An object that was made again after the last deletion stays
    fixture.write([&](Group& group) {
        group.get_table("class_a")->create_object_with_primary_key("x").set(col, 7);
    });
    history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::CreateObject>(history).size(), 2);
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history).size(), 0);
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

TEST(ChangesetCompactor_IncrementsInEmbeddedObjects)
{
    Fixture fixture{test_context};
    ColKey col_number, col_child, col_children, col_dictionary;
    fixture.write([&](Group& group) {
        TableRef child = group.add_table("class_child", Table::Type::Embedded);
        col_number = child->add_column(type_Int, "number");
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col_child = table->add_column(*child, "child");
        col_children = table->add_column_list(*child, "children");
        col_dictionary = table->add_column_dictionary(*child, "dictionary");
        Obj obj = table->create_object_with_primary_key(1);
        obj.create_and_set_linked_object(col_child);
        auto list = obj.get_linklist(col_children);
        list.create_and_insert_linked_object(0);
        list.create_and_insert_linked_object(1);
        obj.get_dictionary(col_dictionary).create_and_insert_linked_object("key");
    });
    auto increment = [&](int i) {
        fixture.write([&](Group& group) {
            Obj obj = *group.get_table("class_a")->begin();
            obj.get_linked_object(col_child).add_int(col_number, i);
            auto list = obj.get_linklist(col_children);
            list.get_object(0).add_int(col_number, 10 * i);
            list.get_object(1).add_int(col_number, 100 * i);
            list.move(0, 1);
            obj.get_dictionary(col_dictionary).get_object("key").add_int(col_number, 1000 * i);
        });
    };
    for (int i = 1; i <= 10; ++i)
        increment(i);
    History history = fixture.get_history();
    CHECK_EQUAL(get_all<Instruction::AddInteger>(history).size(), 40);
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    CHECK_EQUAL(get_all<Instruction::AddInteger>(history).size(), 4);

    // An object that replaces another one starts anew
    fixture.write([&](Group& group) {
        Obj obj = *group.get_table("class_a")->begin();
        obj.create_and_set_linked_object(col_child);
        obj.get_dictionary(col_dictionary).create_and_insert_linked_object("key");
    });
    increment(1);
    increment(2);
    history = fixture.get_history();
    history.compact();
    fixture.check(history);

    // The same where the old object is not removed first. A single client does not
    // send that, but it can be left of what several did.
    history = fixture.get_history();
    Changeset changeset = parse(history.entries[11]);
    std::size_t num_removed = 0;
    for (auto i = changeset.begin(); i != changeset.end();) {
        auto update = (*i)->get_if<Instruction::Update>();
        if (update && update->value.type != Instruction::Payload::Type::ObjectValue) {
            i = changeset.erase_stable(i);
            ++num_removed;
        }
        else {
            ++i;
        }
    }
    CHECK_NOT_EQUAL(num_removed, 0);
    history.entries[11] = encode(changeset);
    SHARED_GROUP_TEST_PATH(path_1);
    SHARED_GROUP_TEST_PATH(path_2);
    DBRef db_1 = DB::create(make_in_database_history(), path_1);
    DBRef db_2 = DB::create(make_in_database_history(), path_2);
    history.apply(*db_1);
    history.compact();
    history.apply(*db_2);
    ReadTransaction rt_1{db_1};
    ReadTransaction rt_2{db_2};
    CHECK(compare_groups(rt_1, rt_2, *test_context.logger));
}

// When there is too much to remember, the objects are done in several passes.
TEST(ChangesetCompactor_ManyObjects)
{
    Fixture fixture{test_context};
    const int num_objects = 50;
    ColKey col, col_list;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column(type_Int, "number");
        col_list = table->add_column_list(type_Int, "list");
        for (int i = 0; i < num_objects; ++i)
            table->create_object_with_primary_key(i);
    });
    for (int i = 0; i < 10 * num_objects; i += 5) {
        fixture.write([&](Group& group) {
            TableRef table = group.get_table("class_a");
            for (int j = i; j < i + 5; ++j) {
                Obj obj = table->get_object_with_primary_key(j % num_objects);
                obj.set(col, j);
                auto list = obj.get_list<Int>(col_list);
                list.add(j);
                if (list.size() > 2)
                    list.remove(0);
                table->create_object_with_primary_key(num_objects + j);
                if (j >= 5)
                    table->get_object_with_primary_key(num_objects + j - 5).remove();
            }
        });
    }
    const History original = fixture.get_history();
    History history_1 = original;
    history_1.compact();
    fixture.check(history_1);
    // The schema, the objects, and the last values
    CHECK_EQUAL(history_1.num_instructions(), 3 + num_objects + 3 * num_objects + 5);
    History history_2 = original;
    history_2.compact(ChangesetCompactor{100});
    fixture.check(history_2);
    CHECK_EQUAL(history_2.num_instructions(), history_1.num_instructions());

    // An object that is too much on its own
    fixture.write([&](Group& group) {
        auto list = group.get_table("class_a")->get_object_with_primary_key(7).get_list<Int>(col_list);
        for (int i = 0; i < 50; ++i)
            list.add(i);
    });
    for (int i = 0; i < 50; ++i) {
        fixture.write([&](Group& group) {
            auto list = group.get_table("class_a")->get_object_with_primary_key(7).get_list<Int>(col_list);
            list.set(i, 2 * i);
        });
    }
    History history_3 = fixture.get_history();
    history_3.compact(ChangesetCompactor{40});
    fixture.check(history_3);
    CHECK_EQUAL(get_all<Instruction::EraseObject>(history_3).size(), 0);
}

// A changeset without objects leaves nothing to forget
TEST(ChangesetCompactor_NothingTracked)
{
    Fixture fixture{test_context};
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        table->add_column(type_Int, "number");
    });
    History history = fixture.get_history();
    std::size_t num_instructions = history.num_instructions();
    history.compact(ChangesetCompactor{0});
    fixture.check(history);
    CHECK_EQUAL(history.num_instructions(), num_instructions);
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

// Elements are added at the end and removed from the beginning for ever
TEST(ChangesetCompactor_Queue)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column_list(type_Int, "list");
        table->create_object_with_primary_key(1);
    });
    for (int i = 0; i < 50; ++i) {
        fixture.write([&](Group& group) {
            auto list = group.get_table("class_a")->begin()->get_list<Int>(col);
            list.add(i);
            if (list.size() > 3)
                list.remove(0);
        });
    }
    History history = fixture.get_history();
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), 50);

    // Interrupted after every changeset
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), 3);
    CHECK_EQUAL(get_all<Instruction::ArrayErase>(history).size(), 0);

    // The rest can be removed when there is more history
    fixture.write([&](Group& group) {
        group.get_table("class_a")->begin()->get_list<Int>(col).remove(0, 2);
    });
    History longer = fixture.get_history();
    std::copy(history.entries.begin(), history.entries.end(), longer.entries.begin());
    longer.compact();
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(longer).size(), 1);
    CHECK_EQUAL(get_all<Instruction::ArrayErase>(longer).size(), 0);
    fixture.check(longer);
}

TEST(ChangesetCompactor_ReorderedList)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column_list(type_Int, "list");
        auto list = table->create_object_with_primary_key(1).get_list<Int>(col);
        for (int i = 0; i < 5; ++i)
            list.add(i);
    });
    for (int i = 0; i < 30; ++i) {
        fixture.write([&](Group& group) {
            auto list = group.get_table("class_a")->begin()->get_list<Int>(col);
            list.move(i % 5, (i * 3 + 1) % 5 == i % 5 ? (i + 1) % 5 : (i * 3 + 1) % 5);
            list.set(i % 5, 100 + i);
        });
    }
    History history = fixture.get_history();
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    CHECK_EQUAL(get_all<Instruction::ArrayMove>(history).size(), 0);
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), 5);
    CHECK_LESS_EQUAL(get_all<Instruction::Update>(history).size(), 5);
}

// Lists inside the elements of a list, and in other places that have a path
TEST(ChangesetCompactor_NestedCollections)
{
    Fixture fixture{test_context};
    ColKey col_list, col_dict, col_child, col_ints;
    fixture.write([&](Group& group) {
        TableRef embedded = group.add_table("class_e", Table::Type::Embedded);
        col_ints = embedded->add_column_list(type_Int, "ints");
        TableRef table = group.add_table_with_primary_key("class_a", type_String, "pk");
        col_list = table->add_column_list(*embedded, "list");
        col_dict = table->add_column_dictionary(type_Mixed, "dict");
        col_child = table->add_column(*embedded, "child");
        Obj obj = table->create_object_with_primary_key("x");
        obj.get_linklist(col_list).create_and_insert_linked_object(0);
        obj.create_and_set_linked_object(col_child);
        obj.get_dictionary(col_dict).insert_collection("ints", CollectionType::List);
    });
    for (int i = 0; i < 20; ++i) {
        fixture.write([&](Group& group) {
            Obj obj = *group.get_table("class_a")->begin();
            auto change = [&](auto&& ints) {
                ints.insert(0, i);
                if (ints.size() > 2)
                    ints.remove(1);
            };
            auto list = obj.get_linklist(col_list);
            // The other element comes and goes, so that the index changes
            if (list.size() == 1)
                list.create_and_insert_linked_object(0);
            else
                list.remove(0);
            change(list.get_object(list.size() - 1).get_list<Int>(col_ints));
            change(obj.get_linked_object(col_child).get_list<Int>(col_ints));
            auto dict = obj.get_dictionary(col_dict);
            auto ints = dict.get_list("ints");
            ints->insert(0, i);
            if (ints->size() > 2)
                ints->remove(1);
            dict.insert("value", i);
        });
    }
    History history = fixture.get_history();
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), 7);
    CHECK_EQUAL(get_all<Instruction::ArrayErase>(history).size(), 0);
    // For the child, the list in the dictionary, and the value
    CHECK_LESS_EQUAL(get_all<Instruction::Update>(history).size(), 4);
}

TEST(ChangesetCompactor_Sets)
{
    Fixture fixture{test_context};
    ColKey col_ints, col_mixed;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col_ints = table->add_column_set(type_Int, "ints");
        col_mixed = table->add_column_set(type_Mixed, "mixed");
        table->create_object_with_primary_key(1);
    });
    for (int i = 0; i < 20; ++i) {
        fixture.write([&](Group& group) {
            Obj obj = *group.get_table("class_a")->begin();
            obj.get_set<Int>(col_ints).insert(i % 3);
            obj.get_set<Int>(col_ints).erase((i + 1) % 3);
        });
    }
    History history = fixture.get_history();
    history.compact();
    CHECK_EQUAL(get_all<Instruction::SetInsert>(history).size() + get_all<Instruction::SetErase>(history).size(), 2);
    fixture.check(history);

    // The set keeps the first of two numbers that are equal, so none of these can
    // go. A single client does not send the others, but several can.
    fixture.write([&](Group& group) {
        group.get_table("class_a")->begin()->get_set<Mixed>(col_mixed).insert(1);
    });
    history = fixture.get_history();
    const std::string insert_int = history.entries.back();
    Changeset changeset = parse(insert_int);
    for (Instruction* instr : changeset) {
        if (auto insert = instr->get_if<Instruction::SetInsert>())
            insert->value = Instruction::Payload{1.0};
    }
    history.entries.push_back(encode(changeset));
    history.entries.push_back(insert_int);
    history.compact();
    using Type = Instruction::Payload::Type;
    std::vector<Type> types;
    for (const auto& instr : get_all<Instruction::SetInsert>(history))
        types.push_back(instr.value.type);
    const std::vector<Type> expected = {Type::Int, Type::Double, Type::Int};
    CHECK(types.size() >= 3 && std::equal(expected.begin(), expected.end(), types.end() - 3));
    fixture.check(history);

    // The same one twice in a row is needed only once
    history.entries.push_back(insert_int);
    history.compact();
    CHECK_EQUAL(get_all<Instruction::SetInsert>(history).size(), types.size());
    fixture.check(history);

    // Numbers of different types do not keep other values from being removed
    auto num_strings = [&] {
        std::size_t n = 0;
        for (const auto& instr : get_all<Instruction::SetInsert>(history))
            n += instr.value.type == Type::String;
        for (const auto& instr : get_all<Instruction::SetErase>(history))
            n += instr.value.type == Type::String;
        return n;
    };
    for (int i = 0; i < 10; ++i) {
        fixture.write([&](Group& group) {
            auto set = group.get_table("class_a")->begin()->get_set<Mixed>(col_mixed);
            set.insert("text");
            set.insert(i % 2 == 0 ? Mixed{5} : Mixed{5.5});
            set.erase("text");
            set.erase(i % 2 == 0 ? Mixed{5} : Mixed{5.5});
        });
    }
    history = fixture.get_history();
    CHECK_EQUAL(num_strings(), 20);
    history.compact();
    CHECK_EQUAL(num_strings(), 0);
    fixture.check(history);
}

// Equal numbers of different types are the same value to a set.
TEST(ChangesetCompactor_SetsOfNumbers)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column_set(type_Mixed, "set");
        table->create_object_with_primary_key(1);
    });
    auto num_instructions = [](const History& history) {
        return get_all<Instruction::SetInsert>(history).size() + get_all<Instruction::SetErase>(history).size();
    };
    const Mixed one[] = {Mixed{1}, Mixed{1.0}, Mixed{1.0f}};
    auto change = [&](int i) {
        fixture.write([&](Group& group) {
            auto set = group.get_table("class_a")->begin()->get_set<Mixed>(col);
            set.erase(one[(i + 1) % 3]);
            set.insert(one[i % 3]);
            set.insert(Mixed{i + 0.5});
            set.erase(Mixed{i - 0.5});
        });
    };
    for (int i = 0; i < 20; ++i)
        change(i);
    History history = fixture.get_history();
    CHECK_EQUAL(num_instructions(history), 78);
    ChangesetCompactor compactor;
    for (std::size_t i = history.entries.size(); i > 0; --i) {
        history.compact(compactor, i, 1);
        fixture.check(history);
    }
    history.remove_leftovers(compactor, history.entries.size());
    CHECK_EQUAL(num_instructions(history), 2);
    fixture.check(history);

    // With decimal numbers among them, less is removed
    for (int i = 20; i < 30; ++i) {
        change(i);
        fixture.write([&](Group& group) {
            auto set = group.get_table("class_a")->begin()->get_set<Mixed>(col);
            set.erase(Mixed{1});
            set.insert(Mixed{Decimal128{1}});
            set.insert(Mixed{Decimal128{i}});
            set.erase(Mixed{i});
        });
    }
    history = fixture.get_history();
    history.compact();
    fixture.check(history);
}

// Of two equal numbers, the set keeps the first one, so a deletion between them
// decides which one it has.
TEST(ChangesetCompactor_ReplacedNumberInSet)
{
    Fixture fixture{test_context};
    ColKey col;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column_set(type_Mixed, "set");
        table->create_object_with_primary_key(1);
    });
    auto change = [&](auto&& func) {
        fixture.write([&](Group& group) {
            func(group.get_table("class_a")->begin()->get_set<Mixed>(col));
        });
    };
    change([](auto set) {
        set.insert(1.0);
    });
    change([](auto set) {
        set.erase(1);
    });
    change([](auto set) {
        set.insert(1);
    });
    History history = fixture.get_history();
    history.compact();
    SHARED_GROUP_TEST_PATH(path);
    DBRef db = DB::create(make_in_database_history(), path);
    history.apply(*db);
    ReadTransaction rt{db};
    auto set = rt.get_group().get_table("class_a")->begin()->get_set<Mixed>("set");
    if (CHECK_EQUAL(set.size(), 1))
        CHECK_EQUAL(set.get(0).get_type(), type_Int);
}

// A list that is much longer than what is remembered of it
TEST(ChangesetCompactor_LongList)
{
    Fixture fixture{test_context};
    ColKey col;
    const int num_elements = 5000;
    fixture.write([&](Group& group) {
        TableRef table = group.add_table_with_primary_key("class_a", type_Int, "pk");
        col = table->add_column_list(type_Int, "list");
        auto list = table->create_object_with_primary_key(1).get_list<Int>(col);
        for (int i = 0; i < num_elements; ++i)
            list.add(i);
    });
    for (int i = 0; i < 10; ++i) {
        fixture.write([&](Group& group) {
            auto list = group.get_table("class_a")->begin()->get_list<Int>(col);
            for (int j = 0; j < num_elements / 10; ++j) {
                list.move(j, num_elements - 1 - j);
                list.remove(j * 3);
                list.insert(j * 7, -j);
                list.set(j * 5, i);
            }
        });
    }
    for (std::size_t max_tracked : {100, 1'000'000}) {
        History history = fixture.get_history();
        ChangesetCompactor compactor{std::size_t(max_tracked)};
        history.compact(compactor, history.entries.size(), 5);
        fixture.check(history);
        history.compact(compactor, history.entries.size() - 5, history.entries.size() - 5);
        fixture.check(history);
        if (max_tracked > 100)
            CHECK_EQUAL(get_all<Instruction::ArrayInsert>(history).size(), num_elements);
    }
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
            history.num_pending = 0;
            std::size_t position = end;
            while (good && position > 0) {
                std::size_t n = random.draw_int(std::size_t(1), position);
                history.compact(compactor, position, n);
                position -= n;
                if (position == 0) {
                    history.num_pending = 0;
                    if (compactor.next_pass())
                        position = end;
                    else
                        history.remove_leftovers(compactor, end);
                }
                good = fixture.check(history);
                if (random.draw_int_mod(10) == 0)
                    break;
            }
        }
        if (!good) {
            test_context.logger->error("Failed with seed %1", seed);
            break;
        }
        history.num_pending = 0;
        history.compact();
        fixture.check(history);
        num_after += history.num_instructions();
    }
    CHECK_LESS(num_after, num_before);
}

} // unnamed namespace
