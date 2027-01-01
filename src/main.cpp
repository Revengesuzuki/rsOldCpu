// rsOldCpu: does a Windows release still start on the oldest processor you promise?
#include "report.hpp"
#include "run.hpp"
#include <algorithm>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <tuple>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <io.h>
#endif
namespace fs = std::filesystem;

static const char usage[] =
    "rsoldcpu check FILE_OR_FOLDER... [options]\n"
    "rsoldcpu run [--cpu NAME] [--all] [--symbols PATH] PROGRAM [ITS ARGUMENTS]\n"
    "rsoldcpu cpus\n"
    "\n"
    "Lists code that needs a newer processor than the oldest one you support, and says whether a CPU check\n"
    "stands in front of it. Reads the files and never runs them. Looks into packages: .zip, .nupkg, .whl,\n"
    ".vsix, .jar, .msix, .tar.gz and more, and unpacks them in memory only.\n"
    "\n"
    "'run' is the exception: it starts PROGRAM as if the processor were the old one, and says where it gets "
    "to\n"
    "code that this one lacks. On 64-bit Windows, for 64-bit programs. It takes --cpu, --symbols and --all, "
    "which\n"
    "goes on after the first place.\n"
    "\n"
    "  --cpu NAME     oldest processor, see 'rsoldcpu cpus' (default: windows10)\n"
    "  --old PATH     previous release, a file, folder or package; only what it did not have counts as a "
    "problem\n"
    "  --all          also list functions behind a check and functions without a caller\n"
    "  --strict       files named after a processor or instruction set count as problems too\n"
    "  --symbols PATH folder with the .pdb files, when they are not next to the programs\n"
    "  --x86          also check 32-bit files; about 1 in 7 alarms there is wrong\n"
    "  --jobs N       files checked at the same time (default: 2)\n"
    "\n"
    "Exit code: 0 no problem found, 1 problem found, 2 wrong use, a damaged file or nothing that could be "
    "checked.\n"
    "'undecided' and 'not checked' are not a pass and do not change the exit code: read those lines.\n";

// A console of Windows shows UTF-8 as other letters unless it gets the text as UTF-16. Files and pipes get it
// as it is.
static void show(FILE *to, const string &text) {
#ifdef _WIN32
    const HANDLE console = (HANDLE)_get_osfhandle(_fileno(to));
    if (DWORD mode = 0; GetConsoleMode(console, &mode)) {
        fflush(to);
        std::wstring wide(text.size(), 0);
        wide.resize(
            MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), wide.data(), (int)wide.size()));
        for (size_t k = 0, n = 0; k < wide.size(); k += n) {
            n = std::min<size_t>(wide.size() - k, 8000); // older consoles take 64 KB at a time
            n -= n > 1 && wide[k + n - 1] >= 0xd800 && wide[k + n - 1] < 0xdc00;
            DWORD done = 0;
            WriteConsoleW(console, &wide[k], (DWORD)n, &done, nullptr);
        }
        return;
    }
#endif
    fwrite(text.data(), 1, text.size(), to);
}

#if defined __GNUC__ && !defined _WIN32
static void out(const char *format, ...) __attribute__((format(printf, 1, 2)));
#endif
static void out(const char *format, ...) {
    va_list values, again;
    va_start(values, format);
    va_copy(again, values);
    string text((size_t)std::max(0, vsnprintf(nullptr, 0, format, values)) + 1, 0);
    vsnprintf(text.data(), text.size(), format, again);
    va_end(again);
    va_end(values);
    text.pop_back();
    show(stdout, text);
}

#ifdef _WIN32
// Windows takes half a letter in a name, and the function of the library would end the program then
static string narrow(const std::wstring &w) {
    string s(3 * w.size(), 0);
    s.resize(
        WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr));
    return s;
}
#endif

static string utf8(const fs::path &p) {
#ifdef _WIN32
    return narrow(p.generic_wstring());
#else
    const auto s = p.generic_u8string();
    return string(s.begin(), s.end());
#endif
}

struct Input {
    Place place;
    string name;
    string fault; // of a package that cannot be opened
    string where() const { return utf8(place.path) + (place.package ? "/" + name : ""); }
};

