#include "report.hpp"
#include <algorithm>
#include <cctype>
#include <regex>
#include <string_view>

const char *resultName(Result r) {
    switch (r) {
    case Result::NoCheck:
        return "no check found";
    case Result::Undecided:
        return "undecided";
    case Result::CheckFound:
        return "check found";
    case Result::NoCaller:
        return "no caller found";
    }
    return "";
}

bool namedAfterCpu(const string &path) {
    static const std::regex r("avx|sse4|ssse3|_v[234]\\b|shani|aesni|clmul|bmi[12]|(^|[^a-z])bmi|haswell|"
                              "skylake|sandybridge|ivybridge|"
                              "icelake|alderlake|cannonlake|cascadelake|cooperlake|sapphirerapids|nehalem|(^|"
                              "[^a-z])zen[0-9]|piledriver",
                              std::regex::icase);
    return std::regex_search(path, r);
}

static string hex(u32 v) {
    char t[20];
    snprintf(t, sizeof t, "%x", v);
    return t;
}

// Names come from the file and are printed, so they must not break lines, control a terminal or stop a
// program that reads the report as UTF-8. GitHub takes "##[" for a command wherever it stands in a line.
string printable(string s) {
    for (size_t k = 0; k < s.size();) {
        const u8 c = (u8)s[k];
        const size_t more = c < 0xc2 || c > 0xf4 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        u32 v = more ? c & (0x3f >> more) : c;
        bool good = c < 0x80 || more;
        for (size_t j = 1; j <= more && good; j++) {
            good = k + j < s.size() && ((u8)s[k + j] & 0xc0) == 0x80;
            if (good)
                v = v << 6 | ((u8)s[k + j] & 0x3f);
        }
        good = good && !(v == '[' && k > 1 && s[k - 1] == '#' && s[k - 2] == '#') && v >= 32 &&
               (v < 127 || v > 0x9f) && (more < 2 || v >= (more == 2 ? 0x800u : 0x10000u)) &&
               (v < 0xd800 || v > 0xdfff) && v <= 0x10ffff;
        if (good) {
            k += more + 1;
        } else
            s[k++] = '?';
    }
    return s;
}

string counted(size_t n, const char *what) {
    return std::to_string(n) + " " + what + (n == 1 ? "" : "s");
}

bool readFile(std::istream &in, vector<u8> &out, u64 &size) {
    if (!in.seekg(0, std::ios::end) || in.tellg() < 0)
        return false;
    size = (u64)in.tellg();
    auto grow = [&](u64 to) {
        const u64 had = out.size();
        to = std::min(to, size);
        if (to <= had)
            return true;
        out.resize(to);
        in.seekg((std::streamoff)had);
        in.read((char *)&out[had], (std::streamsize)(to - had));
        return (u64)in.gcount() == to - had;
    };
    // no program has content behind 2 GB, and load() refuses a file that says so
    return grow(1 << 20) && grow(std::min<u64>(Image::contentEnd(out), 0x80000000));
}

// Is the table of symbols, with the long names behind it, the last thing in a file of SIZE bytes?
static bool endsInSymbols(std::istream &in, const Image &image, u64 size) {
    const u64 names = image.symbolTable + u64(image.symbols) * 18;
    u32 bytes = 0;
    if (!image.symbols || !in.seekg((std::streamoff)names) || !in.read((char *)&bytes, sizeof bytes))
        return false;
    const u64 end = names + bytes;
    return end == size || (end + 511) / 512 * 512 == size; // LLVM fills the last block
}

string disassemble(const Image &image, u32 rva) {
    ZydisDisassembledInstruction i;
    for (u32 n : {15u, 8u, 5u, 3u}) // the section may end right behind the instruction
        if (const u8 *p = image.at(rva, n))
            if (ZYAN_SUCCESS(ZydisDisassembleIntel(image.step == 4 ? ZYDIS_MACHINE_MODE_LEGACY_32
                                                                   : ZYDIS_MACHINE_MODE_LONG_64,
                                                   image.base + rva, p, n, &i)))
                return i.text;
    return "";
}

