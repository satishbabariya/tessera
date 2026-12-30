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

#include <tessera/object-store/binding_context.hpp>
#include <tessera/object-store/object_schema.hpp>
#include <tessera/object-store/object_store.hpp>
#include <tessera/object-store/property.hpp>
#include <tessera/object-store/schema.hpp>

#include <algorithm>

using namespace tessera;
using namespace tessera::c;

namespace {

static_assert(int(PropertyType::Int) == TESSERA_PROPERTY_INT);
static_assert(int(PropertyType::Bool) == TESSERA_PROPERTY_BOOL);
static_assert(int(PropertyType::String) == TESSERA_PROPERTY_STRING);
static_assert(int(PropertyType::Data) == TESSERA_PROPERTY_BINARY);
static_assert(int(PropertyType::Date) == TESSERA_PROPERTY_TIMESTAMP);
static_assert(int(PropertyType::Float) == TESSERA_PROPERTY_FLOAT);
static_assert(int(PropertyType::Double) == TESSERA_PROPERTY_DOUBLE);
static_assert(int(PropertyType::Object) == TESSERA_PROPERTY_OBJECT);
static_assert(int(PropertyType::LinkingObjects) == TESSERA_PROPERTY_LINKING_OBJECTS);
static_assert(int(PropertyType::Mixed) == TESSERA_PROPERTY_MIXED);
static_assert(int(PropertyType::ObjectId) == TESSERA_PROPERTY_OBJECT_ID);
static_assert(int(PropertyType::Decimal) == TESSERA_PROPERTY_DECIMAL128);
static_assert(int(PropertyType::UUID) == TESSERA_PROPERTY_UUID);
static_assert(int(ObjectSchema::ObjectType::TopLevel) == TESSERA_CLASS_TOP_LEVEL);
static_assert(int(ObjectSchema::ObjectType::Embedded) == TESSERA_CLASS_EMBEDDED);
static_assert(int(ObjectSchema::ObjectType::TopLevelAsymmetric) == TESSERA_CLASS_ASYMMETRIC);

ObjectSchema& last_class(tessera_schema_t* schema)
{
    auto& classes = TESSERA_C_DEREF(schema).classes;
    if (classes.empty())
        throw LogicError(ErrorCodes::IllegalOperation, "Add a class before adding properties");
    return classes.back();
}

const ObjectSchema& class_at(const tessera_schema_t* schema, size_t index)
{
    auto& classes = TESSERA_C_DEREF(schema).classes;
    if (index >= classes.size())
        throw OutOfBounds("class", index, classes.size());
    return classes[index];
}

PropertyType collection_flag(tessera_collection_type_e collection)
{
    switch (collection) {
        case TESSERA_COLLECTION_NONE:
            return PropertyType::Int;
        case TESSERA_COLLECTION_LIST:
            return PropertyType::Array;
        case TESSERA_COLLECTION_SET:
            return PropertyType::Set;
        case TESSERA_COLLECTION_DICTIONARY:
            return PropertyType::Dictionary;
    }
    throw InvalidArgument(util::format("Unknown type of collection: %1", int(collection)));
}

const char* string_or_null(const std::string& string)
{
    return string.empty() ? nullptr : string.c_str();
}

/// Calls the callbacks of tessera_database_on_change(). Subscriptions refer to it weakly, as it goes when the
/// database is closed.
class DatabaseObservers {
public:
    struct Observer {
        tessera_on_change_func_t callback;
        Userdata userdata;
        bool stopped = false;
    };

    void add(std::shared_ptr<Observer> observer)
    {
        std::lock_guard lock(m_mutex);
        m_observers.push_back(std::move(observer));
    }

    void remove(const std::shared_ptr<Observer>& observer)
    {
        std::lock_guard lock(m_mutex);
        observer->stopped = true;
        m_observers.erase(std::remove(m_observers.begin(), m_observers.end(), observer), m_observers.end());
    }

    void call()
    {
        // A callback can add and remove observers
        std::vector<std::shared_ptr<Observer>> observers;
        {
            std::lock_guard lock(m_mutex);
            observers = m_observers;
        }
        for (auto& observer : observers) {
            {
                std::lock_guard lock(m_mutex);
                if (observer->stopped)
                    continue;
            }
            observer->callback(observer->userdata.get(), nullptr);
        }
    }

private:
    std::mutex m_mutex;
    std::vector<std::shared_ptr<Observer>> m_observers;
};

class Context : public BindingContext {
public:
    const std::shared_ptr<DatabaseObservers> observers = std::make_shared<DatabaseObservers>();

