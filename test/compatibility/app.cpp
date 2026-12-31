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

// An application that uses Tessera as a stranger would: the installed headers and nothing
// else. tools/verify/works-with-older-version.sh builds this file against two versions of
// Tessera, and lets the two programs use each other's files and synchronize with each other.
//
//     app edit FILE SEED [KEY]           changes that depend on SEED only, made offline
//     app sync FILE URL TOKEN            uploads and downloads everything
//     app dump FILE [KEY]                prints the data, the same for the same data
//     app json FILE [KEY]                prints everything in the file
//
// This file has to compile against every version since the oldest one that is supported.
// So a change here that is needed to make it compile is a breaking change of the API.

#include <tessera/api.hpp>
#include <tessera/engine.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>
#include <tessera/object-store/util/scheduler.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <iostream>
#include <map>
#include <random>
#include <string>

using namespace tessera;

namespace {

Schema make_schema()
{
    using Type = PropertyType;
    return Schema{
        {"Item",
         {
             {"_id", Type::Int, Property::IsPrimary{true}},
             {"int", Type::Int},
             {"counter", Type::Int},
             {"bool", Type::Bool},
             {"string", Type::String, Property::IsPrimary{false}, Property::IsIndexed{true}},
             {"optional", Type::String | Type::Nullable},
             {"data", Type::Data},
             {"date", Type::Date},
             {"float", Type::Float},
             {"double", Type::Double},
             {"object_id", Type::ObjectId},
             {"decimal", Type::Decimal},
             {"uuid", Type::UUID},
             {"mixed", Type::Mixed | Type::Nullable},
             {"ints", Type::Int | Type::Array},
             {"strings", Type::String | Type::Set},
             {"by_name", Type::Mixed | Type::Dictionary | Type::Nullable},
             {"link", Type::Object | Type::Nullable, "Item"},
             {"links", Type::Object | Type::Array, "Item"},
             {"part", Type::Object | Type::Nullable, "Part"},
             {"parts", Type::Object | Type::Array, "Part"},
         }},
        {"Part", ObjectSchema::ObjectType::Embedded, {{"name", Type::String}, {"sizes", Type::Int | Type::Array}}},
    };
}

SharedDatabase open(const std::string& path, const std::string& key, std::shared_ptr<SyncConfig> sync_config = {})
{
    Database::Config config;
    config.path = path;
    config.schema = make_schema();
    config.schema_version = 0;
    config.scheduler = util::Scheduler::make_generic();
    config.encryption_key.assign(key.begin(), key.end());
    config.sync_config = sync_config;
    config.schema_mode = sync_config ? SchemaMode::AdditiveExplicit : SchemaMode::Automatic;
    config.force_sync_history = !sync_config && key.empty();
    if (config.force_sync_history)
        config.schema_mode = SchemaMode::AdditiveExplicit;
    return Database::get_shared_database(config);
}

class Editor {
public:
    Editor(Database& database, unsigned seed)
        : m_items(*database.read_group().get_table("class_Item"))
        , m_random(seed)
        , m_seed(seed)
    {
    }

    void edit()
    {
        Obj item = m_items.create_object_with_primary_key(below(6));
        switch (below(19)) {
            case 0:
                item.set("int", number());
                break;
            case 1:
                item.add_int("counter", below(100));
                break;
            case 2:
                item.set("bool", below(2) == 1).set("string", StringData(text())).set("optional", StringData());
                break;
            case 3:
                item.set("optional", StringData(text())).set("data", BinaryData(text()));
                break;
            case 4:
                item.set("date", Timestamp(below(2000000000), below(1000)));
                break;
            case 5:
                item.set("float", float(below(100)) / 4).set("double", double(number()) / 8);
                break;
            case 6:
                item.set("object_id", ObjectId("0123456789abcdef0123456" + std::to_string(below(10))));
                item.set("decimal", Decimal128(number()));
                item.set("uuid", UUID("01234567-89ab-cdef-0123-45678901234" + std::to_string(below(10))));
                break;
            case 7:
                item.set("mixed", scalar());
                break;
            case 8:
                item.set_collection(column("mixed"), CollectionType::List);
                edit_list(*item.get_list_ptr<Mixed>(column("mixed")));
                break;
            case 9:
                item.set_collection(column("mixed"), CollectionType::Dictionary);
                edit_dictionary(*item.get_dictionary_ptr(column("mixed")));
                break;
            case 10:
            case 11: {
                auto ints = item.get_list<Int>(column("ints"));
                if (ints.size() > 1 && below(3) == 0)
                    ints.move(0, ints.size() - 1);
                else if (ints.size() > 0 && below(3) == 0)
                    ints.remove(size_t(below(int(ints.size()))));
                else
                    ints.insert(size_t(below(int(ints.size()) + 1)), number());
                break;
            }
            case 12: {
                auto strings = item.get_set<String>(column("strings"));
                if (below(4) == 0)
                    strings.erase(StringData(short_text()));
                else
                    strings.insert(StringData(short_text()));
                break;
            }
            case 13:
            case 14: {
                auto by_name = item.get_dictionary(column("by_name"));
                edit_dictionary(by_name);
                break;
            }
            case 15:
                item.set("link", m_items.create_object_with_primary_key(below(6)).get_key());
                item.get_linklist(column("links")).add(m_items.create_object_with_primary_key(below(6)).get_key());
                break;
            case 16:
                item.create_and_set_linked_object(column("part")).set("name", StringData(text()));
                break;
            case 17: {
                auto parts = item.get_linklist(column("parts"));
                Obj part = parts.create_and_insert_linked_object(size_t(below(int(parts.size()) + 1)));
                part.set("name", StringData(text()));
                part.get_list<Int>("sizes").add(number());
                break;
            }
            case 18:
                if (below(4) == 0)
                    item.remove();
                break;
        }
    }

private:
    Table& m_items;
    std::mt19937 m_random; // Its numbers are the same everywhere
    unsigned m_seed;
    std::string m_text;

