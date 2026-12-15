// undertow init | top [sec] | live [pairs] [epoch_ms] [seed] [MiB/s] NAME... | blame [pairs] [epoch_ms] [seed] NAME...
//          | bound [blocks] [block_ms] [seed] NAME=MiB/s...   (randomised on/off test)
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "undertow/blame.hpp"
#include "ut.hpp"
using namespace ut;
static Shm* S;
static std::vector<int> g_stopped;
static void release() { if (!S) return; for (auto& o : S->origin) { o.flags &= ~uint32_t(HOLD_TEST); if (o.pid > 0 && (o.flags & PROCESS)) kill(o.pid, SIGCONT); } S->bound_on = 0; Waker(S).wake(); }
static void on_signal(int) { release(); if (write(1, "\033[?25h\n", 7) < 0) {} _exit(130); }
static int find(const std::string& n) { for (int i = 0; i < MAX_ORIGIN; i++) if (S->origin[i].pid > 0 && n == S->origin[i].name) return i; fprintf(stderr, "no client named %s\n", n.c_str()); exit(2); }
static double pct(std::vector<float>& x, double q) { if (x.empty()) return NAN; std::sort(x.begin(), x.end()); return x[std::min(x.size() - 1, size_t(q * double(x.size())))]; }
// Average without the slowest 1%. A median is unstable when a client is busy half the time.
static double tmean(std::vector<float>& x) { if (x.empty()) return NAN; std::sort(x.begin(), x.end()); size_t n = std::max<size_t>(1, x.size() * 99 / 100); double s = 0; for (size_t i = 0; i < n; i++) s += double(x[i]); return s / double(n); }
static const double MIN_EFFECT = std::log(1.05);  // smaller effects are reported but not blamed
static std::vector<float> collect(uint64_t h0, uint64_t from) { std::vector<float> r; uint64_t h = S->head.load(std::memory_order_acquire); if (h - h0 > RING / 2) h0 = h - RING / 2; for (; h0 < h; h0++) { auto& s = S->ring[h0 % RING]; if (s.t_ns >= from) r.push_back(s.us); } return r; }

