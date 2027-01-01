// Windows lets a program watch another one that it has started. The places where that one asks about the
// processor, and its instructions that the old processor lacks, get a breakpoint in memory before any of its
// code runs. Its files do not change.
#include "run.hpp"
#if defined _M_X64 || (defined _WIN32 && defined __x86_64__)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "pretend.hpp"
#include "report.hpp"
#include <windows.h>

#include <algorithm>
#include <intrin.h>
#include <set>
#include <utility>
namespace fs = std::filesystem;

namespace {
string narrow(const std::wstring &w) {
    string s((size_t)WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr),
             0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}

std::wstring wide(const string &s) {
    std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

// What XGETBV says. The function of Windows can leave out some of it, and that of Wine does.
u64 savedState() {
    int r[4];
    __cpuid(r, 1);
    if (!(r[2] >> 27 & 1))
        return 0;
#ifdef _MSC_VER
    return _xgetbv(0);
#else
    u32 a, d;
    __asm__("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
    return a | u64(d) << 32;
#endif
}

// One argument as programs take a command line apart
std::wstring quoted(const std::wstring &a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return a;
    std::wstring s = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'"')
            s.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        s += c;
    }
    return s.append(slashes, L'\\') + L'"';
}

struct Loaded {
    u64 base = 0;
    std::shared_ptr<const Module> module; // null for the files of Windows
    string name;
};

struct Break {
    u8 byte = 0; // what stood there
    bool on = true;
    const Module *module = nullptr; // null: a function of Windows that tells about the processor
    u32 rva = 0;
    Stop stop{};
    enum Tells : u8 { Feature, State, SomeState } tells = Feature; // what that function tells
    u64 back = 0;                                                  // a RET instruction near it
};

// CPUID also tells which processor of the computer it runs on, so this program has to ask where the watched
// thread runs
struct Where {
    GROUP_AFFINITY own{};
    bool moved = false;
    explicit Where(HANDLE thread) {
        GROUP_AFFINITY there{};
        moved = GetThreadGroupAffinity(thread, &there) &&
                SetThreadGroupAffinity(GetCurrentThread(), &there, &own);
    }
    ~Where() {
        if (moved)
            SetThreadGroupAffinity(GetCurrentThread(), &own, nullptr);
    }
};

struct Watched { // a process
    HANDLE handle = nullptr;
    std::map<DWORD, HANDLE> threads;
    std::map<u64, Loaded> loaded;
    std::map<u64, Break> breaks;
    bool old = false;     // a 32-bit one
    bool started = false; // Windows itself has stopped it once, before its code runs
};

class Watch {
  public:
    Watch(const Run &r, const std::function<void(const string &)> &t) : run(r), tell(t) {
        answers.has = r.cpu->has;
        int id[4];
        __cpuidex(id, 0, 0);
        answers.maker = (u32)id[1];
        wchar_t folder[MAX_PATH + 1]{};
        GetSystemWindowsDirectoryW(folder, MAX_PATH);
        windows = lower(folder);
        // these have the same places in every process until the next start of Windows
        for (const wchar_t *file : {L"kernelbase.dll", L"kernel32.dll", L"ntdll.dll"})
            if (const HMODULE m = GetModuleHandleW(file))
                for (const char *name : {"IsProcessorFeaturePresent", "RtlIsProcessorFeaturePresent",
                                         "GetEnabledXStateFeatures", "RtlGetEnabledExtendedFeatures"}) {
                    const u64 at = (u64)GetProcAddress(m, name);
                    if (at <= (u64)m || at - (u64)m >= 0x4000000 || owner(at) != m)
                        continue;
                    MEMORY_BASIC_INFORMATION code{};
                    VirtualQuery((void *)at, &code, sizeof code);
                    const u64 end = (u64)code.BaseAddress + code.RegionSize;
                    u64 back = at + 1; // the first byte gets the breakpoint
                    while (back < end && *(const u8 *)back != 0xc3)
                        back++;
                    if (back < end)
                        functions[file].push_back({u32(at - (u64)m), u32(back - (u64)m),
                                                   strstr(name, "Processor")  ? Break::Feature
                                                   : strstr(name, "Extended") ? Break::SomeState
                                                                              : Break::State});
                }
    }
    int loop(DWORD first);

