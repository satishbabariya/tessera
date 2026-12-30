/*************************************************************************
 *
 * Copyright 2026 The Tessera Authors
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

#include <tessera/c/internal.hpp>

#include <tessera/dictionary.hpp>
#include <tessera/group.hpp>
#include <tessera/list.hpp>
#include <tessera/set.hpp>
#include <tessera/table.hpp>

using namespace tessera;
using namespace tessera::c;
using ObjectSet = object_store::Set;
using ObjectDictionary = object_store::Dictionary;

namespace tessera::c {

namespace {

void check_link(const Group& group, ObjLink link)
{
    if (!group.table_is_public(link.get_table_key()))
        throw NoSuchTable();
    auto table = group.get_table(link.get_table_key());
    if (table->is_embedded())
        throw IllegalOperation("An embedded object belongs to one object: use the functions named *_embedded");
    if (table->is_asymmetric())
        throw IllegalOperation("There can be no links to asymmetric objects");
    if (link.is_unresolved() || !table->is_valid(link.get_obj_key()))
        throw KeyNotFound("The object to link to does not exist");
}

[[noreturn]] void throw_wrong_type(const Table& table, ColKey column)
{
    throw InvalidArgument(ErrorCodes::TypeMismatch,
                          util::format("The value has the wrong type for '%1.%2'", table.get_class_name(),
                                       table.get_column_name(column)));
}

} // namespace

void check_assignable(const Table& table, ColKey column, const Mixed& value)
{
    if (value.is_null()) {
        if (!column.is_nullable()) // Which lists and sets of objects never are
            throw NotNullable(table.get_class_name(), table.get_column_name(column));
        return;
    }
    if (value.is_type(type_String) && value.get_string().size() > Table::max_string_size)
        throw InvalidArgument(ErrorCodes::LimitExceeded, "The string is too long");
    if (value.is_type(type_Binary) && value.get_binary().size() > Table::max_binary_size)
        throw InvalidArgument(ErrorCodes::LimitExceeded, "The binary data is too long");

    auto type = column.get_type();
    if (value.is_type(type_TypedLink)) {
        if (type != col_type_Link && type != col_type_Mixed)
            throw_wrong_type(table, column);
        auto link = value.get_link();
        if (type == col_type_Link && link.get_table_key() != table.get_opposite_table_key(column)) {
            throw InvalidArgument(ErrorCodes::ObjectTypeMismatch,
                                  util::format("'%1.%2' is for objects of class '%3'", table.get_class_name(),
                                               table.get_column_name(column),
                                               table.get_opposite_table(column)->get_class_name()));
        }
        check_link(*table.get_parent_group(), link);
        return;
    }
    if (type != col_type_Mixed && value.get_type() != DataType(type))
        throw_wrong_type(table, column);
}

bool is_searchable(const Table& table, ColKey column, const Mixed& value)
{
    if (value.is_null())
        return column.is_nullable();
    auto type = column.get_type();
    if (type == col_type_Mixed)
        return true;
    if (type == col_type_Link) {
        return value.is_type(type_TypedLink) &&
               value.get_link().get_table_key() == table.get_opposite_table_key(column);
    }
    return value.get_type() == DataType(type);
}

tessera_object_t* new_object(const std::shared_ptr<Database>& database, const Obj& obj)
{
    if (!obj.is_valid())
        return nullptr;
    check_class(*database, obj.get_table()->get_key().value); // Object leaves that to its callers
    return new tessera_object(Object(database, obj));
}

tessera_object_t* new_object(const std::shared_ptr<Database>& database, ObjLink link)
{
    check_class(*database, link.get_table_key().value);
    if (link.is_unresolved())
        return nullptr;
    auto table = database->read_group().get_table(link.get_table_key());
    return new_object(database, table->try_get_object(link.get_obj_key()));
}

} // namespace tessera::c

namespace {

struct ObjectAccess {
    const std::shared_ptr<Database>& database;
    Obj& obj;
    const Table& table;
    ColKey column;
};

/// Check all that core does not, and give what is needed to use a property.
ObjectAccess check_object(const tessera_object_t* handle, tessera_property_key_t property, const char* name,
                          Access access = Access::Read)
{
    auto& object = const_cast<Object&>(deref(handle, name).object);
    check_database(*object.get_database(), access);
    object.verify_attached();
    ColKey column(property);
    auto& table = *object.get_obj().get_table().unchecked_ptr();
    table.check_column(column);
    return {object.get_database(), object.get_obj(), table, column};
}

[[noreturn]] void throw_wrong_kind(const ObjectAccess& access, const char* expected)
{
    if (access.column.get_type() == col_type_BackLink) {
        throw InvalidArgument(ErrorCodes::TypeMismatch, "This property has linking objects: use "
                                                        "tessera_object_get_linking_objects()");
    }
    throw InvalidArgument(ErrorCodes::TypeMismatch,
                          util::format("'%1.%2' is not %3", access.table.get_class_name(),
                                       access.table.get_column_name(access.column), expected));
}

void check_single_value(const ObjectAccess& access)
{
    if (access.column.is_collection())
        throw_wrong_kind(access, "a single value, but a collection");
    if (access.column.get_type() == col_type_BackLink)
        throw_wrong_kind(access, "a single value");
}

void check_mixed(const ObjectAccess& access)
{
    if (access.column.is_collection() || access.column.get_type() != col_type_Mixed)
        throw_wrong_kind(access, "a mixed property");
}

/// The property is a collection of this kind, or a mixed one that has such a collection now.
bool has_collection(const ObjectAccess& access, bool is_kind, DataType type_in_mixed)
{
    auto column = access.column;
    if (column.get_type() == col_type_BackLink)
        return false;
    if (column.is_collection())
        return is_kind;
    return column.get_type() == col_type_Mixed && access.obj.get_any(column).is_type(type_in_mixed);
}

void check_index(size_t index, size_t limit)
{
    if (index >= limit)
        throw OutOfBounds("collection", index, limit);
}

template <typename Collection>
ColKey column_of(const Collection& collection)
{
    return collection.get_impl().get_col_key();
}

template <typename Collection>
tessera_value_t collection_value(const Collection& collection, const Mixed& value)
{
    auto& impl = collection.get_impl();
    auto column = impl.get_col_key();
    return to_c(value,
                column.get_type() == col_type_Link ? impl.get_table()->get_opposite_table_key(column) : TableKey());
}

template <typename Collection>
Mixed collection_input(const Collection& collection, const tessera_value_t& value)
{
    auto input = from_c(value);
    check_assignable(*collection.get_impl().get_table(), column_of(collection), input);
    return input;
}

template <typename Collection>
size_t find_in(const Collection& collection, const tessera_value_t& value)
{
    auto input = from_c(value);
    if (!is_searchable(*collection.get_impl().get_table(), column_of(collection), input))
        return SIZE_MAX;
    auto index = collection.find_any(input);
    return index == not_found ? SIZE_MAX : index;
}

template <typename Collection>
void check_embedded(const Collection& collection)
{
    if (column_of(collection).get_type() != col_type_Link || !collection.get_impl().get_target_table()->is_embedded())
        throw IllegalOperation("This is not a collection of embedded objects");
}

template <typename Collection>
void check_nesting(const Collection& collection)
{
    if (column_of(collection).get_type() != col_type_Mixed)
        throw InvalidArgument(ErrorCodes::TypeMismatch, "Only a collection of mixed values can have collections");
}

template <typename Collection, typename Key>
void check_nested(const Collection& collection, const Key& key, DataType type)
{
    std::optional<Mixed> value;
    if constexpr (std::is_same_v<Key, size_t>) {
        check_index(key, collection.size());
        value = collection.get_any(key);
    }
    else {
        value = collection.try_get_any(key);
    }
    if (!value)
        throw KeyNotFound("There is no such entry");
    if (!value->is_type(type)) {
        throw InvalidArgument(ErrorCodes::TypeMismatch,
                              type == type_List ? "The value is not a list" : "The value is not a dictionary");
    }
}

template <typename Collection>
bool is_valid(const Collection& collection) noexcept
{
    try {
        return !collection.get_database()->is_closed() && collection.is_valid();
    }
    catch (...) { // On another thread
        return false;
    }
}

template <typename Handle, typename Collection>
Handle* freeze(const Collection& collection, const tessera_database_t* frozen)
{
    auto& database = check_frozen(*collection.get_database(), frozen);
    collection.verify_attached();
    try {
        auto copy = collection.freeze(database);
        return copy.is_valid() ? new Handle(std::move(copy)) : nullptr;
    }
    // The object may be there, but its class or what the collection is in may not
    catch (const Exception& e) {
        if (e.code() != ErrorCodes::NoSuchTable && e.code() != ErrorCodes::KeyNotFound &&
            e.code() != ErrorCodes::InvalidProperty && e.code() != ErrorCodes::InvalidArgument &&
            e.code() != ErrorCodes::OutOfBounds)
            throw;
        return nullptr;
    }
}

/// The primary key of an object never changes, except in a migration.
bool is_primary_key(const tessera_object_t& handle, const ObjectAccess& access)
{
    auto property = handle.object.get_object_schema().primary_key_property();
    return property && property->column_key == access.column;
}

struct PrimaryKey {
    Table& table;
    ColKey column;
    Mixed value;
    /// In a migration, the primary key of a class may still have to change. The file then does not know it yet.
    bool is_known;

    ObjKey find() const
    {
        return is_known ? table.find_primary_key(value) : table.find_first(column, value);
    }
};

PrimaryKey check_primary_key(Database& database, tessera_class_key_t class_key, const tessera_value_t& value)
{
    auto& object_schema = check_class(database, class_key);
    auto property = object_schema.primary_key_property();
    if (!property) {
        throw InvalidArgument(ErrorCodes::UnexpectedPrimaryKey,
                              util::format("Class '%1' has no primary key", object_schema.name));
    }
    auto table = database.read_group().get_table(object_schema.table_key);
    PrimaryKey key{const_cast<Table&>(*table.unchecked_ptr()), property->column_key, from_c(value), false};
    check_assignable(key.table, key.column, key.value);
    key.is_known = table->get_primary_key_column() == key.column;
    return key;
}

} // namespace

// ---- Objects

TESSERA_C_API tessera_errno_e tessera_object_create(tessera_database_t* database, tessera_class_key_t class_key,
                                                    tessera_object_t** out_object)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_object);
        auto& object_schema = check_class(*target, class_key);
        target->verify_in_write();
        auto table = target->read_group().get_table(object_schema.table_key);
        if (table->is_embedded())
            throw IllegalOperation("An embedded object belongs to one object: use the functions named *_embedded");
        if (!object_schema.primary_key.empty() || table->get_primary_key_column())
            throw MissingPrimaryKeyException(object_schema.name);
        out = new_object(target, table->create_object());
    });
}

TESSERA_C_API tessera_errno_e tessera_object_create_with_primary_key(tessera_database_t* database,
                                                                     tessera_class_key_t class_key,
                                                                     const tessera_value_t* primary_key,
                                                                     tessera_object_t** out_object, bool* out_created)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(database).database;
        auto& value = TESSERA_C_DEREF(primary_key);
        auto& out = TESSERA_C_DEREF(out_object);
        auto key = check_primary_key(*target, class_key, value);
        target->verify_in_write();
        bool created = false;
        Obj obj;
        if (key.is_known) {
            obj = key.table.create_object_with_primary_key(key.value, &created);
        }
        else if (auto existing = key.find()) {
            obj = key.table.get_object(existing);
        }
        else {
            obj = key.table.create_object();
            obj.set_any(key.column, key.value);
            created = true;
        }
        out = new_object(target, obj);
        if (out_created)
            *out_created = created;
    });
}

TESSERA_C_API tessera_errno_e tessera_object_find(tessera_database_t* database, tessera_class_key_t class_key,
                                                  const tessera_value_t* primary_key, tessera_object_t** out_object)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(database).database;
        auto& value = TESSERA_C_DEREF(primary_key);
        auto& out = TESSERA_C_DEREF(out_object);
        auto key = check_primary_key(*source, class_key, value);
        auto found = key.find();
        out = found ? new_object(source, key.table.try_get_object(found)) : nullptr;
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get(tessera_database_t* database, tessera_link_t link,
                                                 tessera_object_t** out_object)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_object);
        out = new_object(source, ObjLink(TableKey(link.class_key), ObjKey(link.object_key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_link(const tessera_object_t* object, tessera_link_t* out_link)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(object).object;
        auto& out = TESSERA_C_DEREF(out_link);
        check_database(*source.get_database());
        source.verify_attached();
        out = to_c(source.get_obj().get_link()).as.link;
    });
}

TESSERA_C_API bool tessera_object_is_valid(const tessera_object_t* object)
{
    try {
        if (!object)
            return false;
        check_database(*object->object.get_database());
        return object->object.is_valid();
    }
    catch (...) {
        return false;
    }
}

TESSERA_C_API tessera_errno_e tessera_object_delete(tessera_object_t* object)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(object).object;
        check_database(*target.get_database(), Access::Write);
        target.verify_attached();
        target.get_obj().remove();
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_value(const tessera_object_t* object,
                                                       tessera_property_key_t property, tessera_value_t* out_value)
{
    return guard([&] {
        auto access = check_object(object, property, "object");
        auto& out = TESSERA_C_DEREF(out_value);
        check_single_value(access);
        out = to_c(access.obj.get_any(access.column), access.column.get_type() == col_type_Link
                                                          ? access.table.get_opposite_table_key(access.column)
                                                          : TableKey());
    });
}

TESSERA_C_API tessera_errno_e tessera_object_set_value(tessera_object_t* object, tessera_property_key_t property,
                                                       const tessera_value_t* value)
{
    return guard([&] {
        auto access = check_object(object, property, "object", Access::Write);
        auto input = from_c(TESSERA_C_DEREF(value));
        check_single_value(access);
        if (is_primary_key(*object, access) && !access.database->is_in_migration()) {
            auto& object_schema = object->object.get_object_schema();
            throw ModifyPrimaryKeyException(object_schema.name, object_schema.primary_key);
        }
        check_assignable(access.table, access.column, input);
        if (access.column.get_type() == col_type_Link && !input.is_null())
            input = input.get_link().get_obj_key();
        access.obj.set_any(access.column, input);
    });
}

TESSERA_C_API tessera_errno_e tessera_object_add_int(tessera_object_t* object, tessera_property_key_t property,
                                                     int64_t amount)
{
    return guard([&] {
        auto access = check_object(object, property, "object", Access::Write);
        check_single_value(access);
        if (is_primary_key(*object, access)) {
            auto& object_schema = object->object.get_object_schema();
            throw ModifyPrimaryKeyException(object_schema.name, object_schema.primary_key);
        }
        access.obj.add_int(access.column, amount);
    });
}

TESSERA_C_API tessera_errno_e tessera_object_set_embedded(tessera_object_t* object, tessera_property_key_t property,
                                                          tessera_object_t** out_embedded)
{
    return guard([&] {
        auto access = check_object(object, property, "object", Access::Write);
        auto& out = TESSERA_C_DEREF(out_embedded);
        check_single_value(access);
        if (access.column.get_type() != col_type_Link ||
            !access.table.get_opposite_table(access.column)->is_embedded())
            throw_wrong_kind(access, "an embedded object");
        out = new_object(access.database, access.obj.create_and_set_linked_object(access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_list(tessera_object_t* object, tessera_property_key_t property,
                                                      tessera_list_t** out_list)
{
    return guard([&] {
        auto access = check_object(object, property, "object");
        auto& out = TESSERA_C_DEREF(out_list);
        if (!has_collection(access, access.column.is_list(), type_List))
            throw_wrong_kind(access, "a list");
        out = new tessera_list(List(access.database, access.obj, access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_set(tessera_object_t* object, tessera_property_key_t property,
                                                     tessera_set_t** out_set)
{
    return guard([&] {
        auto access = check_object(object, property, "object");
        auto& out = TESSERA_C_DEREF(out_set);
        if (access.column.get_type() == col_type_BackLink || !access.column.is_set())
            throw_wrong_kind(access, "a set");
        out = new tessera_set(ObjectSet(access.database, access.obj, access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_dictionary(tessera_object_t* object, tessera_property_key_t property,
                                                            tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto access = check_object(object, property, "object");
        auto& out = TESSERA_C_DEREF(out_dictionary);
        if (!has_collection(access, access.column.is_dictionary(), type_Dictionary))
            throw_wrong_kind(access, "a dictionary");
        out = new tessera_dictionary(ObjectDictionary(access.database, access.obj, access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_set_list(tessera_object_t* object, tessera_property_key_t property,
                                                      tessera_list_t** out_list)
{
    return guard([&] {
        auto access = check_object(object, property, "object", Access::Write);
        auto& out = TESSERA_C_DEREF(out_list);
        check_mixed(access);
        access.obj.set_collection(access.column, CollectionType::List);
        out = new tessera_list(List(access.database, access.obj, access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_set_dictionary(tessera_object_t* object, tessera_property_key_t property,
                                                            tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto access = check_object(object, property, "object", Access::Write);
        auto& out = TESSERA_C_DEREF(out_dictionary);
        check_mixed(access);
        access.obj.set_collection(access.column, CollectionType::Dictionary);
        out = new tessera_dictionary(ObjectDictionary(access.database, access.obj, access.column));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_get_linking_objects(tessera_object_t* object,
                                                                 tessera_property_key_t property,
                                                                 tessera_results_t** out_results)
{
    return guard([&] {
        auto access = check_object(object, property, "object");
        auto& out = TESSERA_C_DEREF(out_results);
        if (access.column.get_type() != col_type_BackLink)
            throw_wrong_kind(access, "a property with linking objects");
        out = new tessera_results(Results(access.database, access.obj,
                                          access.table.get_opposite_table_key(access.column),
                                          access.table.get_opposite_column(access.column)));
    });
}

TESSERA_C_API tessera_errno_e tessera_object_to_json(const tessera_object_t* object, char** out_json)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(object).object;
        auto& out = TESSERA_C_DEREF(out_json);
        check_database(*source.get_database());
        source.verify_attached();
        out = copy_string(source.get_obj().to_string());
    });
}

TESSERA_C_API tessera_errno_e tessera_object_freeze(const tessera_object_t* object, const tessera_database_t* frozen,
                                                    tessera_object_t** out_object)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(object).object;
        auto& out = TESSERA_C_DEREF(out_object);
        auto& database = check_frozen(*source.get_database(), frozen);
        source.verify_attached();
        auto link = source.get_obj().get_link();
        bool has_class = database->read_group().table_is_public(link.get_table_key());
        out = has_class ? new_object(database, link) : nullptr;
    });
}

// ---- Lists

TESSERA_C_API bool tessera_list_is_valid(const tessera_list_t* list)
{
    return list && is_valid(list->collection);
}

TESSERA_C_API tessera_errno_e tessera_list_count(const tessera_list_t* list, size_t* out_count)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_count);
        check_collection(source);
        out = source.size();
    });
}

TESSERA_C_API tessera_errno_e tessera_list_get_value(const tessera_list_t* list, size_t index,
                                                     tessera_value_t* out_value)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_value);
        check_collection(source);
        check_index(index, source.size());
        out = collection_value(source, source.get_any(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_set_value(tessera_list_t* list, size_t index, const tessera_value_t* value)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& input = TESSERA_C_DEREF(value);
        check_collection(target, Access::Write);
        check_index(index, target.size());
        target.set_any(index, collection_input(target, input));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_insert_value(tessera_list_t* list, size_t index,
                                                        const tessera_value_t* value)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& input = TESSERA_C_DEREF(value);
        check_collection(target, Access::Write);
        check_index(index, target.size() + 1);
        target.insert_any(index, collection_input(target, input));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_find_value(const tessera_list_t* list, const tessera_value_t* value,
                                                      size_t* out_index)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& input = TESSERA_C_DEREF(value);
        auto& out = TESSERA_C_DEREF(out_index);
        check_collection(source);
        out = find_in(source, input);
    });
}

TESSERA_C_API tessera_errno_e tessera_list_erase(tessera_list_t* list, size_t index)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        check_collection(target, Access::Write);
        check_index(index, target.size());
        target.remove(index);
    });
}

TESSERA_C_API tessera_errno_e tessera_list_move(tessera_list_t* list, size_t from_index, size_t to_index)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        check_collection(target, Access::Write);
        check_index(from_index, target.size());
        check_index(to_index, target.size());
        target.move(from_index, to_index);
    });
}

TESSERA_C_API tessera_errno_e tessera_list_clear(tessera_list_t* list)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        check_collection(target, Access::Write);
        target.remove_all();
    });
}

TESSERA_C_API tessera_errno_e tessera_list_insert_embedded(tessera_list_t* list, size_t index,
                                                           tessera_object_t** out_embedded)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_embedded);
        check_collection(target, Access::Write);
        check_embedded(target);
        check_index(index, target.size() + 1);
        out = new_object(target.get_database(), target.insert_embedded(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_set_embedded(tessera_list_t* list, size_t index,
                                                        tessera_object_t** out_embedded)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_embedded);
        check_collection(target, Access::Write);
        check_embedded(target);
        check_index(index, target.size());
        out = new_object(target.get_database(), target.set_embedded(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_insert_list(tessera_list_t* list, size_t index, tessera_list_t** out_list)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_list);
        check_collection(target, Access::Write);
        check_nesting(target);
        check_index(index, target.size() + 1);
        target.insert_collection(index, CollectionType::List);
        out = new tessera_list(target.get_list(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_insert_dictionary(tessera_list_t* list, size_t index,
                                                             tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_dictionary);
        check_collection(target, Access::Write);
        check_nesting(target);
        check_index(index, target.size() + 1);
        target.insert_collection(index, CollectionType::Dictionary);
        out = new tessera_dictionary(target.get_dictionary(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_get_list(const tessera_list_t* list, size_t index,
                                                    tessera_list_t** out_list)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_list);
        check_collection(source);
        check_nested(source, index, type_List);
        out = new tessera_list(source.get_list(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_get_dictionary(const tessera_list_t* list, size_t index,
                                                          tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_dictionary);
        check_collection(source);
        check_nested(source, index, type_Dictionary);
        out = new tessera_dictionary(source.get_dictionary(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_to_results(const tessera_list_t* list, tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_results);
        check_collection(source);
        out = new tessera_results(source.as_results());
    });
}

TESSERA_C_API tessera_errno_e tessera_list_freeze(const tessera_list_t* list, const tessera_database_t* frozen,
                                                  tessera_list_t** out_list)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(list).collection;
        auto& out = TESSERA_C_DEREF(out_list);
        out = freeze<tessera_list>(source, frozen);
    });
}

// ---- Sets

TESSERA_C_API bool tessera_set_is_valid(const tessera_set_t* set)
{
    return set && is_valid(set->collection);
}

TESSERA_C_API tessera_errno_e tessera_set_count(const tessera_set_t* set, size_t* out_count)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(set).collection;
        auto& out = TESSERA_C_DEREF(out_count);
        check_collection(source);
        out = source.size();
    });
}

TESSERA_C_API tessera_errno_e tessera_set_get_value(const tessera_set_t* set, size_t index,
                                                    tessera_value_t* out_value)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(set).collection;
        auto& out = TESSERA_C_DEREF(out_value);
        check_collection(source);
        check_index(index, source.size());
        out = collection_value(source, source.get_any(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_set_insert_value(tessera_set_t* set, const tessera_value_t* value,
                                                       bool* out_inserted)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(set).collection;
        auto& input = TESSERA_C_DEREF(value);
        check_collection(target, Access::Write);
        bool inserted = target.insert_any(collection_input(target, input)).second;
        if (out_inserted)
            *out_inserted = inserted;
    });
}

TESSERA_C_API tessera_errno_e tessera_set_erase_value(tessera_set_t* set, const tessera_value_t* value,
                                                      bool* out_erased)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(set).collection;
        auto input = from_c(TESSERA_C_DEREF(value));
        check_collection(target, Access::Write);
        bool erased = is_searchable(*target.get_impl().get_table(), column_of(target), input) &&
                      target.remove_any(input).second;
        if (out_erased)
            *out_erased = erased;
    });
}

TESSERA_C_API tessera_errno_e tessera_set_find_value(const tessera_set_t* set, const tessera_value_t* value,
                                                     size_t* out_index)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(set).collection;
        auto& input = TESSERA_C_DEREF(value);
        auto& out = TESSERA_C_DEREF(out_index);
        check_collection(source);
        out = find_in(source, input);
    });
}

TESSERA_C_API tessera_errno_e tessera_set_clear(tessera_set_t* set)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(set).collection;
        check_collection(target, Access::Write);
        target.remove_all();
    });
}

TESSERA_C_API tessera_errno_e tessera_set_to_results(const tessera_set_t* set, tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(set).collection;
        auto& out = TESSERA_C_DEREF(out_results);
        check_collection(source);
        out = new tessera_results(source.as_results());
    });
}

TESSERA_C_API tessera_errno_e tessera_set_freeze(const tessera_set_t* set, const tessera_database_t* frozen,
                                                 tessera_set_t** out_set)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(set).collection;
        auto& out = TESSERA_C_DEREF(out_set);
        out = freeze<tessera_set>(source, frozen);
    });
}

// ---- Dictionaries

TESSERA_C_API bool tessera_dictionary_is_valid(const tessera_dictionary_t* dictionary)
{
    return dictionary && is_valid(dictionary->collection);
}

TESSERA_C_API tessera_errno_e tessera_dictionary_count(const tessera_dictionary_t* dictionary, size_t* out_count)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_count);
        check_collection(source);
        out = source.size();
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_get_entry(const tessera_dictionary_t* dictionary, size_t index,
                                                           tessera_string_t* out_key, tessera_value_t* out_value)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        check_collection(source);
        check_index(index, source.size());
        auto [key, value] = source.get_pair(index);
        if (out_key)
            *out_key = to_c(key);
        if (out_value)
            *out_value = collection_value(source, value);
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_get_value(const tessera_dictionary_t* dictionary,
                                                           tessera_string_t key, tessera_value_t* out_value,
                                                           bool* out_found)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_value);
        check_collection(source);
        auto value = source.try_get_any(from_c(key));
        out = collection_value(source, value.value_or(Mixed()));
        if (out_found)
            *out_found = bool(value);
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_set_value(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                           const tessera_value_t* value)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        auto& input = TESSERA_C_DEREF(value);
        check_collection(target, Access::Write);
        target.insert_any(from_c(key), collection_input(target, input));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_erase(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                       bool* out_erased)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        check_collection(target, Access::Write);
        bool erased = target.try_erase(from_c(key));
        if (out_erased)
            *out_erased = erased;
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_clear(tessera_dictionary_t* dictionary)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        check_collection(target, Access::Write);
        target.remove_all();
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_set_embedded(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                              tessera_object_t** out_embedded)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_embedded);
        check_collection(target, Access::Write);
        check_embedded(target);
        out = new_object(target.get_database(), target.insert_embedded(from_c(key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_set_list(tessera_dictionary_t* dictionary, tessera_string_t key,
                                                          tessera_list_t** out_list)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_list);
        check_collection(target, Access::Write);
        check_nesting(target);
        target.insert_collection(from_c(key), CollectionType::List);
        out = new tessera_list(target.get_list(from_c(key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_set_dictionary(tessera_dictionary_t* dictionary,
                                                                tessera_string_t key,
                                                                tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_dictionary);
        check_collection(target, Access::Write);
        check_nesting(target);
        target.insert_collection(from_c(key), CollectionType::Dictionary);
        out = new tessera_dictionary(target.get_dictionary(from_c(key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_get_list(const tessera_dictionary_t* dictionary,
                                                          tessera_string_t key, tessera_list_t** out_list)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_list);
        check_collection(source);
        check_nested(source, from_c(key), type_List);
        out = new tessera_list(source.get_list(from_c(key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_get_dictionary(const tessera_dictionary_t* dictionary,
                                                                tessera_string_t key,
                                                                tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_dictionary);
        check_collection(source);
        check_nested(source, from_c(key), type_Dictionary);
        out = new tessera_dictionary(source.get_dictionary(from_c(key)));
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_to_results(const tessera_dictionary_t* dictionary,
                                                            tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_results);
        check_collection(source);
        out = new tessera_results(source.as_results());
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_freeze(const tessera_dictionary_t* dictionary,
                                                        const tessera_database_t* frozen,
                                                        tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        auto& out = TESSERA_C_DEREF(out_dictionary);
        out = freeze<tessera_dictionary>(source, frozen);
    });
}
