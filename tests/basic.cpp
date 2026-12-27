// Tables, damaged input and the file headers
#include "report.hpp"
#include <algorithm>
#include <array>
#include <chrono>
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
    i = {};
    CHECK(i.load(pe(0x14c, 0x10b)) && i.kind == Image::Kind::X86 && i.step == 4);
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
    CHECK(namedAfterCpu("bmi2/a.dll") && namedAfterCpu("a-bmi.dll") && namedAfterCpu("app_zen3.exe"));
    CHECK(!namedAfterCpu("submit.exe") && !namedAfterCpu("Frozen3.dll") && !namedAfterCpu("sapphire.dll"));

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

    // an export table that claims four billion entries
    auto exports = pe(0x8664, 0x20b);
    exports[0x46] = 1;
    exports.resize(1536);
    auto word = [&](size_t o, u32 v) { memcpy(&exports[o], &v, 4); };
    word(0x58 + 108, 16);
    word(0x58 + 112, 0x1000);
    word(0x148 + 8, 512);
    word(0x148 + 12, 0x1000);
    word(0x148 + 16, 512);
    word(0x148 + 20, 1024);
    word(0x148 + 36, 0x60000020);
    for (int k : {20, 24})
        word(1024 + k, 0xffffffff);
    for (int k : {28, 32, 36})
        word(1024 + k, 0x1040);
    std::ofstream("exports.exe", std::ios::binary).write((const char *)exports.data(), exports.size());
    auto start = std::chrono::steady_clock::now();
    CHECK(checkFile("exports.exe", "x", 0).verdict == Verdict::Nothing);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));

    // one section with the entry point in it, a second one behind it
    auto two = [&](u32 flags, u32 size2, u32 raw2, u32 flags2) {
        auto f = pe(0x8664, 0x20b);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        f[0x46] = 2;
        f.resize(2048, 0xcc);
        f[1024] = 0xc3;
        w(0x58 + 16, 0x1000);
        w(0x58 + 28, 1); // image base 0x100000000
        w(0x58 + 56, 0x10000);
        w(0x58 + 108, 16);
        for (auto [o, va, size, raw, at, fl] :
             {std::array<u32, 6>{0x148, 0x1000, 512, 512, 1024, flags},
              std::array<u32, 6>{0x170, 0x2000, size2, raw2, 1536, flags2}}) {
            w(o + 8, size);
            w(o + 12, va);
            w(o + 16, raw);
            w(o + 20, at);
            w(o + 36, fl);
        }
        return f;
    };
    auto check = [&](const vector<u8> &f, u64 behind = 0) {
        std::ofstream out("made.exe", std::ios::binary);
        out.write((const char *)f.data(), f.size());
        if (behind) {
            out.seekp((std::streamoff)(f.size() + behind));
            out.put(0);
        }
        out.close();
        return checkFile("made.exe", "x", 0);
    };
    constexpr u32 code = 0x60000020, writable = 0xe0000020, constant = 0x40000040;
    CHECK(check(two(code, 512, 512, constant)).verdict == Verdict::Nothing);
    // Packed: the start-up code is in a writable section and fills an empty one. The empty section of a debug
    // build is no reason to skip the file.
    CHECK(check(two(writable, 0x8000, 0, writable)).verdict == Verdict::NotChecked);
    CHECK(check(two(code, 0x8000, 0, writable)).verdict == Verdict::Nothing);
    // ARM64EC says x64 in its header and has a pointer in its load configuration that x64 files leave empty
    auto hybrid = two(code, 512, 512, constant);
    auto at = [&](size_t o, u32 v) { memcpy(&hybrid[o], &v, 4); };
    std::fill(hybrid.begin() + 1536, hybrid.end(), u8(0));
    at(0x58 + 112 + 80, 0x2000);
    at(1536, 0x140);
    CHECK(check(hybrid).verdict == Verdict::Nothing);
    at(1536 + 200, 0x2100);
    at(1536 + 204, 1);
    CHECK(check(hybrid).verdict == Verdict::NotChecked);
    // what an installer carries behind its program is not read
    auto plain = two(code, 512, 512, constant);
    CHECK(Image::contentEnd(plain) == 2048 && Image::contentEnd({}) == 0);
    CHECK(check(plain, 20 << 20).verdict == Verdict::Nothing);
    plain.resize(1100);
    CHECK(check(plain).verdict == Verdict::Nothing);
    CHECK(printable("a\n\x1b[1m\xc3\xa9") == "a??[1m\xc3\xa9");

    if (!bad)
        puts("ok");
    return bad;
}
