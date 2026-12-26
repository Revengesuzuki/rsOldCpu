// Shared by the test programs. Every function carries a marker constant, so the test finds it in any binary,
// whatever the compiler did to its name.
#pragma once
#ifdef _MSC_VER
#include <intrin.h>
#define NOINLINE __declspec(noinline)
#else
#include <cpuid.h>
#define NOINLINE __attribute__((noinline))
#endif
extern volatile unsigned mark;
extern volatile int one;
using Fn = int (*)(const int *, int);

#define LOOP(name, id, op)                                                                                   \
    NOINLINE int name(const int *p, int n) {                                                                 \
        mark = 0x5afe0000u + id;                                                                             \
        int s = 0;                                                                                           \
        for (int i = 0; i < n; i++)                                                                          \
            s += p[i] op i;                                                                                  \
        return s;                                                                                            \
    }

inline void cpuid(unsigned leaf, unsigned (&r)[4]) {
#ifdef _MSC_VER
    __cpuidex((int *)r, (int)leaf, 0);
#else
    __cpuid_count(leaf, 0, r[0], r[1], r[2], r[3]);
#endif
}
