// Follows CPU information through the code: registers, stack, globals, arguments, return values
#include "analysis.hpp"
#include <algorithm>
#include <bit>

// One pass over one function. Colours say where a value comes from: 1 CPUID or a CPU flag, 2 4 8 16 whatever
// argument 1 to 4 holds, 32 memory an argument points to, 64 address of another module's variable, 128 a
// value that another module gave.
struct Walk {
    Analysis &A;
    Fn &f;
    std::map<u32, std::set<i64>>::iterator am;
    std::unordered_map<i64, u8> stk;  // colours on the stack
    std::unordered_map<i64, Val> stv; // values on the stack
    vector<char> tb, tb0;             // blocks that end in a CPU test; tb0 without colours of arguments
    std::set<std::pair<int, u32>> refs;
    std::set<u32> sel, selD; // functions and tables picked with a CPU value
    u8 real = 1 | 32;        // colours that carry CPU information here
    u8 rc = 0;               // colours of the return value
    bool unset = false;      // x86: the flags come from high bits of a word that nothing sets
    bool fgn = false;        // tests a value of another module
    int k = 0;               // the current block, the state in it, last round
    State s;
    bool fin = false;

    Walk(Analysis &, Fn &);
    void run(bool rec);
    State block(int block, State state, bool last);
    void instruction(const Ins &x);
    void call(const Ins &x, bool ha, Val a);
    void write(const Ins &x, bool ha, Val a, Val sv, u8 c);
    void select(const Ins &x, bool ha, Val a, u8 c);
    void branch();
    void flagWord(const Ins &x, bool ha, Val a);
    bool address(const Ins &x, Val &o);
    void pickTable(i64 v);
    void refer(Val v);
    u8 load(Val a);
    void store(Val a, u8 c);
    void pass(u32 t, bool tail = false);
    u8 returned(u32 t, bool tail = false);
    std::pair<Val, u8> argument(int i, bool tail = false);
    void putAt(i64 at, Val v, u8 c);
};

int Analysis::argIndex(int q) {
    return q == 1 ? 0 : q == 2 ? 1 : q == 8 ? 2 : q == 9 ? 3 : -1;
}

bool Analysis::otherModuleThunk(u32 t) {
    auto it = indexOf.find(t);
    if (it == indexOf.end() || functions[it->second].blocks.empty())
        return false;
    auto &x = functions[it->second].blocks[0].code[0];
    return x.op == Op::JmpIndirect && x.glob && otherModules.count(u32(x.disp));
}

const Analysis::Callee &Analysis::callee(u32 t) {
    if (auto it = callees.find(t); it != callees.end())
        return it->second;
    Callee c;
    c.import = importThunk(t);
    c.feature = featImport(c.import);
    auto e = exports_.find(t);
    c.exported = e != exports_.end() && featImport(e->second);
    c.foreign = otherModuleThunk(t);
    auto f = indexOf.find(t);
    c.index = f == indexOf.end() ? -1 : f->second;
    if (x86() && c.index >= 0)
        for (auto &b : functions[c.index].blocks)
            if (!b.code.empty() && b.code.back().op == Op::Ret) {
                c.pops = u32(b.code.back().iv);
                break;
            }
    return callees.emplace(t, std::move(c)).first->second;
}

u32 Analysis::nodeOf(i64 a) {
    auto it = nodes.upper_bound(u32(a));
    return it == nodes.begin() ? u32(a) : *--it;
}

// x86: can this read of a variable or table give a code pointer? A constant that lies in front of a pointer
// table does not, and neither does a table of bytes or floats.
bool Analysis::readsPointers(const Ins &x) {
    if (!x86() || relocs.empty() || x.op == Op::Lea || (x.ref && !x.table))
        return true;
    switch (x.mn) {
    case ZYDIS_MNEMONIC_MOVZX:
    case ZYDIS_MNEMONIC_MOVSX:
    case ZYDIS_MNEMONIC_MOVSS:
    case ZYDIS_MNEMONIC_MOVSD:
    case ZYDIS_MNEMONIC_ADDSS:
    case ZYDIS_MNEMONIC_ADDSD:
    case ZYDIS_MNEMONIC_MULSS:
    case ZYDIS_MNEMONIC_MULSD:
    case ZYDIS_MNEMONIC_FLD:
        return false;
    default:
        break;
    }
    u32 from = x.table ? x.ref : u32(x.disp);
    for (u32 k = 0; k < (x.table ? 256u : 32u); k++)
        if (relocs.count(from + k))
            return true;
    return false;
}

u32 Analysis::liveArguments(Fn &f) {
    if (f.blocks.empty())
        return 0;
    if (f.liveArgs & 0x10000)
        return f.liveArgs & 0xffff;
    u32 out = 0;
    for (int q : {1, 2, 8, 9}) {
        std::set<int> v;
        vector<int> st{entry(f)};
        bool y = false;
        while (!st.empty() && !y && v.size() < 400) {
            int b = st.back();
            st.pop_back();
            if (!v.insert(b).second)
                continue;
            bool k = false;
            for (auto &x : f.blocks[b].code) {
                u32 rd = x.rd;
                if (x.mb == q || x.mi == q)
                    rd |= 1u << q;
                if (x.op == Op::Zero)
                    rd = 0;
                if (rd >> q & 1) {
                    y = true;
                    break;
                }
                if ((x.wr >> q & 1) || x.op == Op::Call || x.op == Op::CallIndirect) {
                    k = true;
                    break;
                }
            }
            if (!k && !y)
                for (int s : f.blocks[b].next)
                    st.push_back(s);
        }
        if (y)
            out |= 1u << q;
    }
    f.liveArgs = 0x10000 | out;
    return out;
}

