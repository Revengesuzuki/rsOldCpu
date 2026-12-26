// Throwaway trial: which functions in a PE32+ file use instructions newer than a baseline,
// and does any path reach them without a CPU check?
#include <Zydis/Zydis.h>
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i64 = int64_t;
using std::string;
using std::vector;

struct Sec {
    string name;
    u32 va, vsz, raw, rsz;
    bool x, w;
};
struct Img {
    vector<u8> f;
    vector<Sec> s;
    u32 ep = 0, size = 0;
    u64 base = 0;
    u32 dir[16][2]{};
    bool ok = false;
    bool dll = false;
    string err;
    template <class T> bool rd(u32 rva, T &o) const {
        const u8 *p = at(rva, sizeof(T));
        if (!p)
            return false;
        memcpy(&o, p, sizeof(T));
        return true;
    }
    const Sec *sec(u32 r) const {
        for (auto &x : s)
            if (r >= x.va && r < x.va + std::max(x.vsz, x.rsz))
                return &x;
        return nullptr;
    }
    bool exec(u32 r) const {
        auto x = sec(r);
        return x && x->x && r - x->va < x->rsz;
    }
    const u8 *at(u32 r, u32 n) const {
        auto x = sec(r);
        if (!x)
            return nullptr;
        u64 o = r - x->va;
        if (o + n > x->rsz || x->raw + o + n > f.size())
            return nullptr;
        return f.data() + x->raw + o;
    }
    string str(u32 r) const {
        string o;
        for (; o.size() < 300; r++) {
            u8 c;
            if (!rd(r, c) || !c)
                break;
            o += (char)c;
        }
        return o;
    }
    bool load(const char *p) {
        std::ifstream in(p, std::ios::binary);
        f.assign(std::istreambuf_iterator<char>(in), {});
        auto g = [&](u64 o, auto &v) {
            if (o + sizeof v > f.size())
                return false;
            memcpy(&v, &f[o], sizeof v);
            return true;
        };
        u16 mz = 0;
        u32 pe = 0, sig = 0;
        if (!g(0, mz) || mz != 0x5a4d || !g(0x3c, pe) || !g(pe, sig) || sig != 0x4550) {
            err = "not PE";
            return false;
        }
        u16 mach, ns, os, mg, ch;
        g(pe + 4, mach);
        g(pe + 6, ns);
        g(pe + 20, os);
        g(pe + 22, ch);
        g(pe + 24, mg);
        dll = ch & 0x2000;
        if (mach != 0x8664 || mg != 0x20b) {
            err = "not x64";
            return false;
        }
        u64 o = pe + 24;
        g(o + 16, ep);
        g(o + 24, base);
        g(o + 56, size);
        u32 nd = 0;
        g(o + 108, nd);
        for (u32 i = 0; i < nd && i < 16; i++) {
            g(o + 112 + i * 8, dir[i][0]);
            g(o + 116 + i * 8, dir[i][1]);
        }
        o = pe + 24 + os;
        for (int i = 0; i < ns; i++, o += 40) {
            Sec x;
            if (o + 40 > f.size())
                break;
            char n[9]{};
            memcpy(n, &f[o], 8);
            x.name = n;
            g(o + 8, x.vsz);
            g(o + 12, x.va);
            g(o + 16, x.rsz);
            g(o + 20, x.raw);
            u32 c;
            g(o + 36, c);
            x.x = c & 0x20000000;
            x.w = c & 0x80000000;
            s.push_back(x);
        }
        return ok = true;
    }
};

enum Ext : u8 {
    NONE,
    SSE3,
    CX16,
    SSSE3_,
    SSE41,
    SSE42_,
    POPCNT_,
    AES_,
    PCLMUL,
    AVX_,
    F16C_,
    FMA_,
    AVX2_,
    BMI,
    LZ,
    MOVBE_,
    ADX,
    SHA_,
    AVX512,
    SSE4A_,
    XOP_,
    OTHER,
    RDRAND_,
    NEXT
};
const char *EN[] = {"-",      "SSE3", "CX16",   "SSSE3", "SSE4.1",   "SSE4.2", "POPCNT", "AES",
                    "PCLMUL", "AVX",  "F16C",   "FMA",   "AVX2",     "BMI",    "LZCNT",  "MOVBE",
                    "ADX",    "SHA",  "AVX512", "SSE4A", "XOP/FMA4", "OTHER",  "RDRAND"};
static Ext ext(const ZydisDecodedInstruction &i) {
    if (i.mnemonic == ZYDIS_MNEMONIC_TZCNT)
        return NONE; // runs as BSF on old CPUs, no fault
    switch (i.meta.isa_set) {
    case ZYDIS_ISA_SET_SSE3:
    case ZYDIS_ISA_SET_SSE3X87:
        return SSE3;
    case ZYDIS_ISA_SET_CMPXCHG16B:
        return CX16;
    case ZYDIS_ISA_SET_SSSE3:
    case ZYDIS_ISA_SET_SSSE3MMX:
        return SSSE3_;
    case ZYDIS_ISA_SET_SSE4:
        return SSE41;
    case ZYDIS_ISA_SET_SSE42:
        return SSE42_;
    case ZYDIS_ISA_SET_POPCNT:
        return POPCNT_;
    case ZYDIS_ISA_SET_AES:
        return AES_;
    case ZYDIS_ISA_SET_PCLMULQDQ:
        return PCLMUL;
    case ZYDIS_ISA_SET_AVX:
    case ZYDIS_ISA_SET_AVXAES:
        return AVX_;
    case ZYDIS_ISA_SET_F16C:
        return F16C_;
    case ZYDIS_ISA_SET_FMA:
        return FMA_;
    case ZYDIS_ISA_SET_AVX2:
    case ZYDIS_ISA_SET_AVX2GATHER:
        return AVX2_;
    case ZYDIS_ISA_SET_BMI1:
    case ZYDIS_ISA_SET_BMI2:
        return BMI;
    case ZYDIS_ISA_SET_LZCNT:
        return LZ;
    case ZYDIS_ISA_SET_MOVBE:
        return MOVBE_;
    case ZYDIS_ISA_SET_ADOX_ADCX:
        return ADX;
    case ZYDIS_ISA_SET_SHA:
        return SHA_;
    case ZYDIS_ISA_SET_SSE4A:
        return SSE4A_;
    case ZYDIS_ISA_SET_XOP:
    case ZYDIS_ISA_SET_FMA4:
    case ZYDIS_ISA_SET_TBM:
        return XOP_;
    case ZYDIS_ISA_SET_VAES:
    case ZYDIS_ISA_SET_VPCLMULQDQ:
    case ZYDIS_ISA_SET_GFNI:
    case ZYDIS_ISA_SET_AVX_GFNI:
    case ZYDIS_ISA_SET_AVX_VNNI:
    case ZYDIS_ISA_SET_RDRAND:
    case ZYDIS_ISA_SET_RDSEED:
        return RDRAND_;
    default:
        break;
    }
    if (i.meta.isa_ext == ZYDIS_ISA_EXT_AVX512EVEX || i.meta.isa_ext == ZYDIS_ISA_EXT_AVX512VEX)
        return AVX512;
    return NONE;
}

enum Op : u8 {
    O_X,
    O_MOV,
    O_LEA,
    O_ADDI,
    O_CMOV,
    O_ZERO,
    O_CALL,
    O_CALLI,
    O_JMP,
    O_JMPI,
    O_JCC,
    O_RET,
    O_STOP,
    O_CPUID,
    O_PUSH,
    O_POP
};
struct Ins {
    u32 rva, tgt = 0;
    i64 disp = 0;
    u16 rd = 0, wr = 0;
    Op op = O_X;
    Ext e = NONE;
    u8 len = 0, dst = 16, src = 16, mb = 16, mi = 16;
    bool mr = false, mw = false, wf = false, rf = false, glob = false, imm = false;
    u32 cmp = 0;
    u8 w = 0;
    i64 iv = 0;
    u16 mn = 0;
};
struct Blk {
    u32 a = 0;
    vector<Ins> in;
    vector<int> suc;
    vector<int> pre;
    bool ends = false; // ends in a call that never comes back
    bool guard = false;
    bool tb = false;
    bool soft = false; // behind a branch that might be a feature test
};
struct Fn {
    u32 a, b;
    vector<Blk> bl;
    bool cpuid = false, srcb = false;
    bool ft = false; // has a branch on CPU information
    u32 lw = 0;
    bool unres = false;
    u32 xm = 0;
    vector<std::pair<int, u32>> calls, ptrs;
    string name;
    int lvl = -1;
    bool plain = false, open = false;
    int steps = 0; // call steps upwards without a possible feature test, at most 4
    u32 from = 0, pfrom = 0;
    bool gref = false;
    bool feat = false;
    vector<std::pair<int, u32>> data;
    int cause = 0;
    bool ext = false, orph = false, byname = false;
};

static int gpr(ZydisRegister r) {
    if (r == ZYDIS_REGISTER_NONE)
        return 16;
    ZydisRegister l = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, r);
    if (l >= ZYDIS_REGISTER_RAX && l <= ZYDIS_REGISTER_R15)
        return l - ZYDIS_REGISTER_RAX;
    return 16;
}

struct An {
    Img im;
    ZydisDecoder d;
    std::map<u32, int> idx;
    vector<Fn> fn;
    vector<std::pair<u32, u32>> pd;
    std::map<u32, string> imp;
    std::map<u32, string> exn;
    std::set<u32> todo;
    std::set<u32> dataptr;
    std::set<u32> G;
    std::unordered_set<u32> slotG;
    std::unordered_set<u32> retT;
    std::unordered_set<u32> relocs;
    vector<u32> roots;
    std::set<u32> initfn;
    u64 bad = 0, ninsn = 0;

