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
#include <tessera/object-store/index_set.hpp>
#include <tessera/table.hpp>

using namespace tessera;
using namespace tessera::c;

/// Lives as long as the call of the callback.
struct tessera_changes {
    /// For lists, sets and results
    const CollectionChangeSet* collection = nullptr;
    /// For objects
    const CollectionChangeSet* object = nullptr;
    /// For dictionaries
    const DictionaryChangeSet* dictionary = nullptr;
};

namespace {

/// What all functions named *_on_change() get.
struct Callback {
    tessera_on_change_func_t function;
    Userdata userdata;

    void operator()(const tessera_changes& changes) const
    {
        // The callback can release the subscription, and this with it
        auto keep_alive = userdata;
        function(keep_alive.get(), &changes);
    }
};

std::optional<KeyPathArray> make_key_paths(Database& database, ConstTableRef table, const char* const* key_paths,
                                           size_t count)
{
    if (!count)
        return std::nullopt;
    TESSERA_C_DEREF(key_paths);
    if (!table)
        throw InvalidArgument("Key paths are only for objects, and collections and results of objects");
    std::vector<const char*> checked;
    checked.reserve(count);
    for (size_t i = 0; i < count; ++i)
        checked.push_back(check_string(key_paths[i], "key_paths"));
    check_class(database, table->get_key().value);
    return database.create_key_path_array(table->get_key(), count, checked.data());
}

template <typename Collection>
ConstTableRef target_table(const Collection& collection)
{
    return collection.get_type() == PropertyType::Object ? ConstTableRef(collection.get_impl().get_target_table())
                                                         : ConstTableRef();
}

template <typename Handle>
void collection_on_change(Handle& handle, const char* const* key_paths, size_t key_path_count,
                          tessera_on_change_func_t function, Userdata userdata,
                          tessera_subscription_t** out_subscription)
{
    auto& collection = handle.collection;
    TESSERA_C_DEREF(function);
    auto& out = TESSERA_C_DEREF(out_subscription);
    check_collection(collection);
    auto filter = make_key_paths(*collection.get_database(), target_table(collection), key_paths, key_path_count);
    auto token = collection.add_notification_callback(
        [callback = Callback{function, std::move(userdata)}](const CollectionChangeSet& changes) {
            callback({&changes, nullptr, nullptr});
        },
        std::move(filter));
    out = new tessera_subscription(handle.shared, std::move(token));
}

const IndexSet* select(const CollectionChangeSet& changes, tessera_change_kind_e kind)
{
    switch (kind) {
        case TESSERA_CHANGE_DELETED:
            return &changes.deletions;
        case TESSERA_CHANGE_INSERTED:
            return &changes.insertions;
        case TESSERA_CHANGE_MODIFIED:
            return &changes.modifications;
        case TESSERA_CHANGE_MODIFIED_AFTER:
            return &changes.modifications_new;
    }
    return nullptr;
}

const std::vector<Mixed>* select(const DictionaryChangeSet& changes, tessera_change_kind_e kind)
{
    switch (kind) {
        case TESSERA_CHANGE_DELETED:
            return &changes.deletions;
        case TESSERA_CHANGE_INSERTED:
            return &changes.insertions;
        case TESSERA_CHANGE_MODIFIED:
        case TESSERA_CHANGE_MODIFIED_AFTER:
            return &changes.modifications;
    }
    return nullptr;
}

/// Write what fits, and count all.
template <typename Range, typename Out, typename Convert>
size_t copy_range(const Range& range, Out* out, size_t max, Convert&& convert)
{
    size_t count = 0;
    for (auto&& entry : range) {
        if (out && count < max)
            out[count] = convert(entry);
        ++count;
    }
    return count;
}

} // namespace

TESSERA_C_API tessera_errno_e tessera_object_on_change(tessera_object_t* object, const char* const* key_paths,
                                                       size_t key_path_count, tessera_on_change_func_t callback,
                                                       void* userdata, tessera_free_userdata_func_t free_userdata,
                                                       tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = TESSERA_C_DEREF(object).object;
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        check_database(*source.get_database());
        source.verify_attached();
        auto filter = make_key_paths(*source.get_database(), source.get_obj().get_table(), key_paths, key_path_count);
        auto token = source.add_notification_callback(
            [callback = Callback{callback, std::move(data)}](const CollectionChangeSet& changes) {
                callback({nullptr, &changes, nullptr});
            },
            std::move(filter));
        out = new tessera_subscription(object->shared, std::move(token));
    });
}

