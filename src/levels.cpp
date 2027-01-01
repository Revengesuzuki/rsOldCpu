// How each function is reached, and whether a CPU check stands in the way
#include "analysis.hpp"
#include <algorithm>

// The order in an unordered set differs from one compiler to the next, and it would decide which of several
// ways to a function the report shows.
static vector<u32> sorted(const std::unordered_set<u32> &set) {
    vector<u32> all(set.begin(), set.end());
    std::sort(all.begin(), all.end());
    return all;
}

// Can some outcome of the feature tests keep block B from running? Least fixpoint of
// "B stays reachable": any successor at an ordinary branch, every successor at a feature branch.
void Analysis::guards(Fn &f, vector<char> &tb, int en) {
    vector<char> g;
    solve(f, tb, en, g);
    for (size_t b = 0; b < f.blocks.size(); b++) {
        f.blocks[b].guard = g[b];
        f.blocks[b].test = tb[b];
    }
}

void Analysis::solve(Fn &f, vector<char> &tb, int en, vector<char> &out) {
    int n = f.blocks.size();
    bool any = false;
    out.assign(n, 0);
    for (int b = 0; b < n; b++)
        any |= tb[b];
    if (!any)
        return;
    vector<vector<int>> suc(n), pre(n);
    vector<char> feat(n), leave(n);
    for (int b = 0; b < n; b++) {
        auto &l = f.blocks[b].code.back();
        suc[b] = f.blocks[b].next;
        int dz = decided(f.blocks[b]);
        if (dz >= 0)
            suc[b].erase(suc[b].begin() + dz);
        else if (tb[b]) {
            feat[b] = 1;
            if (l.op == Op::Jcc && suc[b].size() < 2)
                leave[b] = 1;
        }
        std::sort(suc[b].begin(), suc[b].end());
        suc[b].erase(std::unique(suc[b].begin(), suc[b].end()), suc[b].end());
        for (int s : suc[b])
            pre[s].push_back(b);
    }
    vector<char> live(n), easy(n);
    auto walk = [&](vector<char> &v, bool stop) {
        vector<int> st{en};
        v[en] = 1;
        while (!st.empty()) {
            int b = st.back();
            st.pop_back();
            if (stop && feat[b])
                continue;
            for (int s : suc[b])
                if (!v[s]) {
                    v[s] = 1;
                    st.push_back(s);
                }
        }
    };
    walk(live, false);
    walk(easy, true);
    // Block B goes backwards to every block that cannot avoid it. What one of those cannot avoid, B gets as
    // well, so a block that has been settled as reachable ends the search. A block with one way in shares the
    // answer of the block in front of it.
    vector<int> cnt(n), mark(n, -1);
    vector<char> open = easy; // settled: nothing keeps it from running
    vector<char> known = easy;
    auto settle = [&](int B) {
        known[B] = 1;
        if (!live[B])
            return false;
        for (int p : pre[B])
            if (open[p] && !feat[p])
                return true;
        if (pre[B].size() == 1 && B != en) {
            int p = pre[B][0];
            if (feat[p] && (leave[p] || suc[p].size() > 1))
                return false;
            if (known[p] && p != B)
                return open[p] != 0;
        }
        vector<int> st{B}, touched;
        mark[B] = B;
        bool reached = B == en;
        while (!st.empty() && !reached) {
            int b = st.back();
            st.pop_back();
            spend(2 + pre[b].size() / 8); // far apart in memory
            for (int p : pre[b]) {
                if (mark[p] == B)
                    continue;
                if (feat[p]) {
                    if (!cnt[p])
                        touched.push_back(p);
                    if (leave[p] || ++cnt[p] < (int)suc[p].size())
                        continue;
                }
                mark[p] = B;
                st.push_back(p);
                reached |= p == en || open[p];
            }
        }
        for (int p : touched)
            cnt[p] = 0;
        return reached;
    };
    // in the order in which the blocks are reached, so that the block in front is settled first
    vector<int> order{en};
    vector<char> listed(n);
    listed[en] = 1;
    for (size_t k = 0; k < order.size(); k++)
        for (int s : suc[order[k]])
            if (!listed[s]) {
                listed[s] = 1;
                order.push_back(s);
            }
    for (int b : order)
        if (!known[b])
            open[b] = settle(b);
    for (int b = 0; b < n; b++)
        out[b] = !open[b];
}

