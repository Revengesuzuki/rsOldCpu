// Files made to keep the program busy: small, and with an older version each of them took minutes or
// gigabytes when it was a little larger than here
#include "pretend.hpp"
#include "report.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int bad = 0;
#define CHECK(x)                                                                                             \
    if (!(x))                                                                                                \
    printf("line %d: %s\n", __LINE__, #x), bad = 1

using Data = vector<u8>;
constexpr u32 code = 0x60000020, constant = 0x40000040, writable = 0xc0000040, first = 0x1000;
constexpr u64 base = 0x140000000;

static u32 page(u32 n) {
    return (n + 0xfff) & ~0xfffu;
}

static void put(Data &f, u32 v) {
    for (int k = 0; k < 4; k++)
        f.push_back(u8(v >> 8 * k));
}

static void put(Data &f, std::initializer_list<int> bytes) {
    for (int b : bytes)
        f.push_back(u8(b));
}

struct Part {
    u32 at, flags;
    const Data *bytes; // parts with the same bytes share them in the file
};

// A program that starts at 0x1000, with directory entries as {number, address, size}
static Data program(const vector<Part> &parts, const vector<std::array<u32, 3>> &tables, bool x86 = false) {
    const u32 optional = x86 ? 224 : 240, front = (0x58 + optional + 40 * (u32)parts.size() + 511) & ~511u;
    Data f(front);
    auto word = [&](size_t o, u32 v, int n = 4) { memcpy(&f[o], &v, n); };
    word(0, 0x5a4d, 2);
    word(0x3c, 0x40);
    word(0x40, 0x4550);
    word(0x44, x86 ? 0x14c : 0x8664, 2);
    word(0x46, (u32)parts.size(), 2);
    word(0x54, optional, 2);
    word(0x58, x86 ? 0x10b : 0x20b, 2);
    word(0x58 + 16, first);
    if (x86)
        word(0x58 + 28, 0x400000);
    else
        memcpy(&f[0x58 + 24], &base, 8);
    word(0x58 + 32, 0x1000);
    word(0x58 + 56, page(parts.back().at + (u32)parts.back().bytes->size()));
    const u32 list = 0x58 + (x86 ? 96 : 112);
    word(list - 4, 16);
    for (auto &t : tables) {
        word(list + 8 * t[0], t[1]);
        word(list + 8 * t[0] + 4, t[2]);
    }
    const Data *last = nullptr;
    u32 place = 0;
    for (size_t k = 0; k < parts.size(); k++) {
        auto &p = parts[k];
        if (p.bytes != last) {
            place = (u32)f.size();
            f.insert(f.end(), p.bytes->begin(), p.bytes->end());
            f.resize((f.size() + 511) & ~size_t(511));
        }
        last = p.bytes;
        const u32 h = 0x58 + optional + 40 * (u32)k, size = (u32)p.bytes->size();
        word(h + 8, size);
        word(h + 12, p.at);
        word(h + 16, (size + 511) & ~511u);
        word(h + 20, place);
        word(h + 36, p.flags);
    }
    return f;
}

// The same with an unwind table that has these functions
static Data listed(vector<Part> parts, const vector<std::pair<u32, u32>> &functions,
                   vector<std::array<u32, 3>> tables = {}) {
    const u32 at = page(parts.back().at + (u32)parts.back().bytes->size()), size = 12 * (u32)functions.size();
    Data unwind;
    for (auto &[from, to] : functions) {
        put(unwind, from);
        put(unwind, to);
        put(unwind, at + size);
    }
    put(unwind, 1);
    parts.push_back({at, constant, &unwind});
    tables.push_back({3, at, size});
    return program(parts, tables);
}

static double seconds = 0;
static FileReport check(const Data &f, bool x86 = false) {
    std::ofstream("made.exe", std::ios::binary).write((const char *)f.data(), (std::streamsize)f.size());
    const auto start = std::chrono::steady_clock::now();
    FileReport r = checkFile("made.exe", "x", 0, x86);
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return r;
}

// Files for the test "old_many"
static int writeMany(const string &folder) {
    const Data c{0x31, 0xc0, 0xc3};
    const Data f = program({{first, code, &c}}, {});
    std::filesystem::create_directories(folder);
    for (int k = 0; k < 8000; k++)
        std::ofstream(folder + "/a_library_with_a_long_name_" + std::to_string(k) + ".dll", std::ios::binary)
            .write((const char *)f.data(), (std::streamsize)f.size());
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1)
        return writeMany(argv[1]);
    const std::initializer_list<int> avx = {0xc5, 0xfc, 0x28, 0xc1}; // vmovaps ymm0, ymm1

    { // 87,000 entries of the unwind table, and each one names all of the code behind it
        Data c;
        while (c.size() < 1 << 20)
            put(c, {0x31, 0xc0});
        put(c, {0xc3});
        vector<std::pair<u32, u32>> all;
        for (u32 k = 0; k < 87000; k++)
            all.push_back({first + k, first + (u32)c.size()});
        CHECK(check(listed({{first, code, &c}}, all)).verdict == Verdict::Nothing);
        CHECK(seconds < 10);
    }
    { // 100 sections that show the same 64 KB of the file
        Data c;
        while (c.size() < 1 << 16)
            put(c, {0x31, 0xc0});
        c.back() = 0xc3;
        vector<Part> parts;
        vector<std::pair<u32, u32>> all;
        for (u32 k = 0; k < 100; k++) {
            const u32 at = first + k * (1 << 16);
            parts.push_back({at, code, &c});
            all.push_back({at, at + (1 << 16)});
        }
        CHECK(check(listed(parts, all)).why.find("overlap too much") != string::npos);
    }
    { // 6,000 jumps that share a table with 2,000 entries
        const u32 step = 28, count = 6000, table = first + page(step * count + 16);
        Data c, t;
        for (u32 k = 0; k < count; k++) {
            put(c, {0x48, 0x8d, 0x15}); // lea rdx, [table]
            put(c, table - (first + step * k + 7));
            put(c, {0x81, 0xf9}); // cmp ecx, 1999
            put(c, 1999);
            put(c, {0x0f, 0x87, 9, 0, 0, 0});       // ja next
            put(c, {0x48, 0x63, 0x04, 0x8a});       // movsxd rax, [rdx + rcx * 4]
            put(c, {0x48, 0x01, 0xd0, 0xff, 0xe0}); // add rax, rdx; jmp rax
        }
        put(c, {0xc3});
        for (u32 k = 0; k < 2000; k++)
            put(t, first + step * (k * 7919 % count) - table);
        auto r = check(listed({{first, code, &c}, {table, constant, &t}}, {{first, first + (u32)c.size()}}));
        CHECK(r.verdict == Verdict::NotChecked);
    }
    { // 3,000 functions with AVX, each called by the one in front of it
        Data c;
        for (int k = 0; k < 3000; k++) {
            put(c, avx);
            if (k < 2999)
                put(c, {0xe8, 6, 0, 0, 0}); // call the next one
            put(c, {0xc3, 0x90, 0x90, 0x90, 0x90, 0x90});
        }
        auto r = check(program({{first, code, &c}}, {}));
        CHECK(r.verdict == Verdict::Alarm && r.findings.size() == 3000);
        size_t longest = 0;
        for (auto &d : r.findings)
            longest = std::max(longest, d.path.size());
        CHECK(longest > 100 && longest < 300);
    }
    { // 20,000 calls with a list of 24,000 initialisers
        const u32 calls = 20000, step = 19, count = 24000, target = first + step * calls;
        const u32 data = first + page(step * calls + 16), relocations = data + page(8 * count);
        Data c, d(8), r;
        for (u32 k = 0; k < calls; k++) {
            const u32 at = first + step * k;
            put(c, {0x48, 0x8d, 0x0d}); // lea rcx, [first]
            put(c, data - (at + 7));
            put(c, {0x48, 0x8d, 0x15}); // lea rdx, [last]
            put(c, data + 8 * (count - k % 100) - (at + 14));
            put(c, {0xe8});
            put(c, target - (at + 19));
        }
        put(c, {0xc3, 0xc3});
        for (u32 k = 1; k < count; k++) {
            put(d, u32(base) + target);
            put(d, u32(base >> 32));
        }
        for (u32 at = 0; at < d.size(); at += 0x1000) {
            put(r, data + at);
            put(r, 8 + 2 * 512);
            for (u32 k = 0; k < 512; k++) {
                const bool there = at + 8 * k && at + 8 * k < d.size();
                put(r, {there ? int(8 * k & 0xff) : 0, there ? int(0xa0 | 8 * k >> 8) : 0});
            }
        }
        const vector<Part> parts{{first, code, &c}, {data, writable, &d}, {relocations, constant, &r}};
        auto report = check(listed(parts, {{first, target}}, {{5, relocations, (u32)r.size()}}));
        CHECK(report.verdict == Verdict::Nothing);
        CHECK(seconds < 5);
    }
    { // CPU information in 60,000 places on the stack, and 60,000 calls that get an address there
        const u32 count = 60000, target = first + 9 + count * 7 + count * 13 + 1;
        Data c{0x48, 0x81, 0xec, 0, 0, 0x10, 0, 0x0f, 0xa2}; // sub rsp, 0x100000; cpuid
        for (u32 k = 0; k < count; k++) {
            put(c, {0x89, 0x84, 0x24}); // mov [rsp + 4 * k], eax
            put(c, 4 * k);
        }
        for (u32 k = 0; k < count; k++) {
            put(c, {0x48, 0x8d, 0x8c, 0x24}); // lea rcx, [rsp + 4 * k]
            put(c, 4 * k);
            put(c, {0xe8});
            put(c, target - (first + (u32)c.size() + 4));
        }
        put(c, {0xc3, 0x8b, 0x01, 0xc3});
        CHECK(check(listed({{first, code, &c}}, {{first, target}, {target, target + 3}})).verdict ==
              Verdict::Nothing);
        CHECK(seconds < 10);
    }
    { // 100,000 calls of IsProcessorFeaturePresent(23) in one block
        const u32 count = 100000, data = first + page(11 * count + 1);
        Data c, d;
        for (u32 k = 0; k < count; k++) {
            put(c, {0xb9, 23, 0, 0, 0, 0xff, 0x15});
            put(c, data + 40 - (first + 11 * k + 11));
        }
        put(c, {0xc3});
        for (u32 v : {data + 56, 0u, 0u, data + 100, data + 40, 0u, 0u, 0u, 0u, 0u, data + 72, 0u, 0u, 0u,
                      data + 72, 0u, 0u, 0u})
            put(d, v);
        for (char l : string("\0\0IsProcessorFeaturePresent\0KERNEL32.dll\0", 42))
            d.push_back(u8(l));
        auto r = check(listed({{first, code, &c}, {data, constant, &d}}, {{first, first + (u32)c.size()}},
                              {{1, data, 40}}));
        CHECK(r.verdict == Verdict::Nothing);
        CHECK(seconds < 10);
    }
    { // a function that writes CPU information to 4,000 places of its caller, and 30,000 calls of it
        const u32 count = 30000, target = first + 12 * count + 1, data = first + page(12 * count + 28004);
        Data c, d(8192);
        for (u32 k = 0; k < count; k++) {
            put(c, {0x4c, 0x8d, 0x05}); // lea r8, [data]
            put(c, data - (first + 12 * k + 7));
            put(c, {0xe8});
            put(c, target - (first + 12 * k + 12));
        }
        put(c, {0xc3, 0x0f, 0xa2});
        for (u32 k = 0; k < 4000; k++) {
            put(c, {0x41, 0x89, 0x80}); // mov [r8 + k], eax
            put(c, k);
        }
        put(c, {0xc3});
        auto r = check(listed({{first, code, &c}, {data, writable, &d}},
                              {{first, target}, {target, first + (u32)c.size()}}));
        CHECK(r.verdict == Verdict::NotChecked);
    }
    for (u32 distance : {0x80200000u, 0x7ff00000u}) { // CPU information goes 2 GB away from an argument
        Data c{0xe8, 1,    0,    0,    0,   0xc3,
               0x0f, 0xa2, 0x41, 0x89, 0x81}; // call; ret; cpuid; mov [r9 + distance], eax
        put(c, distance);
        put(c, {0xc3});
        CHECK(check(listed({{first, code, &c}}, {{first, first + 6}, {first + 6, first + (u32)c.size()}}))
                  .verdict == Verdict::Nothing);
    }
    { // 35,000 branches that may be a check, each in front of a call of the same function
        const u32 count = 35000, target = first + 13 * count + 1;
        Data c;
        for (u32 k = 0; k < count; k++) {
            put(c, {0xf7, 0xc7, 1, 0, 0, 0, 0x74, 5, 0xe8}); // test edi, 1; jz next; call target
            put(c, target - (first + 13 * k + 13));
        }
        put(c, {0xc3});
        put(c, avx);
        put(c, {0xc3, 0xcc, 0xcc, 0xcc, 0x0f, 0xa2, 0xc3}); // the last function asks about the CPU
        auto r = check(listed({{first, code, &c}}, {{first, target}, {target, target + 5}}));
        CHECK(r.verdict == Verdict::Undecided && r.remarks.size() == 1);
        CHECK(r.findings.size() == 1 && !r.findings[0].searched);
    }
    { // 26,000 sections, and code that reads one after the other
        const u32 count = 26000, reads = 300000, data = first + page(7 * reads + 1);
        Data c, d(256, 1);
        for (u32 k = 0; k < reads; k++) {
            put(c, {0x48, 0x8b, 0x05}); // mov rax, [section]
            put(c, data + 0x1000 * (k * 7919 % count) - (first + 7 * k + 7));
        }
        put(c, {0xc3});
        vector<Part> parts{{first, code, &c}};
        for (u32 k = 0; k < count; k++)
            parts.push_back({data + 0x1000 * k, constant, &d});
        CHECK(check(listed(parts, {{first, first + (u32)c.size()}})).verdict == Verdict::Nothing);
        CHECK(seconds < 4);
    }
    { // x86: 12,000 calls of a function with 14,000 blocks and no RET
        const u32 calls = 12000, target = first + 2 + 5 * calls + 1;
        Data c{0x0f, 0xa2};
        for (u32 k = 0; k < calls; k++) {
            put(c, {0xe8});
            put(c, target - (first + 2 + 5 * k + 5));
        }
        put(c, {0xc3});
        for (u32 k = 0; k < 14000; k++)
            put(c, {0x85, 0xc0, 0x74, 0}); // test eax, eax; jz next
        put(c, {0xff, 0xe0});
        CHECK(check(program({{first, code, &c}}, {}, true), true).verdict == Verdict::Nothing);
        CHECK(seconds < 2);
    }

    { // 40 functions with 30,000 instructions, 200,000 with one, and 40,000 sections without content
        const u32 large = 30000, count = 200000, sections = 40000;
        Data c;
        const Data empty(0x1000);
        for (u32 k = 0; k < 40 * large; k++)
            put(c, k % large == large - 1 ? std::initializer_list<int>{0xc3, 0xcc}
                                          : std::initializer_list<int>{0x31, 0xc0});
        const u32 small = first + (u32)c.size();
        c.resize(c.size() + count, 0xc3);
        const u32 table = first + page((u32)c.size());
        Data e;
        for (u32 v : {0u, 0u, 0u, 0u, 0u, count + 40, 0u, table + 40, table + 40, table + 40})
            put(e, v);
        for (u32 k = 0; k < 40; k++)
            put(e, first + 2 * large * k);
        for (u32 k = 0; k < count; k++)
            put(e, small + k);
        vector<Part> parts{{first, code, &c}, {table, constant, &e}};
        const u32 behind = table + page((u32)e.size());
        for (u32 k = 0; k < sections; k++)
            parts.push_back({behind + 0x1000 * k, constant, &empty});
        Data f = program(parts, {{0, table, 40}});
        for (u32 k = 2; k < sections + 2; k++)
            memset(&f[0x58 + 240 + 40 * k + 16], 0, 8); // size and place in the file
        CHECK(check(f).verdict == Verdict::Nothing);
        CHECK(seconds < 4);
    }
    { // 80,000 calls of a function in one block, and then a conditional jump there
        const u32 count = 80000, target = first + 5 * count + 7;
        Data c;
        for (u32 k = 0; k <= count; k++) {
            if (k < count)
                put(c, {0xe8});
            else
                put(c, {0x0f, 0x84});
            put(c, target - (first + (u32)c.size() + 4));
        }
        put(c, {0xc3});
        put(c, avx);
        put(c, {0xc3});
        auto r = check(listed({{first, code, &c}}, {{first, target}, {target, target + 5}}));
        CHECK(r.verdict == Verdict::Alarm && r.findings.size() == 1);
        CHECK(seconds < 4);
    }
    { // 200,000 functions with AVX, all called behind the same check
        const u32 count = 200000, target = first + 13 + 5 * count + 1;
        Data c{0x31, 0xc0, 0x0f, 0xa2, 0xf6, 0xc1, 1, 0x0f, 0x84}; // CPUID; test cl, 1; jz out
        put(c, 5 * count);
        vector<std::pair<u32, u32>> all{{first, target}};
        for (u32 k = 0; k < count; k++) {
            put(c, {0xe8});
            put(c, target + 5 * k - (first + (u32)c.size() + 4));
            all.push_back({target + 5 * k, target + 5 * k + 5});
        }
        put(c, {0xc3});
        for (u32 k = 0; k < count; k++) {
            put(c, avx);
            put(c, {0xc3});
        }
        auto r = check(listed({{first, code, &c}}, all));
        CHECK(r.verdict == Verdict::Checked && r.findings.size() == count);
        CHECK(seconds < 8);
    }
    { // CPU information goes from place to place on the stack, one step in each pass, and then come 20,000
      // calls that get the address of 128 such bytes
        const u32 count = 20000;
        Data c{0x48, 0x81, 0xec, 0, 0, 0x10, 0, 0x0f, 0xa2, 0x89, 0x84, 0x24}; // mov [rsp + 0x1000], eax
        put(c, 0x1000);
        for (u32 k = 0; k < 128; k++) {
            put(c, {0x88, 0x84, 0x24}); // mov [rsp + k], al
            put(c, k);
        }
        put(c,
            {0x48, 0x8d, 0x0c, 0x24, 0x48, 0x8d, 0x14, 0x24, 0x4c, 0x8d, 0x04, 0x24, 0x4c, 0x8d, 0x0c, 0x24});
        for (u32 k = 200; k > 0; k--) {
            put(c, {0x8b, 0x84, 0x24}); // mov eax, [place in front of it]
            put(c, 0x1000 + 8 * (k - 1));
            put(c, {0x89, 0x84, 0x24});
            put(c, 0x1000 + 8 * k);
        }
        const u32 target = first + (u32)c.size() + 5 * count + 1;
        for (u32 k = 0; k < count; k++) {
            put(c, {0xe8});
            put(c, target - (first + (u32)c.size() + 4));
        }
        put(c, {0xc3, 0xc3});
        auto r = check(listed({{first, code, &c}}, {{first, target}, {target, target + 1}}));
        CHECK(r.verdict == Verdict::NotChecked && r.why.find("CPU checks") != string::npos);
    }
    for (bool names : {true, false}) {
        // Functions with AVX at the end of a long way of calls: 6,000 behind 200 exports with a name of 299
        // letters, and 20,000 behind 10,000 other functions
        const u32 count = names ? 6000 : 20000, before = names ? 200 : 10000, exports = names ? before : 1;
        Data c{0x0f, 0xa2, 0xc3};
        vector<std::pair<u32, u32>> all{{first, first + 3}};
        for (u32 k = 0; k < before; k++) {
            all.push_back({first + 3 + 6 * k, first + 9 + 6 * k});
            put(c, {0xe8, 1, 0, 0, 0, 0xc3}); // call the next one
        }
        const u32 last = first + (u32)c.size(), target = last + 5 * count + 1;
        all.push_back({last, target});
        for (u32 k = 0; k < count; k++) {
            put(c, {0xe8});
            put(c, target + 5 * k - (first + (u32)c.size() + 4));
            all.push_back({target + 5 * k, target + 5 * k + 5});
        }
        put(c, {0xc3});
        for (u32 k = 0; k < count; k++) {
            put(c, avx);
            put(c, {0xc3});
        }
        const u32 table = first + page((u32)c.size()), text = table + 40 + 10 * exports;
        Data e;
        for (u32 v : {0u, 0u, 0u, 0u, 0u, exports, exports, table + 40, table + 40 + 4 * exports,
                      table + 40 + 8 * exports})
            put(e, v);
        for (u32 k = 0; k < exports; k++)
            put(e, first + 3 + 6 * k);
        for (u32 k = 0; k < exports; k++)
            put(e, text);
        for (u32 k = 0; k < exports; k++)
            put(e, {int(k & 255), int(k >> 8)});
        e.resize(e.size() + 299, 'a');
        put(e, {0});
        auto r = check(listed({{first, code, &c}, {table, constant, &e}}, all, {{0, table, 40}}));
        CHECK(r.verdict == Verdict::Undecided && r.findings.size() == count);
        u64 paths = 0;
        for (auto &d : r.findings)
            for (auto &p : d.path)
                paths += p.size();
        CHECK(paths < 250000000);
        CHECK(names || seconds < 10);
    }
    { // 100 MB of names of functions in sections that show the same 1 MB of the file
        const Data c(0xff000, 0xc3), same(1 << 20, 1);
        vector<Part> parts{{first, code, &c}};
        for (u32 k = 0; k < 100; k++)
            parts.push_back({0x100000 + (k << 20), constant, &same});
        CHECK(check(program(parts, {})).why.find("again and again") != string::npos);
    }
    { // a driver for the firmware with 26,000 sections, two of them at the same address
        const u32 count = 26000, reads = 100000, data = first + page(7 * reads + 1);
        Data c, d(256, 1);
        for (u32 k = 0; k < reads; k++) {
            put(c, {0x48, 0x8b, 0x05}); // mov rax, [section]
            put(c, data + 0x1000 * (k * 7919 % count) - (first + 7 * k + 7));
        }
        put(c, {0xc3});
        vector<Part> parts{{first, code, &c}, {data, constant, &d}};
        for (u32 k = 0; k < count; k++)
            parts.push_back({data + 0x1000 * k, constant, &d});
        Data f = listed(parts, {{first, first + (u32)c.size()}});
        f[0x58 + 68] = 11;
        CHECK(check(f).verdict == Verdict::Broken);
    }
    { // a table of relocations that claims 4 GB
        const Data c{0x31, 0xc0, 0xc3};
        Data r;
        put(r, first);
        put(r, 0xfffff000);
        CHECK(
            check(program({{first, code, &c}, {0x2000, constant, &r}}, {{5, 0x2000, 0xfffffff0}})).verdict ==
            Verdict::Nothing);
        CHECK(seconds < 1);
    }
    { // x86: 200,000 functions that nothing calls, and one address behind them
        const u32 count = 200000, place = first + 2 * count + 1, data = first + page(2 * count + 16);
        Data c, d(16, 1), r;
        for (u32 k = 0; k < count; k++)
            put(c, {0xc3, 0xcc});
        put(c, {0xa1}); // mov eax, [data]
        put(c, 0x400000 + data);
        put(c, {0xc3});
        put(r, place & ~0xfffu);
        put(r, 12);
        put(r, {int(place & 255), int(0x30 | (place >> 8 & 15)), 0, 0});
        const vector<Part> parts{{first, code, &c}, {data, writable, &d}, {data + 0x1000, constant, &r}};
        CHECK(check(program(parts, {{5, data + 0x1000, 12}}, true), true).verdict == Verdict::Nothing);
        CHECK(seconds < 3);
    }
    { // x86: 20,000 addresses between bytes that are no code
        const u32 count = 20000, data = first + page(16 * count + 1);
        Data c{0xc3}, d(16, 1), r;
        for (u32 k = 0; k < count; k++) {
            put(c, {0xf4, 0xf4, 0xf4, 0xf4});
            put(c, 0x400000 + data);
            put(c, {0xf4, 0xf4, 0xf4, 0xf4, 0xf4, 0xf4, 0xf4, 0xf4});
        }
        for (u32 at = 0; at < 16 * count; at += 0x1000) {
            put(r, first + at);
            put(r, 8 + 2 * 256);
            for (u32 k = 0; k < 256; k++) {
                const u32 o = 16 * k + 5;
                put(r, {at + o < c.size() ? int(o & 255) : 0, at + o < c.size() ? int(0x30 | o >> 8) : 0});
            }
        }
        const vector<Part> parts{{first, code, &c}, {data, writable, &d}, {data + 0x1000, constant, &r}};
        check(program(parts, {{5, data + 0x1000, (u32)r.size()}}, true), true);
        CHECK(seconds < 3);
    }
    { // x86: 30,000 jumps that name the same table with 30,000 places
        const u32 count = 30000, table = first + page(7 * count + 1), relocations = table + page(4 * count);
        Data c{0xc3}, t, r;
        vector<u32> places;
        for (u32 k = 0; k < count; k++) {
            put(c, {0xff, 0x24, 0x85}); // jmp [table + eax * 4]
            places.push_back(first + (u32)c.size());
            put(c, 0x400000 + table);
        }
        for (u32 k = 0; k < count; k++) {
            put(t, 0x400000 + first + 1 + 7 * k);
            places.push_back(table + 4 * k);
        }
        for (size_t k = 0; k < places.size();) {
            const u32 from = places[k] & ~0xfffu;
            Data entries;
            for (; k < places.size() && (places[k] & ~0xfffu) == from; k++)
                put(entries, {int(places[k] & 255), int(0x30 | (places[k] >> 8 & 15))});
            if (entries.size() & 2)
                put(entries, {0, 0});
            put(r, from);
            put(r, 8 + (u32)entries.size());
            r.insert(r.end(), entries.begin(), entries.end());
        }
        const vector<Part> parts{{first, code, &c}, {table, constant, &t}, {relocations, constant, &r}};
        check(program(parts, {{5, relocations, (u32)r.size()}}, true), true);
        CHECK(seconds < 3);
    }
    { // one block with 60,000 questions to Windows about the processor
        const u32 count = 60000, data = first + page(6 * count + 1);
        Data c, d(0x1000);
        for (u32 k = 0; k < count; k++) {
            put(c, {0xff, 0x15}); // call [IsProcessorFeaturePresent]
            put(c, data - (first + 6 * k + 6));
        }
        put(c, {0xc3});
        auto word = [&](size_t o, u32 v) { memcpy(&d[o], &v, 4); };
        word(0, data + 0x100);
        word(0x80 + 12, data + 0x200);
        word(0x80 + 16, data);
        strcpy((char *)&d[0x102], "IsProcessorFeaturePresent");
        strcpy((char *)&d[0x200], "KERNEL32.dll");
        check(listed({{first, code, &c}, {data, writable, &d}}, {{first, first + (u32)c.size()}},
                     {{1, data + 0x80, 40}}));
        CHECK(seconds < 5);
    }
    { // a loop with 20,000 calls that pass on what 128 places on the stack say about the processor
        const u32 count = 20000;
        Data c{0x48, 0x81, 0xec, 0, 0, 0x10, 0, 0x0f, 0xa2}; // sub rsp, 0x100000; cpuid
        auto call = [&](u32 to) {
            put(c, {0xe8});
            put(c, to - (first + (u32)c.size() + 4));
        };
        auto stack = [&](int op, u32 at) { // mov [rsp + at], eax and back, or AL
            put(c, {op, 0x84, 0x24});
            put(c, at);
        };
        for (u32 k = 0; k < 128; k++)
            stack(0x88, k);
        put(c, {0x4c, 0x8d, 0x04, 0x24, 0x4c, 0x8d, 0x0c, 0x24}); // lea r8, [rsp]; lea r9, [rsp]
        const u32 middle = first + (u32)c.size() + 6;
        call(middle);
        put(c, {0xc3, 0x0f, 0xa2});
        stack(0x89, 0x1000);
        const u32 loop = first + (u32)c.size(), steps = 200, last = loop + 5 * count + 6 + 14 * steps + 6;
        for (u32 k = 0; k < count; k++)
            call(last);
        put(c, {0x0f, 0x84}); // jz to the RET
        put(c, last - 1 - (first + (u32)c.size() + 4));
        for (u32 k = steps; k > 0; k--) { // each round moves it one place further
            stack(0x8b, 0x1000 + 8 * (k - 1));
            stack(0x89, 0x1000 + 8 * k);
        }
        put(c, {0xe9});
        put(c, loop - (first + (u32)c.size() + 4));
        put(c, {0xc3, 0xc3});
        check(listed({{first, code, &c}}, {{first, middle}, {middle, last}, {last, last + 1}}));
        CHECK(seconds < 5);
    }
    { // 50,000 functions that get four addresses of 128 such places: 1.2 GB
        const u32 count = 50000;
        Data c{0x48, 0x81, 0xec, 0, 0, 0x10, 0, 0x0f, 0xa2};
        for (u32 k = 0; k < 128; k++) {
            put(c, {0x88, 0x84, 0x24});
            put(c, k);
        }
        put(c,
            {0x48, 0x8d, 0x0c, 0x24, 0x48, 0x8d, 0x14, 0x24, 0x4c, 0x8d, 0x04, 0x24, 0x4c, 0x8d, 0x0c, 0x24});
        const u32 last = first + (u32)c.size() + 5 * count + 1;
        vector<std::pair<u32, u32>> all{{first, last}};
        for (u32 k = 0; k < count; k++) {
            put(c, {0xe8});
            put(c, last + k - (first + (u32)c.size() + 4));
            all.push_back({last + k, last + k + 1});
        }
        c.resize(c.size() + 1 + count, 0xc3);
        CHECK(check(listed({{first, code, &c}}, all)).why.find("takes too long") != string::npos);
        CHECK(seconds < 7);
    }
    for (bool gnu : {false, true}) { // 1,000 pointers in a list of start-up code, all into one function
        const u32 count = 100000, start = first + 24, data = first + page(2 * count + 25);
        const u32 pointers = 1000, relocations = data + page(8 * pointers + 24);
        Data c, d(8, u8(gnu ? 0xff : 0)), r;
        auto rel = [&](u32 to) { put(c, to - (first + (u32)c.size() + 4)); };
        put(c, {0x48, 0x8d, 0x0d}); // lea rcx, [list]; lea rdx, [its end]; call
        rel(data);
        put(c, {0x48, 0x8d, 0x15});
        rel(data + 8 * pointers + 8);
        put(c, {0xe8});
        rel(start - 1);
        put(c, {0xc3, 0xcc, 0xcc, 0xcc, 0xc3});
        for (u32 k = 0; k < count; k++)
            put(c, {0x31, 0xc0});
        put(c, {0xc3});
        for (u32 k = 0; k < pointers; k++) {
            put(d, u32(base) + start + 2 * k);
            put(d, u32(base >> 32));
        }
        d.resize(d.size() + 8);
        d.resize(d.size() + 8, 0xff);
        for (u32 from = 0; from < d.size(); from += 0x1000) {
            put(r, data + from);
            put(r, 8 + 2 * 512);
            for (u32 o = 0; o < 0x1000; o += 8) {
                const bool used = from + o >= 8 && from + o < 8 + 8 * pointers;
                put(r, {used ? int(o & 255) : 0, used ? int(0xa0 | o >> 8) : 0});
            }
        }
        auto report = check(listed({{first, code, &c}, {data, writable, &d}, {relocations, constant, &r}},
                                   {{first, start - 1}, {start - 1, start}, {start, first + (u32)c.size()}},
                                   {{5, relocations, (u32)r.size()}}));
        CHECK(report.why.find("overlap too much") != string::npos);
        CHECK(seconds < 4);
    }
    { // a section that says it lies 4 GB into the file: a file with a hole of that size was read into memory
        const Data c{0xc3};
        Data f = program({{first, code, &c}}, {});
        const u32 place = 0xfffffe00;
        memcpy(&f[0x58 + 240 + 20], &place, 4);
        CHECK(check(f).why.find("behind the 2 GB limit") != string::npos);
    }
    { // 1,000,000 imports with one name of 299 letters
        const Data c{0xc3};
        Data d(0x1000);
        const u32 data = first + 0x1000;
        auto word = [&](size_t o, u32 v) { memcpy(&d[o], &v, 4); };
        word(0, data + 0x1000);
        word(12, data + 0x100);
        word(16, data + 0x1000);
        strcpy((char *)&d[0x100], "other.dll");
        std::fill_n(&d[0x202], 299, u8('a'));
        for (u32 k = 0; k < 1000000; k++) {
            put(d, data + 0x200);
            put(d, 0);
        }
        d.resize(d.size() + 8);
        CHECK(check(program({{first, code, &c}, {data, writable, &d}}, {{1, data, 40}}))
                  .why.find("takes too long") != string::npos);
        CHECK(seconds < 2);
    }

    { // A jump table with one entry, and behind it a number that leads into an XOR that nothing else leads
      // to. From there the bytes are FISTTP of SSE3, and a breakpoint for that one would change the XOR.
        Data c{0x48, 0x8d, 0x15}, t; // lea rdx, [table]
        const u32 table = first + 0x1000;
        put(c, table - (first + 7));
        put(c, {0x48, 0x63, 0x04, 0x8a});             // movsxd rax, [rdx + rcx * 4]
        put(c, {0x48, 0x01, 0xd0, 0xff, 0xe0});       // add rax, rdx; jmp rax
        put(c, {0x31, 0xdb, 0x48, 0x09, 0xc1, 0xc3}); // xor ebx, ebx; or rcx, rax; ret
        put(t, first + 21 - table);
        put(t, first + 17 - table);
        check(listed({{first, code, &c}, {table, constant, &t}}, {{first, first + (u32)c.size()}}));
        const Module m(Place(std::filesystem::path("made.exe")), "x", 0, {});
        CHECK(m.stops.empty() && m.unsure == 1);
    }
    { // An AVX instruction, and a jump into the middle of it. CHECK takes neither, and a run has to stop
      // there.
        const Data c{0x75, 2, 0xc5, 0xfc, 0x58, 0xc0, 0x90, 0x90, 0xc3};
        CHECK(check(listed({{first, code, &c}}, {{first, first + 9}})).findings.empty());
        const Module m(Place(std::filesystem::path("made.exe")), "x", 0, {});
        CHECK(m.stops.size() == 1 && m.stops.count(first + 2));
    }
    { // A switch of one, two and eight bytes that starts as 1 and that nothing writes. What lies behind it is
      // something else, and so is the upper half of the large one, which makes it another number.
        struct {
            Data compare, value;
            bool runs;                                                             // the code behind "je"
        } const kinds[] = {{{0x80, 0x3d}, {1, 7, 7, 7, 0, 0, 0, 0}, true},         // cmp byte [switch], 1
                           {{0x66, 0x83, 0x3d}, {1, 0, 7, 7, 0, 0, 0, 0}, true},   // cmp word [switch], 1
                           {{0x48, 0x83, 0x3d}, {1, 0, 0, 0, 1, 0, 0, 0}, false}}; // cmp qword [switch], 1
        for (auto &kind : kinds) {
            Data c = kind.compare, d(0x1000);
            std::copy(kind.value.begin(), kind.value.end(), d.begin() + 0x100);
            put(c, first + 0x1100 - (first + (u32)c.size() + 5));
            put(c, {1, 0x74, 1, 0xc3}); // je, or return
            put(c, {0xc5, 0xfc, 0x58, 0xc0, 0xc3});
            const FileReport r = check(listed({{first, code, &c}, {first + 0x1000, writable, &d}},
                                              {{first, first + (u32)c.size()}}));
            CHECK(r.findings.size() == 1 &&
                  r.findings[0].result == (kind.runs ? Result::NoCheck : Result::CheckFound));
        }
    }
    // A driver, a program and a part of Windows that ask about the processor in front of AVX
    for (const char *name : {"IsProcessorFeaturePresent", "ExIsProcessorFeaturePresent",
                             "RtlIsProcessorFeaturePresent", "RtlGetEnabledExtendedFeatures"}) {
        const u32 data = first + 0x1000;
        Data c{0x48, 0x83, 0xec, 0x28, 0xb9, 39, 0, 0, 0, 0xff, 0x15}, d(0x1000); // mov ecx, 39; call [name]
        put(c, data - (first + 15));
        put(c, {0x85, 0xc0, 0x74, 4, 0xc5, 0xfc, 0x58, 0xc0}); // test eax, eax; je; vaddps
        put(c, {0x48, 0x83, 0xc4, 0x28, 0xc3});
        auto word = [&](size_t o, u32 v) { memcpy(&d[o], &v, 4); };
        word(0, data + 0x100);
        word(0x80 + 12, data + 0x200);
        word(0x80 + 16, data);
        strcpy((char *)&d[0x102], name);
        strcpy((char *)&d[0x200], "ntoskrnl.exe");
        const FileReport r = check(listed({{first, code, &c}, {data, writable, &d}},
                                          {{first, first + (u32)c.size()}}, {{1, data + 0x80, 40}}));
        CHECK(r.findings.size() == 1 && r.findings[0].result == Result::CheckFound);
    }
    if (!bad)
        puts("ok");
    return bad;
}
