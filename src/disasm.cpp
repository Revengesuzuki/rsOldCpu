// Reading the file: imports, exports, relocations, function limits, blocks
#include "analysis.hpp"
#include <algorithm>
#include <cctype>

// modules of Windows and of the language runtimes; anything else is another part of the program
bool Analysis::systemModule(string s) {
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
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

static int gpr(ZydisRegister r, bool x86) {
    if (r == ZYDIS_REGISTER_NONE)
        return 16;
    if (x86) {
        r = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LEGACY_32, r);
        return r >= ZYDIS_REGISTER_EAX && r <= ZYDIS_REGISTER_EDI ? r - ZYDIS_REGISTER_EAX : 16;
    }
    ZydisRegister l = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, r);
    return l >= ZYDIS_REGISTER_RAX && l <= ZYDIS_REGISTER_R15 ? l - ZYDIS_REGISTER_RAX : 16;
}

bool Analysis::decode(u32 r, Ins &o) {
    const u8 *p = nullptr;
    u32 n = 15;
    auto s = image.sec(r);
    if (!s || !s->x)
        return false;
    u32 left = s->rsz - (r - s->va);
    n = std::min(n, left);
    p = image.at(r, n);
    if (!p)
        return false;
    ZydisDecodedInstruction i;
    ZydisDecodedOperand op[ZYDIS_MAX_OPERAND_COUNT];
    if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, p, n, &i, op)))
        return false;
    o = Ins{};
    o.rva = r;
    o.len = i.length;
    o.isa = isaOf(i);
    o.w = i.operand_width;
    auto m = i.mnemonic;
    o.mn = m;
    for (int k = 0; k < i.operand_count; k++)
        if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
            o.iv = op[k].imm.value.s;
    for (int k = 0; k < i.operand_count; k++) {
        auto &q = op[k];
        bool R = q.actions & ZYDIS_OPERAND_ACTION_MASK_READ, W = q.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE;
        if (q.type == ZYDIS_OPERAND_TYPE_REGISTER) {
            int g = gpr(q.reg.value, x86());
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
        } else if (q.type == ZYDIS_OPERAND_TYPE_MEMORY && q.visibility != ZYDIS_OPERAND_VISIBILITY_HIDDEN) {
            if (q.mem.base == ZYDIS_REGISTER_RIP) {
                o.glob = true;
                o.disp = (i64)r + i.length + q.mem.disp.value;
            } else {
                o.mb = gpr(q.mem.base, x86());
                o.mi = gpr(q.mem.index, x86());
                o.disp = q.mem.disp.value;
                u32 to = u32(q.mem.disp.value) - u32(image.base);
                if (x86() && to < image.size && q.mem.segment != ZYDIS_REGISTER_FS && image.sec(to)) {
                    if (o.mb == 16 && o.mi == 16) {
                        o.glob = true;
                        o.disp = to;
                    } else
                        o.ref = to, o.table = true; // table[index]
                }
            }
            if (q.mem.type == ZYDIS_MEMOP_TYPE_MEM) {
                o.mr |= R;
                o.mw |= W;
            }
        } else if (q.type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
            o.imm = true;
    }
    if (x86() && o.imm)
        for (int k = 0; k < 2; k++) {
            u32 to = u32(i.raw.imm[k].value.u) - u32(image.base);
            if (i.raw.imm[k].size == 32 && !i.raw.imm[k].is_relative && to < image.size && image.sec(to) &&
                (relocs.empty() || relocs.count(r + i.raw.imm[k].offset)))
                o.ref = to, o.table = false;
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
        o.op = rel() ? Op::Call : Op::CallIndirect;
    else if (m == ZYDIS_MNEMONIC_JMP)
        o.op = rel() ? Op::Jmp : Op::JmpIndirect;
    else if (i.meta.category == ZYDIS_CATEGORY_COND_BR && rel())
        o.op = Op::Jcc;
    else if (m == ZYDIS_MNEMONIC_RET)
        o.op = Op::Ret;
    else if (m == ZYDIS_MNEMONIC_INT3 || m == ZYDIS_MNEMONIC_UD2)
        o.op = Op::Stop;
    else if (m == ZYDIS_MNEMONIC_INT && op[0].imm.value.u == 0x29)
        o.op = Op::Stop;
    else if (m == ZYDIS_MNEMONIC_CPUID || m == ZYDIS_MNEMONIC_XGETBV)
        o.op = Op::Cpuid;
    else if (m == ZYDIS_MNEMONIC_MOV || m == ZYDIS_MNEMONIC_MOVZX || m == ZYDIS_MNEMONIC_MOVSXD)
        o.op = Op::Mov;
    else if (m == ZYDIS_MNEMONIC_LEA)
        o.op = Op::Lea;
    else if ((m == ZYDIS_MNEMONIC_ADD || m == ZYDIS_MNEMONIC_SUB) && o.dst < 16 && o.imm) {
        o.op = Op::AddImm;
        for (int k = 0; k < 2; k++)
            if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE)
                o.disp = m == ZYDIS_MNEMONIC_ADD ? op[k].imm.value.s : -op[k].imm.value.s;
    } else if ((m == ZYDIS_MNEMONIC_CMP || m == ZYDIS_MNEMONIC_AND) && o.imm) {
        for (int k = 0; k < 2; k++)
            if (op[k].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && op[k].imm.value.u < 2000)
                o.cmp = op[k].imm.value.u + 1;
    } else if (m == ZYDIS_MNEMONIC_PUSH)
        o.op = Op::Push;
    else if (m == ZYDIS_MNEMONIC_POP)
        o.op = Op::Pop;
    else if (m >= ZYDIS_MNEMONIC_CMOVB && m <= ZYDIS_MNEMONIC_CMOVZ)
        o.op = Op::Cmov;
    else if ((m == ZYDIS_MNEMONIC_XOR || m == ZYDIS_MNEMONIC_SUB) && o.dst < 16 && o.dst == o.src && !o.mr)
        o.op = Op::Zero;
    if (x86() && o.op == Op::Mov && o.imm && o.ref && o.dst < 16 && !o.mw) { // the same as LEA on x64
        o.op = Op::Lea;
        o.glob = true;
        o.disp = o.ref;
        o.imm = false;
    }
    return true;
}

