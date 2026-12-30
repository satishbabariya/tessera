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
#include <tessera/object-store/keypath_helpers.hpp>
#include <tessera/table.hpp>
#include <tessera/table_view.hpp>

using namespace tessera;
using namespace tessera::c;

namespace {

/// Results are changed by reading them, as that is when a query runs.
Results& check_results(const tessera_results_t* handle, const char* name, Access access = Access::Read)
{
    auto& results = const_cast<Results&>(deref(handle, name).results);
    if (!results.get_database()) // Of nothing
        throw StaleAccessor("The results are not valid any more");
    check_database(*results.get_database(), access);
    if (!results.is_valid())
        throw StaleAccessor("The results are not valid any more");
    return results;
}

bool has_objects(const Results& results)
{
    return results.get_type() == PropertyType::Object;
}

void check_has_objects(const Results& results)
{
    if (!has_objects(results))
        throw IllegalOperation("This is only for results of objects");
}

Query make_query(Database& database, const Table& table, const char* query, const tessera_query_arg_t* args,
                 size_t arg_count)
{
    if (arg_count)
        TESSERA_C_DEREF(args);
    std::vector<mpark::variant<Mixed, std::vector<Mixed>>> arguments;
    arguments.reserve(arg_count);
    for (size_t i = 0; i < arg_count; ++i) {
        auto& arg = args[i];
        if (arg.count)
            deref(arg.values, "values");
        if (!arg.is_list) {
            if (arg.count != 1)
                throw InvalidArgument(ErrorCodes::InvalidQueryArg,
                                      util::format("Argument $%1 is not a list, so it must have one value", i));
            arguments.push_back(from_c(arg.values[0]));
            continue;
        }
        std::vector<Mixed> list;
        list.reserve(arg.count);
        for (size_t j = 0; j < arg.count; ++j)
            list.push_back(from_c(arg.values[j]));
        arguments.push_back(std::move(list));
    }
    query_parser::KeyPathMapping mapping;
    populate_keypath_mapping(mapping, database);
    return table.query(query, arguments, mapping);
}

DescriptorOrdering ordering_of(Query& query)
{
    auto ordering = query.get_ordering();
    return ordering ? *ordering : DescriptorOrdering();
}

std::vector<std::string> copy_key_paths(const char* const* key_paths, size_t count)
{
    if (!count)
        throw InvalidArgument("At least one key path is required");
    TESSERA_C_DEREF(key_paths);
    std::vector<std::string> copies;
    copies.reserve(count);
    for (size_t i = 0; i < count; ++i)
        copies.emplace_back(check_string(key_paths[i], "key_paths"));
    return copies;
}

} // namespace

TESSERA_C_API tessera_errno_e tessera_query(tessera_database_t* database, tessera_class_key_t class_key,
                                            const char* query, const tessera_query_arg_t* args, size_t arg_count,
                                            tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_results);
        auto& object_schema = check_class(*source, class_key);
        auto table = source->read_group().get_table(object_schema.table_key);
        if (table->is_asymmetric())
            throw IllegalOperation("Asymmetric objects cannot be read");
        if (!query) {
            out = new tessera_results(Results(source, table));
            return;
        }
        auto parsed = make_query(*source, *table, query, args, arg_count);
        auto ordering = ordering_of(parsed);
        out = new tessera_results(Results(source, std::move(parsed), std::move(ordering)));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_query(const tessera_results_t* results, const char* query,
                                                    const tessera_query_arg_t* args, size_t arg_count,
                                                    tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        TESSERA_C_STRING(query);
        auto& out = TESSERA_C_DEREF(out_results);
        check_has_objects(source);
        auto parsed = make_query(*source.get_database(), *source.get_table(), query, args, arg_count);
        auto ordering = ordering_of(parsed);
        auto filtered = source.filter(std::move(parsed));
        out = new tessera_results(filtered.apply_ordering(std::move(ordering)));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_sort(const tessera_results_t* results, const char* const* key_paths,
                                                   const bool* ascending, size_t key_path_count,
                                                   tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_results);
        auto names = copy_key_paths(key_paths, key_path_count);
        TESSERA_C_DEREF(ascending);
        std::vector<std::pair<std::string, bool>> order;
        order.reserve(names.size());
        for (size_t i = 0; i < names.size(); ++i)
            order.emplace_back(std::move(names[i]), ascending[i]);
        out = new tessera_results(source.sort(order));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_distinct(const tessera_results_t* results, const char* const* key_paths,
                                                       size_t key_path_count, tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_results);
        out = new tessera_results(source.distinct(copy_key_paths(key_paths, key_path_count)));
    });
}

