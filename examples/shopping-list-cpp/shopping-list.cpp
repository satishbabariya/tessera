// A shopping list for the command line. It works alone, and with --server and --token it
// shares the list with everybody else who uses the same server.
// docs/getting-started.md explains it step by step.
//
//     shopping-list ada.tess add Milk 2
//     shopping-list ada.tess list

#include <tessera/api.hpp>
#include <tessera/engine.hpp>
#include <tessera/object-store/sync/sync_manager.hpp>
#include <tessera/object-store/sync/sync_session.hpp>
#include <tessera/object-store/sync/token_user.hpp>
#include <tessera/object-store/util/scheduler.hpp>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using tessera::Database;
using tessera::PropertyType;
using tessera::SharedDatabase;

const char usage[] = "usage: shopping-list FILE [--server URL --token TOKEN-FILE] COMMAND\n"
                     "\n"
                     "  add ITEM [N]   put N more on the list, or one\n"
                     "  bought ITEM    tick it off\n"
                     "  remove ITEM    take it off the list\n"
                     "  list           show the list\n"
                     "  watch          show the list whenever it changes\n";

// What the database has: items, which are found by their name.
tessera::Schema make_schema()
{
    return {
        {"Item",
         {
             {"_id", PropertyType::String, tessera::Property::IsPrimary{true}},
             {"quantity", PropertyType::Int},
             {"bought", PropertyType::Bool},
         }},
    };
}

// Access tokens come from your own login service. Here, tessera-token wrote one to a file.
std::string read_token(const std::string& path)
{
    std::ifstream file(path);
    std::string token;
    if (!(file >> token))
        throw std::runtime_error("There is no token in " + path);
    return token;
}

std::shared_ptr<tessera::SyncConfig> make_sync_config(const std::string& server_url, const std::string& token)
{
    auto manager = tessera::SyncManager::create(tessera::SyncClientConfig{});
    manager->set_log_level(tessera::util::Logger::Level::off); // Remove this to see what sync does
    manager->set_server_url(server_url);
    auto user = tessera::TokenUser::create(manager, "shopping-list", token);

    // All who use the same path on the server have the same list.
    auto config = std::make_shared<tessera::SyncConfig>(user, "/shopping-list");
    config->error_handler = [](auto, tessera::SyncError error) {
        if (error.is_fatal) // Otherwise it tries again by itself, such as when there is no network
            std::cerr << "sync: " << error.status << "\n";
    };
    return config;
}

// Sync never stops a program from working, so it only waits this long for the network.
bool wait_for(std::future<tessera::Status> done)
{
    return done.wait_for(std::chrono::seconds(5)) == std::future_status::ready && done.get().is_ok();
}

bool wait_for_upload(tessera::SyncSession& session)
{
    auto done = std::make_shared<std::promise<tessera::Status>>();
    session.wait_for_upload_completion([done](tessera::Status status) {
        done->set_value(status);
    });
    return wait_for(done->get_future());
}

bool wait_for_download(tessera::SyncSession& session)
{
    auto done = std::make_shared<std::promise<tessera::Status>>();
    session.wait_for_download_completion([done](tessera::Status status) {
        done->set_value(status);
    });
    return wait_for(done->get_future());
}

void print(tessera::Results& items)
{
    for (size_t i = 0; i < items.size(); ++i) {
        tessera::Obj item = items.get(i);
        std::cout << (item.get<bool>("bought") ? "[x] " : "[ ] ") << item.get<tessera::Int>("quantity") << " "
                  << item.get<tessera::String>("_id") << "\n";
    }
    std::cout << (items.size() == 0 ? "The list is empty.\n" : "") << std::flush;
}

void change(SharedDatabase& database, const std::string& command, const std::string& name, int64_t amount)
{
    tessera::Class items = database->get_class("Item");

    // Everything up to commit_transaction() happens together or not at all.
    database->begin_transaction();
    if (command == "add") {
        // This is the item with that name, if there is one. add_int() makes sure that all
        // count when several people add to it at the same time.
        tessera::Obj item = items.create_object(name).first;
        item.add_int("quantity", amount);
        item.set("bought", false);
    }
    else {
        tessera::Obj item = items.get_object(name);
        if (!item)
            throw std::runtime_error("There is no " + name + " on the list"); // This undoes the transaction
        if (command == "bought")
            item.set("bought", true);
        else
            item.remove();
    }
    database->commit_transaction();
}

int run(std::vector<std::string> arguments)
{
    std::string server_url, token_file;
    for (size_t i = 0; i + 1 < arguments.size();) {
        if (arguments[i] != "--server" && arguments[i] != "--token") {
            ++i;
            continue;
        }
        (arguments[i] == "--server" ? server_url : token_file) = arguments[i + 1];
        arguments.erase(arguments.begin() + i, arguments.begin() + i + 2);
    }
    std::string command = arguments.size() > 1 ? arguments[1] : "";
    bool shows = command == "list" || command == "watch";
    bool changes = command == "bought" || command == "remove" || command == "add";
    bool has_amount = command == "add" && arguments.size() == 4;
    if (!(shows && arguments.size() == 2) && !(changes && (arguments.size() == 3 || has_amount))) {
        std::cerr << usage;
        return 2;
    }
    if (server_url.empty() != token_file.empty()) {
        std::cerr << "--server and --token belong together.\n";
        return 2;
    }

    Database::Config config;
    config.path = arguments[0];
    config.schema = make_schema();
    config.schema_version = 0;
    // This program has no event loop, so it calls refresh() to get changes. One that has an
    // event loop gives Tessera a scheduler that wakes it up.
    config.scheduler = tessera::util::Scheduler::make_generic();
    if (!server_url.empty()) {
        config.sync_config = make_sync_config(server_url, read_token(token_file));
        config.schema_mode = tessera::SchemaMode::AdditiveExplicit; // What was synchronized stays
    }
    SharedDatabase database = Database::get_shared_database(config);
    std::shared_ptr<tessera::SyncSession> session = database->sync_session(); // Null without sync

    if (changes) {
        change(database, command, arguments[2], has_amount ? std::stoll(arguments[3]) : 1);
        if (session && !wait_for_upload(*session))
            std::cout << "Saved. The server will get it when it can be reached.\n";
        return 0;
    }

    if (session && !wait_for_download(*session))
        std::cout << "Could not get the newest list. This is what was here last:\n";
    database->refresh();

    tessera::Results items = tessera::Results(database->get_class("Item")).sort({{"_id", true}});
    print(items);
    if (command == "list")
        return 0;

    // `items` is live: it always has what is in the database. This function is called after
    // each change, no matter which thread, program or computer made it.
    auto token = items.add_notification_callback([&](const tessera::CollectionChangeSet& changes) {
        if (changes.empty())
            return; // The first call comes at once, before anything has changed
        std::cout << "---\n";
        print(items);
    });
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        database->refresh();
    }
}

int main(int argc, char** argv)
{
    try {
        return run({argv + 1, argv + argc});
    }
    catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