void Analysis::readDirectories() {
    // imports; a damaged table can point at itself, but no file has more entries than it has room for
    size_t entries = 0;
    u64 names = 0;
    auto name = [&](u32 r) { // many entries can lead to one long name
        string s = image.str(r);
        if ((names += s.size()) > 100000000 + 2 * u64(image.f.size()))
            throw GaveUp();
        return s;
    };
    auto imports = [&](u32 r, bool delay) {
        for (u32 k = 0; r && k < 4000; k++) {
            u32 ilt, nm, iat;
            if (!delay) {
                u32 e = r + k * 20;
                if (!image.rd(e, ilt) || !image.rd(e + 12, nm) || !image.rd(e + 16, iat) || !nm)
                    break;
                if (!ilt)
                    ilt = iat;
            } else {
                u32 e = r + k * 32;
                if (!image.rd(e + 4, nm) || !image.rd(e + 12, iat) || !image.rd(e + 16, ilt) || !nm)
                    break;
            }
            const bool other = !systemModule(image.str(nm));
            for (u32 j = 0;; j++) {
                u64 v;
                if (!image.pointer(ilt + j * image.step, v) || !v)
                    break;
                if (++entries > image.f.size() / image.step)
                    return;
                if (other)
                    otherModules.insert(iat + j * image.step);
                imports_[iat + j * image.step] =
                    (v >> (image.step * 8 - 1)) ? ("#" + std::to_string(v & 0xffff)) : name((u32)v + 2);
            }
        }
    };
    imports(image.dir[1][0], false);
    imports(image.dir[13][0], true);
    // exports
    if (u32 e = image.dir[0][0]) {
        u32 nf, nn, af, an, ao;
        auto here = [&](u32 a) { return image.exec(a) && !image.exportTable(a); };
        if (image.rd(e + 20, nf) && image.rd(e + 24, nn) && image.rd(e + 28, af) && image.rd(e + 32, an) &&
            image.rd(e + 36, ao)) {
            for (u32 k = 0; k < nn; k++) {
                u32 n, a;
                u16 o;
                if (!image.rd(an + k * 4, n) || !image.rd(ao + k * 2, o))
                    break;
                if (image.rd(af + o * 4, a) && here(a))
                    exports_[a] = name(n);
            }
            for (u32 k = 0; k < nf; k++) {
                u32 a;
                if (!image.rd(af + k * 4, a))
                    break;
                if (here(a) && !exports_.count(a))
                    exports_[a] = "ord";
            }
        }
    }
    // relocs
    for (u32 r = image.dir[5][0], end = r + image.dir[5][1]; r && r + 8 <= end;) {
        u32 pg, sz;
        if (!image.rd(r, pg) || !image.rd(r + 4, sz) || sz < 8)
            break;
        for (u32 q = r + 8; q + 2 <= r + sz; q += 2) {
            u16 t;
            if (!image.rd(q, t))
                break;
            if (t >> 12 == (x86() ? 3 : 10)) {
                u32 a = pg + (t & 0xfff);
                relocs.insert(a);
                u64 v;
                if (image.pointer(a, v) && v >= image.base && image.exec(u32(v - image.base)) &&
                    !image.exec(a))
                    dataPointers.insert(u32(v - image.base));
            }
        }
        if (sz > end - r)
            break;
        r += sz;
    }
    if (x86())
        findLabels();
    // pdata, chained entries go to the parent
    std::map<u32, u32> par;
    u32 n = x86() ? 0 : u32(std::min<u64>(image.dir[3][1], image.f.size()) / 12);
    for (u32 k = 0; k < n; k++) {
        u32 a, b, u;
        u32 e = image.dir[3][0] + k * 12;
        if (!image.rd(e, a) || !image.rd(e + 4, b) || !image.rd(e + 8, u) || !a)
            continue;
        pdata.push_back({a, b});
        u8 v;
        u32 root = a;
        for (int h = 0; h < 32 && !(u & 1) && image.rd(u, v) && ((v >> 3) & 4); h++) {
            u8 c;
            if (!image.rd(u + 2, c))
                break;
            u32 q = u + 4 + ((c + 1) & ~1) * 2;
            u32 pa, pu;
            if (!image.rd(q, pa) || !image.rd(q + 8, pu))
                break;
            root = pa;
            u = pu;
        }
        if (root != a)
            par[a] = root;
    }
    std::sort(pdata.begin(), pdata.end());
    for (auto &p : pdata)
        if (!par.count(p.first))
            todo.insert(p.first);
    chunk = par;
    if (image.ep) {
        roots.push_back(image.ep);
        todo.insert(image.ep);
    }
    for (auto &e : exports_)
        todo.insert(e.first);
    for (u32 p : dataPointers)
        if (x86())
            later.insert(p);
        else if (!inPdata(p) || isStart(p))
            todo.insert(p);
    if (u32 t = image.dir[9][0]) {
        u64 cb;
        if (image.pointer(t + 3 * image.step, cb) && cb > image.base)
            for (u32 a = cb - image.base;; a += image.step) {
                u64 v;
                if (!image.pointer(a, v) || !v)
                    break;
                u32 f = v - image.base;
                if (!image.exec(f))
                    break;
                roots.push_back(f);
                initialisers.insert(f);
                todo.insert(f);
            }
    }
}

