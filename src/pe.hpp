// A PE file as it lies on disk, read by relative virtual address
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using u8 = uint8_t;
using i8 = int8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i16 = int16_t;
using i64 = int64_t;
using std::string;
using std::vector;

struct Section {
    string name;
    u32 va, vsz, raw, rsz;
    bool x, w;
};

struct Image {
    vector<u8> f;
    vector<Section> s;
    u32 ep = 0, size = 0;
    u64 base = 0;
    u32 dir[16][2]{};
    u32 symbolTable = 0, symbols = 0; // place in the file and number of the symbols that MinGW writes
    enum class Kind { Broken, NotPe, X64, X86, Arm64, Arm64Ec, Other } kind = Kind::Broken;
    u32 step = 8;                // size of a pointer
    const char *fault = nullptr; // what is wrong with a broken file
    bool ordered = true;         // no section begins before the end of the one in front of it

    // Reads the headers. False unless the file is an x64 or x86 program or library.
    bool load(vector<u8> bytes);
    // HEAD is the beginning of a file with all its headers. How much of the file belongs to the program? What
    // follows, such as the data of an installer, can be larger than the memory.
    static u64 contentEnd(const vector<u8> &head);
    const Section *sec(u32 rva) const;
    bool exec(u32 rva) const;
    // Inside of the table of exports. The address of an export there leads to a name such as "ntdll.memcpy",
    // because the function is in that library. Some files have the table in their code section.
    bool exportTable(u32 rva) const { return rva >= dir[0][0] && rva - dir[0][0] < dir[0][1]; }
    // N bytes of file content at RVA, or null
    const u8 *at(u32 rva, u32 n) const;
    string str(u32 rva) const;
    // .NET files: only intermediate code, or also code compiled ahead that the runtime checks before use
    bool managed() const { return dir[14][0] && flags & 1; }
    bool readyToRun() const { return dir[14][0] && native; }
    // Packed, as by UPX or Petite: the program unpacks itself when it starts
    bool packed() const;
    // Many sections show the same bytes of the file, so there is far more to read than the file has
    bool repeated() const;
    // The other half of a program whose debug information was split off: no code in it
    bool debugOnly() const;
    // For a file that load() took: is something missing in it that a working one has? The fault, or null
    const char *hole() const;
    template <class T> bool rd(u32 rva, T &o) const {
        const u8 *p = at(rva, sizeof(T));
        if (!p)
            return false;
        memcpy(&o, p, sizeof(T));
        return true;
    }

    // a pointer of the size this program uses
    bool pointer(u32 rva, u64 &o) const {
        u32 low = 0;
        if (step == 8)
            return rd(rva, o);
        return rd(rva, low) && (o = low, true);
    }

  private:
    u32 flags = 0, native = 0; // from the .NET header
    mutable size_t last = 0;   // the section found last, usually the next one too
};
