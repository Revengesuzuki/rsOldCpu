// known FILE asks|silent [weak]: the answers for the test programs in fixture/ are known.
// weak: "undecided" is accepted too, for compilers whose code hides some of the answers. A wrong answer never
// is.
#include "report.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

struct Want {
    u32 id;
    const char *name;
    Result result;
    bool either = false; // "undecided" is fine as well
};

int main(int argc, char **argv) {
    if (argc < 3)
        return 2;
    bool weak = argc > 3;
    bool asks = string(argv[2]) == "asks";
    IsaSet has = findCpu("windows10")->has;
    vector<Want> want;
    if (asks)
        want = {{1, "avx_direct", Result::NoCheck},     {2, "avx_checked", Result::CheckFound},
                {3, "avx_table", Result::Undecided},    {4, "avx_pointer", Result::CheckFound},
                {5, "avx_late", Result::NoCheck, true}, {6, "avx_switch", Result::CheckFound},
                {7, "avx_bits", Result::CheckFound},    {10, "start value", Result::NoCheck}};
    else
        want = {{1, "avx_direct", Result::NoCheck},
                {3, "avx_table", Result::NoCheck},
                {8, "avx_unread", Result::NoCheck}, // wrong, a known gap: this code can never run
                {9, "avx_option", Result::NoCheck}, // wrong as well: no code sets the option that picks it
                {10, "start value", Result::NoCheck}};
    FileReport r = checkFile(argv[1], "test", has);
    Analysis a;
    a.allow = has;
    std::ifstream in(argv[1], std::ios::binary);
    if (!a.image.load({std::istreambuf_iterator<char>(in), {}}))
        return 2;
    a.run();
    int bad = 0;
    for (auto &w : want) {
        bool found = false;
        for (auto &f : a.functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    if (u32(x.iv) == 0x5afe0000u + w.id && x.mw)
                        for (auto &d : r.findings)
                            if (d.rva == f.a) {
                                found = true;
                                if (d.result != w.result &&
                                    !((weak || w.either) && d.result == Result::Undecided)) {
                                    printf("%s: want '%s', got '%s'\n", w.name, resultName(w.result),
                                           resultName(d.result));
                                    bad = 1;
                                }
                            }
        if (!found) {
            printf("%s: not in the results\n", w.name);
            bad = 1;
        }
    }
    if (r.verdict != Verdict::Alarm || !(r.noCheck >> AVX & 1)) {
        printf("the file has to raise an alarm for AVX\n");
        bad = 1;
    }
    FileReport newer = checkFile(argv[1], "test", findCpu("haswell")->has);
    if (newer.verdict != Verdict::Nothing) {
        printf("nothing in it is newer than Haswell\n");
        bad = 1;
    }
    // damaged copies must not crash it
    std::srand(1);
    vector<u8> bytes = a.image.f;
    for (int k = 0; k < 40; k++) {
        auto copy = bytes;
        for (int z = 0; z < 30; z++)
            copy[size_t(std::rand()) * 7919 % (k % 2 ? 1024 : copy.size())] = u8(std::rand());
        if (k % 5 == 0)
            copy.resize(copy.size() / (2 + k));
        Analysis c;
        c.allow = has;
        if (c.image.load(std::move(copy)))
            c.run();
    }
    if (!bad)
        printf("%zu known answers\n", want.size());
    return bad;
}
