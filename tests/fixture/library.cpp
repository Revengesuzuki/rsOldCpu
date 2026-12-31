// A library that runs.cpp loads and gives back while it runs
#include "common.h"
volatile unsigned mark;
volatile int one = 1;
#ifdef PLAIN
static NOINLINE int avx_direct(const int *p, int) {
    return p[0] * one;
}
#else
LOOP(avx_direct, 1, +)
#endif
extern "C" __declspec(dllexport) int checked(const int *, int) {
    unsigned r[4];
    cpuid(7, r);
    return r[1] >> 5 & 1;
}
extern "C" __declspec(dllexport) int direct(const int *d, int n) {
    return avx_direct(d, n);
}
