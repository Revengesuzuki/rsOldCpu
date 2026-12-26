#include "isa.hpp"

static const char *const names[] = {"-",       "SSE3",       "CMPXCHG16B",   "SSSE3",   "SSE4.1", "SSE4.2",
                                    "POPCNT",  "AES",        "PCLMULQDQ",    "AVX",     "F16C",   "FMA",
                                    "AVX2",    "BMI1",       "LZCNT",        "MOVBE",   "ADX",    "SHA",
                                    "AVX-512", "SSE4A",      "XOP/FMA4/TBM", "BMI2",    "RDRAND", "RDSEED",
                                    "VAES",    "VPCLMULQDQ", "GFNI",         "AVX-VNNI"};
static_assert(sizeof names / sizeof *names == ISA_COUNT);

const char *isaName(int isa) {
    return names[isa];
}

std::string isaNames(IsaSet set) {
    std::string s;
    for (int k = 1; k < ISA_COUNT; k++)
        if (set >> k & 1)
            s += (s.empty() ? "" : ", ") + std::string(names[k]);
    return s;
}

Isa isaOf(const ZydisDecodedInstruction &i) {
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
        return SSSE3;
    case ZYDIS_ISA_SET_SSE4:
        return SSE41;
    case ZYDIS_ISA_SET_SSE42:
        return SSE42;
    case ZYDIS_ISA_SET_POPCNT:
        return POPCNT;
    case ZYDIS_ISA_SET_AES:
        return AES;
    case ZYDIS_ISA_SET_PCLMULQDQ:
        return PCLMUL;
    case ZYDIS_ISA_SET_AVX:
    case ZYDIS_ISA_SET_AVXAES:
        return AVX;
    case ZYDIS_ISA_SET_F16C:
        return F16C;
    case ZYDIS_ISA_SET_FMA:
        return FMA;
    case ZYDIS_ISA_SET_AVX2:
    case ZYDIS_ISA_SET_AVX2GATHER:
        return AVX2;
    case ZYDIS_ISA_SET_BMI1:
        return BMI1;
    case ZYDIS_ISA_SET_BMI2:
        return BMI2;
    case ZYDIS_ISA_SET_LZCNT:
        return LZCNT;
    case ZYDIS_ISA_SET_MOVBE:
        return MOVBE;
    case ZYDIS_ISA_SET_ADOX_ADCX:
        return ADX;
    case ZYDIS_ISA_SET_SHA:
        return SHA;
    case ZYDIS_ISA_SET_SSE4A:
        return SSE4A;
    case ZYDIS_ISA_SET_XOP:
    case ZYDIS_ISA_SET_FMA4:
    case ZYDIS_ISA_SET_TBM:
        return XOP;
    case ZYDIS_ISA_SET_VAES:
        return VAES;
    case ZYDIS_ISA_SET_VPCLMULQDQ:
        return VPCLMUL;
    case ZYDIS_ISA_SET_GFNI:
    case ZYDIS_ISA_SET_AVX_GFNI:
        return GFNI;
    case ZYDIS_ISA_SET_AVX_VNNI:
        return AVXVNNI;
    case ZYDIS_ISA_SET_RDRAND:
        return RDRAND;
    case ZYDIS_ISA_SET_RDSEED:
        return RDSEED;
    default:
        break;
    }
    if (i.meta.isa_ext == ZYDIS_ISA_EXT_AVX512EVEX || i.meta.isa_ext == ZYDIS_ISA_EXT_AVX512VEX)
        return AVX512;
    return NONE;
}

static constexpr IsaSet set(std::initializer_list<Isa> l) {
    IsaSet s = 0;
    for (Isa i : l)
        s |= 1u << i;
    return s;
}

// Taken from the -march tables of Clang 18, plus CMPXCHG16B. Clang leaves AES out where some models of a
// family lack it (Westmere to Broadwell), and so does this table.
const std::vector<Cpu> &cpus() {
    static constexpr IsaSet win = set({SSE3, CX16}), core2 = win | set({SSSE3}),
                            penryn = core2 | set({SSE41}), nehalem = penryn | set({SSE42, POPCNT}),
                            westmere = nehalem | set({PCLMUL}), sandy = westmere | set({AVX}),
                            ivy = sandy | set({F16C, RDRAND}),
                            haswell = ivy | set({AVX2, FMA, BMI1, BMI2, LZCNT, MOVBE}),
                            broadwell = haswell | set({ADX, RDSEED}), skylake = broadwell | set({AES}),
                            icelake = skylake | set({AVX512, SHA, VAES, VPCLMUL, GFNI}),
                            silvermont = westmere | set({MOVBE, RDRAND}),
                            goldmont = silvermont | set({AES, SHA, RDSEED}),
                            k10 = win | set({SSE4A, LZCNT, POPCNT}), bobcat = k10 | set({SSSE3}),
                            amdAvx = bobcat | set({SSE41, SSE42, AES, PCLMUL, AVX}),
                            piledriver = amdAvx | set({XOP, F16C, FMA, BMI1}),
                            zen = skylake | set({SHA, SSE4A}), zen3 = zen | set({VAES, VPCLMUL}),
                            v3 = nehalem | set({AVX, AVX2, F16C, FMA, BMI1, BMI2, LZCNT, MOVBE});
    static const std::vector<Cpu> all{
        {"windows10", win, "any processor that runs 64-bit Windows 10 (default)"},
        {"x86-64", 0, "the first 64-bit processors"},
        {"x86-64-v2", nehalem, ""},
        {"x86-64-v3", v3, ""},
        {"x86-64-v4", v3 | set({AVX512}), ""},
        {"core2", core2, "Intel 2006, 65 nm"},
        {"penryn", penryn, "Intel 2007"},
        {"nehalem", nehalem, "Intel 2008"},
        {"westmere", westmere, "Intel 2010"},
        {"sandybridge", sandy, "Intel 2011"},
        {"ivybridge", ivy, "Intel 2012"},
        {"haswell", haswell, "Intel 2013"},
        {"broadwell", broadwell, "Intel 2014"},
        {"skylake", skylake, "Intel 2015"},
        {"skylake-avx512", skylake | set({AVX512}), "Intel 2017, servers and X series"},
        {"icelake", icelake, "Intel 2019"},
        {"alderlake", (icelake & ~set({AVX512})) | set({AVXVNNI}), "Intel 2021"},
        {"bonnell", core2 | set({MOVBE}), "Intel Atom 2008"},
        {"silvermont", silvermont, "Intel Atom 2013"},
        {"goldmont", goldmont, "Intel Atom 2016"},
        {"tremont", goldmont | set({GFNI}), "Intel Atom 2020"},
        {"k10", k10, "AMD 2007, Phenom"},
        {"bobcat", bobcat, "AMD 2011"},
        {"jaguar", amdAvx | set({F16C, BMI1, MOVBE}), "AMD 2013"},
        {"bulldozer", amdAvx | set({XOP}), "AMD 2011, FX"},
        {"piledriver", piledriver, "AMD 2012"},
        {"steamroller", piledriver, "AMD 2014"},
        {"excavator", piledriver | set({AVX2, BMI2, MOVBE, RDRAND}), "AMD 2015"},
        {"zen", zen, "AMD 2017"},
        {"zen2", zen, "AMD 2019"},
        {"zen3", zen3, "AMD 2020"},
        {"zen4", zen3 | set({AVX512, GFNI}), "AMD 2022"},
    };
    return all;
}

const Cpu *findCpu(const std::string &name) {
    for (auto &c : cpus())
        if (name == c.name)
            return &c;
    return nullptr;
}