// x86: the variable in "MOV reg, [variable]" in front of a compare or test of that register
const Ins *Analysis::loadedBefore(const Blk &b, int compare) {
    auto &c = b.code[compare];
    if (!x86() || c.mr || c.dst > 15 || (!c.imm && !(c.mn == ZYDIS_MNEMONIC_TEST && c.dst == c.src)))
        return nullptr;
    for (int k = compare - 1; k >= 0; k--)
        if (b.code[k].wr >> c.dst & 1) {
            auto &y = b.code[k];
            return y.op == Op::Mov && y.mr && y.glob ? &y : nullptr;
        }
    return nullptr;
}

int Analysis::decided(Blk &b) {
    alias = false;
    auto &l = b.code.back();
    if (l.op != Op::Jcc || b.next.size() != 2 || b.code.size() < 2)
        return -1;
    int ci = (int)b.code.size() - 2;
    while (ci > 0 && !b.code[ci].wf)
        ci--;
    auto &c = b.code[ci];
    i64 civ = c.iv;
    bool known = c.imm;
    if (!known) {
        int g = c.src < 16 ? c.src : c.dst;
        for (int k = ci - 1; k >= 0 && g < 16; k--)
            if (b.code[k].wr >> g & 1) {
                if (b.code[k].op == Op::Zero)
                    known = true, civ = 0;
                break;
            }
    }
    const Ins *from = &c;
    bool bits = false, bit = false;
    if (x86()) {
        bits = c.mn == ZYDIS_MNEMONIC_TEST;
        bit = c.mn == ZYDIS_MNEMONIC_BT;
        if (bits && !c.imm && c.dst == c.src)
            civ = -1, known = true;
        if (auto load = loadedBefore(b, ci))
            from = load;
    }
    if ((c.mn != ZYDIS_MNEMONIC_CMP && !bits && !bit) || !from->glob || !known || !from->mr || from->mw ||
        written.count(from->disp) || cpuGlobals.count(u32(from->disp)))
        return -1;
    auto z = image.sec(from->disp);
    if (!z)
        return -1;
    for (int k = 0; k < 16; k++) {
        if (addressed.count(u32(from->disp - k))) {
            alias = true;
            return -1;
        }
        if (k && written.count(u32(from->disp - k)))
            break; // another variable starts here
    }
    int32_t word = 0;
    if (!image.rd(u32(from->disp), word))
        word = 0;
    i64 v = word;
    if (!x86()) { // as much as the instruction reads, what follows is something else
        if (i64 all = 0; from->w == 64 && image.rd(u32(from->disp), all))
            v = all;
        if (from->w == 8)
            v = i8(v), civ = i8(civ);
        if (from->w == 16)
            v = i16(v), civ = i16(civ);
    }
    if (relocs.count(u32(from->disp)))
        return -1;
    if (x86() && (from->w == 8 || from->mn == ZYDIS_MNEMONIC_MOVZX))
        v = i8(v);
    if (bit) {
        if (l.mn != ZYDIS_MNEMONIC_JB && l.mn != ZYDIS_MNEMONIC_JNB)
            return -1;
        return (v >> (civ & 31) & 1) == (l.mn == ZYDIS_MNEMONIC_JB);
    }
    if (bits) {
        if (l.mn != ZYDIS_MNEMONIC_JZ && l.mn != ZYDIS_MNEMONIC_JNZ)
            return -1;
        return !(v & civ) == (l.mn == ZYDIS_MNEMONIC_JZ);
    }
    const i64 i = x86() ? int32_t(civ) : civ;
    bool t;
    switch (l.mn) {
    case ZYDIS_MNEMONIC_JB:
        t = (u64)v < (u64)i;
        break;
    case ZYDIS_MNEMONIC_JNB:
        t = (u64)v >= (u64)i;
        break;
    case ZYDIS_MNEMONIC_JBE:
        t = (u64)v <= (u64)i;
        break;
    case ZYDIS_MNEMONIC_JNBE:
        t = (u64)v > (u64)i;
        break;
    case ZYDIS_MNEMONIC_JZ:
        t = v == i;
        break;
    case ZYDIS_MNEMONIC_JNZ:
        t = v != i;
        break;
    case ZYDIS_MNEMONIC_JL:
        t = v < i;
        break;
    case ZYDIS_MNEMONIC_JNL:
        t = v >= i;
        break;
    case ZYDIS_MNEMONIC_JLE:
        t = v <= i;
        break;
    case ZYDIS_MNEMONIC_JNLE:
        t = v > i;
        break;
    default:
        return -1;
    }
    return t ? 1 : 0;
}

// cmp [switch], 0 with a switch that starts as 0
bool Analysis::zeroSwitch(Blk &b) {
    for (int k = (int)b.code.size() - 2; k >= 0; k--)
        if (b.code[k].wf) {
            auto &c = b.code[k];
            int32_t v = 0;
            image.rd(u32(c.disp), v);
            auto &l = b.code.back();
            if (auto load = loadedBefore(b, k)) {
                image.rd(u32(load->disp), v);
                return !v && load->w == 32 && (c.mn == ZYDIS_MNEMONIC_TEST || !c.iv) &&
                       (l.mn == ZYDIS_MNEMONIC_JZ || l.mn == ZYDIS_MNEMONIC_JNZ);
            }
            return c.mn == ZYDIS_MNEMONIC_CMP && c.glob && c.w == 32 && !v && (!c.imm || !c.iv) &&
                   (l.mn == ZYDIS_MNEMONIC_JZ || l.mn == ZYDIS_MNEMONIC_JNZ);
        }
    return false;
}

