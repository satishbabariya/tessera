// Feeds changesets a hostile client could upload to the server's own
// integration code: parsing, operational transform against concurrent history,
// application to the server's file, and re-encoding into its history.
//
// The input is two changesets, a two-byte little-endian length before the
// first. Each is uploaded by a different client, neither of which has seen the
// other's, so the second is transformed against the first.
//
// A changeset may be refused. What it may not do is anything else: an exception
// that escapes from here stops the server.

#include "fuzz_target.hpp"

#include <tessera/db.hpp>
#include <tessera/disable_sync_to_disk.hpp>
#include <tessera/dictionary.hpp>
#include <tessera/list.hpp>
#include <tessera/set.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/sync/server/server_history.hpp>
#include <tessera/util/file.hpp>

#include <functional>

using namespace tessera;
using namespace tessera::sync;
using _impl::ServerHistory;

namespace {

class Context : public ServerHistory::Context {
public:
    std::mt19937_64& server_history_get_random() noexcept override
    {
        return m_random;
    }

private:
    std::mt19937_64 m_random;
};

constexpr file_ident_type first_client = 2;

// One table of each shape the merge engine treats differently.
void create_schema(Transaction& tr)
{
    auto embedded = tr.add_table("class_Embedded", Table::Type::Embedded);
    embedded->add_column(type_Int, "i");
    auto t = tr.add_table_with_primary_key("class_T", type_Int, "_id");
    t->add_column(type_Int, "i");
    t->add_column(type_String, "s", true);
    t->add_column(type_Mixed, "any", true);
    t->add_column(*t, "link");
    t->add_column(*embedded, "embedded");
    t->add_column_list(type_Int, "ints");
    t->add_column_list(*t, "links");
    t->add_column_list(*embedded, "embeddeds");
    t->add_column_list(type_Mixed, "anys", true);
    t->add_column_set(type_String, "set");
    t->add_column_set(type_Mixed, "any_set", true);
    t->add_column_dictionary(type_Mixed, "dict", true);
    auto s = tr.add_table_with_primary_key("class_S", type_String, "_id");
    s->add_column(type_Double, "d");
    auto a = tr.add_table_with_primary_key("class_A", type_Int, "_id", false, Table::Type::TopLevelAsymmetric);
    a->add_column(type_String, "s");
    for (int i = 0; i < 3; ++i) {
        auto obj = t->create_object_with_primary_key(i);
        auto list = obj.get_list<Int>("ints");
        for (int j = 0; j < 3; ++j)
            list.add(j);
        obj.get_linklist("links").add(obj.get_key());
        obj.get_linklist("embeddeds").create_and_insert_linked_object(0);
        obj.create_and_set_linked_object(t->get_column_key("embedded"));
        obj.get_set<String>("set").insert("a");
        obj.get_dictionary("dict").insert("k", 1);
        obj.set_collection(t->get_column_key("any"), CollectionType::List);
        obj.get_list_ptr<Mixed>(t->get_column_key("any"))->add(1);
    }
    s->create_object_with_primary_key("x");
}

using Edit = std::function<void(Transaction&)>;

// What honest clients do to that schema. These are the seeds: a mutated real
// changeset gets past the parser far more often than random bytes do.
const std::vector<Edit>& edits()
{
    static auto obj = [](Transaction& tr, int pk = 0) {
        return tr.get_table("class_T")->get_object_with_primary_key(pk);
    };
    static const std::vector<Edit> list = {
        [](Transaction& tr) {
            tr.get_table("class_T")->create_object_with_primary_key(7).set("i", 1).set("s", "abc");
        },
        [](Transaction& tr) {
            obj(tr).remove();
        },
        [](Transaction& tr) {
            obj(tr).set("i", 5).add_int("i", 3);
            obj(tr).set("any", Mixed{"str"});
        },
        [](Transaction& tr) {
            obj(tr).set("link", obj(tr, 1).get_key());
            obj(tr).get_linklist("links").add(obj(tr, 2).get_key());
        },
        [](Transaction& tr) {
            auto l = obj(tr).get_list<Int>("ints");
            l.insert(1, 9);
            l.set(0, 8);
            l.move(0, 2);
            l.remove(1);
        },
        [](Transaction& tr) {
            obj(tr).get_list<Int>("ints").clear();
            obj(tr).get_list<Int>("ints").add(4);
        },
        [](Transaction& tr) {
            auto s = obj(tr).get_set<String>("set");
            s.insert("b");
            s.erase("a");
            obj(tr).get_set<Mixed>("any_set").insert(Mixed{1.5});
        },
        [](Transaction& tr) {
            auto d = obj(tr).get_dictionary("dict");
            d.insert("k", "v");
            d.insert("z", Mixed{});
            d.erase("k");
        },
        [](Transaction& tr) {
            ColKey any = tr.get_table("class_T")->get_column_key("any");
            obj(tr).set_collection(any, CollectionType::Dictionary);
            auto d = obj(tr).get_dictionary_ptr(any);
            d->insert_collection("l", CollectionType::List);
            d->get_list("l")->add(3);
        },
        [](Transaction& tr) {
            obj(tr).get_linklist("embeddeds").create_and_insert_linked_object(1).set("i", 2);
            obj(tr).create_and_set_linked_object(tr.get_table("class_T")->get_column_key("embedded")).set("i", 1);
        },
        [](Transaction& tr) {
            auto t = tr.add_table_with_primary_key("class_New", type_ObjectId, "_id");
            t->add_column(type_Timestamp, "t");
            t->add_column(type_Decimal, "dec");
            t->add_column(type_UUID, "uuid");
            t->add_column(type_Binary, "bin");
            t->create_object_with_primary_key(ObjectId::gen())
                .set("t", Timestamp{1, 2})
                .set("dec", Decimal128{3})
                .set("uuid", UUID{})
                .set("bin", BinaryData{"xy", 2});
        },
        [](Transaction& tr) {
            // Not "i": removing a property while another client uses it for
            // anything but a plain set is refused, not merged.
            tr.get_table("class_T")->remove_column(tr.get_table("class_T")->get_column_key("s"));
        },
        [](Transaction& tr) {
            tr.remove_table("class_S");
        },
        [](Transaction& tr) {
            tr.get_table("class_S")->create_object_with_primary_key("y").set("d", 1.0);
        },
        [](Transaction& tr) {
            tr.get_table("class_A")->create_object_with_primary_key(1).set("s", "event");
        },
        [](Transaction& tr) {
            obj(tr).get_list<Mixed>("anys").insert_collection(0, CollectionType::List);
            obj(tr).get_list<Mixed>("anys").get_list(0)->add(1);
            obj(tr).get_list<Mixed>("anys").add(Mixed{ObjLink{tr.get_table("class_T")->get_key(), ObjKey{0}}});
        },
    };
    return list;
}

// The changeset a client records for `edit`, made after the schema.
std::string record(const std::string& dir, const Edit* edit)
{
    std::string path = util::File::resolve("client.tess", dir);
    DB::delete_files(path);
    ClientReplication history;
    DBRef db = DB::create(history, path);
    auto commit = [&](const Edit& f) {
        auto tr = db->start_write();
        f(*tr);
        tr->commit();
        auto buffer = history.get_instruction_encoder().release();
        return std::string(buffer.data(), buffer.size());
    };
    std::string schema = commit(create_schema);
    return edit ? commit(*edit) : schema;
}

ServerHistory::IntegratableChangesets upload(file_ident_type client, version_type client_version,
                                             version_type server_version, std::string_view changeset)
{
    UploadCursor cursor{client_version, server_version};
    ServerHistory::IntegratableChangesets result;
    auto& list = result[client];
    list.changesets.emplace_back(client, 1, cursor, BinaryData{changeset.data(), changeset.size()});
    list.upload_progress = cursor;
    list.locked_server_version = server_version;
    return result;
}

struct Fixture {
    std::string dir = util::make_temp_dir();
    std::string base = util::File::resolve("base.tess", dir);
    std::string work = util::File::resolve("work.tess", dir);
    std::shared_ptr<util::Logger> logger = std::make_shared<util::NullLogger>();
    version_type base_version = 0;