// A processor lacks these sets, so nothing about them has to be explained twice: BMI1 and BMI2 count as one,
// as they did when the rules were measured.
static int group(int isa) {
    return isa == BMI2 ? BMI1 : isa;
}

namespace {
struct Use { // of one instruction set in one function
    int level = -4;
    bool open = false;
};
constexpr int unreadTable = -2, exportOnly = -1, exportNamed = -3;
} // namespace

static string label(const Analysis &a, u32 rva) {
    auto it = a.indexOf.find(rva);
    if (it == a.indexOf.end())
        return hex(rva);
    string n = a.functions[it->second].name;
    if ((n.empty() || n == "ord") && a.symbols)
        n = a.symbols->name(rva);
    return hex(rva) + (n.empty() || n == "ord" ? "" : " " + printable(n)) +
           (a.initialisers.count(rva) ? " (initialiser)" : "");
}

// Does one outcome of the branch at the end of block TEST keep block TARGET from running?
static bool decides(const Analysis &a, const Fn &f, int entry, int test, int target) {
    vector<int> outcomes = f.blocks[test].next;
    if (f.blocks[test].code.back().op == Op::Jcc && outcomes.size() < 2)
        outcomes.push_back(-1); // leaves the function
    for (int only : outcomes) {
        vector<char> seen(f.blocks.size());
        a.searched += f.blocks.size() / 64;
        vector<int> open{entry};
        seen[entry] = 1;
        while (!open.empty() && !seen[target]) {
            int b = open.back();
            open.pop_back();
            a.searched++;
            for (int s : f.blocks[b].next)
                if (!seen[s] && (b != test || s == only)) {
                    seen[s] = 1;
                    open.push_back(s);
                }
        }
        if (!seen[target])
            return true;
    }
    return false;
}

// The nearest block with KIND, a test or a possible one, that decides whether block TARGET runs, or -1. When
// only several of them together decide, the nearest one.
static int nearest(const Analysis &a, const Fn &f, int target, bool Blk::*kind) {
    a.searched += f.blocks.size() / 64;
    if (a.searchedEnough())
        return -1;
    int near = -1, tries = 0;
    const int entry = Analysis::entry(f);
    vector<char> seen(f.blocks.size());
    vector<int> back{target};
    seen[target] = 1;
    for (size_t k = 0; k < back.size(); k++, a.searched++)
        for (int p : f.blocks[back[k]].prev) {
            if (seen[p])
                continue;
            seen[p] = 1;
            back.push_back(p);
            if (!(f.blocks[p].*kind))
                continue;
            if (near < 0)
                near = p;
            if (tries++ < 100 && !a.searchedEnough() && decides(a, f, entry, p, target))
                return p;
        }
    return near;
}

static int testBefore(const Analysis &a, const Fn &f, int target) {
    return f.blocks[target].soft ? nearest(a, f, target, &Blk::maybe) : -1;
}

// The branch that keeps block TARGET from running, for blocks behind a check
static u32 checkBefore(const Analysis &a, const Fn &f, int target) {
    int t = nearest(a, f, target, &Blk::test);
    return t < 0 ? 0 : f.blocks[t].code.back().rva;
}

constexpr size_t longest = 200; // steps of a path; among the files from packages none has more than 70