    void did_change(std::vector<ObserverState> const&, std::vector<void*> const&, bool version_changed) override
    {
        if (!version_changed)
            return;
        auto keep_alive = observers; // A callback can close the database, which deletes this
        keep_alive->call();
    }
};

} // namespace

namespace tessera::c {

Scheduler::Scheduler() = default;

Scheduler::Scheduler(tessera_scheduler_notify_func_t notify, tessera_scheduler_is_on_thread_func_t is_on_thread,
                     Userdata userdata)
    : m_notify(notify)
    , m_is_on_thread(is_on_thread)
    , m_userdata(std::move(userdata))
{
}

void Scheduler::run()
{
    if (!is_on_thread())
        throw LogicError(ErrorCodes::WrongThread, "A scheduler must be run on its own thread");

    // Not what is added meanwhile, as that could go on forever. There is a notification for it.
    std::vector<util::UniqueFunction<void()>> work;
    {
        std::lock_guard lock(m_mutex);
        work.swap(m_work);
    }
    std::exception_ptr first_error;
    for (auto& function : work) {
        try {
            function();
        }
        catch (...) {
            if (!first_error)
                first_error = std::current_exception();
        }
    }
    if (first_error)
        std::rethrow_exception(first_error);
}

void Scheduler::invoke(util::UniqueFunction<void()>&& function)
{
    bool was_empty;
    {
        std::lock_guard lock(m_mutex);
        was_empty = m_work.empty();
        m_work.push_back(std::move(function));
    }
    if (was_empty && m_notify)
        m_notify(m_userdata.get());
}

bool Scheduler::is_on_thread() const noexcept
{
    return m_is_on_thread ? m_is_on_thread(m_userdata.get()) : m_thread == std::this_thread::get_id();
}

bool Scheduler::is_same_as(const util::Scheduler* other) const noexcept
{
    return this == other;
}

bool Scheduler::can_invoke() const noexcept
{
    return true;
}

void check_database(const Database& database, Access access)
{
    database.verify_thread();
    database.verify_open();
    if (access == Access::Write)
        database.verify_in_write();
}

const ObjectSchema& check_class(Database& database, tessera_class_key_t class_key)
{
    check_database(database);
    auto& schema = database.schema();
    auto it = schema.find(TableKey(class_key));
    if (it == schema.end() || !it->table_key)
        throw NoSuchTable();
    return *it;
}

ColKey linking_objects_key(const Group& group, const Property& property)
{
    auto origin = ObjectStore::table_for_object_type(group, property.object_type);
    auto origin_column = origin ? origin->get_column_key(property.link_origin_property_name) : ColKey();
    return origin_column ? origin->get_opposite_column(origin_column) : ColKey();
}

const std::shared_ptr<Database>& check_frozen(const Database& source, const tessera_database_t* frozen)
{
    auto& database = TESSERA_C_DEREF(frozen).database;
    check_database(source);
    check_database(*database);
    if (!database->is_frozen())
        throw InvalidArgument("The database is not frozen: use tessera_database_freeze()");
    if (database->config().path != source.config().path)
        throw InvalidArgument("The frozen database is of another file");
    return database;
}

} // namespace tessera::c

// ---- Schema

TESSERA_C_API tessera_errno_e tessera_schema_new(tessera_schema_t** out_schema)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_schema);
        out = new tessera_schema;
    });
}

TESSERA_C_API tessera_errno_e tessera_schema_add_class(tessera_schema_t* schema, const char* name,
                                                       tessera_class_type_e type)
{
    return guard([&] {
        auto& classes = TESSERA_C_DEREF(schema).classes;
        ObjectSchema added;
        added.name = TESSERA_C_STRING(name);
        if (type < TESSERA_CLASS_TOP_LEVEL || type > TESSERA_CLASS_ASYMMETRIC)
            throw InvalidArgument(util::format("Unknown type of class: %1", int(type)));
        added.table_type = ObjectSchema::ObjectType(type);
        classes.push_back(std::move(added));
    });
}