bool Analysis::isCpuGlobal(i64 a) {
    auto it = cpuGlobals.upper_bound(u32(a));
    return it != cpuGlobals.begin() && u32(a) - *--it < 4;
}

// x86: a variable that starts as 0 and is never written by its address
bool Analysis::unsetWord(i64 a) {
    u32 v = 0;
    image.rd(u32(a), v);
    return x86() && !v && !image.exec(u32(a)) && !written.count(u32(a)) && !relocs.count(u32(a)) &&
           !isCpuGlobal(a);
}

// blocks are in the order of their addresses, and some can lie in front of the start
int Analysis::entry(const Fn &f) {
    auto b = std::lower_bound(f.blocks.begin(), f.blocks.end(), f.a, [](auto &x, u32 a) { return x.a < a; });
    return b != f.blocks.end() && b->a == f.a ? int(b - f.blocks.begin()) : 0;
}

// a predicate: feature branches only, no stores, reads nothing but CPU flags
bool Analysis::pure(Fn &f) {
    for (auto &b : f.blocks)
        for (auto &x : b.code) {
            if (x.op == Op::CallIndirect || x.op == Op::JmpIndirect)
                return false;
            if (x.op == Op::Call || (x.op == Op::Jmp && !inside(f, x.tgt))) {
                auto q = returns.find(x.tgt);
                if (q == returns.end() || !(q->second & 1))
                    return false;
            }
            if (x.mr && x.op != Op::Pop && !(x.glob && isCpuGlobal(x.disp)) && x.mb != 4 &&
                !(x86() && x.mb == 5))
                return false;
            if (x.mw && x.mb != 4 && !(x86() && x.mb == 5))
                return false;
        }
    return true;
}

u32 Analysis::clobbered(Fn &f) {
    if (f.written)
        return f.written;
    // the stack cookie check runs just before RET and keeps the return value
    if (!f.blocks.empty() && f.blocks.size() <= 5) {
        auto &x = f.blocks[entry(f)].code[0];
        if (x.mn == ZYDIS_MNEMONIC_CMP && x.glob && x.mr && (x.dst == 1 || x.src == 1))
            return f.written = 1u << 1;
    }
    u32 m = 1;
    for (auto &b : f.blocks)
        for (auto &x : b.code) {
            m |= x.wr;
            if (x.op == Op::Cpuid)
                m |= 15;
            if (x.op == Op::Call || x.op == Op::CallIndirect || x.op == Op::JmpIndirect ||
                (x.op == Op::Jmp && !inside(f, x.tgt)) || (x.op == Op::Jcc && !inside(f, x.tgt)))
                m |= 0xf07;
        }
    return f.written = m;
}

bool Analysis::inside(Fn &f, u32 t) {
    return t >= f.a && t < f.b;
}

void Analysis::spill(std::unordered_map<i64, Val> &m, i64 a, Val v) {
    auto it = m.find(a);
    if (it == m.end()) {
        m[a] = v;
        again = true;
    } else if (!(it->second == v) && it->second.k != 9) {
        it->second = {9, 0};
        again = true;
    }
}

// Rule 7: a switch whose every change happens behind a CPU check tells the same as the check
void Analysis::switches() {
    for (size_t i = 0; i < globalWrites.size();) {
        size_t j = i;
        bool ok = false, all = true;
        for (; j < globalWrites.size() && globalWrites[j].a == globalWrites[i].a; j++) {
            bool g = functions[globalWrites[j].function].blocks[globalWrites[j].block].guard;
            if (globalWrites[j].set && g)
                ok = true;
            else
                all = false;
        }
        u32 a = globalWrites[i].a;
        i = j;
        if (!ok || !all || cpuGlobals.count(a))
            continue;
        bool al = relocs.count(a);
        for (int k = 0; k < 16 && !al; k++) {
            al = addressed.count(a - k);
            if (k && written.count(a - k))
                break;
        }
        if (!al)
            addCpuGlobal(a);
    }
}

void Analysis::addCpuGlobal(i64 a) {
    if (a <= 0 || a > image.size)
        return;
    if (cpuGlobals.insert(u32(a)).second)
        changed = true;
}

