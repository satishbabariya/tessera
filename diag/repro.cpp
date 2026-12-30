#include <algorithm>
#include <cstdio>
#include <cstddef>
#include <vector>
// it: what Changeset::iterator is
struct It {
    std::vector<int>::iterator inner; std::size_t pos;
    bool operator<(const It& o) const { return inner == o.inner ? pos < o.pos : inner < o.inner; }
    bool operator>=(const It& o) const { return inner == o.inner ? pos >= o.pos : inner > o.inner; }
};
struct Range { It begin, end; };
__declspec(noinline) void merge(std::vector<Range>& r)
{
    auto it = r.begin();
    while (it + 1 != r.end()) {
        auto next = it + 1;
        if (it->end >= next->begin) {
            it->end = std::max(it->end, next->end);
            next = r.erase(next);
            it = next - 1;
        }
        else ++it;
    }
}
int main()
{
    std::vector<int> v(8);
    auto at = [&](int i) { return It{v.begin() + i, 0}; };
    std::vector<Range> r{{at(0), at(1)}, {at(1), at(2)}};
    merge(r);
    std::printf("ranges %d, end %d (expected 1, 2)\n", int(r.size()), int(r[0].end.inner - v.begin()));
}