TESSERA_C_API tessera_errno_e tessera_schema_add_property(tessera_schema_t* schema, const char* name,
                                                          tessera_property_type_e type,
                                                          tessera_collection_type_e collection, unsigned flags,
                                                          const char* link_target)
{
    return guard([&] {
        auto& object_schema = last_class(schema);
        if (type < TESSERA_PROPERTY_INT || type > TESSERA_PROPERTY_UUID)
            throw InvalidArgument(util::format("Unknown type of property: %1", int(type)));
        if (type == TESSERA_PROPERTY_LINKING_OBJECTS)
            throw InvalidArgument("Use tessera_schema_add_linking_objects()");
        constexpr unsigned known_flags = TESSERA_PROPERTY_NULLABLE | TESSERA_PROPERTY_PRIMARY_KEY |
                                         TESSERA_PROPERTY_INDEXED | TESSERA_PROPERTY_FULLTEXT_INDEXED;
        if (flags & ~known_flags)
            throw InvalidArgument(util::format("Unknown property flags: %1", flags & ~known_flags));
        if ((type == TESSERA_PROPERTY_OBJECT) != (link_target != nullptr))
            throw InvalidArgument("'link_target' is for properties that are an object, and required for them");

        Property property;
        property.name = TESSERA_C_STRING(name);
        property.type = PropertyType(type) | collection_flag(collection);
        if ((flags & TESSERA_PROPERTY_NULLABLE) || type == TESSERA_PROPERTY_MIXED)
            property.type |= PropertyType::Nullable;
        if (link_target)
            property.object_type = link_target;
        property.is_indexed = bool(flags & TESSERA_PROPERTY_INDEXED);
        property.is_fulltext_indexed = bool(flags & TESSERA_PROPERTY_FULLTEXT_INDEXED);
        if (flags & TESSERA_PROPERTY_PRIMARY_KEY) {
            if (!object_schema.primary_key.empty())
                throw InvalidArgument(util::format("Class '%1' has a primary key already", object_schema.name));
            property.is_primary = true;
            object_schema.primary_key = property.name;
        }
        object_schema.persisted_properties.push_back(std::move(property));
    });
}

TESSERA_C_API tessera_errno_e tessera_schema_add_linking_objects(tessera_schema_t* schema, const char* name,
                                                                 const char* origin_class,
                                                                 const char* origin_property)
{
    return guard([&] {
        auto& object_schema = last_class(schema);
        object_schema.computed_properties.push_back(
            Property(TESSERA_C_STRING(name), PropertyType::LinkingObjects | PropertyType::Array,
                     TESSERA_C_STRING(origin_class), TESSERA_C_STRING(origin_property)));
    });
}

TESSERA_C_API size_t tessera_schema_class_count(const tessera_schema_t* schema)
{
    return schema ? schema->classes.size() : 0;
}

TESSERA_C_API tessera_errno_e tessera_schema_get_class(const tessera_schema_t* schema, size_t class_index,
                                                       tessera_class_info_t* out_info)
{
    return guard([&] {
        auto& object_schema = class_at(schema, class_index);
        auto& out = TESSERA_C_DEREF(out_info);
        out.name = object_schema.name.c_str();
        out.type = tessera_class_type_e(object_schema.table_type);
        out.key = object_schema.table_key.value;
        out.property_count = object_schema.persisted_properties.size() + object_schema.computed_properties.size();
    });
}

TESSERA_C_API tessera_errno_e tessera_schema_get_property(const tessera_schema_t* schema, size_t class_index,
                                                          size_t property_index, tessera_property_info_t* out_info)
{
    return guard([&] {
        auto& object_schema = class_at(schema, class_index);
        auto& out = TESSERA_C_DEREF(out_info);
        auto& persisted = object_schema.persisted_properties;
        auto& computed = object_schema.computed_properties;
        if (property_index >= persisted.size() + computed.size())
            throw OutOfBounds("property", property_index, persisted.size() + computed.size());
        auto& property = property_index < persisted.size() ? persisted[property_index]
                                                           : computed[property_index - persisted.size()];
        bool is_linking_objects = property.type == PropertyType::LinkingObjects;

        out.name = property.name.c_str();
        out.type = tessera_property_type_e(property.type & ~PropertyType::Flags);
        out.collection = is_set(property.type)                            ? TESSERA_COLLECTION_SET
                         : is_dictionary(property.type)                   ? TESSERA_COLLECTION_DICTIONARY
                         : is_array(property.type) && !is_linking_objects ? TESSERA_COLLECTION_LIST
                                                                          : TESSERA_COLLECTION_NONE;
        out.flags = TESSERA_PROPERTY_DEFAULT;
        if (is_nullable(property.type))
            out.flags |= TESSERA_PROPERTY_NULLABLE;
        if (property.is_primary)
            out.flags |= TESSERA_PROPERTY_PRIMARY_KEY;
        if (property.is_indexed)
            out.flags |= TESSERA_PROPERTY_INDEXED;
        if (property.is_fulltext_indexed)
            out.flags |= TESSERA_PROPERTY_FULLTEXT_INDEXED;
        out.link_target = string_or_null(property.object_type);
        out.link_origin = string_or_null(property.link_origin_property_name);
        out.key = property.column_key.value;
    });
}