// Could this branch be a feature test the tracking missed? Bit tests, and small values compared for
// equality or against a stored level. Pointer checks and loop bounds are not.
bool Analysis::maybeFeatureTest(Blk &b) {
    auto &l = b.code.back();
    if (l.op == Op::JmpIndirect && b.next.size() > 1)
        return true; // switch, maybe over CPU levels
    if (l.op != Op::Jcc || b.code.size() < 2)
        return false;
    int ci = (int)b.code.size() - 2;
    while (ci > 0 && !b.code[ci].wf)
        ci--;
    auto &c = b.code[ci];
    if (c.mn == ZYDIS_MNEMONIC_CMP && c.imm && !c.mr && c.iv >= 0 && c.iv <= 15 && c.dst < 16) {
        // a small number that a call returned, such as a CPU level
        int g = c.dst;
        for (int k = ci - 1; k >= 0 && g < 16; k--) {
            auto &y = b.code[k];
            if (y.op == Op::Call || y.op == Op::CallIndirect) {
                if (g == 0)
                    return true;
                if (g < 3 || (g > 7 && g < 12))
                    break;
            } else if (y.wr >> g & 1) {
                if (y.op != Op::Mov || y.mr || y.src >= 16)
                    break;
                g = y.src;
            }
        }
    }
    bool eq = l.mn == ZYDIS_MNEMONIC_JZ || l.mn == ZYDIS_MNEMONIC_JNZ;
    for (int k = ci - 1; k >= 0 && c.mn != ZYDIS_MNEMONIC_BT; k--) {
        auto &y = b.code[k];
        if (y.op == Op::Call || y.op == Op::CallIndirect) {
            string nm = y.op == Op::Call                   ? importThunk(y.tgt)
                        : y.glob && imports_.count(y.disp) ? imports_[y.disp]
                                                           : "";
            if (!nm.empty() && !featImport(nm) && !(c.rd & ~1u) && !c.mr && (c.rd & 1))
                return false;
            break;
        }
        if (y.wr & 1)
            break;
    }
    if (c.mn == ZYDIS_MNEMONIC_BT || c.op == Op::Call || c.op == Op::CallIndirect || !c.wf)
        return true;
    if (c.mn == ZYDIS_MNEMONIC_TEST) {
        if (c.imm)
            return true;
        return c.w < 64 && (eq || l.mn == ZYDIS_MNEMONIC_JS || l.mn == ZYDIS_MNEMONIC_JNS);
    }
    if (c.mn == ZYDIS_MNEMONIC_CMP) {
        if (c.mr && c.glob)
            return true;
        for (auto &y : b.code)
            if (y.op == Op::Lea && y.glob && image.exec(y.disp) && eq && (y.dst == c.src || y.dst == c.dst))
                return true; // is the chosen function this one?
        return eq && (c.w < 64 || c.imm);
    }
    return eq && c.w < 64; // and, shr, decode, or
}

bool Walk::address(const Ins &x, Val &o) {
    if (x.glob) {
        o = {1, x.disp};
        return true;
    }
    if (x.mb < 16 && x.mi == 16 && s.r[x.mb].k && s.r[x.mb].k < 4) {
        o = {s.r[x.mb].k, s.r[x.mb].v + x.disp};
        return true;
    }
    return false;
}

void Walk::pickTable(i64 v) {
    if (fin && !A.image.exec(v) && A.image.sec(v))
        selD.insert(A.nodeOf(v));
}

void Walk::refer(Val v) {
    if (fin && v.k == 1 && A.image.exec(v.v) && A.indexOf.count(v.v))
        refs.insert({k, (u32)v.v});
}

// Argument 1 to 4 of a call. x64: RCX, RDX, R8, R9. x86: ECX and three stack slots.
std::pair<Val, u8> Walk::argument(int i, bool tail) {
    static constexpr int reg[] = {1, 2, 8, 9};
    if (!A.x86() || !i)
        return {s.r[reg[i]], s.c[reg[i]]};
    if (s.r[4].k != 2)
        return {};
    i64 at = s.r[4].v + 4 * (i - 1) + (tail ? 4 : 0);
    if (auto &o = s.out[at / 4 & 15]; o.at == at)
        return {o.v, o.c};
    if (at < 4)
        return {};
    auto q = stv.find(at);
    return {q != stv.end() && q->second.k < 9 ? q->second : Val{}, load({2, at})};
}

void Walk::putAt(i64 at, Val v, u8 c) {
    s.out[at / 4 & 15] = {at, v, c};
}

u8 Walk::load(Val a) {
    if (a.k == 1)
        return A.isCpuGlobal(a.v) ? 1 : 0;
    if (a.k == 2) {
        for (int z = 0; z < (int)A.image.step; z++) {
            auto q = stk.find(a.v - z);
            if (q != stk.end() && q->second)
                return q->second;
        }
        return 0;
    }
    if (a.k == 3 && am != A.argMemory.end())
        for (int z = 0; z < 8; z++)
            if (am->second.count(a.v - z))
                return 32;
    return 0;
}

void Walk::store(Val a, u8 c) {
    if (a.k == 1) {
        if ((c & 1) && !A.image.exec(a.v))
            A.addCpuGlobal(a.v);
    } else if (a.k == 2) {
        u8 &o = stk[a.v];
        if ((o | c) != o) {
            o |= c;
            A.again = true;
        }
        if (!A.x86() && (c & 1) && a.v >= 8 && a.v < 256 &&
            A.outPointers[f.a].insert(4 * 0x100000 + a.v).second)
            A.changed = true;
    } else if (a.k == 3 && (c & 1) && a.v >= 0 && a.v < 4 * 0x100000 && (a.v & 0xfffff) < 4096) {
        if (A.outPointers[f.a].insert(a.v).second)
            A.changed = true;
    }
}