void Analysis::run() {
    ZydisDecoderInit(&decoder, x86() ? ZYDIS_MACHINE_MODE_LEGACY_32 : ZYDIS_MACHINE_MODE_LONG_64,
                     x86() ? ZYDIS_STACK_WIDTH_32 : ZYDIS_STACK_WIDTH_64);
    readDirectories();
    buildPending();
    if (x86() && !tangled)
        fillGaps();
    if (tangled)
        return;
    // a jump table that is read past its end can lead into the middle of an instruction
    std::sort(apxPlaces.begin(), apxPlaces.end());
    vector<bool> inside(apxPlaces.size());
    if (!apxPlaces.empty())
        for (auto &f : functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    for (auto p = std::upper_bound(apxPlaces.begin(), apxPlaces.end(), x.rva);
                         p != apxPlaces.end() && *p < x.rva + x.len; ++p)
                        inside[p - apxPlaces.begin()] = true;
    apx = std::count(inside.begin(), inside.end(), false);
    cutDeadCalls();
    dropJunk();
    noteRuntimePow();
    findInitialisers();
    if (tangled)
        return;
    collectGlobals();
    trackAll();
    asksCpu = ownCpuCheck();
    assignLevels();
    findPlainPaths();
    countFreeSteps();
    rankUnreferenced();
}

void Analysis::buildPending() {
    auto nextPointer = [&] {
        while (todo.empty() && !later.empty() && !tangled) {
            u32 p = *later.begin();
            later.erase(later.begin());
            // else a jump table leads there, or it is a function already, or data between the code
            if (!read.count(p) && looksLikeCode(p))
                todo.insert(p);
        }
    };
    nextPointer();
    while (!todo.empty()) {
        u32 a = *todo.begin();
        todo.erase(todo.begin());
        buildFunction(a);
        if (overlapping()) {
            tangled = true;
            todo.clear();
        }
        nextPointer();
    }
}

// x86: does it read as instructions that a compiler writes, up to the end of a function or for a while?
// Relocated constants have to lie inside of instructions. Tables of pointers do not pass.
bool Analysis::looksLikeCode(u32 at) {
    Ins x;
    for (int n = 0; n < 64; n++, at += x.len) {
        if (!decode(at, x) || neverCompiled(x))
            return false;
        for (u32 k = 0; k < x.len; k++)
            if (relocs.count(at + k) && (!k || k + 4 > x.len || (!x.ref && !x.glob)))
                return false;
        if (x.op == Op::Ret || x.op == Op::Jmp || x.op == Op::JmpIndirect || x.op == Op::Stop)
            return true;
    }
    return true;
}

// x86: functions that nothing refers to are in no table. Relocated constants outside of all known code show
// where they are. They matter because they may write a variable that other code tests.
void Analysis::fillGaps() {
    vector<u32> constants;
    for (u32 a : relocs)
        if (u64 v; image.exec(a) && image.pointer(a, v) && !image.exec(u32(v - image.base)))
            constants.push_back(a);
    std::sort(constants.begin(), constants.end());
    u32 known = 0; // everything before it is done
    // Where the last search began and how far it came. The next one goes on there when no code was read
    // since.
    u32 begin = ~0u, reached = 0;
    bool padding = true;
    for (u32 a : constants) {
        known = std::max(known, image.sec(a)->va);
        gap = a;
        readTo = std::min<u32>(a, covered.size());
        while (readTo > known && !covered[readTo - 1])
            readTo--;
        while (!tangled && !(a < covered.size() && covered[a])) {
            u32 p = std::min<u32>(a, covered.size());
            if (p > known)
                p = std::max(known, readTo);
            if (p == begin)
                p = reached;
            else
                begin = p, padding = true;
            // padding and jump tables between functions
            for (u8 c = 0; padding && p < a && image.rd(p, c);)
                if (u64 v; relocs.count(p) && image.pointer(p, v) && image.exec(u32(v - image.base)))
                    p += 4;
                else if (c == 0xcc || c == 0x90 || !c)
                    p++;
                else
                    padding = false;
            while (p < a && !looksLikeCode(p))
                p = (p | 15) + 1, padding = false;
            reached = p;
            known = p + 1;
            if (p >= a)
                break;
            buildFunction(p);
            buildPending();
        }
        known = std::max(known, a);
    }
    gap = 0;
}

// Without an unwind table nobody knows where a function ends, and each one may be read into the next.
// Of 2,197 files the densest had 0.35 instructions in a byte of code. With a table it happens as well: GCC
// moves the rare parts of its functions away, and each jump into such a part reads the rest of it again.
// Python 3.14 has 1.2 instructions in a byte that way.
bool Analysis::overlapping() {
    if (functions.empty())
        return false;
    // in a damaged or malicious file many sections can show the same bytes
    farthest = std::max(farthest, functions.back().b);
    if (instructions <= 1000000)
        return false;
    auto &s = image.s;
    for (; image.ordered && passed < s.size() && s[passed].va + s[passed].rsz <= farthest; passed++)
        passedCode += s[passed].x ? s[passed].rsz : 0;
    u64 bytes = passedCode;
    for (size_t k = passed; k < s.size() && (!image.ordered || farthest > s[k].va); k++)
        if (s[k].x && farthest > s[k].va)
            bytes += std::min(farthest - s[k].va, s[k].rsz);
    bytes = std::min<u64>(bytes, image.f.size());
    return instructions > 1000000 + (pdata.empty() ? bytes / 2 : bytes);
}

// pow() of the Microsoft runtime runs one AVX move without a check, only for a signalling NaN. It is
// in many files and nobody but Microsoft can change it, so it is a note and no alarm.
void Analysis::noteRuntimePow() {
    for (auto &f : functions)
        if (f.isas) {
            u64 h = 1469598103934665603ull;
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    h = (h ^ x.mn) * 1099511628211ull;
            if (h == 0x29e91c4b1af97b96ull) {
                runtimePow = true;
                f.isas = 0;
                for (auto &b : f.blocks)
                    for (auto &x : b.code) {
                        x.dropped = x.isa != NONE;
                        x.isa = NONE;
                    }
            }
        }
}

// Code that runs before main: _initterm(first, last), and the constructor lists of MinGW between -1 and 0
void Analysis::findInitialisers() {
    for (size_t k = 0; k < functions.size(); k++)
        for (auto &b : functions[k].blocks) {
            i64 c = -1, dx = -1;
            for (auto &x : b.code) {
                if (x.op == Op::Lea && x.glob) {
                    if (x.dst == 1)
                        c = x.disp;
                    if (x.dst == 2)
                        dx = x.disp;
                }
                if (x86() && x.op == Op::Push)
                    dx = c, c = x.ref ? x.ref : -1;
                if (x.op == Op::Call || x.op == Op::CallIndirect) {
                    string nm = x.op == Op::Call ? importThunk(x.tgt)
                                                 : (x.glob && imports_.count(x.disp) ? imports_[x.disp] : "");
                    bool st = nm.empty() && x.op == Op::Call && c > 0 && dx > c && dx - c < 200000 &&
                              (dx - c) % image.step == 0 && !image.exec(c) && [&] {
                                  u64 z = 1;
                                  return image.pointer(u32(c), z) && z == 0;
                              }();
                    if ((nm == "_initterm" || nm == "_initterm_e" || st) && c > 0 && dx > c &&
                        dx - c < 200000 && lists.insert({c, dx}).second) {
                        spend(dx - c);
                        vector<u32> v;
                        bool good = true;
                        for (i64 a = c; a < dx; a += image.step) {
                            u64 q;
                            if (!image.pointer(u32(a), q)) {
                                good = false;
                                break;
                            }
                            if (!q)
                                continue;
                            if ((!relocs.count(a) && !(x86() && relocs.empty())) ||
                                !image.exec(q - image.base)) {
                                good = false;
                                break;
                            }
                            v.push_back(q - image.base);
                        }
                        if (good)
                            for (u32 a : v) {
                                buildFunction(a);
                                if ((tangled = overlapping()))
                                    return;
                                if (initialisers.insert(a).second)
                                    roots.push_back(a);
                            }
                    }
                    c = dx = -1;
                }
            }
        }
    buildPending();
    if (relocs.empty())
        for (auto &z : image.s)
            if (!z.x)
                for (u32 a = z.va; a + image.step <= z.va + std::min(z.vsz, z.rsz); a += image.step) {
                    u64 v;
                    if (image.pointer(a, v) && v > image.base && v < image.base + image.size &&
                        (indexOf.count(u32(v - image.base)))) {
                        relocs.insert(a);
                        dataPointers.insert(u32(v - image.base));
                    }
                }
    // x86: -1 and 0 around function pointers are common, so the start-up code has to call through the list
    std::unordered_set<u32> called;
    for (auto &f : functions)
        for (auto &b : f.blocks)
            for (auto &x : b.code)
                if (x.table && x.op == Op::CallIndirect)
                    called.insert(x.ref);
    for (u32 a : sorted(relocs)) {
        u64 m, v;
        const u32 step = image.step;
        const u64 none = x86() ? 0xffffffff : ~0ull;
        if (image.pointer(a - step, m) && m == none && !relocs.count(a - step) && [&] {
                if (x86() && !called.count(a - step))
                    return false;
                u32 q = a;
                while (relocs.count(q))
                    q += step;
                u64 z = 1, y = 0;
                return image.pointer(q, z) && !z && image.pointer(q + step, y) && y == none;
            }())
            for (u32 q = a; image.pointer(q, v) && v && relocs.count(q) && image.exec(u32(v - image.base));
                 q += step) {
                u32 t = v - image.base;
                buildFunction(t);
                if ((tangled = overlapping()))
                    return;
                roots.push_back(t);
                initialisers.insert(t);
            }
    }
    buildPending();
}

// Globals that are written, whose address is taken, and pointer tables
void Analysis::collectGlobals() {
    for (auto &f : functions)
        for (auto &b : f.blocks)
            for (auto &x : b.code)
                if (x.glob && !image.exec(x.disp)) {
                    if (x.mw)
                        written.insert(x.disp);
                    if (x.op == Op::Lea)
                        addressed.insert(x.disp);
                    if (x.op == Op::Lea || x.mr)
                        nodes.insert(x.disp);
                }
    if (x86())
        for (auto &f : functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    if (x.ref && !image.exec(x.ref)) {
                        nodes.insert(x.ref);
                        addressed.insert(x.ref);
                    }
    // x86: most relocated constants lie in instructions, and those have just been looked at
    std::unordered_set<u32> seen;
    if (x86())
        for (auto &f : functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    if (x.ref || x.glob)
                        for (u32 k = 1; k < x.len; k++)
                            if (relocs.count(x.rva + k))
                                seen.insert(x.rva + k);
    for (u32 a : relocs) {
        u64 v;
        if (!seen.count(a) && image.pointer(a, v) && v > image.base && v < image.base + image.size &&
            !image.exec(u32(v - image.base))) {
            nodes.insert(u32(v - image.base));
            addressed.insert(u32(v - image.base));
        }
    }
    // x86: code that reads one pointer does not reach the pointers behind it
    if (x86())
        for (auto &f : functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    if (x.glob && x.mr && relocs.count(u32(x.disp)) && !addressed.count(u32(x.disp)) &&
                        (x.mn == ZYDIS_MNEMONIC_MOV || x.mn == ZYDIS_MNEMONIC_PUSH ||
                         x.mn == ZYDIS_MNEMONIC_CALL || x.mn == ZYDIS_MNEMONIC_JMP))
                        nodes.insert(u32(x.disp) + 4);
    for (u32 a : sorted(relocs))
        if (!image.exec(a))
            slots[nodeOf(a)].push_back(a);
}

// Can CPU information reach this function?
bool Analysis::needsTracking(Fn &f) {
    if (f.cpuid)
        return true;
    if (!otherModules.empty()) {
        bool nw = false, fo = false;
        for (auto &b : f.blocks)
            for (auto &x : b.code) {
                nw |= x.isa && !(allow >> x.isa & 1);
                if (x.op == Op::Call || (x.op == Op::Lea && x.glob))
                    if (auto it = indexOf.find(u32(x.op == Op::Call ? x.tgt : x.disp)); it != indexOf.end())
                        nw |= newer(functions[it->second]);
                fo |= x.op == Op::Call ? otherModuleThunk(x.tgt)
                                       : x.mr && x.glob && otherModules.count(u32(x.disp));
            }
        if (nw && fo)
            return true;
    }
    if (auto q = argColours.find(f.a); q != argColours.end() && q->second)
        return true;
    if (auto q = argMemory.find(f.a); q != argMemory.end() && !q->second.empty())
        return true;
    for (auto &b : f.blocks) {
        if (decided(b) >= 0 || alias)
            return true;
        for (auto &x : b.code) {
            if (x86() && x.imm && x.mn == ZYDIS_MNEMONIC_TEST && u32(x.iv) >= 0x10000)
                return true;
            if (x.ref) {
                auto g = cpuGlobals.lower_bound(x.ref);
                if (g != cpuGlobals.end() && *g < x.ref + 128)
                    return true;
            }
            if (x.glob && (x.mr || x.op == Op::Lea)) {
                if (isCpuGlobal(x.disp))
                    return true;
                auto g = cpuGlobals.lower_bound(u32(x.disp));
                if (x.op == Op::Lea && g != cpuGlobals.end() && *g < x.disp + 128)
                    return true;
                if (x.op == Op::Mov && relocs.count(u32(x.disp))) {
                    u64 v;
                    if (image.pointer(u32(x.disp), v) && v > image.base && v < image.base + image.size) {
                        auto g = cpuGlobals.lower_bound(u32(v - image.base));
                        if (g != cpuGlobals.end() && *g < v - image.base + 64)
                            return true;
                    }
                }
            }
            if (x.op == Op::Call || ((x.op == Op::Jmp || x.op == Op::Jcc) && x.tgt != f.a)) {
                auto q = returns.find(x.tgt);
                if (q != returns.end() && (q->second & 1))
                    return true;
                auto p = outPointers.find(x.tgt);
                if (p != outPointers.end() && !p->second.empty())
                    return true;
                if (x.op == Op::Call && callee(x.tgt).feature)
                    return true;
            }
            if (x.op == Op::CallIndirect && x.glob && imports_.count(x.disp) && featImport(imports_[x.disp]))
                return true;
            if (x.op == Op::Call && callee(x.tgt).exported)
                return true;
            if (x.glob && x.mr && relocs.count(u32(x.disp))) {
                u64 v;
                if (image.pointer(u32(x.disp), v) && v > image.base && v < image.base + image.size) {
                    u32 t = u32(v - image.base);
                    if (!image.exec(t) && relocs.count(t) && image.pointer(t, v) && v > image.base &&
                        v < image.base + image.size)
                        t = u32(v - image.base);
                    if (image.exec(t)) {
                        auto q = returns.find(t);
                        if (q != returns.end() && (q->second & 1))
                            return true;
                    }
                }
            }
        }
    }
    return false;
}

// CPU information through the whole program, to a fixpoint
void Analysis::trackAll() {
    for (size_t k = 0; k < functions.size(); k++)
        for (size_t b = 0; b < functions[k].blocks.size(); b++)
            for (auto &x : functions[k].blocks[b].code)
                if (x.glob && x.mw && !image.exec(x.disp)) {
                    u8 v = 0;
                    image.rd(u32(x.disp), v);
                    globalWrites.push_back(
                        {u32(x.disp), (u32)k, (u32)b, x.op == Op::Mov && x.imm && u8(x.iv) != v});
                }
    std::sort(globalWrites.begin(), globalWrites.end(), [](auto &x, auto &y) { return x.a < y.a; });
    // small leaf helpers such as "flags & bit" need a summary before their callers run
    for (auto &f : functions)
        if (f.blocks.size() <= 6)
            track(f, false);
    int rounds = 0;
    do {
        changed = false;
        for (auto &f : functions)
            if (f.feat || needsTracking(f)) {
                f.feat = true;
                track(f, false);
            }
        switches();
    } while (changed && ++rounds < 12);
    for (auto &f : functions) {
        if (f.feat) {
            track(f, true);
        } else
            for (size_t k = 0; k < f.blocks.size(); k++)
                for (auto &x : f.blocks[k].code) {
                    if (x.op == Op::Lea && x.glob && indexOf.count(x.disp) && image.exec(x.disp))
                        f.ptrs.push_back({(int)k, (u32)x.disp});
                    if (x.glob && (x.op == Op::Lea || x.mr) && !image.exec(x.disp) && readsPointers(x))
                        f.data.push_back({(int)k, nodeOf(x.disp)});
                    if (x.ref && !x.table && x.op != Op::Lea && image.exec(x.ref) && indexOf.count(x.ref))
                        f.ptrs.push_back({(int)k, x.ref});
                    if (x.ref && x.op != Op::Lea && !image.exec(x.ref) && readsPointers(x))
                        f.data.push_back({(int)k, nodeOf(x.ref)});
                }
        for (size_t k = 0; k < f.blocks.size(); k++)
            for (auto &x : f.blocks[k].code)
                if ((x.op == Op::Call || x.op == Op::Jmp || x.op == Op::Jcc) && x.tgt != f.a &&
                    indexOf.count(x.tgt))
                    f.calls.push_back(
                        {x.op == Op::Jcc && f.blocks[k].test && &x == &f.blocks[k].code.back() ? -1 : (int)k,
                         x.tgt});
    }
}

// Does the program ask about the CPU itself, apart from the start-up code of the compiler runtime?
bool Analysis::ownCpuCheck() {
    static const std::set<string> crt{"7b7c5846f24c1418", "735c62b803caa9d7", "56604bfbbd30269f",
                                      "ae9e6365d305772a", "b965094652e9f378", "25da571bc8dab4c1"};
    // x86: the SSE2 test of Visual C++ 2008 and 2010
    static const std::set<string> crt32{"2f92786373a2849a", "a89a84320d6f29d8"};
    // x86: __isa_available_init comes in dozens of builds, and all of them look for the same Atom models
    auto atoms = [](const Fn &f) {
        bool mask = false, model = false;
        for (auto &b : f.blocks)
            for (auto &x : b.code) {
                mask |= u32(x.iv) == 0x0fff3ff0;
                model |= u32(x.iv) == 0x000106c0;
            }
        return mask && model;
    };
    for (auto &f : functions)
        if (f.cpuid) {
            u64 h = 1469598103934665603ull;
            for (auto &b : f.blocks)
                for (auto &x : b.code)
                    h = (h ^ x.mn) * 1099511628211ull;
            char t[20];
            snprintf(t, 20, "%016llx", (unsigned long long)h);
            if (x86() ? !crt32.count(t) && !atoms(f) : !crt.count(t))
                return true;
        }
    {
        std::set<u32> seen;
        for (auto &f : functions)
            for (auto &b : f.blocks)
                for (auto &x : b.code) {
                    if (x.op == Op::Cpuid)
                        seen.insert(x.rva);
                }
        std::map<u32, u32> cov;
        for (auto &f : functions)
            for (auto &b : f.blocks)
                if (!b.code.empty())
                    cov[b.a] = std::max(cov[b.a], b.code.back().rva + b.code.back().len);
        for (auto &z : image.s)
            if (z.x)
                for (u32 a = z.va; a + 2 < z.va + z.rsz; a++) {
                    const u8 *p = image.at(a, 2);
                    if (!p || p[0] != 0x0f || p[1] != 0xa2 || seen.count(a))
                        continue;
                    auto it = cov.upper_bound(a);
                    if (it != cov.begin() && a < (--it)->second)
                        continue;
                    return true;
                }
    }
    if (asksOther)
        return true;
    for (auto &x : imports_)
        if (featImport(x.second) && x.second[0] != 'I' && !asksWindows(x.second))
            return true;
    for (auto &f : functions)
        for (auto &b : f.blocks)
            for (size_t k = 0; k < b.code.size(); k++) {
                auto &x = b.code[k];
                string nm = x.op == Op::Call ? importThunk(x.tgt)
                                             : (x.op == Op::CallIndirect && x.glob && imports_.count(x.disp)
                                                    ? imports_[x.disp]
                                                    : "");
                const bool asks = asksWindows(nm);
                if (!asks && nm != "GetEnabledXStateFeatures" && nm != "RtlGetEnabledExtendedFeatures")
                    continue;
                const i64 w = constantInCx(b, k);
                if (!asks || (w != 23 && w != 10 && w != -1 && w >= 6 && w != 12))
                    return true;
            }
    return false;
}

// The constant that the code in front of instruction K puts into ECX, or -1
i64 Analysis::constantInCx(const Blk &b, size_t k) {
    for (; k-- > 0; spend(1))
        if (b.code[k].wr >> 1 & 1)
            return b.code[k].op == Op::Mov && b.code[k].imm ? b.code[k].iv : -1;
    return -1;
}

void Analysis::raise(u32 t, int l, u32 fr) {
    auto it = indexOf.find(t);
    if (it == indexOf.end())
        return;
    Fn &f = functions[it->second];
    if (l > f.level) {
        f.level = l;
        f.from = fr;
        queue[l].push_back({false, (u32)it->second});
    }
}

void Analysis::raiseTable(u32 d, int l, u32 fr) {
    if (!slots.count(d))
        return;
    auto it = nodeLevel.find(d);
    if (it == nodeLevel.end() || l > it->second) {
        nodeLevel[d] = l;
        nodeFrom[d] = fr;
        queue[l].push_back({true, d});
    }
}

void Analysis::spreadOnce() {
    for (int l = 4; l >= 0; l--)
        while (!queue[l].empty()) {
            auto [isd, k] = queue[l].back();
            queue[l].pop_back();
            if (isd) {
                if (nodeLevel[k] != l)
                    continue;
                for (u32 a : slots[k]) {
                    u64 v;
                    if (!image.pointer(a, v) || v <= image.base || v >= image.base + image.size)
                        continue;
                    u32 t = v - image.base;
                    if (image.exec(t))
                        raise(t, std::min(l, 2), k);
                    else
                        raiseTable(nodeOf(t), std::min(l, 2), k);
                }
                continue;
            }
            Fn &f = functions[k];
            if (f.level != l)
                continue;
            for (auto &c : f.calls)
                raise(c.second, (c.first < 0 || f.blocks[c.first].guard) ? std::min(l, 1) : l, f.a);
            for (auto &c : f.ptrs)
                raise(c.second, (c.first < 0 || f.blocks[c.first].guard) ? std::min(l, 1) : std::min(l, 2),
                      f.a);
            for (auto &c : f.data)
                raiseTable(c.second,
                           (c.first < 0 || f.blocks[c.first].guard) ? std::min(l, 1) : std::min(l, 2), f.a);
        }
}

void Analysis::spread() {
    for (int z = 0; z < 50; z++) {
        bool any = false;
        for (auto &v : queue)
            any |= !v.empty();
        if (!any)
            break;
        spreadOnce();
    }
}

// 4 start-up path, 3 exported and used without a check inside, 2 through a pointer, 1 behind a check, 0 no
// caller
void Analysis::assignLevels() {
    for (u32 r : roots)
        raise(r, 4, 0);
    for (auto &e : exports_)
        if (startExport(e.second))
            raise(e.first, 4, 0);
    spread();
    // exports: outside callers are unknown. Seeds that carry no newer code themselves count as entry
    // points.
    {
        std::unordered_set<u32> used;
        for (auto &f : functions) {
            for (auto &c : f.calls)
                used.insert(c.second);
            for (auto &c : f.ptrs)
                used.insert(c.second);
        }
        for (u32 p : dataPointers)
            used.insert(p);
        for (int z = 0; z < 2; z++) {
            for (auto &e : exports_) {
                auto it = indexOf.find(e.first);
                if (it == indexOf.end())
                    continue;
                Fn &f = functions[it->second];
                if (!newer(f) && !jumpsToNewer(f) && !namesCpu(e.second) &&
                    (z ? f.level < 0 : !used.count(e.first)))
                    raise(e.first, 3, 0);
            }
            spread();
        }
    }
    for (auto &e : exports_) {
        auto it = indexOf.find(e.first);
        if (it == indexOf.end())
            continue;
        Fn &f = functions[it->second];
        f.named = namesCpu(e.second);
        if (f.level < 0) {
            f.level = 0;
            f.exported = true;
            queue[0].push_back({false, (u32)it->second});
        } else if (f.level <= 2)
            f.exported = true;
    }
    spread();
}

// plain paths: direct calls from start-up or an export with no branch that might be a feature test
void Analysis::findPlainPaths() {
    for (auto &f : functions) {
        vector<char> t, g;
        for (auto &b : f.blocks)
            t.push_back(b.maybe = (b.likely = maybeFeatureTest(b)) || b.test);
        if (!f.blocks.empty())
            solve(f, t, entry(f), g);
        for (size_t b = 0; b < f.blocks.size(); b++)
            f.blocks[b].soft = g[b] || f.blocks[b].guard;
    }
    vector<u32> st;
    auto go = [&](u32 t, u32 fr) {
        auto it = indexOf.find(t);
        if (it != indexOf.end() && !functions[it->second].plain && functions[it->second].level >= 3) {
            functions[it->second].plain = true;
            functions[it->second].plainFrom = fr;
            st.push_back(it->second);
        }
    };
    for (u32 r : roots)
        go(r, 0);
    for (auto &e : exports_)
        if (auto it = indexOf.find(e.first); it != indexOf.end() && !newer(functions[it->second]) &&
                                             !jumpsToNewer(functions[it->second]) &&
                                             functions[it->second].level >= 3 && !namesCpu(e.second))
            go(e.first, 0);
    while (!st.empty()) {
        Fn &f = functions[st.back()];
        st.pop_back();
        for (auto &c : f.calls)
            if (c.first >= 0 && !f.blocks[c.first].soft && !leaves(f, c))
                go(c.second, f.a);
    }
}

// or two call steps upwards that are free of possible feature tests, whatever comes before them
void Analysis::countFreeSteps() {
    vector<vector<int>> by(functions.size());
    for (size_t k = 0; k < functions.size(); k++)
        for (auto &c : functions[k].calls)
            if (auto it = indexOf.find(c.second); it != indexOf.end() && functions[k].level >= 3 &&
                                                  c.first >= 0 && !functions[k].blocks[c.first].soft &&
                                                  !leaves(functions[k], c))
                by[it->second].push_back((int)k);
    auto thunkish = [&](int k) {
        return functions[k].blocks.size() == 1 && functions[k].blocks[0].code.size() == 1;
    };
    for (size_t k = 0; k < functions.size(); k++) {
        Fn &f = functions[k];
        if (f.level < 3 || !newer(f))
            continue;
        std::set<std::pair<int, int>> seen{{(int)k, 0}};
        vector<std::pair<int, int>> st{{(int)k, 0}};
        while (!st.empty() && f.steps < 4) {
            auto [g, d] = st.back();
            st.pop_back();
            spend(20 * by[g].size());
            for (int u : by[g]) {
                // functions with newer code of their own belong to the same variant and prove nothing
                int e = d + (!thunkish(u) && !newer(functions[u]));
                if (u == (int)k)
                    continue;
                f.steps = std::max(f.steps, e);
                if (e < 4 && seen.insert({u, e}).second)
                    st.push_back({u, e});
            }
        }
    }
}

// tables nobody refers to, then functions nobody refers to
void Analysis::rankUnreferenced() {
    for (auto &d : slots)
        if (!nodeLevel.count(d.first)) {
            for (u32 a : d.second) {
                u64 v;
                if (image.pointer(a, v) && image.exec(u32(v - image.base))) {
                    auto it = indexOf.find(u32(v - image.base));
                    if (it != indexOf.end() && functions[it->second].level <= 0)
                        functions[it->second].unreadTable = true;
                }
            }
            raiseTable(d.first, 0, 0);
        }
    for (size_t k = 0; k < functions.size(); k++)
        if (functions[k].level < 0) {
            functions[k].level = 0;
            queue[0].push_back({false, (u32)k});
        }
    spread();
}

bool Analysis::jumpsToNewer(Fn &f) {
    if (f.blocks.size() != 1 || f.blocks[0].code.size() != 1 || f.blocks[0].code[0].op != Op::Jmp)
        return false;
    auto it = indexOf.find(f.blocks[0].code[0].tgt);
    return it != indexOf.end() && newer(functions[it->second]);
}
