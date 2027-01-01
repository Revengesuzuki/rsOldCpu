// Finds the functions of a program and decides how each one is reached: with or without a CPU check on the
// way. The rules, and how often they were wrong, are described in docs/rules.md.
#pragma once
#include "isa.hpp"
#include "pe.hpp"
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

enum class Op : u8 {
    Other,
    Mov,
    Lea,
    AddImm,
    Cmov,
    Zero,
    Call,
    CallIndirect,
    Jmp,
    JmpIndirect,
    Jcc,
    Ret,
    Stop,
    Cpuid,
    Push,
    Pop
};

// Registers are numbered as in the instruction encoding: 0 RAX, 1 RCX, 2 RDX, 3 RBX, 4 RSP ... 15 R15, 16
// none. A large program has tens of millions of these, so the order of the fields matters.
struct Ins {
    u32 rva, tgt = 0;
    i64 disp = 0;       // address for RIP-relative operands, else displacement; the constant of AddImm
    i64 iv = 0;         // the constant
    u32 cmp = 0;        // CMP or AND with a small constant: the constant plus one
    u32 ref = 0;        // x86: address in this image that the instruction takes, as a constant or as a table
    u16 rd = 0, wr = 0; // registers read and written, one bit each
    u16 mn = 0;         // Zydis mnemonic
    Op op = Op::Other;
    Isa isa = NONE;
    u8 len = 0, dst = 16, src = 16, mb = 16, mi = 16;                    // memory base and index
    u8 w = 0;                                                            // operand width
    bool mr : 1 = false, mw : 1 = false, wf : 1 = false, rf : 1 = false; // reads and writes memory, flags
    bool glob : 1 = false, imm : 1 = false;
    bool table : 1 = false;   // REF is a table it reads with an index
    bool dropped : 1 = false; // ISA does not count, but the instruction may still run
};
static_assert(sizeof(Ins) <= 48);

struct Blk {
    u32 a = 0;
    vector<Ins> code;
    vector<int> next, prev;
    bool ends = false;   // ends in a call that never comes back
    bool guard = false;  // some answer to the CPU tests keeps it from running
    bool test = false;   // ends in a branch on CPU information
    bool soft = false;   // behind a branch that might be a feature test
    bool maybe = false;  // ends in a branch that might be a feature test
    bool likely = false; // the same without a look at TEST
};

struct Fn {
    u32 a = 0, b = 0; // start and end
    vector<Blk> blocks;
    bool cpuid = false, cpuidTest = false;
    bool tests = false; // has a branch on CPU information
    u32 written = 0;    // registers it changes
    bool unresolved = false;
    IsaSet isas = 0;
    vector<std::pair<int, u32>> calls, ptrs, data; // block and target; block -1: picked with a CPU value
    string name;
    int level = -1;
    bool plain = false, open = false;
    int steps = 0; // call steps upwards without a possible feature test, at most 4
    u32 from = 0, plainFrom = 0;
    bool gref = false, feat = false;
    int liveArgs = 0;
    bool exported = false, unreadTable = false, named = false;
};

// What is known about a register: 0 nothing, 1 global or code address, 2 stack, 3 argument, 4 loaded pointer
// x86: 5 a word of flags that starts as 0 and that no code writes; V is 1 when only high bits are left of it
struct Val {
    u8 k = 0;
    i64 v = 0;
    bool operator==(const Val &o) const { return k == o.k && v == o.v; }
};

// x86: a stack slot that may become an argument of the next call
struct Slot {
    i64 at = INT64_MIN;
    Val v;
    u8 c = 0;
};

struct State {
    Val r[17];
    u8 c[17]{};       // colours, see tracking.cpp
    u8 fc = 0;        // colours of the flags
    vector<Slot> out; // x86 only
    bool init = false;
};

struct Analysis {
    Image image;
    const class Symbols *symbols = nullptr; // names for the report, the analysis does not look at them
    IsaSet allow = 0;                       // sets the oldest processor has
    vector<Fn> functions;
    std::map<u32, int> indexOf; // function start to index
    std::map<u32, string> imports_, exports_;
    vector<std::pair<u32, u32>> pdata;
    std::set<u32> initialisers;
    std::map<u32, u32> nodeFrom; // pointer table to the function that reads it
    std::set<u32> heapStores;    // functions that keep CPU information in an object
    bool asksCpu = false;        // the program itself asks about the CPU
    bool runtimePow = false;     // has pow() of the Microsoft runtime
    u64 badDecodes = 0, instructions = 0;
    u64 apx = 0; // places among badDecodes that start like the instructions of APX, which Zydis does not know
    vector<u32> apxPlaces;
    bool tangled = false; // functions overlap so much that the analysis gave up

    struct GaveUp {}; // thrown when a file needs far more work than any real one
    void run();       // set image and allow first
    bool stopsPolitely();
    bool inPdata(u32 r);
    static int entry(const Fn &f); // the block where it starts
    bool newer(const Fn &f) const { return f.isas & ~allow; }
    // Blocks visited to name the branches in the report. A video encoder needs 170 million, most files less
    // than one million. When it gets too much, the report names no more of them.
    mutable u64 searched = 0;
    // Memory for all paths in the report. After a limit they are cut short.
    mutable u64 pathBytes = 0;
    bool searchedEnough() const { return searched > 600000000 + 10 * u64(image.f.size()); }