void Walk::pass(u32 t, bool tail) {
    if (!t || A.callee(t).index < 0)
        return;
    u32 m = 0;
    auto behind = [&](int i, i64 offset) { // CPU information there, behind argument I
        A.spend(5);
        if (A.argMemory[t].insert(i * 0x100000 + offset).second) {
            A.spend(50); // it stays in memory
            A.changed = true;
        }
    };
    for (int i = 0; i < 4; i++) {
        auto [v, c] = argument(i, tail);
        if (c & real & ~32)
            m |= 1u << i;
        if (c & 32)
            m |= 1u << i;
        if (v.k == 1 && !A.image.exec(v.v)) {
            auto g = A.cpuGlobals.lower_bound(u32(v.v));
            for (; g != A.cpuGlobals.end() && *g < v.v + 128; ++g)
                behind(i, *g - v.v);
        }
        if (v.k == 2 && v.v < 0) {
            A.spend(50);
            for (int z = 0; z < 128; z++)
                if (auto q = stk.find(v.v + z); q != stk.end() && (q->second & real))
                    behind(i, z);
        }
        if (v.k == 3 && am != A.argMemory.end())
            for (auto z = am->second.lower_bound(v.v);
                 z != am->second.end() && *z < v.v + 128 && t != f.a && A.argMemory[t].size() < 64; ++z)
                if ((*z >> 20) == (v.v >> 20))
                    behind(i, *z - v.v);
    }
    u32 live = A.liveArguments(A.functions[A.callee(t).index]);
    m &= A.x86() ? 14 | (live >> 1 & 1) : live;
    u32 &o = A.argColours[t];
    if ((o | m) != o) {
        o |= m;
        A.changed = true;
    }
    if (auto p = A.outPointers.find(t); p != A.outPointers.end()) {
        auto cp = p->second;
        A.spend(50 * cp.size());
        for (i64 z : cp) {
            int i = z >> 20;
            if (i == 4) {
                if (s.r[4].k == 2)
                    store({2, s.r[4].v - 8 + (z & 0xfffff)}, 1);
                continue;
            }
            Val v = argument(i, tail).first;
            if (v.k)
                store({v.k, v.v + (z & 0xfffff)}, 1);
        }
    }
}

u8 Walk::returned(u32 t, bool tail) {
    auto q = A.returns.find(t);
    if (q == A.returns.end())
        return 0;
    u8 o = q->second & 1;
    for (int i = 0; i < 4; i++)
        if (q->second >> (1 + i) & 1)
            o |= argument(i, tail).second;
    return o;
}

void Walk::select(const Ins &x, bool ha, Val a, u8 c) {
    if (s.fc & real) {
        for (int q : {x.dst, x.src})
            if (q < 16 && s.r[q].k == 1) {
                if (A.image.exec(s.r[q].v)) {
                    if (fin)
                        sel.insert(s.r[q].v);
                } else
                    pickTable(s.r[q].v);
            }
        if (x.mr && ha && a.k == 1)
            pickTable(a.v);
    } else {
        if (x.src < 16)
            refer(s.r[x.src]);
        refer(s.r[x.dst]);
    }
    s.r[x.dst] = {};
    s.c[x.dst] |= c;
}

void Walk::call(const Ins &x, bool ha, Val a) {
    auto &b = f.blocks[k];
    static const Analysis::Callee nobody{"", false, false, false, -1};
    const Analysis::Callee &to = x.op == Op::Call && x.tgt ? A.callee(x.tgt) : nobody;
    string nm = to.import;
    bool feature = to.feature;
    u32 t = 0;
    u8 o = 0;
    if (x.op == Op::Call) {
        t = x.tgt;
        pass(t);
        o = returned(t);
    } else if (x.glob) {
        auto q = A.imports_.find(x.disp);
        if (q != A.imports_.end())
            nm = q->second, feature = A.featImport(nm);
    }
    if (x.op == Op::CallIndirect && nm.empty()) {
        i64 sl = x.mr ? (ha && a.k == 1 ? a.v : 0) : (x.dst < 16 && s.r[x.dst].k == 4 ? s.r[x.dst].v : 0);
        u64 v;
        if (sl && A.relocs.count(u32(sl)) && A.image.pointer(u32(sl), v) && v > A.image.base &&
            v < A.image.base + A.image.size)
            o |= returned(u32(v - A.image.base));
    }
    if (to.exported)
        o |= 1;
    if (feature && A.asksWindows(nm) && A.constantInCx(b, &x - b.code.data()) == 23)
        feature = false;
    if (feature) {
        o = 1;
        A.spend(50);
        if (nm[0] != 'I' && nm[0] != 'G' && !A.asksWindows(nm) && nm != "RtlGetEnabledExtendedFeatures")
            for (int i = 0; i < 4; i++)
                if (Val v = argument(i).first; v.k == 1 || v.k == 2)
                    for (int z = 0; z < 64; z += 4)
                        store({v.k, v.v + z}, 1);
    }
    if (x.op == Op::Call ? to.foreign : x.glob && A.otherModules.count(u32(x.disp)))
        o |= 128;
    u32 cl = 0xf07;
    if (to.index >= 0)
        cl = A.clobbered(A.functions[to.index]);
    for (int i = 0; i < 4; i++)
        refer(argument(i).first);
    if (A.x86())
        s.r[4].v += A.cleanup(b, x);
    for (int q : {0, 1, 2, 8, 9, 10, 11})
        if (cl >> q & 1) {
            s.r[q] = {};
            s.c[q] = 0;
        }
    if (cl & 1)
        s.c[0] = o;
    s.fc = 0;
}

