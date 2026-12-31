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
    p(0x58 + 32, u32(0x1000)); // section alignment
    return f;
}

// the end of a function came from whatever was in memory before
static u32 endInUsedMemory() {
    void *(*volatile fill)(void *, int, size_t) = memset;
    void *(*volatile get)(size_t) = [](size_t n) { return operator new(n); };
    void *place = get(sizeof(Fn));
    fill(place, 0x55, sizeof(Fn));
    Fn *f = new (place) Fn;
    volatile u32 *end = &f->b;
    const u32 is = *end;
    delete f;
    return is;
}

int main() {
    CHECK(endInUsedMemory() == 0);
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
    CHECK(!i.load({}) && i.kind == Image::Kind::Broken);
    i = {};
    CHECK(!i.load({'M', 'Z'}) && i.kind == Image::Kind::Broken);
    i = {};
    CHECK(!i.load(vector<u8>(5000)) && i.kind == Image::Kind::Broken);
    i = {};
    CHECK(!i.load({'#', '!', '/', 'b', 'i', 'n'}) && i.kind == Image::Kind::NotPe);
    const string pointer = "version https://git-lfs.github.com/spec/v1\noid sha256:0\nsize 1\n";
    i = {};
    CHECK(!i.load({pointer.begin(), pointer.end()}) && i.kind == Image::Kind::Broken);
    // cut off in front of its header, which stands at 0x40; an old DOS program has no such header
    auto front = pe(0x8664, 0x20b);
    front[0x18] = 0x40;
    front.resize(0x42);
    i = {};
    CHECK(!i.load(front) && i.kind == Image::Kind::Broken);
    front[0x18] = 0x1e;
    i = {};
    CHECK(!i.load(front) && i.kind == Image::Kind::NotPe);
    // a Windows program whose header is lost, and one with the header of 16-bit Windows
    auto lost = pe(0x8664, 0x20b);
    const string mode = "This program cannot be run in DOS mode.";
    const string borland = "This program must be run under Win32\r\n$7"; // Delphi
    std::copy(mode.begin(), mode.end(), lost.begin() + 0x200);
    lost[0x40] = 0;
    i = {};
    CHECK(!i.load(lost) && i.kind == Image::Kind::Broken);
    std::copy(borland.begin(), borland.end(), lost.begin() + 0x200);
    i = {};
    CHECK(!i.load(lost) && i.kind == Image::Kind::Broken);
    lost[0x40] = 'N';
    lost[0x41] = 'E';
    i = {};
    CHECK(!i.load(lost) && i.kind == Image::Kind::NotPe);
    auto one = [](u16 machine, u16 magic) { // with one empty section
        auto f = pe(machine, magic);
        f[0x46] = 1;
        const u32 size = 512, at = 0x1000;
        memcpy(&f[0x148 + 8], &size, 4);
        memcpy(&f[0x148 + 12], &at, 4);
        return f;
    };
    i = {};
    CHECK(i.load(one(0x14c, 0x10b)) && i.kind == Image::Kind::X86 && i.step == 4);
    i = {};
    CHECK(!i.load(pe(0xaa64, 0x20b)) && i.kind == Image::Kind::Arm64);
    i = {};
    CHECK(i.load(one(0x8664, 0x20b)) && i.s.size() == 1 && !i.at(0x1000, 1) && !i.exec(0x1000));
    i = {};
    CHECK(!i.load(pe(0x8664, 0x20b)) && i.kind == Image::Kind::Broken); // without a section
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

    // an export that another library has: its address leads to the name of that library, and that is no code
    exports.resize(1024 + 8192, 'a');
    word(0x58 + 116, 8192);
    word(0x148 + 8, 8192);
    word(0x148 + 16, 8192);
    for (int k : {20, 24})
        word(1024 + k, 1);
    word(1024 + 0x40, 0x1080);
    memcpy(&exports[1024 + 0x80], "ucrtbase.abort", 15);
    std::ofstream("exports.exe", std::ios::binary).write((const char *)exports.data(), exports.size());
    r = checkFile("exports.exe", "x", 0);
    CHECK(r.functions == 0 && r.verdict == Verdict::Nothing);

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
    // The unpacker of VMProtect is in the last section, the program itself arrives later in a section that
    // has no content and cannot be written. The empty one of a debug build can.
    for (auto [flags, verdict] : {std::pair{code, Verdict::NotChecked}, {writable, Verdict::Nothing}}) {
        auto later = two(flags, 512, 512, code);
        for (auto [o, v] : {std::pair{0x58 + 16, 0x2000}, {0x148 + 8, 0x1000}, {0x148 + 16, 0}})
            memcpy(&later[o], &v, 4);
        CHECK(check(later).verdict == verdict);
    }
    // Other packers keep the compressed program in front of the start-up code, in a section with room to
    // unpack
    auto squeezed = two(constant, 512, 512, code);
    const u32 room = 0x1000, behind = 0x2000;
    memcpy(&squeezed[0x58 + 16], &behind, 4);
    CHECK(check(squeezed).verdict == Verdict::Nothing);
    for (u32 k = 0; k < 512; k++)
        squeezed[1024 + k] = u8(k * 167); // every value equally often
    CHECK(check(squeezed).verdict == Verdict::Nothing);
    memcpy(&squeezed[0x148 + 8], &room, 4);
    CHECK(check(squeezed).why.find("packed") == 0);
    // A driver starts in a section behind its data, and the data can be a table for AES with room for
    // variables after it. Its code lies in front of both and is not compressed.
    auto driver = [&](u8 step) {
        auto f = two(code, 512, 512, code);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        f[0x46] = 3;
        f.resize(2560, 0xc3);
        for (u32 k = 0; k < 512; k++)
            f[1536 + k] = u8(k * 167), f[1024 + k] = u8(k * step + 0xc3);
        w(0x58 + 16, 0x3000);
        w(0x170 + 8, 0x1000);
        w(0x170 + 36, 0xc0000040);
        w(0x198 + 8, 512);
        w(0x198 + 12, 0x3000);
        w(0x198 + 16, 512);
        w(0x198 + 20, 2048);
        w(0x198 + 36, code);
        return check(f);
    };
    CHECK(driver(0).verdict == Verdict::Nothing && driver(167).why.find("packed") == 0);
    // the debug information of a program, split off into a file of its own: the code section has no content
    auto split = two(code, 512, 512, constant);
    memset(&split[0x148 + 16], 0, 8);
    CHECK(check(split).verdict == Verdict::NotChecked && check(split).why.find("debug") == 0);
    // a library without start-up code, and a file that has nothing but its symbols behind the headers
    auto still = split, symbols = split;
    memset(&still[0x58 + 16], 0, 4);
    CHECK(check(still).why.find("debug") == 0);
    memset(&symbols[0x170 + 16], 0, 8);
    symbols[0x4c] = symbols[0x50] = 1; // where the symbols are, and how many
    CHECK(check(symbols).why.find("debug") == 0);
    symbols[0x148 + 17] = symbols[0x170 + 17] = 2; // sizes without a place in the file, from GNU strip
    CHECK(check(symbols).why.find("debug") == 0);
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
    // a file that ends too early is damaged, unless only the padding behind the last section is missing
    plain.resize(2040);
    CHECK(check(plain).verdict == Verdict::Broken);
    memcpy(&plain[0x170 + 8], "\x00\x01\0\0", 4);
    CHECK(check(plain).verdict == Verdict::Nothing);
    plain.resize(1100);
    CHECK(check(plain).verdict == Verdict::Broken && Image::contentEnd(plain) == 2048);
    // cut off in its signature, which stands behind everything else
    auto signature = two(code, 512, 512, constant);
    memcpy(&signature[0x58 + 112 + 32], "\x00\x08\0\0\x64\0\0\0", 8);
    signature.resize(2048 + 50);
    CHECK(check(signature).verdict == Verdict::Broken);
    signature.resize(2048 + 100);
    CHECK(check(signature).verdict == Verdict::Nothing);
    // strip takes the signature away and leaves its address in the header, right behind the program or
    // farther away when the program got shorter
    for (u8 page : {8, 10}) {
        signature[0x58 + 112 + 33] = page;
        signature.resize(2048);
        CHECK(check(signature).verdict == Verdict::Nothing);
    }
    signature.resize(2048 + 100); // something stands behind the program, but its end and the signature do not
    CHECK(check(signature).verdict == Verdict::Broken);
    // the same with symbols that strip has left: two of them, 18 bytes each, and an empty table of long names
    const u32 names = 4;
    signature[0x4d] = 8, signature[0x50] = 2;
    memcpy(&signature[2048 + 36], &names, 4);
    for (auto [bytes, verdict] : {std::pair{40, Verdict::Nothing},
                                  {512, Verdict::Nothing},
                                  {39, Verdict::Broken},
                                  {100, Verdict::Broken}}) {
        signature.resize(2048 + bytes);
        CHECK(check(signature).verdict == verdict);
    }
    // a .NET library for every processor type has x86 in its header
    auto net = pe(0x14c, 0x10b);
    auto set = [&](size_t o, u32 v) { memcpy(&net[o], &v, 4); };
    net[0x46] = 1;
    net.resize(1536);
    set(0x58 + 92, 16);
    set(0x58 + 96 + 112, 0x1000);
    for (auto [o, v] : {std::pair{8, 512}, {12, 0x1000}, {16, 512}, {20, 1024}, {36, 0x60000020}})
        set(0x148 + o, v);
    CHECK(check(net).why.find("--x86") != string::npos);
    set(1024 + 16, 1);
    CHECK(check(net).verdict == Verdict::NotChecked && check(net).why.find(".NET") == 0);

    // headers that contradict each other: a start outside of every section, a gap between the sections, an
    // import table that lies nowhere
    for (auto [o, v] : {std::pair{0x58 + 16, 0x5000}, {0x170 + 12, 0x3000}, {0x58 + 112 + 8, 0x5000}}) {
        auto odd = two(code, 512, 512, constant);
        memcpy(&odd[o], &v, 4);
        const u32 size = 40;
        memcpy(&odd[0x58 + 112 + 12], &size, 4);
        CHECK(check(odd).verdict == Verdict::Broken);
    }
    // the firmware of a PC does not mind the gap, and one section may reach into the next
    auto firmware = two(code, 512, 512, constant);
    firmware[0x58 + 68] = 10;
    const u32 away = 0x3000, second = 0x1100, half = 0x100;
    memcpy(&firmware[0x170 + 12], &away, 4);
    CHECK(check(firmware).verdict == Verdict::Nothing);
    memcpy(&firmware[0x170 + 12], &second, 4);
    memcpy(&firmware[0x148 + 8], &half, 4); // the rest of its 512 bytes is padding
    for (u32 first : {0x1000u, 0x1100u}) {
        i = {};
        CHECK(i.load(firmware) && i.at(first, 1) && i.at(second, 1) == i.f.data() + 1536);
    }
    // a relocation table that points at nothing, as in some installers
    auto table = two(code, 0x8000, 512, constant);
    const u32 nothing = 0x5000, extent = 2312;
    memcpy(&table[0x58 + 112 + 40], &nothing, 4);
    memcpy(&table[0x58 + 112 + 44], &extent, 4);
    CHECK(check(table).verdict == Verdict::Nothing);
    // 32-bit code runs in a section that is not marked for code
    auto data = pe(0x14c, 0x10b);
    data[0x46] = 1;
    data.resize(1536);
    for (auto [o, v] : {std::pair{0x58 + 16, 0x1000u},
                        {0x58 + 28, 0x400000u},
                        {0x58 + 56, 0x2000u},
                        {0x148 + 8, 512u},
                        {0x148 + 12, 0x1000u},
                        {0x148 + 16, 512u},
                        {0x148 + 20, 1024u},
                        {0x148 + 36, 0xc0000040u}})
        memcpy(&data[o], &v, 4);
    const u8 wide[] = {0xc5, 0xfd, 0xef, 0xc0, 0xc3}; // vpxor ymm0, ymm0, ymm0
    std::copy(std::begin(wide), std::end(wide), data.begin() + 1024);
    std::ofstream("data.exe", std::ios::binary).write((const char *)data.data(), data.size());
    CHECK(checkFile("data.exe", "x", 0, true).verdict == Verdict::Alarm);

    // Zeros in the place of code or tables. The unwind table has two functions of 64 bytes.
    auto hollow = [&](size_t from, size_t bytes) {
        auto f = two(code, 512, 512, constant);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x58 + 112 + 24, 0x2000);
        w(0x58 + 112 + 28, 24);
        std::fill(f.begin() + 1536, f.end(), u8(0));
        for (u32 k : {0u, 1u})
            w(1536 + 12 * k, 0x1000 + 64 * k), w(1540 + 12 * k, 0x1040 + 64 * k), w(1544 + 12 * k, 0x2100);
        f[1536 + 0x100] = 1; // unwind information
        std::fill(f.begin() + from, f.begin() + from + bytes, u8(0));
        return check(f).verdict;
    };
    CHECK(hollow(0, 0) == Verdict::Nothing && hollow(1024 + 14, 50) == Verdict::Nothing);
    CHECK(hollow(1024, 50) == Verdict::Broken); // no function starts with zeros
    CHECK(hollow(1024 + 64, 64) == Verdict::Broken && hollow(1536, 24) == Verdict::Broken);
    // LLVM has a table with 1,489 zeros in the middle of a function
    auto wideTable = [&](u32 zeros) {
        auto f = two(code, 512, 512, constant);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x148 + 8, 0x2000);
        w(0x148 + 16, 0x2000);
        w(0x148 + 20, 2048);
        w(0x170 + 12, 0x3000);
        w(0x58 + 112 + 24, 0x3000);
        w(0x58 + 112 + 28, 12);
        std::fill(f.begin() + 1536, f.end(), u8(0));
        w(1536, 0x1000), w(1540, 0x3000), w(1544, 0x3100);
        f[1536 + 0x100] = 1;
        f.resize(2048 + 0x2000, 0xc3);
        std::fill_n(f.begin() + 2048 + 100, zeros, u8(0));
        return check(f).verdict;
    };
    CHECK(wideTable(1489) == Verdict::Nothing && wideTable(5000) == Verdict::Broken);
    // GNU ld can leave entries for functions that are not in the file. A few of them are no damage.
    auto stray = [&](u32 good, u32 wrong) {
        auto f = two(code, 512, 512, constant);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x58 + 112 + 24, 0x2000);
        w(0x58 + 112 + 28, 12 * (good + wrong));
        std::fill(f.begin() + 1536, f.end(), u8(0));
        for (u32 k = 0; k < good + wrong; k++) {
            const u32 from = k < good ? 0x1000 + 16 * k : 0x5000000 + 16 * k;
            w(1536 + 12 * k, from), w(1540 + 12 * k, from + 16), w(1544 + 12 * k, 0x2180);
        }
        f[1536 + 0x180] = 1;
        return check(f).verdict;
    };
    CHECK(stray(20, 2) == Verdict::Nothing && stray(2, 20) == Verdict::Broken);
    // the share of the code that was read counts every byte once, although entries overlap
    auto listed = [&](std::initializer_list<std::pair<u32, u32>> entries, std::initializer_list<u8> bytes) {
        auto f = two(code, 512, 512, constant);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x58 + 112 + 24, 0x2000);
        w(0x58 + 112 + 28, u32(12 * entries.size()));
        std::fill(f.begin() + 1024, f.begin() + 1536, u8(0x90));
        std::copy(bytes.begin(), bytes.end(), f.begin() + 1024);
        f[1024 + 0x7f] = 0xc3;
        std::fill(f.begin() + 1536, f.end(), u8(0));
        size_t o = 1536;
        for (auto [from, to] : entries)
            w(o, from), w(o + 4, to), w(o + 8, 0x2180), o += 12;
        f[1536 + 0x180] = 1;
        return check(f);
    };
    r = listed({{0x1000, 0x1080}}, {});
    CHECK(r.decoded == 100 && r.remarks.empty());
    r = listed({{0x1000, 0x1040}, {0x1000, 0x1080}, {0x1010, 0x1080}}, {});
    CHECK(r.decoded == 100 && r.remarks.empty());
    r = listed({{0x1000, 0x1080}}, {0xc3}); // returns at once, and nothing leads to the rest
    CHECK(r.decoded < 1 && r.remarks.size() == 1);
    // without an unwind table the code sections count, except for padding
    auto bare = [&](u32 filled, u8 first, u32 entry = 0,
                    u32 back = 6000) { // ENTRY: end of the only one in an unwind table
        auto f = two(code, 512, 512, constant);
        std::fill(f.begin() + 1536, f.end(), u8(0));
        const u32 table[] = {0x3000, 12}, only[] = {0x1000, entry, 0x3100};
        if (entry) {
            memcpy(&f[0x58 + 112 + 24], table, sizeof table);
            memcpy(&f[1536], only, sizeof only);
            f[1536 + 0x100] = 1;
        }
        for (auto [o, v] : {std::pair{0x148 + 8, 0x1000u}, {0x148 + 16, 0x2000u}, {0x148 + 20, 2048u}})
            memcpy(&f[o], &v, 4);
        f[0x149 + 8] = 0x20; // 0x2000 bytes, and the next section behind them
        f[0x171 + 12] = 0x30;
        f.resize(2048 + 0x2000, 0xcc);
        std::fill_n(f.begin() + 2048, filled, u8(0x50)); // PUSH RAX
        if (f[2048] = first; first == 0xe8) {            // CALL behind the RET that follows
            const u8 rest[] = {1, 0, 0, 0, 0xc3};
            std::copy(std::begin(rest), std::end(rest), f.begin() + 2049);
        }
        f[2048 + std::min(filled, back) - 1] = 0xc3;
        return check(f);
    };
    r = bare(6000, 0x50);
    CHECK(r.verdict == Verdict::Nothing && r.decoded == 100 && r.remarks.empty() && !r.listed);
    r = bare(6000, 0xc3); // returns at once, as older Go programs jump to a place that is hard to find
    CHECK(r.verdict == Verdict::NotChecked && r.why.find("no unwind table") == 0);
    CHECK(bare(200, 0xc3).verdict == Verdict::Nothing);
    // a table that leaves out most of the code, as for hand-written assembly, must not look like all of it
    r = bare(6000, 0xc3, 0x1001);
    CHECK(r.verdict == Verdict::NotChecked && r.why.find("unwind table") != string::npos);
    CHECK(bare(6000, 0xe8, 0x1006).decoded > 99.9); // calls the rest
    r = bare(6000, 0xe8, 0x1006, 3000);
    CHECK(r.verdict == Verdict::Nothing && r.decoded > 49 && r.decoded < 51);
    CHECK(r.remarks.size() == 1 && r.table && !r.listed);
    // GCC moves the rare parts of its functions to another place, and each jump into such a part reads the
    // rest of it again. In a file with an unwind table that is no reason to give up early.
    auto parts = [&](u32 bulk) {
        const u32 jumps = 1000, rare = 2000, bytes = bulk + 6 * jumps + 1 + rare, second = 0x1000 + bytes;
        const u32 raw = (bytes + 0xfff) / 0x1000 * 0x1000, table = 0x1000 + raw, at = 1024 + raw;
        auto f = two(code, 512, 512, constant);
        f.resize(at + 512);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x148 + 8, raw), w(0x148 + 16, raw), w(0x170 + 12, table), w(0x170 + 20, at);
        w(0x58 + 56, table + 0x1000);
        for (u32 k = 0; k < bulk; k++) // MOV EAX, 0 again and again, RET
            f[1024 + k] = k % 5 ? 0 : 0xb8;
        f[1024 + bulk - 1] = 0xc3;
        for (u32 k = 0; k < jumps; k++) { // JZ into the rare part
            const u32 o = 1024 + bulk + 6 * k;
            f[o] = 0x0f, f[o + 1] = 0x84;
            w(o + 2, 6 * (jumps - k - 1) + 1 + k);
        }
        f[1024 + bulk + 6 * jumps] = 0xc3;
        std::fill_n(f.begin() + 1024 + bulk + 6 * jumps + 1, rare, u8(0x50));
        f[1024 + bytes - 1] = 0xc3;
        w(0x58 + 112 + 24, table), w(0x58 + 112 + 28, 36);
        std::fill(f.begin() + at, f.end(), u8(0));
        const u32 ends[] = {0x1000, 0x1000 + bulk, second - rare, second};
        for (u32 k = 0; k < 3; k++)
            w(at + 12 * k, ends[k]), w(at + 12 * k + 4, ends[k + 1]), w(at + 12 * k + 8, table + 0x100);
        f[at + 0x100] = 1;
        return check(f);
    };
    CHECK(parts(1000001).verdict == Verdict::Nothing);
    CHECK(parts(1).why.find("told apart") != string::npos && parts(1).why.find("no unwind") == string::npos);
    // 60,000 functions that each have a jump table of their own
    auto jumpTables = [&] {
        const u32 count = 60000, raw = (21 * count + 0xfff) / 0x1000 * 0x1000, table = 0x1000 + raw;
        auto f = two(code, 512, 512, constant);
        f.resize(1024 + raw);
        std::fill(f.begin() + 1024, f.end(), u8(0xc3));
        f.resize(1024 + raw + 4 * count);
        auto w = [&](size_t o, u32 v) { memcpy(&f[o], &v, 4); };
        w(0x148 + 8, raw), w(0x148 + 16, raw), w(0x170 + 12, table), w(0x170 + 20, 1024 + raw);
        w(0x170 + 8, 4 * count), w(0x170 + 16, 4 * count), w(0x58 + 56, table + 4 * count);
        for (u32 k = 0; k < count; k++) {
            // CALL the next one; LEA RCX, [table]; MOVSXD RAX, [RCX+RAX*4]; ADD RAX, RCX; JMP RAX
            const u8 body[] = {0xe8, 16,   0,    0,    0,    0x48, 0x8d, 0x0d, 0,    0,   0,
                               0,    0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xc8, 0xff, 0xe0};
            std::copy(std::begin(body), std::end(body), f.begin() + 1024 + 21 * k);
            w(1024 + 21 * k + 8, raw + 4 * k - 21 * k - 12);
        }
        return check(f);
    };
    start = std::chrono::steady_clock::now();
    r = jumpTables();
    CHECK(r.functions == 60001 && r.unresolved == 60000 && r.decoded > 99);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    // instructions of APX, which the decoder does not know: ADD R16, RCX and a PUSH2
    for (auto &apx :
         {std::initializer_list<u8>{0xd5, 0x18, 0x01, 0xc8}, {0x62, 0xf4, 0x7c, 0x18, 0xff, 0xf0}}) {
        r = listed({{0x1000, 0x1080}}, apx);
        CHECK(r.verdict == Verdict::Undecided && r.findings.empty());
    }
    CHECK(listed({{0x1000, 0x1080}}, {0x06}).verdict == Verdict::Nothing); // some other nonsense
    // the first bytes of APX in a jump table that was read past its end: behind LOOP, as in Python 3.12, and
    // in the middle of a JMP
    CHECK(listed({{0x1000, 0x1080}}, {0xe2, 0x21, 0x01, 0x00, 0xd5, 0x18, 0x01, 0xc8}).verdict ==
          Verdict::Nothing);
    CHECK(listed({{0x1000, 0x1080}}, {0x74, 0x01, 0xe9, 0x62, 0xfc, 0xff, 0xff}).verdict == Verdict::Nothing);

    // 64 functions in a table call the same one. The report has to show the way through the last of them, and
    // not through whichever one the compiler's hash table has at the end.
    auto ways = two(code, 1536, 1536, constant);
    ways.resize(8192);
    auto dword = [&](size_t o, u32 v) { memcpy(&ways[o], &v, 4); };
    dword(0x148 + 8, 4096);
    dword(0x148 + 16, 4096);
    dword(0x170 + 20, 5120);
    dword(0x58 + 112 + 40, 0x2400); // relocations
    dword(0x58 + 112 + 44, 8 + 2 * 64);
    const u8 start_[] = {0x48, 0x8b, 0x05, 0xf9, 0x0f, 0, 0, 0xff, 0xd0, 0xc3}; // call the first in the table
    std::copy(std::begin(start_), std::end(start_), ways.begin() + 1024);
    std::fill(ways.begin() + 5120, ways.end(), u8(0));
    dword(5120 + 0x400, 0x2000);
    dword(5120 + 0x404, 8 + 2 * 64);
    for (u32 k = 0; k < 64; k++) {
        const u32 from = 0x100 + 16 * k;
        ways[1024 + from] = 0xe8;
        dword(1024 + from + 1, 0x800 - from - 5);
        ways[1024 + from + 5] = 0xc3;
        dword(5120 + 8 * k, 0x1000 + from);
        dword(5120 + 8 * k + 4, 1);
        const u16 entry = u16(0xa000 | 8 * k);
        memcpy(&ways[5120 + 0x408 + 2 * k], &entry, 2);
    }
    const u8 newer[] = {0xc5, 0xfd, 0xef, 0xc0, 0xc3}; // vpxor ymm0, ymm0, ymm0
    std::copy(std::begin(newer), std::end(newer), ways.begin() + 1024 + 0x800);
    r = check(ways);
    CHECK(r.verdict == Verdict::Alarm && r.findings.size() == 1);
    CHECK(r.findings[0].path == (vector<string>{"1000", "table 2000", "14f0", "1800"}));
    CHECK(r.remarks.empty());
    const string message =
        "This program can only be run on AMD64 processors with v3 microarchitecture support.";
    std::copy(message.begin(), message.end(), ways.begin() + 5120 + 0xa00);
    r = check(ways);
    CHECK(r.verdict == Verdict::Alarm && r.remarks.size() == 1);
    std::fill(ways.begin() + 5120, ways.begin() + 5120 + 512, u8(0)); // the table is gone
    CHECK(check(ways).verdict == Verdict::Broken);
    CHECK(printable("a\n\x1b[1m\xc3\xa9") == "a??[1m\xc3\xa9");
    // broken or overlong UTF-8, a control character with two bytes, half a pair, too large
    CHECK(printable("\xab \xc3 \xc0\xaf \xc2\x9b") == "? ? ?? ??");
    CHECK(printable("\xed\xa0\x80 \xe2\x82") == "??? ??" && printable("\xf4\x90\x80\x80") == "????");
    CHECK(printable("a##[error]b") == "a##?error]b" && printable("#[a] [#") == "#[a] [#");
    CHECK(printable("\xe2\x82\xac \xf0\x9f\x98\x80") == "\xe2\x82\xac \xf0\x9f\x98\x80");

    if (!bad)
        puts("ok");
    return bad;
}
