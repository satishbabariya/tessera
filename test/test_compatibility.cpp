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

// Files that older versions made still work. docs/stability.md promises it.
//
// test/compatibility/make-files.sh made the files, with the program next to it, and
// test/compatibility/README.md says what is in them. They must never be made again with a
// newer version: that they are old is the point. If a test here fails, the change that you
// are testing breaks the files that people have.

#include <tessera/db.hpp>
#include <tessera/history.hpp>
#include <tessera/transaction.hpp>
#include <tessera/sync/noinst/client_history_impl.hpp>
#include <tessera/util/file.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

#include "test.hpp"
#include "sync_fixtures.hpp"
#include "util/compare_groups.hpp"

using namespace tessera;
using namespace tessera::sync;
using namespace tessera::test_util;
using namespace tessera::fixtures;

namespace {

#define TEST_CLIENT_DB(name)                                                                                         \
    SHARED_GROUP_TEST_PATH(name##_path);                                                                             \
    auto name = DB::create(make_client_replication(), name##_path);

// Add the version here when files of another one are added
const char* const g_versions[] = {"0.13.0"};

const char g_key[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

std::string resource(const std::string& version, const std::string& name)
{
    return get_test_resource_path() + "from_" + version + "_" + name;
}

std::string read_file(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    std::string text = out.str();
    // Git may have checked it out with the line ends of Windows
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

std::string to_json(DB& db)
{
    std::ostringstream out;
    db.start_read()->to_json(out);
    return out.str() + "\n";
}

void change(DB& db, const char* text)
{
    auto tr = db.start_write();
    tr->get_table("class_Item")->create_object_with_primary_key(1000).set("string", StringData(text));
    tr->commit();
}

} // unnamed namespace


TEST_IF(Compatibility_OpenEncryptedFile, TESSERA_ENABLE_ENCRYPTION)
{
    for (std::string version : g_versions) {
        SHARED_GROUP_TEST_PATH(path);
        util::File::copy(resource(version, "encrypted.bin"), path);
        std::string expected = read_file(resource(version, "encrypted.json"));
        CHECK_GREATER(expected.size(), 1000);
        {
            DBRef db = DB::create(make_in_database_history(), path, DBOptions(g_key));
            CHECK_EQUAL(to_json(*db), expected);
            db->start_read()->verify();
            change(*db, "new");
        }
        DBRef db = DB::create(make_in_database_history(), path, DBOptions(g_key));
        db->start_read()->verify();
        CHECK_NOT_EQUAL(to_json(*db), expected);
    }
}


// The client has changes that it did not upload, and they conflict with what the server got
// from another client since.
TEST(Compatibility_SynchronizeOldFiles)
{
    for (std::string version : g_versions) {
        TEST_DIR(server_dir);
        TEST_CLIENT_DB(new_client);
        SHARED_GROUP_TEST_PATH(old_client_path);
        util::File::copy(resource(version, "client.bin"), old_client_path);
        DBRef old_client = DB::create(make_client_replication(), old_client_path);
        CHECK_EQUAL(to_json(*old_client), read_file(resource(version, "client.json")));
        old_client->start_read()->verify();

        ClientServerFixture fixture(server_dir, test_context);
        std::string server_path = fixture.map_virtual_to_real_path("/compatibility");
        util::File::copy(resource(version, "server.bin"), server_path);
        fixture.start();

        change(*old_client, "from the old client");
        Session old_session = fixture.make_bound_session(old_client, "/compatibility");
        old_session.wait_for_upload_complete_or_client_stopped();
        old_session.wait_for_download_complete_or_client_stopped();
        Session new_session = fixture.make_bound_session(new_client, "/compatibility");
        new_session.wait_for_download_complete_or_client_stopped();
        change(*new_client, "from the new client");
        new_session.wait_for_upload_complete_or_client_stopped();
        old_session.wait_for_download_complete_or_client_stopped();

        ReadTransaction rt_old(old_client);
        ReadTransaction rt_new(new_client);
        rt_old.get_group().verify();
        CHECK(compare_groups(rt_old, rt_new, *test_context.logger));
        // What every client gets was decided by the version that made the files
        ConstTableRef items = rt_new.get_table("class_Item");
        CHECK_EQUAL(items->get_object(items->find_primary_key(1000)).get<String>("string"), "from the new client");
        std::string merged = read_file(resource(version, "merged.txt"));
        std::ostringstream out;
        for (int64_t id = 0; id < 6; ++id) {
            if (ObjKey key = items->find_primary_key(id)) {
                const Obj item = items->get_object(key);
                out << id << " " << item.get<Int>("int") << " " << item.get<Int>("counter") << " "
                    << item.get_collection_ptr(StringData("ints"))->size() << " "
                    << item.get_collection_ptr(StringData("by_name"))->size() << " "
                    << item.get_collection_ptr(StringData("links"))->size() << " "
                    << item.get_collection_ptr(StringData("parts"))->size() << "\n";
            }
        }
        CHECK_EQUAL(out.str(), merged);
    }
}