void Walk::write(const Ins &x, bool ha, Val a, Val sv, u8 c) {
    auto &b = f.blocks[k];
    u8 w = 0;
    if (x.op == Op::Mov) {
        refer(sv);
        if (x.src < 16)
            w = s.c[x.src];
    } else
        w = c;
    if (ha) {
        if (a.k == 2 && x.op == Op::Mov && (x.src < 16 || sv.k))
            A.spill(stv, a.v, sv);
        if (A.x86() && a.k == 2)
            putAt(a.v, x.op == Op::Mov ? sv : Val{}, w);
        if (w)
            store(a, w);
        // values chosen by control flow: constants written by the detector itself or behind a
        // CPUID branch
        if ((a.k == 1 || a.k == 3) && !sv.k &&
            ((f.cpuid && f.blocks.size() < 400) ||
             (f.cpuidTest && b.guard && x.imm && f.blocks.size() <= 12)))
            store(a, 1);
        // x86 without optimization: the answer waits as 0 or 1 in a local variable
        if (A.x86() && a.k == 2 && f.cpuidTest && b.guard && x.imm && x.op == Op::Mov &&
            f.blocks.size() <= 12)
            store(a, 1);
    } else if (fin && (w & 1) && x.mb < 16) {
        A.heapStores.insert(f.a);
    }
}

// x86: crypto libraries test bits of a word that a set-up function fills. Without that function the word
// stays 0 and the faster code never runs, so such a test is as good as a check.
void Walk::flagWord(const Ins &x, bool ha, Val a) {
    auto word = [&](int q) { return q < 16 && s.r[q].k == 5; };
    bool high = x.imm && u32(x.iv) >= 0x10000, set = false;
    switch (x.mn) {
    case ZYDIS_MNEMONIC_TEST:
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_CMP:
        if (x.mr)
            set = high && ha && a.k == 1 && x.w == 32 && !x.mw && A.unsetWord(a.v);
        else if (word(x.dst))
            set = high || s.r[x.dst].v;
        break;
    case ZYDIS_MNEMONIC_BT:
        set = x.imm && x.iv >= 16 && (x.mr ? ha && a.k == 1 && A.unsetWord(a.v) : word(x.dst));
        break;
    default:
        break;
    }
    if (x.wf)
        unset = set;
}

void Walk::instruction(const Ins &x) {
    auto &b = f.blocks[k];
    u8 c = 0;
    Val a;
    bool ha = (x.mr || x.mw) && address(x, a);
    u32 ad = 0;
    if (x.mb < 16)
        ad |= 1u << x.mb;
    if (x.mi < 16)
        ad |= 1u << x.mi;
    bool flow = true;
    switch (x.mn) {
    case ZYDIS_MNEMONIC_IMUL:
    case ZYDIS_MNEMONIC_MUL:
    case ZYDIS_MNEMONIC_DIV:
    case ZYDIS_MNEMONIC_IDIV:
        flow = false;
        break;
    default:
        break;
    }
    if (flow) {
        for (u32 left = x.rd & 0xffef; left; left &= left - 1)
            if (int q = std::countr_zero(left); !(ad >> q & 1) || x.dst == q || x.src == q)
                c |= s.c[q];
        if (x.mr && ha)
            c |= load(a);
        if (x.rf)
            c |= s.fc;
    }
    if (A.x86())
        flagWord(x, ha, a);
    if (x.ref && !x.table && x.op != Op::Lea)
        refer({1, x.ref});
    switch (x.op) {
    case Op::Cpuid:
        for (int q : {0, 1, 2, 3}) {
            s.c[q] = 1;
            s.r[q] = {};
        }
        return;
    case Op::Jmp:
    case Op::Jcc:
        if (x.tgt != f.a && A.indexOf.count(x.tgt)) {
            pass(x.tgt, true);
            if (x.op == Op::Jmp)
                rc |= returned(x.tgt, true);
        }
        return;
    case Op::Call:
    case Op::CallIndirect:
        call(x, ha, a);
        return;
    case Op::Ret:
        rc |= s.c[0];
        refer(s.r[0]);
        return;
    case Op::Zero:
        s.r[x.dst] = {};
        s.c[x.dst] = 0;
        s.fc = 0;
        return;
    case Op::Push:
        s.r[4].v -= A.image.step;
        if (A.x86() && s.r[4].k == 2)
            putAt(s.r[4].v, x.dst < 16 ? s.r[x.dst] : x.ref && x.imm ? Val{1, x.ref} : Val{}, c);
        if (s.r[4].k == 2 && x.dst < 16) {
            if (c)
                store(s.r[4], c);
            A.spill(stv, s.r[4].v, s.r[x.dst]);
        }
        return;
    case Op::Pop:
        s.r[4].v += A.image.step;
        if (x.dst < 16) {
            s.r[x.dst] = {};
            s.c[x.dst] = 0;
        }
        return;
    case Op::AddImm:
        if (s.r[x.dst].k)
            s.r[x.dst].v += x.disp;
        s.fc = s.c[x.dst];
        return;
    case Op::Lea: {
        Val v;
        if (address(x, v))
            s.r[x.dst] = v;
        else
            s.r[x.dst] = {};
        u8 z = 0;
        for (int q = 0; q < 16; q++)
            if (ad >> q & 1)
                z |= s.c[q];
        s.c[x.dst] = v.k ? 0 : z;
        return;
    }
    case Op::Cmov:
        select(x, ha, a, c);
        return;
    default:
        break;
    }
    if (x.mr && x.glob && A.otherModules.count(u32(x.disp)))
        c |= 64; // address of a variable of another module
    if (x.mr && x.mb < 16 && x.mb != 4 && (s.c[x.mb] & 64))
        c |= 128; // its value
    Val sv;
    if (x.op == Op::Mov && x.src < 16 && !x.mr)
        sv = s.r[x.src];
    if (x.op == Op::Mov && x.mw && x.imm && x.ref)
        sv = {1, x.ref};
    if (x.op == Op::Mov && x.mr && ha) {
        if (a.k == 1 && A.relocs.count(u32(a.v))) {
            auto z = A.image.sec(a.v);
            u64 v;
            if (z && (!z->w || (!A.written.count(u32(a.v)) && !A.addressed.count(u32(a.v)))) &&
                A.image.pointer(u32(a.v), v) && v >= A.image.base && v < A.image.base + A.image.size)
                sv = {1, i64(v - A.image.base)};
        }
        if (a.k == 2) {
            auto q = stv.find(a.v);
            if (q != stv.end() && q->second.k < 9)
                sv = q->second;
        }
    }
    if (x.op == Op::Mov && x.mr && ha && !sv.k && a.k == 1 && A.relocs.count(u32(a.v)))
        sv = {4, a.v};
    if (x.op == Op::Mov && x.mr && ha && !sv.k && a.k == 1 && x.w == 32 && A.unsetWord(a.v))
        sv = {5, 0};
    if (A.x86() && !x.mw && x.dst < 16 && s.r[x.dst].k == 5 &&
        (x.mn == ZYDIS_MNEMONIC_AND || x.mn == ZYDIS_MNEMONIC_OR)) {
        if (x.imm)
            sv = {5, s.r[x.dst].v | (x.mn == ZYDIS_MNEMONIC_AND && u32(x.iv) >= 0x10000)};
        else if (!x.mr && x.src < 16 && s.r[x.src].k == 5)
            sv = {5, s.r[x.dst].v | s.r[x.src].v};
    }
    if (x.mr && x.mb < 16 && x.mi < 16 && (s.c[x.mi] & real) && s.r[x.mb].k == 1)
        pickTable(s.r[x.mb].v + x.disp);
    if (x.mr && x.ref && x.mi < 16 && (s.c[x.mi] & real))
        pickTable(x.ref);
    if (x.mw)
        write(x, ha, a, sv, c);
    if (x.op != Op::Mov)
        c &= ~64;
    for (u32 left = x.wr; left; left &= left - 1)
        if (int q = std::countr_zero(left); true) {
            if (q == 4) {
                // a large or aligned frame: SUB RSP, RAX after __chkstk, AND RSP, -32
                if (x.op != Op::Mov && s.r[4].k == 2 && s.r[4].v > -0x1000000 &&
                    (x.mn == ZYDIS_MNEMONIC_SUB || x.mn == ZYDIS_MNEMONIC_AND))
                    s.r[4].v -= 0x10000000;
                else if (x.op != Op::Mov)
                    s.r[4] = {};
            } else
                s.r[q] = {};
            s.c[q] = c;
        }
    if (f.cpuid && f.blocks.size() < 400 && b.guard && x.imm && !x.mw && x.dst < 16 && x.dst != 4 && flow &&
        (x.wr >> x.dst & 1))
        s.c[x.dst] |= 1; // features |= bit behind a CPUID test
    if ((x.op == Op::Mov || sv.k == 5) && x.dst < 16 && !x.mw)
        s.r[x.dst] = sv;
    if (x.wf)
        s.fc = c;
}

