#include "pretend.hpp"
#include "report.hpp"
#include <algorithm>
#include <istream>

static bool any(IsaSet has, std::initializer_list<Isa> list) {
    for (Isa i : list)
        if (has >> i & 1)
            return true;
    return false;
}

// Which bits stay: OTHER, and those of the sets that the processor has
static u32 kept(IsaSet has, u32 other, std::initializer_list<std::pair<Isa, u32>> list) {
    for (auto &[isa, bits] : list)
        if (has >> isa & 1)
            other |= bits;
    return other;
}

// Programs also choose by the model, so it has to be one that fits
static u32 model(u32 maker, IsaSet has) {
    if (maker == 0x68747541) // "Auth", AMD
        return any(has, {AVX512}) ? 0xa60f12
               : any(has, {AVX2}) ? 0x800f11
               : any(has, {AVX})  ? 0x600f12
                                  : 0x100f42;
    return any(has, {AVX512})  ? 0x50654
           : any(has, {AVX2})  ? 0x306c3
           : any(has, {AVX})   ? 0x206a7
           : any(has, {SSE42}) ? 0x106a5
           : any(has, {SSE41}) ? 0x10676
                               : 0x6fb;
}

// New sets come with every generation and nobody knows their bits in advance. So of the words that list sets
// only known bits stay.
void Answers::cpuid(u32 leaf, u32 part, u32 (&r)[4]) const {
    u32 &a = r[0], &b = r[1], &c = r[2], &d = r[3];
    const bool avx = any(has, {AVX}), wide = any(has, {AVX512}), newest = wide && any(has, {GFNI});
    switch (leaf) {
    case 1:
        a = model(maker, has);
        c &= kept(has, 0x812685fc | 1u << 24,
                  {{SSE3, 1u << 0},
                   {PCLMUL, 1u << 1},
                   {SSSE3, 1u << 9},
                   {FMA, 1u << 12},
                   {CX16, 1u << 13},
                   {SSE41, 1u << 19},
                   {SSE42, 1u << 20},
                   {MOVBE, 1u << 22},
                   {POPCNT, 1u << 23},
                   {AES, 1u << 25},
                   {AVX, 1u << 28},
                   {F16C, 1u << 29},
                   {RDRAND, 1u << 30}}) |
             (saves() ? 3u << 26 : 0);
        break;
    case 7:
        if (part == 0) {
            a = std::min(a, u32(any(has, {AVXVNNI})));
            b &= kept(has, 0,
                      {{BMI1, 1u << 3},
                       {AVX2, 1u << 5},
                       {BMI2, 1u << 8},
                       {RDRAND, 1u << 9},
                       {RDSEED, 1u << 18},
                       {ADX, 1u << 19},
                       {SHA, 1u << 29},
                       {AVX512, 1u << 16 | 1u << 17 | 1u << 28 | 3u << 30}}) |
                 (newest ? 1u << 21 : 0);
            c &= (any(has, {GFNI}) ? 1u << 8 : 0) | (any(has, {VAES}) ? 1u << 9 : 0) |
                 (any(has, {VPCLMUL}) ? 1u << 10 : 0) |
                 (newest ? 1u << 1 | 1u << 6 | 3u << 11 | 1u << 14 : 0);
            d &= 0xfc000000; // about faults of processors, not about sets
        } else if (part == 1) {
            a &= any(has, {AVXVNNI}) ? 1u << 4 : 0;
            b = c = d = 0;
        } else
            a = b = c = d = 0;
        break;
    case 13:
        if (part == 0) {
            a &= u32(state(~u64(0)));
            d = 0;
            b = c = !avx ? 576 : !wide ? 832 : 2688; // bytes
        } else if (part == 1) {
            a &= any(has, {AVX512, ADX, SHA}) ? 7 : avx ? 1 : 0;
            b = c = d = 0;
        } else if (part > 63 || !(state(~u64(0)) >> part & 1))
            a = b = c = d = 0;
        break;
    case 0x14: // tracing, keys, tiles and AVX10
    case 0x19:
    case 0x1d:
    case 0x1e:
    case 0x24:
        a = b = c = d = 0;
        break;
    case 0x80000001:
        a = maker == 0x68747541 ? model(maker, has) : a;
        c &= kept(has, ~(1u << 5 | 1u << 6 | 1u << 11 | 1u << 15 | 1u << 16 | 1u << 21 | 1u << 29 | 1u << 30),
                  {{LZCNT, 1u << 5}, {SSE4A, 1u << 6}, {XOP, 1u << 11 | 1u << 16 | 1u << 21}});
        d &= ~(3u << 30); // 3DNow!
        break;
    case 0x80000008:
        b &= ~0x211u; // CLZERO, RDPRU, WBNOINVD
        break;
    }
}