TESSERA_C_API bool tessera_results_is_valid(const tessera_results_t* results)
{
    try {
        check_results(results, "results");
        return true;
    }
    catch (...) {
        return false;
    }
}

TESSERA_C_API tessera_errno_e tessera_results_count(tessera_results_t* results, size_t* out_count)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_count);
        out = source.size();
    });
}

TESSERA_C_API tessera_errno_e tessera_results_get_value(tessera_results_t* results, size_t index,
                                                        tessera_value_t* out_value)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_value);
        out = to_c(source.get_any(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_get_object(tessera_results_t* results, size_t index,
                                                         tessera_object_t** out_object)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_object);
        auto value = source.get_any(index);
        if (!value.is_null() && !value.is_type(type_TypedLink))
            throw InvalidArgument(ErrorCodes::TypeMismatch, "The value is not an object");
        out = value.is_null() ? nullptr : new_object(source.get_database(), value.get_link());
    });
}

TESSERA_C_API tessera_errno_e tessera_results_get_list(tessera_results_t* results, size_t index,
                                                       tessera_list_t** out_list)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_list);
        if (!source.get_any(index).is_type(type_List))
            throw InvalidArgument(ErrorCodes::TypeMismatch, "The value is not a list");
        out = new tessera_list(source.get_list(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_get_dictionary(tessera_results_t* results, size_t index,
                                                             tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_dictionary);
        if (!source.get_any(index).is_type(type_Dictionary))
            throw InvalidArgument(ErrorCodes::TypeMismatch, "The value is not a dictionary");
        out = new tessera_dictionary(source.get_dictionary(index));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_find_value(tessera_results_t* results, const tessera_value_t* value,
                                                         size_t* out_index)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto input = from_c(TESSERA_C_DEREF(value));
        auto& out = TESSERA_C_DEREF(out_index);
        size_t index = not_found;
        if (has_objects(source) && !source.get_collection()) {
            // Core assumes that the object exists
            if (input.is_type(type_TypedLink) && input.get_link().get_table_key() == source.get_table()->get_key() &&
                source.get_table()->is_valid(input.get_link().get_obj_key()))
                index = source.index_of(input);
        }
        else if (auto& collection = source.get_collection();
                 collection && is_searchable(*collection->get_table(), collection->get_col_key(), input)) {
            index = source.index_of(input);
        }
        out = index == not_found ? SIZE_MAX : index;
    });
}

TESSERA_C_API tessera_errno_e tessera_results_snapshot(const tessera_results_t* results,
                                                       tessera_results_t** out_snapshot)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_snapshot);
        check_has_objects(source);
        out = new tessera_results(source.snapshot());
    });
}

TESSERA_C_API tessera_errno_e tessera_results_delete_all(tessera_results_t* results)
{
    return guard([&] {
        auto& target = check_results(results, "results", Access::Write);
        check_has_objects(target);
        if (auto collection = target.get_collection(); collection && collection->get_col_key().is_dictionary())
            target.get_tableview().clear(); // Results::clear() leaves the objects
        else
            target.clear();
    });
}

TESSERA_C_API tessera_errno_e tessera_results_aggregate(tessera_results_t* results, tessera_aggregate_e aggregate,
                                                        tessera_property_key_t property, tessera_value_t* out_value)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_value);
        ColKey column;
        if (has_objects(source)) {
            column = ColKey(property);
            auto table = source.get_table();
            table->check_column(column);
            if (column.is_collection() || column.get_type() == col_type_BackLink)
                throw IllegalOperation("Only properties with a single value can be aggregated");
        }
        std::optional<Mixed> value;
        switch (aggregate) {
            case TESSERA_AGGREGATE_MIN:
                value = source.min(column);
                break;
            case TESSERA_AGGREGATE_MAX:
                value = source.max(column);
                break;
            case TESSERA_AGGREGATE_SUM:
                value = source.sum(column);
                break;
            case TESSERA_AGGREGATE_AVERAGE:
                value = source.average(column);
                break;
            default:
                throw InvalidArgument(util::format("Unknown aggregate: %1", int(aggregate)));
        }
        out = to_c(value.value_or(Mixed()));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_freeze(tessera_results_t* results, const tessera_database_t* frozen,
                                                     tessera_results_t** out_results)
{
    return guard([&] {
        auto& source = check_results(results, "results");
        auto& out = TESSERA_C_DEREF(out_results);
        auto& database = check_frozen(*source.get_database(), frozen);
        if (auto& collection = source.get_collection()) {
            auto& group = database->read_group();
            auto table_key = collection->get_table()->get_key();
            if (!group.table_is_public(table_key) ||
                !group.get_table(table_key)->is_valid(collection->get_owner_key())) {
                out = nullptr;
                return;
            }
        }
        out = new tessera_results(source.freeze(database));
    });
}