// x86: JMP [table + index * 4] names its table. The entries up to the next address that code names are places
// inside a function.
void Analysis::findLabels() {
    std::set<u32> named, tables; // many jumps can share a table
    for (u32 a : relocs) {
        u64 v;
        if (!image.exec(a) || !image.pointer(a, v))
            continue;
        u32 t = u32(v - image.base);
        named.insert(t);
        const u8 *p = image.at(a - 3, 3);
        if (p && p[0] == 0xff && p[1] == 0x24 && (p[2] & 0xc7) == 0x85)
            tables.insert(t);
    }
    for (u32 t : tables)
        for (u32 a = t; relocs.count(a) && (a == t || !named.count(a)); a += 4) {
            u64 v;
            if (!image.pointer(a, v) || !image.exec(u32(v - image.base)))
                break;
            labels.insert(u32(v - image.base));
        }
    for (u32 t : labels)
        dataPointers.erase(t);
}

int Analysis::pdataIndex(u32 r) {
    auto it = std::upper_bound(pdata.begin(), pdata.end(), std::make_pair(r, ~0u));
    if (it == pdata.begin())
        return -1;
    --it;
    return r < it->second ? int(it - pdata.begin()) : -1;
}

bool Analysis::inPdata(u32 r) {
    return pdataIndex(r) >= 0;
}