TESSERA_C_API tessera_errno_e tessera_list_on_change(tessera_list_t* list, const char* const* key_paths,
                                                     size_t key_path_count, tessera_on_change_func_t callback,
                                                     void* userdata, tessera_free_userdata_func_t free_userdata,
                                                     tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        collection_on_change(TESSERA_C_DEREF(list), key_paths, key_path_count, callback, std::move(data),
                             out_subscription);
    });
}

TESSERA_C_API tessera_errno_e tessera_set_on_change(tessera_set_t* set, const char* const* key_paths,
                                                    size_t key_path_count, tessera_on_change_func_t callback,
                                                    void* userdata, tessera_free_userdata_func_t free_userdata,
                                                    tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        collection_on_change(TESSERA_C_DEREF(set), key_paths, key_path_count, callback, std::move(data),
                             out_subscription);
    });
}

TESSERA_C_API tessera_errno_e tessera_dictionary_on_change(tessera_dictionary_t* dictionary,
                                                           const char* const* key_paths, size_t key_path_count,
                                                           tessera_on_change_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata,
                                                           tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = TESSERA_C_DEREF(dictionary).collection;
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        check_collection(source);
        auto filter = make_key_paths(*source.get_database(), target_table(source), key_paths, key_path_count);
        auto token = source.add_key_based_notification_callback(
            [callback = Callback{callback, std::move(data)}](const DictionaryChangeSet& changes) {
                callback({nullptr, nullptr, &changes});
            },
            std::move(filter));
        out = new tessera_subscription(dictionary->shared, std::move(token));
    });
}

TESSERA_C_API tessera_errno_e tessera_results_on_change(tessera_results_t* results, const char* const* key_paths,
                                                        size_t key_path_count, tessera_on_change_func_t callback,
                                                        void* userdata, tessera_free_userdata_func_t free_userdata,
                                                        tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = TESSERA_C_DEREF(results).results;
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        if (!source.get_database())
            throw StaleAccessor("The results are not valid any more");
        check_database(*source.get_database());
        if (!source.is_valid())
            throw StaleAccessor("The results are not valid any more");
        source.get_database()->verify_notifications_available();
        auto table = source.get_type() == PropertyType::Object ? source.get_table() : ConstTableRef();
        auto filter = make_key_paths(*source.get_database(), table, key_paths, key_path_count);
        auto token = source.add_notification_callback(
            [callback = Callback{callback, std::move(data)}](const CollectionChangeSet& changes) {
                callback({&changes, nullptr, nullptr});
            },
            std::move(filter));
        out = new tessera_subscription(results->shared, std::move(token));
    });
}

TESSERA_C_API bool tessera_changes_is_deleted(const tessera_changes_t* changes)
{
    if (!changes)
        return false;
    if (changes->object)
        return !changes->object->deletions.empty();
    if (changes->dictionary)
        return changes->dictionary->collection_root_was_deleted;
    return changes->collection->collection_root_was_deleted;
}

TESSERA_C_API size_t tessera_changes_get_indexes(const tessera_changes_t* changes, tessera_change_kind_e kind,
                                                 size_t* out, size_t max)
{
    auto indexes = changes && changes->collection ? select(*changes->collection, kind) : nullptr;
    if (!indexes)
        return 0;
    return copy_range(indexes->as_indexes(), out, max, [](size_t index) {
        return index;
    });
}

TESSERA_C_API size_t tessera_changes_get_moves(const tessera_changes_t* changes, tessera_move_t* out, size_t max)
{
    if (!changes || !changes->collection)
        return 0;
    return copy_range(changes->collection->moves, out, max, [](auto& move) {
        return tessera_move_t{move.from, move.to};
    });
}

TESSERA_C_API size_t tessera_changes_get_properties(const tessera_changes_t* changes, tessera_property_key_t* out,
                                                    size_t max)
{
    if (!changes || !changes->object)
        return 0;
    return copy_range(changes->object->columns, out, max, [](auto& column) {
        return column.first;
    });
}

TESSERA_C_API size_t tessera_changes_get_keys(const tessera_changes_t* changes, tessera_change_kind_e kind,
                                              tessera_string_t* out, size_t max)
{
    auto keys = changes && changes->dictionary ? select(*changes->dictionary, kind) : nullptr;
    if (!keys)
        return 0;
    return copy_range(*keys, out, max, [](const Mixed& key) {
        return to_c(key.get_string());
    });
}

// ---- To another thread

