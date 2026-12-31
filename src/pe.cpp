#include "pe.hpp"
#include <algorithm>
#include <cmath>

static const char *const missing = "a part of the file is missing";

static bool zeros(const u8 *p, size_t n) {
    return std::all_of(p, p + n, [](u8 c) { return !c; });
}

// Compressed or encrypted data comes close to 8 bits for each byte, machine code does not
static double bitsPerByte(const u8 *p, u32 n) {
    double times[256]{}, bits = 0;
    for (u32 k = 0; k < n; k++)
        times[p[k]]++;
    for (double t : times)
        if (t)
            bits -= t / n * std::log2(t / n);
    return bits;
}

const Section *Image::sec(u32 r) const {
    auto in = [&](const Section &x) { return r >= x.va && r - x.va < std::max(x.vsz, x.rsz); };
    if (last < s.size() && in(s[last]))
        return &s[last];
    size_t k = 0;
    if (ordered) // a file can have tens of thousands of sections
        k = std::upper_bound(s.begin(), s.end(), r, [](u32 v, auto &x) { return v < x.va; }) - s.begin();
    for (k -= k > 0; k < s.size(); k++)
        if (in(s[k]))
            return &s[last = k];
        else if (ordered)
            break;
    return nullptr;
}

bool Image::exec(u32 r) const {
    auto x = sec(r);
    return x && x->x && r - x->va < x->rsz;
}

const u8 *Image::at(u32 r, u32 n) const {
    auto x = sec(r);
    if (!x)
        return nullptr;
    u64 o = r - x->va;
    if (o + n > x->rsz || x->raw + o + n > f.size())
        return nullptr;
    return f.data() + x->raw + o;
}

string Image::str(u32 r) const {
    string o;
    for (u8 c; o.size() < 300 && rd(r, c) && c; r++)
        o += (char)c;
    return o;
}

u64 Image::contentEnd(const vector<u8> &head) {
    auto g = [&](u64 o, auto &v) {
        return o + sizeof v <= head.size() && (memcpy(&v, &head[o], sizeof v), true);
    };
    u16 mz = 0, sections = 0, optional = 0;
    u32 pe = 0;
    if (!g(0, mz) || mz != 0x5a4d || !g(0x3c, pe) || !g(u64(pe) + 6, sections) || !g(u64(pe) + 20, optional))
        return 0;
    u64 end = 0;
    for (u64 k = 0, o = u64(pe) + 24 + optional; k < sections; k++, o += 40) {
        u32 size = 0, at = 0;
        if (!g(o + 16, size) || !g(o + 20, at))
            break;
        if (at)
            end = std::max(end, u64(at) + size);
    }
    return end;
}

bool Image::packed() const {
    auto start = sec(ep);
    if (!ep || !start || !start->x)
        return false;
    auto squeezed = [&](const Section &x) {
        const u8 *p = x.va < start->va && x.rsz >= 512 ? at(x.va, x.rsz) : nullptr;
        return p && bitsPerByte(p, x.rsz) > 7.2;
    };
    // Drivers start in a section behind their data. When there is code in front that can be read, data that
    // looks compressed is a table.
    const bool readable = std::any_of(
        s.begin(), s.end(), [&](auto &x) { return x.x && x.rsz >= 512 && x.va < start->va && !squeezed(x); });
    for (auto &x : s) {
        // an empty section for code that arrives later, as the start-up code can write to it or nothing else
        // can. Debug builds of Visual C++ have a writable one in front of code that cannot be written.
        if (x.x && !x.rsz && x.vsz >= 0x1000 && (start->w || !x.w))
            return true;
        // the other packers keep the compressed program in front of their own code, in a section that has
        // room for the unpacked one
        if (x.va != dir[2][0] && x.vsz > x.rsz && (x.x || !readable) && squeezed(x))
            return true;
    }
    return false;
}

bool Image::repeated() const {
    u64 all = 0;
    for (auto &x : s)
        all += x.rsz;
    return all > 2 * u64(f.size()) + 16000000;
}

bool Image::debugOnly() const {
    auto start = sec(ep); // some libraries have no start-up code
    return (!ep || (start && start->x)) && !at(dir[1][0], 1) &&
           std::none_of(s.begin(), s.end(), [](auto &x) { return x.x && x.rsz; }) &&
           std::any_of(s.begin(), s.end(), [](auto &x) { return x.x && x.vsz; }) &&
           (symbols || std::any_of(s.begin(), s.end(), [](auto &x) { return x.rsz; }));
}