// Who calls it, up to start-up or the first caller nobody calls. With CHECK, stop at the branch that guards
// it.
static vector<string> callPath(const Analysis &a, const Fn &f, bool plain, u32 *check) {
    constexpr u64 most = 200000000;
    vector<string> path{label(a, f.a)};
    std::set<u32> seen{f.a};
    for (const Fn *g = &f;;) {
        u32 up = plain ? g->plainFrom : g->from;
        if (!up)
            break;
        if (path.size() >= longest || a.pathBytes > most) {
            path.push_back("...");
            break;
        }
        if (!a.indexOf.count(up)) { // a pointer table
            path.push_back("table " + hex(up));
            auto it = a.nodeFrom.find(up);
            if (it == a.nodeFrom.end() || !a.indexOf.count(it->second))
                break;
            up = it->second;
        }
        if (!seen.insert(up).second)
            break;
        const u32 from = g->a;
        g = &a.functions[a.indexOf.at(up)];
        path.push_back(label(a, up));
        if (check && g->level != 1) {
            a.searched += g->calls.size() + g->ptrs.size();
            const u32 below = a.indexOf.count(from) ? from : 0;
            for (auto *uses : {&g->calls, &g->ptrs})
                for (size_t k = 0; k < uses->size() && !a.searchedEnough(); k++)
                    if (auto [block, target] = (*uses)[k];
                        target == below && block >= 0 && g->blocks[block].guard && !*check)
                        *check = checkBefore(a, *g, block);
            for (size_t b = 0; b < g->blocks.size() && !*check && !a.searchedEnough(); b++, a.searched++)
                if (g->blocks[b].test)
                    *check = g->blocks[b].code.back().rva;
            break;
        }
    }
    for (auto &p : path)
        a.pathBytes += sizeof p + p.size();
    std::reverse(path.begin(), path.end());
    return path;
}

// The same for the place where F calls TO or takes its address. -1 as well when one such place has no test.
static int testBeforeUse(const Analysis &a, const Fn &f, u32 to) {
    int found = -1;
    a.searched += f.calls.size() + f.ptrs.size() + f.data.size();
    for (auto *uses : {&f.calls, &f.ptrs, &f.data})
        for (auto &[block, target] : *uses) {
            if (target != to || block < 0 || f.blocks[block].guard)
                continue;
            auto &b = f.blocks[block];
            bool leaves = b.maybe && b.code.back().op == Op::Jcc && b.code.back().tgt == to;
            int t = leaves ? block : testBefore(a, f, block);
            if (t < 0)
                return -1;
            if (found < 0)
                found = t;
        }
    return found;
}

static Possible possible(const Analysis &a, const Fn &f, int block) {
    auto &code = f.blocks[block].code;
    Possible p{code.back().rva, f.a, code.back().op == Op::Jcc ? "" : "switch"};
    for (size_t k = code.size() - 1; code.back().op == Op::Jcc && k-- > 0;)
        if (code[k].wf) {
            p.test = disassemble(a.image, code[k].rva);
            break;
        }
    return p;
}

// An undecided result: name the branches on the way that may be the check, the nearest first
static void possibleChecks(const Analysis &a, const Fn &f, Finding &d) {
    constexpr size_t limit = 2;
    for (size_t b = 0; b < f.blocks.size(); b++)
        for (auto &x : f.blocks[b].code)
            if (x.rva == d.at && d.maybe.empty())
                if (int t = testBefore(a, f, (int)b); t >= 0)
                    d.maybe.push_back(possible(a, f, t));
    std::set<u32> seen{f.a};
    for (u32 to = f.a, up = f.from; d.maybe.size() < limit && up && seen.size() < longest &&
                                    !a.searchedEnough() && seen.insert(up).second;) {
        u32 next = 0;
        a.searched += 100;
        if (auto it = a.indexOf.find(up); it != a.indexOf.end()) {
            auto &g = a.functions[it->second];
            if (int t = testBeforeUse(a, g, to); t >= 0)
                d.maybe.push_back(possible(a, g, t));
            next = g.from;
        } else if (auto table = a.nodeFrom.find(up); table != a.nodeFrom.end())
            next = table->second;
        to = up;
        up = next;
    }
}