    bool dec(u32 r, Ins &o) {
        const u8 *p = nullptr;
        u32 n = 15;
        auto s = im.sec(r);
        if (!s || !s->x)
            return false;
        u32 left = s->rsz - (r - s->va);
        n = std::min(n, left);
        p = im.at(r, n);
        if (!p)
            return false;
        ZydisDecodedInstruction i;
        ZydisDecodedOperand op[ZYDIS_MAX_OPERAND_COUNT];
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&d, p, n, &i, op)))
            return false;
        o = Ins{};
        o.rva = r;
        o.len = i.length;
        o.e = ext(i);
        o.w = i.operand_width;
        auto m = i.mnemonic;
        o.mn = m;
        for (int k = 0; k < i.operand_count; k++)
            if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
                o.iv = op[k].imm.value.s;
        for (int k = 0; k < i.operand_count; k++) {
            auto &q = op[k];
            bool R = q.actions & ZYDIS_OPERAND_ACTION_MASK_READ,
                 W = q.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE;
            if (q.type == ZYDIS_OPERAND_TYPE_REGISTER) {
                int g = gpr(q.reg.value);
                if (g < 16) {
                    if (R)
                        o.rd |= 1u << g;
                    if (W) {
                        o.wr |= 1u << g;
                    }
                    if (q.visibility != ZYDIS_OPERAND_VISIBILITY_HIDDEN) {
                        if (k == 0)
                            o.dst = g;
                        else if (k == 1)
                            o.src = g;
                    }
                }
            } else if (q.type == ZYDIS_OPERAND_TYPE_MEMORY &&
                       q.visibility != ZYDIS_OPERAND_VISIBILITY_HIDDEN) {
                if (q.mem.base == ZYDIS_REGISTER_RIP) {
                    o.glob = true;
                    o.disp = (i64)r + i.length + q.mem.disp.value;
                } else {
                    o.mb = gpr(q.mem.base);
                    o.mi = gpr(q.mem.index);
                    o.disp = q.mem.disp.value;
                }
                if (q.mem.type == ZYDIS_MEMOP_TYPE_MEM) {
                    o.mr |= R;
                    o.mw |= W;
                }
            } else if (q.type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
                o.imm = true;
        }
        if (i.cpu_flags) {
            if (i.cpu_flags->modified | i.cpu_flags->set_0 | i.cpu_flags->set_1 | i.cpu_flags->undefined)
                o.wf = true;
            if (i.cpu_flags->tested)
                o.rf = true;
        }
        auto rel = [&] {
            for (int k = 0; k < i.operand_count; k++)
                if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && op[k].imm.is_relative) {
                    o.tgt = r + i.length + (i64)op[k].imm.value.s;
                    return true;
                }
            return false;
        };
        if (m == ZYDIS_MNEMONIC_CALL)
            o.op = rel() ? O_CALL : O_CALLI;
        else if (m == ZYDIS_MNEMONIC_JMP)
            o.op = rel() ? O_JMP : O_JMPI;
        else if (i.meta.category == ZYDIS_CATEGORY_COND_BR && rel())
            o.op = O_JCC;
        else if (m == ZYDIS_MNEMONIC_RET)
            o.op = O_RET;
        else if (m == ZYDIS_MNEMONIC_INT3 || m == ZYDIS_MNEMONIC_UD2)
            o.op = O_STOP;
        else if (m == ZYDIS_MNEMONIC_INT && op[0].imm.value.u == 0x29)
            o.op = O_STOP;
        else if (m == ZYDIS_MNEMONIC_CPUID || m == ZYDIS_MNEMONIC_XGETBV)
            o.op = O_CPUID;
        else if (m == ZYDIS_MNEMONIC_MOV || m == ZYDIS_MNEMONIC_MOVZX || m == ZYDIS_MNEMONIC_MOVSXD)
            o.op = O_MOV;
        else if (m == ZYDIS_MNEMONIC_LEA)
            o.op = O_LEA;
        else if ((m == ZYDIS_MNEMONIC_ADD || m == ZYDIS_MNEMONIC_SUB) && o.dst < 16 && o.imm) {
            o.op = O_ADDI;
            for (int k = 0; k < 2; k++)
                if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
                    o.disp = m == ZYDIS_MNEMONIC_ADD ? op[k].imm.value.s : -op[k].imm.value.s;
        } else if ((m == ZYDIS_MNEMONIC_CMP || m == ZYDIS_MNEMONIC_AND) && o.imm) {
            for (int k = 0; k < 2; k++)
                if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && op[k].imm.value.u < 2000)
                    o.cmp = op[k].imm.value.u + 1;
        } else if (m == ZYDIS_MNEMONIC_PUSH)
            o.op = O_PUSH;
        else if (m == ZYDIS_MNEMONIC_POP)
            o.op = O_POP;
        else if (m >= ZYDIS_MNEMONIC_CMOVB && m <= ZYDIS_MNEMONIC_CMOVZ)
            o.op = O_CMOV;
        else if ((m == ZYDIS_MNEMONIC_XOR || m == ZYDIS_MNEMONIC_SUB) && o.dst < 16 && o.dst == o.src &&
                 !o.mr)
            o.op = O_ZERO;
        return true;
    }

    std::unordered_set<u32>
        foreign; // imports from modules that are not part of Windows or a language runtime
    static bool system(string s) {
        for (char &c : s)
            c = tolower(c);
        for (const char *k :
             {"api-ms-",       "ext-ms-",   "kernel32", "kernelbase", "ntdll",    "user32",   "gdi32",
              "advapi32",      "shell32",   "ole",      "ws2_32",     "wsock32",  "crypt32",  "bcrypt",
              "ucrtbase",      "vcruntime", "msvc",     "concrt",     "vcomp",    "libgcc",   "libstdc++",
              "libwinpthread", "python",    "node.exe", "dbghelp",    "shlwapi",  "winmm",    "version.dll",
              "psapi",         "iphlpapi",  "secur32",  "rpcrt4",     "setupapi", "comctl32", "comdlg32",
              "opengl32",      "d3d",       "dxgi",     "imm32",      "winhttp",  "wininet",  "userenv",
              "powrprof",      "pdh.dll",   "cfgmgr32", "dwmapi",     "uxtheme"})
            if (s.rfind(k, 0) == 0)
                return true;
        return false;
    }
    void dirs() {
        // imports
        auto imports = [&](u32 r, bool delay) {
            for (u32 k = 0; r && k < 4000; k++) {
                u32 ilt, nm, iat;
                if (!delay) {
                    u32 e = r + k * 20;
                    if (!im.rd(e, ilt) || !im.rd(e + 12, nm) || !im.rd(e + 16, iat) || !nm)
                        break;
                    if (!ilt)
                        ilt = iat;
                } else {
                    u32 e = r + k * 32;
                    if (!im.rd(e + 4, nm) || !im.rd(e + 12, iat) || !im.rd(e + 16, ilt) || !nm)
                        break;
                }
                for (u32 j = 0;; j++) {
                    u64 v;
                    if (!im.rd(ilt + j * 8, v) || !v)
                        break;
                    if (!system(im.str(nm)))
                        foreign.insert(iat + j * 8);
                    imp[iat + j * 8] = (v >> 63) ? ("#" + std::to_string(v & 0xffff)) : im.str((u32)v + 2);
                }
            }
        };
        imports(im.dir[1][0], false);
        imports(im.dir[13][0], true);
        // exports
        if (u32 e = im.dir[0][0]) {
            u32 nf, nn, af, an, ao;
            if (im.rd(e + 20, nf) && im.rd(e + 24, nn) && im.rd(e + 28, af) && im.rd(e + 32, an) &&
                im.rd(e + 36, ao)) {
                for (u32 k = 0; k < nn; k++) {
                    u32 n, a;
                    u16 o;
                    if (im.rd(an + k * 4, n) && im.rd(ao + k * 2, o) && im.rd(af + o * 4, a) && im.exec(a))
                        exn[a] = im.str(n);
                }
                for (u32 k = 0; k < nf; k++) {
                    u32 a;
                    if (im.rd(af + k * 4, a) && im.exec(a) && !exn.count(a))
                        exn[a] = "ord";
                }
            }
        }
        // relocs
        for (u32 r = im.dir[5][0], end = r + im.dir[5][1]; r && r + 8 <= end;) {
            u32 pg, sz;
            if (!im.rd(r, pg) || !im.rd(r + 4, sz) || sz < 8)
                break;
            for (u32 q = r + 8; q + 2 <= r + sz; q += 2) {
                u16 t;
                im.rd(q, t);
                if (t >> 12 == 10) {
                    u32 a = pg + (t & 0xfff);
                    relocs.insert(a);
                    u64 v;
                    if (im.rd(a, v) && v >= im.base && im.exec(u32(v - im.base)) && !im.exec(a))
                        dataptr.insert(u32(v - im.base));
                }
            }
            r += sz;
        }
        // pdata, chained entries go to the parent
        std::map<u32, u32> par;
        u32 n = im.dir[3][1] / 12;
        for (u32 k = 0; k < n; k++) {
            u32 a, b, u;
            u32 e = im.dir[3][0] + k * 12;
            if (!im.rd(e, a) || !im.rd(e + 4, b) || !im.rd(e + 8, u) || !a)
                continue;
            pd.push_back({a, b});
            u8 v;
            u32 root = a;
            for (int h = 0; h < 32 && !(u & 1) && im.rd(u, v) && ((v >> 3) & 4); h++) {
                u8 c;
                im.rd(u + 2, c);
                u32 q = u + 4 + ((c + 1) & ~1) * 2;
                u32 pa, pu;
                if (!im.rd(q, pa) || !im.rd(q + 8, pu))
                    break;
                root = pa;
                u = pu;
            }
            if (root != a)
                par[a] = root;
        }
        std::sort(pd.begin(), pd.end());
        for (auto &p : pd)
            if (!par.count(p.first))
                todo.insert(p.first);
        chunk = par;
        if (im.ep) {
            roots.push_back(im.ep);
            todo.insert(im.ep);
        }
        for (auto &e : exn)
            todo.insert(e.first);
        for (u32 p : dataptr)
            if (!inPd(p) || isStart(p))
                todo.insert(p);
        if (u32 t = im.dir[9][0]) {
            u64 cb;
            if (im.rd(t + 24, cb) && cb > im.base)
                for (u32 a = cb - im.base;; a += 8) {
                    u64 v;
                    if (!im.rd(a, v) || !v)
                        break;
                    u32 f = v - im.base;
                    if (!im.exec(f))
                        break;
                    roots.push_back(f);
                    initfn.insert(f);
                    todo.insert(f);
                }
        }
    }
    std::map<u32, u32> chunk;
    int pdi(u32 r) {
        auto it = std::upper_bound(pd.begin(), pd.end(), std::make_pair(r, ~0u));
        if (it == pd.begin())
            return -1;
        --it;
        return r < it->second ? int(it - pd.begin()) : -1;
    }
    bool inPd(u32 r) { return pdi(r) >= 0; }
    bool isStart(u32 r) {
        int k = pdi(r);
        return k >= 0 && pd[k].first == r && !chunk.count(r);
    }
    u32 owner(u32 r) {
        int k = pdi(r);
        if (k < 0)
            return 0;
        u32 a = pd[k].first;
        auto it = chunk.find(a);
        return it == chunk.end() ? a : it->second;
    }

    void build(u32 a) {
        if (idx.count(a) || !im.exec(a))
            return;
        int me = fn.size();
        idx[a] = me;
        fn.push_back({});
        Fn f;
        f.a = a;
        bool hasP = inPd(a);
        u32 own = owner(a);
        auto mine = [&](u32 t) {
            if (t == a)
                return true;
            if (hasP)
                return owner(t) == own && (own == a || pdi(t) == pdi(a));
            return !inPd(t) && !idx.count(t) && im.exec(t) && t + 0x4000 > a && t < a + 0x10000;
        };
        std::map<u32, Ins> I;
        std::set<u32> lead{a};
        vector<u32> st{a};
        std::map<u32, vector<u32>> jt;
        u32 cnt = 0;
        while (!st.empty()) {
            u32 r = st.back();
            st.pop_back();
            vector<Ins> run;
            while (!I.count(r)) {
                Ins x;
                if (!mine(r) && r != a)
                    break;
                if (!dec(r, x)) {
                    bad++;
                    break;
                }
                I[r] = x;
                run.push_back(x);
                if (++cnt > 400000)
                    break;
                if (x.op == O_CALL && im.exec(x.tgt) && !inPd(x.tgt))
                    todo.insert(x.tgt);
                if (x.op == O_LEA && x.glob && isStart(x.disp))
                    todo.insert(x.disp);
                if (x.op == O_JCC || x.op == O_JMP) {
                    if (x.tgt != a ? mine(x.tgt) : true) {
                        lead.insert(x.tgt);
                        st.push_back(x.tgt);
                    } else if (im.exec(x.tgt))
                        todo.insert(x.tgt);
                }
                if (x.op == O_JMPI) { // jump tables
                    if (!x.glob) {
                        vector<u32> T;
                        int look = 0;
                        i64 lea = -1, msv = -1;
                        vector<Ins> back(run.rbegin(), run.rend());
                        if (back.size() < 4) {
                            auto it = I.lower_bound(run.front().rva);
                            for (int q = 0; q < 14 && it != I.begin(); q++) {
                                --it;
                                back.push_back(it->second);
                            }
                        }
                        for (auto &y : back) {
                            if (++look > 16)
                                break;
                            if (y.op == O_LEA && y.glob && lea < 0 && !im.exec(y.disp)) {
                                lea = y.disp;
                            }
                            if (y.op == O_MOV && y.mr && !y.glob && y.mb < 16 && y.mi < 16 && msv < 0)
                                msv = y.disp;
                        }
                        auto grab = [&](i64 tb, i64 add) {
                            if (tb <= 0 || !im.sec(tb))
                                return;
                            u32 lim = 0;
                            for (auto &y : back)
                                if (y.cmp) {
                                    lim = y.cmp;
                                    break;
                                }
                            if (!lim)
                                lim = 2000;
                            for (auto &t : tables)
                                if (t > tb)
                                    lim = std::min<u32>(lim, (t - tb) / 4);
                            tables.insert(u32(tb));
                            for (u32 k = 0; k < lim; k++) {
                                int32_t v;
                                if (!im.rd(u32(tb + k * 4), v))
                                    break;
                                i64 t = add + v;
                                if (t <= 0 || t > im.size || !mine(t))
                                    break;
                                T.push_back(t);
                            }
                        };
                        if (msv > 0x1000)
                            grab(msv, 0);
                        if (T.empty() && lea > 0)
                            grab(lea + (msv > 0 ? msv : 0), lea);
                        if (T.empty())
                            f.unres = true;
                        else
                            for (u32 t : T) {
                                lead.insert(t);
                                st.push_back(t);
                            }
                        jt[x.rva] = T;
                    }
                    break;
                }
                if (x.op == O_RET || x.op == O_STOP || x.op == O_JMP)
                    break;
                r += x.len;
                if (x.op == O_JCC)
                    lead.insert(r);
            }
        }
        // blocks
        std::map<u32, int> bi;
        for (auto &p : I) {
            bool nw = f.bl.empty() || lead.count(p.first);
            if (!nw) {
                auto &l = f.bl.back().in.back();
                if (l.rva + l.len != p.first || l.op == O_JMP || l.op == O_JMPI || l.op == O_JCC ||
                    l.op == O_RET || l.op == O_STOP)
                    nw = true;
            }
            if (nw) {
                bi[p.first] = f.bl.size();
                f.bl.push_back({});
                f.bl.back().a = p.first;
            }
            f.bl.back().in.push_back(p.second);
        }
        for (size_t k = 0; k < f.bl.size(); k++) {
            auto &b = f.bl[k];
            auto &l = b.in.back();
            auto add = [&](u32 t) {
                auto it = bi.find(t);
                if (it != bi.end())
                    b.suc.push_back(it->second);
            };
            if (l.op == O_JCC) {
                add(l.tgt);
                add(l.rva + l.len);
            } else if (l.op == O_JMP)
                add(l.tgt);
            else if (l.op == O_JMPI) {
                for (u32 t : jt[l.rva])
                    add(t);
                std::sort(b.suc.begin(), b.suc.end());
                b.suc.erase(std::unique(b.suc.begin(), b.suc.end()), b.suc.end());
            } else if (l.op != O_RET && l.op != O_STOP)
                add(l.rva + l.len);
            for (auto &x : b.in) {
                if (x.op == O_CPUID)
                    f.cpuid = true;
                if (x.e)
                    f.xm |= 1u << x.e;
                ninsn++;
                f.b = std::max(f.b, x.rva + x.len);
            }
        }
        for (size_t k = 0; k < f.bl.size(); k++)
            for (int s : f.bl[k].suc)
                f.bl[s].pre.push_back(k);
        auto e = exn.find(a);
        if (e != exn.end())
            f.name = e->second;
        fn[me] = std::move(f);
    }

    struct Val {
        u8 k = 0;
        i64 v = 0;
        bool operator==(const Val &o) const { return k == o.k && v == o.v; }
    }; // 0 unknown 1 global/code 2 stack 3 argument
    // colours: 1 from CPUID or a CPU flag; 2,4,8,16 whatever argument 1-4 holds; 32 memory an argument points
    // to
    struct St {
        Val r[17];
        u8 c[17]{};
        u8 fc = 0;
        bool init = false;
    };
    vector<u32> orderR;
    std::set<u32> heapSt;
    std::set<std::pair<u32, i64>> heapOff;
    bool user = false, asks = false;
    std::set<i64> fld;
    bool useFld = getenv("FIELD") != nullptr;
    bool chg = false;
    std::map<u32, std::set<i64>> ptrOff, argMem;
    std::unordered_map<u32, u8> retC;
    static int ai(int q) { return q == 1 ? 0 : q == 2 ? 1 : q == 8 ? 2 : q == 9 ? 3 : -1; }
    bool featImport(const string &s0) {
        string s;
        for (char c : s0)
            s += tolower(c);
        for (const char *k :
             {"cpu_flags",        "cpu_has",        "cpu_is",       "cpuid",      "cpu_feature",
              "cpu_support",      "cpu_caps",       "cpufeature",   "hassse",     "hasavx",
              "has_avx",          "has_sse",        "cpuinfo",      "cpu_info",   "checkhardwaresupport",
              "instruction_set",  "instructionset", "simdlevel",    "simd_level", "supportsavx",
              "supports_avx",     "supportssse",    "supports_sse", "isa_level",  "chosentarget",
              "supportedtargets", "havesse",        "have_sse",     "haveavx",    "have_avx",
              "mmx_level",        "has_simd",       "hassimd",      "simdsupport"})
            if (s.find(k) != string::npos)
                return true;
        if (s.find("cpu") != string::npos && s0[0] != '?' && s0.rfind("_Z", 0) != 0) {
            bool other = false;
            for (const char *k : {"count",  "num",   "affin",  "usage", "time",   "load",    "freq",
                                  "temp",   "clock", "core",   "node",  "getcpu", "cpuset",  "percent",
                                  "thread", "mem",   "device", "_id",   "torch",  "per_cpu", "cpus"})
                other |= s.find(k) != string::npos;
            if (!other)
                return true;
        }
        // C++ names that say cpu and also what about it
        if (s.find("cpu") != string::npos)
            for (const char *k : {"avx", "sse", "x86", "f16c", "popcnt", "flag", "feature", "caps", "isa_"})
                if (s.find(k) != string::npos)
                    return true;
        return s0 == "IsProcessorFeaturePresent" || s0 == "GetEnabledXStateFeatures" ||
               s0 == "GetXStateFeaturesMask";
    }
    bool foreignThunk(u32 t) {
        auto it = idx.find(t);
        if (it == idx.end() || fn[it->second].bl.empty())
            return false;
        auto &x = fn[it->second].bl[0].in[0];
        return x.op == O_JMPI && x.glob && foreign.count(u32(x.disp));
    }
    string thunk(u32 t) {
        auto it = idx.find(t);
        if (it == idx.end())
            return "";
        auto &f = fn[it->second];
        if (f.bl.empty())
            return "";
        auto &x = f.bl[0].in[0];
        if (x.op == O_JMPI && x.glob) {
            auto q = imp.find(x.disp);
            if (q != imp.end())
                return q->second;
        }
        return "";
    }
    u32 node(i64 a) {
        auto it = nodes.upper_bound(u32(a));
        return it == nodes.begin() ? u32(a) : *--it;
    }
    u32 live(Fn &f) {
        if (f.bl.empty())
            return 0;
        if (f.cause & 0x10000)
            return f.cause & 0xffff;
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
                for (auto &x : f.bl[b].in) {
                    u32 rd = x.rd;
                    if (x.mb == q || x.mi == q)
                        rd |= 1u << q;
                    if (x.op == O_ZERO)
                        rd = 0;
                    if (rd >> q & 1) {
                        y = true;
                        break;
                    }
                    if ((x.wr >> q & 1) || x.op == O_CALL || x.op == O_CALLI) {
                        k = true;
                        break;
                    }
                }
                if (!k && !y)
                    for (int s : f.bl[b].suc)
                        st.push_back(s);
            }
            if (y)
                out |= 1u << q;
        }
        f.cause = 0x10000 | out;
        return out;
    }
    // index of the successor that can never run, or -1
    bool alias = false;
    int dead(Blk &b) {
        alias = false;
        auto &l = b.in.back();
        if (l.op != O_JCC || b.suc.size() != 2 || b.in.size() < 2)
            return -1;
        int ci = (int)b.in.size() - 2;
        while (ci > 0 && !b.in[ci].wf)
            ci--;
        auto &c = b.in[ci];
        i64 civ = c.iv;
        bool known = c.imm;
        if (!known) {
            int g = c.src < 16 ? c.src : c.dst;
            for (int k = ci - 1; k >= 0 && g < 16; k--)
                if (b.in[k].wr >> g & 1) {
                    if (b.in[k].op == O_ZERO)
                        known = true, civ = 0;
                    break;
                }
        }
        if (c.mn != ZYDIS_MNEMONIC_CMP || !c.glob || !known || !c.mr || c.mw || wr.count(c.disp) ||
            G.count(u32(c.disp)))
            return -1;
        auto z = im.sec(c.disp);
        if (!z)
            return -1;
        for (int k = 0; k < 16; k++) {
            if (leaD.count(u32(c.disp - k))) {
                alias = true;
                return -1;
            }
            if (k && wr.count(u32(c.disp - k)))
                break; // another variable starts here
        }
        int32_t v = 0;
        if (!im.rd(u32(c.disp), v))
            v = 0;
        if (relocs.count(u32(c.disp)))
            return -1;
        int32_t i = civ;
        bool t;
        switch (l.mn) {
        case ZYDIS_MNEMONIC_JB:
            t = (u32)v < (u32)i;
            break;
        case ZYDIS_MNEMONIC_JNB:
            t = (u32)v >= (u32)i;
            break;
        case ZYDIS_MNEMONIC_JBE:
            t = (u32)v <= (u32)i;
            break;
        case ZYDIS_MNEMONIC_JNBE:
            t = (u32)v > (u32)i;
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
    bool unset(Blk &b) {
        for (int k = (int)b.in.size() - 2; k >= 0; k--)
            if (b.in[k].wf) {
                auto &c = b.in[k];
                int32_t v = 0;
                im.rd(u32(c.disp), v);
                auto &l = b.in.back();
                return c.mn == ZYDIS_MNEMONIC_CMP && c.glob && c.w == 32 && !v && (!c.imm || !c.iv) &&
                       (l.mn == ZYDIS_MNEMONIC_JZ || l.mn == ZYDIS_MNEMONIC_JNZ);
            }
        return false;
    }
    bool gHit(i64 a) {
        for (int k = 0; k < 4; k++)
            if (G.count(u32(a - k)))
                return true;
        return false;
    }

    // entry block's start may have preds; blocks are in address order so find it
    int entry(Fn &f) {
        for (size_t k = 0; k < f.bl.size(); k++)
            if (f.bl[k].a == f.a)
                return k;
        return 0;
    }

    void taint(Fn &f, bool rec) {
        if (f.bl.empty())
            return;
        size_t n = f.bl.size();
        int en = entry(f);
        vector<St> in(n);
        std::unordered_map<i64, u8> stk;
        std::unordered_map<i64, Val> stv;
        std::set<int> wl{en};
        vector<char> tb(n, 0), tb0(n, 0);
        in[en].init = true;
        in[en].r[4] = {2, 0};
        for (int q : {1, 2, 8, 9}) {
            in[en].r[q] = {3, ai(q) * 0x100000};
            in[en].c[q] = 2 << ai(q);
        }
        u8 real = 1 | 32;
        if (auto q = argT.find(f.a); q != argT.end())
            real |= q->second << 1; // colours that carry CPU information here
        bool fgn = false;
        auto am = argMem.find(f.a);
        std::set<std::pair<int, u32>> refs;
        std::set<u32> sel, selD;
        u8 rc = 0;
        auto step = [&](int k, St s, bool fin) -> St {
            auto &b = f.bl[k];
            auto addr = [&](const Ins &x, Val &o) {
                if (x.glob) {
                    o = {1, x.disp};
                    return true;
                }
                if (x.mb < 16 && x.mi == 16 && s.r[x.mb].k && s.r[x.mb].k < 4) {
                    o = {s.r[x.mb].k, s.r[x.mb].v + x.disp};
                    return true;
                }
                return false;
            };
            auto dn = [&](i64 v) {
                if (fin && !im.exec(v) && im.sec(v))
                    selD.insert(node(v));
            };
            auto ref = [&](Val v) {
                if (fin && v.k == 1 && im.exec(v.v) && idx.count(v.v))
                    refs.insert({k, (u32)v.v});
            };
            auto mem = [&](Val a) -> u8 {
                if (a.k == 1)
                    return gHit(a.v) ? 1 : 0;
                if (a.k == 2) {
                    for (int z = 0; z < 8; z++) {
                        auto q = stk.find(a.v - z);
                        if (q != stk.end() && q->second)
                            return q->second;
                    }
                    return 0;
                }
                if (a.k == 3 && am != argMem.end())
                    for (int z = 0; z < 8; z++)
                        if (am->second.count(a.v - z))
                            return 32;
                return 0;
            };
            auto fl = [&](const Ins &x) -> u8 {
                return useFld && x.mb < 16 && x.mb != 4 && x.mb != 5 && x.mi == 16 && x.disp >= 0x20 &&
                               fld.count(x.disp)
                           ? 64
                           : 0;
            };
            auto put = [&](Val a, u8 c) {
                if (a.k == 1) {
                    if ((c & 1) && !im.exec(a.v))
                        gadd(a.v);
                } else if (a.k == 2) {
                    u8 &o = stk[a.v];
                    if ((o | c) != o) {
                        o |= c;
                        again = true;
                    }
                    if ((c & 1) && a.v >= 8 && a.v < 256 && ptrOff[f.a].insert(4 * 0x100000 + a.v).second)
                        chg = true;
                } else if (a.k == 3 && (c & 1) && (a.v & 0xfffff) < 4096) {
                    if (ptrOff[f.a].insert(a.v).second)
                        chg = true;
                }
            };
            auto pass = [&](u32 t) {
                if (!t || !idx.count(t))
                    return;
                u32 m = 0;
                for (int q : {1, 2, 8, 9}) {
                    int i = ai(q);
                    Val v = s.r[q];
                    if (s.c[q] & real & ~32)
                        m |= 1u << i;
                    if (s.c[q] & 32)
                        m |= 1u << i;
                    if (v.k == 1 && !im.exec(v.v)) {
                        auto g = G.lower_bound(u32(v.v));
                        for (; g != G.end() && *g < v.v + 128; ++g)
                            if (argMem[t].insert(i * 0x100000 + (*g - v.v)).second)
                                chg = true;
                    }
                    if (v.k == 2)
                        for (auto &z : stk)
                            if ((z.second & real) && z.first >= v.v && z.first < v.v + 128 && (v.v < -0) &&
                                argMem[t].insert(i * 0x100000 + z.first - v.v).second)
                                chg = true;
                    if (v.k == 3 && am != argMem.end())
                        for (i64 z : am->second)
                            if (z >= v.v && z < v.v + 128 && (z >> 20) == (v.v >> 20) && t != f.a &&
                                argMem[t].size() < 64 && argMem[t].insert(i * 0x100000 + z - v.v).second)
                                chg = true;
                }
                m &= live(fn[idx[t]]);
                u32 &o = argT[t];
                if ((o | m) != o) {
                    o |= m;
                    chg = true;
                }
                if (auto p = ptrOff.find(t); p != ptrOff.end()) {
                    auto cp = p->second;
                    for (i64 z : cp) {
                        int i = z >> 20;
                        if (i == 4) {
                            if (s.r[4].k == 2)
                                put({2, s.r[4].v - 8 + (z & 0xfffff)}, 1);
                            continue;
                        }
                        int q = i == 0 ? 1 : i == 1 ? 2 : i == 2 ? 8 : 9;
                        Val v = s.r[q];
                        if (v.k)
                            put({v.k, v.v + (z & 0xfffff)}, 1);
                    }
                }
            };
            auto ret = [&](u32 t) -> u8 {
                auto q = retC.find(t);
                if (q == retC.end())
                    return 0;
                u8 o = q->second & 1;
                for (int z : {1, 2, 8, 9})
                    if (q->second >> (1 + ai(z)) & 1)
                        o |= s.c[z];
                return o;
            };
            for (auto &x : b.in) {
                u8 c = 0;
                Val a;
                bool ha = (x.mr || x.mw) && addr(x, a);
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
                    for (int q = 0; q < 16; q++)
                        if (q != 4 && (x.rd >> q & 1) && !((ad >> q & 1) && !(x.dst == q || x.src == q)))
                            c |= s.c[q];
                    if (x.mr && ha && a.k != 3)
                        c |= mem(a);
                    else if (x.mr && ha)
                        c |= mem(a) | fl(x);
                    else if (x.mr)
                        c |= fl(x);
                    if (x.rf)
                        c |= s.fc;
                }
                switch (x.op) {
                case O_CPUID:
                    for (int q : {0, 1, 2, 3}) {
                        s.c[q] = 1;
                        s.r[q] = {};
                    }
                    continue;
                case O_JMP:
                case O_JCC:
                    if (x.tgt != f.a && idx.count(x.tgt)) {
                        pass(x.tgt);
                        if (x.op == O_JMP)
                            rc |= ret(x.tgt);
                    }
                    continue;
                case O_CALL:
                case O_CALLI: {
                    string nm;
                    u32 t = 0;
                    u8 o = 0;
                    if (x.op == O_CALL) {
                        t = x.tgt;
                        nm = thunk(t);
                        pass(t);
                        o = ret(t);
                    } else if (x.glob) {
                        auto q = imp.find(x.disp);
                        if (q != imp.end())
                            nm = q->second;
                    }
                    if (x.op == O_CALLI && nm.empty()) {
                        i64 sl = x.mr ? (ha && a.k == 1 ? a.v : 0)
                                      : (x.dst < 16 && s.r[x.dst].k == 4 ? s.r[x.dst].v : 0);
                        u64 v;
                        if (sl && relocs.count(u32(sl)) && im.rd(u32(sl), v) && v > im.base &&
                            v < im.base + im.size)
                            o |= ret(u32(v - im.base));
                    }
                    if (t && exn.count(t) && featImport(exn[t]))
                        o |= 1;
                    if (featImport(nm) && nm == "IsProcessorFeaturePresent") {
                        i64 w = -1;
                        for (auto &y : b.in) {
                            if (&y == &x)
                                break;
                            if (y.wr >> 1 & 1)
                                w = (y.op == O_MOV && y.imm) ? y.iv : -1;
                        }
                        if (w == 23)
                            nm.clear();
                    }
                    if (featImport(nm)) {
                        o = 1;
                        if (nm[0] != 'I' && nm[0] != 'G')
                            for (int q : {1, 2, 8, 9})
                                if (s.r[q].k == 1 || s.r[q].k == 2)
                                    for (int z = 0; z < 64; z += 4)
                                        put({s.r[q].k, s.r[q].v + z}, 1);
                    }
                    if (x.op == O_CALL ? foreignThunk(t) : x.glob && foreign.count(u32(x.disp)))
                        o |= 128;
                    u32 cl = 0xf07;
                    if (t && idx.count(t))
                        cl = leafWr(fn[idx[t]]);
                    for (int q : {1, 2, 8, 9})
                        ref(s.r[q]);
                    for (int q : {0, 1, 2, 8, 9, 10, 11})
                        if (cl >> q & 1) {
                            s.r[q] = {};
                            s.c[q] = 0;
                        }
                    if (cl & 1)
                        s.c[0] = o;
                    s.fc = 0;
                    continue;
                }
                case O_RET:
                    rc |= s.c[0];
                    ref(s.r[0]);
                    continue;
                case O_ZERO:
                    s.r[x.dst] = {};
                    s.c[x.dst] = 0;
                    s.fc = 0;
                    continue;
                case O_PUSH:
                    s.r[4].v -= 8;
                    if (s.r[4].k == 2 && x.dst < 16) {
                        if (c)
                            put(s.r[4], c);
                        spill(stv, s.r[4].v, s.r[x.dst]);
                    }
                    continue;
                case O_POP:
                    s.r[4].v += 8;
                    if (x.dst < 16) {
                        s.r[x.dst] = {};
                        s.c[x.dst] = 0;
                    }
                    continue;
                case O_ADDI:
                    if (s.r[x.dst].k)
                        s.r[x.dst].v += x.disp;
                    s.fc = s.c[x.dst];
                    continue;
                case O_LEA: {
                    Val v;
                    if (addr(x, v))
                        s.r[x.dst] = v;
                    else
                        s.r[x.dst] = {};
                    u8 z = 0;
                    for (int q = 0; q < 16; q++)
                        if (ad >> q & 1)
                            z |= s.c[q];
                    s.c[x.dst] = v.k ? 0 : z;
                    continue;
                }
                case O_CMOV:
                    if (s.fc & real) {
                        for (int q : {x.dst, x.src})
                            if (q < 16 && s.r[q].k == 1) {
                                if (im.exec(s.r[q].v)) {
                                    if (fin)
                                        sel.insert(s.r[q].v);
                                } else
                                    dn(s.r[q].v);
                            }
                        if (x.mr && ha && a.k == 1)
                            dn(a.v);
                    } else {
                        if (x.src < 16)
                            ref(s.r[x.src]);
                        ref(s.r[x.dst]);
                    }
                    s.r[x.dst] = {};
                    s.c[x.dst] |= c;
                    continue;
                default:
                    break;
                }
                if (x.mr && x.glob && foreign.count(u32(x.disp)))
                    c |= 64; // address of a variable of another module
                if (x.mr && x.mb < 16 && x.mb != 4 && (s.c[x.mb] & 64))
                    c |= 128; // its value
                Val sv;
                if (x.op == O_MOV && x.src < 16 && !x.mr)
                    sv = s.r[x.src];
                if (x.op == O_MOV && x.mr && ha) {
                    if (a.k == 1 && relocs.count(u32(a.v))) {
                        auto z = im.sec(a.v);
                        u64 v;
                        if (z && (!z->w || (!wr.count(u32(a.v)) && !leaD.count(u32(a.v)))) &&
                            im.rd(u32(a.v), v) && v >= im.base && v < im.base + im.size)
                            sv = {1, i64(v - im.base)};
                    }
                    if (a.k == 2) {
                        auto q = stv.find(a.v);
                        if (q != stv.end() && q->second.k < 9)
                            sv = q->second;
                    }
                }
                if (x.op == O_MOV && x.mr && ha && !sv.k && a.k == 1 && relocs.count(u32(a.v)))
                    sv = {4, a.v};
                if (x.mr && x.mb < 16 && x.mi < 16 && (s.c[x.mi] & real) && s.r[x.mb].k == 1)
                    dn(s.r[x.mb].v + x.disp);
                if (x.mw && x.op != O_CPUID) {
                    u8 w = 0;
                    if (x.op == O_MOV) {
                        ref(sv);
                        if (x.src < 16)
                            w = s.c[x.src];
                    } else
                        w = c;
                    if (ha) {
                        if (a.k == 2 && x.op == O_MOV && x.src < 16)
                            spill(stv, a.v, sv);
                        if (w)
                            put(a, w);
                        if (useFld && (w & 1) && a.k == 3 && x.disp >= 0x20 && fld.insert(x.disp).second)
                            chg = true;
                        // values chosen by control flow: constants written by the detector itself or behind a
                        // CPUID branch
                        else if ((a.k == 1 || a.k == 3) && !sv.k &&
                                 ((f.cpuid && n < 400) || (f.srcb && b.guard && x.imm && n <= 12)))
                            put(a, 1);
                    } else if (useFld && !fin && (w & 1) && x.mb < 16 && x.disp >= 0x20 && x.mi == 16) {
                        if (fld.insert(x.disp).second)
                            chg = true;
                    } else if (fin && (w & 1) && x.mb < 16) {
                        heapSt.insert(f.a);
                        heapOff.insert({f.a, x.disp});
                    }
                }
                if (x.op != O_MOV)
                    c &= ~64;
                for (int q = 0; q < 16; q++)
                    if (x.wr >> q & 1) {
                        if (q == 4) {
                            // a large or aligned frame: SUB RSP, RAX after __chkstk, AND RSP, -32
                            if (x.op != O_MOV && s.r[4].k == 2 && s.r[4].v > -0x1000000 &&
                                (x.mn == ZYDIS_MNEMONIC_SUB || x.mn == ZYDIS_MNEMONIC_AND))
                                s.r[4].v -= 0x10000000;
                            else if (x.op != O_MOV)
                                s.r[4] = {};
                        } else
                            s.r[q] = {};
                        s.c[q] = c;
                    }
                if (f.cpuid && n < 400 && b.guard && x.imm && !x.mw && x.dst < 16 && x.dst != 4 && flow &&
                    (x.wr >> x.dst & 1))
                    s.c[x.dst] |= 1; // features |= bit behind a CPUID test
                if (x.op == O_MOV && x.dst < 16 && !x.mw)
                    s.r[x.dst] = sv;
                if (x.wf)
                    s.fc = c;
            }
            auto &l = b.in.back();
            if (l.op == O_JCC) {
                tb0[k] = (s.fc & 1) != 0;
                // an unwritten switch whose address may be known elsewhere can be anything, like a check
                tb[k] = (s.fc & real) || dead(b) >= 0 || (alias && unset(b));
                f.ft |= (s.fc & real) != 0;
                // bits of a value that another module returned may be its CPU flags
                if (s.fc & 128)
                    for (int z = (int)b.in.size() - 2; z >= 0; z--)
                        if (b.in[z].wf) {
                            auto m = b.in[z].mn;
                            tb[k] |= b.in[z].imm && m == ZYDIS_MNEMONIC_CMP && b.in[z].iv > 0 &&
                                     b.in[z].iv < 16 && l.mn != ZYDIS_MNEMONIC_JZ &&
                                     l.mn != ZYDIS_MNEMONIC_JNZ; // a level
                            tb[k] |= b.in[z].imm && (m == ZYDIS_MNEMONIC_TEST || m == ZYDIS_MNEMONIC_BT ||
                                                     (m == ZYDIS_MNEMONIC_AND && b.in[z].iv));
                            fgn |= tb[k];
                            break;
                        }
            }
            if (l.op == O_JMPI && !l.glob) {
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
            return s;
        };
        int gi = 0;
        long budget = 60L * n + 2000;
        while (!wl.empty() && budget-- > 0) {
            int k = *wl.begin();
            wl.erase(wl.begin());
            again = false;
            St o = step(k, in[k], false);
            if (again && gi++ < 200)
                for (size_t q = 0; q < n; q++)
                    if (in[q].init)
                        wl.insert(q);
            for (int t : f.bl[k].suc) {
                St &d = in[t];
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
                    if ((d.fc | o.fc) != d.fc) {
                        d.fc |= o.fc;
                        ch = true;
                    }
                }
                if (ch)
                    wl.insert(t);
            }
        }
        guards(f, tb, en);
        // newer code behind another module's flags: the program does ask about the CPU
        if (rec && fgn)
            for (auto &b : f.bl)
                for (auto &x : b.in) {
                    if (!b.guard)
                        continue;
                    asks |= x.e && !(allow >> x.e & 1);
                    if (x.op == O_CALL || x.op == O_JMP || (x.op == O_LEA && x.glob))
                        if (auto it = idx.find(u32(x.op == O_LEA ? x.disp : x.tgt)); it != idx.end())
                            asks |= newer(fn[it->second]);
                }
        bool sb = false, other = false;
        for (size_t k = 0; k < n; k++) {
            sb |= tb0[k];
            if (f.bl[k].in.back().op == O_JCC && !tb0[k])
                other = true;
        }
        if (sb != f.srcb) {
            f.srcb = sb;
            if (sb)
                chg = true;
        }
        for (size_t k = 0; k < n; k++)
            if (in[k].init) {
                St o = step(k, in[k], true);
                for (int t : f.bl[k].suc)
                    for (int q = 0; q < 16; q++)
                        if (o.r[q].k == 1 && im.exec(o.r[q].v) && !(in[t].r[q] == o.r[q]) &&
                            idx.count(o.r[q].v))
                            refs.insert({(int)k, (u32)o.r[q].v});
            }
        if (f.cpuid && n < 400) {
            bool leaf = true;
            for (auto &b : f.bl)
                for (auto &x : b.in)
                    if (x.op == O_CALLI || x.op == O_CALL)
                        leaf = false;
            if (leaf)
                rc |= 1;
        }
        if (sb && !other && n <= 12 && pure(f))
            rc |= 1;
        u8 &o = retC[f.a];
        if ((o | rc) != o) {
            if ((rc & 1) && !(o & 1))
                orderR.push_back(f.a);
            o |= rc;
            chg = true;
        }
        if (rec) {
            for (auto &r : refs)
                if (!sel.count(r.second))
                    f.ptrs.push_back(r);
            for (u32 s : sel)
                f.ptrs.push_back({-1, s});
            for (size_t k = 0; k < n; k++)
                for (auto &x : f.bl[k].in)
                    if (x.glob && (x.op == O_LEA || x.mr) && !im.exec(x.disp)) {
                        u32 d = node(x.disp);
                        f.data.push_back({selD.count(d) ? -1 : (int)k, d});
                    }
        }
    }
    // a predicate: feature branches only, no stores, reads nothing but CPU flags
    bool pure(Fn &f) {
        for (auto &b : f.bl)
            for (auto &x : b.in) {
                if (x.op == O_CALLI || x.op == O_JMPI)
                    return false;
                if (x.op == O_CALL || (x.op == O_JMP && !mineBlk(f, x.tgt))) {
                    auto q = retC.find(x.tgt);
                    if (q == retC.end() || !(q->second & 1))
                        return false;
                }
                if (x.mr && x.op != O_POP && !(x.glob && gHit(x.disp)) && x.mb != 4)
                    return false;
                if (x.mw && x.mb != 4)
                    return false;
            }
        return true;
    }
    u32 leafWr(Fn &f) {
        if (f.lw)
            return f.lw;
        // the stack cookie check runs just before RET and keeps the return value
        if (!f.bl.empty() && f.bl.size() <= 5) {
            auto &x = f.bl[entry(f)].in[0];
            if (x.mn == ZYDIS_MNEMONIC_CMP && x.glob && x.mr && (x.dst == 1 || x.src == 1))
                return f.lw = 1u << 1;
        }
        u32 m = 1;
        for (auto &b : f.bl)
            for (auto &x : b.in) {
                m |= x.wr;
                if (x.op == O_CPUID)
                    m |= 15;
                if (x.op == O_CALL || x.op == O_CALLI || x.op == O_JMPI ||
                    (x.op == O_JMP && !mineBlk(f, x.tgt)) || (x.op == O_JCC && !mineBlk(f, x.tgt)))
                    m |= 0xf07;
            }
        return f.lw = m;
    }
    bool mineBlk(Fn &f, u32 t) { return t >= f.a && t < f.b; }
    void spill(std::unordered_map<i64, Val> &m, i64 a, Val v) {
        auto it = m.find(a);
        if (it == m.end()) {
            m[a] = v;
            again = true;
        } else if (!(it->second == v) && it->second.k != 9) {
            it->second = {9, 0};
            again = true;
        }
    }
    struct GW {
        u32 a, fn, bl;
        bool set;
    };
    vector<GW> gw; // direct writes to globals; set: a constant other than the initial value
    // R2: a switch whose every change happens behind a CPU check tells the same as the check
    void switches() {
        for (size_t i = 0; i < gw.size();) {
            size_t j = i;
            bool ok = false, all = true;
            for (; j < gw.size() && gw[j].a == gw[i].a; j++) {
                bool g = fn[gw[j].fn].bl[gw[j].bl].guard;
                if (gw[j].set && g)
                    ok = true;
                else
                    all = false;
            }
            u32 a = gw[i].a;
            i = j;
            if (!ok || !all || G.count(a))
                continue;
            bool al = relocs.count(a);
            for (int k = 0; k < 16 && !al; k++) {
                al = leaD.count(a - k);
                if (k && wr.count(a - k))
                    break;
            }
            if (!al)
                gadd(a);
        }
    }
    bool again = false;
    std::set<u32> tables;
    std::unordered_set<u32> ptrOut;
    std::unordered_map<u32, u32> argT;
    std::set<u32> nodes;
    std::unordered_set<u32> wr, leaD;
    std::map<u32, vector<u32>> slots;
    std::map<u32, int> nl;
    std::map<u32, u32> nfrom;
    void gadd(i64 a) {
        if (a <= 0 || a > im.size)
            return;
        if (relocs.count(a) && false)
            return;
        if (G.insert(u32(a)).second)
            chg = true;
    }

    // Could this branch be a feature test the tracking missed? Bit tests, and small values compared for
    // equality or against a stored level. Pointer checks and loop bounds are not.
    bool maybe(Blk &b) {
        auto &l = b.in.back();
        if (l.op == O_JMPI && b.suc.size() > 1)
            return true; // switch, maybe over CPU levels
        if (l.op != O_JCC || b.in.size() < 2)
            return false;
        int ci = (int)b.in.size() - 2;
        while (ci > 0 && !b.in[ci].wf)
            ci--;
        auto &c = b.in[ci];
        if (c.mn == ZYDIS_MNEMONIC_CMP && c.imm && !c.mr && c.iv >= 0 && c.iv <= 15 && c.dst < 16) {
            // a small number that a call returned, such as a CPU level
            int g = c.dst;
            for (int k = ci - 1; k >= 0 && g < 16; k--) {
                auto &y = b.in[k];
                if (y.op == O_CALL || y.op == O_CALLI) {
                    if (g == 0)
                        return true;
                    if (g < 3 || (g > 7 && g < 12))
                        break;
                } else if (y.wr >> g & 1) {
                    if (y.op != O_MOV || y.mr || y.src >= 16)
                        break;
                    g = y.src;
                }
            }
        }
        bool eq = l.mn == ZYDIS_MNEMONIC_JZ || l.mn == ZYDIS_MNEMONIC_JNZ;
        for (int k = ci - 1; k >= 0 && c.mn != ZYDIS_MNEMONIC_BT; k--) {
            auto &y = b.in[k];
            if (y.op == O_CALL || y.op == O_CALLI) {
                string nm = y.op == O_CALL ? thunk(y.tgt) : y.glob && imp.count(y.disp) ? imp[y.disp] : "";
                if (!nm.empty() && !featImport(nm) && !(c.rd & ~1u) && !c.mr && (c.rd & 1))
                    return false;
                break;
            }
            if (y.wr & 1)
                break;
        }
        if (c.mn == ZYDIS_MNEMONIC_BT || c.op == O_CALL || c.op == O_CALLI || !c.wf)
            return true;
        if (c.mn == ZYDIS_MNEMONIC_TEST) {
            if (c.imm)
                return true;
            return c.w < 64 && (eq || l.mn == ZYDIS_MNEMONIC_JS || l.mn == ZYDIS_MNEMONIC_JNS);
        }
        if (c.mn == ZYDIS_MNEMONIC_CMP) {
            if (c.mr && c.glob)
                return true;
            for (auto &y : b.in)
                if (y.op == O_LEA && y.glob && im.exec(y.disp) && eq && (y.dst == c.src || y.dst == c.dst))
                    return true; // is the chosen function this one?
            return eq && (c.w < 64 || c.imm);
        }
        return eq && c.w < 64; // and, shr, dec, or
    }

    // Code after a call that never comes back belongs to somebody else, often to the checked branch.
    void noreturn() {
        static const std::set<string> names{"_invalid_parameter_noinfo_noreturn",
                                            "_invoke_watson",
                                            "abort",
                                            "terminate",
                                            "exit",
                                            "_exit",
                                            "_Exit",
                                            "quick_exit",
                                            "__std_terminate",
                                            "_CxxThrowException",
                                            "ExitProcess",
                                            "_purecall",
                                            "longjmp",
                                            "_wassert",
                                            "_assert",
                                            "__cxa_throw",
                                            "__cxa_rethrow",
                                            "__cxa_bad_cast",
                                            "__cxa_throw_bad_array_new_length",
                                            "_Unwind_Resume",
                                            "_ZSt9terminatev",
                                            "?terminate@@YAXXZ"};
        auto stops = [&](const string &s) {
            return names.count(s) || (s.rfind("?_X", 0) == 0 && s.find("@std@@YAX") != string::npos) ||
                   s.rfind("_ZSt17__throw", 0) == 0 ||
                   s.rfind("_ZSt2", 0) == 0 && s.find("__throw_") != string::npos;
        };
        std::unordered_set<u32> nr;
        for (auto &f : fn)
            if (stops(thunk(f.a)))
                nr.insert(f.a);
        for (int round = 0; round < 8; round++) {
            size_t was = nr.size();
            for (auto &f : fn) {
                bool cut = false;
                for (auto &b : f.bl)
                    for (size_t k = 0; k < b.in.size(); k++) {
                        auto &x = b.in[k];
                        bool s = x.op == O_CALL ? nr.count(x.tgt)
                                                : x.op == O_CALLI && x.glob && imp.count(u32(x.disp)) &&
                                                      stops(imp[u32(x.disp)]);
                        if (s && (k + 1 < b.in.size() || !b.suc.empty())) {
                            b.in.resize(k + 1);
                            b.suc.clear();
                            b.ends = true;
                            cut = true;
                            break;
                        }
                        if (s)
                            b.ends = true;
                    }
                if (cut) {
                    for (auto &b : f.bl)
                        b.pre.clear();
                    for (size_t k = 0; k < f.bl.size(); k++)
                        for (int s : f.bl[k].suc)
                            f.bl[s].pre.push_back(k);
                }
                if (nr.count(f.a) || f.bl.empty() || f.unres)
                    continue;
                // can it return?
                vector<char> v(f.bl.size());
                vector<int> st{entry(f)};
                v[st[0]] = 1;
                bool back = false;
                while (!st.empty() && !back) {
                    auto &b = f.bl[st.back()];
                    st.pop_back();
                    auto &l = b.in.back();
                    if (!b.ends && (l.op == O_RET || l.op == O_JMPI || (b.suc.empty() && l.op != O_STOP) ||
                                    (l.op == O_JCC && b.suc.size() < 2)))
                        back = !(l.op == O_JMP && nr.count(l.tgt));
                    for (int s : b.suc)
                        if (!v[s]) {
                            v[s] = 1;
                            st.push_back(s);
                        }
                }
                if (!back)
                    nr.insert(f.a);
            }
            if (nr.size() == was && round)
                break;
        }
    }
    bool runtimePow = false;
    // Reading a jump table past its end can start in the middle of an instruction. Where two readings of the
    // same bytes disagree, newer instructions do not count.
    void overlap() {
        for (auto &f : fn) {
            if (!f.xm)
                continue;
            vector<std::pair<u32, u32>> v;
            for (auto &b : f.bl) {
                // tables between functions read as code: ENTER, CLI, INS and the like do not occur in
                // programs
                bool junk = false;
                for (auto &x : b.in)
                    switch (x.mn) {
                    case ZYDIS_MNEMONIC_ENTER:
                    case ZYDIS_MNEMONIC_CLI:
                    case ZYDIS_MNEMONIC_STI:
                    case ZYDIS_MNEMONIC_INSB:
                    case ZYDIS_MNEMONIC_INSD:
                    case ZYDIS_MNEMONIC_OUTSB:
                    case ZYDIS_MNEMONIC_OUTSD:
                    case ZYDIS_MNEMONIC_IN:
                    case ZYDIS_MNEMONIC_OUT:
                    case ZYDIS_MNEMONIC_HLT:
                    case ZYDIS_MNEMONIC_IRET:
                    case ZYDIS_MNEMONIC_IRETD:
                    case ZYDIS_MNEMONIC_XLAT:
                    case ZYDIS_MNEMONIC_CMC:
                    case ZYDIS_MNEMONIC_LOOP:
                    case ZYDIS_MNEMONIC_LOOPE:
                    case ZYDIS_MNEMONIC_LOOPNE:
                    case ZYDIS_MNEMONIC_JRCXZ:
                        junk = true;
                        break;
                    default:
                        break;
                    }
                if (junk)
                    for (auto &x : b.in)
                        x.e = NONE;
                for (auto &x : b.in)
                    v.push_back({x.rva, x.rva + x.len});
            }
            std::sort(v.begin(), v.end());
            std::unordered_set<u32> bad;
            u32 end = 0, last = 0;
            for (auto &p : v) {
                if (p.first != last && p.first < end) {
                    bad.insert(p.first);
                    bad.insert(last);
                }
                if (p.second >= end)
                    end = p.second, last = p.first;
            }
            f.xm = 0;
            for (auto &b : f.bl)
                for (auto &x : b.in) {
                    if (bad.count(x.rva))
                        x.e = NONE;
                    if (x.e)
                        f.xm |= 1u << x.e;
                }
        }
    }
    // the conditional jump that leaves the function is itself the possible test
    bool leaves(Fn &f, const std::pair<int, u32> &c) {
        auto &b = f.bl[c.first];
        return b.in.back().op == O_JCC && b.in.back().tgt == c.second && maybe(b);
    }

    // Can some outcome of the feature tests keep block B from running? Least fixpoint of
    // "B stays reachable": any successor at an ordinary branch, every successor at a feature branch.
    void guards(Fn &f, vector<char> &tb, int en) {
        vector<char> g;
        solve(f, tb, en, g);
        for (size_t b = 0; b < f.bl.size(); b++) {
            f.bl[b].guard = g[b];
            f.bl[b].tb = tb[b];
        }
    }
    void solve(Fn &f, vector<char> &tb, int en, vector<char> &out) {
        int n = f.bl.size();
        bool any = false;
        out.assign(n, 0);
        for (int b = 0; b < n; b++)
            any |= tb[b];
        if (!any)
            return;
        vector<vector<int>> suc(n), pre(n);
        vector<char> feat(n), leave(n);
        for (int b = 0; b < n; b++) {
            auto &l = f.bl[b].in.back();
            suc[b] = f.bl[b].suc;
            int dz = dead(f.bl[b]);
            if (dz >= 0)
                suc[b].erase(suc[b].begin() + dz);
            else if (tb[b]) {
                feat[b] = 1;
                if (l.op == O_JCC && suc[b].size() < 2)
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
        vector<int> cnt(n), mark(n, -1);
        for (int B = 0; B < n; B++) {
            if (easy[B])
                continue;
            if (!live[B]) {
                out[B] = 1;
                continue;
            }
            vector<int> st{B};
            mark[B] = B;
            std::unordered_map<int, int> c;
            while (!st.empty() && mark[en] != B) {
                int b = st.back();
                st.pop_back();
                for (int p : pre[b]) {
                    if (mark[p] == B)
                        continue;
                    if (feat[p] && (leave[p] || ++c[p] < (int)suc[p].size()))
                        continue;
                    mark[p] = B;
                    st.push_back(p);
                }
            }
            if (mark[en] != B)
                out[B] = 1;
        }
    }

    void run() {
        ZydisDecoderInit(&d, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        dirs();
        while (!todo.empty()) {
            u32 a = *todo.begin();
            todo.erase(todo.begin());
            build(a);
        }
        noreturn();
        overlap();
        // pow() of the Microsoft runtime runs one AVX move without a check, only for a signalling NaN. It is
        // in many files and nobody but Microsoft can change it, so it is a note and no alarm.
        for (auto &f : fn)
            if (f.xm) {
                u64 h = 1469598103934665603ull;
                for (auto &b : f.bl)
                    for (auto &x : b.in)
                        h = (h ^ x.mn) * 1099511628211ull;
                if (h == 0x29e91c4b1af97b96ull) {
                    runtimePow = true;
                    f.xm = 0;
                    for (auto &b : f.bl)
                        for (auto &x : b.in)
                            x.e = NONE;
                }
            }
        // static initialisers: _initterm(first,last)
        for (size_t k = 0; k < fn.size(); k++)
            for (auto &b : fn[k].bl) {
                i64 c = -1, dx = -1;
                for (auto &x : b.in) {
                    if (x.op == O_LEA && x.glob) {
                        if (x.dst == 1)
                            c = x.disp;
                        if (x.dst == 2)
                            dx = x.disp;
                    }
                    if (x.op == O_CALL || x.op == O_CALLI) {
                        string nm =
                            x.op == O_CALL ? thunk(x.tgt) : (x.glob && imp.count(x.disp) ? imp[x.disp] : "");
                        bool st = nm.empty() && x.op == O_CALL && c > 0 && dx > c && dx - c < 200000 &&
                                  (dx - c) % 8 == 0 && !im.exec(c) && [&] {
                                      u64 z = 1;
                                      return im.rd(u32(c), z) && z == 0;
                                  }();
                        if ((nm == "_initterm" || nm == "_initterm_e" || st) && c > 0 && dx > c &&
                            dx - c < 200000) {
                            vector<u32> v;
                            bool good = true;
                            for (i64 a = c; a < dx; a += 8) {
                                u64 q;
                                if (!im.rd(u32(a), q)) {
                                    good = false;
                                    break;
                                }
                                if (!q)
                                    continue;
                                if (!relocs.count(a) || !im.exec(q - im.base)) {
                                    good = false;
                                    break;
                                }
                                v.push_back(q - im.base);
                            }
                            if (good)
                                for (u32 a : v) {
                                    build(a);
                                    roots.push_back(a);
                                    initfn.insert(a);
                                }
                        }
                        c = dx = -1;
                    }
                }
            }
        while (!todo.empty()) {
            u32 a = *todo.begin();
            todo.erase(todo.begin());
            build(a);
        }
        if (relocs.empty())
            for (auto &z : im.s)
                if (!z.x)
                    for (u32 a = z.va; a + 8 <= z.va + std::min(z.vsz, z.rsz); a += 8) {
                        u64 v;
                        if (im.rd(a, v) && v > im.base && v < im.base + im.size &&
                            (idx.count(u32(v - im.base)))) {
                            relocs.insert(a);
                            dataptr.insert(u32(v - im.base));
                        }
                    }
        for (u32 a : relocs) {
            u64 m, v;
            if (im.rd(a - 8, m) && m == ~0ull && !relocs.count(a - 8) && [&] {
                    u32 q = a;
                    while (relocs.count(q))
                        q += 8;
                    u64 z = 1, y = 0;
                    return im.rd(q, z) && !z && im.rd(q + 8, y) && y == ~0ull;
                }())
                for (u32 q = a; im.rd(q, v) && v && relocs.count(q) && im.exec(u32(v - im.base)); q += 8) {
                    u32 t = v - im.base;
                    build(t);
                    roots.push_back(t);
                    initfn.insert(t);
                }
        }
        while (!todo.empty()) {
            u32 a = *todo.begin();
            todo.erase(todo.begin());
            build(a);
        }
        for (auto &f : fn)
            for (auto &b : f.bl)
                for (auto &x : b.in)
                    if (x.glob && !im.exec(x.disp)) {
                        if (x.mw)
                            wr.insert(x.disp);
                        if (x.op == O_LEA)
                            leaD.insert(x.disp);
                        if (x.op == O_LEA || x.mr)
                            nodes.insert(x.disp);
                    }
        for (u32 a : relocs) {
            u64 v;
            if (im.rd(a, v) && v > im.base && v < im.base + im.size && !im.exec(u32(v - im.base))) {
                nodes.insert(u32(v - im.base));
                leaD.insert(u32(v - im.base));
            }
        }
        for (auto &e : exn)
            (void)e;
        for (u32 a : relocs)
            if (!im.exec(a))
                slots[node(a)].push_back(a);
        // feature dataflow to a fixpoint
        auto want = [&](Fn &f) {
            if (f.cpuid)
                return true;
            if (!foreign.empty()) {
                bool nw = false, fo = false;
                for (auto &b : f.bl)
                    for (auto &x : b.in) {
                        nw |= x.e && !(allow >> x.e & 1);
                        if (x.op == O_CALL || (x.op == O_LEA && x.glob))
                            if (auto it = idx.find(u32(x.op == O_CALL ? x.tgt : x.disp)); it != idx.end())
                                nw |= newer(fn[it->second]);
                        fo |= x.op == O_CALL ? foreignThunk(x.tgt)
                                             : x.mr && x.glob && foreign.count(u32(x.disp));
                    }
                if (nw && fo)
                    return true;
            }
            if (auto q = argT.find(f.a); q != argT.end() && q->second)
                return true;
            if (auto q = argMem.find(f.a); q != argMem.end() && !q->second.empty())
                return true;
            for (auto &b : f.bl) {
                if (dead(b) >= 0 || alias)
                    return true;
                if (!fld.empty())
                    for (auto &x : b.in)
                        if (x.mr && x.mb < 16 && x.mb != 4 && x.mb != 5 && x.mi == 16 && x.disp >= 0x20 &&
                            fld.count(x.disp))
                            return true;
                for (auto &x : b.in) {
                    if (x.glob && (x.mr || x.op == O_LEA)) {
                        if (gHit(x.disp))
                            return true;
                        auto g = G.lower_bound(u32(x.disp));
                        if (x.op == O_LEA && g != G.end() && *g < x.disp + 128)
                            return true;
                        if (x.op == O_MOV && relocs.count(u32(x.disp))) {
                            u64 v;
                            if (im.rd(u32(x.disp), v) && v > im.base && v < im.base + im.size) {
                                auto g = G.lower_bound(u32(v - im.base));
                                if (g != G.end() && *g < v - im.base + 64)
                                    return true;
                            }
                        }
                    }
                    if (x.op == O_CALL || ((x.op == O_JMP || x.op == O_JCC) && x.tgt != f.a)) {
                        auto q = retC.find(x.tgt);
                        if (q != retC.end() && (q->second & 1))
                            return true;
                        auto p = ptrOff.find(x.tgt);
                        if (p != ptrOff.end() && !p->second.empty())
                            return true;
                        if (x.op == O_CALL && featImport(thunk(x.tgt)))
                            return true;
                    }
                    if (x.op == O_CALLI && x.glob && imp.count(x.disp) && featImport(imp[x.disp]))
                        return true;
                    if (x.op == O_CALL && exn.count(x.tgt) && featImport(exn[x.tgt]))
                        return true;
                    if (x.glob && x.mr && relocs.count(u32(x.disp))) {
                        u64 v;
                        if (im.rd(u32(x.disp), v) && v > im.base && v < im.base + im.size) {
                            u32 t = u32(v - im.base);
                            if (!im.exec(t) && relocs.count(t) && im.rd(t, v) && v > im.base &&
                                v < im.base + im.size)
                                t = u32(v - im.base);
                            if (im.exec(t)) {
                                auto q = retC.find(t);
                                if (q != retC.end() && (q->second & 1))
                                    return true;
                            }
                        }
                    }
                }
            }
            return false;
        };
        for (size_t k = 0; k < fn.size(); k++)
            for (size_t b = 0; b < fn[k].bl.size(); b++)
                for (auto &x : fn[k].bl[b].in)
                    if (x.glob && x.mw && !im.exec(x.disp)) {
                        u8 v = 0;
                        im.rd(u32(x.disp), v);
                        gw.push_back({u32(x.disp), (u32)k, (u32)b, x.op == O_MOV && x.imm && u8(x.iv) != v});
                    }
        std::sort(gw.begin(), gw.end(), [](auto &x, auto &y) { return x.a < y.a; });
        // small leaf helpers such as "flags & bit" need a summary before their callers run
        for (auto &f : fn)
            if (f.bl.size() <= 6)
                taint(f, false);
        int rounds = 0;
        do {
            chg = false;
            for (auto &f : fn)
                if (f.feat || want(f)) {
                    f.feat = true;
                    taint(f, false);
                }
            switches();
        } while (chg && ++rounds < 12);
        for (auto &f : fn) {
            if (f.feat) {
                taint(f, true);
            } else
                for (size_t k = 0; k < f.bl.size(); k++)
                    for (auto &x : f.bl[k].in) {
                        if (x.op == O_LEA && x.glob && idx.count(x.disp) && im.exec(x.disp))
                            f.ptrs.push_back({(int)k, (u32)x.disp});
                        if (x.glob && (x.op == O_LEA || x.mr) && !im.exec(x.disp))
                            f.data.push_back({(int)k, node(x.disp)});
                    }
            for (size_t k = 0; k < f.bl.size(); k++)
                for (auto &x : f.bl[k].in)
                    if ((x.op == O_CALL || x.op == O_JMP || x.op == O_JCC) && x.tgt != f.a &&
                        idx.count(x.tgt))
                        f.calls.push_back(
                            {x.op == O_JCC && f.bl[k].tb && &x == &f.bl[k].in.back() ? -1 : (int)k, x.tgt});
        }
        static const std::set<string> crt{"7b7c5846f24c1418", "735c62b803caa9d7", "56604bfbbd30269f",
                                          "ae9e6365d305772a", "b965094652e9f378", "25da571bc8dab4c1"};
        for (auto &f : fn)
            if (f.cpuid) {
                u64 h = 1469598103934665603ull;
                for (auto &b : f.bl)
                    for (auto &x : b.in)
                        h = (h ^ x.mn) * 1099511628211ull;
                char t[20];
                snprintf(t, 20, "%016llx", (unsigned long long)h);
                if (!crt.count(t))
                    user = true;
            }
        {
            std::set<u32> seen;
            for (auto &f : fn)
                for (auto &b : f.bl)
                    for (auto &x : b.in) {
                        if (x.op == O_CPUID)
                            seen.insert(x.rva);
                    }
            std::map<u32, u32> cov;
            for (auto &f : fn)
                for (auto &b : f.bl)
                    if (!b.in.empty())
                        cov[b.a] = std::max(cov[b.a], b.in.back().rva + b.in.back().len);
            for (auto &z : im.s)
                if (z.x)
                    for (u32 a = z.va; a + 2 < z.va + z.rsz; a++) {
                        const u8 *p = im.at(a, 2);
                        if (!p || p[0] != 0x0f || p[1] != 0xa2 || seen.count(a))
                            continue;
                        auto it = cov.upper_bound(a);
                        if (it != cov.begin() && a < (--it)->second)
                            continue;
                        user = true;
                    }
        }
        user |= asks;
        for (auto &x : imp)
            if (featImport(x.second) && x.second[0] != 'I')
                user = true;
        for (auto &f : fn)
            for (auto &b : f.bl)
                for (size_t k = 0; k < b.in.size(); k++) {
                    auto &x = b.in[k];
                    string nm = x.op == O_CALL
                                    ? thunk(x.tgt)
                                    : (x.op == O_CALLI && x.glob && imp.count(x.disp) ? imp[x.disp] : "");
                    if (nm != "IsProcessorFeaturePresent" && nm != "GetEnabledXStateFeatures")
                        continue;
                    i64 w = -1;
                    for (size_t j = 0; j < k; j++)
                        if (b.in[j].wr >> 1 & 1)
                            w = (b.in[j].op == O_MOV && b.in[j].imm) ? b.in[j].iv : -1;
                    if (nm[0] == 'G' || (w != 23 && w != 10 && w != -1 && w >= 6 && w != 12))
                        user = true;
                }
        // levels: 4 start-up path, 3 exported and used without a check inside, 2 via pointer, 1 behind a
        // check, 0 no caller found
        vector<vector<std::pair<bool, u32>>> q(5);
        auto up = [&](u32 t, int l, u32 fr) {
            auto it = idx.find(t);
            if (it == idx.end())
                return;
            Fn &f = fn[it->second];
            if (l > f.lvl) {
                f.lvl = l;
                f.from = fr;
                q[l].push_back({false, (u32)it->second});
            }
        };
        auto upd = [&](u32 d, int l, u32 fr) {
            if (!slots.count(d))
                return;
            auto it = nl.find(d);
            if (it == nl.end() || l > it->second) {
                nl[d] = l;
                nfrom[d] = fr;
                q[l].push_back({true, d});
            }
        };
        auto flow = [&] {
            for (int l = 4; l >= 0; l--)
                while (!q[l].empty()) {
                    auto [isd, k] = q[l].back();
                    q[l].pop_back();
                    if (isd) {
                        if (nl[k] != l)
                            continue;
                        for (u32 a : slots[k]) {
                            u64 v;
                            if (!im.rd(a, v) || v <= im.base || v >= im.base + im.size)
                                continue;
                            u32 t = v - im.base;
                            if (im.exec(t))
                                up(t, std::min(l, 2), k);
                            else
                                upd(node(t), std::min(l, 2), k);
                        }
                        continue;
                    }
                    Fn &f = fn[k];
                    if (f.lvl != l)
                        continue;
                    for (auto &c : f.calls)
                        up(c.second, (c.first < 0 || f.bl[c.first].guard) ? std::min(l, 1) : l, f.a);
                    for (auto &c : f.ptrs)
                        up(c.second, (c.first < 0 || f.bl[c.first].guard) ? std::min(l, 1) : std::min(l, 2),
                           f.a);
                    for (auto &c : f.data)
                        upd(c.second, (c.first < 0 || f.bl[c.first].guard) ? std::min(l, 1) : std::min(l, 2),
                            f.a);
                    l = std::max(l, 4) == 4 && false ? l : l;
                }
        };
        auto all = [&] {
            for (int z = 0; z < 50; z++) {
                bool any = false;
                for (auto &v : q)
                    any |= !v.empty();
                if (!any)
                    break;
                flow();
            }
        };
        for (u32 r : roots)
            up(r, 4, 0);
        for (auto &e : exn)
            if (ent(e.second))
                up(e.first, 4, 0);
        all();
        // exports: outside callers are unknown. Seeds that carry no newer code themselves count as entry
        // points.
        {
            std::unordered_set<u32> used;
            for (auto &f : fn) {
                for (auto &c : f.calls)
                    used.insert(c.second);
                for (auto &c : f.ptrs)
                    used.insert(c.second);
            }
            for (u32 p : dataptr)
                used.insert(p);
            for (int z = 0; z < 2; z++) {
                for (auto &e : exn) {
                    auto it = idx.find(e.first);
                    if (it == idx.end())
                        continue;
                    Fn &f = fn[it->second];
                    if (!newer(f) && !jumpsToNewer(f) && !named(e.second) &&
                        (z ? f.lvl < 0 : !used.count(e.first)))
                        up(e.first, 3, 0);
                }
                all();
            }
        }
        extq = true;
        for (auto &e : exn) {
            auto it = idx.find(e.first);
            if (it == idx.end())
                continue;
            Fn &f = fn[it->second];
            f.byname = named(e.second);
            if (f.lvl < 0) {
                f.lvl = 0;
                f.ext = true;
                q[0].push_back({false, (u32)it->second});
            } else if (f.lvl <= 2)
                f.ext = true;
        }
        all();
        // plain paths: direct calls from start-up or an export with no branch that might be a feature test
        {
            for (auto &f : fn) {
                vector<char> t, g;
                for (auto &b : f.bl)
                    t.push_back(b.tb || maybe(b));
                if (!f.bl.empty())
                    solve(f, t, entry(f), g);
                for (size_t b = 0; b < f.bl.size(); b++)
                    f.bl[b].soft = g[b] || f.bl[b].guard;
            }
            vector<u32> st;
            auto go = [&](u32 t, u32 fr) {
                auto it = idx.find(t);
                if (it != idx.end() && !fn[it->second].plain && fn[it->second].lvl >= 3) {
                    fn[it->second].plain = true;
                    fn[it->second].pfrom = fr;
                    st.push_back(it->second);
                }
            };
            for (u32 r : roots)
                go(r, 0);
            for (auto &e : exn)
                if (auto it = idx.find(e.first); it != idx.end() && !newer(fn[it->second]) &&
                                                 !jumpsToNewer(fn[it->second]) && fn[it->second].lvl >= 3 &&
                                                 !named(e.second))
                    go(e.first, 0);
            while (!st.empty()) {
                Fn &f = fn[st.back()];
                st.pop_back();
                for (auto &c : f.calls)
                    if (c.first >= 0 && !f.bl[c.first].soft && !leaves(f, c))
                        go(c.second, f.a);
            }
        }
        // or two call steps upwards that are free of possible feature tests, whatever comes before them
        {
            vector<vector<int>> by(fn.size());
            for (size_t k = 0; k < fn.size(); k++)
                for (auto &c : fn[k].calls)
                    if (auto it = idx.find(c.second); it != idx.end() && fn[k].lvl >= 3 && c.first >= 0 &&
                                                      !fn[k].bl[c.first].soft && !leaves(fn[k], c))
                        by[it->second].push_back((int)k);
            bool every = getenv("EVERY");
            auto thunkish = [&](int k) { return fn[k].bl.size() == 1 && fn[k].bl[0].in.size() == 1; };
            for (size_t k = 0; k < fn.size(); k++) {
                Fn &f = fn[k];
                if (f.lvl < 3 || !newer(f))
                    continue;
                std::set<std::pair<int, int>> seen{{(int)k, 0}};
                vector<std::pair<int, int>> st{{(int)k, 0}};
                while (!st.empty() && f.steps < 4) {
                    auto [g, d] = st.back();
                    st.pop_back();
                    for (int u : by[g]) {
                        // functions with newer code of their own belong to the same variant and prove nothing
                        int e = d + (!thunkish(u) && (every || !newer(fn[u])));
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
        for (auto &d : slots)
            if (!nl.count(d.first)) {
                for (u32 a : d.second) {
                    u64 v;
                    if (im.rd(a, v) && im.exec(u32(v - im.base))) {
                        auto it = idx.find(u32(v - im.base));
                        if (it != idx.end() && fn[it->second].lvl <= 0)
                            fn[it->second].orph = true;
                    }
                }
                upd(d.first, 0, 0);
            }
        for (size_t k = 0; k < fn.size(); k++)
            if (fn[k].lvl < 0) {
                fn[k].lvl = 0;
                q[0].push_back({false, (u32)k});
            }
        all();
    }
    bool extq = false;
    u32 allow = 0;
    // the export's own name says which CPU it is for, so its caller has to check
    static bool named(const string &s0) {
        string s;
        for (char c : s0)
            s += tolower(c);
        for (const char *k : {"avx",     "sse4",   "sse_4", "ssse3",   "popcnt",  "lzcnt",       "aesni",
                              "shani",   "sha_ni", "clmul", "bmi1",    "bmi2",    "fma3",        "x86_64_v",
                              "x86_fma", "_fma_",  "f16c",  "haswell", "skylake", "sandybridge", "icelake"})
            if (s.find(k) != string::npos)
                return true;
        // lambdas and templates of the standard library are exported by accident, their callers are in the
        // file
        if (s0.find("<lambda") != string::npos ||
            (s0.rfind("??$", 0) == 0 && s0.find("@std@@") != string::npos))
            return true;
        // crc32cHw, crc32_hw
        for (const char *k : {"Hw", "_hw", "HW"})
            for (size_t p = s0.find(k); p != string::npos; p = s0.find(k, p + 1)) {
                char z = p + strlen(k) < s0.size() ? s0[p + strlen(k)] : 0;
                if (!(z >= 'a' && z <= 'z') && (k[0] != 'H' || (p && s0[p - 1] >= 'a' && s0[p - 1] <= 'z')))
                    return true;
            }
        return false;
    }
    // .NET programs check the CPU when they start and stop with this message
    bool refuses() {
        string s;
        auto hit = [&] {
            if (s.size() < 12)
                return false;
            auto has = [&](std::initializer_list<const char *> l) {
                for (auto k : l)
                    if (s.find(k) != string::npos)
                        return true;
                return false;
            };
            return has({"required instruction"});
        };
        for (auto &z : im.s)
            for (int step : {1, 2})
                for (int o = 0; !z.x && o < step; o++) {
                    const u8 *p = im.at(z.va, std::min(z.vsz, z.rsz));
                    s.clear();
                    for (u32 k = o; p && k < std::min(z.vsz, z.rsz); k += step) {
                        if (p[k] >= 32 && p[k] < 127 && (step == 1 || !p[k + 1]))
                            s += tolower(p[k]);
                        else {
                            if (hit())
                                return true;
                            s.clear();
                        }
                    }
                }
        return false;
    }
    bool ent(const string &s) { return s.rfind("PyInit_", 0) == 0 || s.rfind("napi_register", 0) == 0; }
    bool newer(Fn &f) { return f.xm & ~allow; }
    bool jumpsToNewer(Fn &f) {
        if (f.bl.size() != 1 || f.bl[0].in.size() != 1 || f.bl[0].in[0].op != O_JMP)
            return false;
        auto it = idx.find(f.bl[0].in[0].tgt);
        return it != idx.end() && newer(fn[it->second]);
    }
};

int main(int c, char **v) {
    u32 allow = 0;
    bool list = false;
    int show = 0;
    string only;
    u32 chain = 0;
    for (int i = 1; i < c; i++) {
        string a = v[i];
        if (a == "-l") {
            list = true;
            continue;
        }
        if (a.rfind("--allow=", 0) == 0) {
            string s = a.substr(8) + ",";
            size_t p;
            while ((p = s.find(',')) != string::npos) {
                string t = s.substr(0, p);
                s = s.substr(p + 1);
                for (int k = 1; k < NEXT; k++)
                    if (t == EN[k])
                        allow |= 1u << k;
            }
            continue;
        }
        if (a.rfind("--chain=", 0) == 0) {
            chain = std::stoul(a.substr(8), 0, 16);
            continue;
        }
        An A;
        if (!A.im.load(v[i])) {
            printf("%s\tSKIP\t%s\n", v[i], A.im.err.c_str());
            continue;
        }
        A.allow = allow;
        A.run();
        u64 pb = 0, db = 0;
        for (auto &p : A.pd)
            pb += p.second - p.first;
        for (auto &f : A.fn)
            for (auto &b : f.bl)
                for (auto &x : b.in)
                    if (A.inPd(x.rva))
                        db += x.len;
        int cp = 0, un = 0;
        for (auto &f : A.fn) {
            cp += f.cpuid;
            un += f.unres;
        }
        string nm = v[i];
        nm = nm.substr(nm.find_last_of('/') + 1);
        printf("== %s user=%d heap=%zu refuse=%d fn=%zu insn=%llu covered=%.1f%% cpuid_fn=%d "
               "unresolved_jt=%d init=%zu "
               "bad=%llu\n",
               nm.c_str(), (int)A.user, A.heapSt.size(), A.refuses(), A.fn.size(),
               (unsigned long long)A.ninsn, pb ? 100.0 * db / pb : 0, cp, un, A.initfn.size(),
               (unsigned long long)A.bad);
        // per ext x verdict; a use is judged by its own block and its function's level
        std::map<int, std::map<int, int>> T;
        vector<std::tuple<int, u32, string>> L;
        for (auto &f : A.fn) {
            if (!(f.xm & ~allow))
                continue;
            std::map<int, std::pair<int, int>> best;
            u32 m = 0, at = 0;
            int bl = -4;
            for (auto &b : f.bl)
                for (auto &x : b.in)
                    if (x.e && !(allow >> x.e & 1)) {
                        int l = b.guard ? std::max(1, std::min(f.lvl, 1)) : f.lvl;
                        if (!l)
                            l = f.ext ? (f.byname ? -3 : -1) : f.orph ? -2 : 0;
                        auto &r = best[x.e];
                        if (!r.second || l > r.first)
                            r = {l, 1};
                        m |= 1u << x.e;
                        if (l > bl) {
                            bl = l;
                            at = x.rva;
                        }
                    }
            u32 pl = 0;
            for (auto &b : f.bl)
                for (auto &x : b.in)
                    if (x.e && !(allow >> x.e & 1) && f.lvl == 4 && (f.plain || f.steps >= 2) && !b.soft &&
                        !(f.xm >> AVX512 & 1))
                        pl |= 1u << x.e;
            for (auto &e : best)
                T[e.first][e.second.first]++, T[e.first][9] += pl >> e.first & 1;
            string s;
            for (int k = 1; k < NEXT; k++)
                if (m >> k & 1)
                    s += string(s.empty() ? "" : "+") + EN[k];
            L.push_back({bl, f.a,
                         s + " at " +
                             [&] {
                                 char t[20];
                                 snprintf(t, 20, "%x", at);
                                 return string(t);
                             }() +
                             " " + (pl ? "[open" + std::to_string(f.steps) + (f.plain ? "p] " : "] ") : "") +
                             f.name + (A.initfn.count(f.a) ? " [init]" : "")});
        }
        if (A.runtimePow)
            printf("note: pow() of the Microsoft runtime needs AVX for a signalling NaN\n");
        printf("   ext start export pointer checked extonly orphan none open byname\n");
        for (auto &e : T)
            printf("   %-9s %7d %7d %7d %7d %7d %7d %7d %7d %7d\n", EN[e.first], e.second[4], e.second[3],
                   e.second[2], e.second[1], e.second[-1], e.second[-2], e.second[0], e.second[9],
                   e.second[-3]);
        if (list) {
            std::sort(L.rbegin(), L.rend());
            for (auto &t : L) {
                Fn &f = A.fn[A.idx[std::get<1>(t)]];
                printf("   L%d fn %x <- %x  %s\n", std::get<0>(t), std::get<1>(t), f.from,
                       std::get<2>(t).c_str());
            }
        }
        if (getenv("RR")) {
            int k = 0;
            for (auto &f : A.fn) {
                auto q = A.retC.find(f.a);
                if (q == A.retC.end() || !(q->second & 1) || f.cpuid)
                    continue;
                bool ch = false;
                for (auto &b : f.bl)
                    for (auto &x : b.in)
                        if ((x.op == O_CALL || x.op == O_JMP || x.op == O_JCC) && x.tgt != f.a) {
                            auto z = A.retC.find(x.tgt);
                            if (z != A.retC.end() && (z->second & 1))
                                ch = true;
                        }
                if (!ch) {
                    u32 g = 0;
                    for (auto &b : f.bl)
                        for (auto &x : b.in)
                            if (x.glob && x.mr && A.gHit(x.disp))
                                g = x.disp;
                    printf("RR %x bl%zu src%d G%x callers%d\n", f.a, f.bl.size(), f.srcb, g, [&] {
                        int c = 0;
                        for (auto &h : A.fn)
                            for (auto &y : h.calls)
                                c += y.second == f.a;
                        return c;
                    }());
                    if (++k > 400)
                        break;
                }
            }
        }
        if (getenv("OR")) {
            for (size_t k = 0; k < A.orderR.size() && k < 60; k++) {
                auto &f = A.fn[A.idx[A.orderR[k]]];
                int c = 0;
                for (auto &h : A.fn)
                    for (auto &y : h.calls)
                        c += y.second == f.a;
                printf("OR %zu %x bl%zu cpuid%d src%d callers%d\n", k, f.a, f.bl.size(), f.cpuid, f.srcb, c);
            }
        }
        if (getenv("RT")) {
            std::map<u32, int> n;
            for (auto &f : A.fn)
                for (auto &b : f.bl)
                    for (auto &x : b.in)
                        if (x.op == O_CALL && x.tgt) {
                            auto q = A.retC.find(x.tgt);
                            if (q != A.retC.end() && (q->second & 1) && b.in.back().op == O_JCC)
                                n[x.tgt]++;
                        }
            vector<std::pair<int, u32>> v;
            for (auto &x : n)
                v.push_back({x.second, x.first});
            std::sort(v.rbegin(), v.rend());
            for (size_t k = 0; k < v.size() && k < 14; k++) {
                auto &f = A.fn[A.idx[v[k].second]];
                printf("RT %d %x cpuid%d src%d bl%zu\n", v[k].first, v[k].second, f.cpuid, f.srcb,
                       f.bl.size());
            }
        }
        if (getenv("EV")) {
            srand(atoi(getenv("EV")));
            vector<int> c;
            for (size_t k = 0; k < A.fn.size(); k++) {
                Fn &f = A.fn[k];
                if (!(f.xm & ~allow))
                    continue;
                if (f.lvl == 1)
                    c.push_back(k);
                else
                    for (auto &b : f.bl)
                        if (b.guard) {
                            bool y = false;
                            for (auto &x : b.in)
                                y |= x.e && !(allow >> x.e & 1);
                            if (y) {
                                c.push_back(k);
                                break;
                            }
                        }
            }
            if (!c.empty()) {
                int k = c[rand() % c.size()];
                u32 a = A.fn[k].a, st = a;
                printf("EV %x ", a);
                if (A.fn[k].lvl != 1) {
                    for (auto &b : A.fn[k].bl)
                        if (b.tb) {
                            printf("inside branch %x", b.in.back().rva);
                            break;
                        }
                    puts("");
                } else
                    for (int h = 0; h < 30 && A.idx.count(a); h++) {
                        Fn &f = A.fn[A.idx[a]];
                        u32 p = f.from;
                        if (!A.idx.count(p)) {
                            printf("from data %x", p);
                            auto q = A.nfrom.find(p);
                            if (q != A.nfrom.end() && A.idx.count(q->second)) {
                                p = q->second;
                            } else
                                break;
                        }
                        Fn &g = A.fn[A.idx[p]];
                        if (g.lvl != 1 || true) {
                            int tb = -1, nt = 0;
                            for (size_t b = 0; b < g.bl.size(); b++)
                                if (g.bl[b].tb) {
                                    nt++;
                                    if (tb < 0)
                                        tb = b;
                                }
                            if (nt && g.lvl != 1) {
                                auto &l = g.bl[tb].in.back();
                                printf("caller %x lvl%d nt%d branch %x", g.a, g.lvl, nt, l.rva);
                                break;
                            }
                            if (g.lvl != 1) {
                                printf("caller %x lvl%d no-branch(select)", g.a, g.lvl);
                                break;
                            }
                        }
                        a = p;
                        if (h == 29)
                            puts("");
                    }
                puts("");
            }
        }
        if (getenv("FH"))
            for (auto &f : A.fn) {
                int l = -9;
                int c = 0;
                u64 h = 1469598103934665603ull;
                for (auto &b : f.bl)
                    for (auto &x : b.in) {
                        h = (h ^ x.mn) * 1099511628211ull;
                        c++;
                        if (x.e && !(allow >> x.e & 1))
                            l = std::max(l, b.guard ? 1 : f.lvl);
                    }
                if (l > -9 && c >= 60)
                    printf("FH %016llx %d %x %d\n", (unsigned long long)h, l, f.a, c);
            }
        if (getenv("CH")) {
            for (auto &f : A.fn)
                if (f.cpuid) {
                    u64 h = 1469598103934665603ull;
                    int c = 0;
                    for (auto &b : f.bl)
                        for (auto &x : b.in) {
                            h = (h ^ x.mn) * 1099511628211ull;
                            c++;
                        }
                    printf("CH %016llx %d %x\n", (unsigned long long)h, c, f.a);
                }
            for (auto &x : A.imp)
                if (A.featImport(x.second) && x.second[0] != 'I')
                    printf("CI %s\n", x.second.c_str());
        }
        if (getenv("ST")) {
            int L[6]{}, ft = 0, at = 0;
            for (auto &f : A.fn) {
                L[std::max(0, f.lvl)]++;
                ft += f.ft;
            }
            for (auto &x : A.argT)
                at += x.second != 0;
            printf("levels none %d chk %d ptr %d exp %d start %d; functions with a feature branch %d, "
                   "tainted args %d, G %zu, retT %zu, ptrOut %zu\n",
                   L[0], L[1], L[2], L[3], L[4], ft, at, A.G.size(),
                   (size_t)std::count_if(A.retC.begin(), A.retC.end(), [](auto &x) { return x.second & 1; }),
                   A.ptrOff.size());
        }
        if (getenv("GD")) {
            for (auto &x : A.argT)
                if (x.second)
                    printf("argT %x %x\n", x.first, x.second);
            for (u32 g : std::set<u32>(A.G.begin(), A.G.end()))
                printf("G %x\n", g);
            for (auto &x : A.retC)
                if (x.second & 1)
                    printf("retT %x\n", x.first);
            for (auto &x : A.ptrOff)
                for (i64 z : x.second)
                    printf("ptrOff %x %llx\n", x.first, (long long)z);
        }
        if (getenv("DUMP")) {
            u32 a = std::stoul(getenv("DUMP"), 0, 16);
            auto &f = A.fn[A.idx[a]];
            for (auto &b : f.bl) {
                printf("B%x g%d t%d :", b.a, b.guard, b.tb);
                for (int s : b.suc)
                    printf(" %x", f.bl[s].a);
                printf("  <-");
                for (int s : b.pre)
                    printf(" %x", f.bl[s].a);
                puts("");
            }
        }
        if (chain) {
            for (u32 a = chain; a && A.idx.count(a); a = A.fn[A.idx[a]].from) {
                auto &f = A.fn[A.idx[a]];
                printf("   chain %x L%d %s%s\n", a, f.lvl, f.name.c_str(),
                       A.initfn.count(a) ? " [init]" : "");
                if (f.plain)
                    f.from = f.pfrom;
                if (show++ > 40)
                    break;
            }
        }
    }
}