bool Analysis::isStart(u32 r) {
    int k = pdataIndex(r);
    return k >= 0 && pdata[k].first == r && !chunk.count(r);
}

u32 Analysis::owner(u32 r) {
    int k = pdataIndex(r);
    if (k < 0)
        return 0;
    u32 a = pdata[k].first;
    auto it = chunk.find(a);
    return it == chunk.end() ? a : it->second;
}

// APX has a prefix of its own, D5, and a fifth map of instructions behind the prefix of AVX-512
bool Analysis::apxAt(u32 r) {
    u8 c = 0, map = 0;
    for (int k = 0; k < 2 && image.rd(r, c) && (c == 0x66 || c == 0xf2 || c == 0xf3); k++)
        r++;
    return !x86() && image.rd(r, c) && (c == 0xd5 || (c == 0x62 && image.rd(r + 1, map) && (map & 7) == 4));
}

// Instructions that only appear where a table is read as code. No compiler for x64 writes them.
static bool inTables(const Ins &x) {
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
        return true;
    default:
        return false;
    }
}

void Analysis::buildFunction(u32 a) {
    if (indexOf.count(a) || !image.exec(a))
        return;
    int me = functions.size();
    indexOf[a] = me;
    functions.push_back({});
    Fn f;
    f.a = a;
    bool hasP = inPdata(a);
    u32 own = owner(a);
    auto mine = [&](u32 t) {
        if (t == a)
            return true;
        if (hasP)
            return owner(t) == own && (own == a || pdataIndex(t) == pdataIndex(a));
        return !inPdata(t) && !indexOf.count(t) && image.exec(t) && t + 0x4000 > a && t < a + 0x10000;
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
            if (!decode(r, x)) {
                badDecodes++;
                if (apxAt(r) && std::none_of(run.begin(), run.end(), inTables))
                    apxPlaces.push_back(r);
                break;
            }
            I[r] = x;
            run.push_back(x);
            if (++cnt > 400000)
                break;
            if (x.op == Op::Call && image.exec(x.tgt) && !inPdata(x.tgt))
                todo.insert(x.tgt);
            if (x.op == Op::Lea && x.glob && isStart(x.disp))
                todo.insert(x.disp);
            if (x86()) {
                read.insert(r);
                if (covered.size() < r + x.len)
                    covered.resize(r + x.len + covered.size() / 2);
                std::fill_n(covered.begin() + r, x.len, true);
                if (r < gap)
                    readTo = std::max(readTo, std::min(r + x.len, gap));
                if (x.ref && !x.table && image.exec(x.ref) && !labels.count(x.ref))
                    later.insert(x.ref);
            }
            if (x.op == Op::Jcc || x.op == Op::Jmp) {
                if (x.tgt != a ? mine(x.tgt) : true) {
                    lead.insert(x.tgt);
                    st.push_back(x.tgt);
                } else if (image.exec(x.tgt))
                    todo.insert(x.tgt);
            }
            if (x.op == Op::JmpIndirect) { // jump tables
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
                        if (y.op == Op::Lea && y.glob && lea < 0 && !image.exec(y.disp)) {
                            lea = y.disp;
                        }
                        if (y.op == Op::Mov && y.mr && !y.glob && y.mb < 16 && y.mi < 16 && msv < 0)
                            msv = y.disp;
                    }
                    auto grab = [&](i64 tb, i64 add) {
                        if (tb <= 0 || !image.sec(tb))
                            return;
                        u32 lim = 0;
                        for (auto &y : back)
                            if (y.cmp) {
                                lim = y.cmp;
                                break;
                            }
                        if (!lim)
                            lim = 2000;
                        if (auto next = tables.upper_bound(u32(tb)); next != tables.end())
                            lim = std::min<u32>(lim, (*next - u32(tb)) / 4);
                        tables.insert(u32(tb));
                        for (u32 k = 0; k < lim; k++) {
                            int32_t v;
                            if (!image.rd(u32(tb + k * 4), v))
                                break;
                            i64 t = add + v;
                            if (t <= 0 || t > image.size || !mine(t))
                                break;
                            T.push_back(t);
                        }
                    };
                    u32 table = x.ref;
                    if (x86() && !x.mr && x.dst < 16) // MOV reg, [table + index * 4]; JMP reg
                        for (auto &y : back)
                            if (&y != &back[0] && (y.wr >> x.dst & 1)) {
                                table = y.op == Op::Mov && y.table ? y.ref : 0;
                                break;
                            }
                    if (table) { // x86: JMP [table + index * 4]
                        u32 limit = 2000;
                        for (auto &y : back)
                            if (y.cmp) {
                                limit = y.cmp;
                                break;
                            }
                        for (u32 k = 0; k < limit; k++) {
                            u64 v;
                            if (!image.pointer(table + k * 4, v) || !mine(u32(v - image.base)) ||
                                (!relocs.empty() && !relocs.count(table + k * 4)))
                                break;
                            T.push_back(u32(v - image.base));
                        }
                    } else if (msv > 0x1000)
                        grab(msv, 0);
                    if (T.empty() && lea > 0)
                        grab(lea + (msv > 0 ? msv : 0), lea);
                    if (T.empty())
                        f.unresolved = true;
                    else
                        for (u32 t : T) {
                            // many jumps can share one table, and each of them leads to all of its entries
                            if (++entries > 10000000 + image.f.size())
                                throw GaveUp();
                            lead.insert(t);
                            st.push_back(t);
                        }
                    jt[x.rva] = T;
                }
                break;
            }
            if (x.op == Op::Ret || x.op == Op::Stop || x.op == Op::Jmp)
                break;
            r += x.len;
            if (x.op == Op::Jcc)
                lead.insert(r);
        }
    }
    // blocks
    std::map<u32, int> bi;
    for (auto &p : I) {
        bool nw = f.blocks.empty() || lead.count(p.first);
        if (!nw) {
            auto &l = f.blocks.back().code.back();
            if (l.rva + l.len != p.first || l.op == Op::Jmp || l.op == Op::JmpIndirect || l.op == Op::Jcc ||
                l.op == Op::Ret || l.op == Op::Stop)
                nw = true;
        }
        if (nw) {
            bi[p.first] = f.blocks.size();
            f.blocks.push_back({});
            f.blocks.back().a = p.first;
        }
        f.blocks.back().code.push_back(p.second);
    }
    f.blocks.shrink_to_fit();
    for (size_t k = 0; k < f.blocks.size(); k++) {
        auto &b = f.blocks[k];
        b.code.shrink_to_fit();
        auto &l = b.code.back();
        auto add = [&](u32 t) {
            auto it = bi.find(t);
            if (it != bi.end())
                b.next.push_back(it->second);
        };
        if (l.op == Op::Jcc) {
            add(l.tgt);
            add(l.rva + l.len);
        } else if (l.op == Op::Jmp)
            add(l.tgt);
        else if (l.op == Op::JmpIndirect) {
            for (u32 t : jt[l.rva])
                add(t);
            std::sort(b.next.begin(), b.next.end());
            b.next.erase(std::unique(b.next.begin(), b.next.end()), b.next.end());
        } else if (l.op != Op::Ret && l.op != Op::Stop)
            add(l.rva + l.len);
        for (auto &x : b.code) {
            if (x.op == Op::Cpuid)
                f.cpuid = true;
            if (x.isa)
                f.isas |= 1u << x.isa;
            instructions++;
            f.b = std::max(f.b, x.rva + x.len);
        }
    }
    for (size_t k = 0; k < f.blocks.size(); k++)
        for (int s : f.blocks[k].next)
            f.blocks[s].prev.push_back(k);
    auto e = exports_.find(a);
    if (e != exports_.end())
        f.name = e->second;
    functions[me] = std::move(f);
}