// Programs built with GOAMD64=v2 or higher look at the processor when they start and stop with this message.
// All of their code is behind that check. The level they need, or 0
static int goLevel(const vector<u8> &f) {
    static const std::string_view text = "can only be run on AMD64 processors with v";
    const std::string_view all((const char *)f.data(), f.size());
    const size_t at = all.find(text);
    if (at == all.npos || at + text.size() >= all.size())
        return 0;
    const int level = all[at + text.size()] - '0';
    return level >= 2 && level <= 4 ? level : 0;
}

// Which parts of the program brought the newer code
static vector<Source> partsOf(const vector<Finding> &findings) {
    std::map<string, Source> all;
    for (auto &d : findings)
        if (d.origin.known() && (d.result == Result::NoCheck || d.result == Result::Undecided)) {
            Source &p = all[d.origin.part()];
            p.name = d.origin.part();
            p.isas |= d.isas;
            (d.result == Result::NoCheck ? p.noCheck : p.undecided)++;
        }
    vector<Source> out;
    for (auto &p : all)
        out.push_back(std::move(p.second));
    std::stable_sort(out.begin(), out.end(), [](auto &x, auto &y) {
        return x.noCheck != y.noCheck ? x.noCheck > y.noCheck : x.undecided > y.undecided;
    });
    return out;
}

FileReport checkFile(const std::filesystem::path &path, const string &name, IsaSet has, bool x86,
                     const std::filesystem::path &folder) {
    return checkFile(Place(path), name, has, x86, folder);
}