// Windows does not tell App.dll from app.dll
static string folded(string s) {
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

// By the ending of its name, which may be in a package and in no known set of letters
static bool program(const string &name) {
    const size_t dot = name.rfind('.');
    if (dot == string::npos || dot == 0 || name[dot - 1] == '/')
        return false;
    const string e = folded(name.substr(dot));
    for (const char *k : {".exe", ".dll", ".pyd", ".node", ".ocx", ".cpl", ".scr", ".ax", ".drv", ".sys"})
        if (e == k)
            return true;
    return false;
}

// Extensions of Ruby are Windows programs that end in .so, those of OCaml end in .cmxs, and there are more.
// Such a file counts when it has the two signatures of a program.
static bool startsAsProgram(const Place &p) {
    const auto in = p.open();
    char dos[64]{}, sign[4]{};
    if (!in || !in->read(dos, sizeof dos) || dos[0] != 'M' || dos[1] != 'Z')
        return false;
    uint32_t at = 0;
    memcpy(&at, dos + 0x3c, 4);
    // in a package everything up to that place has to be unpacked
    return (!p.package || at < 1 << 20) && in->seekg(at) && in->read(sign, sizeof sign) &&
           !memcmp(sign, "PE\0\0", 4);
}

// Files in a folder. A link that leads nowhere counts, because that file cannot be read, and so does a link
// to a folder, which is not followed: both have to be in the report.
static bool wanted(const fs::directory_entry &d) {
    std::error_code e;
    if (d.symlink_status(e).type() != fs::file_type::directory && fs::is_directory(d.path(), e))
        return true; // on Windows a junction is one as well, and it is no symlink there
    if (program(utf8(d.path())))
        return d.is_regular_file(e) || (d.is_symlink(e) && !d.exists(e));
    return d.is_regular_file(e) && startsAsProgram(d.path());
}

static const char *const notRead = "a kind of package that is not read, unpack it first";

// The programs in a package, with NAME in front of theirs, and those in packages in it. FROM is where the
// package is.
static void unpack(Bytes bytes, const string &name, const Place &from, int depth, vector<Input> &out) {
    const auto package =
        std::make_shared<const Package>(std::move(bytes), from.package ? from.package->left : nullptr);
    if (!package->fault.empty()) {
        out.push_back({from, name, package->fault});
        return;
    }
    const string front = name.empty() ? "" : name + "/";
    for (size_t k = 0; k < package->files.size(); k++) {
        const Packed &f = package->files[k];
        Place p = from;
        p.package = package;
        p.file = k;
        const bool inner = Package::named(f.name);
        if (inner && !f.size) // it holds nothing, SciPy has one like that
            continue;
        if (inner && depth < 3) {
            Bytes all{string()};
            p.around += f.name + "/";
            if (string why; package->unpack(f, all, why))
                unpack(std::move(all), front + f.name, p, depth + 1, out);
            else
                out.push_back({std::move(p), front + f.name, why});
        } else if (inner || Package::closed(f.name))
            out.push_back({std::move(p), front + f.name, inner ? "too deep in other packages" : notRead});
        else if (program(f.name) || startsAsProgram(p))
            out.push_back({std::move(p), front + f.name, ""});
    }
}

// The folder that all of them are in, such as "app-1.2/", or nothing. The previous release has another one.
static string commonFolder(const vector<Input> &all) {
    string front = all.empty() ? "" : all[0].name.substr(0, all[0].name.find('/') + 1);
    for (auto &x : all)
        if (x.name.compare(0, front.size(), front))
            return "";
    return front;
}

static FileReport reportOf(const Input &in, IsaSet has, bool x86, const fs::path &symbols) {
    FileReport r;
    try {
        if (in.fault.empty())
            return checkFile(in.place, in.name, has, x86, symbols);
        r.why = in.fault;
        if (in.fault.rfind("damaged", 0))
            r.verdict = Verdict::NotChecked;
    } catch (const std::bad_alloc &) {
        r.why = "not enough memory, try --jobs 1";
    } catch (const std::exception &e) {
        r.why = string("failed: ") + e.what();
    }
    r.name = in.name;
    return r;
}

// The reports on one side of the comparison
struct Side {
    IsaSet has;
    unsigned jobs;
    bool x86;
    fs::path symbols;
    struct Checked {
        FileReport report;
        string where; // with all folders, for two files with the same name
        size_t file;  // a package can have two with the same name as well
    };
    vector<Checked> all;

    bool add(const string &arg);

  private:
    struct Wrapped {
        fs::path path;
        string name;     // goes in front of the names in it. When it is empty, what they share is left out.
        fs::path folder; // where NAME begins
    };
    static vector<Input> open(const Wrapped &w);
    void check(vector<Input> files, const vector<Wrapped> &packages);
};

vector<Input> Side::open(const Wrapped &w) {
    const string own = utf8(w.path.filename());
    Place place = w.name.empty() ? w.path : w.folder;
    place.around = w.name.empty() ? own : w.name;
    vector<Input> in;
    try {
        unpack(Bytes(w.path), w.name, place, 0, in);
    } catch (const std::bad_alloc &) {
        in = {{{}, w.name, "not enough memory to unpack it, try --jobs 1"}};
    }
    const string front = w.name.empty() ? commonFolder(in) : "";
    for (auto &x : in) {
        if (!x.place.package) // the package itself has a fault
            x.place = w.path;
        x.name = x.name.empty() ? own : x.name.substr(front.size());
    }
    return in;
}

// Each thread takes the next file, and opens the next package when there is none. So only a few packages are
// in memory, and each one goes with the last of its programs.
void Side::check(vector<Input> files, const vector<Wrapped> &packages) {
    std::mutex lock;
    std::condition_variable change;
    size_t next = 0;
    unsigned opening = 0;
    std::reverse(files.begin(), files.end()); // taken from the end
    auto work = [&] {
        for (std::unique_lock own(lock);;) {
            if (!files.empty()) {
                Input in = std::move(files.back());
                files.pop_back();
                own.unlock();
                Checked done{reportOf(in, has, x86, symbols), in.where(), in.place.file};
                in = {};
                own.lock();
                all.push_back(std::move(done));
            } else if (next < packages.size()) {
                const Wrapped &w = packages[next++];
                opening++;
                own.unlock();
                vector<Input> in = open(w);
                own.lock();
                files.insert(files.end(), std::make_move_iterator(in.rbegin()),
                             std::make_move_iterator(in.rend()));
                opening--;
                change.notify_all();
            } else if (opening)
                change.wait(own);
            else
                return;
        }
    };
    vector<std::thread> pool;
    for (unsigned k = 0; k < jobs; k++)
        pool.emplace_back(work);
    for (auto &t : pool)
        t.join();
}

// False when it cannot be read
bool Side::add(const string &arg) {
    std::error_code e;
    const fs::path p(std::u8string(arg.begin(), arg.end()));
    const size_t had = all.size();
    vector<Input> files;
    vector<Wrapped> packages;
    if (fs::is_regular_file(p, e)) {
        const string own = utf8(p.filename());
        if (Package::named(own))
            packages.push_back({p, "", {}});
        else
            files.push_back({p, own, Package::closed(own) ? notRead : ""});
    } else {
        if (!fs::is_directory(p, e))
            return false;
        fs::recursive_directory_iterator it(p, e), end;
        for (; !e && it != end; it.increment(e)) {
            const string name = utf8(it->path().lexically_relative(p));
            std::error_code no;
            if (Package::named(name) && it->is_regular_file(no))
                packages.push_back({it->path(), name, p});
            else if (Package::closed(name) && it->is_regular_file(no))
                files.push_back({it->path(), name, notRead});
            else if (wanted(*it))
                files.push_back({it->path(), name, ""});
        }
        if (e)
            return false;
    }
    check(std::move(files), packages);
    std::sort(all.begin() + (std::ptrdiff_t)had, all.end(), [](auto &x, auto &y) {
        return std::tie(x.report.name, x.where, x.file) < std::tie(y.report.name, y.where, y.file);
    });
    return true;
}

static void print(FileReport &r, const FileReport *old, bool all) {
    // GitHub takes a line that starts with "::" for a command
    const bool command = r.name.compare(std::min(r.name.find_first_not_of(' '), r.name.size()), 2, "::") == 0;
    out("%s%s\n", command ? "./" : "", printable(r.name).c_str());
    if (r.verdict == Verdict::NotChecked || r.verdict == Verdict::Broken) {
        out("  not checked: %s\n", r.why.c_str());
        return;
    }
    int hidden = 0, shown = 0;
    constexpr int limit = 20;
    auto isNew = [&](const Finding &d) {
        return old &&
               (d.isas & ~(d.result == Result::NoCheck ? old->noCheck : old->noCheck | old->undecided));
    };
    // what the previous release did not have comes first, or the limit could hide it
    std::stable_sort(r.findings.begin(), r.findings.end(), [&](auto &x, auto &y) {
        return x.result != y.result ? x.result < y.result : isNew(x) > isNew(y);
    });
    for (auto &d : r.findings) {
        bool quiet = d.result == Result::CheckFound || d.result == Result::NoCaller;
        if (!all && (quiet || shown >= limit)) {
            hidden += !quiet;
            continue;
        }
        shown++;
        out("  %-15s %s  function %x%s%s%s\n", resultName(d.result), isaNames(d.isas).c_str(), d.rva,
            d.name.empty() ? "" : " ", d.name.c_str(),
            old && !quiet ? (isNew(d) ? "  [new]" : "  [as before]") : "");
        if (!d.why.empty())
            out("      %s\n", d.why.c_str());
        if (d.at)
            out("      first at %x: %s\n", d.at, d.text.c_str());
        if (d.origin.known()) {
            const Origin &o = d.origin;
            string from = o.library.empty() ? o.object : o.library + "(" + o.object + ")";
            if (!o.source.empty())
                from += (from.empty() ? "" : ", ") + o.source + (o.line ? ":" + std::to_string(o.line) : "");
            out("      from %s\n", from.c_str());
        }
        if (d.path.size() > 1) {
            out("      path:");
            for (size_t k = 0; k < d.path.size(); k++)
                out("%s %s", k ? " ->" : "", d.path[k].c_str());
            out("\n");
        }
        for (auto &m : d.maybe)
            out("      %s branch at %x in %x%s%s\n",
                &m == &d.maybe[0] ? "possible check:" : "            or:", m.at, m.function,
                m.test.empty() ? "" : ", ", m.test.c_str());
        if (d.maybe.empty() && d.searched && d.result == Result::Undecided && !d.path.empty())
            out("      no branch on this path looks like a check\n");
        if (d.check)
            out("      check: branch at %x\n", d.check);
    }
    if (hidden)
        out("  ... and %d more, see --all\n", hidden);
    size_t behind = 0, unused = 0;
    for (auto &d : r.findings) {
        behind += d.result == Result::CheckFound;
        unused += d.result == Result::NoCaller;
    }
    if (r.findings.empty())
        puts(r.verdict == Verdict::Nothing ? "  nothing newer found" : "  undecided");
    else if (!all && (behind || unused))
        out("  %s behind a check, %zu without a caller\n", counted(behind, "function").c_str(), unused);
    if (!r.parts.empty()) {
        out("  comes from:\n");
        for (size_t k = 0; k < r.parts.size() && (all || k < 10); k++) {
            const Source &p = r.parts[k];
            out("      %-24s %s: ", p.name.c_str(), isaNames(p.isas).c_str());
            if (p.noCheck)
                out("%d without a check%s", p.noCheck, p.undecided ? ", " : "\n");
            if (p.undecided)
                out("%d undecided\n", p.undecided);
        }
        if (!all && r.parts.size() > 10)
            out("      ... and %d more, see --all\n", int(r.parts.size() - 10));
    }
    for (auto &m : r.remarks)
        out("  note: %s\n", m.c_str());
    if (r.named && (r.noCheck || r.undecided))
        out("  note: the name says which processor this file is for, so its loader has to check\n");
    if (r.listed)
        out("  decoded %.1f%% of the listed code, %s", r.decoded, counted(r.functions, "function").c_str());
    else {
        out("  %s", r.x86 ? "32-bit file, " : r.table ? "" : "no unwind table, ");
        if (r.decoded >= 0)
            out("decoded %.1f%% of the code sections, ", r.decoded);
        out("%s", counted(r.functions, "function").c_str());
        if (r.x86)
            out(", about 1 in 7 alarms in such files is wrong");
    }
    if (r.unresolved)
        out(", %zu with a jump table that could not be followed", r.unresolved);
    out("\n");
}

static int fail(const string &m) {
    show(stderr, "rsoldcpu: " + printable(m) + "\n");
    return 2;
}

// Everything behind the program belongs to it
static int runCommand(const vector<string> &args) {
    Run r;
    string cpu = "windows10", symbols;
    size_t k = 1;
    for (; k < args.size() && args[k].size() > 1 && args[k][0] == '-'; k++) {
        const string &a = args[k];
        if (a == "--help" || a == "-h") {
            fputs(usage, stdout);
            return 0;
        }
        if (a == "--all")
            r.all = true;
        else if (a != "--cpu" && a != "--symbols")
            return fail("unknown option '" + a + "' in front of the program");
        else if (++k >= args.size() || args[k].empty())
            return fail(a + " needs a value");
        else
            (a == "--cpu" ? cpu : symbols) = args[k];
    }
    r.cpu = findCpu(cpu);
    if (!r.cpu)
        return fail("unknown processor '" + cpu + "', see rsoldcpu cpus");
    if (k >= args.size())
        return fail("no program given");
    r.command.assign(args.begin() + (std::ptrdiff_t)k, args.end());
    r.symbols = fs::path(std::u8string(symbols.begin(), symbols.end()));
    if (std::error_code e; !symbols.empty() && !fs::is_directory(r.symbols, e))
        return fail("no folder '" + symbols + "'");
    return runAs(r, [](const string &s) { show(stdout, s), fflush(stdout); }, fail);
}

static int run(vector<string> args) {
    if (args.empty() || args[0] == "--help" || args[0] == "-h" || args[0] == "help") {
        fputs(usage, args.empty() ? stderr : stdout);
        return args.empty() ? 2 : 0;
    }
    if (args[0] == "--version") {
        puts("rsoldcpu " RSOLDCPU_VERSION "\nCopyright (C) 2026 Revengesuzuki\n"
             "https://github.com/Revengesuzuki/rsOldCpu\n"
             "Free software under the GNU GPL, version 3 or later, without any warranty. See LICENSE and "
             "NOTICE.\n"
             "Contains Zydis and Zycore, MIT License, see THIRD-PARTY.md.");
        return 0;
    }
    if (args[0] == "cpus") {
        for (auto &c : cpus())
            out("%-15s %s\n%-15s   %s\n", c.name, c.note, "",
                c.has ? isaNames(c.has).c_str() : "nothing newer");
        return 0;
    }
    if (args[0] == "run")
        return runCommand(args);
    if (args[0] != "check")
        return fail("unknown command '" + args[0] + "', see rsoldcpu --help");
    vector<string> paths;
    string cpu = "windows10", old, symbols;
    bool all = false, strict = false, x86 = false;
    unsigned jobs = 2;
    for (size_t k = 1; k < args.size(); k++) {
        const string &a = args[k];
        if (a == "--help" || a == "-h") {
            fputs(usage, stdout);
            return 0;
        }
        auto value = [&](string &out) {
            if (k + 1 >= args.size())
                return false;
            out = args[++k];
            return true;
        };
        string n;
        if (a == "--all")
            all = true;
        else if (a == "--strict")
            strict = true;
        else if (a == "--x86")
            x86 = true;
        else if (a == "--cpu" || a == "--old" || a == "--symbols") {
            string &to = a == "--cpu" ? cpu : a == "--old" ? old : symbols;
            // an unset variable in a script must not turn the comparison off
            if (!value(to) || (to.empty() && a != "--cpu"))
                return fail(a + " needs a value");
        } else if (a == "--jobs") {
            if (!value(n) || n.empty() || n.size() > 2 || n.find_first_not_of("0123456789") != string::npos ||
                (jobs = (unsigned)strtoul(n.c_str(), nullptr, 10)) == 0 || jobs > 64)
                return fail("--jobs needs a number from 1 to 64");
        } else if (a.size() > 1 && a[0] == '-')
            return fail("unknown option '" + a + "'");
        else
            paths.push_back(a);
    }
    const Cpu *c = findCpu(cpu);
    if (!c)
        return fail("unknown processor '" + cpu + "', see rsoldcpu cpus");
    if (paths.empty())
        return fail("no file or folder given");
    const fs::path folder(std::u8string(symbols.begin(), symbols.end()));
    if (std::error_code e; !symbols.empty() && !fs::is_directory(folder, e))
        return fail("no folder '" + symbols + "'");
    vector<string> given = paths;
    if (!old.empty())
        given.push_back(old);
    for (auto &p : given) // before the work begins
        if (std::error_code e; !fs::exists(fs::path(std::u8string(p.begin(), p.end())), e))
            return fail("cannot read '" + p + "'");
    Side now{c->has, jobs, x86, folder, {}}, then{c->has, jobs, x86, {}, {}};
    for (auto &p : paths)
        if (!now.add(p))
            return fail("cannot read '" + p + "'");
    if (now.all.empty())
        return fail("no Windows programs in there");
    if (!old.empty() && !then.add(old))
        return fail("cannot read '" + old + "'");

    // one file against one file may have been renamed
    const bool pair = now.all.size() == 1 && then.all.size() == 1;
    std::map<Verdict, int> count;
    int problems = 0, named = 0, same = 0, unread = 0;
    bool lost = false;
    std::map<string, int> times; // files from different folders can have the same name
    for (auto &x : now.all)
        times[x.report.name]++;
    std::map<string, const FileReport *> exact, similar; // the first file with that name
    for (auto &x : then.all) {
        exact.emplace(x.report.name, &x.report);
        similar.emplace(folded(x.report.name), &x.report);
    }
    for (auto &x : now.all) {
        FileReport &r = x.report;
        const FileReport *o = pair ? &then.all[0].report : nullptr;
        if (auto t = exact.find(r.name); !o && t != exact.end())
            o = t->second;
        if (auto t = similar.find(folded(r.name)); !o && t != similar.end())
            o = t->second;
        if (!old.empty() && !o && r.noCheck)
            r.remarks.push_back("the previous release has no file with this path");
        if (!old.empty() && o && (o->verdict == Verdict::NotChecked || o->verdict == Verdict::Broken)) {
            r.remarks.push_back("the previous file could not be checked: " + o->why);
            o = nullptr;
        }
        if (o && folded(o->name) != folded(r.name))
            r.remarks.push_back("compared with " + printable(o->name) +
                                ", the only file of the previous release");
        FileReport none;
        if (!old.empty() && !o)
            o = &none;
        if (times[r.name] > 1)
            r.name = x.where;
        print(r, o, all);
        count[r.verdict]++;
        lost |= r.verdict == Verdict::Broken;
        unread += r.verdict == Verdict::NotChecked || r.verdict == Verdict::Broken;
        if (r.verdict == Verdict::Alarm) {
            if (r.named && !strict)
                named++;
            else if (o && !(r.noCheck & ~o->noCheck))
                same++;
            else
                problems++;
        }
    }
    out("\nOldest processor: %s. %s: %d with code that has no check, %d undecided, %d with checks "
        "only, "
        "%d with nothing newer",
        c->name, counted(now.all.size(), "file").c_str(), problems, count[Verdict::Undecided],
        count[Verdict::Checked], count[Verdict::Nothing]);
    if (count[Verdict::NoCaller])
        out(", %d where nothing calls the newer code", count[Verdict::NoCaller]);
    if (named)
        out(", %d named after a processor and not counted (see --strict)", named);
    if (same)
        out(", %d as in the previous release", same);
    if (unread)
        out(", %d not checked", unread);
    out(".\n");
    if (problems)
        return 1;
    return lost || unread == (int)now.all.size() ? 2 : 0;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    vector<string> args;
    for (int k = 1; k < argc; k++) // paths get "/", and what belongs to another program stays as it is
        args.push_back(k > 1 && args[0] == "run" ? narrow(argv[k]) : utf8(argv[k]));
#else
int main(int argc, char **argv) {
    vector<string> args(argv + 1, argv + argc);
#endif
    try {
        const int code = run(args);
        // a report that did not get out, for example on a full disk, must not look like a pass
        return fflush(stdout) || ferror(stdout) ? fail("cannot write the report") : code;
    } catch (const std::exception &e) {
        return fail(e.what());
    }
}