  private:
    const Run &run;
    const std::function<void(const string &)> &tell;
    Answers answers;
    std::wstring windows;
    struct Function {
        u32 rva, back;
        Break::Tells tells;
    };
    std::map<std::wstring, vector<Function>> functions;
    std::map<DWORD, Watched> processes;
    std::map<std::pair<std::wstring, u64>, std::shared_ptr<const Module>> modules;
    std::set<std::pair<const Module *, u32>> seen; // functions that are in the report

    static std::wstring lower(std::wstring s) {
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), s.data(),
                      (int)s.size(), nullptr, nullptr, 0);
        return s;
    }
    static HMODULE owner(u64 at) {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (const wchar_t *)at, &m);
        return m;
    }
    static bool poke(HANDLE process, u64 at, u8 value) {
        DWORD old = 0;
        SIZE_T n = 0;
        const bool open = VirtualProtectEx(process, (void *)at, 1, PAGE_EXECUTE_READWRITE, &old);
        const bool good = WriteProcessMemory(process, (void *)at, &value, 1, &n) && n == 1;
        if (open)
            VirtualProtectEx(process, (void *)at, 1, old, &old);
        FlushInstructionCache(process, (void *)at, 1);
        return good;
    }
    void load(Watched &p, HANDLE file, u64 base);
    bool set(Watched &p, u64 at, Break b);
    bool hit(Watched &p, HANDLE thread, u64 at, bool &stop);
    void report(Watched &p, const Break &b, const CONTEXT &c);
};

bool Watch::set(Watched &p, u64 at, Break b) {
    SIZE_T n = 0;
    if (!ReadProcessMemory(p.handle, (void *)at, &b.byte, 1, &n) || n != 1 || !poke(p.handle, at, 0xcc))
        return false;
    p.breaks[at] = b;
    return true;
}

void Watch::load(Watched &p, HANDLE file, u64 base) {
    std::wstring path(32768, 0);
    path.resize(file ? GetFinalPathNameByHandleW(file, path.data(), (DWORD)path.size(), 0) : 0);
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0)
        path = L"\\" + path.substr(7);
    else if (path.rfind(L"\\\\?\\", 0) == 0)
        path = path.substr(4);
    if (p.old)
        return;
    const std::wstring key = lower(path), name = key.substr(key.find_last_of(L'\\') + 1);
    Loaded &l = p.loaded[base];
    l = {base, nullptr, narrow(path.substr(path.find_last_of(L'\\') + 1))};
    if (key.empty())
        return;
    // Wine has its own files for these three in another folder, and a program can have a copy of one, even of
    // another version. So the code has to be the same as in this program.
    size_t missed = 0;
    bool same = false;
    if (const auto f = functions.find(name); f != functions.end())
        for (auto &x : f->second) {
            const u64 at = base + x.rva, back = base + x.back;
            const u8 *mine = (const u8 *)GetModuleHandleW(name.c_str());
            u8 is[8]{}, ret = 0;
            SIZE_T n = 0;
            same = ReadProcessMemory(p.handle, (void *)at, is, sizeof is, &n) && n == sizeof is &&
                   !memcmp(is, mine + x.rva, sizeof is) &&
                   ReadProcessMemory(p.handle, (void *)back, &ret, 1, &n) && ret == 0xc3;
            missed += !same || !set(p, at, {0, true, nullptr, x.rva, {}, x.tells, back});
        }
    const bool own = key.rfind(windows + L"\\", 0) == 0;
    // a program that is being ended cannot be written to any more
    DWORD left = 0;
    const bool runs = !GetExitCodeProcess(p.handle, &left) || left == STILL_ACTIVE;
    if (missed && runs && (same || own))
        tell("note: " + printable(l.name) + " cannot be watched and gives the answers of this computer\n");
    if (same || own)
        return;
    missed = 0;
    // a program can put another file in the place of one that it has given back
    BY_HANDLE_FILE_INFORMATION info{};
    GetFileInformationByHandle(file, &info);
    const std::pair version(key + L"|" + std::to_wstring(info.nFileSizeLow),
                            u64(info.ftLastWriteTime.dwHighDateTime) << 32 |
                                info.ftLastWriteTime.dwLowDateTime);
    auto &m = modules[version];
    if (!m) {
        std::error_code e;
        if (const auto size = fs::file_size(path, e); !e && size > 20000000)
            tell("note: reading " + printable(l.name) + ", which can take a minute\n");
        m = std::make_shared<const Module>(Place(fs::path(path)), l.name, answers.has, run.symbols);
        if (!m->why.empty())
            tell("note: " + printable(l.name) + " was not read, " + m->why + "\n");
        if (m->unsure)
            tell("note: " + counted(m->unsure, "place") + " in " + printable(l.name) +
                 " can be read in two ways and cannot be watched\n");
        if (!m->unread.empty())
            tell("note: " + printable(l.name) + " may ask about the processor in " +
                 counted(m->unread.size(), "place") +
                 " that could not be read, and there it gets the answers of this computer\n");
    }
    l.module = m;
    // the same bytes as in the file, or else it is something else
    for (auto &[rva, stop] : m->stops) {
        if (stop.kind == Stop::Newer && seen.count({m.get(), m->owner(rva)}))
            continue;
        const u8 *want = m->image.at(rva, stop.length);
        u8 is[16]{};
        SIZE_T n = 0;
        if (!want || stop.length > 16 ||
            !ReadProcessMemory(p.handle, (void *)(base + rva), is, stop.length, &n) || memcmp(want, is, 2) ||
            !set(p, base + rva, {0, true, m.get(), rva, stop}))
            missed++;
    }
    if (missed && GetExitCodeProcess(p.handle, &left) && left == STILL_ACTIVE)
        tell("note: " + counted(missed, "place") + " in " + printable(l.name) + " cannot be watched\n");
}

