// A program for "rsoldcpu run". Its first argument says what it does.
#include "common.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
int avx_direct(const int *, int), avx_checked(const int *, int);
bool halves_survive();
volatile unsigned mark;
volatile int one = 1;

static NOINLINE unsigned long long savedState() {
#ifdef _MSC_VER
    return _xgetbv(0);
#else
    unsigned a, d;
    __asm__ volatile("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
    return a | (unsigned long long)d << 32;
#endif
}

static NOINLINE bool avx2() {
    unsigned r[4];
    cpuid(0, r);
    if (r[0] < 7)
        return false;
    cpuid(1, r);
    if (!(r[2] >> 27 & 1) || (savedState() & 6) != 6)
        return false;
    cpuid(7, r);
    return r[1] >> 5 & 1;
}

// Loads the library and gives it back, with its place in memory taken by something else now and then
static int library(const std::string &file) {
    using Add = int (*)(const int *, int);
    int d[64]{}, sum = 0;
    for (int k = 0; k < 20; k++) {
        const HMODULE m = LoadLibraryA(file.c_str());
        const Add checked = m ? (Add)(void *)GetProcAddress(m, "checked") : nullptr;
        if (!checked)
            return 7;
        sum += checked(d, 64);
        FreeLibrary(m);
        if (k % 3 == 1) { // this must not meet a breakpoint of the library
            const auto p =
                (unsigned char *)VirtualAlloc(m, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            for (int j = 0; p && j < 0x10000; j++)
                if (p[j])
                    return 6;
            if (k % 2 && p)
                VirtualFree(p, 0, MEM_RELEASE);
        }
    }
    printf("20 times, %d\n", sum);
    fflush(stdout);
    const HMODULE m = LoadLibraryA(file.c_str());
    return ((Add)(void *)GetProcAddress(m, "direct"))(d, 64);
}

// CPUID tells the number of the processor that it runs on
static int pinned() {
    DWORD_PTR own = 0, all = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &own, &all);
    std::vector<unsigned> ids;
    for (int k = 0; k < 64; k++)
        if (own >> k & 1) {
            SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR(1) << k);
            for (int j = 0; j < 20; j++) {
                unsigned r[4];
                cpuid(1, r);
                if (!j)
                    ids.push_back(r[1] >> 24);
                else if (ids.back() != r[1] >> 24)
                    return 5;
            }
        }
    for (size_t a = 0; a < ids.size(); a++)
        for (size_t b = 0; b < a; b++)
            if (ids[a] == ids[b])
                return 4;
    printf("%d processors\n", (int)ids.size());
    return 0;
}

static long __stdcall handled(EXCEPTION_POINTERS *e) {
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_BREAKPOINT && code != EXCEPTION_ACCESS_VIOLATION)
        return EXCEPTION_CONTINUE_SEARCH;
    printf("own %lx\n", code);
    fflush(stdout);
    if (code == EXCEPTION_BREAKPOINT)
        e->ContextRecord->Rip++;
    else
        ExitProcess(0);
    return EXCEPTION_CONTINUE_EXECUTION;
}

int main(int c, char **v) {
    const std::string what = c > 1 ? v[1] : "";
    int d[64];
    for (int k = 0; k < 64; k++)
        d[k] = k * c;
    if (what == "answers") {                                // all ways to ask have to agree
        const bool windows = IsProcessorFeaturePresent(40); // AVX2
        printf("avx2 %d %d, state %llx, sse2 %d\n", avx2(), windows, GetEnabledXStateFeatures() & 7,
               IsProcessorFeaturePresent(10) != 0);
        if (avx2())
            printf("%d\n", avx_checked(d, 64));
        return avx2() != windows || (GetEnabledXStateFeatures() & 4) != (savedState() & 4);
    }
    if (what == "avx")
        printf("%d\n", avx_direct(d, 64));
    if (what == "threads") { // all of them come to the same place
        std::vector<std::thread> all;
        for (int k = 0; k < 16; k++)
            all.emplace_back([&] {
                for (int j = 0; j < 100; j++)
                    if (avx_direct(d, 64) != avx_direct(d, 64))
                        ExitProcess(9);
            });
        for (auto &t : all)
            t.join();
        puts("done");
    }
    if (what == "child") { // another program does it
        STARTUPINFOA start{};
        start.cb = sizeof start;
        PROCESS_INFORMATION p{};
        std::string line = std::string("\"") + v[0] + "\" avx";
        if (!CreateProcessA(v[0], line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &p))
            return 8;
        WaitForSingleObject(p.hProcess, INFINITE);
        if (c > 2) // and then this one does
            printf("%d\n", avx_direct(d, 64));
    }
    if (what == "own") { // breakpoints and faults that the program takes care of
        AddVectoredExceptionHandler(1, handled);
        DebugBreak();
        *(volatile int *)nullptr = 1;
    }
    if (what == "arguments") {
        for (int k = 2; k < c; k++)
            printf("[%s]\n", v[k]);
    }
    if (what == "library")
        return library(v[2]);
    if (what == "swap") {
        for (int k = 2; k < 4; k++) {
            if (!CopyFileA(v[k], v[4], FALSE))
                return 6;
            const HMODULE m = LoadLibraryA(v[4]);
            using Add = int (*)(const int *, int);
            mark = m ? (unsigned)((Add)(void *)GetProcAddress(m, "direct"))(d, 64) : 0;
            FreeLibrary(m);
        }
    }
    if (what == "copy") { // a program can load Windows a second time, and changed
        const std::string file = std::string(v[2]) + "/kernelbase.dll";
        char windows[MAX_PATH]{};
        GetSystemDirectoryA(windows, MAX_PATH);
        CreateDirectoryA(v[2], nullptr);
        CopyFileA((std::string(windows) + "/kernelbase.dll").c_str(), file.c_str(), FALSE);
        const HMODULE m = LoadLibraryExA(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto ask =
            m ? (BOOL(WINAPI *)(DWORD))(void *)GetProcAddress(m, "IsProcessorFeaturePresent") : nullptr;
        printf("copy says %d\n", ask ? ask(40) : 0);
    }
    if (what == "pinned")
        return pinned();
    if (what == "halves") // of registers that a breakpoint must not touch
        return halves_survive() ? 0 : 5;
    if (what == "end") { // in the middle, while others ask
        for (int k = 0; k < 8; k++)
            std::thread([] {
                for (;;)
                    mark = avx2();
            }).detach();
        Sleep(200);
        if (c > 2)
            ExitProcess(7);
        TerminateProcess(GetCurrentProcess(), 7);
    }
    if (what == "xgetbv") // without a look at CPUID, which says that there is no such instruction
        printf("state %x\n", savedState() & 7);
    if (what == "illegal")
        RaiseException(0xc000001d, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    if (what == "wait") {
        puts("waiting");
        fflush(stdout);
        Sleep(60000);
    }
    if (what == "shadow") {
        DWORD policy = 0;
        using Get = BOOL(WINAPI *)(HANDLE, int, void *, SIZE_T);
        const auto get =
            (Get)(void *)GetProcAddress(GetModuleHandleA("kernel32"), "GetProcessMitigationPolicy");
        const BOOL known = get && get(GetCurrentProcess(), 15, &policy, sizeof policy);
        printf("shadow stack %d, policy %lx\n", known && (policy & 1), policy);
    }
    return what == "fail" ? 3 : 0;
}
