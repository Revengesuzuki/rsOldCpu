#include "pe.hpp"
#include <algorithm>

const Section *Image::sec(u32 r) const {
    auto in = [&](const Section &x) { return r >= x.va && r - x.va < std::max(x.vsz, x.rsz); };
    if (last < s.size() && in(s[last]))
        return &s[last];
    for (size_t k = 0; k < s.size(); k++)
        if (in(s[k]))
            return &s[last = k];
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
        end = std::max(end, u64(at) + size);
    }
    return end;
}

bool Image::packed() const {
    auto start = sec(ep);
    if (!ep || !start || !start->x || !start->w)
        return false;
    for (auto &x : s)
        if (x.x && !x.rsz && x.vsz >= 0x1000)
            return true;
    return false;
}

bool Image::load(vector<u8> bytes) {
    f = std::move(bytes);
    auto g = [&](u64 o, auto &v) {
        if (o + sizeof v > f.size())
            return false;
        memcpy(&v, &f[o], sizeof v);
        return true;
    };
    u16 mz = 0;
    u32 pe = 0, sig = 0;
    if (!g(0, mz) || mz != 0x5a4d || !g(0x3c, pe) || !g(pe, sig) || sig != 0x4550) {
        kind = Kind::NotPe;
        return false;
    }
    u16 machine = 0, sections = 0, optional = 0, magic = 0;
    if (!g(u64(pe) + 4, machine) || !g(u64(pe) + 6, sections) || !g(u64(pe) + 20, optional) ||
        !g(u64(pe) + 24, magic))
        return false;
    bool x86 = machine == 0x14c && magic == 0x10b;
    if (!x86 && (machine != 0x8664 || magic != 0x20b)) {
        kind = machine == 0x14c ? Kind::X86 : machine == 0xaa64 ? Kind::Arm64 : Kind::Other;
        return false;
    }
    u64 o = u64(pe) + 24;
    u32 count = 0;
    u32 tables = x86 ? 96 : 112, base32 = 0;
    if (!g(o + 16, ep) || !g(o + 56, size) || !g(o + tables - 4, count))
        return false;
    if (x86 ? !g(o + 28, base32) : !g(o + 24, base))
        return false;
    if (x86)
        base = base32, step = 4;
    for (u32 i = 0; i < count && i < 16; i++)
        if (!g(o + tables + i * 8, dir[i][0]) || !g(o + tables + 4 + i * 8, dir[i][1]))
            return false;
    o += optional;
    for (int i = 0; i < sections; i++, o += 40) {
        Section x;
        u32 c;
        if (o + 40 > f.size())
            return false;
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
            return false;
        // the padding behind the last section may be missing, its content may not
        const u32 content = x.vsz ? std::min(x.vsz, x.rsz) : x.rsz;
        cut |= x.raw && content && u64(x.raw) + content > f.size();
        x.rsz = x.raw < f.size() ? (u32)std::min<u64>(x.rsz, f.size() - x.raw) : 0;
        x.x = c & 0x20000000;
        x.w = c & 0x80000000;
        s.push_back(x);
    }
    if (cut)
        return false;
    // ARM64EC files call themselves x64 files and hold ARM code. They carry a table that no x64 file has.
    u32 known = 0;
    u64 hybrid = 0;
    if (!x86 && dir[10][0] && rd(dir[10][0], known) && known >= 208 && rd(dir[10][0] + 200, hybrid) &&
        hybrid > base && hybrid < base + size) {
        kind = Kind::Arm64Ec;
        return false;
    }
    kind = x86 ? Kind::X86 : Kind::X64;
    if (dir[14][0]) {
        rd(dir[14][0] + 16, flags);
        rd(dir[14][0] + 64, native);
    }
    return true;
}