// Zeros or nonsense where every working program has something else, after a download that broke off in a file
// of full size, or a bad copy. None of 8,000 working files from packages counts as damaged.
const char *Image::hole() const {
    static const char *const empty = "a part of the file is empty";
    auto starts = [&](int d, u32 bytes) { // the table has a first entry
        const u8 *p = at(dir[d][0], bytes);
        return !dir[d][0] || dir[d][1] < 2 * bytes || (p && !zeros(p, bytes));
    };
    // Some installers have a relocation table that points at nothing. Windows only looks at it when the
    // program cannot have the address it wants.
    if (!starts(1, 20) || (at(dir[5][0], 8) && !starts(5, 8)))
        return empty;
    // Functions in the unwind table. No code starts with zeros. Debug builds of Visual C++ keep empty entries
    // in front of the others, and a table for a switch inside of a function can have 1,489 zeros.
    const u32 count = step == 8 && dir[3][0] ? dir[3][1] / 12 : 0;
    // every place in the code with 4,096 zeros in a row: looked for once, because entries can overlap
    vector<std::pair<u32, u32>> gaps;
    for (auto &x : s)
        if (const u8 *p = count && x.x ? at(x.va, x.rsz) : nullptr)
            for (u32 n = 0, from = 0; n <= x.rsz; n++)
                if (n == x.rsz || p[n]) {
                    if (n - from >= 4096)
                        gaps.push_back({x.va + from, x.va + n});
                    from = n + 1;
                }
    std::sort(gaps.begin(), gaps.end());
    u32 used = 0, astray = 0;
    for (u32 k = 0; k < count; k++) {
        u32 a = 0, b = 0;
        if (!rd(dir[3][0] + k * 12, a) || !rd(dir[3][0] + k * 12 + 4, b))
            return missing;
        if (!a)
            continue;
        used++;
        if (!exec(a)) { // GNU ld leaves a few such entries for functions that it dropped
            astray++;
            continue;
        }
        const u8 *p = b > a ? at(a, b - a) : nullptr;
        if (p && b - a >= 16 && zeros(p, 16))
            return empty;
        auto gap =
            std::upper_bound(gaps.begin(), gaps.end(), a, [](u32 v, const auto &x) { return v < x.second; });
        for (; p && gap != gaps.end() && gap->first < b; ++gap)
            if (std::min(b, gap->second) - std::max(a, gap->first) >= 4096)
                return empty;
    }
    if (count && !used)
        return empty;
    if (astray > used / 10)
        return "its unwind table does not fit its code";
    // places that hold an address, by page; in 32-bit files only those in code, because MinGW leaves pages of
    // zeros in its exception tables
    for (u64 r = dir[5][0], end = r + dir[5][1]; r && r + 8 <= end;) {
        u32 page = 0, bytes = 0, places = 0;
        if (!rd(u32(r), page) || !rd(u32(r) + 4, bytes) || bytes < 8 || bytes > end - r)
            break;
        bool any = false;
        for (u64 q = r + 8; q + 2 <= r + bytes && !any; q += 2) {
            u16 t = 0;
            u64 v = 1;
            if (!rd(u32(q), t))
                break;
            if (t >> 12 == (step == 4 ? 3 : 10) && pointer(page + (t & 0xfff), v))
                places++, any = v != 0;
        }
        if (places >= 8 && !any && (step == 8 || exec(page)))
            return empty;
        r += bytes;
    }
    return nullptr;
}

