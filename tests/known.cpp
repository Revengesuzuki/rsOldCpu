// known FILE asks|silent [weak|lines]: the answers for the test programs in fixture/ are known.
// weak: "undecided" is accepted too, for compilers whose code hides some of the answers. A wrong answer never
// is. lines: there is a .pdb file with the lines of the sources.
#include "report.hpp"
#include <algorithm>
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

static vector<u8> bytesOf(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

static int otherPdb(const std::filesystem::path &program, IsaSet has) {
    namespace fs = std::filesystem;
    const fs::path folder = "changed", pdb = fs::path(program).replace_extension(".pdb");
    fs::create_directories(folder / "elsewhere");
    const fs::path copy = folder / program.filename(), changed = folder / pdb.filename();
    fs::copy_file(program, copy, fs::copy_options::overwrite_existing);
    auto says = [&](const string &text, const fs::path &where = {}) {
        for (auto &m : checkFile(copy, "test", has, true, where).remarks)
            if (m.find(text) != string::npos)
                return true;
        return false;
    };
    const vector<u8> bytes = bytesOf(pdb);
    auto write = [&](const vector<u8> &b) {
        std::ofstream(changed, std::ios::binary).write((const char *)b.data(), (std::streamsize)b.size());
    };
    int bad = 0;
    auto want = [&](bool good, const char *what) {
        if (!good)
            printf("%s\n", what), bad = 1;
    };
    fs::remove(changed);
    want(says("next to it"), "a missing .pdb file is not named");
    fs::copy_file(pdb, folder / "elsewhere" / pdb.filename(), fs::copy_options::overwrite_existing);
    want(!says("next to it", folder / "elsewhere"), "the other folder is not used");
    // the number of the build is in the program and in the .pdb file
    Image image;
    image.load(bytesOf(program));
    const u8 mark[] = {'R', 'S', 'D', 'S'};
    auto id = std::search(image.f.begin(), image.f.end(), mark, mark + 4) + 4;
    auto other = bytes;
    bool there = false; // the linker can leave older copies of it in the file
    for (auto at = other.begin(); (at = std::search(at, other.end(), id, id + 16)) != other.end(); at++)
        *(at + 15) ^= 1, there = true;
    want(there, "no number of the build");
    write(other);
    want(says("another build"), "the .pdb file of another build is used");
    write(bytes);
    auto odd = image.f; // no text, and on Windows no name of a file
    odd[size_t(id - image.f.begin()) + 20] = 0xff;
    std::ofstream(copy, std::ios::binary).write((const char *)odd.data(), (std::streamsize)odd.size());
    want(checkFile(copy, "test", has, true).verdict == Verdict::Alarm && !says("next to it"),
         "a name that is no text");
    fs::copy_file(program, copy, fs::copy_options::overwrite_existing);
    for (int k = 0; k < 60; k++) {
        auto b = bytes;
        for (int z = 0; z < 40; z++)
            b[size_t(std::rand()) * 7919 % (k % 3 ? b.size() : 4096)] = u8(std::rand());
        if (k % 5 == 0)
            b.resize(b.size() / (1 + k));
        write(b);
        want(checkFile(copy, "test", has, true).verdict == Verdict::Alarm,
             "a damaged .pdb file changes a result");
    }
    return bad;
}

int main(int argc, char **argv) {
    if (argc < 3)
        return 2;
    bool weak = argc > 3 && string(argv[3]) == "weak", lines = argc > 3 && string(argv[3]) == "lines";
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
                                const Origin &o = d.origin;
                                if ((w.id != 10 && d.name.find(w.name) == string::npos) ||
                                    (o.source.empty() ? o.object : o.source).rfind("fast", 0) ||
                                    (lines && w.id != 10 && (o.source != "fast.cpp" || !o.line))) {
                                    printf("%s: named '%s' from '%s' '%s' line %u\n", w.name, d.name.c_str(),
                                           o.object.c_str(), o.source.c_str(), o.line);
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
    if (lines) // the same with the .pdb file: no crash, and a file of another build is not used
        bad |= otherPdb(argv[1], has);
    if (!bad)
        printf("%zu known answers\n", want.size());
    return bad;
}