// does the branch at the end of the block depend on the CPU?
void Walk::branch() {
    auto &b = f.blocks[k];
    auto &l = b.code.back();
    if (l.op == Op::Jcc) {
        tb0[k] = (s.fc & 1) != 0;
        // an unwritten switch whose address may be known elsewhere can be anything, like a check
        tb[k] = (s.fc & real) || unset || A.decided(b) >= 0 || (A.alias && A.zeroSwitch(b));
        f.tests |= (s.fc & real) != 0;
        // bits of a value that another module returned may be its CPU flags
        if (s.fc & 128)
            for (int z = (int)b.code.size() - 2; z >= 0; z--)
                if (b.code[z].wf) {
                    auto m = b.code[z].mn;
                    tb[k] |= b.code[z].imm && m == ZYDIS_MNEMONIC_CMP && b.code[z].iv > 0 &&
                             b.code[z].iv < 16 && l.mn != ZYDIS_MNEMONIC_JZ &&
                             l.mn != ZYDIS_MNEMONIC_JNZ; // a level
                    tb[k] |= b.code[z].imm && (m == ZYDIS_MNEMONIC_TEST || m == ZYDIS_MNEMONIC_BT ||
                                               (m == ZYDIS_MNEMONIC_AND && b.code[z].iv));
                    fgn |= tb[k];
                    break;
                }
    }
    if (l.op == Op::JmpIndirect && !l.glob) {
        u8 z = 0;
        u32 m = l.rd;
        if (l.mb < 16)
            m |= 1u << l.mb;
        if (l.mi < 16)
            m |= 1u << l.mi;
        for (int q = 0; q < 16; q++)
            if (q != 4 && (m >> q & 1))
                z |= s.c[q];
        tb[k] = (z & real) != 0;
    }
}

State Walk::block(int block, State state, bool last) {
    k = block;
    s = state;
    fin = last;
    unset = false;
    A.spend(f.blocks[k].code.size() + f.blocks[k].next.size());
    for (auto &x : f.blocks[k].code)
        instruction(x);
    branch();
    return s;
}

void Analysis::track(Fn &f, bool rec) {
    if (f.blocks.empty())
        return;
    Walk w(*this, f);
    w.run(rec);
}

Walk::Walk(Analysis &analysis, Fn &function) : A(analysis), f(function), am(A.argMemory.find(f.a)) {
    if (auto q = A.argColours.find(f.a); q != A.argColours.end())
        real |= q->second << 1;
}

