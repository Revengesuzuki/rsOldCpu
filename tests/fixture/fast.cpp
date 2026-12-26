// Compiled for AVX2. No subtraction: Visual C++ makes no AVX code of it in a 32-bit program.
#include "common.h"
LOOP(avx_direct, 1, +)
LOOP(avx_checked, 2, &)
LOOP(avx_table, 3, |)
LOOP(avx_pointer, 4, &)
LOOP(avx_late, 5, *)
LOOP(avx_switch, 6, ^)
LOOP(avx_bits, 7, >>)
LOOP(avx_unread, 8, ^)
LOOP(avx_option, 9, +)
LOOP(avx_mode, 11, |)
static float seed(float a) {
    mark = 0x5afe000a;
    return a * 1.5f + (float)one;
}
float start_value = seed(2.f); // runs before main
