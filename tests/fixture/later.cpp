// Compiled for AVX2 like fast.cpp, but nothing of it runs before main
#include "common.h"
LOOP(avx_direct, 1, +)
LOOP(avx_checked, 2, &)
