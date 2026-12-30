#include <tessera/db.hpp>
#include <tessera/disable_sync_to_disk.hpp>
#include <tessera/history.hpp>
#include "../fuzz_group.hpp"
#include "../util/test_path.hpp"

using namespace tessera;
using namespace tessera::util;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* Data, size_t Size);

// This function is the entry point for libfuzzer, main is auto-generated
int LLVMFuzzerTestOneInput(const uint8_t* Data, size_t Size)
{
    if (Size == 0) {
        return 0;
    }
    tessera::test_util::DatabasePathInfo test_context{"libfuzzer_test"};
    SHARED_GROUP_TEST_PATH(path);
    disable_sync_to_disk();
    std::string contents(reinterpret_cast<const char*>(Data), Size);
    parse_and_apply_instructions(contents, path, nullptr);
    return 0; // Non-zero return values are reserved for future use.
}
