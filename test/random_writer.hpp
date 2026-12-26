#ifndef TESSERA_TEST_RANDOM_WRITER_HPP
#define TESSERA_TEST_RANDOM_WRITER_HPP

#include <string>
#include <vector>

#include <tessera/dictionary.hpp>
#include <tessera/group.hpp>
#include <tessera/list.hpp>
#include <tessera/set.hpp>
#include <tessera/table.hpp>

#include "util/random.hpp"

namespace tessera {
namespace test_util {

// Makes random changes of every kind, with few objects and property values so
// that they often hit each other.
class RandomWriter {
public:
    // The numbers are those of the cases in change().
    enum Kind {
        kind_EraseObject = 0,
        kind_Mixed = 7,
        kind_Embedded = 9,
        kind_Ints = 10,
        kind_EmbeddedList = 12,
        kind_Set = 13,
        kind_Dictionary = 14,
        kind_Link = 15,
        kind_LinkList = 16,
        kind_MixedSet = 18,
        kind_EmbeddedDictionary = 19,
        kind_LinkSet = 21,
    };

    explicit RandomWriter(Random& random)
        : m_random{random}
    {
    }

    /// Make only changes of these kinds, to fewer objects, so that they hit each
    /// other more often.
    RandomWriter(Random& random, std::vector<Kind> kinds)
        : m_random{random}
        , m_kinds{std::move(kinds)}
        , m_num_objects{2}
    {
    }

    void create_schema(Group& group)
    {
        TableRef embedded = group.add_table("class_e", Table::Type::Embedded);
        embedded->add_column(type_Int, "int");
        embedded->add_column_list(type_Int, "ints");
        embedded->add_column(type_Mixed, "mixed");
        embedded->add_column(*embedded, "child");
        embedded->add_column_list(*embedded, "children");
        embedded->add_column_dictionary(*embedded, "child dict");
        for (const char* name : {"class_a", "class_b"}) {
            TableRef table = (name[6] == 'a') ? group.add_table_with_primary_key(name, type_Int, "pk")
                                              : group.add_table_with_primary_key(name, type_String, "pk");
            table->add_column(type_Int, "int");
            table->add_column(type_Int, "int?", true);
            table->add_column(type_String, "string", true);
            table->add_column(type_Mixed, "mixed");
            table->add_column(*embedded, "embedded");
            table->add_column_list(type_Int, "ints");
            table->add_column_list(*embedded, "embeddeds");
            table->add_column_set(type_Int, "set");
            table->add_column_set(type_Mixed, "mixed set");
            table->add_column_dictionary(type_Mixed, "dict");
            table->add_column_dictionary(*embedded, "embedded dict");
        }
        for (const char* name : {"class_a", "class_b"}) {
            TableRef table = group.get_table(name);
            table->add_column(*group.get_table("class_a"), "link");
            table->add_column_list(*group.get_table("class_b"), "links");
            table->add_column_set(*group.get_table("class_b"), "link set");
        }
    }

    void write(Group& group, int max_changes = 6)
    {
        m_group = &group;
        int n = draw(max_changes) + 1;
        for (int i = 0; i < n; ++i)
            change(group);
    }

private:
    Random& m_random;
    const std::vector<Kind> m_kinds;
    const int m_num_objects = 4;
    Group* m_group = nullptr;

    int draw(int n)
    {
        return m_random.draw_int_mod(n);
    }

    Obj any_object(Table& table)
    {
        int pk = draw(m_num_objects);
        if (table.get_name() == "class_a")
            return table.create_object_with_primary_key(pk);
        return table.create_object_with_primary_key(util::format("%1", pk));
    }

