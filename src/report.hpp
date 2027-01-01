// Turns the analysis of one file into results for people and for exit codes
#pragma once
#include "analysis.hpp"
#include "symbols.hpp"
#include <filesystem>

enum class Result { NoCheck, Undecided, CheckFound, NoCaller };

struct Possible {
    u32 at, function; // a branch and the function it is in
    string test;      // what it depends on
};

struct Finding {
    u32 rva = 0, at = 0; // function, first instruction of the lowest level
    string name, text;   // text: the instruction
    IsaSet isas = 0;     // sets behind this result
    Result result = Result::NoCaller;
    string why;
    vector<string> path; // from start-up, an export or a pointer table down to the function
    u32 check = 0;       // the branch that keeps it from running, or 0
    // undecided: branches on the path that may be the check, the nearest first, one for each function
    vector<Possible> maybe;
    bool searched = true; // for them; false when the file has too many
    Origin origin;        // where the instruction comes from
};

enum class Verdict { Nothing, Alarm, Undecided, Checked, NoCaller, NotChecked, Broken };

struct Source { // of a program: a library, or else an object file or a source file
    string name;
    IsaSet isas = 0;
    int noCheck = 0, undecided = 0; // functions
};

struct FileReport {
    string name;
    Verdict verdict = Verdict::Broken;
    string why;
    bool named = false; // the path says which CPU the file is for
    IsaSet noCheck = 0, undecided = 0, notes = 0;
    vector<Finding> findings;
    vector<string> remarks;
    vector<Source> parts; // that brought the code without a check or undecided, the worst first
    size_t functions = 0, unresolved = 0;
    bool x86 = false, table = false; // table: has an unwind table
    bool listed = false;             // DECODED is the share of the code in that table, else in the sections
    double decoded = -1;             // in percent, -1: unknown
};

const char *resultName(Result r);
string printable(string name);
// "1 file", "2 files"
string counted(size_t n, const char *what);
string disassemble(const Image &image, u32 rva);
// The part of a file that belongs to the program, and the SIZE of all of it
bool readFile(std::istream &in, vector<u8> &out, u64 &size);
// X86: also check 32-bit files, whose rules missed the accuracy target
// FOLDER: where else to look for .pdb files
FileReport checkFile(const Place &place, const string &name, IsaSet has, bool x86 = false,
                     const std::filesystem::path &folder = {});
FileReport checkFile(const std::filesystem::path &path, const string &name, IsaSet has, bool x86 = false,
                     const std::filesystem::path &folder = {});
bool namedAfterCpu(const string &path);
