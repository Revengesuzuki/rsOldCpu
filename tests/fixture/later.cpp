// Compiled for AVX2 like fast.cpp, but nothing of it runs before main
#include "common.h"
#include <immintrin.h>
LOOP(avx_direct, 1, +)
LOOP(avx_checked, 2, &)

// Keeps values in 256-bit registers while the program asks about the processor
bool halves_survive() {
    __m256i v = _mm256_set1_epi32((int)one), w = _mm256_slli_epi32(v, 3);
    for (int k = 0; k < 100; k++) {
        unsigned r[4];
        cpuid(1, r);
        v = _mm256_add_epi32(v, w);
        w = _mm256_xor_si256(w, _mm256_set1_epi32((int)(r[0] & 0)));
    }
    return _mm256_movemask_epi8(_mm256_cmpeq_epi32(v, _mm256_set1_epi32(801))) == -1;
}