void Watch::report(Watched &p, const Break &b, const CONTEXT &c) {
    const Module &m = *b.module;
    string s = string(b.stop.isa ? isaName(b.stop.isa) : "XSAVE") + "  function " + m.function(b.rva) +
               " in " + printable(m.name) + "\n";
    char at[20];
    snprintf(at, sizeof at, "%x", b.rva);
    s += string("    at ") + at + ": " + disassemble(m.image, b.rva) + "\n";
    const Origin o = m.symbols.at(b.rva);
    if (o.known()) {
        string from = o.library.empty() ? o.object : o.library + "(" + o.object + ")";
        if (!o.source.empty())
            from += (from.empty() ? "" : ", ") + o.source + (o.line ? ":" + std::to_string(o.line) : "");
        s += "    from " + printable(from) + "\n";
    }
    Registers r;
    memcpy(r.r, &c.Rax, sizeof r.r);
    r.ip = c.Rip;
    const Memory memory = [&](u64 from, u64 &value) {
        SIZE_T n = 0;
        return ReadProcessMemory(p.handle, (void *)from, &value, 8, &n) && n == 8;
    };
    for (int k = 0; k < 20; k++) {
        auto l = p.loaded.upper_bound(r.ip);
        if (l == p.loaded.begin() || !(--l)->second.module ||
            r.ip - l->first >= l->second.module->image.size ||
            !callerOf(l->second.module->image, l->first, r, memory))
            break;
        l = p.loaded.upper_bound(r.ip);
        if (l == p.loaded.begin() || !(--l)->second.module || r.ip - l->first >= l->second.module->image.size)
            break;
        s += "    called from " + l->second.module->function(u32(r.ip - 1 - l->first)) +
             (l->second.module.get() == b.module ? "" : " in " + printable(l->second.name)) + "\n";
    }
    tell(s);
}

