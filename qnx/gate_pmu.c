/* Gate 3: can an ordinary QNX 8.0 process read hardware counters?
 * STATUS: written from the QNX 8.0 ThreadCtl() documentation. Not yet compiled
 * with qcc or run on QNX. Run as root on a throwaway target: on AArch64, I/O
 * level 2 runs the thread at the kernel's exception level.
 * Build: qcc -Vgcc_ntox86_64   -O2 -Wall gate_pmu.c -o gate_pmu
 *        qcc -Vgcc_ntoaarch64le -O2 -Wall gate_pmu.c -o gate_pmu
 * PASS: counts over 256 MiB are far above counts over 16 KiB.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>

#if defined(__aarch64__)
#define RD(r) ({ uint64_t v_; __asm__ volatile("isb; mrs %0, " #r : "=r"(v_)); v_; })
#define WR(r, v) __asm__ volatile("msr " #r ", %0; isb" : : "r"((uint64_t)(v)))
static int pmu_open(void) {
    unsigned ver = (RD(id_aa64dfr0_el1) >> 8) & 0xf;
    unsigned n;
    if (ver == 0 || ver == 0xf) { puts("no architectural PMU exposed"); return -1; }
    n = (RD(pmcr_el0) >> 11) & 0x1f;
    printf("PMUv3 version field %u, %u event counters\n", ver, n);
    if (n == 0) return -1;
    WR(pmcntenclr_el0, 1);
    WR(pmevtyper0_el0, 0x17);            /* L2D_CACHE_REFILL */
    WR(pmevcntr0_el0, 0);
    WR(pmcntenset_el0, 1);
    WR(pmcr_el0, RD(pmcr_el0) | 1);
    return 0;
}
static uint64_t pmu_read(void) { return RD(pmevcntr0_el0) & 0xffffffffu; }
#elif defined(__x86_64__)
static uint64_t rdmsr(uint32_t m) { uint32_t a, d; __asm__ volatile("rdmsr" : "=a"(a), "=d"(d) : "c"(m)); return (uint64_t)d << 32 | a; }
static void wrmsr(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" : : "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
static int pmu_open(void) {
    uint32_t a = 0xa, b = 0, c = 0, d = 0;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    printf("Intel perfmon version %u, %u counters\n", a & 0xff, (a >> 8) & 0xff);
    if ((a & 0xff) < 2 || ((a >> 8) & 0xff) == 0) { puts("no usable PMU exposed (QEMU needs -cpu host,pmu=on and host support)"); return -1; }
    if (b & (1u << 4)) { puts("LLC-miss event not available"); return -1; }
    wrmsr(0x186, 0);                      /* stop counter 0 */
    wrmsr(0xc1, 0);
    wrmsr(0x186, 0x0043412e);             /* LLC misses, user+kernel, enabled */
    wrmsr(0x38f, rdmsr(0x38f) | 1);
    return 0;
}
static uint64_t pmu_read(void) { return rdmsr(0xc1); }
#else
#error unsupported architecture
#endif

static uint64_t walk(volatile uint8_t *p, size_t n, size_t touches) {
    uint64_t c0 = pmu_read(), x = 88172645463325252ull;
    for (size_t i = 0; i < touches; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; (void)p[x % n]; }
    return pmu_read() - c0;
}
int main(void) {
    const size_t big = 256u << 20, small = 16u << 10;
    uint8_t *p = malloc(big);
    uint64_t s, b;
    if (!p) { perror("malloc"); return 2; }
    memset(p, 1, big);
    if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)1) == -1) { perror("runmask"); return 2; }
    if (ThreadCtl(_NTO_TCTL_IO_LEVEL, (void *)(uintptr_t)_NTO_IO_LEVEL_2) == -1) {
        printf("FAIL: I/O level 2 refused: %s\n", strerror(errno)); return 1;
    }
    if (pmu_open() != 0) { puts("FAIL: PMU unavailable on this target"); return 1; }
    walk(p, small, 100000);
    s = walk(p, small, 1000000);
    b = walk(p, big, 1000000);
    printf("misses per 1M touches: 16 KiB=%llu  256 MiB=%llu\n", (unsigned long long)s, (unsigned long long)b);
    puts(b > 100000 && b > 10 * (s + 1) ? "PASS" : "FAIL: counter does not track cache misses");
    return !(b > 100000 && b > 10 * (s + 1));
}
