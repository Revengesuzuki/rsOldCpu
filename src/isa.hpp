// Instruction sets newer than plain x86-64, and which processors have them
#pragma once
#include <Zydis/Zydis.h>
#include <cstdint>
#include <string>
#include <vector>

enum Isa : uint8_t {
    NONE,
    SSE3,
    CX16,
    SSSE3,
    SSE41,
    SSE42,
    POPCNT,
    AES,
    PCLMUL,
    AVX,
    F16C,
    FMA,
    AVX2,
    BMI1,
    LZCNT,
    MOVBE,
    ADX,
    SHA,
    AVX512,
    SSE4A,
    XOP, // with FMA4 and TBM
    BMI2,
    // From here on: a fallback normally stands next to these, or they come together with sets above.
    // They are listed and never raise an alarm.
    RDRAND,
    RDSEED,
    VAES,
    VPCLMUL,
    GFNI,
    AVXVNNI,
    ISA_COUNT
};
using IsaSet = uint32_t; // one bit for each Isa

const char *isaName(int isa);
std::string isaNames(IsaSet set);
Isa isaOf(const ZydisDecodedInstruction &i);
inline bool noteOnly(int isa) {
    return isa >= RDRAND;
}

struct Cpu {
    const char *name;
    IsaSet has;
    const char *note;
};
const std::vector<Cpu> &cpus();
const Cpu *findCpu(const std::string &name);