    int below(int n)
    {
        return int(m_random() % unsigned(n));
    }
    int64_t number()
    {
        return int64_t(m_random()) - (int64_t(1) << 31);
    }
    const std::string& text()
    {
        return m_text = "text " + std::to_string(m_seed) + " " + std::to_string(below(1000));
    }
    const std::string& short_text()
    {
        return m_text = std::string(1, char('a' + below(5)));
    }
    ColKey column(const char* name)
    {
        return m_items.get_column_key(name);
    }
    Mixed scalar()
    {
        switch (below(4)) {
            case 0:
                return Mixed();
            case 1:
                return Mixed(number());
            case 2:
                return Mixed(double(below(100)));
            default:
                return Mixed(StringData(text()));
        }
    }
    void edit_list(Lst<Mixed>& list)
    {
        size_t index = size_t(below(int(list.size()) + 1));
        switch (below(4)) {
            case 0:
                list.insert_collection(index, CollectionType::Dictionary);
                list.get_dictionary(index)->insert(StringData(short_text()), number());
                break;
            case 1:
                if (index < list.size()) {
                    list.remove(index);
                    break;
                }
                [[fallthrough]];
            default:
                list.insert(index, scalar());
        }
    }
    void edit_dictionary(Dictionary& dictionary)
    {
        std::string key = short_text();
        switch (below(4)) {
            case 0:
                if (dictionary.contains(StringData(key))) {
                    dictionary.erase(StringData(key));
                    break;
                }
                [[fallthrough]];
            case 1:
                dictionary.insert_collection(StringData(key), CollectionType::List);
                edit_list(*dictionary.get_list(StringData(key)));
                break;
            default:
                dictionary.insert(StringData(key), scalar());
        }
    }
};

void print(const char* what, const std::string& value)
{
    std::cout << "  " << what << " = " << value << "\n";
}

std::string to_text(const Table& items, Mixed value)
{
    if (value.is_null())
        return "null";
    if (value.is_type(type_Link))
        return "item " + std::to_string(items.get_object(value.get<ObjKey>()).get_primary_key().get_int());
    if (value.is_type(type_TypedLink))
        return to_text(items, Mixed(value.get_link().get_obj_key()));
    std::string type = get_data_type_name(value.get_type());
    if (value.is_type(type_String))
        return type + " '" + std::string(value.get_string()) + "'";
    if (value.is_type(type_Binary))
        return type + " '" + std::string(value.get_binary().data(), value.get_binary().size()) + "'";
    return type + " " + util::serializer::print_value(value);
}

std::string to_text(const Table& items, CollectionBase&);

std::string to_text(const Table& items, Lst<Mixed>& list)
{
    std::string text = "[";
    for (size_t i = 0; i < list.size(); ++i) {
        Mixed value = list.get(i);
        if (value.is_type(type_List))
            text += to_text(items, *list.get_list(i));
        else if (value.is_type(type_Dictionary))
            text += to_text(items, *list.get_dictionary(i));
        else
            text += to_text(items, value);
        text += ", ";
    }
    return text + "]";
}

std::string to_text(const Table& items, CollectionBase& collection)
{
    if (auto list = dynamic_cast<Lst<Mixed>*>(&collection))
        return to_text(items, *list);
    std::string text;
    if (auto dictionary = dynamic_cast<Dictionary*>(&collection)) {
        // Sorted, as the order in the file is not a promise
        std::map<std::string, std::string> sorted;
        for (auto [key, value] : *dictionary) {
            std::string name(key.get_string());
            if (value.is_type(type_List))
                sorted[name] = to_text(items, *dictionary->get_list(StringData(name)));
            else if (value.is_type(type_Dictionary))
                sorted[name] = to_text(items, *dictionary->get_dictionary(StringData(name)));
            else
                sorted[name] = to_text(items, value);
        }
        for (auto& [key, value] : sorted)
            text += key + ": " + value + ", ";
        return "{" + text + "}";
    }
    for (size_t i = 0; i < collection.size(); ++i)
        text += to_text(items, collection.get_any(i)) + ", ";
    return "[" + text + "]";
}

std::string part_to_text(const Table& items, Obj part)
{
    auto sizes = part.get_list<Int>("sizes");
    return "part " + to_text(items, part.get_any("name")) + " " + to_text(items, sizes);
}

void dump(Database& database)
{
    auto items = database.read_group().get_table("class_Item");
    std::map<int64_t, ObjKey> keys;
    for (auto& item : *items)
        keys[item.get<Int>("_id")] = item.get_key();
    for (auto& [id, key] : keys) {
        std::cout << "item " << id << "\n";
        const Obj item = items->get_object(key);
        for (const char* name : {"int", "counter", "bool", "string", "optional", "data", "date", "float", "double",
                                 "object_id", "decimal", "uuid", "link"})
            print(name, to_text(*items, item.get_any(name)));
        Mixed mixed = item.get_any("mixed");
        ColKey mixed_column = items->get_column_key("mixed");
        if (mixed.is_type(type_List))
            print("mixed", to_text(*items, *item.get_list_ptr<Mixed>(mixed_column)));
        else if (mixed.is_type(type_Dictionary))
            print("mixed", to_text(*items, *item.get_dictionary_ptr(mixed_column)));
        else
            print("mixed", to_text(*items, mixed));
        for (const char* name : {"ints", "strings", "by_name", "links"})
            print(name, to_text(*items, *item.get_collection_ptr(items->get_column_key(name))));
        Obj part = item.get_linked_object("part");
        print("part", part ? part_to_text(*items, part) : "null");
        auto parts = item.get_linklist("parts");
        for (size_t i = 0; i < parts.size(); ++i)
            print("parts", part_to_text(*items, parts.get_object(i)));
    }
}

void wait_for(std::shared_ptr<SyncSession> session, void (SyncSession::*wait)(util::UniqueFunction<void(Status)>&&),
              std::shared_future<std::string> failure)
{
    auto done = std::make_shared<std::promise<Status>>();
    auto future = done->get_future();
    ((*session).*wait)([done](Status status) {
        done->set_value(status);
    });
    for (int i = 0; i < 600; ++i) {
        if (future.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready) {
            Status status = future.get();
            if (!status.is_ok())
                throw std::runtime_error("Synchronizing failed: " + status.reason());
            return;
        }
        if (failure.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            throw std::runtime_error("The error handler got: " + failure.get());
    }
    throw std::runtime_error("Synchronizing takes longer than a minute");
}

void synchronize(const std::string& path, const std::string& url, const std::string& token)
{
    auto manager = SyncManager::create(SyncClientConfig{});
    manager->set_server_url(url);
    auto user = TokenUser::create(manager, "compatibility", token);
    auto config = std::make_shared<SyncConfig>(user, "/compatibility");
    config->stop_policy = SyncSessionStopPolicy::Immediately;
    // A client that has to start over is not compatible, even if it gets the data at last
    config->client_resync_mode = ClientResyncMode::Manual;
    auto failure = std::make_shared<std::promise<std::string>>();
    auto failed = std::make_shared<std::atomic<bool>>(false);
    config->error_handler = [failure, failed](std::shared_ptr<SyncSession>, SyncError error) {
        if (!failed->exchange(true))
            failure->set_value(error.status.reason());
    };
    std::shared_future<std::string> failure_future = failure->get_future();
    {
        auto database = open(path, "", config);
        auto session = manager->get_existing_session(path);
        if (!session)
            throw std::runtime_error("There is no session");
        wait_for(session, &SyncSession::wait_for_upload_completion, failure_future);
        wait_for(session, &SyncSession::wait_for_download_completion, failure_future);
        session.reset();
        database->close();
    }
    manager->wait_for_sessions_to_terminate();
}

} // unnamed namespace

int main(int argc, char** argv)
{
    std::string command = argc > 2 ? argv[1] : "";
    try {
        if (command == "edit" && argc >= 4) {
            unsigned seed = unsigned(std::strtoul(argv[3], nullptr, 10));
            auto database = open(argv[2], argc > 4 ? argv[4] : "");
            Editor editor(*database, seed);
            for (int transaction = 0; transaction < 8; ++transaction) {
                database->begin_transaction();
                for (int i = 0; i < 5; ++i)
                    editor.edit();
                database->commit_transaction();
            }
            return 0;
        }
        if (command == "sync" && argc == 5) {
            synchronize(argv[2], argv[3], argv[4]);
            return 0;
        }
        if (command == "dump") {
            dump(*open(argv[2], argc > 3 ? argv[3] : ""));
            return 0;
        }
        if (command == "json") {
            open(argv[2], argc > 3 ? argv[3] : "")->read_group().to_json(std::cout);
            std::cout << "\n";
            return 0;
        }
    }
    catch (const std::exception& e) {
        std::cerr << command << " " << argv[2] << ": " << e.what() << "\n";
        return 1;
    }
    std::cerr << "usage: " << argv[0]
              << " edit FILE SEED [KEY] | sync FILE URL TOKEN | dump FILE [KEY] | json FILE [KEY]\n";
    return 2;
}
