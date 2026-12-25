#include "test.hpp"

#include <tessera/util/file.hpp>
#include <tessera/sync/server/server_dir.hpp>

using namespace tessera;
using namespace tessera::_impl;


TEST(ServerDir_InvalidVirtualPath)
{
    std::string root_path = "/root";

    std::string virt_paths[] = {
        "",
        "/",
        "//",
        "/.",
        "/..",
        "/abc/.",
        "/def/...",
        "/abc/.def",
        "/abc/",
        "/abc/",
        "/abc/+",
        "?abc",
        "/abc//def",
        "/abc/.def",
        "/abc+",
        "/db.tess",
        "/abc/db.tess.lock",
        "/abc/db.tess.management",
        " ",
        "/ abc",
        "/abc/*",
    };

    for (const std::string& virt_path : virt_paths) {
        VirtualPathComponents components = parse_virtual_path(root_path, virt_path);
        CHECK(!components.is_valid);
    }
}

// What names the same file has to compare equal once it is canonical, and has to
// be the directories that are made.
TEST(ServerDir_CanonicalVirtualPath)
{
    TEST_DIR(root_path);
    for (const char* virt_path : {"/dir/db", "dir/db", "\"dir/db\"", "/\"dir\"/\"db\"", "/d\"ir/db"}) {
        CHECK_EQUAL(canonical_virtual_path(virt_path), "/dir/db");
        VirtualPathComponents components = parse_virtual_path(root_path, virt_path);
        CHECK(components.is_valid);
        CHECK_EQUAL(components.virt_path, "/dir/db");
        CHECK_EQUAL(components.real_realm_path, parse_virtual_path(root_path, "/dir/db").real_realm_path);
    }
    make_dirs(root_path, "/dir/db");
    CHECK(util::File::is_dir(util::File::resolve("dir", root_path)));

    for (const char* virt_path : {"\"\"", "/\".\".", "\"../db\"", "/db.te\"ss"})
        CHECK_NOT(parse_virtual_path(root_path, virt_path).is_valid);
}

#ifndef _WIN32
TEST(ServerDir_FullSyncPath)
{
    std::string root_paths[] = {
        "/root", "/root/123", "/abc/def/ghi123", "/root/",
        //"/root//"
        //"/root////"
    };

    std::string virt_paths[] = {"/a", "/a/b", "/a_-..", "/abc/123456789/0..../______/_/-/--/-.",
                                "/__.../__partial./__partial0"};

    for (const std::string& root_path : root_paths) {
        for (const std::string& virt_path : virt_paths) {
            VirtualPathComponents components = parse_virtual_path(root_path, virt_path);
            CHECK(components.is_valid);
            const std::string expected_real_path = util::File::resolve(virt_path.substr(1) + ".tess", root_path);
            CHECK_EQUAL(components.real_realm_path, expected_real_path);
            CHECK(!components.is_partial_view);
        }
    }
}
#endif
