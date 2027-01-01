// What a program sees and does on an older processor: which answers it gets when it asks about the processor,
// and which of its instructions that processor lacks. Knows nothing about Windows, so it can be tested
// everywhere. run.cpp uses it.
#pragma once
#include "analysis.hpp"
#include "symbols.hpp"
#include <functional>
#include <memory>

// The four registers of CPUID as this computer fills them, changed to what a processor with the sets HAS
// says. MAKER is the first register behind leaf 0, EBX.
struct Answers {
    IsaSet has;
    u32 maker = 0;
    void cpuid(u32 leaf, u32 part, u32 (&r)[4]) const;
    // the register that says which parts of the state Windows saves, as XGETBV reads it
    u64 state(u64 real) const;
    // has XSAVE, which no name in isa.hpp stands for. It came with AVX, and the small processors with SHA
    // have it without AVX. Some of the Penryn models do as well, but not the oldest.
    bool saves() const;
    // IsProcessorFeaturePresent: 0 or 1, or -1 when the answer of this computer is right
    int feature(u32 number) const;
};

// A place where the program has to be stopped
struct Stop {
    enum Kind : u8 { Newer, Cpuid, State } kind;
    Isa isa;
    u8 length;
};

// The registers that a way back through the calls needs, numbered as in the instructions
struct Registers {
    u64 r[16]{}, ip = 0;
};
using Memory = std::function<bool(u64 at, u64 &value)>;
// From the registers inside of a function to those of its caller, with the unwind table of the program at
// BASE. False at the end.
bool callerOf(const Image &image, u64 base, Registers &r, const Memory &memory);

struct Module {
    Image image;
    Symbols symbols;
    string name;
    std::map<u32, Stop> stops;
    vector<u32> unread; // places outside of the code that was read which look like CPUID
    size_t unsure = 0;  // places that are left out, because they may be in the middle of an instruction
    string why;         // it was not read, and why
    // Reads the program and everything about it
    Module(const Place &place, const string &name, IsaSet has, const std::filesystem::path &folder);
    // where the function around RVA begins
    u32 owner(u32 rva) const;
    // the same, as "1890 avx_direct"
    string function(u32 rva) const;

  private:
    vector<u32> starts;
    std::map<u32, u32>
        parts; // of functions that compilers have split: where each part begins, and its function
    std::map<u32, string> names;
};