FileReport checkFile(const Place &place, const string &name, IsaSet has, bool x86,
                     const std::filesystem::path &folder) {
    FileReport r;
    r.name = name;
    // "app_v2.zip" is the second version of something, and not made for a processor
    string around = place.around;
    for (size_t k; (k = around.find("_v")) != string::npos;)
        around[k] = '-';
    r.named =
        namedAfterCpu(place.package ? place.package->files[place.file].name : name) || namedAfterCpu(around);
    vector<u8> bytes;
    u64 size = 0;
    if (std::error_code e; !place.package && std::filesystem::is_directory(place.path, e)) {
        r.verdict = Verdict::NotChecked;
        r.why = "a link to another folder, name that folder to check it";
        return r;
    }
    auto in = place.open(&r.why);
    if (!in && !r.why.empty()) { // in a package
        if (r.why.rfind("damaged", 0))
            r.verdict = Verdict::NotChecked;
        return r;
    }
    if (!in || !readFile(*in, bytes, size)) {
        r.why = place.package ? "damaged, it cannot be unpacked" : "cannot be read";
        if (place.package && *place.package->left < 0) {
            r.verdict = Verdict::NotChecked;
            r.why = "its package is too large when it is unpacked, unpack it first";
        }
        return r;
    }
    Analysis a;
    a.allow = has;
    const bool loaded = a.image.load(std::move(bytes));
    // The signature is the last part of a file, and its place counts from the beginning of the file. GNU
    // strip takes it away and leaves that place in the header, and then nothing follows the program, or
    // only its symbols.
    if (a.image.kind != Image::Kind::Broken && u64(a.image.dir[4][0]) + a.image.dir[4][1] > size &&
        size != Image::contentEnd(a.image.f) && !endsInSymbols(*in, a.image, size)) {
        r.why = "damaged, a part of the file is missing";
        return r;
    }
    in.reset();
    if (loaded && a.image.repeated()) {
        r.verdict = Verdict::NotChecked;
        r.why = "its sections show the same bytes again and again";
        return r;
    }
    // most .NET libraries say x86 in their header and run on every processor type
    const bool net = loaded && (a.image.managed() || a.image.readyToRun());
    const bool packed = loaded && !net && a.image.packed(), debug = loaded && !net && a.image.debugOnly();
    if (debug) {
        r.verdict = Verdict::NotChecked;
        r.why = "debug information only, the code is in another file";
        return r;
    }
    if (const char *fault = loaded && !net && !packed ? a.image.hole() : nullptr) {
        r.why = string("damaged, ") + fault;
        return r;
    }
    if (!loaded || (a.image.kind == Image::Kind::X86 && !x86 && !net)) {
        using K = Image::Kind;
        r.verdict = a.image.kind == K::Broken ? Verdict::Broken : Verdict::NotChecked;
        r.why = a.image.kind == K::Broken    ? string("damaged, ") + a.image.fault
                : a.image.kind == K::NotPe   ? "not a Windows program"
                : a.image.kind == K::X86     ? "32-bit x86, see --x86"
                : a.image.kind == K::Arm64   ? "ARM64"
                : a.image.kind == K::Arm64Ec ? "ARM64EC, which runs on ARM64 processors only"
                                             : "another processor type";
        return r;
    }
    if (net) {
        r.verdict = Verdict::NotChecked;
        r.why = a.image.readyToRun() ? ".NET code compiled ahead, the .NET runtime checks it before use"
                                     : ".NET code only, compiled on the user's machine";
        return r;
    }
    if (packed) {
        r.verdict = Verdict::NotChecked;
        r.why = "packed, its code can only be read after it has unpacked itself";
        return r;
    }
    try {
        a.run();
    } catch (const Analysis::GaveUp &) {
        r.verdict = Verdict::NotChecked;
        r.why = "following its CPU checks takes too long";
        return r;
    }
    if (a.tangled) {
        r.verdict = Verdict::NotChecked;
        r.why = string(a.pdata.empty() ? "no unwind table, and " : "") +
                "its functions overlap too much to be told apart";
        return r;
    }

    // Every byte counts once: entries of the unwind table can overlap, and functions can share code.
    struct Share {
        vector<bool> open; // counted and not decoded yet
        u64 all = 0, read = 0;
        double percent() const { return all ? 100.0 * read / all : -1; }
    } listed, code;
    for (auto &p : a.pdata) {
        const Section *z = a.image.sec(p.first);
        const u32 end = (u32)listed.open.size(), from = std::max(p.first, end),
                  to = z && z->x ? std::min(p.second, z->va + z->rsz) : 0;
        if (to <= from)
            continue;
        listed.all += to - from;
        listed.open.resize(to);
        std::fill(listed.open.begin() + from, listed.open.end(), true);
    }
    // The code sections, except for bytes that can be padding and an export table that is in one of them. In
    // a file that also has .NET code nobody can tell which part of them is meant.
    for (auto &z : a.image.s)
        if (const u32 bytes = z.vsz ? std::min(z.vsz, z.rsz) : z.rsz; !a.image.dir[14][0] && z.x && bytes)
            if (const u8 *p = a.image.at(z.va, bytes)) {
                code.open.resize(std::max<size_t>(code.open.size(), z.va + bytes));
                for (u32 k = 0; k < bytes; k++)
                    if (p[k] && p[k] != 0x90 && p[k] != 0xcc && !a.image.exportTable(z.va + k))
                        code.open[z.va + k] = true, code.all++;
            }
    for (auto &f : a.functions) {
        r.unresolved += f.unresolved;
        for (auto &b : f.blocks)
            for (auto &x : b.code)
                for (Share *s : {&listed, &code})
                    for (u32 k = x.rva; k < x.rva + x.len && k < s->open.size(); k++)
                        if (s->open[k])
                            s->open[k] = false, s->read++;
    }
    r.functions = a.functions.size();
    r.x86 = a.image.kind == Image::Kind::X86;
    r.table = listed.all;
    // Hand-written assembly is often in no unwind table, and neither is data between the functions. When a
    // large part was not read, the share of the listed code alone would hide it.
    r.listed = r.table && !(code.all >= 4096 && code.percent() < std::min(70.0, listed.percent()));
    r.decoded = (r.listed ? listed : code).percent();

    // level of each instruction set in each function: that of its best reached use
    vector<std::pair<const Fn *, std::map<int, Use>>> uses;
    std::map<int, std::pair<int, int>> count; // set: functions reached without a check, functions behind one
    bool any = false, checked = false, exported = false, loose = false;
    for (auto &f : a.functions) {
        if (!a.newer(f))
            continue;
        std::map<int, Use> best;
        for (auto &b : f.blocks)
            for (auto &x : b.code) {
                if (!x.isa || has >> x.isa & 1)
                    continue;
                if (noteOnly(x.isa)) {
                    r.notes |= 1u << x.isa;
                    continue;
                }
                int l = b.guard ? 1 : f.level;
                if (!l)
                    l = f.exported ? (f.named ? exportNamed : exportOnly) : f.unreadTable ? unreadTable : 0;
                Use &u = best[group(x.isa)];
                u.level = std::max(u.level, l);
                u.open |= f.level == 4 && (f.plain || f.steps >= 2) && !b.soft && !(f.isas >> AVX512 & 1);
            }
        for (auto &[isa, u] : best) {
            if (u.level >= 2)
                count[isa].first++, loose = true;
            if (u.level == 1)
                count[isa].second++, checked = true;
            exported |= u.level == exportOnly || u.level == exportNamed;
            any = true;
        }
        if (!best.empty())
            uses.push_back({&f, std::move(best)});
    }
    Symbols symbols;
    if (!uses.empty()) {
        symbols.load(a.image, place, folder);
        if (symbols.found())
            a.symbols = &symbols;
    }
    if (a.runtimePow)
        r.remarks.push_back(
            "pow() of the Microsoft runtime runs one AVX move without a check, only for a signalling NaN");
    if (r.notes)
        r.remarks.push_back("also uses " + isaNames(r.notes) + ", which is not judged");
    if (int level = any ? goLevel(a.image.f) : 0) {
        const string cpu = "x86-64-v" + std::to_string(level);
        if (findCpu(cpu)->has & ~has)
            r.remarks.push_back("the program says that it only runs on processors with " + cpu);
    }
    if ((r.listed || code.all >= 4096) && r.decoded < 70)
        r.remarks.push_back(
            "a large part of the code was not read, newer instructions in it are not noticed");
    // Tables read as code give a few such bytes: at most 1 in 7 in 4,393 files
    const bool apx = a.apx * 4 >= std::max<u64>(a.badDecodes, 1);
    if (apx)
        r.remarks.push_back(
            "has code for APX, which only the newest processors run, and that code cannot be read");
    bool polite = loose && a.stopsPolitely();
    // The standard library checks before its own vector code. A few unchecked uses of the same instruction
    // set are then more likely checks that the analysis lost.
    auto clear = [&](int isa) { return 2 * count[isa].first > count[isa].second; };

    for (auto &[f, best] : uses) {
        Finding d;
        d.rva = f->a;
        d.name = f->name == "ord" ? "" : printable(f->name);
        int level = -4;
        IsaSet alarm = 0, all = 0;
        for (auto &[isa, u] : best) {
            all |= 1u << isa;
            level = std::max(level, u.level);
            if (!polite && (a.asksCpu ? u.open : u.level >= 2 && clear(isa)))
                alarm |= 1u << isa;
        }
        d.isas = alarm ? alarm : all;
        if (alarm) {
            d.result = Result::NoCheck;
            d.why = level == 4   ? "runs at start-up"
                    : level == 3 ? "called from an exported function"
                                 : "called through a pointer";
        } else if (level >= 2) {
            d.result = Result::Undecided;
            d.why = polite       ? "the program says it stops on an old processor"
                    : !a.asksCpu ? "other uses in this file are checked"
                    : level == 4 ? "reached from start-up, but a check on the way may have been missed"
                    : level == 3 ? "reached from an export, whose caller may check"
                                 : "reached through a pointer, which a check may have set";
        } else if (level == 1) {
            d.result = Result::CheckFound;
        } else if (level == exportOnly || level == exportNamed) {
            d.result = Result::Undecided;
            d.why = level == exportNamed ? "only exported, and its name says which processor it is for"
                                         : "only exported, so the caller has to check";
        } else {
            d.why =
                level == unreadTable ? "only in a table that nothing reads" : "nothing in the file calls it";
        }
        // BMI2 hides behind BMI1 in the counting above
        for (auto &b : f->blocks)
            for (auto &x : b.code) {
                if (!x.isa || has >> x.isa & 1 || noteOnly(x.isa) || !(d.isas >> group(x.isa) & 1))
                    continue;
                bool here = d.result == Result::CheckFound || !b.guard;
                if (here && (!d.at || x.rva < d.at))
                    d.at = x.rva;
            }
        if (d.isas >> BMI1 & 1) {
            IsaSet real = 0;
            for (auto &b : f->blocks)
                for (auto &x : b.code)
                    if (x.isa == BMI1 || x.isa == BMI2)
                        real |= 1u << x.isa;
            d.isas = (d.isas & ~(1u << BMI1)) | (real & ~has);
        }
        if (d.at)
            d.text = disassemble(a.image, d.at);
        if (a.symbols) {
            d.origin = symbols.at(d.at ? d.at : d.rva);
            for (string *s : {&d.origin.function, &d.origin.source, &d.origin.object, &d.origin.library})
                *s = printable(*s);
            if (d.name.empty())
                d.name = printable(symbols.name(d.rva));
        }
        if (d.result == Result::CheckFound) {
            for (size_t b = 0; b < f->blocks.size() && f->level != 1; b++)
                for (auto &x : f->blocks[b].code)
                    if (x.rva == d.at && !d.check)
                        d.check = checkBefore(a, *f, (int)b);
            for (auto &b : f->blocks)
                if (b.test && !d.check && f->level != 1)
                    d.check = b.code.back().rva;
            if (f->level == 1)
                d.path = callPath(a, *f, false, &d.check);
        } else if (level >= 2)
            d.path = callPath(a, *f, a.asksCpu && f->plain && alarm, nullptr);
        if (d.result == Result::Undecided && level >= 2) {
            possibleChecks(a, *f, d);
            d.searched = !a.searchedEnough();
        }
        if (d.result == Result::NoCheck)
            r.noCheck |= d.isas;
        if (d.result == Result::Undecided)
            r.undecided |= d.isas;
        r.findings.push_back(std::move(d));
    }
    if (a.searchedEnough())
        r.remarks.push_back("too many branches to look for the check in front of every function");
    std::stable_sort(r.findings.begin(), r.findings.end(),
                     [](auto &x, auto &y) { return x.result < y.result; });

    r.parts = partsOf(r.findings);
    if (!symbols.fault.empty())
        r.remarks.push_back(printable(symbols.wanted) + " " + symbols.fault + ", so it gives no names");
    else if ((loose || exported) && !symbols.found() && !symbols.wanted.empty())
        r.remarks.push_back("with " + printable(symbols.wanted) +
                            " next to it, the report names functions and the library they are from");
    if (!any)
        r.verdict = apx ? Verdict::Undecided : Verdict::Nothing;
    else if (r.noCheck)
        r.verdict = Verdict::Alarm;
    else if (loose || exported || apx)
        r.verdict = Verdict::Undecided;
    else
        r.verdict = checked ? Verdict::Checked : Verdict::NoCaller;
    // Older Go programs have neither an unwind table nor relocations, and nearly nothing in them is found
    if (r.verdict == Verdict::Nothing && !r.listed && code.all >= 4096 && r.decoded < 25) {
        r.verdict = Verdict::NotChecked;
        r.why = r.table ? "most of its code is in no unwind table and could not be found"
                        : "no unwind table, and most of its functions could not be found";
    }
    return r;
}
