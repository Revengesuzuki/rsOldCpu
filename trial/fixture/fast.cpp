#define G(n, op)                                                                                             \
    int n(const int *p, int c) {                                                                             \
        int s = 0;                                                                                           \
        for (int i = 0; i < c; i++)                                                                          \
            s += p[i] op i;                                                                                  \
        return s;                                                                                            \
    }
G(avx_direct, +)
G(avx_checked, -) G(avx_table, |) G(avx_disp, &) G(avx_late, *) G(avx_switch, ^)
    G(avx_bits, >>) extern volatile int k;
float seed(float a) { return a * 1.5f + k; }
float startv = seed(2.f);
