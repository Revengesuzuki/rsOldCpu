#include <cpuid.h>
#include <cstdio>
#include <immintrin.h>
#define NI __attribute__((noinline))
using F = int (*)(const int *, int);
int avx_direct(const int *, int);
int avx_checked(const int *, int);
int avx_table(const int *, int);
int avx_disp(const int *, int);
int avx_late(const int *, int);
int avx_switch(const int *, int);
int avx_bits(const int *, int);
NI int plain(const int *p, int n) {
    int s = 0;
    for (int i = 0; i < n; i++)
        s += p[i] ^ i;
    return s;
}
volatile int k = 0;
F tab[2] = {plain, avx_table}; // no check anywhere: should not be called safe
F disp = plain;
NI int late(const int *p, int n) {
    int r = avx_late(p, n);
    if (__builtin_cpu_supports("avx2"))
        r++;
    return r;
} // check comes too late
bool fast_on = false; // only ever set behind a check
NI unsigned level() { // own bit numbers, set one by one
    unsigned a, b, c, d, m = 0;
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d))
        return 0;
    if (b & (1u << 5)) {
        printf("avx2\n");
        m |= 1u << 9;
    }
    if (b & (1u << 3))
        m |= 1u << 2;
    return m;
}
unsigned caps;
int main(int c, char **) {
    int d[64];
    for (int i = 0; i < 64; i++)
        d[i] = i * c;
    __builtin_cpu_init();
    int r = 0;
    if (__builtin_cpu_supports("avx2")) {
        disp = avx_disp;
        r += avx_checked(d, 64);
        fast_on = true;
    }
    caps = level();
    if (c > 3)
        puts("more");
    if (fast_on)
        r += avx_switch(d, 64);
    if (caps & (1u << 9))
        r += avx_bits(d, 64);
    r += disp(d, 64);
    r += tab[k](d, 64);
    if (c > 1)
        r += avx_direct(d, 64);
    if (c > 2)
        r += late(d, 64);
    printf("%d\n", r);
}