// A breakpoint of this program? STOP is set when the old processor would end the program here.
bool Watch::hit(Watched &p, HANDLE thread, u64 at, bool &stop) {
    const auto it = p.breaks.find(at);
    if (it == p.breaks.end())
        return false;
    Break &b = it->second;
    CONTEXT c{};
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (!GetThreadContext(thread, &c))
        return false;
    c.Rip = at;
    if (!b.on) { // another thread came here at the same time
    } else if (!b.module) {
        if (b.tells == Break::Feature) {
            const int known = answers.feature((u32)c.Rcx);
            const bool real = IsProcessorFeaturePresent((u32)c.Rcx);
            c.Rax = real && known;
        } else
            c.Rax = answers.state(GetEnabledXStateFeatures()) & (b.tells == Break::State ? ~u64(0) : c.Rcx);
        // To its caller through a RET of its own. A shadow stack, which some processors keep, stays right.
        c.Rip = b.back;
    } else if (b.stop.kind == Stop::Cpuid) {
        const Where where(thread);
        u32 r[4];
        __cpuidex((int *)r, (int)c.Rax, (int)c.Rcx);
        answers.cpuid((u32)c.Rax, (u32)c.Rcx, r);
        c.Rax = r[0], c.Rbx = r[1], c.Rcx = r[2], c.Rdx = r[3];
        c.Rip += b.stop.length;
    } else if (b.stop.kind == Stop::State) {
        // CPUID has said that there is no XSAVE, and then XGETBV ends a program that does not ask first
        if (const std::pair place(b.module, b.module->owner(b.rva)); !answers.saves() && !seen.count(place)) {
            report(p, b, c);
            stop = !run.all;
            if (stop)
                return SetThreadContext(thread, &c), true;
            seen.insert(place);
        }
        const u64 v = answers.state(savedState());
        c.Rax = u32(v), c.Rdx = v >> 32;
        c.Rip += b.stop.length;
    } else {
        const Module *module = b.module;
        const u32 owner = module->owner(b.rva);
        // each function is listed once, and another process can have come to it before
        if (!seen.count({module, owner}))
            report(p, b, c);
        stop = !run.all;
        if (stop) // the place itself, until the process has ended
            return SetThreadContext(thread, &c), true;
        seen.insert({module, owner});
        for (auto &[place, other] : p.breaks)
            if (other.on && other.module == module && other.stop.kind == Stop::Newer &&
                module->owner(other.rva) == owner) {
                poke(p.handle, place, other.byte);
                other.on = false;
            }
    }
    return SetThreadContext(thread, &c);
}