bool Image::load(vector<u8> bytes) {
    f = std::move(bytes);
    auto g = [&](u64 o, auto &v) {
        if (o + sizeof v > f.size())
            return false;
        memcpy(&v, &f[o], sizeof v);
        return true;
    };
    auto broken = [&](const char *text) {
        kind = Kind::Broken;
        fault = text;
        return false;
    };
    static const char pointerFile[] = "version https://git-lfs.";
    if (f.empty())
        return broken("the file is empty");
    if (zeros(f.data(), std::min<size_t>(f.size(), 64)))
        return broken("the file starts with zeros");
    if (f.size() > sizeof pointerFile && !memcmp(f.data(), pointerFile, sizeof pointerFile - 1))
        return broken("only a Git LFS pointer, the file itself was not fetched");
    u16 mz = 0, relocations = 0;
    u32 pe = 0, sig = 0;
    if (!g(0, mz) || mz != 0x5a4d || !g(0x3c, pe) || !g(pe, sig) || sig != 0x4550) {
        // DOS programs start with MZ too. In newer ones the word at 0x18 is 0x40 and the one at 0x3c counts.
        if (mz == 0x5a4d && (!g(0x3c, pe) || (g(0x18, relocations) && relocations == 0x40 && !g(pe, sig))))
            return broken(missing);
        // Only Windows programs say this. The 16-bit ones have NE at that place, drivers of Windows 95 LE.
        const auto top = f.begin() + std::min<size_t>(f.size(), 1024);
        auto says = [&](const string &stub) {
            return std::search(f.begin(), top, stub.begin(), stub.end()) != top;
        };
        if (mz == 0x5a4d && u16(sig) != 0x454e && u16(sig) != 0x454c &&
            (says("be run in DOS mode") || says("must be run under Win"))) // the second one is from Delphi
            return broken("its header is destroyed, as by a copy that takes it for text");
        kind = Kind::NotPe;
        return false;
    }
    u16 machine = 0, sections = 0, optional = 0, magic = 0, subsystem = 0;
    if (!g(u64(pe) + 4, machine) || !g(u64(pe) + 6, sections) || !g(u64(pe) + 20, optional) ||
        !g(u64(pe) + 24, magic) || !g(u64(pe) + 12, symbolTable) || !g(u64(pe) + 16, symbols))
        return broken(missing);
    const bool x86 = machine == 0x14c && magic == 0x10b, x64 = machine == 0x8664 && magic == 0x20b;
    u64 o = u64(pe) + 24;
    u32 count = 0, align = 0;
    u32 tables = magic == 0x10b ? 96 : 112, base32 = 0;
    if (!g(o + 16, ep) || !g(o + 32, align) || !g(o + 56, size) || !g(o + tables - 4, count))
        return broken(missing);
    if ((x86 ? !g(o + 28, base32) : !g(o + 24, base)) || !g(o + 68, subsystem))
        return broken(missing);
    const bool firmware = subsystem >= 10 && subsystem <= 13;
    if (x86)
        base = base32, step = 4;
    for (u32 i = 0; i < count && i < 16; i++)
        if (!g(o + tables + i * 8, dir[i][0]) || !g(o + tables + 4 + i * 8, dir[i][1]))
            return broken(missing);
    o += optional;
    bool cut = false, adjacent = true;
    for (int i = 0; i < sections; i++, o += 40) {
        Section x;
        u32 c;
        if (o + 40 > f.size())
            return broken(missing);
        char n[9]{};
        memcpy(n, &f[o], 8);
        x.name = n;
        g(o + 8, x.vsz);
        g(o + 12, x.va);
        g(o + 16, x.rsz);
        g(o + 20, x.raw);
        g(o + 36, c);
        // no section reaches past 2 GB, and none has more content than the file
        if (u64(x.va) + std::max(x.vsz, x.rsz) > 0x7fffffff)
            return broken("a section behind the 2 GB limit");
        // the padding behind the last section may be missing, its content may not
        const u32 content = x.vsz ? std::min(x.vsz, x.rsz) : x.rsz;
        if (x.raw && content && u64(x.raw) + content > 0x7fffffff)
            return broken("a section behind the 2 GB limit");
        cut |= x.raw && content && u64(x.raw) + content > f.size();
        // without a place in the file it has no content, whatever its size says
        x.rsz = x.raw && x.raw < f.size() ? (u32)std::min<u64>(x.rsz, f.size() - x.raw) : 0;
        x.x = c & 0x20000000;
        x.w = c & 0x80000000;
        if (!s.empty()) { // Windows wants sections in order and without gaps, the firmware of a PC does not
            Section &prior = s.back();
            const u64 end = u64(prior.va) + (prior.vsz ? prior.vsz : prior.rsz), unit = align ? align : 1;
            adjacent &= firmware || x.va == (end + unit - 1) / unit * unit;
            if (x.va > prior.va) // the padding of one can reach into the next
                prior.rsz = std::min(prior.rsz, x.va - prior.va);
            ordered &= u64(prior.va) + std::max(prior.vsz, prior.rsz) <= x.va;
        }
        s.push_back(x);
    }
    if (cut)
        return broken(missing);
    // sec() has to try one after the other
    if (!ordered && s.size() > 1000)
        return broken("its headers contradict each other");
    if (!x86 && !x64) {
        kind = machine == 0x14c ? Kind::X86 : machine == 0xaa64 ? Kind::Arm64 : Kind::Other;
        return false;
    }
    for (int d : {0, 1, 3, 14})
        adjacent &= !dir[d][0] || !dir[d][1] || sec(dir[d][0]);
    if (dir[14][0]) {
        rd(dir[14][0] + 16, flags);
        rd(dir[14][0] + 64, native);
    }
    const Section *start = sec(ep);
    // 32-bit programs may run code in a section that is not marked for it, and some old packers do
    if (x86 && ep && start)
        s[start - s.data()].x = true;
    if (s.empty() || !adjacent || (ep && !managed() && (!start || (x64 && !start->x))))
        return broken("its headers contradict each other");
    // ARM64EC files call themselves x64 files and hold ARM code. They carry a table that no x64 file has.
    u32 known = 0;
    u64 hybrid = 0;
    if (!x86 && dir[10][0] && rd(dir[10][0], known) && known >= 208 && rd(dir[10][0] + 200, hybrid) &&
        hybrid > base && hybrid < base + size) {
        kind = Kind::Arm64Ec;
        return false;
    }
    kind = x86 ? Kind::X86 : Kind::X64;
    return true;
}