// ---- Scheduler

TESSERA_C_API tessera_errno_e tessera_scheduler_new(tessera_scheduler_notify_func_t notify,
                                                    tessera_scheduler_is_on_thread_func_t is_on_thread,
                                                    void* userdata, tessera_free_userdata_func_t free_userdata,
                                                    tessera_scheduler_t** out_scheduler)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& out = TESSERA_C_DEREF(out_scheduler);
        auto handle = std::make_unique<tessera_scheduler>();
        handle->scheduler = std::make_shared<Scheduler>(notify, is_on_thread, std::move(data));
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_scheduler_run(tessera_scheduler_t* scheduler)
{
    return guard([&] {
        auto keep_alive = TESSERA_C_DEREF(scheduler).scheduler; // A callback can release it
        keep_alive->run();
    });
}

// ---- Configuration

TESSERA_C_API tessera_errno_e tessera_config_new(const char* path, tessera_config_t** out_config)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_config);
        auto handle = std::make_unique<tessera_config>();
        handle->config.path = TESSERA_C_STRING(path);
        if (handle->config.path.empty())
            throw InvalidArgument("The path of a database must not be empty");
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_schema(tessera_config_t* config, const tessera_schema_t* schema,
                                                        uint64_t version)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(config).config;
        if (version == ObjectStore::NotVersioned)
            throw LogicError(ErrorCodes::InvalidSchemaVersion, "The schema version is too large");
        target.schema = Schema(TESSERA_C_DEREF(schema).classes);
        target.schema_version = version;
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_schema_mode(tessera_config_t* config, tessera_schema_mode_e mode)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(config).config.schema_mode;
        switch (mode) {
            case TESSERA_SCHEMA_AUTOMATIC:
                target = SchemaMode::Automatic;
                return;
            case TESSERA_SCHEMA_IMMUTABLE:
                target = SchemaMode::Immutable;
                return;
            case TESSERA_SCHEMA_READ_ONLY:
                target = SchemaMode::ReadOnly;
                return;
            case TESSERA_SCHEMA_RESET_FILE:
                target = SchemaMode::SoftResetFile;
                return;
            case TESSERA_SCHEMA_ADDITIVE:
                target = SchemaMode::AdditiveExplicit;
                return;
        }
        throw InvalidArgument(util::format("Unknown schema mode: %1", int(mode)));
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_migration(tessera_config_t* config,
                                                           tessera_migration_func_t callback, void* userdata,
                                                           tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& target = TESSERA_C_DEREF(config).config.migration_function;
        if (!callback) {
            target = nullptr;
            return;
        }
        target = [callback, data](SharedDatabase old_database, SharedDatabase new_database, Schema&) {
            tessera_database old_handle(std::move(old_database));
            tessera_database new_handle(std::move(new_database));
            if (!callback(data.get(), &old_handle, &new_handle))
                throw RuntimeError(ErrorCodes::CallbackFailed, "The migration function returned false");
        };
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_initial_data(tessera_config_t* config,
                                                              tessera_initial_data_func_t callback, void* userdata,
                                                              tessera_free_userdata_func_t free_userdata)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& target = TESSERA_C_DEREF(config).config.initialization_function;
        if (!callback) {
            target = nullptr;
            return;
        }
        target = [callback, data](SharedDatabase database) {
            tessera_database handle(std::move(database));
            if (!callback(data.get(), &handle))
                throw RuntimeError(ErrorCodes::CallbackFailed, "The function for the initial data returned false");
        };
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_encryption_key(tessera_config_t* config, const uint8_t* key,
                                                                size_t key_size)
{
    return guard([&] {
        auto& target = TESSERA_C_DEREF(config).config.encryption_key;
        TESSERA_C_DEREF(key);
        if (key_size != 64)
            throw InvalidEncryptionKey();
        target.assign(key, key + key_size);
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_in_memory(tessera_config_t* config, bool in_memory)
{
    return guard([&] {
        TESSERA_C_DEREF(config).config.in_memory = in_memory;
    });
}

TESSERA_C_API tessera_errno_e tessera_config_set_scheduler(tessera_config_t* config,
                                                           const tessera_scheduler_t* scheduler)
{
    return guard([&] {
        TESSERA_C_DEREF(config).config.scheduler = scheduler ? scheduler->scheduler : nullptr;
    });
}

// ---- Database

TESSERA_C_API tessera_errno_e tessera_database_open(const tessera_config_t* config, tessera_database_t** out_database)
{
    return guard([&] {
        auto& out = TESSERA_C_DEREF(out_database);
        auto copy = TESSERA_C_DEREF(config).config;
        if (!copy.scheduler)
            copy.scheduler = std::make_shared<Scheduler>();
        out = new tessera_database(Database::get_shared_database(std::move(copy)));
    });
}

TESSERA_C_API tessera_errno_e tessera_database_close(tessera_database_t* database)
{
    return guard([&] {
        auto& target = *TESSERA_C_DEREF(database).database;
        target.verify_thread();
        target.close();
    });
}

TESSERA_C_API bool tessera_database_is_closed(const tessera_database_t* database)
{
    return !database || database->database->is_closed();
}

TESSERA_C_API tessera_errno_e tessera_database_delete_files(const char* path, bool* out_deleted)
{
    return guard([&] {
        bool deleted = false;
        Database::delete_files(TESSERA_C_STRING(path), &deleted);
        if (out_deleted)
            *out_deleted = deleted;
    });
}

TESSERA_C_API tessera_errno_e tessera_database_get_schema(const tessera_database_t* database,
                                                          tessera_schema_t** out_schema)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_schema);
        check_database(source);
        auto handle = std::make_unique<tessera_schema>();
        handle->classes.assign(source.schema().begin(), source.schema().end());
        for (auto& object_schema : handle->classes) {
            for (auto& property : object_schema.computed_properties)
                property.column_key = linking_objects_key(source.read_group(), property);
        }
        out = handle.release();
    });
}