int Watch::loop(DWORD first) {
    DWORD code = 0;
    bool stop = false;
    // after a stop until all processes have ended, or for 10 seconds
    for (DEBUG_EVENT e; WaitForDebugEvent(&e, stop ? 10000 : INFINITE);) {
        DWORD answer = DBG_CONTINUE;
        const bool over = stop;
        Watched &p = processes[e.dwProcessId];
        switch (e.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT:
            p.handle = e.u.CreateProcessInfo.hProcess;
            p.threads[e.dwThreadId] = e.u.CreateProcessInfo.hThread;
            if (BOOL old = FALSE; IsWow64Process(p.handle, &old) && old) {
                p.old = true;
                tell("note: the program has started a 32-bit one, which runs with the answers of this "
                     "computer\n");
            }
            if (!over)
                load(p, e.u.CreateProcessInfo.hFile, (u64)e.u.CreateProcessInfo.lpBaseOfImage);
            if (e.u.CreateProcessInfo.hFile)
                CloseHandle(e.u.CreateProcessInfo.hFile);
            break;
        case CREATE_THREAD_DEBUG_EVENT:
            p.threads[e.dwThreadId] = e.u.CreateThread.hThread;
            break;
        case EXIT_THREAD_DEBUG_EVENT:
            p.threads.erase(e.dwThreadId);
            break;
        case LOAD_DLL_DEBUG_EVENT:
            if (!over)
                load(p, e.u.LoadDll.hFile, (u64)e.u.LoadDll.lpBaseOfDll);
            if (e.u.LoadDll.hFile)
                CloseHandle(e.u.LoadDll.hFile);
            break;
        case UNLOAD_DLL_DEBUG_EVENT: {
            const u64 base = (u64)e.u.UnloadDll.lpBaseOfDll;
            const auto l = p.loaded.find(base);
            if (l != p.loaded.end()) {
                const auto next = std::next(l);
                p.breaks.erase(p.breaks.lower_bound(base),
                               next == p.loaded.end() ? p.breaks.end() : p.breaks.lower_bound(next->first));
                p.loaded.erase(l);
            }
            break;
        }
        case EXCEPTION_DEBUG_EVENT: {
            const auto &x = e.u.Exception.ExceptionRecord;
            answer = DBG_EXCEPTION_NOT_HANDLED;
            if (over && x.ExceptionCode == EXCEPTION_BREAKPOINT) {
                // another thread came to a breakpoint too, and waits there for the end
                CONTEXT c{};
                c.ContextFlags = CONTEXT_CONTROL;
                const HANDLE thread = p.threads[e.dwThreadId];
                if (GetThreadContext(thread, &c)) {
                    c.Rip = (u64)x.ExceptionAddress;
                    SetThreadContext(thread, &c);
                }
                answer = DBG_CONTINUE;
            } else if (x.ExceptionCode == EXCEPTION_BREAKPOINT &&
                       (hit(p, p.threads[e.dwThreadId], (u64)x.ExceptionAddress, stop) ||
                        !std::exchange(p.started, true)))
                answer = DBG_CONTINUE;
            break;
        }
        case EXIT_PROCESS_DEBUG_EVENT:
            if (e.dwProcessId == first)
                code = e.u.ExitProcess.dwExitCode;
            processes.erase(e.dwProcessId);
            if (e.dwProcessId == first && !stop && !processes.empty())
                tell("note: the program has ended. Still running, and waited for: " +
                     counted(processes.size(), "program") + " that it started\n");
            break;
        }
        if (stop)
            for (auto &q : processes)
                TerminateProcess(q.second.handle, 1);
        ContinueDebugEvent(e.dwProcessId, e.dwThreadId, answer);
        if (processes.empty())
            break;
    }
    const string cpu = run.cpu->name;
    if (!stop && !processes.empty()) {
        tell("\nWindows does not say any more what the program does, error " +
             std::to_string(GetLastError()) + "\n");
        return 2;
    }
    if (stop)
        tell("\nThe program would end here on " + cpu + ". It was stopped.\n");
    else if (!seen.empty())
        tell("\nReached code that " + cpu + " lacks in " + counted(seen.size(), "function") + ".\n");
    else if (code == 0xc000001d) // STATUS_ILLEGAL_INSTRUCTION
        tell("\nThe program ended with an illegal instruction, exit code c000001d, in code that is not "
             "watched "
             "or that this computer lacks as well.\n");
    else {
        char text[20];
        snprintf(text, sizeof text, code > 0xffff ? "%x" : "%u", (unsigned)code);
        tell("\nThe program ended with exit code " + string(text) + " and used nothing that " + cpu +
             " lacks. Only what this run reached was tried.\n");
    }
    return stop || !seen.empty() ? 1 : code ? 2 : 0;
}
} // namespace

int runAs(const Run &run, const std::function<void(const string &)> &tell,
          const std::function<int(const string &)> &wrong) {
    std::wstring line;
    for (auto &a : run.command)
        line += (line.empty() ? L"" : L" ") + quoted(wide(a));
    std::wstring program = fs::path(wide(run.command[0])).make_preferred().wstring();
    // Windows starts a program behind a long path only when it is written in this way
    std::error_code e;
    if (const std::wstring full = fs::absolute(program, e).lexically_normal().wstring();
        !e && full.size() >= MAX_PATH && full.rfind(L"\\\\?\\", 0))
        program = full.rfind(L"\\\\", 0) ? L"\\\\?\\" + full : L"\\\\?\\UNC" + full.substr(1);
    DWORD type = 0;
    if (!GetBinaryTypeW(program.c_str(), &type))
        return wrong("'" + run.command[0] + "' is no program that can be run");
    if (type != SCS_64BIT_BINARY)
        return wrong("only 64-bit programs can be run this way");
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION info{};
    // a debugger gives its programs a slower memory manager unless this is set
    SetEnvironmentVariableW(L"_NO_DEBUG_HEAP", L"1");
    Watch watch(run, tell);
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, DEBUG_PROCESS, nullptr, nullptr,
                        &start, &info))
        return wrong("Windows does not start '" + run.command[0] + "', error " +
                     std::to_string(GetLastError()));
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return watch.loop(info.dwProcessId);
}
#else
int runAs(const Run &, const std::function<void(const std::string &)> &,
          const std::function<int(const std::string &)> &wrong) {
    return wrong("'run' works on Windows only, with the 64-bit program");
}
#endif
