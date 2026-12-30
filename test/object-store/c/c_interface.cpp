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

#include "helpers.hpp"

#include "../util/test_file.hpp"
#include "../util/test_utils.hpp"

#include <tessera/util/file.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <functional>
#include <map>
#include <thread>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace tessera::c_test;

extern "C" const char* tessera_test_from_c(const char* path);

namespace {

using Strings = std::vector<std::string>;

/// Let time pass for what goes on in the background. On the web, that is in the event loop of the page.
void wait_a_moment()
{
#ifdef __EMSCRIPTEN__
    emscripten_sleep(5);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
#endif
}

/// Where there are other threads.
void on_another_thread(const std::function<void()>& function)
{
#ifdef __EMSCRIPTEN__
    static_cast<void>(function);
#else
    std::thread(function).join();
#endif
}

/// Two classes that link to each other, an embedded one, and one with every type.
Owned<tessera_schema_t> make_schema()
{
    Owned<tessera_schema_t> schema;
    REQUIRE_OK(tessera_schema_new(schema.out()));
    auto add_class = [&](const char* name, tessera_class_type_e type = TESSERA_CLASS_TOP_LEVEL) {
        REQUIRE_OK(tessera_schema_add_class(schema, name, type));
    };
    auto add = [&](const char* name, tessera_property_type_e type,
                   tessera_collection_type_e collection = TESSERA_COLLECTION_NONE, unsigned flags = 0,
                   const char* target = nullptr) {
        REQUIRE_OK(tessera_schema_add_property(schema, name, type, collection, flags, target));
    };

    add_class("Person");
    add("_id", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE, TESSERA_PROPERTY_PRIMARY_KEY);
    add("name", TESSERA_PROPERTY_STRING, TESSERA_COLLECTION_NONE, TESSERA_PROPERTY_INDEXED);
    add("age", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE, TESSERA_PROPERTY_NULLABLE);
    add("pet", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_NONE, TESSERA_PROPERTY_NULLABLE, "Pet");
    add("address", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_NONE, TESSERA_PROPERTY_NULLABLE, "Address");
    add("any", TESSERA_PROPERTY_MIXED);
    add("numbers", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_LIST);
    add("notes", TESSERA_PROPERTY_STRING, TESSERA_COLLECTION_LIST, TESSERA_PROPERTY_NULLABLE);
    add("pets", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_LIST, 0, "Pet");
    add("addresses", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_LIST, 0, "Address");
    add("anything", TESSERA_PROPERTY_MIXED, TESSERA_COLLECTION_LIST);
    add("tags", TESSERA_PROPERTY_STRING, TESSERA_COLLECTION_SET);
    add("pet_set", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_SET, 0, "Pet");
    add("scores", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_DICTIONARY);
    add("by_name", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_DICTIONARY, TESSERA_PROPERTY_NULLABLE, "Pet");
    add("places", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_DICTIONARY, TESSERA_PROPERTY_NULLABLE, "Address");
    add("extra", TESSERA_PROPERTY_MIXED, TESSERA_COLLECTION_DICTIONARY);

    add_class("Pet");
    add("name", TESSERA_PROPERTY_STRING);
    REQUIRE_OK(tessera_schema_add_linking_objects(schema, "owners", "Person", "pet"));
    REQUIRE_OK(tessera_schema_add_linking_objects(schema, "list_owners", "Person", "pets"));

    add_class("Address", TESSERA_CLASS_EMBEDDED);
    add("city", TESSERA_PROPERTY_STRING);

    add_class("AllTypes");
    for (int type = TESSERA_PROPERTY_INT; type <= TESSERA_PROPERTY_UUID; ++type) {
        if (type == TESSERA_PROPERTY_OBJECT || type == TESSERA_PROPERTY_LINKING_OBJECTS)
            continue;
        add(("p" + std::to_string(type)).c_str(), tessera_property_type_e(type), TESSERA_COLLECTION_NONE,
            TESSERA_PROPERTY_NULLABLE);
    }
    return schema;
}

struct Fixture {
    TestFile file;
    Owned<tessera_config_t> config;
    Owned<tessera_database_t> database;
    tessera_class_key_t person;
    tessera_class_key_t pet;
    tessera_class_key_t address;

    Fixture()
    {
        REQUIRE_OK(tessera_config_new(file.path.c_str(), config.out()));
        REQUIRE_OK(tessera_config_set_schema(config, make_schema(), 1));
        database = open();
        person = class_key("Person");
        pet = class_key("Pet");
        address = class_key("Address");
    }

    Owned<tessera_database_t> open()
    {
        Owned<tessera_database_t> opened;
        REQUIRE_OK(tessera_database_open(config, opened.out()));
        return opened;
    }

    tessera_class_key_t class_key(const char* name)
    {
        tessera_class_key_t key;
        REQUIRE_OK(tessera_database_find_class(database, name, &key));
        return key;
    }

    tessera_property_key_t property(tessera_class_key_t class_key, const char* name)
    {
        tessera_property_key_t key;
        REQUIRE_OK(tessera_database_find_property(database, class_key, name, &key));
        return key;
    }

    tessera_property_key_t p(const char* name)
    {
        return property(person, name);
    }

    template <typename Function>
    void write(Function&& function)
    {
        REQUIRE_OK(tessera_database_begin_write(database));
        function();
        REQUIRE_OK(tessera_database_commit(database));
    }

    Owned<tessera_object_t> add_person(int64_t id, const char* name = "")
    {
        Owned<tessera_object_t> object;
        auto key = tessera_int_value(id);
        REQUIRE_OK(tessera_object_create_with_primary_key(database, person, &key, object.out(), nullptr));
        auto value = tessera_string_value(name);
        REQUIRE_OK(tessera_object_set_value(object, p("name"), &value));
        return object;
    }

    Owned<tessera_object_t> add_pet(const char* name)
    {
        Owned<tessera_object_t> object;
        REQUIRE_OK(tessera_object_create(database, pet, object.out()));
        auto value = tessera_string_value(name);
        REQUIRE_OK(tessera_object_set_value(object, property(pet, "name"), &value));
        return object;
    }

    tessera_value_t get(tessera_object_t* object, const char* name)
    {
        tessera_value_t value;
        REQUIRE_OK(tessera_object_get_value(object, p(name), &value));
        return value;
    }

    tessera_errno_e set(tessera_object_t* object, const char* name, tessera_value_t value)
    {
        return tessera_object_set_value(object, p(name), &value);
    }

    Owned<tessera_results_t> query(const char* text, std::vector<tessera_query_arg_t> args = {})
    {
        Owned<tessera_results_t> results;
        REQUIRE_OK(tessera_query(database, person, text, args.data(), args.size(), results.out()));
        return results;
    }

    std::vector<int64_t> ids(tessera_results_t* results)
    {
        std::vector<int64_t> found;
        for (size_t i = 0; i < count(results); ++i) {
            Owned<tessera_object_t> object;
            REQUIRE_OK(tessera_results_get_object(results, i, object.out()));
            found.push_back(integer(get(object, "_id")));
        }
        return found;
    }

    static size_t count(tessera_results_t* results)
    {
        size_t count;
        REQUIRE_OK(tessera_results_count(results, &count));
        return count;
    }

    /// Notifications are prepared on another thread.
    void run_until(const std::function<bool()>& done)
    {
        for (int i = 0; i < 3000 && !done(); ++i) {
            REQUIRE_OK(tessera_database_run_pending(database));
            if (!done())
                wait_a_moment();
        }
        REQUIRE(done());
    }
};

tessera_value_t link_to(tessera_object_t* object)
{
    tessera_link_t link;
    REQUIRE_OK(tessera_object_get_link(object, &link));
    return tessera_link_value(link);
}

tessera_query_arg_t arg(const tessera_value_t& value)
{
    return {&value, 1, false};
}

std::vector<size_t> indexes(const tessera_changes_t* changes, tessera_change_kind_e kind)
{
    std::vector<size_t> found(tessera_changes_get_indexes(changes, kind, nullptr, 0));
    CHECK(tessera_changes_get_indexes(changes, kind, found.data(), found.size()) == found.size());
    return found;
}

Strings keys(const tessera_changes_t* changes, tessera_change_kind_e kind)
{
    std::vector<tessera_string_t> found(tessera_changes_get_keys(changes, kind, nullptr, 0));
    CHECK(tessera_changes_get_keys(changes, kind, found.data(), found.size()) == found.size());
    Strings copies;
    for (auto& key : found)
        copies.push_back(str(key));
    return copies;
}

/// What tessera_value_t has for values without a shorthand.
tessera_value_t value_of(tessera_value_type_e type)
{
    tessera_value_t value;
    std::memset(&value, 0, sizeof value);
    value.type = type;
    return value;
}

} // namespace

TEST_CASE("C: the header works in C", "[c]") {
    TestFile file;
    auto problem = tessera_test_from_c(file.path.c_str());
    INFO((problem ? problem : ""));
    CHECK(problem == nullptr);
}

