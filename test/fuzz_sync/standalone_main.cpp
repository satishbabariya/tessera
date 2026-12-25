// Runs a fuzz target without libFuzzer, so that the targets are compiled by
// every build and their seeds and any crashing input can be replayed anywhere.
//
//   <target>                      run every seed
//   <target> --write-seeds DIR    write the seeds, as a corpus for libFuzzer
//   <target> --mutate N [SEED]    run N random mutations of the seeds
//   <target> FILE...              run each file
//
// --mutate knows nothing about coverage. It is for machines without libFuzzer,
// not a replacement for it. The input about to run is kept in
// $TMPDIR/<target>.last, so that is the one that crashed.

#include "fuzz_target.hpp"

#include <tessera/util/file.hpp>

#include <cstring>
#include <fstream>
#include <iterator>
#include <random>

namespace {

void run(const std::string& input)
{
    LLVMFuzzerTestOneInput(reinterpret_cast<const uint8_t*>(input.data()), input.size());
}

void mutate(std::string& s, const std::vector<std::string>& seeds, std::mt19937_64& rng)
{
    auto below = [&](size_t n) {
        return n ? size_t(rng() % n) : 0;
    };
    constexpr unsigned char interesting[] = {0, 1, 2, 0x3f, 0x40, 0x7f, 0x80, 0xc0, 0xff};
    for (size_t n = 1 + below(4); n > 0 && !s.empty(); --n) {
        size_t at = below(s.size());
        switch (below(7)) {
            case 0:
                s[at] = char(s[at] ^ (1 << below(8)));
                break;
            case 1:
                s[at] = char(rng());
                break;
            case 2:
                s[at] = char(interesting[below(std::size(interesting))]);
                break;
            case 3:
                s[at] = char(s[at] + int(below(9)) - 4);
                break;
            case 4:
                s.insert(at, s.substr(below(s.size()), 1 + below(16)));
                break;
            case 5:
                s.erase(at, 1 + below(8));
                break;
            case 6: {
                const std::string& other = seeds[below(seeds.size())];
                size_t from = below(other.size());
                s.replace(at, below(16), other.substr(from, 1 + below(32)));
                break;
            }
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    std::string mode = argc > 1 ? argv[1] : "";
    if (mode.rfind("--", 0) != 0 && argc > 1) {
        for (int i = 1; i < argc; ++i) {
            std::ifstream in(argv[i], std::ios::binary);
            if (!in) {
                std::fprintf(stderr, "cannot read %s\n", argv[i]);
                return 2;
            }
            run({std::istreambuf_iterator<char>(in), {}});
        }
        std::printf("%d inputs handled\n", argc - 1);
        return 0;
    }

    std::vector<std::string> seeds = fuzz_seeds();
    if (mode == "--write-seeds" && argc == 3) {
        tessera::util::try_make_dir(argv[2]);
        for (size_t i = 0; i < seeds.size(); ++i) {
            std::ofstream out(tessera::util::File::resolve(std::to_string(i), argv[2]), std::ios::binary);
            out.write(seeds[i].data(), std::streamsize(seeds[i].size()));
            if (!out.flush()) {
                std::fprintf(stderr, "cannot write to %s\n", argv[2]);
                return 2;
            }
        }
        std::printf("%zu seeds written\n", seeds.size());
        return 0;
    }
    if (mode == "--mutate" && (argc == 3 || argc == 4)) {
        std::mt19937_64 rng(argc == 4 ? std::strtoull(argv[3], nullptr, 10) : std::random_device{}());
        const char* tmp = std::getenv("TMPDIR");
        std::string name = std::string(argv[0]);
        name = name.substr(name.find_last_of("/\\") + 1) + ".last";
        std::string last = tessera::util::File::resolve(name, tmp ? tmp : "/tmp");
        size_t count = std::strtoull(argv[2], nullptr, 10);
        for (size_t i = 0; i < count; ++i) {
            std::string input = seeds[rng() % seeds.size()];
            mutate(input, seeds, rng);
            std::ofstream(last, std::ios::binary | std::ios::trunc) << input;
            run(input);
        }
        std::printf("%zu mutations handled\n", count);
        return 0;
    }
    if (argc > 1) {
        std::fprintf(stderr, "usage: %s [--write-seeds DIR | --mutate N [SEED] | FILE...]\n", argv[0]);
        return 2;
    }
    for (const std::string& seed : seeds)
        run(seed);
    std::printf("%zu seeds handled\n", seeds.size());
    return 0;
}
