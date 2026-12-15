// Demo system. usage: work ROLE CPU PRIO ...
//   victim  CPU PRIO [MIB [READS]]   1 kHz steering loop, READS lookups in a map of MIB
//                               (defaults 64 and 1500)
//   blk     CPU PRIO [fill]     storage driver: copies each block and checksums it;
//                               with `fill` it only writes, which can bypass the cache
//   store   CPU PRIO            file service: forwards every request to blk
//   client  CPU PRIO NAME KIB PERIOD_US SEED    asks store to copy KIB each period
//   spin    CPU PRIO NAME BUSY_US PERIOD_US SEED  CPU-only work
//   ping    CPU PRIO NAME N     sends N small critical requests to store, prints latency
// Clients with the same SEED are busy at exactly the same moments.
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <vector>
#include "ut.hpp"
using namespace ut;
struct Req { uint16_t type, sub; uint32_t kib; };
static bool active(uint64_t t, unsigned seed) { if (!seed) return true; uint64_t x = (t / 10000000u + 1) * 0x9E3779B97F4A7C15ull ^ seed * 0xD1B54A32D192ED03ull; x ^= x >> 29; x *= 0xBF58476D1CE4E5B9ull; return x >> 63; }

static int victim(Shm* s, double mib, int reads) {
  origin_for(s, getpid(), "victim");
  struct alignas(64) L { uint32_t nx; float k; };
  const uint32_t N = std::max(16u, uint32_t(mib * 16384));
  L* a = static_cast<L*>(mmap(nullptr, N * sizeof(L), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
  if (a == MAP_FAILED) die("map");
  std::vector<uint32_t> p(N); std::iota(p.begin(), p.end(), 0); std::shuffle(p.begin(), p.end(), std::mt19937(42));
  for (uint32_t i = 0; i < N; i++) { a[p[i]].nx = p[(i + 1) % N]; a[p[i]].k = 1.0f; }
  if (mlockall(MCL_CURRENT) == -1) perror("mlockall");
  // Lateral error of a car in its lane; the new command is used only if the
  // job finished inside its deadline, otherwise the old one is kept.
  double y = 0.3, v = 0, u = 0; uint32_t k = 0; uint64_t next = now_ns(), n = 0;
  for (;;) {
    uint64_t t = now_ns(); float g = 0;
    for (int i = 0; i < reads; i++) { g += a[k].k; k = a[k].nx; }
    double cmd = -(6.0 * y + 3.5 * v) * (g / float(reads));
    float us = float(now_ns() - t) / 1000.0f;
    u = cmd; v += (u + 1.5 * std::sin(double(n++) * 0.004)) * 1e-3; y += v * 1e-3;
    publish(s, t, us, float(y));
    next += 1000000; if (next < now_ns()) next = now_ns() + 1000000;
    sleep_until(next);
  }
}
static int server(Shm* s, bool disk, bool fill = false) {
  Receiver r(s, disk ? "blk" : "store");
  int down = disk ? -1 : connect(s, "blk");
  const size_t N = 128u << 20; char *b = nullptr, *src = nullptr; size_t o = 0; volatile uint64_t sink = 0;
  if (disk) { b = static_cast<char*>(mmap(nullptr, 2 * N, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0)); if (b == MAP_FAILED) die("buffer"); memset(b, 1, 2 * N); src = b + N; }
  char buf[MSG_MAX]; _msg_info info;
  for (;;) {
    rcvid_t id = r.next(buf, sizeof buf, &info);
    if (id == -1) die("receive");
    if (id == 0) continue;
    Req q; memcpy(&q, buf, sizeof q); long st = EOK;
    if (disk) { size_t left = std::min<size_t>(size_t(q.kib) << 10, N); r.bill(left); while (left) { size_t c = std::min<size_t>(left, 65536); if (o + c > N) o = 0; if (fill) memset(b + o, int(o >> 16), c); else { memcpy(b + o, src + o, c); uint64_t h = 0, w; for (size_t i = 0; i < c; i += 8) { memcpy(&w, b + o + i, 8); h = (h ^ w) * 0x100000001B3ull; } sink = h; (void)sink; } o += c; left -= c; } }
    else st = MsgSend(down, &q, sizeof q, nullptr, 0);
    r.reply(id, st, nullptr, 0);
  }
}
int main(int c, char** v) {
  if (c < 4) { fprintf(stderr, "see the header of work.cpp for usage\n"); return 2; }
  Shm* s = attach(); std::string role = v[1]; pin(atoi(v[2])); prio(atoi(v[3]));
  if (role == "victim") return victim(s, c > 4 ? atof(v[4]) : 64, c > 5 ? std::max(1, atoi(v[5])) : 1500);
  if (role == "blk") return server(s, true, c > 4 && !strcmp(v[4], "fill"));
  if (role == "store") return server(s, false);
  if (role == "ping" && c >= 6) {
    origin_for(s, getpid(), v[4]); int co = connect(s, "store"), n = std::max(1, atoi(v[5])); std::vector<double> x; Req q{0x4242, 0, 4};
    for (int i = 0; i < n; i++) { uint64_t t = now_ns(); if (MsgSend(co, &q, sizeof q, nullptr, 0) == -1) die("send"); x.push_back(double(now_ns() - t) / 1000); usleep(7000 + i * 37 % 5000); }
    std::sort(x.begin(), x.end());
    printf("{\"cmd\":\"ping\",\"n\":%d,\"p50\":%.1f,\"p99\":%.1f,\"max\":%.1f}\n", n, x[n / 2], x[size_t(n * 99) / 100], x[n - 1]); return 0;
  }
  if (c < 8) { fprintf(stderr, "client and spin need NAME SIZE PERIOD_US SEED\n"); return 2; }
  int o = origin_for(s, getpid(), v[4]); uint32_t size = atoi(v[5]); uint64_t per = strtoull(v[6], nullptr, 10) * 1000; unsigned seed = atoi(v[7]);
  bool cpu = role == "spin"; if (cpu && o >= 0) s->origin[o].flags |= PROCESS;
  int co = cpu ? -1 : connect(s, "store"); uint64_t next = now_ns();
  for (;;) {
    uint64_t t = now_ns();
    if (active(t, seed)) {
      if (cpu) { volatile unsigned x = 1; while (now_ns() - t < uint64_t(size) * 1000) for (int i = 0; i < 100; i++) x = x * 33 + 1; }
      else { Req q{0x4242, 0, size}; if (MsgSend(co, &q, sizeof q, nullptr, 0) == -1) die("send"); }
    }
    next += per; if (next < now_ns()) next = now_ns(); sleep_until(next);
  }
}