static int blame_cmd(int pairs, int ms, uint64_t seed, const std::vector<std::string>& names) {
  std::vector<int> o; for (auto& n : names) o.push_back(find(n));
  const int m = int(o.size()); Waker w(S); auto sched = undertow::make_schedule(m, pairs, seed);
  std::vector<double> y; std::vector<uint64_t> b0; for (int i : o) b0.push_back(S->origin[i].billed);
  uint64_t t0 = now_ns(), next = t0;
  for (auto mask : sched) {
    for (int j = 0; j < m; j++) { auto& a = S->origin[o[j]]; bool h = mask >> j & 1;
      if (a.flags & PROCESS) kill(a.pid, h ? SIGSTOP : SIGCONT);
      else if (h) a.flags |= HOLD_TEST; else a.flags &= ~uint32_t(HOLD_TEST); }
    w.wake(); uint64_t h0 = S->head, st = now_ns(); next += uint64_t(ms) * 1000000; sleep_until(next);
    auto x = collect(h0, st + uint64_t(ms) * 200000);  // first 20% is washout
    if (x.size() < 5) { release(); fprintf(stderr, "victim is not reporting\n"); return 1; }
    y.push_back(std::log(tmean(x)));
  }
  release(); double sec = double(now_ns() - t0) / 1e9; auto r = undertow::blame(sched, y, m, seed, 4000, 0.05, MIN_EFFECT);
  printf("{\"cmd\":\"blame\",\"pairs\":%d,\"epoch_ms\":%d,\"seed\":%llu,\"seconds\":%.1f,\"suspects\":[", pairs, ms, (unsigned long long)seed, sec);
  for (int j = 0; j < m; j++) printf("%s{\"name\":\"%s\",\"effect_pct\":%.3f,\"lo\":%.3f,\"hi\":%.3f,\"p\":%.5f,\"p_holm\":%.5f,\"guilty\":%s,\"mib_s\":%.1f}", j ? "," : "", names[j].c_str(), 100 * std::expm1(r[j].effect), 100 * std::expm1(r[j].lo), 100 * std::expm1(r[j].hi), r[j].p, r[j].p_holm, r[j].guilty ? "true" : "false", double(S->origin[o[j]].billed - b0[j]) / 1048576.0 / sec);
  puts("]}"); return 0;
}
static int bound_cmd(int blocks, int ms, uint64_t seed, const std::vector<std::pair<std::string, double>>& bud) {
  std::vector<int> o; for (auto& b : bud) { int i = find(b.first); o.push_back(i); int64_t q = int64_t(b.second * 1048576.0 / 1000.0); S->origin[i].budget = q; S->origin[i].balance = q; }
  Waker w(S); std::mt19937_64 g(seed); std::vector<double> davg, d99; std::vector<float> all[2]; double mib[2] = {0, 0}, secs[2] = {0, 0};
  for (int b = 0; b < blocks; b++) { int first = g() & 1; double avg[2], p99[2];
    for (int k = 0; k < 2; k++) { int on = k ^ first; for (int i : o) S->origin[i].balance = S->origin[i].budget.load(); S->bound_on = on; w.wake();
      uint64_t b0 = 0, b1 = 0, h0 = S->head, st = now_ns(), end = st + uint64_t(ms) * 1000000, t = st; for (int i : o) b0 += S->origin[i].billed;
      while (t < end) { t += 1000000; sleep_until(t); bool need = false;
        for (int i : o) { auto& a = S->origin[i]; int64_t q = a.budget, old = a.balance.fetch_add(q); if (old <= 0 && old + q > 0) need = true; if (old + q > q) a.balance = q; }
        if (on && need) w.wake(); }
      auto x = collect(h0, st + uint64_t(ms) * 100000); for (int i : o) b1 += S->origin[i].billed;
      mib[on] += double(b1 - b0) / 1048576.0; secs[on] += double(ms) / 1e3; all[on].insert(all[on].end(), x.begin(), x.end()); avg[on] = tmean(x); p99[on] = pct(x, .99); }
    davg.push_back(std::log(avg[0] / avg[1])); d99.push_back(std::log(p99[0] / p99[1])); }
  release();
  auto ci = [&](std::vector<double>& d, double* out) { double s = 0; for (double x : d) s += x; out[0] = s / double(d.size()); std::vector<double> bs; for (int r = 0; r < 2000; r++) { double q = 0; for (size_t i = 0; i < d.size(); i++) q += d[g() % d.size()]; bs.push_back(q / double(d.size())); } std::sort(bs.begin(), bs.end()); out[1] = bs[49]; out[2] = bs[1949]; };
  double a[3], c[3]; ci(davg, a); ci(d99, c);
  printf("{\"cmd\":\"bound\",\"blocks\":%d,\"block_ms\":%d,\"seed\":%llu", blocks, ms, (unsigned long long)seed);
  for (int on = 0; on < 2; on++) { auto& x = all[on]; std::sort(x.begin(), x.end()); printf(",\"%s\":{\"n\":%zu,\"mean\":%.2f,\"p50\":%.2f,\"p99\":%.2f,\"p999\":%.2f,\"max\":%.2f,\"mib_s\":%.1f}", on ? "on" : "off", x.size(), tmean(x), pct(x, .5), pct(x, .99), pct(x, .999), x.empty() ? 0.0 : double(x.back()), mib[on] / secs[on]); }
  printf(",\"slowdown_removed_mean_pct\":[%.3f,%.3f,%.3f],\"slowdown_removed_p99_pct\":[%.3f,%.3f,%.3f]}\n", 100 * std::expm1(a[0]), 100 * std::expm1(a[1]), 100 * std::expm1(a[2]), 100 * std::expm1(c[0]), 100 * std::expm1(c[1]), 100 * std::expm1(c[2]));
  return 0;
}
#include "live.hpp"
int main(int c, char** v) {
  std::string cmd = c > 1 ? v[1] : "";
  if (cmd == "init") { shm_unlink("/undertow"); attach(true); puts("ready"); return 0; }
  if (cmd != "top" && cmd != "blame" && cmd != "bound" && cmd != "hold" && cmd != "live") { fprintf(stderr, "usage: undertow init | top [s] | live PAIRS EPOCH_MS SEED MiB/s NAME... | hold NAME S | blame PAIRS EPOCH_MS SEED NAME... | bound BLOCKS BLOCK_MS SEED NAME=MiB/s...\n"); return 2; }
  S = attach(); signal(SIGINT, on_signal); signal(SIGTERM, on_signal);
  if (cmd == "top") { int n = c > 2 ? atoi(v[2]) : 1; uint64_t b[MAX_ORIGIN]; for (int i = 0; i < MAX_ORIGIN; i++) b[i] = S->origin[i].billed; uint64_t h = S->head; sleep(n); auto x = collect(h, 0);
    printf("victim n=%zu p50=%.1f p99=%.1f us\n%-12s %8s %10s %10s %8s\n", x.size(), pct(x, .5), pct(x, .99), "client", "pid", "MiB/s", "requests", "parked");
    for (int i = 0; i < MAX_ORIGIN; i++)
      if (S->origin[i].pid > 0) printf("%-12s %8d %10.1f %10llu %8llu\n", S->origin[i].name, int(S->origin[i].pid), double(S->origin[i].billed - b[i]) / 1048576.0 / n, (unsigned long long)S->origin[i].requests, (unsigned long long)S->origin[i].parked);
    return 0; }
  if (cmd == "hold") { if (c < 4) { fprintf(stderr, "hold NAME SECONDS\n"); return 2; } S->origin[find(v[2])].flags |= HOLD_TEST; sleep(atoi(v[3])); release(); return 0; }
  if (c < 6) { fprintf(stderr, "not enough arguments\n"); return 2; }
  prio(60); int n = atoi(v[2]), ms = atoi(v[3]); uint64_t seed = strtoull(v[4], nullptr, 10); if (n < 2 || ms < 10) { fprintf(stderr, "need at least 2 pairs and 10 ms\n"); return 2; }
  if (cmd == "live") { double q = atof(v[5]); if (c < 7 || q <= 0) { fprintf(stderr, "live PAIRS EPOCH_MS SEED MiB/s NAME...\n"); return 2; } return live::run(n, ms, seed, q, std::vector<std::string>(v + 6, v + c)); }
  if (cmd == "blame") return blame_cmd(n, ms, seed, std::vector<std::string>(v + 5, v + c));
  std::vector<std::pair<std::string, double>> b; for (int i = 5; i < c; i++) { std::string a = v[i]; auto e = a.find('='); double q = e == std::string::npos ? 0 : atof(a.c_str() + e + 1); if (q <= 0) { fprintf(stderr, "bad budget: %s\n", v[i]); return 2; } b.push_back({a.substr(0, e), q}); }
  return bound_cmd(n, ms, seed, b);
}
