////////////////////////////////////////////////////////////////////////////
//
// Copyright 2023 Realm Inc.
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

#include <tessera/util/file.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

// see test_runner.cpp
extern int run_object_store_tests(int, const char**);

namespace {

void set_temp_dir(const std::string& dir)
{
#ifdef _WIN32
    _putenv_s("TMP", dir.c_str());
    _putenv_s("TEMP", dir.c_str());
#else
    setenv("TMPDIR", dir.c_str(), 1);
#endif
}

} // namespace

// Every temporary directory a test makes goes under one made for this run,
// and that one is removed when the run ends. Tests that keep a file on
// purpose (TestFile::persist) or that lose track of one would otherwise leave
// it behind, and a temporary directory that grows across runs slows some
// tests by orders of magnitude. Set TESSERA_KEEP_TEST_FILES to keep them.
int main(int argc, const char** argv)
{
    // The runner changes directory before the tests start, so a relative
    // TMPDIR would point somewhere else by then.
    const std::string run_dir = std::filesystem::absolute(tessera::util::make_temp_dir()).string();
    set_temp_dir(run_dir);

    int result = run_object_store_tests(argc, argv);

    if (std::getenv("TESSERA_KEEP_TEST_FILES")) {
        std::cerr << "Test files kept in " << run_dir << "\n";
    }
    else {
        try {
            tessera::util::try_remove_dir_recursive(run_dir);
        }
        catch (const std::exception& e) {
            std::cerr << "Could not remove " << run_dir << ": " << e.what() << "\n";
        }
    }
#ifdef __EMSCRIPTEN__
    // Returning would leave the page running for as long as a timer or a socket is open
    std::cout.flush();
    emscripten_force_exit(result);
#endif
    return result;
}