bool Answers::saves() const {
    return any(has, {AVX, SHA});
}

u64 Answers::state(u64 real) const {
    return real & (any(has, {AVX512}) ? 0xe7 : any(has, {AVX}) ? 7 : 3);
}

int Answers::feature(u32 number) const {
    switch (number) {
    case 13:
        return any(has, {SSE3});
    case 14:
        return any(has, {CX16});
    case 17:
        return saves();
    case 39:
        return any(has, {AVX});
    case 28:
        return any(has, {RDRAND});
    case 36:
        return any(has, {SSSE3});
    case 37:
        return any(has, {SSE41});
    case 38:
        return any(has, {SSE42});
    case 40:
        return any(has, {AVX2});
    case 41:
        return any(has, {AVX512});
    }
    return -1;
}

static bool decode(const Image &image, u32 rva, ZydisDecodedInstruction &i) {
    static const ZydisDecoder decoder = [] {
        ZydisDecoder d;
        ZydisDecoderInit(&d, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        return d;
    }();
    for (u32 n = 15; n; n--) // fewer at the end of a section
        if (const u8 *p = image.at(rva, n))
            return ZYAN_SUCCESS(ZydisDecoderDecodeInstruction(&decoder, nullptr, p, n, &i));
    return false;
}

Module::Module(const Place &place, const string &n, IsaSet has, const std::filesystem::path &folder)
    : name(n) {
    Analysis a;
    a.allow = has;
    const auto in = place.open();
    vector<u8> bytes;
    u64 size = 0;
    if (!in || !readFile(*in, bytes, size)) {
        why = "cannot be read";
        return;
    }
    // .NET code is compiled by the runtime, which asks about the processor itself. The others hold no code
    // that a 64-bit program could run.
    if (!a.image.load(std::move(bytes)) || a.image.kind != Image::Kind::X64 || a.image.managed() ||
        a.image.readyToRun()) {
        image = std::move(a.image);
        return;
    }
    symbols.load(a.image, place, folder);
    if (!a.image.packed() && !a.image.repeated())
        try {
            a.run();
        } catch (const Analysis::GaveUp &) {
            why = "following its CPU checks takes too long"; // what was read until then counts
        }
    else
        why = "packed";
    vector<bool> read(a.image.size);
    // A jump table that was followed too far leads into the middle of instructions, and a breakpoint there
    // would make something else of them. So what only a table leads to has to be at the beginning of an
    // instruction when the code is read from its first byte on as well.
    std::map<u32, vector<u32>> lines; // the instructions behind the beginning of a piece of code
    u32 budget = 50000000;            // of them
    auto inLine = [&](const Fn &f, u32 rva) {
        auto piece = std::upper_bound(a.pdata.begin(), a.pdata.end(), std::pair(rva, ~0u));
        const bool listed = piece != a.pdata.begin() && rva < (--piece)->second;
        const u32 from = listed ? piece->first : std::min(f.a, f.blocks.front().a),
                  to = listed ? piece->second : std::max(f.b, rva + 1);
        auto [line, fresh] = lines.try_emplace(from);
        for (u32 k = from; fresh && k < to && budget; budget--) {
            line->second.push_back(k);
            ZydisDecodedInstruction i;
            k += decode(a.image, k, i) ? i.length : 1;
        }
        return std::binary_search(line->second.begin(), line->second.end(), rva);
    };
    for (auto &f : a.functions) {
        starts.push_back(f.a);
        if (!f.name.empty() && f.name != "ord")
            names[f.a] = f.name;
        vector<bool> sure(f.blocks.size());
        vector<int> open;
        if (!f.blocks.empty())
            open.push_back(Analysis::entry(f));
        while (!open.empty()) {
            const int k = open.back();
            open.pop_back();
            if (sure[(size_t)k])
                continue;
            sure[(size_t)k] = true;
            const Blk &b = f.blocks[(size_t)k];
            if (b.code.empty() || b.code.back().op != Op::JmpIndirect)
                open.insert(open.end(), b.next.begin(), b.next.end());
        }
        for (size_t k = 0; k < f.blocks.size(); k++)
            for (auto &x : f.blocks[k].code) {
                for (u32 j = x.rva; j < x.rva + x.len && j < read.size(); j++)
                    read[j] = true;
                // What check does not count can still run: pow() of the Microsoft runtime, and code that
                // something else was read over
                ZydisDecodedInstruction again;
                const Isa isa = x.dropped && decode(a.image, x.rva, again) ? isaOf(again) : x.isa;
                Stop stop{Stop::Newer, isa, x.len};
                if (x.op == Op::Cpuid)
                    stop = {x.mn == ZYDIS_MNEMONIC_XGETBV ? Stop::State : Stop::Cpuid, NONE, x.len};
                else if (!isa || has >> isa & 1)
                    continue;
                if ((sure[k] && !x.dropped) || inLine(f, x.rva))
                    stops[x.rva] = stop;
                else
                    unsure++;
            }
    }
    for (auto &p : a.pdata)
        starts.push_back(p.first);
    // the unwind table leads from the parts of a function to its beginning
    for (u32 k = 0; k < a.image.dir[3][1] / 12; k++) {
        u32 entry[3], first = 0;
        if (!a.image.rd(a.image.dir[3][0] + 12 * k, entry))
            break;
        first = entry[0];
        u8 head[4];
        for (int links = 0; links < 32 && a.image.rd(entry[2], head) && head[0] >> 3 & 4; links++)
            if (!a.image.rd(entry[2] + 4 + 2 * ((head[2] + 1u) & ~1u), entry))
                break;
        if (entry[0] != first)
            parts[first] = entry[0];
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    for (auto &z : a.image.s)
        for (u32 k = z.va; z.x && k + 1 < z.va + std::min(z.vsz, z.rsz); k++)
            if (const u8 *p = read[k] ? nullptr : a.image.at(k, 2); p && p[0] == 0x0f && p[1] == 0xa2)
                unread.push_back(k);
    image = std::move(a.image);
}

u32 Module::owner(u32 rva) const {
    const auto next = std::upper_bound(starts.begin(), starts.end(), rva);
    if (next == starts.begin())
        return 0;
    const auto part = parts.find(*std::prev(next));
    return part == parts.end() ? *std::prev(next) : part->second;
}

string Module::function(u32 rva) const {
    const u32 at = owner(rva);
    char number[20];
    snprintf(number, sizeof number, "%x", at);
    const auto own = names.find(at);
    const string s = own != names.end() ? own->second : symbols.name(at);
    return number + (s.empty() ? "" : " " + printable(s));
}

bool callerOf(const Image &image, u64 base, Registers &r, const Memory &memory) {
    const u32 rva = u32(r.ip - base), count = image.dir[3][1] / 12;
    u32 low = 0, high = count, entry[3]{};
    while (low < high) { // the last entry that does not begin behind RVA
        const u32 k = (low + high) / 2;
        u32 begin = 0;
        if (!image.rd(image.dir[3][0] + 12 * k, begin))
            return false;
        begin <= rva ? low = k + 1 : high = k;
    }
    if (low && !image.rd(image.dir[3][0] + 12 * (low - 1), entry))
        return false;
    u64 &sp = r.r[4];
    if (low && rva < entry[1]) {
        u32 done = rva - entry[0]; // bytes of the function that have run
        for (int links = 0; links < 32; links++) {
            u8 head[4], code[2];
            const u32 at = entry[2];
            if (!image.rd(at, head))
                return false;
            const int fp = head[3] & 15;
            u64 frame = sp;
            if (fp && done >= head[1])
                frame = r.r[fp] - (head[3] >> 4) * 16u;
            for (u32 k = 0; k < head[2];) {
                if (!image.rd(at + 4 + 2 * k, code))
                    return false;
                const u32 op = code[1] & 15, info = code[1] >> 4;
                u16 next = 0;
                u32 large = 0;
                image.rd(at + 6 + 2 * k, next);
                image.rd(at + 6 + 2 * k, large);
                k += op == 1                                                 ? (info ? 3 : 2)
                     : op == 4 || op == 8 || (op == 6 && (head[0] & 7) == 1) ? 2
                     : op == 5 || op == 9                                    ? 3
                                                                             : 1;
                if (code[0] > done)
                    continue;
                bool good = true;
                if (op == 0)
                    good = memory(sp, r.r[info]), sp += 8;
                else if (op == 1)
                    sp += info ? large : next * 8u;
                else if (op == 2)
                    sp += info * 8 + 8;
                else if (op == 3)
                    sp = r.r[fp] - (head[3] >> 4) * 16u;
                else if (op == 4)
                    good = memory(frame + next * 8u, r.r[info]);
                else if (op == 5)
                    good = memory(frame + large, r.r[info]);
                else if (op == 10) {
                    sp += info ? 8 : 0;
                    return memory(sp, r.ip) && memory(sp + 24, sp);
                }
                if (!good)
                    return false;
            }
            if (!(head[0] >> 3 & 4))
                break;
            if (!image.rd(at + 4 + 2 * ((head[2] + 1u) & ~1u), entry)) // goes on in another entry
                return false;
            done = ~0u;
        }
    }
    const bool good = memory(sp, r.ip);
    sp += 8;
    return good && r.ip;
}
