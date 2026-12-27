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
    u32 branch = 0;      // the first possible check is in the function with this marker
    u32 notIn = 0;       // none is in this one
};

int main(int argc, char **argv) {
    if (argc < 3)
        return 2;
    bool weak = argc > 3;
    bool asks = string(argv[2]) == "asks";
    IsaSet has = findCpu("windows10")->has;
    vector<Want> want;
    if (asks)
        want = {{1, "avx_direct", Result::NoCheck},
                {2, "avx_checked", Result::CheckFound},
                {3, "avx_table", Result::Undecided, false, 0, 21},
                {4, "avx_pointer", Result::CheckFound},
                {5, "avx_late", Result::NoCheck, true},
                {6, "avx_switch", Result::CheckFound},
                {7, "avx_bits", Result::CheckFound},
                {10, "start value", Result::NoCheck},
                {11, "avx_mode", Result::Undecided, false, 20}};
    else
        want = {{1, "avx_direct", Result::NoCheck},
                {3, "avx_table", Result::NoCheck},
                {8, "avx_unread", Result::NoCheck}, // wrong, a known gap: this code can never run
                {9, "avx_option", Result::NoCheck}, // wrong as well: no code sets the option that picks it
                {10, "start value", Result::NoCheck}};
    FileReport r = checkFile(argv[1], "test", has, true);
    Analysis a;
    a.allow = has;
    std::ifstream in(argv[1], std::ios::binary);
    if (!a.image.load({std::istreambuf_iterator<char>(in), {}}))
        return 2;
    a.run();
    int bad = 0;
    auto marked = [&](u32 rva, u32 id) {
        auto it = a.indexOf.find(rva);
        if (it != a.indexOf.end())
            for (auto &b : a.functions[it->second].blocks)
                for (auto &x : b.code)
                    if (u32(x.iv) == 0x5afe0000u + id && x.mw)
                        return true;
        return false;
    };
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
                                bool first = !d.maybe.empty() && marked(d.maybe[0].function, w.branch);
                                bool wrong = false;
                                for (auto &m : d.maybe)
                                    wrong |= w.notIn && marked(m.function, w.notIn);
                                if ((w.branch && !first) || wrong) {
                                    printf("%s: the wrong branch is named\n", w.name);
                                    bad = 1;
                                }
                            }
        if (!found) {
            bool there = false;
            for (auto &f : a.functions)
                there |= marked(f.a, w.id);
            printf("%s: not in the results%s\n", w.name, there ? ", no newer instruction in it" : "");
            bad = 1;
        }
    }
    // the three uses behind a check in work() have a check each, and the report has to name the right one
    std::map<u32, u32> checks;
    for (auto &d : r.findings)
        for (u32 id : {2, 6, 7})
            if (asks && d.result == Result::CheckFound && marked(d.rva, id) &&
                !checks.emplace(d.check, id).second) {
                printf("%u: the check of another function is named\n", id);
                bad = 1;
            }
    if (r.verdict != Verdict::Alarm || !(r.noCheck >> AVX & 1)) {
        printf("the file has to raise an alarm for AVX\n");
        bad = 1;
    }
    FileReport newer = checkFile(argv[1], "test", findCpu("haswell")->has, true);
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
