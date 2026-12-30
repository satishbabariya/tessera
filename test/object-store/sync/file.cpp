////////////////////////////////////////////////////////////////////////////
//
// Copyright 2016 Realm Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
////////////////////////////////////////////////////////////////////////////

#include <util/test_utils.hpp>

#include <util/test_path.hpp>
#include <tessera/object-store/sync/impl/sync_file.hpp>
#include <tessera/util/file.hpp>

using namespace tessera;
using namespace tessera::util;

TEST_CASE("sync_file: names for recovered files", "[sync][file]") {
    tessera::test_util::TestDirGuard test_dir(make_temp_dir(), false);
    const std::string name = create_timestamped_template("recovered_database");
    REQUIRE_THAT(name, Catch::Matchers::StartsWith("recovered_database-"));
    REQUIRE_THAT(name, Catch::Matchers::EndsWith("-XXXXXXXX"));

    const std::string path_1 = reserve_unique_file_name(test_dir, name);
    CHECK(File::parent_dir(path_1) == std::string(test_dir));
    CHECK(path_1 != File::resolve(name, test_dir));
    CHECK_FALSE(File::exists(path_1));

    File(path_1, File::mode_Write);
    CHECK(reserve_unique_file_name(test_dir, name) != path_1);
}
