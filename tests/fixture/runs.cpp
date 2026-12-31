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
    return what == "fail" ? 3 : 0;
}
