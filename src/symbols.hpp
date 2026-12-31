// Where a piece of code comes from: its name, the source line, the object file and the library. Read from the
// debug information that belongs to a program, a .pdb file or the symbols that MinGW leaves in the program.
#pragma once
#include "pe.hpp"
#include <filesystem>
#include <fstream>
#include <map>

struct Origin {
    string function; // its name
    string source;   // file name of the source
    u32 line = 0;
    string object;  // object file, as "pitch_avx.obj"
    string library; // the library it was in, or empty
    bool known() const { return !source.empty() || !object.empty() || !library.empty(); }
    // the part of the program to look at: the library, or else the object file or the source file
    const string &part() const { return !library.empty() ? library : !object.empty() ? object : source; }
};

class Symbols {
  public:
    // Looks for the debug information of IMAGE, which was read from PATH: the .pdb file that it names, in the
    // same folder and in FOLDER, or else the symbols in the file itself. Only the name of the .pdb file
    // counts, never the folder in front of it, because that can lead to another computer.
    void load(const Image &image, const std::filesystem::path &path, const std::filesystem::path &folder);
    Origin at(u32 rva) const;
    // the name of the function that begins at RVA, or nothing
    string name(u32 rva) const;
    bool found() const { return !starts.empty() || !pieces.empty(); }
    string wanted; // the .pdb file that the program names
    string fault;  // why it was not used, when it is there

  private:
    struct Start {
        u32 at, name; // NAME is a place in TEXT
        u32 file;     // MinGW: the source file, a place in TEXT, or 0
    };
    struct Piece { // of an object file
        u32 at, size, module;
    };
    struct Module {
        string object, library;
        u32 stream = 0xffff, symbols = 0, c11 = 0, c13 = 0;
    };
    struct Line {
        u32 at, end, line, file; // FILE is a place in the table of names
    };
    struct Read { // what has been read of one module
        vector<Start> functions;
        vector<Line> lines;
        string text;
    };
    bool go = false;      // built by Go
    vector<Start> starts; // sorted
    string text{"", 1};   // names, each with a zero behind it
    vector<Piece> pieces; // sorted
    vector<Module> modules;
    mutable std::map<u32, Read> details;
    mutable u64 spent = 0; // bytes of modules read so far

    // the .pdb file
    mutable std::ifstream in;
    u64 length = 0;
    u32 block = 0;
    vector<u32> sizes, first; // of the streams: bytes, and the place of the first block number in BLOCKS
    vector<u32> blocks;
    vector<u32> sections; // their addresses
    vector<u8> names;     // names of source files

    bool pdbOf(const Image &image, const std::filesystem::path &path, const std::filesystem::path &folder);
    bool coff(const Image &image, const std::filesystem::path &path);
    const char *pdb(const Image &image, const std::filesystem::path &path, const u8 *id, u32 age);
    bool stream(u32 number, u32 from, u32 bytes, vector<u8> &out) const;
    bool address(u32 section, u32 offset, u32 &rva) const;
    const Read &detail(u32 module) const;
    const Piece *piece(u32 rva) const;
};
