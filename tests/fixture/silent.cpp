// A program that never asks about the CPU
#include "common.h"
#include <cstdio>
int avx_direct(const int *, int), avx_table(const int *, int), avx_unread(const int *, int),
    avx_option(const int *, int);
volatile unsigned mark;
volatile int one = 1;
static LOOP(plain, 100, ^) static LOOP(plain2, 101, +) Fn volatile table[2] = {plain, avx_table};

// A library with several versions of the same functions, linked without the part that picks one: only the
// plain table is ever read. The analysis does not see where that table ends.
struct Version {
    Fn first, second;
};
struct Versions {
    Version plain, fast;
} versions = {{plain, plain2}, {avx_unread, avx_unread}};
Version *volatile chosen = &versions.plain;

// A search routine with an option for its AVX2 table. The option exists, but nothing in the program sets it.
enum Option : unsigned { REVERSE = 1, WHOLE = 2, FAST = 4 };
unsigned options;
Version search_plain = {plain, plain2}, search_fast = {avx_option, avx_option};
static NOINLINE void set_options(int c) {
    options = c > 3 ? REVERSE | WHOLE : WHOLE;
}
static NOINLINE int search(const int *p, int n) {
    const Version *v = options & FAST ? &search_fast : &search_plain;
    return options & REVERSE ? v->second(p, n) : v->first(p, n);
}

int main(int c, char **) {
    int d[64];
    for (int i = 0; i < 64; i++)
        d[i] = i * c;
    int r = table[one](d, 64) + chosen->first(d, 64) + chosen->second(d, 64);
    set_options(c);
    r += search(d, 64);
    if (c > 1)
        r += avx_direct(d, 64);
    printf("%d\n", r);
}