TESSERA_C_API tessera_errno_e tessera_database_get_schema_version(const tessera_database_t* database,
                                                                  uint64_t* out_version)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_version);
        check_database(source);
        out = source.schema_version();
    });
}

TESSERA_C_API tessera_errno_e tessera_database_find_class(const tessera_database_t* database, const char* name,
                                                          tessera_class_key_t* out_key)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        StringData class_name(TESSERA_C_STRING(name));
        auto& out = TESSERA_C_DEREF(out_key);
        check_database(source);
        auto it = source.schema().find(class_name);
        if (it == source.schema().end() || !it->table_key)
            throw LogicError(ErrorCodes::NoSuchTable, util::format("There is no class '%1'", class_name));
        out = it->table_key.value;
    });
}

TESSERA_C_API tessera_errno_e tessera_database_find_property(const tessera_database_t* database,
                                                             tessera_class_key_t class_key, const char* name,
                                                             tessera_property_key_t* out_key)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& object_schema = check_class(source, class_key);
        StringData property_name(TESSERA_C_STRING(name));
        auto& out = TESSERA_C_DEREF(out_key);
        auto property = object_schema.property_for_name(property_name);
        if (!property)
            throw InvalidPropertyException(object_schema.name, property_name);
        auto key = property->type == PropertyType::LinkingObjects
                       ? linking_objects_key(source.read_group(), *property)
                       : property->column_key;
        out = key.value;
    });
}

TESSERA_C_API tessera_errno_e tessera_database_rename_property(tessera_database_t* new_database,
                                                               const char* class_name, const char* old_name,
                                                               const char* new_name)
{
    return guard([&] {
        auto& target = *TESSERA_C_DEREF(new_database).database;
        if (!target.is_in_migration())
            throw LogicError(ErrorCodes::IllegalOperation, "Properties can only be renamed in a migration function");
        target.rename_property(target.schema(), TESSERA_C_STRING(class_name), TESSERA_C_STRING(old_name),
                               TESSERA_C_STRING(new_name));
    });
}