  private:
    friend struct Walk;
    struct Write {
        u32 a, function, block;
        bool set; // a constant other than the initial value
    };
    ZydisDecoder decoder;
    std::set<u32> todo, dataPointers, tables, nodes;
    std::map<u32, u32> chunk; // function part to its parent
    std::unordered_set<u32> relocs, written, addressed;
    std::unordered_set<u32>
        otherModules; // imports from modules that are not part of Windows or a language runtime
    vector<u32> roots;
    std::set<u32> later; // x86: possible function starts, used when nothing else has read that code
    std::unordered_set<u32> labels; // x86: targets of jump tables, which look like function pointers
    std::unordered_set<u32> read;   // x86: instructions read so far
    vector<bool> covered;           // x86: bytes that belong to an instruction read so far
    std::set<u32> cpuGlobals;       // globals that hold CPU information
    vector<Write> globalWrites;
    std::map<u32, std::set<i64>> outPointers,
        argMemory;                           // CPU information behind pointers, by argument and offset
    std::unordered_map<u32, u8> returns;     // colours a function returns
    std::unordered_map<u32, u32> argColours; // arguments that carry CPU information
    std::map<u32, vector<u32>> slots;        // pointer table to its entries
    std::map<u32, int> nodeLevel;
    vector<vector<std::pair<bool, u32>>> queue = vector<vector<std::pair<bool, u32>>>(5);
    bool asksOther = false, changed = false, again = false, alias = false;
    u32 farthest = 0;   // end of the code read so far
    size_t passed = 0;  // sections in front of it, when they are in order
    u64 passedCode = 0; // bytes of code in those
    // x86: the end of the code that was read in front of GAP, the place that fillGaps() looks at
    u32 gap = 0, readTo = 0;
    struct Callee { // what a direct call goes to, kept because the same functions are called again and again
        string import;
        bool feature, exported,
            foreign;  // by its name: tells about the CPU, as import or export; in otherModules
        int index;    // in FUNCTIONS, or -1
        u32 pops = 0; // x86: bytes of arguments that it takes off the stack
    };
    std::unordered_map<u32, Callee> callees;
    const Callee &callee(u32 t);
    u64 steps = 0; // blocks and instructions visited while following CPU information

    u64 entries = 0;                     // of all jump tables together
    std::set<std::pair<i64, i64>> lists; // that were looked at for initialisers

    // Of 2,033 files the slowest needed 375 million steps, and a library of 290 MB 600 million
    void spend(u64 n) {
        if ((steps += n) > 1000000000 + 10 * u64(image.f.size()))
            throw GaveUp();
    }

    // disasm.cpp
    bool x86() const { return image.step == 4; }
    static bool systemModule(string s);
    bool decode(u32 r, Ins &o);
    void readDirectories();
    void findLabels();
    int pdataIndex(u32 r);
    bool isStart(u32 r);
    bool apxAt(u32 r);
    u32 owner(u32 r);
    void buildFunction(u32 a);
    string importThunk(u32 t);
    bool leaves(Fn &f, const std::pair<int, u32> &c);
    u32 cleanup(const Blk &b, const Ins &x);
    void cutDeadCalls();
    void dropJunk();
    bool neverCompiled(const Ins &x);

    // names.cpp
    static bool featImport(const string &name);
    static bool asksWindows(const string &name);
    static bool namesCpu(const string &name);
    static bool startExport(const string &name);

    // tracking.cpp
    static int argIndex(int reg);
    bool otherModuleThunk(u32 t);
    u32 nodeOf(i64 a);
    bool readsPointers(const Ins &x);
    u32 liveArguments(Fn &f);
    int decided(Blk &b);
    const Ins *loadedBefore(const Blk &b, int compare);
    bool zeroSwitch(Blk &b);
    bool isCpuGlobal(i64 a);
    bool unsetWord(i64 a);
    void track(Fn &f, bool record);
    bool pure(Fn &f);
    u32 clobbered(Fn &f);
    bool inside(Fn &f, u32 t);
    void spill(std::unordered_map<i64, Val> &m, i64 a, Val v);
    void switches();
    void addCpuGlobal(i64 a);
    bool maybeFeatureTest(Blk &b);

    // levels.cpp
    void guards(Fn &f, vector<char> &test, int entry);
    void solve(Fn &f, vector<char> &test, int entry, vector<char> &out);
    void buildPending();
    void fillGaps();
    bool looksLikeCode(u32 at);
    bool overlapping();
    void noteRuntimePow();
    void findInitialisers();
    void collectGlobals();
    bool needsTracking(Fn &f);
    void trackAll();
    bool ownCpuCheck();
    i64 constantInCx(const Blk &b, size_t k);
    void raise(u32 t, int level, u32 from);
    void raiseTable(u32 d, int level, u32 from);
    void spreadOnce();
    void spread();
    void assignLevels();
    void findPlainPaths();
    void countFreeSteps();
    void rankUnreferenced();
    bool jumpsToNewer(Fn &f);
};
