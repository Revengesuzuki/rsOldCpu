// map a PE image and call one double(double,double) function in it; run under qemu -cpu to see if it traps
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <signal.h>
#include <string>
#include <sys/mman.h>
#include <ucontext.h>
#include <vector>
static uint64_t B;
static void h(int s, siginfo_t *, void *c) {
    auto r = ((ucontext_t *)c)->uc_mcontext.gregs[REG_RIP];
    printf("signal %d (%s) at rva 0x%llx\n", s, strsignal(s), (unsigned long long)(r - B));
    fflush(stdout);
    _exit(1);
}
int main(int c, char **v) {
    std::ifstream in(v[1], std::ios::binary);
    std::vector<char> f(std::istreambuf_iterator<char>(in), {});
    auto g = [&](size_t o, auto t) {
        memcpy(&t, &f[o], sizeof t);
        return t;
    };
    uint32_t pe = g(0x3c, 0u);
    int ns = g(pe + 6, (uint16_t)0), os = g(pe + 20, (uint16_t)0);
    B = g(pe + 48, (uint64_t)0);
    uint32_t sz = g(pe + 80, 0u);
    if (mmap((void *)B, sz, 7, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0) !=
        (void *)B) {
        perror("map");
        return 2;
    }
    for (int i = 0; i < ns; i++) {
        size_t o = pe + 24 + os + 40 * i;
        uint32_t vs = g(o + 8, 0u), va = g(o + 12, 0u), rs = g(o + 16, 0u), ro = g(o + 20, 0u);
        memcpy((char *)B + va, &f[ro], std::min(rs, vs));
    }
    struct sigaction a{};
    a.sa_sigaction = h;
    a.sa_flags = SA_SIGINFO;
    sigaction(SIGILL, &a, 0);
    sigaction(SIGSEGV, &a, 0);
    auto n = [&](const char *s) {
        double d;
        if (!strncmp(s, "0x", 2)) {
            uint64_t u = strtoull(s, 0, 16);
            memcpy(&d, &u, 8);
        } else
            d = atof(s);
        return d;
    };
    auto p = (double(__attribute__((ms_abi)) *)(double, double))(B + strtoull(v[2], 0, 16));
    volatile double x = n(v[3]), y = n(v[4]);
    printf("%s %s: ", v[3], v[4]);
    fflush(stdout);
    printf("ok %g\n", p(x, y));
}