void Walk::run(bool rec) {
    size_t n = f.blocks.size();
    int en = A.entry(f);
    vector<State> in(n);
    // the blocks still to do, one bit each; the first one is next
    vector<u64> todo(n / 64 + 1);
    size_t first = en / 64;
    auto add = [&](size_t k) {
        todo[k / 64] |= u64(1) << (k & 63);
        first = std::min(first, k / 64);
    };
    add(en);
    tb.assign(n, 0);
    tb0.assign(n, 0);
    in[en].init = true;
    in[en].r[4] = {2, 0};
    for (int q : {1, 2, 8, 9}) {
        in[en].r[q] = {3, A.argIndex(q) * 0x100000};
        in[en].c[q] = 2 << A.argIndex(q);
    }
    if (A.x86()) {
        in[en].r[2] = {};
        in[en].c[2] = 0;
        in[en].out.resize(16);
        for (int i = 1; i < 4; i++) {
            stv[4 * i] = {3, i * 0x100000};
            stk[4 * i] = 2 << i;
        }
    }
    int gi = 0;
    long budget = 60L * n + 2000;
    for (;;) {
        while (first < todo.size() && !todo[first])
            first++;
        if (first == todo.size() || budget-- <= 0)
            break;
        int k = int(first * 64) + std::countr_zero(todo[first]);
        todo[first] &= todo[first] - 1;
        A.again = false;
        State o = block(k, in[k], false);
        if (A.again && gi++ < 200)
            for (size_t q = 0; q < n; q++)
                if (in[q].init)
                    add(q);
        for (int t : f.blocks[k].next) {
            State &d = in[t];
            bool ch = false;
            if (!d.init) {
                d = o;
                d.init = true;
                ch = true;
            } else {
                for (int q = 0; q < 16; q++) {
                    if (d.r[q].k && !(d.r[q] == o.r[q])) {
                        d.r[q] = {};
                        ch = true;
                    }
                    if ((d.c[q] | o.c[q]) != d.c[q]) {
                        d.c[q] |= o.c[q];
                        ch = true;
                    }
                }
                for (size_t q = 0; q < d.out.size(); q++) {
                    Slot &m = d.out[q];
                    const Slot &n = o.out[q];
                    if (m.at == INT64_MIN)
                        continue;
                    if (m.at != n.at) {
                        m = {};
                        ch = true;
                        continue;
                    }
                    if ((m.v.k && !(m.v == n.v)) || (m.c | n.c) != m.c) {
                        m = {m.at, m.v == n.v ? m.v : Val{}, u8(m.c | n.c)};
                        ch = true;
                    }
                }
                if ((d.fc | o.fc) != d.fc) {
                    d.fc |= o.fc;
                    ch = true;
                }
            }
            if (ch)
                add(t);
        }
    }
    A.guards(f, tb, en);
    // newer code behind another module's flags: the program does ask about the CPU
    if (rec && fgn)
        for (auto &b : f.blocks)
            for (auto &x : b.code) {
                if (!b.guard)
                    continue;
                A.asksOther |= x.isa && !(A.allow >> x.isa & 1);
                if (x.op == Op::Call || x.op == Op::Jmp || (x.op == Op::Lea && x.glob))
                    if (auto it = A.indexOf.find(u32(x.op == Op::Lea ? x.disp : x.tgt));
                        it != A.indexOf.end())
                        A.asksOther |= A.newer(A.functions[it->second]);
            }
    bool sb = false, other = false;
    for (size_t k = 0; k < n; k++) {
        sb |= tb0[k];
        if (f.blocks[k].code.back().op == Op::Jcc && !tb0[k])
            other = true;
    }
    if (sb != f.cpuidTest) {
        f.cpuidTest = sb;
        if (sb)
            A.changed = true;
    }
    for (size_t k = 0; k < n; k++)
        if (in[k].init) {
            State o = block((int)k, in[k], true);
            for (int t : f.blocks[k].next)
                for (int q = 0; q < 16; q++)
                    if (o.r[q].k == 1 && A.image.exec(o.r[q].v) && !(in[t].r[q] == o.r[q]) &&
                        A.indexOf.count(o.r[q].v))
                        refs.insert({(int)k, (u32)o.r[q].v});
        }
    if (f.cpuid && n < 400) {
        bool leaf = true;
        for (auto &b : f.blocks)
            for (auto &x : b.code)
                if (x.op == Op::CallIndirect || x.op == Op::Call)
                    leaf = false;
        if (leaf)
            rc |= 1;
    }
    if (sb && !other && n <= 12 && A.pure(f))
        rc |= 1;
    u8 &o = A.returns[f.a];
    if ((o | rc) != o) {
        o |= rc;
        A.changed = true;
    }
    if (rec) {
        for (auto &r : refs)
            if (!sel.count(r.second))
                f.ptrs.push_back(r);
        for (u32 s : sel)
            f.ptrs.push_back({-1, s});
        for (size_t k = 0; k < n; k++)
            for (auto &x : f.blocks[k].code)
                if (x.glob && (x.op == Op::Lea || x.mr) && !A.image.exec(x.disp) && A.readsPointers(x)) {
                    u32 d = A.nodeOf(x.disp);
                    f.data.push_back({selD.count(d) ? -1 : (int)k, d});
                }
        for (size_t k = 0; k < n; k++)
            for (auto &x : f.blocks[k].code)
                if (x.ref && x.op != Op::Lea && !A.image.exec(x.ref) && A.readsPointers(x)) {
                    u32 d = A.nodeOf(x.ref);
                    f.data.push_back({selD.count(d) ? -1 : (int)k, d});
                }
    }
}