    void change(Group& group)
    {
        TableRef table = group.get_table(draw(2) ? "class_a" : "class_b");
        Obj obj = any_object(*table);
        auto col = [&](const char* name) {
            return table->get_column_key(name);
        };
        switch (m_kinds.empty() ? draw(22) : int(m_kinds[draw(int(m_kinds.size()))])) {
            case 0:
            case 1:
                obj.remove();
                break;
            case 2:
                obj.set(col("int"), Int(draw(100)), draw(5) == 0);
                break;
            case 3:
            case 4:
                obj.add_int(col("int"), draw(100) - 50);
                break;
            case 5:
                if (draw(3) == 0)
                    obj.set_null(col("int?"));
                else if (draw(2) == 0 || obj.is_null(col("int?")))
                    obj.set(col("int?"), util::Optional<Int>{draw(100)});
                else
                    obj.add_int(col("int?"), draw(100));
                break;
            case 6:
                if (draw(3) == 0)
                    obj.set_null(col("string"));
                else
                    obj.set(col("string"), StringData{util::format("%1", draw(100))});
                break;
            case 7:
            case 8:
                change_mixed(obj, col("mixed"));
                break;
            case 9:
                if (draw(3) == 0)
                    obj.set_null(col("embedded"));
                else
                    change_embedded(obj, col("embedded"), 0);
                break;
            case 10:
            case 11:
                change_ints(obj.get_list<Int>(col("ints")));
                break;
            case 12:
                change_embedded_list(obj.get_linklist(col("embeddeds")), 0);
                break;
            case 13: {
                auto set = obj.get_set<Int>(col("set"));
                if (draw(6) == 0)
                    set.clear();
                else if (draw(3) == 0)
                    set.erase(draw(5));
                else
                    set.insert(draw(5));
                break;
            }
            case 14: {
                auto dict = obj.get_dictionary(col("dict"));
                std::string key = util::format("%1", draw(4));
                if (draw(6) == 0)
                    dict.clear();
                else if (draw(3) == 0)
                    dict.try_erase(StringData{key});
                else
                    dict.insert(StringData{key}, draw(100));
                break;
            }
            case 15:
                if (draw(4) == 0)
                    obj.set_null(col("link"));
                else
                    obj.set(col("link"), any_object(*group.get_table("class_a")).get_key());
                break;
            case 16:
            case 17: {
                Obj target = any_object(*group.get_table("class_b"));
                auto list = obj.get_linklist(col("links"));
                std::size_t n = list.size();
                if (draw(8) == 0)
                    list.clear();
                else if (n > 0 && draw(3) == 0)
                    list.remove(draw(int(n)));
                else if (n > 1 && draw(3) == 0)
                    move(list, n);
                else if (n > 0 && draw(3) == 0)
                    list.set(draw(int(n)), target.get_key());
                else
                    list.insert(draw(int(n + 1)), target.get_key());
                break;
            }
            case 18: {
                auto set = obj.get_set<Mixed>(col("mixed set"));
                Mixed value = draw(3) == 0 ? Mixed{Int(draw(3))} : draw(2) ? Mixed{"text"} : Mixed{};
                if (draw(3) == 0)
                    value = Mixed{double(draw(3))};
                if (draw(10) == 0)
                    set.clear();
                else if (draw(3) == 0)
                    set.erase(value);
                else
                    set.insert(value);
                break;
            }
            case 19:
            case 20:
                change_embedded_dictionary(obj.get_dictionary(col("embedded dict")), 0);
                break;
            case 21: {
                ObjKey target = any_object(*group.get_table("class_b")).get_key();
                auto set = obj.get_linkset(col("link set"));
                if (draw(10) == 0)
                    set.clear();
                else if (draw(3) == 0)
                    set.erase(target);
                else
                    set.insert(target);
                break;
            }
        }
    }

    template <class List>
    void move(List& list, std::size_t n)
    {
        std::size_t from = draw(int(n)), to = draw(int(n - 1));
        list.move(from, to < from ? to : to + 1);
    }

    void change_ints(Lst<Int> list)
    {
        std::size_t n = list.size();
        if (draw(8) == 0)
            list.clear();
        else if (n > 0 && draw(4) == 0)
            list.remove(draw(int(n)));
        else if (n > 1 && draw(4) == 0)
            move(list, n);
        else if (n > 0 && draw(3) == 0)
            list.set(draw(int(n)), draw(100));
        else
            list.insert(draw(int(n + 1)), draw(100));
    }

    void change_embedded(Obj obj, ColKey col, int depth)
    {
        Obj child =
            obj.is_null(col) || draw(6) == 0 ? obj.create_and_set_linked_object(col) : obj.get_linked_object(col);
        change_embedded(child, depth);
    }

    void change_embedded(Obj child, int depth)
    {
        ConstTableRef table = child.get_table();
        switch (draw(depth < 2 ? 7 : 4)) {
            case 0:
                child.set(table->get_column_key("int"), Int(draw(100)));
                break;
            case 1:
                child.add_int(table->get_column_key("int"), draw(100));
                break;
            case 2:
                change_ints(child.get_list<Int>(table->get_column_key("ints")));
                break;
            case 3:
                change_mixed(child, table->get_column_key("mixed"));
                break;
            case 4:
                change_embedded(child, table->get_column_key("child"), depth + 1);
                break;
            case 5:
                change_embedded_list(child.get_linklist(table->get_column_key("children")), depth + 1);
                break;
            case 6:
                change_embedded_dictionary(child.get_dictionary(table->get_column_key("child dict")), depth + 1);
                break;
        }
    }

