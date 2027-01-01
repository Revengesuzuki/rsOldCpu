// What "rsoldcpu run" makes of the answers of a processor, and which places it finds in a program
#include "pretend.hpp"
#include "report.hpp"
#include <cstdio>

static int bad = 0;
#define CHECK(x)                                                                                             \
    if (!(x))                                                                                                \
    printf("line %d: %s\n", __LINE__, #x), bad = 1

int main(int argc, char **argv) {
    struct Bit {
        Isa isa;
        u32 leaf, part;
        int word, bit;
    };
    const Bit bits[] = {
        {SSE3, 1, 0, 2, 0},          {PCLMUL, 1, 0, 2, 1},         {SSSE3, 1, 0, 2, 9},
        {FMA, 1, 0, 2, 12},          {CX16, 1, 0, 2, 13},          {SSE41, 1, 0, 2, 19},
        {SSE42, 1, 0, 2, 20},        {MOVBE, 1, 0, 2, 22},         {POPCNT, 1, 0, 2, 23},
        {AES, 1, 0, 2, 25},          {AVX, 1, 0, 2, 28},           {F16C, 1, 0, 2, 29},
        {RDRAND, 1, 0, 2, 30},       {BMI1, 7, 0, 1, 3},           {AVX2, 7, 0, 1, 5},
        {BMI2, 7, 0, 1, 8},          {AVX512, 7, 0, 1, 16},        {RDSEED, 7, 0, 1, 18},
        {ADX, 7, 0, 1, 19},          {SHA, 7, 0, 1, 29},           {AVX512, 7, 0, 1, 31},
        {GFNI, 7, 0, 2, 8},          {VAES, 7, 0, 2, 9},           {VPCLMUL, 7, 0, 2, 10},
        {AVXVNNI, 7, 1, 0, 4},       {LZCNT, 0x80000001, 0, 2, 5}, {SSE4A, 0x80000001, 0, 2, 6},
        {XOP, 0x80000001, 0, 2, 11}, {XOP, 0x80000001, 0, 2, 16},  {AVX, 13, 0, 0, 2},
        {AVX512, 13, 0, 0, 5}};
    auto ask = [](const Answers &a, u32 leaf, u32 part, int word, u32 real) {
        u32 r[4] = {real, real, real, real};
        a.cpuid(leaf, part, r);
        return r[word];
    };
    for (auto &c : cpus())
        for (u32 maker : {0x756e6547u, 0x68747541u}) {
            const Answers a{c.has, maker};
            for (auto &b : bits) {
                CHECK((ask(a, b.leaf, b.part, b.word, ~0u) >> b.bit & 1) == (c.has >> b.isa & 1));
                CHECK(!(ask(a, b.leaf, b.part, b.word, 0) >> b.bit & 1) ||
                      b.leaf == 13); // this computer lacks it
            }
            CHECK(ask(a, 1, 0, 3, 0x178bfbff) == 0x178bfbff); // what every 64-bit processor has
            CHECK(ask(a, 0, 0, 1, maker) == maker);
            CHECK(!(ask(a, 7, 0, 1, ~0u) & (1u << 4 | 1u << 11 | 1u << 14 | 1u << 24))); // TSX, MPX, CLWB
            CHECK(!ask(a, 0x1e, 0, 1, ~0u) && !ask(a, 0x24, 0, 1, ~0u) &&
                  !(ask(a, 7, 0, 3, ~0u) >> 24 & 1)); // tiles
            CHECK(a.state(0x600e7) == (c.has >> AVX512 & 1 ? 0xe7u : c.has >> AVX & 1 ? 7u : 3u));
            CHECK(a.feature(40) == int(c.has >> AVX2 & 1) && a.feature(39) == int(c.has >> AVX & 1));
            CHECK(a.feature(10) == -1);
            // XSAVE is in every processor with AVX, and in Goldmont and Tremont
            const bool saves =
                c.has >> AVX & 1 || string(c.name) == "goldmont" || string(c.name) == "tremont";
            CHECK((ask(a, 1, 0, 2, ~0u) >> 26 & 3) == (saves ? 3u : 0u) && a.feature(17) == int(saves));
        }

    if (argc > 1) { // asks.cpp and fast.cpp
        const Module m(Place(std::filesystem::path(argv[1])), "asks.exe", findCpu("nehalem")->has, {});
        size_t count[3]{};
        for (auto &[rva, stop] : m.stops) {
            const u8 *p = m.image.at(rva, 2);
            CHECK(p);
            count[stop.kind]++;
            if (p && stop.kind == Stop::Cpuid)
                CHECK(p[0] == 0x0f && p[1] == 0xa2 && stop.length == 2);
        }
        CHECK(count[Stop::Newer] > 20 && count[Stop::Cpuid] >= 2 && m.why.empty());
        const Module same(Place(std::filesystem::path(argv[1])), "asks.exe", findCpu("haswell")->has, {});
        for (auto &[rva, stop] : same.stops)
            CHECK(stop.kind != Stop::Newer);
    }
    const Module none(Place(std::filesystem::path("nowhere.dll")), "nowhere.dll", 0, {});
    CHECK(none.stops.empty() && none.why == "cannot be read" && none.function(5) == "0");
    return bad;
}
