#ifndef TESSERA_TEST_FUZZ_TARGET_HPP
#define TESSERA_TEST_FUZZ_TARGET_HPP

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

/// Runs one input. Returning means the input was handled; crashing, or letting
/// an exception escape, is a finding.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

/// Valid inputs to start from, generated rather than checked in so that they
/// cannot fall behind the format they are written in.
std::vector<std::string> fuzz_seeds();

/// Checks the fuzz target itself, in every configuration.
#define FUZZ_REQUIRE(cond)                                                                                           \
    do {                                                                                                             \
        if (!(cond)) {                                                                                               \
            std::fprintf(stderr, "%s:%d: fuzz target is broken: %s\n", __FILE__, __LINE__, #cond);                   \
            std::abort();                                                                                            \
        }                                                                                                            \
    } while (false)

#endif // TESSERA_TEST_FUZZ_TARGET_HPP
