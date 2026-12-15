/* Gate 5: does a critical client pull a held server past the plug thread?
 * cpu1: server (prio 10) and a plug (prio 20) that occupies the core.
 * cpu0: client (prio 50) sends a message while the plug is spinning.
 * Expected: inheritance on  -> reply in microseconds.
 *           _NTO_CHF_FIXED_PRIORITY (control) -> reply waits for the plug.
 * STATUS: written from QNX 8.0 docs. Not yet compiled with qcc or run on QNX.
 * Build: qcc -Vgcc_ntox86_64 -O2 -Wall gate_inherit.c -o gate_inherit  (run as root)
 * SPDX-License-Identifier: MIT */
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>
#define PLUG_US 5000.0
#define N 500
static atomic_int plug_on, go = 1;
static double us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
static void pin(unsigned mask) { if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)mask) == -1) { perror("runmask"); exit(2); } }
static void *server(void *arg) {
    int chid = *(int *)arg, msg;
    pin(2);
    for (;;) {
        rcvid_t r = MsgReceive(chid, &msg, sizeof msg, NULL);
        if (r == -1) return NULL;
        if (r > 0) MsgReply(r, 0, &msg, sizeof msg);
    }
}
static void *plug(void *arg) {
    (void)arg; pin(2);
    while (go) { double t = us(); plug_on = 1; while (us() - t < PLUG_US) {} plug_on = 0; usleep(5000); }
    return NULL;
}
static pthread_t spawn(void *(*f)(void *), void *a, int prio) {
    pthread_attr_t at; struct sched_param sp; pthread_t t; int e;
    memset(&sp, 0, sizeof sp); sp.sched_priority = prio;
    pthread_attr_init(&at);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_FIFO);
    pthread_attr_setschedparam(&at, &sp);
    if ((e = pthread_create(&t, &at, f, a)) != 0) { printf("thread: %s\n", strerror(e)); exit(2); }
    return t;
}
static int cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double run(int coid, const char *name) {
    static double d[N]; int msg = 7;
    for (int i = 0; i < N; i++) {
        while (plug_on) {} while (!plug_on) {}     /* start of a plug burst */
        double t = us();
        if (MsgSend(coid, &msg, sizeof msg, &msg, sizeof msg) == -1) { perror("MsgSend"); exit(2); }
        d[i] = us() - t;
    }
    qsort(d, N, sizeof d[0], cmp);
    printf("%-22s median %8.1f us  p99 %8.1f us  max %8.1f us\n", name, d[N / 2], d[N * 99 / 100], d[N - 1]);
    return d[N / 2];
}
int main(void) {
    static int ch[2];
    struct sched_param sp; int co[2]; double a, b;
    if (sysconf(_SC_NPROCESSORS_ONLN) < 2) { puts("need 2 CPUs"); return 2; }
    ch[0] = ChannelCreate(0); ch[1] = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
    for (int i = 0; i < 2; i++) {
        if (ch[i] == -1 || (co[i] = ConnectAttach(0, 0, ch[i], _NTO_SIDE_CHANNEL, 0)) == -1) { perror("channel"); return 2; }
        spawn(server, &ch[i], 10);
    }
    usleep(50000);
    pin(1); memset(&sp, 0, sizeof sp); sp.sched_priority = 50;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp)) { puts("cannot raise priority"); return 2; }
    spawn(plug, NULL, 20);
    a = run(co[0], "inheritance on");
    b = run(co[1], "fixed priority");
    go = 0;
    puts(a < 500 && b > PLUG_US / 2 ? "PASS: critical request passes the plug" : "FAIL: see numbers");
    return !(a < 500 && b > PLUG_US / 2);
}