string Analysis::importThunk(u32 t) {
    auto it = indexOf.find(t);
    if (it == indexOf.end())
        return "";
    auto &f = functions[it->second];
    if (f.blocks.empty())
        return "";
    auto &x = f.blocks[0].code[0];
    if (x.op == Op::JmpIndirect && x.glob) {
        auto q = imports_.find(x.disp);
        if (q != imports_.end())
            return q->second;
    }
    return "";
}

// Code after a call that never comes back belongs to somebody else, often to the checked branch.
void Analysis::cutDeadCalls() {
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
               (s.rfind("_ZSt2", 0) == 0 && s.find("__throw_") != string::npos);
    };
    std::unordered_set<u32> nr;
    for (auto &f : functions)
        if (stops(importThunk(f.a)))
            nr.insert(f.a);
    for (int round = 0; round < 8; round++) {
        size_t was = nr.size();
        for (auto &f : functions) {
            bool cut = false;
            for (auto &b : f.blocks)
                for (size_t k = 0; k < b.code.size(); k++) {
                    auto &x = b.code[k];
                    bool s = x.op == Op::Call
                                 ? nr.count(x.tgt)
                                 : x.op == Op::CallIndirect && x.glob && imports_.count(u32(x.disp)) &&
                                       stops(imports_[u32(x.disp)]);
                    if (s && (k + 1 < b.code.size() || !b.next.empty())) {
                        b.code.resize(k + 1);
                        b.next.clear();
                        b.ends = true;
                        cut = true;
                        break;
                    }
                    if (s)
                        b.ends = true;
                }
            if (cut) {
                for (auto &b : f.blocks)
                    b.prev.clear();
                for (size_t k = 0; k < f.blocks.size(); k++)
                    for (int s : f.blocks[k].next)
                        f.blocks[s].prev.push_back(k);
            }
            if (nr.count(f.a) || f.blocks.empty() || f.unresolved)
                continue;
            // can it return?
            vector<char> v(f.blocks.size());
            vector<int> st{entry(f)};
            v[st[0]] = 1;
            bool back = false;
            while (!st.empty() && !back) {
                auto &b = f.blocks[st.back()];
                st.pop_back();
                auto &l = b.code.back();
                if (!b.ends &&
                    (l.op == Op::Ret || l.op == Op::JmpIndirect || (b.next.empty() && l.op != Op::Stop) ||
                     (l.op == Op::Jcc && b.next.size() < 2)))
                    back = !(l.op == Op::Jmp && nr.count(l.tgt));
                for (int s : b.next)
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

// x86: instructions that only appear where data is read as code
bool Analysis::neverCompiled(const Ins &x) {
    switch (x.mn) {
    case ZYDIS_MNEMONIC_AAA:
    case ZYDIS_MNEMONIC_AAD:
    case ZYDIS_MNEMONIC_AAM:
    case ZYDIS_MNEMONIC_AAS:
    case ZYDIS_MNEMONIC_ARPL:
    case ZYDIS_MNEMONIC_BOUND:
    case ZYDIS_MNEMONIC_CLI:
    case ZYDIS_MNEMONIC_CMC:
    case ZYDIS_MNEMONIC_DAA:
    case ZYDIS_MNEMONIC_DAS:
    case ZYDIS_MNEMONIC_ENTER:
    case ZYDIS_MNEMONIC_HLT:
    case ZYDIS_MNEMONIC_IN:
    case ZYDIS_MNEMONIC_INSB:
    case ZYDIS_MNEMONIC_INSD:
    case ZYDIS_MNEMONIC_INTO:
    case ZYDIS_MNEMONIC_IRETD:
    case ZYDIS_MNEMONIC_LDS:
    case ZYDIS_MNEMONIC_LES:
    case ZYDIS_MNEMONIC_LOOPE:
    case ZYDIS_MNEMONIC_LOOPNE:
    case ZYDIS_MNEMONIC_OUT:
    case ZYDIS_MNEMONIC_OUTSB:
    case ZYDIS_MNEMONIC_OUTSD:
    case ZYDIS_MNEMONIC_SALC:
    case ZYDIS_MNEMONIC_STI:
    case ZYDIS_MNEMONIC_XLAT:
        return true;
    default: // or a far jump or call
        return (x.op == Op::JmpIndirect || x.op == Op::CallIndirect) && !x.mr && x.dst > 15;
    }
}

// Reading a jump table past its end can start in the middle of an instruction. Where two readings of the
// same bytes disagree, newer instructions do not count.
void Analysis::dropJunk() {
    for (auto &f : functions) {
        if (!f.isas)
            continue;
        vector<std::pair<u32, u32>> v;
        for (auto &b : f.blocks) {
            // tables between functions read as code: ENTER, CLI, INS and the like do not occur in
            // programs
            bool junk = false;
            for (auto &x : b.code)
                junk |= inTables(x);
            if (x86())
                for (auto &x : b.code)
                    junk |= neverCompiled(x);
            if (junk)
                for (auto &x : b.code)
                    x.isa = NONE;
            for (auto &x : b.code)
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
        f.isas = 0;
        for (auto &b : f.blocks)
            for (auto &x : b.code) {
                if (bad.count(x.rva)) {
                    x.dropped = x.isa != NONE;
                    x.isa = NONE;
                }
                if (x.isa)
                    f.isas |= 1u << x.isa;
            }
    }
}

// the conditional jump that leaves the function is itself the possible test
bool Analysis::leaves(Fn &f, const std::pair<int, u32> &c) {
    auto &b = f.blocks[c.first];
    return b.code.back().op == Op::Jcc && b.code.back().tgt == c.second && b.likely;
}

// x86: how many bytes of arguments a call takes off the stack. For functions of other modules and calls
// through a pointer: all that was pushed for it, unless the caller cleans up.
u32 Analysis::cleanup(const Blk &b, const Ins &x) {
    if (x.op == Op::Call)
        if (auto &to = callee(x.tgt); to.index >= 0 && to.import.empty())
            return to.pops;
    size_t k = &x - b.code.data();
    for (size_t j = k + 1; j < b.code.size() && j < k + 4; j++)
        if (b.code[j].op == Op::AddImm && b.code[j].dst == 4)
            return 0;
    u32 bytes = 0;
    while (k-- > 0 && b.code[k].op != Op::Call && b.code[k].op != Op::CallIndirect)
        bytes += b.code[k].op == Op::Push ? 4 : 0;
    return bytes;
}