namespace {

template <typename Handle>
std::unique_ptr<tessera_reference> make_collection_reference(const Handle& handle)
{
    auto& collection = handle.collection;
    check_collection(collection);
    // A reference has the property, but not the way to the collection from there
    if (collection.get_impl().get_short_path().size() > 1)
        throw IllegalOperation("A reference to a collection inside another one is not possible");
    return std::make_unique<tessera_reference>(ThreadSafeReference(collection),
                                               collection.get_database()->config().path);
}

std::unique_ptr<tessera_reference> make_reference(const HandleBase& handle)
{
    if (auto object = dynamic_cast<const tessera_object*>(&handle)) {
        auto& database = *object->object.get_database();
        check_database(database);
        object->object.verify_attached();
        return std::make_unique<tessera_reference>(ThreadSafeReference(object->object), database.config().path);
    }
    if (auto list = dynamic_cast<const tessera_list*>(&handle))
        return make_collection_reference(*list);
    if (auto set = dynamic_cast<const tessera_set*>(&handle))
        return make_collection_reference(*set);
    if (auto dictionary = dynamic_cast<const tessera_dictionary*>(&handle))
        return make_collection_reference(*dictionary);
    if (auto handle_of_results = dynamic_cast<const tessera_results*>(&handle)) {
        auto& results = handle_of_results->results;
        auto& database = results.get_database();
        if (!database)
            throw StaleAccessor("The results are not valid any more");
        check_database(*database);
        if (auto& collection = results.get_collection();
            collection && collection->is_attached() && collection->get_short_path().size() > 1)
            throw IllegalOperation("A reference to a collection inside another one is not possible");
        return std::make_unique<tessera_reference>(ThreadSafeReference(results), database->config().path);
    }
    throw InvalidArgument("A reference can be to an object, a list, a set, a dictionary or results");
}

template <typename T>
void check_reference(const tessera_reference& reference)
{
    if (!reference.reference)
        throw IllegalOperation("The reference was used already");
    if (!reference.reference.is<T>())
        throw IllegalOperation("The reference is to something else");
}

template <typename T>
T resolve(tessera_reference_t* handle, tessera_database_t* database, const char* name)
{
    auto& reference = deref(handle, name);
    auto& target = TESSERA_C_DEREF(database).database;
    check_reference<T>(reference);
    check_database(*target);
    if (target->config().path != reference.path)
        throw IllegalOperation("The reference is to something in another file");
    auto used = std::move(reference.reference);
    return used.resolve<T>(target);
}

template <typename Handle, typename T>
void resolve_collection(tessera_reference_t* handle, tessera_database_t* database, Handle** out_collection)
{
    auto& out = TESSERA_C_DEREF(out_collection);
    auto collection = resolve<T>(handle, database, "reference");
    out = collection.is_valid() ? new Handle(std::move(collection)) : nullptr;
}

} // namespace

TESSERA_C_API tessera_errno_e tessera_reference_new(const void* handle, tessera_reference_t** out_reference)
{
    return guard([&] {
        if (!handle)
            throw_null_argument("handle");
        auto& out = TESSERA_C_DEREF(out_reference);
        out = make_reference(*static_cast<const HandleBase*>(handle)).release();
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_object(tessera_reference_t* reference,
                                                           tessera_database_t* database,
                                                           tessera_object_t** out_object)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_object);
        auto object = resolve<Object>(reference, database, "reference");
        out = object.is_valid() ? new tessera_object(std::move(object)) : nullptr;
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_list(tessera_reference_t* reference, tessera_database_t* database,
                                                         tessera_list_t** out_list)
{
    return guard([&] {
        resolve_collection<tessera_list, List>(reference, database, out_list);
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_set(tessera_reference_t* reference, tessera_database_t* database,
                                                        tessera_set_t** out_set)
{
    return guard([&] {
        resolve_collection<tessera_set, object_store::Set>(reference, database, out_set);
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_dictionary(tessera_reference_t* reference,
                                                               tessera_database_t* database,
                                                               tessera_dictionary_t** out_dictionary)
{
    return guard([&] {
        resolve_collection<tessera_dictionary, object_store::Dictionary>(reference, database, out_dictionary);
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_results(tessera_reference_t* reference,
                                                            tessera_database_t* database,
                                                            tessera_results_t** out_results)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_results);
        auto results = resolve<Results>(reference, database, "reference");
        out = results.get_database() && results.is_valid() ? new tessera_results(std::move(results)) : nullptr;
    });
}

TESSERA_C_API tessera_errno_e tessera_reference_get_database(tessera_reference_t* reference,
                                                             const tessera_scheduler_t* scheduler,
                                                             tessera_database_t** out_database)
{
    return guard([&] {
        auto& source = TESSERA_C_DEREF(reference);
        auto& out = TESSERA_C_DEREF(out_database);
        check_reference<SharedDatabase>(source);
        std::shared_ptr<util::Scheduler> target = scheduler ? scheduler->scheduler : std::make_shared<Scheduler>();
        out = new tessera_database(Database::get_shared_database(std::move(source.reference), std::move(target)));
    });
}