TEST_CASE("C: library", "[c]") {
    CHECK(std::string(tessera_version()) == TESSERA_VERSION_STRING);

    SECTION("errors") {
        CHECK(std::string(tessera_error_name(TESSERA_ERR_NONE)) == "OK");
        CHECK(std::string(tessera_error_name(TESSERA_ERR_WRONG_THREAD)) == "WrongThread");
        CHECK(std::string(tessera_error_name(tessera_errno_e(12345))) == "unknown");
        CHECK(tessera_error_categories(TESSERA_ERR_NONE) == 0);
        CHECK((tessera_error_categories(TESSERA_ERR_WRONG_THREAD) & TESSERA_ERR_CAT_LOGIC));

        Owned<tessera_config_t> config;
        CHECK_ERROR(tessera_config_new(nullptr, config.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK(std::string(tessera_last_error_message()) == "'path' must not be NULL");
        // Every thread has its own
        on_another_thread([] {
            CHECK(std::string(tessera_last_error_message()) == "");
            CHECK_ERROR(tessera_schema_new(nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        });
        CHECK(std::string(tessera_last_error_message()) == "'path' must not be NULL");
    }

    SECTION("NULL can be released and freed") {
        tessera_release(nullptr);
        tessera_free(nullptr);
    }

    SECTION("decimal128") {
        tessera_decimal128_t decimal;
        char buffer[TESSERA_DECIMAL128_STRING_SIZE];
        for (const char* text : {"12.50", "-1.234567890123456789012345678901234E6144", "0", "Inf", "NaN"}) {
            REQUIRE_OK(tessera_decimal128_from_string(text, &decimal));
            REQUIRE_OK(tessera_decimal128_to_string(decimal, buffer, sizeof buffer));
            tessera_decimal128_t again;
            REQUIRE_OK(tessera_decimal128_from_string(buffer, &again));
            CHECK(std::memcmp(&decimal, &again, sizeof again) == 0);
        }
        CHECK_ERROR(tessera_decimal128_from_string("twelve", &decimal), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_decimal128_from_string(nullptr, &decimal), TESSERA_ERR_INVALID_ARGUMENT);
        REQUIRE_OK(tessera_decimal128_from_string("12.50", &decimal));
        CHECK_ERROR(tessera_decimal128_to_string(decimal, buffer, 5), TESSERA_ERR_INVALID_ARGUMENT);
        REQUIRE_OK(tessera_decimal128_to_string(decimal, buffer, 6));
        CHECK(std::string(buffer) == "12.50");
    }
}

TEST_CASE("C: logger", "[c]") {
    struct Log {
        std::mutex mutex;
        Strings messages;
        int freed = 0;
    } log;
    auto callback = [](void* userdata, tessera_log_level_e level, const char* category, const char* message) {
        auto& log = *static_cast<Log*>(userdata);
        std::lock_guard lock(log.mutex);
        CHECK(level >= TESSERA_LOG_DEBUG);
        CHECK(std::string(category).find("Tessera") == 0);
        log.messages.push_back(message);
    };
    auto free = [](void* userdata) {
        ++static_cast<Log*>(userdata)->freed;
    };
    auto default_logger = tessera::util::Logger::get_default_logger();
    auto level = tessera::util::LogCategory::database.get_default_level_threshold();

    CHECK_ERROR(tessera_set_logger(tessera_log_level_e(99), callback, &log, free), TESSERA_ERR_INVALID_ARGUMENT);
    CHECK(log.freed == 1);
    REQUIRE_OK(tessera_set_logger(TESSERA_LOG_DEBUG, callback, &log, free));
    {
        Fixture f;
        f.write([&] {
            f.add_person(1);
        });
    }
    tessera::util::Logger::set_default_logger(default_logger);
    tessera::util::LogCategory::database.set_default_level_threshold(level);
    CHECK(log.freed == 2);
    CHECK_FALSE(log.messages.empty());
}

TEST_CASE("C: schema", "[c]") {
    Owned<tessera_schema_t> schema;
    REQUIRE_OK(tessera_schema_new(schema.out()));

    SECTION("mistakes when building") {
        CHECK_ERROR(
            tessera_schema_add_property(schema, "x", TESSERA_PROPERTY_INT, TESSERA_COLLECTION_NONE, 0, nullptr),
            TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(tessera_schema_add_class(schema, nullptr, TESSERA_CLASS_TOP_LEVEL), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_schema_add_class(schema, "A", tessera_class_type_e(3)), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK(tessera_schema_class_count(schema) == 0);
        REQUIRE_OK(tessera_schema_add_class(schema, "A", TESSERA_CLASS_TOP_LEVEL));
        auto add = [&](tessera_property_type_e type, int collection, unsigned flags, const char* target) {
            return tessera_schema_add_property(schema, "x", type, tessera_collection_type_e(collection), flags,
                                               target);
        };
        CHECK_ERROR(add(tessera_property_type_e(99), 0, 0, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(add(TESSERA_PROPERTY_INT, 9, 0, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(add(TESSERA_PROPERTY_INT, 0, 1024, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(add(TESSERA_PROPERTY_INT, 0, 0, "A"), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(add(TESSERA_PROPERTY_OBJECT, 0, 0, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(add(TESSERA_PROPERTY_LINKING_OBJECTS, 0, 0, "A"), TESSERA_ERR_INVALID_ARGUMENT);
        REQUIRE_OK(add(TESSERA_PROPERTY_INT, 0, TESSERA_PROPERTY_PRIMARY_KEY, nullptr));
        CHECK_ERROR(add(TESSERA_PROPERTY_INT, 0, TESSERA_PROPERTY_PRIMARY_KEY, nullptr),
                    TESSERA_ERR_INVALID_ARGUMENT);
        CHECK(tessera_schema_class_count(nullptr) == 0);
    }

    SECTION("what core refuses when opening") {
        REQUIRE_OK(tessera_schema_add_class(schema, "A", TESSERA_CLASS_TOP_LEVEL));
        REQUIRE_OK(tessera_schema_add_property(schema, "b", TESSERA_PROPERTY_OBJECT, TESSERA_COLLECTION_NONE,
                                               TESSERA_PROPERTY_NULLABLE, "Missing"));
        TestFile file;
        Owned<tessera_config_t> config;
        Owned<tessera_database_t> database;
        REQUIRE_OK(tessera_config_new(file.path.c_str(), config.out()));
        REQUIRE_OK(tessera_config_set_schema(config, schema, 0));
        CHECK_ERROR(tessera_database_open(config, database.out()), TESSERA_ERR_SCHEMA_VALIDATION_FAILED);
    }

    SECTION("reading it back") {
        Fixture f;
        REQUIRE_OK(tessera_database_get_schema(f.database, schema.out()));
        REQUIRE(tessera_schema_class_count(schema) == 4);
        std::map<std::string, size_t> classes;
        tessera_class_info_t info;
        for (size_t i = 0; i < 4; ++i) {
            REQUIRE_OK(tessera_schema_get_class(schema, i, &info));
            classes[info.name] = i;
            CHECK(info.key == f.class_key(info.name));
            for (size_t j = 0; j < info.property_count; ++j) {
                tessera_property_info_t property;
                REQUIRE_OK(tessera_schema_get_property(schema, i, j, &property));
                CHECK(property.key == f.property(info.key, property.name));
            }
        }
        CHECK_ERROR(tessera_schema_get_class(schema, 4, &info), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);

        REQUIRE_OK(tessera_schema_get_class(schema, classes["Address"], &info));
        CHECK(info.type == TESSERA_CLASS_EMBEDDED);

        std::map<std::string, tessera_property_info_t> properties;
        auto read = [&](const char* name) {
            properties.clear();
            REQUIRE_OK(tessera_schema_get_class(schema, classes[name], &info));
            tessera_property_info_t property;
            for (size_t j = 0; j < info.property_count; ++j) {
                REQUIRE_OK(tessera_schema_get_property(schema, classes[name], j, &property));
                properties[property.name] = property;
            }
            CHECK_ERROR(tessera_schema_get_property(schema, classes[name], info.property_count, &property),
                        TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
        };
        read("Person");
        CHECK(properties["_id"].type == TESSERA_PROPERTY_INT);
        CHECK((properties["_id"].flags & TESSERA_PROPERTY_PRIMARY_KEY));
        CHECK(properties["name"].flags == TESSERA_PROPERTY_INDEXED);
        CHECK(properties["age"].flags == TESSERA_PROPERTY_NULLABLE);
        CHECK(properties["any"].type == TESSERA_PROPERTY_MIXED);
        CHECK(properties["any"].flags == TESSERA_PROPERTY_NULLABLE);
        CHECK(properties["pets"].type == TESSERA_PROPERTY_OBJECT);
        CHECK(properties["pets"].collection == TESSERA_COLLECTION_LIST);
        CHECK(std::string(properties["pets"].link_target) == "Pet");
        CHECK(properties["pets"].link_origin == nullptr);
        CHECK(properties["tags"].collection == TESSERA_COLLECTION_SET);
        CHECK(properties["scores"].collection == TESSERA_COLLECTION_DICTIONARY);
        CHECK(properties["scores"].link_target == nullptr);
        read("Pet");
        CHECK(properties["owners"].type == TESSERA_PROPERTY_LINKING_OBJECTS);
        CHECK(properties["owners"].collection == TESSERA_COLLECTION_NONE);
        CHECK(std::string(properties["owners"].link_target) == "Person");
        CHECK(std::string(properties["owners"].link_origin) == "pet");
        CHECK(properties["owners"].key != properties["list_owners"].key);

        uint64_t version;
        REQUIRE_OK(tessera_database_get_schema_version(f.database, &version));
        CHECK(version == 1);
        tessera_class_key_t class_key;
        CHECK_ERROR(tessera_database_find_class(f.database, "Nobody", &class_key), TESSERA_ERR_NO_SUCH_TABLE);
        tessera_property_key_t property_key;
        CHECK_ERROR(tessera_database_find_property(f.database, f.person, "nothing", &property_key),
                    TESSERA_ERR_INVALID_PROPERTY);
        CHECK_ERROR(tessera_database_find_property(f.database, 12345, "name", &property_key),
                    TESSERA_ERR_NO_SUCH_TABLE);
    }
}

TEST_CASE("C: open, close and delete", "[c]") {
    TestFile file;
    Owned<tessera_config_t> config;
    Owned<tessera_database_t> database;
    REQUIRE_OK(tessera_config_new(file.path.c_str(), config.out()));

    SECTION("without a schema") {
        tessera::skip_without_files();
        {
            Owned<tessera_config_t> with_schema;
            REQUIRE_OK(tessera_config_new(file.path.c_str(), with_schema.out()));
            REQUIRE_OK(tessera_config_set_schema(with_schema, make_schema(), 0));
            REQUIRE_OK(tessera_database_open(with_schema, database.out()));
        }
        database.reset();
        REQUIRE_OK(tessera_database_open(config, database.out()));
        tessera_class_key_t key;
        REQUIRE_OK(tessera_database_find_class(database, "Person", &key));
    }

    SECTION("closing and deleting") {
        tessera::skip_without_files();
        REQUIRE_OK(tessera_database_open(config, database.out()));
        CHECK_FALSE(tessera_database_is_closed(database));
        CHECK_ERROR(tessera_database_delete_files(file.path.c_str(), nullptr), TESSERA_ERR_DELETE_OPENED_DATABASE);
        REQUIRE_OK(tessera_database_close(database));
        REQUIRE_OK(tessera_database_close(database));
        CHECK(tessera_database_is_closed(database));
        CHECK_ERROR(tessera_database_begin_write(database), TESSERA_ERR_CLOSED_DATABASE);
        CHECK_ERROR(tessera_database_refresh(database, nullptr), TESSERA_ERR_CLOSED_DATABASE);
        REQUIRE_OK(tessera_database_run_pending(database));
        bool deleted = false;
        REQUIRE_OK(tessera_database_delete_files(file.path.c_str(), &deleted));
        CHECK(deleted);
        CHECK_FALSE(tessera::util::File::exists(file.path));
        REQUIRE_OK(tessera_database_delete_files(file.path.c_str(), &deleted));
        CHECK_FALSE(deleted);
    }

    SECTION("mistakes") {
        Owned<tessera_config_t> empty;
        CHECK_ERROR(tessera_config_new("", empty.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_config_set_schema(config, make_schema(), UINT64_MAX), TESSERA_ERR_INVALID_SCHEMA_VERSION);
        CHECK_ERROR(tessera_config_set_schema(config, nullptr, 0), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_config_set_schema_mode(config, tessera_schema_mode_e(99)), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_database_open(nullptr, database.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_database_open(config, nullptr), TESSERA_ERR_INVALID_ARGUMENT);
        uint8_t key[64] = {};
        CHECK_ERROR(tessera_config_set_encryption_key(config, key, 63), TESSERA_ERR_INVALID_ENCRYPTION_KEY);
        CHECK_ERROR(tessera_config_set_encryption_key(config, nullptr, 64), TESSERA_ERR_INVALID_ARGUMENT);
    }

#if TESSERA_ENABLE_ENCRYPTION
    SECTION("encryption") {
        uint8_t key[64] = {1, 2, 3};
        REQUIRE_OK(tessera_config_set_encryption_key(config, key, sizeof key));
        REQUIRE_OK(tessera_config_set_schema(config, make_schema(), 0));
        REQUIRE_OK(tessera_database_open(config, database.out()));
        database.reset();
        key[0] = 9;
        REQUIRE_OK(tessera_config_set_encryption_key(config, key, sizeof key));
        CHECK_ERROR(tessera_database_open(config, database.out()), TESSERA_ERR_INVALID_DATABASE);
        key[0] = 1;
        REQUIRE_OK(tessera_config_set_encryption_key(config, key, sizeof key));
        REQUIRE_OK(tessera_database_open(config, database.out()));
    }
#endif

    SECTION("in memory") {
        REQUIRE_OK(tessera_config_set_in_memory(config, true));
        REQUIRE_OK(tessera_config_set_schema(config, make_schema(), 0));
        REQUIRE_OK(tessera_database_open(config, database.out()));
        tessera_class_key_t pet;
        REQUIRE_OK(tessera_database_find_class(database, "Pet", &pet));
        REQUIRE_OK(tessera_database_begin_write(database));
        Owned<tessera_object_t> object;
        REQUIRE_OK(tessera_object_create(database, pet, object.out()));
        REQUIRE_OK(tessera_database_commit(database));
        object.reset();
        database.reset();
        REQUIRE_OK(tessera_database_open(config, database.out()));
        Owned<tessera_results_t> results;
        REQUIRE_OK(tessera_query(database, pet, nullptr, nullptr, 0, results.out()));
        CHECK(Fixture::count(results) == 0);
    }

    SECTION("schema modes") {
        tessera::skip_without_files();
        REQUIRE_OK(tessera_config_set_schema(config, make_schema(), 0));
        REQUIRE_OK(tessera_database_open(config, database.out()));
        database.reset();
        for (auto mode : {TESSERA_SCHEMA_IMMUTABLE, TESSERA_SCHEMA_READ_ONLY}) {
            REQUIRE_OK(tessera_config_set_schema_mode(config, mode));
            REQUIRE_OK(tessera_database_open(config, database.out()));
            CHECK_ERROR(tessera_database_begin_write(database), TESSERA_ERR_WRONG_TRANSACTION_STATE);
            Observer observer;
            Owned<tessera_subscription_t> subscription;
            if (mode == TESSERA_SCHEMA_IMMUTABLE) {
                CHECK_ERROR(tessera_database_on_change(database, Observer::call, &observer, Observer::free,
                                                       subscription.out()),
                            TESSERA_ERR_WRONG_TRANSACTION_STATE);
                CHECK(observer.freed == 1);
            }
            database.reset();
        }
        for (auto mode : {TESSERA_SCHEMA_RESET_FILE, TESSERA_SCHEMA_ADDITIVE, TESSERA_SCHEMA_AUTOMATIC}) {
            REQUIRE_OK(tessera_config_set_schema_mode(config, mode));
            REQUIRE_OK(tessera_database_open(config, database.out()));
            database.reset();
        }
    }
}

TEST_CASE("C: initial data and migration", "[c]") {
    tessera::skip_without_files();
    TestFile file;
    Owned<tessera_config_t> config;
    Owned<tessera_database_t> database;
    REQUIRE_OK(tessera_config_new(file.path.c_str(), config.out()));

    auto set_schema = [&](const char* property, tessera_property_type_e type, uint64_t version) {
        Owned<tessera_schema_t> schema;
        REQUIRE_OK(tessera_schema_new(schema.out()));
        REQUIRE_OK(tessera_schema_add_class(schema, "Thing", TESSERA_CLASS_TOP_LEVEL));
        REQUIRE_OK(tessera_schema_add_property(schema, property, type, TESSERA_COLLECTION_NONE,
                                               TESSERA_PROPERTY_PRIMARY_KEY, nullptr));
        REQUIRE_OK(tessera_config_set_schema(config, schema, version));
    };
    auto count = [&] {
        tessera_class_key_t thing;
        REQUIRE_OK(tessera_database_find_class(database, "Thing", &thing));
        Owned<tessera_results_t> results;
        REQUIRE_OK(tessera_query(database, thing, nullptr, nullptr, 0, results.out()));
        return Fixture::count(results);
    };

    struct State {
        bool answer = true;
        int calls = 0;
        int freed = 0;
        std::function<void(tessera_database_t*, tessera_database_t*)> migrate;
    } state;
    auto free = [](void* userdata) {
        ++static_cast<State*>(userdata)->freed;
    };
    auto initial = [](void* userdata, tessera_database_t* database) {
        auto& state = *static_cast<State*>(userdata);
        ++state.calls;
        CHECK(tessera_database_is_writing(database));
        tessera_class_key_t thing;
        REQUIRE_OK(tessera_database_find_class(database, "Thing", &thing));
        for (int i = 1; i <= 3; ++i) {
            auto key = tessera_int_value(i);
            Owned<tessera_object_t> object;
            REQUIRE_OK(tessera_object_create_with_primary_key(database, thing, &key, object.out(), nullptr));
        }
        return state.answer;
    };

    set_schema("id", TESSERA_PROPERTY_INT, 0);
    REQUIRE_OK(tessera_config_set_initial_data(config, initial, &state, free));
    state.answer = false;
    CHECK_ERROR(tessera_database_open(config, database.out()), TESSERA_ERR_CALLBACK);
    state.answer = true;
    REQUIRE_OK(tessera_database_open(config, database.out()));
    CHECK(state.calls == 2);
    CHECK(count() == 3);
    database.reset();
    REQUIRE_OK(tessera_config_set_initial_data(config, nullptr, nullptr, nullptr));
    CHECK(state.freed == 1);

    SECTION("a property, which is the primary key, gets another type and name") {
        set_schema("key", TESSERA_PROPERTY_STRING, 1);
        // Without a migration function, all have the same new key
        CHECK_ERROR(tessera_database_open(config, database.out()), TESSERA_ERR_MIGRATION_FAILED);
        state.migrate = [](tessera_database_t* old_database, tessera_database_t* new_database) {
            tessera_class_key_t old_class, new_class;
            tessera_property_key_t id, key;
            REQUIRE_OK(tessera_database_find_class(old_database, "Thing", &old_class));
            REQUIRE_OK(tessera_database_find_class(new_database, "Thing", &new_class));
            REQUIRE_OK(tessera_database_find_property(old_database, old_class, "id", &id));
            REQUIRE_OK(tessera_database_find_property(new_database, new_class, "key", &key));
            CHECK_ERROR(tessera_database_rename_property(old_database, "Thing", "id", "key"),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            Owned<tessera_results_t> results;
            REQUIRE_OK(tessera_query(new_database, new_class, nullptr, nullptr, 0, results.out()));
            for (size_t i = 0; i < 3; ++i) {
                Owned<tessera_object_t> old_object, new_object;
                REQUIRE_OK(tessera_results_get_object(results, i, new_object.out()));
                tessera_link_t link;
                REQUIRE_OK(tessera_object_get_link(new_object, &link));
                link.class_key = old_class;
                REQUIRE_OK(tessera_object_get(old_database, link, old_object.out()));
                tessera_value_t value;
                REQUIRE_OK(tessera_object_get_value(old_object, id, &value));
                auto text = "thing " + std::to_string(integer(value));
                value = tessera_string_value(text.c_str());
                REQUIRE_OK(tessera_object_set_value(new_object, key, &value));
            }
            // The file has no primary key yet
            for (const char* text : {"thing 2", "new", "new"}) {
                auto value = tessera_string_value(text);
                Owned<tessera_object_t> object;
                bool created;
                REQUIRE_OK(
                    tessera_object_create_with_primary_key(new_database, new_class, &value, object.out(), &created));
                static int news = 0;
                CHECK(created == (text == std::string("new") && news++ == 0));
            }
        };
    }

    SECTION("a property is renamed") {
        set_schema("number", TESSERA_PROPERTY_INT, 1);
        state.migrate = [](tessera_database_t*, tessera_database_t* new_database) {
            CHECK_ERROR(tessera_database_rename_property(new_database, "Thing", "nothing", "number"),
                        TESSERA_ERR_INVALID_PROPERTY);
            REQUIRE_OK(tessera_database_rename_property(new_database, "Thing", "id", "number"));
        };
    }

    state.calls = 0;
    state.answer = false;
    auto migration = [](void* userdata, tessera_database_t* old_database, tessera_database_t* new_database) {
        auto& state = *static_cast<State*>(userdata);
        ++state.calls;
        if (state.answer)
            state.migrate(old_database, new_database);
        return state.answer;
    };
    REQUIRE_OK(tessera_config_set_migration(config, migration, &state, free));
    CHECK_ERROR(tessera_database_open(config, database.out()), TESSERA_ERR_CALLBACK);
    state.answer = true;
    REQUIRE_OK(tessera_database_open(config, database.out()));
    CHECK(state.calls == 2);
    CHECK(count() >= 3);
    CHECK_ERROR(tessera_database_rename_property(database, "Thing", "a", "b"), TESSERA_ERR_ILLEGAL_OPERATION);
    config.reset();
    database.reset();
    CHECK(state.freed == 2);
}

TEST_CASE("C: transactions", "[c]") {
    Fixture f;
    auto other = f.open();
    auto results = f.query(nullptr);

    CHECK_ERROR(tessera_database_commit(f.database), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_ERROR(tessera_database_rollback(f.database), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_FALSE(tessera_database_is_writing(f.database));

    REQUIRE_OK(tessera_database_begin_write(f.database));
    CHECK(tessera_database_is_writing(f.database));
    CHECK_ERROR(tessera_database_begin_write(f.database), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    auto object = f.add_person(1);
    CHECK(f.count(results) == 1);
    REQUIRE_OK(tessera_database_rollback(f.database));
    CHECK(f.count(results) == 0);
    CHECK_FALSE(tessera_object_is_valid(object));
    tessera_value_t value;
    CHECK_ERROR(tessera_object_get_value(object, f.p("name"), &value), TESSERA_ERR_INVALIDATED_OBJECT);

    Owned<tessera_results_t> of_other;
    REQUIRE_OK(tessera_query(other, f.person, nullptr, nullptr, 0, of_other.out()));
    CHECK(f.count(of_other) == 0);
    f.write([&] {
        f.add_person(2);
    });
    bool changed = false;
    REQUIRE_OK(tessera_database_refresh(other, &changed));
    CHECK(changed);
    CHECK(f.count(of_other) == 1);
    REQUIRE_OK(tessera_database_refresh(other, &changed));
    CHECK_FALSE(changed);

    // Everything that writes needs a transaction
    object = Owned<tessera_object_t>();
    auto key = tessera_int_value(2);
    REQUIRE_OK(tessera_object_find(f.database, f.person, &key, object.out()));
    REQUIRE(object);
    CHECK_ERROR(f.set(object, "age", key), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_ERROR(tessera_object_delete(object), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    Owned<tessera_object_t> created;
    CHECK_ERROR(tessera_object_create(f.database, f.pet, created.out()), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_ERROR(tessera_object_create_with_primary_key(f.database, f.person, &key, created.out(), nullptr),
                TESSERA_ERR_WRONG_TRANSACTION_STATE);
    Owned<tessera_list_t> list;
    REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
    CHECK_ERROR(tessera_list_insert_value(list, 0, &key), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_ERROR(tessera_list_clear(list), TESSERA_ERR_WRONG_TRANSACTION_STATE);
    CHECK_ERROR(tessera_results_delete_all(results), TESSERA_ERR_WRONG_TRANSACTION_STATE);

    // Compacting needs the file for itself, and no transaction
    tessera::skip_without_files();
    bool compacted = true;
    REQUIRE_OK(tessera_database_compact(f.database, &compacted));
    CHECK_FALSE(compacted);
    of_other.reset();
    other.reset();
    REQUIRE_OK(tessera_database_compact(f.database, &compacted));
    CHECK(compacted);
}

TEST_CASE("C: copy", "[c]") {
    tessera::skip_without_files();
    Fixture f;
    f.write([&] {
        f.add_person(7, "Ada");
    });
    TestFile target;
    Owned<tessera_config_t> config;
    REQUIRE_OK(tessera_config_new(target.path.c_str(), config.out()));
    REQUIRE_OK(tessera_database_write_copy(f.database, config));
    CHECK_ERROR(tessera_database_write_copy(f.database, config), TESSERA_ERR_FILE_ALREADY_EXISTS);
    Owned<tessera_database_t> copy;
    REQUIRE_OK(tessera_database_open(config, copy.out()));
    Owned<tessera_object_t> object;
    auto key = tessera_int_value(7);
    REQUIRE_OK(tessera_object_find(copy, f.person, &key, object.out()));
    CHECK(object);
}

TEST_CASE("C: objects", "[c]") {
    Fixture f;
    Owned<tessera_object_t> object;
    tessera_value_t value;
    REQUIRE_OK(tessera_database_begin_write(f.database));

    SECTION("create and find") {
        bool created = false;
        auto key = tessera_int_value(1);
        REQUIRE_OK(tessera_object_create_with_primary_key(f.database, f.person, &key, object.out(), &created));
        CHECK(created);
        Owned<tessera_object_t> again;
        REQUIRE_OK(tessera_object_create_with_primary_key(f.database, f.person, &key, again.out(), &created));
        CHECK_FALSE(created);
        CHECK(link_to(object).as.link.object_key == link_to(again).as.link.object_key);
        REQUIRE_OK(tessera_object_find(f.database, f.person, &key, again.out()));
        CHECK(again);
        key = tessera_int_value(2);
        REQUIRE_OK(tessera_object_find(f.database, f.person, &key, again.out()));
        CHECK_FALSE(again);

        auto link = link_to(object).as.link;
        REQUIRE_OK(tessera_object_get(f.database, link, again.out()));
        CHECK(again);
        REQUIRE_OK(tessera_object_delete(object));
        CHECK_FALSE(tessera_object_is_valid(object));
        CHECK_ERROR(tessera_object_delete(object), TESSERA_ERR_INVALIDATED_OBJECT);
        CHECK_ERROR(tessera_object_get_link(object, &link), TESSERA_ERR_INVALIDATED_OBJECT);
        REQUIRE_OK(tessera_object_get(f.database, link, again.out()));
        CHECK_FALSE(again);
        for (int64_t bad_key : {int64_t(-1), int64_t(-2), INT64_MIN, INT64_MAX}) {
            link.object_key = bad_key;
            REQUIRE_OK(tessera_object_get(f.database, link, again.out()));
            CHECK_FALSE(again);
        }
        link.class_key = 777;
        CHECK_ERROR(tessera_object_get(f.database, link, again.out()), TESSERA_ERR_NO_SUCH_TABLE);
    }

    SECTION("mistakes when creating") {
        auto key = tessera_string_value("1");
        CHECK_ERROR(tessera_object_create_with_primary_key(f.database, f.person, &key, object.out(), nullptr),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_find(f.database, f.person, &key, object.out()),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        key = tessera_null_value();
        CHECK_ERROR(tessera_object_create_with_primary_key(f.database, f.person, &key, object.out(), nullptr),
                    TESSERA_ERR_PROPERTY_NOT_NULLABLE);
        CHECK_ERROR(tessera_object_create_with_primary_key(f.database, f.pet, &key, object.out(), nullptr),
                    TESSERA_ERR_UNEXPECTED_PRIMARY_KEY);
        CHECK_ERROR(tessera_object_create(f.database, f.person, object.out()), TESSERA_ERR_MISSING_PRIMARY_KEY);
        CHECK_ERROR(tessera_object_create(f.database, f.address, object.out()), TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(tessera_object_create(f.database, 777, object.out()), TESSERA_ERR_NO_SUCH_TABLE);
    }

    SECTION("every type") {
        auto all_types = f.class_key("AllTypes");
        REQUIRE_OK(tessera_object_create(f.database, all_types, object.out()));
        std::map<int, tessera_value_t> values;
        values[TESSERA_PROPERTY_INT] = tessera_int_value(INT64_MIN);
        values[TESSERA_PROPERTY_BOOL] = tessera_bool_value(true);
        values[TESSERA_PROPERTY_STRING] = tessera_string_value("Zo\xc3\xab");
        const uint8_t bytes[] = {0, 1, 0, 255};
        values[TESSERA_PROPERTY_BINARY] = value_of(TESSERA_VALUE_BINARY);
        values[TESSERA_PROPERTY_BINARY].as.binary = {bytes, 4};
        values[TESSERA_PROPERTY_TIMESTAMP] = value_of(TESSERA_VALUE_TIMESTAMP);
        values[TESSERA_PROPERTY_TIMESTAMP].as.timestamp = {-5, -999999999};
        values[TESSERA_PROPERTY_FLOAT] = value_of(TESSERA_VALUE_FLOAT);
        values[TESSERA_PROPERTY_FLOAT].as.float_number = 0.5f;
        values[TESSERA_PROPERTY_DOUBLE] = tessera_double_value(-1.25);
        values[TESSERA_PROPERTY_DECIMAL128] = value_of(TESSERA_VALUE_DECIMAL128);
        REQUIRE_OK(tessera_decimal128_from_string("3.1400", &values[TESSERA_PROPERTY_DECIMAL128].as.decimal128));
        values[TESSERA_PROPERTY_OBJECT_ID] = value_of(TESSERA_VALUE_OBJECT_ID);
        values[TESSERA_PROPERTY_UUID] = value_of(TESSERA_VALUE_UUID);
        for (uint8_t i = 0; i < 12; ++i)
            values[TESSERA_PROPERTY_OBJECT_ID].as.object_id.bytes[i] = i;
        for (uint8_t i = 0; i < 16; ++i)
            values[TESSERA_PROPERTY_UUID].as.uuid.bytes[i] = 200 + i;

        auto mixed = f.property(all_types, "p9");
        for (auto& [type, expected] : values) {
            CAPTURE(type);
            auto own = f.property(all_types, ("p" + std::to_string(type)).c_str());
            for (auto property : {own, mixed}) {
                REQUIRE_OK(tessera_object_set_value(object, property, &expected));
                REQUIRE_OK(tessera_object_get_value(object, property, &value));
                REQUIRE(value.type == expected.type);
                if (type == TESSERA_PROPERTY_STRING)
                    CHECK(str(value) == str(expected));
                else if (type == TESSERA_PROPERTY_BINARY)
                    CHECK((value.as.binary.size == 4 && std::memcmp(value.as.binary.data, bytes, 4) == 0));
                else if (type == TESSERA_PROPERTY_BOOL)
                    CHECK(value.as.boolean);
                else if (type == TESSERA_PROPERTY_FLOAT)
                    CHECK(value.as.float_number == 0.5f);
                else if (type == TESSERA_PROPERTY_TIMESTAMP)
                    CHECK((value.as.timestamp.seconds == -5 && value.as.timestamp.nanoseconds == -999999999));
                else
                    CHECK(std::memcmp(&value.as, &expected.as,
                                      type == TESSERA_PROPERTY_UUID || type == TESSERA_PROPERTY_DECIMAL128 ? 16
                                      : type == TESSERA_PROPERTY_OBJECT_ID                                 ? 12
                                                                                                           : 8) == 0);
            }
            // The wrong type is an error for each
            for (auto& [other_type, other] : values) {
                if (type != other_type)
                    CHECK_ERROR(tessera_object_set_value(object, own, &other), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            }
            auto null = tessera_null_value();
            REQUIRE_OK(tessera_object_set_value(object, own, &null));
            REQUIRE_OK(tessera_object_get_value(object, own, &value));
            CHECK(value.type == TESSERA_VALUE_NULL);
        }
    }

    SECTION("strings and binaries that are empty or NULL") {
        REQUIRE_OK(tessera_object_create(f.database, f.class_key("AllTypes"), object.out()));
        auto string = f.property(f.class_key("AllTypes"), "p2");
        auto binary = f.property(f.class_key("AllTypes"), "p3");
        auto empty = value_of(TESSERA_VALUE_STRING);
        REQUIRE_OK(tessera_object_set_value(object, string, &empty));
        REQUIRE_OK(tessera_object_get_value(object, string, &value));
        CHECK(value.type == TESSERA_VALUE_STRING);
        CHECK(value.as.string.size == 0);
        empty = value_of(TESSERA_VALUE_BINARY);
        REQUIRE_OK(tessera_object_set_value(object, binary, &empty));
        REQUIRE_OK(tessera_object_get_value(object, binary, &value));
        CHECK(value.type == TESSERA_VALUE_BINARY);
        CHECK(value.as.binary.size == 0);
        empty.as.binary.size = 3;
        CHECK_ERROR(tessera_object_set_value(object, binary, &empty), TESSERA_ERR_INVALID_ARGUMENT);
        empty.type = TESSERA_VALUE_STRING;
        CHECK_ERROR(tessera_object_set_value(object, string, &empty), TESSERA_ERR_INVALID_ARGUMENT);
        std::string big(17 * 1024 * 1024, 'x');
        value = tessera_string_value(big.c_str());
        CHECK_ERROR(tessera_object_set_value(object, string, &value), TESSERA_ERR_LIMIT_EXCEEDED);
    }

    SECTION("values that are not possible") {
        object = f.add_person(1);
        value = value_of(tessera_value_type_e(99));
        CHECK_ERROR(f.set(object, "any", value), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(f.set(object, "any", value_of(TESSERA_VALUE_LIST)), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(f.set(object, "any", value_of(TESSERA_VALUE_DICTIONARY)), TESSERA_ERR_INVALID_ARGUMENT);
        value = value_of(TESSERA_VALUE_TIMESTAMP);
        for (auto [seconds, nanoseconds] : std::vector<std::pair<int64_t, int32_t>>{
                 {1, -1}, {-1, 1}, {0, 1000000000}, {0, -1000000000}, {0, INT32_MIN}, {0, INT32_MAX}}) {
            value.as.timestamp = {seconds, nanoseconds};
            CHECK_ERROR(f.set(object, "any", value), TESSERA_ERR_INVALID_ARGUMENT);
        }
        CHECK_ERROR(f.set(object, "name", tessera_null_value()), TESSERA_ERR_PROPERTY_NOT_NULLABLE);
        CHECK_ERROR(f.set(object, "_id", tessera_int_value(2)), TESSERA_ERR_MODIFY_PRIMARY_KEY);
        CHECK_ERROR(tessera_object_add_int(object, f.p("_id"), 1), TESSERA_ERR_MODIFY_PRIMARY_KEY);
        CHECK_ERROR(tessera_object_set_value(object, f.p("name"), nullptr), TESSERA_ERR_INVALID_ARGUMENT);
    }

    SECTION("properties that are something else") {
        object = f.add_person(1);
        auto owner_pet = f.add_pet("Rex");
        for (tessera_property_key_t bad : {int64_t(0), int64_t(-1), int64_t(12345), INT64_MAX, INT64_MIN})
            CHECK_ERROR(tessera_object_get_value(object, bad, &value), TESSERA_ERR_INVALID_PROPERTY);
        // That of another class
        CHECK(f.property(f.pet, "name") != f.p("name"));
        CHECK_ERROR(tessera_object_get_value(object, f.property(f.pet, "name"), &value),
                    TESSERA_ERR_INVALID_PROPERTY);
        value = tessera_int_value(1);
        for (const char* name : {"numbers", "tags", "scores", "pets", "anything"}) {
            CHECK_ERROR(tessera_object_get_value(object, f.p(name), &value), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_object_set_value(object, f.p(name), &value), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        }
        auto owners = f.property(f.pet, "owners");
        CHECK_ERROR(tessera_object_get_value(owner_pet, owners, &value), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_set_value(owner_pet, owners, &value), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_add_int(owner_pet, owners, 1), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);

        Owned<tessera_list_t> list;
        Owned<tessera_set_t> set;
        Owned<tessera_dictionary_t> dictionary;
        Owned<tessera_results_t> results;
        for (const char* name : {"name", "any", "tags", "scores", "pet"})
            CHECK_ERROR(tessera_object_get_list(object, f.p(name), list.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        for (const char* name : {"name", "any", "numbers", "scores", "pet"})
            CHECK_ERROR(tessera_object_get_set(object, f.p(name), set.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        for (const char* name : {"name", "any", "numbers", "tags", "pet"})
            CHECK_ERROR(tessera_object_get_dictionary(object, f.p(name), dictionary.out()),
                        TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        for (const char* name : {"name", "anything", "extra", "pet"}) {
            CHECK_ERROR(tessera_object_set_list(object, f.p(name), list.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_object_set_dictionary(object, f.p(name), dictionary.out()),
                        TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_object_get_linking_objects(object, f.p(name), results.out()),
                        TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        }
        CHECK_ERROR(tessera_object_get_list(owner_pet, owners, list.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_get_set(owner_pet, owners, set.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_get_dictionary(owner_pet, owners, dictionary.out()),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
    }

    SECTION("counters") {
        object = f.add_person(1);
        CHECK_ERROR(tessera_object_add_int(object, f.p("age"), 1), TESSERA_ERR_ILLEGAL_OPERATION); // null
        REQUIRE_OK(f.set(object, "age", tessera_int_value(40)));
        REQUIRE_OK(tessera_object_add_int(object, f.p("age"), 2));
        CHECK(integer(f.get(object, "age")) == 42);
        CHECK_ERROR(tessera_object_add_int(object, f.p("name"), 1), TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(tessera_object_add_int(object, f.p("numbers"), 1), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
    }

    SECTION("links") {
        object = f.add_person(1);
        auto other = f.add_person(2);
        auto rex = f.add_pet("Rex");
        CHECK(f.get(object, "pet").type == TESSERA_VALUE_NULL);
        for (const char* name : {"pet", "any"}) {
            REQUIRE_OK(f.set(object, name, link_to(rex)));
            value = f.get(object, name);
            REQUIRE(value.type == TESSERA_VALUE_LINK);
            CHECK(value.as.link.class_key == f.pet);
            Owned<tessera_object_t> target;
            REQUIRE_OK(tessera_object_get(f.database, value.as.link, target.out()));
            REQUIRE_OK(tessera_object_get_value(target, f.property(f.pet, "name"), &value));
            CHECK(str(value) == "Rex");
        }
        CHECK_ERROR(f.set(object, "pet", link_to(other)), TESSERA_ERR_OBJECT_TYPE_MISMATCH);
        CHECK_ERROR(f.set(object, "name", link_to(other)), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);

        Owned<tessera_results_t> owners;
        REQUIRE_OK(tessera_object_get_linking_objects(rex, f.property(f.pet, "owners"), owners.out()));
        CHECK(f.ids(owners) == std::vector<int64_t>{1});
        REQUIRE_OK(f.set(other, "pet", link_to(rex)));
        CHECK(f.count(owners) == 2);

        auto link = link_to(rex);
        REQUIRE_OK(tessera_object_delete(rex));
        CHECK(f.get(object, "pet").type == TESSERA_VALUE_NULL);
        CHECK(f.get(object, "any").type == TESSERA_VALUE_NULL);
        for (const char* name : {"pet", "any"}) {
            CHECK_ERROR(f.set(object, name, link), TESSERA_ERR_NO_SUCH_OBJECT);
            for (int64_t bad_key : {int64_t(-1), int64_t(-5), INT64_MIN, INT64_MAX}) {
                link.as.link.object_key = bad_key;
                CHECK_ERROR(f.set(object, name, link), TESSERA_ERR_NO_SUCH_OBJECT);
            }
        }
        link.as.link.class_key = 777;
        CHECK_ERROR(f.set(object, "any", link), TESSERA_ERR_NO_SUCH_TABLE);
        CHECK_ERROR(f.set(object, "pet", link), TESSERA_ERR_OBJECT_TYPE_MISMATCH);
    }

    SECTION("embedded objects") {
        object = f.add_person(1);
        Owned<tessera_object_t> address, second;
        REQUIRE_OK(tessera_object_set_embedded(object, f.p("address"), address.out()));
        auto city = f.property(f.address, "city");
        value = tessera_string_value("Leiden");
        REQUIRE_OK(tessera_object_set_value(address, city, &value));
        REQUIRE(f.get(object, "address").type == TESSERA_VALUE_LINK);
        CHECK_ERROR(f.set(object, "address", link_to(address)), TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(f.set(object, "any", link_to(address)), TESSERA_ERR_ILLEGAL_OPERATION);
        REQUIRE_OK(tessera_object_set_embedded(object, f.p("address"), second.out()));
        CHECK_FALSE(tessera_object_is_valid(address));
        CHECK_ERROR(tessera_object_set_embedded(object, f.p("pet"), address.out()),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_set_embedded(object, f.p("name"), address.out()),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_object_set_embedded(object, f.p("addresses"), address.out()),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        REQUIRE_OK(f.set(object, "address", tessera_null_value()));
        CHECK_FALSE(tessera_object_is_valid(second));
    }

    SECTION("JSON") {
        object = f.add_person(5, "Ada");
        char* json = nullptr;
        REQUIRE_OK(tessera_object_to_json(object, &json));
        CHECK(std::string(json).find("\"name\":\"Ada\"") != std::string::npos);
        tessera_free(json);
    }
}

TEST_CASE("C: lists", "[c]") {
    Fixture f;
    REQUIRE_OK(tessera_database_begin_write(f.database));
    auto object = f.add_person(1);
    Owned<tessera_list_t> list;
    tessera_value_t value;
    size_t count, index;

    SECTION("numbers") {
        REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
        CHECK(tessera_list_is_valid(list));
        for (int i = 0; i < 5; ++i) {
            value = tessera_int_value(i * 10);
            REQUIRE_OK(tessera_list_insert_value(list, i, &value));
        }
        auto numbers = [&] {
            std::vector<int64_t> found;
            REQUIRE_OK(tessera_list_count(list, &count));
            for (size_t i = 0; i < count; ++i) {
                REQUIRE_OK(tessera_list_get_value(list, i, &value));
                found.push_back(integer(value));
            }
            return found;
        };
        CHECK(numbers() == std::vector<int64_t>{0, 10, 20, 30, 40});
        value = tessera_int_value(5);
        REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        REQUIRE_OK(tessera_list_set_value(list, 1, &value));
        REQUIRE_OK(tessera_list_erase(list, 2));
        REQUIRE_OK(tessera_list_move(list, 0, 4));
        CHECK(numbers() == std::vector<int64_t>{5, 20, 30, 40, 5});
        value = tessera_int_value(30);
        REQUIRE_OK(tessera_list_find_value(list, &value, &index));
        CHECK(index == 2);
        for (auto missing :
             {tessera_int_value(31), tessera_null_value(), tessera_string_value("30"), tessera_double_value(30)}) {
            REQUIRE_OK(tessera_list_find_value(list, &missing, &index));
            CHECK(index == SIZE_MAX);
        }

        for (size_t bad : {size_t(5), size_t(6), SIZE_MAX}) {
            CHECK_ERROR(tessera_list_get_value(list, bad, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            CHECK_ERROR(tessera_list_set_value(list, bad, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            CHECK_ERROR(tessera_list_erase(list, bad), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            CHECK_ERROR(tessera_list_move(list, bad, 0), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            CHECK_ERROR(tessera_list_move(list, 0, bad), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            if (bad != 5)
                CHECK_ERROR(tessera_list_insert_value(list, bad, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
        }
        value = tessera_null_value();
        CHECK_ERROR(tessera_list_insert_value(list, 0, &value), TESSERA_ERR_PROPERTY_NOT_NULLABLE);
        value = tessera_string_value("x");
        CHECK_ERROR(tessera_list_insert_value(list, 0, &value), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        Owned<tessera_object_t> embedded;
        CHECK_ERROR(tessera_list_insert_embedded(list, 0, embedded.out()), TESSERA_ERR_ILLEGAL_OPERATION);
        Owned<tessera_list_t> inner;
        CHECK_ERROR(tessera_list_insert_list(list, 0, inner.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        CHECK_ERROR(tessera_list_get_list(list, 0, inner.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);

        Owned<tessera_results_t> results, sorted, distinct;
        REQUIRE_OK(tessera_list_to_results(list, results.out()));
        const char* self = "self";
        bool ascending = false;
        REQUIRE_OK(tessera_results_sort(results, &self, &ascending, 1, sorted.out()));
        REQUIRE_OK(tessera_results_get_value(sorted, 0, &value));
        CHECK(integer(value) == 40);
        value = tessera_int_value(30);
        REQUIRE_OK(tessera_results_find_value(sorted, &value, &index));
        CHECK(index == 1);
        value = tessera_string_value("30");
        REQUIRE_OK(tessera_results_find_value(sorted, &value, &index));
        CHECK(index == SIZE_MAX);
        REQUIRE_OK(tessera_results_distinct(results, &self, 1, distinct.out()));
        CHECK(f.count(distinct) == 4);
        REQUIRE_OK(tessera_results_aggregate(results, TESSERA_AGGREGATE_SUM, 0, &value));
        CHECK(integer(value) == 100);
        REQUIRE_OK(tessera_results_aggregate(results, TESSERA_AGGREGATE_AVERAGE, 0, &value));
        CHECK(value.as.double_number == 20);
        CHECK_ERROR(tessera_results_delete_all(distinct), TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(tessera_results_snapshot(results, distinct.out()), TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK_ERROR(tessera_results_query(results, "TRUEPREDICATE", nullptr, 0, distinct.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        const char* wrong = "age";
        CHECK_ERROR(tessera_results_sort(results, &wrong, &ascending, 1, sorted.out()), TESSERA_ERR_INVALID_ARGUMENT);

        REQUIRE_OK(tessera_list_clear(list));
        CHECK(numbers().empty());
        REQUIRE_OK(tessera_object_delete(object));
        CHECK_FALSE(tessera_list_is_valid(list));
        CHECK_ERROR(tessera_list_count(list, &count), TESSERA_ERR_INVALIDATED_OBJECT);
        CHECK_ERROR(tessera_results_count(results, &count), TESSERA_ERR_STALE_ACCESSOR);
        CHECK_FALSE(tessera_results_is_valid(results));
    }

    SECTION("null strings") {
        REQUIRE_OK(tessera_object_get_list(object, f.p("notes"), list.out()));
        value = tessera_null_value();
        REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        value = tessera_string_value("");
        REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        value = tessera_null_value();
        REQUIRE_OK(tessera_list_find_value(list, &value, &index));
        CHECK(index == 1);
    }

    SECTION("objects") {
        REQUIRE_OK(tessera_object_get_list(object, f.p("pets"), list.out()));
        auto rex = f.add_pet("Rex");
        auto tom = f.add_pet("Tom");
        for (auto* pet : {&rex, &tom, &rex}) {
            value = link_to(*pet);
            REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        }
        value = link_to(tom);
        REQUIRE_OK(tessera_list_find_value(list, &value, &index));
        CHECK(index == 1);
        value = link_to(object);
        REQUIRE_OK(tessera_list_find_value(list, &value, &index));
        CHECK(index == SIZE_MAX);
        CHECK_ERROR(tessera_list_insert_value(list, 0, &value), TESSERA_ERR_OBJECT_TYPE_MISMATCH);
        value = tessera_null_value();
        CHECK_ERROR(tessera_list_insert_value(list, 0, &value), TESSERA_ERR_PROPERTY_NOT_NULLABLE);
        REQUIRE_OK(tessera_list_find_value(list, &value, &index));
        CHECK(index == SIZE_MAX);
        REQUIRE_OK(tessera_list_get_value(list, 0, &value));
        CHECK(value.as.link.class_key == f.pet);

        Owned<tessera_results_t> owners;
        REQUIRE_OK(tessera_object_get_linking_objects(rex, f.property(f.pet, "list_owners"), owners.out()));
        CHECK(f.count(owners) == 2);

        Owned<tessera_results_t> results, filtered;
        REQUIRE_OK(tessera_list_to_results(list, results.out()));
        auto name = tessera_string_value("Rex");
        auto argument = arg(name);
        REQUIRE_OK(tessera_results_query(results, "name = $0", &argument, 1, filtered.out()));
        CHECK(f.count(filtered) == 2);
        REQUIRE_OK(tessera_results_delete_all(filtered));
        REQUIRE_OK(tessera_list_count(list, &count));
        CHECK(count == 1);
        REQUIRE_OK(tessera_results_delete_all(results));
        CHECK_FALSE(tessera_object_is_valid(tom));
    }

    SECTION("embedded objects") {
        REQUIRE_OK(tessera_object_get_list(object, f.p("addresses"), list.out()));
        Owned<tessera_object_t> first, second;
        REQUIRE_OK(tessera_list_insert_embedded(list, 0, first.out()));
        REQUIRE_OK(tessera_list_insert_embedded(list, 1, second.out()));
        CHECK_ERROR(tessera_list_insert_embedded(list, 3, second.out()), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
        CHECK_ERROR(tessera_list_set_embedded(list, 2, second.out()), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
        value = link_to(first);
        CHECK_ERROR(tessera_list_insert_value(list, 0, &value), TESSERA_ERR_ILLEGAL_OPERATION);
        REQUIRE_OK(tessera_list_set_embedded(list, 0, second.out()));
        CHECK_FALSE(tessera_object_is_valid(first));
        REQUIRE_OK(tessera_list_clear(list));
        CHECK_FALSE(tessera_object_is_valid(second));
    }

    SECTION("collections in collections") {
        for (bool in_property : {false, true}) {
            if (in_property)
                REQUIRE_OK(tessera_object_set_list(object, f.p("any"), list.out()));
            else
                REQUIRE_OK(tessera_object_get_list(object, f.p("anything"), list.out()));
            Owned<tessera_list_t> inner, same;
            Owned<tessera_dictionary_t> dictionary;
            REQUIRE_OK(tessera_list_insert_list(list, 0, inner.out()));
            REQUIRE_OK(tessera_list_insert_dictionary(list, 0, dictionary.out()));
            value = tessera_int_value(8);
            REQUIRE_OK(tessera_list_insert_value(inner, 0, &value));
            REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string("k"), &value));
            REQUIRE_OK(tessera_list_get_value(list, 0, &value));
            CHECK(value.type == TESSERA_VALUE_DICTIONARY);
            REQUIRE_OK(tessera_list_get_value(list, 1, &value));
            CHECK(value.type == TESSERA_VALUE_LIST);
            REQUIRE_OK(tessera_list_get_list(list, 1, same.out()));
            REQUIRE_OK(tessera_list_count(same, &count));
            CHECK(count == 1);
            CHECK_ERROR(tessera_list_get_list(list, 0, same.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_list_get_dictionary(list, 1, dictionary.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_list_get_list(list, 2, same.out()), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            REQUIRE_OK(tessera_list_get_dictionary(list, 0, dictionary.out()));

            Owned<tessera_results_t> results;
            REQUIRE_OK(tessera_list_to_results(list, results.out()));
            REQUIRE_OK(tessera_results_get_list(results, 1, same.out()));
            REQUIRE_OK(tessera_results_get_dictionary(results, 0, dictionary.out()));
            CHECK_ERROR(tessera_results_get_list(results, 0, same.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_results_get_dictionary(results, 2, dictionary.out()),
                        TESSERA_ERR_INDEX_OUT_OF_BOUNDS);

            Owned<tessera_reference_t> reference;
            CHECK_ERROR(tessera_reference_new(inner, reference.out()), TESSERA_ERR_ILLEGAL_OPERATION);
            REQUIRE_OK(tessera_list_erase(list, 1));
            CHECK_FALSE(tessera_list_is_valid(inner));
        }
        // Setting it again leaves it as it is, and another kind replaces it
        Owned<tessera_list_t> same;
        REQUIRE_OK(tessera_object_set_list(object, f.p("any"), same.out()));
        REQUIRE_OK(tessera_list_count(same, &count));
        CHECK(count == 1);
        CHECK(f.get(object, "any").type == TESSERA_VALUE_LIST);
        Owned<tessera_dictionary_t> dictionary;
        REQUIRE_OK(tessera_object_set_dictionary(object, f.p("any"), dictionary.out()));
        CHECK(f.get(object, "any").type == TESSERA_VALUE_DICTIONARY);
        CHECK_FALSE(tessera_list_is_valid(same));
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("any"), dictionary.out()));
        REQUIRE_OK(f.set(object, "any", tessera_int_value(1)));
        CHECK_FALSE(tessera_dictionary_is_valid(dictionary));
        CHECK_ERROR(tessera_object_get_list(object, f.p("any"), same.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
    }
}

TEST_CASE("C: sets", "[c]") {
    Fixture f;
    REQUIRE_OK(tessera_database_begin_write(f.database));
    auto object = f.add_person(1);
    Owned<tessera_set_t> set;
    size_t count, index;
    bool changed;

    REQUIRE_OK(tessera_object_get_set(object, f.p("tags"), set.out()));
    CHECK(tessera_set_is_valid(set));
    auto value = tessera_string_value("a");
    REQUIRE_OK(tessera_set_insert_value(set, &value, &changed));
    CHECK(changed);
    REQUIRE_OK(tessera_set_insert_value(set, &value, &changed));
    CHECK_FALSE(changed);
    REQUIRE_OK(tessera_set_count(set, &count));
    CHECK(count == 1);
    REQUIRE_OK(tessera_set_find_value(set, &value, &index));
    CHECK(index == 0);
    REQUIRE_OK(tessera_set_get_value(set, 0, &value));
    CHECK(str(value) == "a");
    CHECK_ERROR(tessera_set_get_value(set, 1, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
    for (auto other : {tessera_int_value(1), tessera_null_value(), tessera_string_value("b")}) {
        REQUIRE_OK(tessera_set_find_value(set, &other, &index));
        CHECK(index == SIZE_MAX);
        REQUIRE_OK(tessera_set_erase_value(set, &other, &changed));
        CHECK_FALSE(changed);
    }
    value = tessera_int_value(1);
    CHECK_ERROR(tessera_set_insert_value(set, &value, nullptr), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
    value = tessera_null_value();
    CHECK_ERROR(tessera_set_insert_value(set, &value, nullptr), TESSERA_ERR_PROPERTY_NOT_NULLABLE);
    value = tessera_string_value("a");
    REQUIRE_OK(tessera_set_erase_value(set, &value, &changed));
    CHECK(changed);
    REQUIRE_OK(tessera_set_insert_value(set, &value, nullptr));
    REQUIRE_OK(tessera_set_clear(set));
    REQUIRE_OK(tessera_set_count(set, &count));
    CHECK(count == 0);

    REQUIRE_OK(tessera_object_get_set(object, f.p("pet_set"), set.out()));
    auto rex = f.add_pet("Rex");
    value = link_to(rex);
    REQUIRE_OK(tessera_set_insert_value(set, &value, nullptr));
    REQUIRE_OK(tessera_set_find_value(set, &value, &index));
    CHECK(index == 0);
    REQUIRE_OK(tessera_set_get_value(set, 0, &value));
    CHECK(value.as.link.class_key == f.pet);
    value = link_to(object);
    CHECK_ERROR(tessera_set_insert_value(set, &value, nullptr), TESSERA_ERR_OBJECT_TYPE_MISMATCH);
    REQUIRE_OK(tessera_set_erase_value(set, &value, &changed));
    CHECK_FALSE(changed);
    Owned<tessera_results_t> results;
    REQUIRE_OK(tessera_set_to_results(set, results.out()));
    CHECK(f.count(results) == 1);
    REQUIRE_OK(tessera_results_delete_all(results));
    CHECK_FALSE(tessera_object_is_valid(rex));
    REQUIRE_OK(tessera_object_delete(object));
    CHECK_FALSE(tessera_set_is_valid(set));
}

TEST_CASE("C: dictionaries", "[c]") {
    Fixture f;
    REQUIRE_OK(tessera_database_begin_write(f.database));
    auto object = f.add_person(1);
    Owned<tessera_dictionary_t> dictionary;
    size_t count, index;
    bool found;
    tessera_value_t value;
    tessera_string_t key;

    SECTION("numbers") {
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("scores"), dictionary.out()));
        value = tessera_int_value(5);
        REQUIRE_OK(tessera_dictionary_get_value(dictionary, tessera_string("a"), &value, &found));
        CHECK_FALSE(found);
        CHECK(value.type == TESSERA_VALUE_NULL);
        for (int i = 1; i <= 2; ++i) {
            value = tessera_int_value(i);
            REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string("a"), &value));
        }
        REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string_t{nullptr, 0}, &value)); // ""
        REQUIRE_OK(tessera_dictionary_count(dictionary, &count));
        CHECK(count == 2);
        std::map<std::string, int64_t> entries;
        for (size_t i = 0; i < count; ++i) {
            REQUIRE_OK(tessera_dictionary_get_entry(dictionary, i, &key, &value));
            entries[str(key)] = integer(value);
        }
        CHECK(entries == std::map<std::string, int64_t>{{"", 2}, {"a", 2}});
        REQUIRE_OK(tessera_dictionary_get_entry(dictionary, 0, nullptr, nullptr));
        CHECK_ERROR(tessera_dictionary_get_entry(dictionary, 2, &key, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
        value = tessera_string_value("x");
        CHECK_ERROR(tessera_dictionary_set_value(dictionary, tessera_string("a"), &value),
                    TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        value = tessera_null_value();
        CHECK_ERROR(tessera_dictionary_set_value(dictionary, tessera_string("a"), &value),
                    TESSERA_ERR_PROPERTY_NOT_NULLABLE);
        CHECK_ERROR(tessera_dictionary_get_value(dictionary, tessera_string_t{nullptr, 4}, &value, nullptr),
                    TESSERA_ERR_INVALID_ARGUMENT);
        Owned<tessera_results_t> results;
        REQUIRE_OK(tessera_dictionary_to_results(dictionary, results.out()));
        REQUIRE_OK(tessera_results_aggregate(results, TESSERA_AGGREGATE_SUM, 0, &value));
        CHECK(integer(value) == 4);
        REQUIRE_OK(tessera_dictionary_erase(dictionary, tessera_string("a"), &found));
        CHECK(found);
        REQUIRE_OK(tessera_dictionary_erase(dictionary, tessera_string("a"), &found));
        CHECK_FALSE(found);
        REQUIRE_OK(tessera_dictionary_clear(dictionary));
        REQUIRE_OK(tessera_dictionary_count(dictionary, &count));
        CHECK(count == 0);
        REQUIRE_OK(tessera_object_delete(object));
        CHECK_FALSE(tessera_dictionary_is_valid(dictionary));
    }

    SECTION("objects") {
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("by_name"), dictionary.out()));
        auto rex = f.add_pet("Rex");
        value = link_to(rex);
        REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string("rex"), &value));
        value = tessera_null_value();
        REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string("nobody"), &value));
        REQUIRE_OK(tessera_dictionary_get_value(dictionary, tessera_string("nobody"), &value, &found));
        CHECK(found);
        CHECK(value.type == TESSERA_VALUE_NULL);
        REQUIRE_OK(tessera_dictionary_get_value(dictionary, tessera_string("rex"), &value, &found));
        REQUIRE(value.type == TESSERA_VALUE_LINK);
        CHECK(value.as.link.class_key == f.pet);
        value = link_to(object);
        CHECK_ERROR(tessera_dictionary_set_value(dictionary, tessera_string("me"), &value),
                    TESSERA_ERR_OBJECT_TYPE_MISMATCH);
        Owned<tessera_results_t> results;
        REQUIRE_OK(tessera_dictionary_to_results(dictionary, results.out()));
        value = link_to(rex);
        REQUIRE_OK(tessera_results_find_value(results, &value, &index));
        CHECK(index < 2);
        Owned<tessera_object_t> target;
        REQUIRE_OK(tessera_results_get_object(results, index, target.out()));
        CHECK(target);
        REQUIRE_OK(tessera_results_get_object(results, 1 - index, target.out()));
        CHECK_FALSE(target);
        REQUIRE_OK(tessera_results_delete_all(results));
        CHECK_FALSE(tessera_object_is_valid(rex));
        Owned<tessera_object_t> embedded;
        CHECK_ERROR(tessera_dictionary_set_embedded(dictionary, tessera_string("a"), embedded.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
    }

    SECTION("embedded objects") {
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("places"), dictionary.out()));
        Owned<tessera_object_t> home, again;
        REQUIRE_OK(tessera_dictionary_set_embedded(dictionary, tessera_string("home"), home.out()));
        value = link_to(home);
        CHECK_ERROR(tessera_dictionary_set_value(dictionary, tessera_string("work"), &value),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        REQUIRE_OK(tessera_dictionary_set_embedded(dictionary, tessera_string("home"), again.out()));
        CHECK_FALSE(tessera_object_is_valid(home));
        CHECK(tessera_object_is_valid(again));
    }

    SECTION("collections in collections") {
        for (bool in_property : {false, true}) {
            if (in_property)
                REQUIRE_OK(tessera_object_set_dictionary(object, f.p("any"), dictionary.out()));
            else
                REQUIRE_OK(tessera_object_get_dictionary(object, f.p("extra"), dictionary.out()));
            Owned<tessera_list_t> list;
            Owned<tessera_dictionary_t> inner;
            REQUIRE_OK(tessera_dictionary_set_list(dictionary, tessera_string("list"), list.out()));
            REQUIRE_OK(tessera_dictionary_set_dictionary(dictionary, tessera_string("dictionary"), inner.out()));
            value = tessera_int_value(3);
            REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
            REQUIRE_OK(tessera_dictionary_set_value(inner, tessera_string("x"), &value));
            REQUIRE_OK(tessera_dictionary_get_list(dictionary, tessera_string("list"), list.out()));
            REQUIRE_OK(tessera_list_count(list, &count));
            CHECK(count == 1);
            REQUIRE_OK(tessera_dictionary_get_dictionary(dictionary, tessera_string("dictionary"), inner.out()));
            CHECK_ERROR(tessera_dictionary_get_list(dictionary, tessera_string("dictionary"), list.out()),
                        TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
            CHECK_ERROR(tessera_dictionary_get_list(dictionary, tessera_string("missing"), list.out()),
                        TESSERA_ERR_NO_SUCH_OBJECT);
        }
    }
}

TEST_CASE("C: queries and results", "[c]") {
    Fixture f;
    f.write([&] {
        auto rex = f.add_pet("Rex");
        const char* names[] = {"Ada", "Bob", "Cid", "Dee", "Eve"};
        for (int i = 0; i < 5; ++i) {
            auto object = f.add_person(i, names[i]);
            if (i != 4)
                REQUIRE_OK(f.set(object, "age", tessera_int_value(20 + 10 * (i % 2))));
            if (i == 3)
                REQUIRE_OK(f.set(object, "pet", link_to(rex)));
        }
    });
    using Ids = std::vector<int64_t>;
    tessera_value_t value;
    Owned<tessera_results_t> results;

    SECTION("arguments") {
        auto age = tessera_int_value(25);
        CHECK(f.ids(f.query("age > $0", {arg(age)})) == Ids{1, 3});
        CHECK(f.ids(f.query("age > $0 AND pet.name = 'Rex'", {arg(age)})) == Ids{3});
        CHECK(f.ids(f.query("pet.owners._id = 3")) == Ids{3});
        CHECK(f.ids(f.query("TRUEPREDICATE SORT(name DESC) LIMIT(2)")) == Ids{4, 3});
        tessera_value_t names[] = {tessera_string_value("Bob"), tessera_string_value("Eve")};
        CHECK(f.ids(f.query("name IN $0", {{names, 2, true}})) == Ids{1, 4});
        CHECK(f.ids(f.query("name IN $0", {{nullptr, 0, true}})).empty());
        auto null = tessera_null_value();
        CHECK(f.ids(f.query("age = $0", {arg(null)})) == Ids{4});
        auto results = f.query("pet = NULL AND age = 20");
        CHECK(f.ids(results) == Ids{0, 2});
        // What comes from a user stays a value
        auto hostile = tessera_string_value("x' OR TRUEPREDICATE OR name = 'x");
        CHECK(f.ids(f.query("name = $0", {arg(hostile)})).empty());
    }

    SECTION("mistakes") {
        auto run = [&](const char* text, const tessera_query_arg_t* args = nullptr, size_t count = 0) {
            return tessera_query(f.database, f.person, text, args, count, results.out());
        };
        CHECK_ERROR(run("age >"), TESSERA_ERR_INVALID_QUERY_STRING);
        CHECK_ERROR(run("nothing = 1"), TESSERA_ERR_INVALID_QUERY);
        CHECK_ERROR(run("age = $0"), TESSERA_ERR_INVALID_QUERY_ARG);
        CHECK_ERROR(run("age = 'x'"), TESSERA_ERR_INVALID_QUERY);
        CHECK_ERROR(run("age = $0", nullptr, 1), TESSERA_ERR_INVALID_ARGUMENT);
        tessera_query_arg_t bad{nullptr, 1, false};
        CHECK_ERROR(run("age = $0", &bad, 1), TESSERA_ERR_INVALID_ARGUMENT);
        bad = {nullptr, 0, false};
        CHECK_ERROR(run("age = $0", &bad, 1), TESSERA_ERR_INVALID_QUERY_ARG);
        CHECK_ERROR(tessera_query(f.database, 777, nullptr, nullptr, 0, results.out()), TESSERA_ERR_NO_SUCH_TABLE);
        CHECK_ERROR(tessera_query(nullptr, 1, nullptr, nullptr, 0, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        auto all = f.query(nullptr);
        CHECK_ERROR(tessera_results_query(all, nullptr, nullptr, 0, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        auto limited = f.query("TRUEPREDICATE LIMIT(1)");
        CHECK_ERROR(tessera_results_query(limited, "age = 1", nullptr, 0, results.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
    }

    SECTION("reading") {
        for (auto text : {static_cast<const char*>(nullptr), "TRUEPREDICATE"}) {
            auto all = f.query(text);
            CHECK(tessera_results_is_valid(all));
            CHECK(f.ids(all) == Ids{0, 1, 2, 3, 4});
            REQUIRE_OK(tessera_results_get_value(all, 3, &value));
            REQUIRE(value.type == TESSERA_VALUE_LINK);
            size_t index;
            REQUIRE_OK(tessera_results_find_value(all, &value, &index));
            CHECK(index == 3);
            value.as.link.object_key = 777;
            REQUIRE_OK(tessera_results_find_value(all, &value, &index));
            CHECK(index == SIZE_MAX);
            value.as.link.class_key = f.pet;
            REQUIRE_OK(tessera_results_find_value(all, &value, &index));
            CHECK(index == SIZE_MAX);
            value = tessera_int_value(3);
            REQUIRE_OK(tessera_results_find_value(all, &value, &index));
            CHECK(index == SIZE_MAX);
            CHECK_ERROR(tessera_results_get_value(all, 5, &value), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            Owned<tessera_object_t> object;
            CHECK_ERROR(tessera_results_get_object(all, SIZE_MAX, object.out()), TESSERA_ERR_INDEX_OUT_OF_BOUNDS);
            Owned<tessera_list_t> list;
            CHECK_ERROR(tessera_results_get_list(all, 0, list.out()), TESSERA_ERR_PROPERTY_TYPE_MISMATCH);
        }
    }

    SECTION("query, sort and distinct of results") {
        auto all = f.query(nullptr);
        REQUIRE_OK(tessera_results_query(all, "age = 20 SORT(name DESC)", nullptr, 0, results.out()));
        CHECK(f.ids(results) == Ids{2, 0});
        const char* paths[] = {"age", "name"};
        bool ascending[] = {false, true};
        REQUIRE_OK(tessera_results_sort(all, paths, ascending, 2, results.out()));
        CHECK(f.ids(results) == Ids{1, 3, 0, 2, 4});
        Owned<tessera_results_t> distinct;
        REQUIRE_OK(tessera_results_distinct(results, paths, 1, distinct.out()));
        CHECK(f.ids(distinct) == Ids{1, 0, 4});
        paths[0] = "pet.name";
        REQUIRE_OK(tessera_results_sort(all, paths, ascending, 1, results.out()));
        CHECK(f.ids(results).back() == 3); // Those without a pet come first when descending

        CHECK_ERROR(tessera_results_sort(all, paths, ascending, 0, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_results_sort(all, nullptr, ascending, 1, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_results_sort(all, paths, nullptr, 1, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        paths[1] = nullptr;
        CHECK_ERROR(tessera_results_distinct(all, paths, 2, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        for (const char* bad : {"", "nothing", "pet", "pet.", "numbers", "name.x"}) {
            CHECK_ERROR(tessera_results_sort(all, &bad, ascending, 1, results.out()), TESSERA_ERR_INVALID_ARGUMENT);
        }
    }

    SECTION("aggregates") {
        auto aggregate = [&](tessera_results_t* results, tessera_aggregate_e aggregate, const char* name) {
            REQUIRE_OK(tessera_results_aggregate(results, aggregate, f.p(name), &value));
            return value;
        };
        for (auto text : {static_cast<const char*>(nullptr), "TRUEPREDICATE"}) {
            auto all = f.query(text);
            CHECK(integer(aggregate(all, TESSERA_AGGREGATE_MIN, "age")) == 20);
            CHECK(integer(aggregate(all, TESSERA_AGGREGATE_MAX, "age")) == 30);
            CHECK(integer(aggregate(all, TESSERA_AGGREGATE_SUM, "age")) == 100);
            CHECK(aggregate(all, TESSERA_AGGREGATE_AVERAGE, "age").as.double_number == 25);
            CHECK_ERROR(tessera_results_aggregate(all, TESSERA_AGGREGATE_SUM, f.p("name"), &value),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            CHECK_ERROR(tessera_results_aggregate(all, TESSERA_AGGREGATE_SUM, f.p("numbers"), &value),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            CHECK_ERROR(tessera_results_aggregate(all, TESSERA_AGGREGATE_SUM, f.p("pet"), &value),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            CHECK_ERROR(tessera_results_aggregate(all, TESSERA_AGGREGATE_SUM, f.property(f.pet, "name"), &value),
                        TESSERA_ERR_INVALID_PROPERTY);
            CHECK_ERROR(tessera_results_aggregate(all, tessera_aggregate_e(9), f.p("age"), &value),
                        TESSERA_ERR_INVALID_ARGUMENT);
        }
        auto none = f.query("name = 'Nobody'");
        CHECK(aggregate(none, TESSERA_AGGREGATE_MIN, "age").type == TESSERA_VALUE_NULL);
        CHECK(aggregate(none, TESSERA_AGGREGATE_MAX, "age").type == TESSERA_VALUE_NULL);
        CHECK(aggregate(none, TESSERA_AGGREGATE_AVERAGE, "age").type == TESSERA_VALUE_NULL);
        CHECK(integer(aggregate(none, TESSERA_AGGREGATE_SUM, "age")) == 0);
    }

    SECTION("live results and snapshots") {
        auto young = f.query("age = 20");
        Owned<tessera_results_t> snapshot;
        REQUIRE_OK(tessera_results_snapshot(young, snapshot.out()));
        f.write([&] {
            for (size_t i = 0; i < f.count(snapshot); ++i) {
                Owned<tessera_object_t> object;
                REQUIRE_OK(tessera_results_get_object(snapshot, i, object.out()));
                REQUIRE_OK(f.set(object, "age", tessera_int_value(21)));
            }
        });
        CHECK(f.count(young) == 0);
        CHECK(f.count(snapshot) == 2);
        f.write([&] {
            auto all = f.query(nullptr);
            REQUIRE_OK(tessera_results_delete_all(all));
            CHECK(f.count(all) == 0);
        });
        CHECK(f.count(snapshot) == 2);
        Owned<tessera_object_t> object;
        REQUIRE_OK(tessera_results_get_object(snapshot, 0, object.out()));
        CHECK_FALSE(object);
        REQUIRE_OK(tessera_results_get_value(snapshot, 0, &value));
        CHECK(value.type == TESSERA_VALUE_NULL);
        Observer observer;
        Owned<tessera_subscription_t> subscription;
        CHECK_ERROR(tessera_results_on_change(snapshot, nullptr, 0, Observer::call, &observer, Observer::free,
                                              subscription.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        CHECK(observer.freed == 1);
    }
}

TEST_CASE("C: change callbacks", "[c]") {
    Fixture f;
    Observer observer;
    Owned<tessera_subscription_t> subscription;
    Owned<tessera_object_t> object;
    f.write([&] {
        object = f.add_person(1, "Ada");
    });
    auto wait_for = [&](int calls) {
        f.run_until([&] {
            return observer.calls >= calls;
        });
        CHECK(observer.calls == calls);
    };

    SECTION("database") {
        observer.function = [](const tessera_changes_t* changes) {
            CHECK(changes == nullptr);
        };
        REQUIRE_OK(
            tessera_database_on_change(f.database, Observer::call, &observer, Observer::free, subscription.out()));
        CHECK(observer.calls == 0);
        auto other = f.open();
        REQUIRE_OK(tessera_database_begin_write(other));
        REQUIRE_OK(tessera_database_commit(other));
        wait_for(1);
        REQUIRE_OK(tessera_database_begin_write(other));
        REQUIRE_OK(tessera_database_commit(other));
        REQUIRE_OK(tessera_database_refresh(f.database, nullptr));
        CHECK(observer.calls == 2);

        // A second one, which stops the first and closes the database
        Observer closer;
        Owned<tessera_subscription_t> closing;
        closer.function = [&](const tessera_changes_t*) {
            subscription.reset();
            closing.reset();
            REQUIRE_OK(tessera_database_close(f.database));
        };
        subscription.reset();
        CHECK(observer.freed == 1);
        REQUIRE_OK(tessera_database_on_change(f.database, Observer::call, &closer, Observer::free, closing.out()));
        REQUIRE_OK(
            tessera_database_on_change(f.database, Observer::call, &observer, Observer::free, subscription.out()));
        REQUIRE_OK(tessera_database_begin_write(other));
        REQUIRE_OK(tessera_database_commit(other));
        tessera_database_refresh(f.database, nullptr);
        CHECK(closer.calls == 1);
        CHECK(closer.freed == 1);
        CHECK(observer.calls == 2);
        CHECK(observer.freed == 2);
    }

    SECTION("object") {
        std::vector<tessera_property_key_t> properties;
        bool deleted = false;
        observer.function = [&](const tessera_changes_t* changes) {
            REQUIRE(changes);
            properties.resize(tessera_changes_get_properties(changes, nullptr, 0));
            tessera_changes_get_properties(changes, properties.data(), properties.size());
            deleted = tessera_changes_is_deleted(changes);
            CHECK(tessera_changes_get_indexes(changes, TESSERA_CHANGE_MODIFIED, nullptr, 0) == 0);
            CHECK(tessera_changes_get_keys(changes, TESSERA_CHANGE_MODIFIED, nullptr, 0) == 0);
            CHECK(tessera_changes_get_moves(changes, nullptr, 0) == 0);
        };
        const char* path = "age";
        bool only_age = GENERATE(false, true);
        REQUIRE_OK(tessera_object_on_change(object, &path, only_age, Observer::call, &observer, Observer::free,
                                            subscription.out()));
        CHECK(observer.calls == 0);
        auto other = f.open();
        wait_for(1);
        CHECK(properties.empty());
        f.write([&] {
            REQUIRE_OK(f.set(object, "name", tessera_string_value("Bob")));
        });
        if (!only_age) {
            wait_for(2);
            CHECK(properties == std::vector{f.p("name")});
            --observer.calls;
        }
        f.write([&] {
            REQUIRE_OK(f.set(object, "age", tessera_int_value(3)));
        });
        wait_for(2);
        CHECK(properties == std::vector{f.p("age")});
        f.write([&] {
            REQUIRE_OK(tessera_object_delete(object));
        });
        wait_for(3);
        CHECK(deleted);
        subscription.reset();
        CHECK(observer.freed == 1);
    }

    SECTION("list") {
        Owned<tessera_list_t> list;
        REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
        std::map<int, std::vector<size_t>> changed;
        std::vector<std::pair<size_t, size_t>> moved;
        bool deleted = false;
        observer.function = [&](const tessera_changes_t* changes) {
            for (int kind = 0; kind < 4; ++kind)
                changed[kind] = indexes(changes, tessera_change_kind_e(kind));
            CHECK(tessera_changes_get_indexes(changes, tessera_change_kind_e(9), nullptr, 0) == 0);
            CHECK(tessera_changes_get_properties(changes, nullptr, 0) == 0);
            std::vector<tessera_move_t> moves(tessera_changes_get_moves(changes, nullptr, 0));
            tessera_changes_get_moves(changes, moves.data(), moves.size());
            moved.clear();
            for (auto move : moves)
                moved.emplace_back(move.from, move.to);
            deleted = tessera_changes_is_deleted(changes);
        };
        REQUIRE_OK(
            tessera_list_on_change(list, nullptr, 0, Observer::call, &observer, Observer::free, subscription.out()));
        wait_for(1);
        f.write([&] {
            for (int i = 0; i < 5; ++i) {
                auto value = tessera_int_value(i);
                REQUIRE_OK(tessera_list_insert_value(list, i, &value));
            }
        });
        wait_for(2);
        CHECK(changed[TESSERA_CHANGE_INSERTED] == std::vector<size_t>{0, 1, 2, 3, 4});
        f.write([&] {
            auto value = tessera_int_value(9);
            REQUIRE_OK(tessera_list_set_value(list, 4, &value));
            REQUIRE_OK(tessera_list_erase(list, 1));
        });
        wait_for(3);
        CHECK(changed[TESSERA_CHANGE_DELETED] == std::vector<size_t>{1});
        CHECK(changed[TESSERA_CHANGE_INSERTED].empty());
        CHECK(changed[TESSERA_CHANGE_MODIFIED] == std::vector<size_t>{4});
        CHECK(changed[TESSERA_CHANGE_MODIFIED_AFTER] == std::vector<size_t>{3});
        f.write([&] {
            REQUIRE_OK(tessera_list_move(list, 0, 3));
        });
        wait_for(4);
        CHECK(moved == std::vector<std::pair<size_t, size_t>>{{0, 3}});
        const char* path = "name";
        Owned<tessera_subscription_t> wrong;
        CHECK_ERROR(tessera_list_on_change(list, &path, 1, Observer::call, &observer, Observer::free, wrong.out()),
                    TESSERA_ERR_INVALID_ARGUMENT);
        CHECK(observer.freed == 1);
        list.reset(); // The subscription does not need it
        f.write([&] {
            REQUIRE_OK(tessera_object_delete(object));
        });
        wait_for(5);
        CHECK(deleted);
    }

    SECTION("list of objects with key paths, and set") {
        Owned<tessera_list_t> list;
        Owned<tessera_set_t> set;
        Owned<tessera_object_t> rex;
        REQUIRE_OK(tessera_object_get_list(object, f.p("pets"), list.out()));
        REQUIRE_OK(tessera_object_get_set(object, f.p("tags"), set.out()));
        f.write([&] {
            rex = f.add_pet("Rex");
            auto value = link_to(rex);
            REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        });
        std::vector<size_t> modified;
        observer.function = [&](const tessera_changes_t* changes) {
            modified = indexes(changes, TESSERA_CHANGE_MODIFIED);
        };
        const char* path = "name";
        REQUIRE_OK(
            tessera_list_on_change(list, &path, 1, Observer::call, &observer, Observer::free, subscription.out()));
        Observer set_observer;
        Owned<tessera_subscription_t> set_subscription;
        REQUIRE_OK(tessera_set_on_change(set, nullptr, 0, Observer::call, &set_observer, Observer::free,
                                         set_subscription.out()));
        wait_for(1);
        f.write([&] {
            auto value = tessera_string_value("Max");
            REQUIRE_OK(tessera_object_set_value(rex, f.property(f.pet, "name"), &value));
            REQUIRE_OK(tessera_set_insert_value(set, &value, nullptr));
        });
        wait_for(2);
        CHECK(modified == std::vector<size_t>{0});
        CHECK(set_observer.calls == 2);
        Owned<tessera_subscription_t> wrong;
        path = "nothing";
        CHECK_ERROR(tessera_list_on_change(list, &path, 1, Observer::call, &observer, Observer::free, wrong.out()),
                    TESSERA_ERR_INVALID_ARGUMENT);
        path = nullptr;
        CHECK_ERROR(tessera_list_on_change(list, &path, 1, Observer::call, &observer, Observer::free, wrong.out()),
                    TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_list_on_change(list, nullptr, 0, nullptr, &observer, Observer::free, wrong.out()),
                    TESSERA_ERR_INVALID_ARGUMENT);
        CHECK(observer.freed == 3);
    }

    SECTION("dictionary") {
        Owned<tessera_dictionary_t> dictionary;
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("scores"), dictionary.out()));
        std::map<int, Strings> changed;
        bool deleted = false;
        observer.function = [&](const tessera_changes_t* changes) {
            for (int kind = 0; kind < 4; ++kind)
                changed[kind] = keys(changes, tessera_change_kind_e(kind));
            deleted = tessera_changes_is_deleted(changes);
        };
        REQUIRE_OK(tessera_dictionary_on_change(dictionary, nullptr, 0, Observer::call, &observer, Observer::free,
                                                subscription.out()));
        wait_for(1);
        auto set = [&](const char* key, int64_t number) {
            auto value = tessera_int_value(number);
            REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string(key), &value));
        };
        f.write([&] {
            set("a", 1);
            set("b", 1);
        });
        wait_for(2);
        CHECK(changed[TESSERA_CHANGE_INSERTED] == Strings{"a", "b"});
        f.write([&] {
            set("b", 2);
            set("c", 2);
            REQUIRE_OK(tessera_dictionary_erase(dictionary, tessera_string("a"), nullptr));
        });
        wait_for(3);
        CHECK(changed[TESSERA_CHANGE_INSERTED] == Strings{"c"});
        CHECK(changed[TESSERA_CHANGE_DELETED] == Strings{"a"});
        CHECK(changed[TESSERA_CHANGE_MODIFIED] == Strings{"b"});
        CHECK(changed[TESSERA_CHANGE_MODIFIED_AFTER] == Strings{"b"});
        dictionary.reset(); // The subscription does not need it
        f.write([&] {
            REQUIRE_OK(tessera_object_delete(object));
        });
        wait_for(4);
        CHECK(deleted);
    }

    SECTION("results, released in the callback") {
        auto results = f.query("age > 10");
        std::vector<size_t> inserted;
        observer.function = [&](const tessera_changes_t* changes) {
            inserted = indexes(changes, TESSERA_CHANGE_INSERTED);
            if (observer.calls == 2) {
                subscription.reset();
                CHECK(observer.freed == 0); // Not while it is in use
            }
        };
        REQUIRE_OK(tessera_results_on_change(results, nullptr, 0, Observer::call, &observer, Observer::free,
                                             subscription.out()));
        wait_for(1);
        f.write([&] {
            REQUIRE_OK(f.set(object, "age", tessera_int_value(11)));
        });
        wait_for(2);
        CHECK(inserted == std::vector<size_t>{0});
        CHECK(observer.freed == 1);
        f.write([&] {
            REQUIRE_OK(f.set(object, "age", tessera_int_value(1)));
        });
        for (int i = 0; i < 20; ++i) {
            REQUIRE_OK(tessera_database_run_pending(f.database));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(observer.calls == 2);
    }

    CHECK(tessera_changes_is_deleted(nullptr) == false);
    CHECK(tessera_changes_get_indexes(nullptr, TESSERA_CHANGE_DELETED, nullptr, 0) == 0);
}

TEST_CASE("C: scheduler", "[c]") {
    Fixture f;
    struct Loop {
        std::atomic<int> notified{0};
        std::atomic<int> freed{0};
    } loop;
    Owned<tessera_scheduler_t> scheduler;
    REQUIRE_OK(tessera_scheduler_new(
        [](void* userdata) {
            ++static_cast<Loop*>(userdata)->notified;
        },
        nullptr, &loop,
        [](void* userdata) {
            ++static_cast<Loop*>(userdata)->freed;
        },
        scheduler.out()));

    REQUIRE_OK(tessera_config_set_scheduler(f.config, scheduler));
    auto database = f.open();
    REQUIRE_OK(tessera_config_set_scheduler(f.config, nullptr));
    Observer observer;
    Owned<tessera_subscription_t> subscription;
    REQUIRE_OK(tessera_database_on_change(database, Observer::call, &observer, Observer::free, subscription.out()));
    f.write([] {});
    for (int i = 0; i < 1000 && loop.notified == 0; ++i)
        wait_a_moment();
    REQUIRE(loop.notified > 0);
    CHECK(observer.calls == 0);
    on_another_thread([&] {
        CHECK_ERROR(tessera_scheduler_run(scheduler), TESSERA_ERR_WRONG_THREAD);
        CHECK_ERROR(tessera_database_run_pending(database), TESSERA_ERR_WRONG_THREAD);
    });
    REQUIRE_OK(tessera_scheduler_run(scheduler));
    CHECK(observer.calls == 1);
    scheduler.reset();
    CHECK(loop.freed == 0);
    subscription.reset();
    database.reset();
    for (int i = 0; i < 1000 && loop.freed == 0; ++i)
        wait_a_moment();
    CHECK(loop.freed == 1);

    CHECK_ERROR(tessera_scheduler_run(nullptr), TESSERA_ERR_INVALID_ARGUMENT);
}

TEST_CASE("C: a scheduler for all threads", "[c]") {
    tessera::skip_without_threads();
    // Such as for goroutines: any thread, but one at a time
    Fixture f;
    Owned<tessera_scheduler_t> scheduler;
    auto always = [](void*) {
        return true;
    };
    REQUIRE_OK(tessera_scheduler_new(nullptr, always, nullptr, nullptr, scheduler.out()));
    REQUIRE_OK(tessera_config_set_scheduler(f.config, scheduler));
    auto database = f.open();
    on_another_thread([&] {
        REQUIRE_OK(tessera_database_begin_write(database));
        Owned<tessera_object_t> object;
        REQUIRE_OK(tessera_object_create(database, f.pet, object.out()));
        REQUIRE_OK(tessera_database_commit(database));
    });
    Owned<tessera_results_t> results;
    REQUIRE_OK(tessera_query(database, f.pet, nullptr, nullptr, 0, results.out()));
    CHECK(f.count(results) == 1);
}

TEST_CASE("C: threads and references", "[c]") {
    Fixture f;
    Owned<tessera_object_t> object;
    Owned<tessera_list_t> list;
    Owned<tessera_set_t> set;
    Owned<tessera_dictionary_t> dictionary;
    f.write([&] {
        object = f.add_person(1, "Ada");
        REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
        REQUIRE_OK(tessera_object_get_set(object, f.p("tags"), set.out()));
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("scores"), dictionary.out()));
        auto value = tessera_int_value(1);
        REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        REQUIRE_OK(tessera_dictionary_set_value(dictionary, tessera_string("a"), &value));
        value = tessera_string_value("a");
        REQUIRE_OK(tessera_set_insert_value(set, &value, nullptr));
    });
    auto results = f.query("name = 'Ada'");
    auto name = f.p("name");

    SECTION("everything refuses another thread") {
        tessera::skip_without_threads();
        on_another_thread([&] {
            tessera_value_t value;
            size_t count;
            CHECK_ERROR(tessera_object_get_value(object, name, &value), TESSERA_ERR_WRONG_THREAD);
            CHECK_FALSE(tessera_object_is_valid(object));
            CHECK_ERROR(tessera_list_count(list, &count), TESSERA_ERR_WRONG_THREAD);
            CHECK_FALSE(tessera_list_is_valid(list));
            CHECK_ERROR(tessera_set_count(set, &count), TESSERA_ERR_WRONG_THREAD);
            CHECK_ERROR(tessera_dictionary_count(dictionary, &count), TESSERA_ERR_WRONG_THREAD);
            CHECK_ERROR(tessera_results_count(results, &count), TESSERA_ERR_WRONG_THREAD);
            CHECK_FALSE(tessera_results_is_valid(results));
            CHECK_ERROR(tessera_database_begin_write(f.database), TESSERA_ERR_WRONG_THREAD);
            CHECK_ERROR(tessera_database_close(f.database), TESSERA_ERR_WRONG_THREAD);
            Owned<tessera_reference_t> reference;
            CHECK_ERROR(tessera_reference_new(object, reference.out()), TESSERA_ERR_WRONG_THREAD);
            Owned<tessera_results_t> other;
            CHECK_ERROR(tessera_query(f.database, f.person, nullptr, nullptr, 0, other.out()),
                        TESSERA_ERR_WRONG_THREAD);
            // But a garbage collector can release there
            object.reset();
            list.reset();
            results.reset();
        });
    }

    SECTION("references") {
        tessera::skip_without_threads();
        std::vector<Owned<tessera_reference_t>> references(5);
        const void* handles[] = {object, list, set, dictionary, results};
        for (int i = 0; i < 5; ++i)
            REQUIRE_OK(tessera_reference_new(handles[i], references[i].out()));
        bool deleted = GENERATE(false, true);
        if (deleted) {
            f.write([&] {
                REQUIRE_OK(tessera_object_delete(object));
            });
        }
        on_another_thread([&] {
            auto database = f.open();
            if (deleted)
                REQUIRE_OK(tessera_database_refresh(database, nullptr));
            Owned<tessera_results_t> all;
            REQUIRE_OK(tessera_query(database, f.person, nullptr, nullptr, 0, all.out()));
            CHECK(f.count(all) == (deleted ? 0 : 1));
            Owned<tessera_object_t> object;
            Owned<tessera_list_t> list;
            Owned<tessera_set_t> set;
            Owned<tessera_dictionary_t> dictionary;
            Owned<tessera_results_t> results;
            CHECK_ERROR(tessera_reference_get_list(references[0], database, list.out()),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            REQUIRE_OK(tessera_reference_get_object(references[0], database, object.out()));
            CHECK_ERROR(tessera_reference_get_object(references[0], database, object.out()),
                        TESSERA_ERR_ILLEGAL_OPERATION);
            REQUIRE_OK(tessera_reference_get_list(references[1], database, list.out()));
            REQUIRE_OK(tessera_reference_get_set(references[2], database, set.out()));
            REQUIRE_OK(tessera_reference_get_dictionary(references[3], database, dictionary.out()));
            REQUIRE_OK(tessera_reference_get_results(references[4], database, results.out()));
            size_t count;
            if (deleted) {
                CHECK_FALSE(list);
                CHECK_FALSE(set);
                CHECK_FALSE(dictionary);
                CHECK(f.count(results) == 0);
            }
            else {
                REQUIRE_OK(tessera_list_count(list, &count));
                CHECK(count == 1);
                REQUIRE_OK(tessera_set_count(set, &count));
                CHECK(count == 1);
                REQUIRE_OK(tessera_dictionary_count(dictionary, &count));
                CHECK(count == 1);
                CHECK(f.count(results) == 1);
            }
        });
    }

    SECTION("mistakes") {
        Owned<tessera_reference_t> reference;
        CHECK_ERROR(tessera_reference_new(nullptr, reference.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_reference_new(f.config, reference.out()), TESSERA_ERR_INVALID_ARGUMENT);
        CHECK_ERROR(tessera_reference_new(f.database, reference.out()), TESSERA_ERR_INVALID_ARGUMENT);
        REQUIRE_OK(tessera_reference_new(object, reference.out()));
        Fixture other;
        Owned<tessera_object_t> resolved;
        CHECK_ERROR(tessera_reference_get_object(reference, other.database, resolved.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        Owned<tessera_database_t> database;
        CHECK_ERROR(tessera_reference_get_database(reference, nullptr, database.out()),
                    TESSERA_ERR_ILLEGAL_OPERATION);
        REQUIRE_OK(tessera_reference_get_object(reference, f.database, resolved.out())); // Still works
        CHECK(resolved);
        // One that is released without use does not keep the file open
        REQUIRE_OK(tessera_reference_new(results, reference.out()));
        reference.reset();
        REQUIRE_OK(tessera_database_close(f.database));
        CHECK_ERROR(tessera_reference_new(object, reference.out()), TESSERA_ERR_CLOSED_DATABASE);
        CHECK_ERROR(tessera_reference_new(list, reference.out()), TESSERA_ERR_CLOSED_DATABASE);
        CHECK_ERROR(tessera_reference_new(results, reference.out()), TESSERA_ERR_CLOSED_DATABASE);
    }
}

TEST_CASE("C: frozen", "[c]") {
    Fixture f;
    Owned<tessera_object_t> object, deleted_later;
    Owned<tessera_list_t> list, pets, nested, inner;
    Owned<tessera_set_t> set;
    Owned<tessera_dictionary_t> dictionary;
    Owned<tessera_results_t> values, linked;
    Owned<tessera_database_t> before, frozen;
    REQUIRE_OK(tessera_database_freeze(f.database, before.out()));
    f.write([&] {
        object = f.add_person(1, "Ada");
        REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
        REQUIRE_OK(tessera_object_get_list(object, f.p("pets"), pets.out()));
        REQUIRE_OK(tessera_object_get_list(object, f.p("anything"), nested.out()));
        REQUIRE_OK(tessera_object_get_set(object, f.p("tags"), set.out()));
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("scores"), dictionary.out()));
        auto value = tessera_int_value(1);
        REQUIRE_OK(tessera_list_insert_value(list, 0, &value));
        REQUIRE_OK(tessera_list_insert_list(nested, 0, inner.out()));
        REQUIRE_OK(tessera_list_insert_value(inner, 0, &value));
        auto rex = f.add_pet("Rex");
        value = link_to(rex);
        REQUIRE_OK(tessera_list_insert_value(pets, 0, &value));
    });
    REQUIRE_OK(tessera_list_to_results(list, values.out()));
    REQUIRE_OK(tessera_list_to_results(pets, linked.out()));
    auto results = f.query("name = 'Ada'");
    REQUIRE_OK(tessera_database_freeze(f.database, frozen.out()));
    CHECK(tessera_database_is_frozen(frozen));
    CHECK_FALSE(tessera_database_is_frozen(f.database));

    Owned<tessera_object_t> frozen_object;
    Owned<tessera_list_t> frozen_list;
    Owned<tessera_set_t> frozen_set;
    Owned<tessera_dictionary_t> frozen_dictionary;
    Owned<tessera_results_t> frozen_results;

    // In the older version, nothing of this is there
    REQUIRE_OK(tessera_object_freeze(object, before, frozen_object.out()));
    CHECK_FALSE(frozen_object);
    for (auto* source : {&list, &pets, &nested, &inner}) {
        REQUIRE_OK(tessera_list_freeze(*source, before, frozen_list.out()));
        CHECK_FALSE(frozen_list);
    }
    REQUIRE_OK(tessera_set_freeze(set, before, frozen_set.out()));
    CHECK_FALSE(frozen_set);
    REQUIRE_OK(tessera_dictionary_freeze(dictionary, before, frozen_dictionary.out()));
    CHECK_FALSE(frozen_dictionary);
    REQUIRE_OK(tessera_results_freeze(values, before, frozen_results.out()));
    CHECK_FALSE(frozen_results);
    REQUIRE_OK(tessera_results_freeze(linked, before, frozen_results.out()));
    CHECK_FALSE(frozen_results);
    REQUIRE_OK(tessera_results_freeze(results, before, frozen_results.out()));
    CHECK(f.count(frozen_results) == 0);

    REQUIRE_OK(tessera_object_freeze(object, frozen, frozen_object.out()));
    REQUIRE_OK(tessera_list_freeze(inner, frozen, frozen_list.out()));
    REQUIRE_OK(tessera_set_freeze(set, frozen, frozen_set.out()));
    REQUIRE_OK(tessera_dictionary_freeze(dictionary, frozen, frozen_dictionary.out()));
    REQUIRE_OK(tessera_results_freeze(results, frozen, frozen_results.out()));
    f.write([&] {
        REQUIRE_OK(tessera_object_delete(object));
    });
    auto name = f.p("name");
    on_another_thread([&] {
        tessera_value_t value;
        size_t count;
        REQUIRE_OK(tessera_object_get_value(frozen_object, name, &value));
        CHECK(str(value) == "Ada");
        REQUIRE_OK(tessera_list_count(frozen_list, &count));
        CHECK(count == 1);
        REQUIRE_OK(tessera_set_count(frozen_set, &count));
        CHECK(count == 0);
        CHECK(f.count(frozen_results) == 1);
        CHECK_ERROR(tessera_database_begin_write(frozen), TESSERA_ERR_WRONG_TRANSACTION_STATE);
        CHECK_ERROR(tessera_object_set_value(frozen_object, name, &value), TESSERA_ERR_WRONG_TRANSACTION_STATE);
        REQUIRE_OK(tessera_database_run_pending(frozen));
        Observer observer;
        Owned<tessera_subscription_t> subscription;
        CHECK_ERROR(tessera_object_on_change(frozen_object, nullptr, 0, Observer::call, &observer, Observer::free,
                                             subscription.out()),
                    TESSERA_ERR_WRONG_TRANSACTION_STATE);
        CHECK_ERROR(tessera_results_on_change(frozen_results, nullptr, 0, Observer::call, &observer, Observer::free,
                                              subscription.out()),
                    TESSERA_ERR_WRONG_TRANSACTION_STATE);
        CHECK_ERROR(tessera_database_on_change(frozen, Observer::call, &observer, Observer::free, subscription.out()),
                    TESSERA_ERR_WRONG_TRANSACTION_STATE);
        CHECK(observer.freed == 3);
    });

    CHECK_ERROR(tessera_results_freeze(results, f.database, frozen_results.out()), TESSERA_ERR_INVALID_ARGUMENT);
    Fixture other;
    CHECK_ERROR(tessera_results_freeze(results, nullptr, frozen_results.out()), TESSERA_ERR_INVALID_ARGUMENT);
    Owned<tessera_database_t> other_frozen;
    REQUIRE_OK(tessera_database_freeze(other.database, other_frozen.out()));
    CHECK_ERROR(tessera_results_freeze(results, other_frozen, frozen_results.out()), TESSERA_ERR_INVALID_ARGUMENT);
}

TEST_CASE("C: after closing", "[c]") {
    Fixture f;
    Owned<tessera_object_t> object;
    Owned<tessera_list_t> list;
    Owned<tessera_dictionary_t> dictionary;
    Observer observer;
    Owned<tessera_subscription_t> subscriptions[3];
    f.write([&] {
        object = f.add_person(1);
        REQUIRE_OK(tessera_object_get_list(object, f.p("numbers"), list.out()));
        REQUIRE_OK(tessera_object_get_dictionary(object, f.p("scores"), dictionary.out()));
    });
    auto results = f.query(nullptr);
    auto name = f.p("name");
    REQUIRE_OK(tessera_object_on_change(object, nullptr, 0, Observer::call, &observer, Observer::free,
                                        subscriptions[0].out()));
    REQUIRE_OK(tessera_dictionary_on_change(dictionary, nullptr, 0, Observer::call, &observer, Observer::free,
                                            subscriptions[1].out()));
    REQUIRE_OK(
        tessera_database_on_change(f.database, Observer::call, &observer, Observer::free, subscriptions[2].out()));
    REQUIRE_OK(tessera_database_close(f.database));

    tessera_value_t value = tessera_int_value(1);
    size_t count;
    CHECK_FALSE(tessera_object_is_valid(object));
    CHECK_FALSE(tessera_list_is_valid(list));
    CHECK_FALSE(tessera_results_is_valid(results));
    CHECK_ERROR(tessera_object_get_value(object, name, &value), TESSERA_ERR_CLOSED_DATABASE);
    CHECK_ERROR(tessera_object_set_value(object, name, &value), TESSERA_ERR_CLOSED_DATABASE);
    CHECK_ERROR(tessera_list_count(list, &count), TESSERA_ERR_CLOSED_DATABASE);
    CHECK_ERROR(tessera_dictionary_clear(dictionary), TESSERA_ERR_CLOSED_DATABASE);
    CHECK_ERROR(tessera_results_count(results, &count), TESSERA_ERR_CLOSED_DATABASE);
    CHECK_ERROR(tessera_query(f.database, f.person, nullptr, nullptr, 0, results.out()), TESSERA_ERR_CLOSED_DATABASE);
    for (auto& subscription : subscriptions)
        subscription.reset();
    CHECK(observer.freed == 3);
}