    Fixture()
    {
        disable_sync_to_disk();
        Context context;
        ServerHistory history{context};
        DBRef db = DB::create(history, base);
        ServerHistory::FileIdentAllocSlots slots;
        for (int i = 0; i < 3; ++i)
            slots.push_back({0, ServerHistory::ClientType::regular, {}});
        VersionInfo version_info;
        history.allocate_file_identifiers(slots, version_info);
        FUZZ_REQUIRE(slots[0].file_ident.ident == first_client);
        FUZZ_REQUIRE(integrate(history, upload(first_client + 2, 2, 0, record(dir, nullptr)), base_version));
    }

    ~Fixture()
    {
        util::try_remove_dir_recursive(dir);
    }

    bool integrate(ServerHistory& history, const ServerHistory::IntegratableChangesets& changesets,
                   version_type& server_version)
    {
        VersionInfo version_info;
        bool backup_whole_database = false;
        ServerHistory::IntegrationResult result;
        history.integrate_client_changesets(changesets, version_info, backup_whole_database, result, *logger);
        if (!result.excluded_client_files.empty())
            return false;
        server_version = version_info.sync_version.version;
        return true;
    }

    bool run(std::string_view first, std::string_view second)
    {
        DB::delete_files(work);
        util::File::copy(base, work);
        Context context;
        ServerHistory history{context};
        DBRef db = DB::create(history, work);
        version_type ignored;
        bool ok_1 = integrate(history, upload(first_client, 2, base_version, first), ignored);
        bool ok_2 = integrate(history, upload(first_client + 1, 2, base_version, second), ignored);
        // What was accepted has to be a database and a history that hold up.
        db->start_read()->verify();
        return ok_1 && ok_2;
    }
};

Fixture& fixture()
{
    static Fixture f;
    return f;
}

} // namespace

std::vector<std::string> fuzz_seeds()
{
    std::vector<std::string> recorded, seeds;
    for (const Edit& edit : edits())
        recorded.push_back(record(fixture().dir, &edit));
    for (const std::string& a : recorded) {
        for (const std::string& b : recorded) {
            // The seeds are honest, so refusing one means this file is wrong.
            FUZZ_REQUIRE(fixture().run(a, b));
            seeds.push_back(std::string{char(a.size() & 0xff), char(a.size() >> 8)} + a + b);
        }
    }
    return seeds;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size < 2)
        return 0;
    std::string_view input(reinterpret_cast<const char*>(data) + 2, size - 2);
    size_t split = std::min<size_t>(data[0] + 256 * data[1], input.size());
    fixture().run(input.substr(0, split), input.substr(split));
    return 0;
}