    void change_embedded_list(LnkLst list, int depth)
    {
        std::size_t n = list.size();
        if (draw(8) == 0)
            list.clear();
        else if (n > 0 && draw(3) == 0)
            list.remove(draw(int(n)));
        else if (n > 1 && draw(4) == 0)
            move(list, n);
        else if (n > 0 && draw(6) == 0)
            change_embedded(list.create_and_set_linked_object(draw(int(n))), depth);
        else if (n > 0 && draw(3) != 0)
            change_embedded(list.get_object(draw(int(n))), depth);
        else
            list.create_and_insert_linked_object(draw(int(n + 1)));
    }

    void change_embedded_dictionary(Dictionary dict, int depth)
    {
        std::string key_string = util::format("%1", draw(3));
        StringData key{key_string};
        if (draw(10) == 0)
            dict.clear();
        else if (draw(6) == 0)
            dict.try_erase(key);
        else if (!dict.contains(key) || draw(6) == 0)
            change_embedded(dict.create_and_insert_linked_object(key), depth);
        else
            change_embedded(dict.get_object(key), depth);
    }

    void change_mixed(Obj obj, ColKey col)
    {
        Mixed value = obj.get<Mixed>(col);
        if (value.is_type(type_List) && draw(5) != 0) {
            change_mixed_list(*obj.get_list_ptr<Mixed>(col), 0);
        }
        else if (value.is_type(type_Dictionary) && draw(5) != 0) {
            change_mixed_dictionary(*obj.get_dictionary_ptr(col), 0);
        }
        else if (value.is_type(type_Int) && draw(2) == 0) {
            obj.add_int(col, draw(100));
        }
        else if (draw(5) < 2) {
            obj.set_collection(col, draw(2) ? CollectionType::Dictionary : CollectionType::List);
        }
        else {
            obj.set(col, mixed_value());
        }
    }

    Mixed mixed_value()
    {
        switch (draw(6)) {
            case 5:
                return any_object(*m_group->get_table("class_b")).get_link();
            case 0:
                return Mixed{};
            case 1:
                return Mixed{"text"};
            case 2:
                return Mixed{double(draw(100))};
            default:
                return Mixed{draw(100)};
        }
    }

    // Collections can be nested, but not without an end
    bool want_collection(int depth)
    {
        return depth < 2 && draw(3) == 0;
    }

    void change_mixed_list(Lst<Mixed>& list, int depth)
    {
        std::size_t n = list.size();
        std::size_t i = n > 0 ? draw(int(n)) : 0;
        if (n > 0 && draw(2) == 0) {
            if (list.get(i).is_type(type_List))
                return change_mixed_list(*list.get_list(i), depth + 1);
            if (list.get(i).is_type(type_Dictionary))
                return change_mixed_dictionary(*list.get_dictionary(i), depth + 1);
        }
        CollectionType type = draw(2) ? CollectionType::Dictionary : CollectionType::List;
        if (draw(10) == 0)
            list.clear();
        else if (n > 0 && draw(4) == 0)
            list.remove(i);
        else if (n > 1 && draw(4) == 0)
            move(list, n);
        else if (n > 0 && draw(3) == 0) {
            if (want_collection(depth))
                list.set_collection(i, type);
            else
                list.set(i, mixed_value());
        }
        else if (want_collection(depth))
            list.insert_collection(draw(int(n + 1)), type);
        else
            list.insert(draw(int(n + 1)), mixed_value());
    }

    void change_mixed_dictionary(Dictionary& dict, int depth)
    {
        std::string key_string = util::format("%1", draw(3));
        StringData key{key_string};
        auto value = dict.try_get(key);
        if (value && draw(3) != 0) {
            if (value->is_type(type_List))
                return change_mixed_list(*dict.get_list(key), depth + 1);
            if (value->is_type(type_Dictionary))
                return change_mixed_dictionary(*dict.get_dictionary(key), depth + 1);
        }
        if (draw(10) == 0)
            dict.clear();
        else if (draw(4) == 0)
            dict.try_erase(key);
        else if (want_collection(depth))
            dict.insert_collection(key, draw(2) ? CollectionType::Dictionary : CollectionType::List);
        else
            dict.insert(key, mixed_value());
    }
};

} // namespace test_util
} // namespace tessera

#endif // TESSERA_TEST_RANDOM_WRITER_HPP
