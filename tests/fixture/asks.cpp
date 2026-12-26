// A program that asks about the CPU: some uses are checked, some are not
#include "common.h"
#include <cstdio>
int avx_direct(const int *, int), avx_checked(const int *, int), avx_table(const int *, int),
    avx_pointer(const int *, int), avx_late(const int *, int), avx_switch(const int *, int),
    avx_bits(const int *, int), avx_mode(const int *, int);
volatile unsigned mark;
volatile int one = 1;
static LOOP(plain, 100, ^)

    static NOINLINE bool has_avx2() {
    unsigned r[4];
    cpuid(0, r);
    if (r[0] < 7)
        return false;
    cpuid(7, r);
    return r[1] >> 5 & 1;
}
static NOINLINE unsigned level() { // own bit numbers, set one by one
    unsigned r[4], m = 0;
    cpuid(7, r);
    if (r[1] & 1u << 5) {
        printf("avx2\n");
        m |= 1u << 9;
    }
    if (r[1] & 1u << 3)
        m |= 1u << 2;
    return m;
}
Fn volatile table[2] = {plain, avx_table}; // no check anywhere
Fn pointer = plain;                        // changed behind a check
bool fast_on = false;                      // only ever set behind a check
unsigned caps;
static NOINLINE int late(const int *p, int n) { // the check comes too late
    int r = avx_late(p, n);
    return has_avx2() ? r + 1 : r;
}
// No CPU check, but it looks like one. The result is undecided and has to name this branch.
static NOINLINE int by_mode(const int *p, int n, int mode) {
    mark = 0x5afe0000u + 20;
    return mode & 8 ? avx_mode(p, n) + 1 : 0;
}
// Not inside main: code behind a counted loop in the same function comes out as undecided, see PLAN.md
static NOINLINE void fill(int *d, int c) {
    for (int i = 0; i < 64; i++)
        d[i] = i * c;
}
// Not main itself: the Microsoft runtime has branches in front of main, so only calls from here on count as free
static NOINLINE int work(int c) {
    int d[64];
    mark = 0x5afe0000u + 21;
    fill(d, c);
    int r = 0;
    if (has_avx2()) {
        pointer = avx_pointer;
        r += avx_checked(d, 64);
        fast_on = true;
    }
    caps = level();
    if (c > 3)
        puts("more");
    if (fast_on)
        r += avx_switch(d, 64);
    if (caps & 1u << 9)
        r += avx_bits(d, 64);
    r += pointer(d, 64);
    r += table[one](d, 64);
    if (c > 1)
        r += avx_direct(d, 64);
    if (c > 2)
        r += late(d, 64);
    r += by_mode(d, 64, c);
    return r;
}
int main(int c, char **) {
    printf("%d\n", work(c));
}