TESSERA_C_API tessera_errno_e tessera_database_begin_write(tessera_database_t* database)
{
    return guard([&] {
        auto target = TESSERA_C_DEREF(database).database; // A callback can release it
        target->begin_transaction();
    });
}

TESSERA_C_API tessera_errno_e tessera_database_commit(tessera_database_t* database)
{
    return guard([&] {
        auto target = TESSERA_C_DEREF(database).database;
        target->commit_transaction();
    });
}

TESSERA_C_API tessera_errno_e tessera_database_rollback(tessera_database_t* database)
{
    return guard([&] {
        auto target = TESSERA_C_DEREF(database).database;
        target->cancel_transaction();
    });
}

TESSERA_C_API bool tessera_database_is_writing(const tessera_database_t* database)
{
    return database && database->database->is_in_transaction();
}

TESSERA_C_API tessera_errno_e tessera_database_refresh(tessera_database_t* database, bool* out_changed)
{
    return guard([&] {
        auto target = TESSERA_C_DEREF(database).database;
        check_database(*target);
        bool changed = target->refresh();
        if (out_changed)
            *out_changed = changed;
    });
}

TESSERA_C_API tessera_errno_e tessera_database_run_pending(tessera_database_t* database)
{
    return guard([&] {
        auto target = TESSERA_C_DEREF(database).database;
        // A closed database has none, and a frozen one has a different one with nothing to do
        if (auto scheduler = std::dynamic_pointer_cast<Scheduler>(target->scheduler()))
            scheduler->run();
    });
}

TESSERA_C_API tessera_errno_e tessera_database_freeze(tessera_database_t* database, tessera_database_t** out_frozen)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& out = TESSERA_C_DEREF(out_frozen);
        check_database(source);
        auto frozen = source.freeze();
        frozen->read_group(); // It gets hold of its version only now, which can be gone later
        out = new tessera_database(std::move(frozen));
    });
}

TESSERA_C_API bool tessera_database_is_frozen(const tessera_database_t* database)
{
    return database && database->database->is_frozen();
}

TESSERA_C_API tessera_errno_e tessera_database_compact(tessera_database_t* database, bool* out_compacted)
{
    return guard([&] {
        bool compacted = TESSERA_C_DEREF(database).database->compact();
        if (out_compacted)
            *out_compacted = compacted;
    });
}

TESSERA_C_API tessera_errno_e tessera_database_write_copy(tessera_database_t* database,
                                                          const tessera_config_t* config)
{
    return guard([&] {
        auto& source = *TESSERA_C_DEREF(database).database;
        auto& target = TESSERA_C_DEREF(config).config;
        check_database(source);
        if (util::File::exists(target.path))
            throw FileAccessError(ErrorCodes::FileAlreadyExists,
                                  util::format("There is a file at '%1' already", target.path), target.path);
        source.convert(target, false);
    });
}

TESSERA_C_API tessera_errno_e tessera_database_on_change(tessera_database_t* database,
                                                         tessera_on_change_func_t callback, void* userdata,
                                                         tessera_free_userdata_func_t free_userdata,
                                                         tessera_subscription_t** out_subscription)
{
    return guard([&] {
        Userdata data(userdata, free_userdata);
        auto& source = *TESSERA_C_DEREF(database).database;
        TESSERA_C_DEREF(callback);
        auto& out = TESSERA_C_DEREF(out_subscription);
        check_database(source);
        source.verify_notifications_available();
        source.read_group(); // Without a version to compare with, every version would count as a change

        if (!source.m_binding_context)
            source.m_binding_context = std::make_unique<Context>();
        auto observers = static_cast<Context&>(*source.m_binding_context).observers;
        auto observer =
            std::make_shared<DatabaseObservers::Observer>(DatabaseObservers::Observer{callback, std::move(data)});
        auto handle = std::make_unique<tessera_subscription>([weak = std::weak_ptr(observers), observer] {
            if (auto observers = weak.lock())
                observers->remove(observer);
        });
        observers->add(std::move(observer));
        out = handle.release();
    });
}
