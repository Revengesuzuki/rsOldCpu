// Tables, damaged input and the file headers
#include "report.hpp"
#include <cstdio>
#include <fstream>

static int bad = 0;
#define CHECK(x)                                                                                             \
    if (!(x))                                                                                                \
    printf("line %d: %s\n", __LINE__, #x), bad = 1

static vector<u8> pe(u16 machine, u16 magic) {
    vector<u8> f(1024);
    auto p = [&](size_t o, auto v) { memcpy(&f[o], &v, sizeof v); };
    p(0, u16(0x5a4d));
    p(0x3c, u32(0x40));
    p(0x40, u32(0x4550));
    p(0x44, machine);
    p(0x54, u16(240));
    p(0x58, magic);
    return f;
}

int main() {
    // each processor has what its older relative had, except where a maker dropped something
    auto has = [](const char *n) { return findCpu(n)->has; };
    for (auto [older, newer] : {std::pair{"core2", "penryn"},
                                {"penryn", "nehalem"},
                                {"nehalem", "sandybridge"},
                                {"sandybridge", "haswell"},
                                {"haswell", "skylake"},
                                {"skylake", "icelake"},
                                {"silvermont", "goldmont"},
                                {"k10", "bobcat"},
                                {"bobcat", "jaguar"},
                                {"bulldozer", "piledriver"},
                                {"piledriver", "excavator"},
                                {"zen", "zen3"},
                                {"x86-64", "x86-64-v2"},
                                {"x86-64-v2", "x86-64-v3"},
                                {"x86-64-v3", "x86-64-v4"},
                                {"x86-64-v3", "haswell"},
                                {"x86-64-v4", "icelake"},
                                {"x86-64-v4", "zen4"}})
        CHECK(!(has(older) & ~has(newer)));
    CHECK(!(has("nehalem") >> AVX & 1));
    CHECK(!(has("jaguar") >> BMI2 & 1));
    CHECK(!(has("zen") >> XOP & 1));
    CHECK(!(has("alderlake") >> AVX512 & 1));
    CHECK(!findCpu("pentium"));
    CHECK(isaNames(1u << SSE41 | 1u << AVXVNNI) == "SSE4.1, AVX-VNNI");

    Image i;
    CHECK(!i.load({}) && i.kind == Image::Kind::NotPe);
    CHECK(!Image().load(pe(0x14c, 0x10b)));
    i = {};
    CHECK(!i.load(pe(0x14c, 0x10b)) && i.kind == Image::Kind::X86);
    i = {};
    CHECK(!i.load(pe(0xaa64, 0x20b)) && i.kind == Image::Kind::Arm64);
    i = {};
    CHECK(i.load(pe(0x8664, 0x20b)) && i.s.empty() && !i.at(0, 1) && !i.exec(0));
    i = {};
    auto cut = pe(0x8664, 0x20b);
    cut.resize(0x60);
    CHECK(!i.load(cut) && i.kind == Image::Kind::Broken);

    CHECK(namedAfterCpu("codec-haswell.dll") && namedAfterCpu("x/avx2/a.dll") && namedAfterCpu("lib_v3.dll"));
    CHECK(!namedAfterCpu("driver_v31.dll") && !namedAfterCpu("codec.dll"));

    CHECK(checkFile("does-not-exist.dll", "x", 0).verdict == Verdict::Broken);
    // No unwind table, and every instruction calls the next one: thousands of functions that all reach to the
    // end. The analysis has to give up before the memory runs out.
    auto chain = pe(0x8664, 0x20b);
    auto put = [&](size_t o, u32 v) { memcpy(&chain[o], &v, 4); };
    chain[0x46] = 1;
    put(0x68, 0x1000);
    put(0x148 + 8, 100000);
    put(0x148 + 12, 0x1000);
    put(0x148 + 16, 100000);
    put(0x148 + 20, 1024);
    put(0x148 + 36, 0x60000020);
    for (int k = 0; k < 20000; k++)
        chain.insert(chain.end(), {0xe8, 0, 0, 0, 0});
    std::ofstream("chain.exe", std::ios::binary).write((const char *)chain.data(), chain.size());
    FileReport r = checkFile("chain.exe", "x", 0);
    CHECK(r.verdict == Verdict::NotChecked && !r.why.empty());

    if (!bad)
        puts("ok");
    return bad;
}
