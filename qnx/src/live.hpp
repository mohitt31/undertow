// undertow live: watch, blame and bound on one screen, from live measurements.
// Included by undertow.cpp. Draws plain ANSI, so it works over ssh.
// SPDX-License-Identifier: MIT
#pragma once
#include <sys/utsname.h>

namespace live {
constexpr int COLS = 92, ROWS = 11, COL_MS = 500, FRAME_MS = 200;
enum Phase { WATCH, BLAME, BOUND, FREE };  // FREE: limit switched off again, for comparison
static const char* const COLOUR[] = {"\033[38;5;110m", "\033[38;5;179m", "\033[38;5;114m", "\033[38;5;110m"};
#define DIM "\033[38;5;245m"
#define BOLD "\033[1m"
#define RED "\033[1;38;5;203m"
#define GREEN "\033[1;38;5;114m"
#define OFF "\033[0m"
#define EOL "\033[K\n"

struct Column { double mean; Phase phase; };
struct View {
  std::vector<int> o; std::vector<std::string> name;
  std::vector<double> so_far;               // running difference, shown while blaming
  std::vector<undertow::Verdict> verdict;   // empty until the test has finished
  std::vector<std::vector<uint64_t>> billed; std::vector<uint64_t> stamp;
  std::vector<Column> col; uint64_t h, col_end; double sum = 0; int n = 0;
  double total[4] = {0, 0, 0, 0}; uint64_t count[4] = {0, 0, 0, 0};
  double top = 0, budget = 0; Phase phase = WATCH; int step = 0, steps = 1; utsname un;

  // Fold new samples into half-second columns.
  void take() {
    uint64_t end = S->head.load(std::memory_order_acquire); if (end - h > uint64_t(RING / 2)) h = end - RING / 2;
    for (; h < end; h++) { const Sample& s = S->ring[h % RING];
      if (s.t_ns >= col_end) { if (n) col.push_back({sum / n, phase}); sum = 0; n = 0; while (s.t_ns >= col_end) col_end += uint64_t(COL_MS) * 1000000; }
      sum += double(s.us); n++; total[phase] += double(s.us); count[phase]++; }
  }
  void cut() { take(); if (n) col.push_back({sum / n, phase}); sum = 0; n = 0; col_end = now_ns() + uint64_t(COL_MS) * 1000000; }
  double mean(Phase p) const { return count[p] ? total[p] / double(count[p]) : NAN; }
  double rate(size_t j) const { size_t k = stamp.size(); if (k < 2) return 0; size_t a = k > 10 ? k - 11 : 0; return double(billed[k - 1][j] - billed[a][j]) / 1048576.0 / (double(stamp[k - 1] - stamp[a]) / 1e9); }

  void draw() {
    take(); std::vector<uint64_t> b; for (int i : o) b.push_back(S->origin[i].billed); billed.push_back(b); stamp.push_back(now_ns());
    size_t from = col.size() > size_t(COLS) ? col.size() - size_t(COLS) : 0;
    double want = 0; for (auto& c : col) want = std::max(want, c.mean); want = std::ceil(want * 1.1 / 20) * 20; if (want > top) top = want; if (top < 20) top = 20;
    static const char* const P[] = {"1 WATCH", "2 BLAME", "3 BOUND", "3 BOUND"};
    printf("\033[H" BOLD " UNDERTOW" OFF DIM "   live on %s %s %s" OFF EOL EOL " ", un.sysname, un.release, un.machine);
    for (int i = 0; i < 3; i++) printf("%s %s " OFF "  ", i == std::min(int(phase), 2) ? "\033[1;38;5;234;48;5;179m" : DIM, P[i]);
    if (phase == WATCH) printf("The critical task has a CPU to itself. Who is slowing it down?");
    if (phase == BLAME) printf("Holding each client at random: test %d of %d", step, steps);
    if (phase >= BOUND) printf(budget > 0 ? "Limit of %.0f MiB/s switched on and off at random" : "Nobody was proven guilty, so nobody is limited", budget);
    printf(EOL EOL DIM " Critical task, average time per job in microseconds (lower is better)" OFF EOL);
    static const char* const BAR[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    for (int r = ROWS - 1; r >= 0; r--) {
      if (r == ROWS - 1 || r == 0 || r == ROWS / 2) printf(DIM "%5.0f " OFF, r == 0 ? 0.0 : top * (r + 1) / ROWS); else printf("      ");
      for (size_t i = from; i < col.size(); i++) { double f = col[i].mean / top * ROWS - r; int e = f <= 0 ? 0 : f >= 1 ? 8 : int(f * 8); printf("%s%s", COLOUR[col[i].phase], BAR[e]); }
      printf(OFF EOL); }
    printf("       %sclients run freely" OFF "   %sduring the experiment" OFF "   %swith the limit" OFF EOL EOL, COLOUR[0], COLOUR[1], COLOUR[2]);
    printf(DIM " %-10s %9s  %-8s  %-34s %s" OFF EOL, "CLIENT", "MiB/s", "STATE", "SLOWS THE CRITICAL TASK BY", "VERDICT");
    for (size_t j = 0; j < o.size(); j++) { auto& a = S->origin[o[j]]; bool hold = a.flags & HOLD_TEST || (phase == BLAME && held_process[j]), lim = phase == BOUND && a.budget > 0;
      printf(" " BOLD "%-10s" OFF " %9.1f  %s%-8s" OFF "  ", name[j].c_str(), rate(j), hold ? "\033[38;5;179m" : lim ? "\033[38;5;114m" : DIM, hold ? "HELD" : lim ? "LIMITED" : "running");
      char t[64] = ""; if (!verdict.empty()) { auto& v = verdict[j]; snprintf(t, sizeof t, "%+6.1f%%  (95%%: %+.1f to %+.1f)", 100 * std::expm1(v.effect), 100 * std::expm1(v.lo), 100 * std::expm1(v.hi)); }
      else if (phase == BLAME && step >= 8) snprintf(t, sizeof t, "%+6.1f%%  so far", 100 * std::expm1(so_far[j]));
      printf("%-34s %s" OFF EOL, t, verdict.empty() ? "" : verdict[j].guilty ? RED "BLAMED" : DIM "not proven"); }
    printf(EOL);
    if (phase >= BOUND && budget > 0 && count[BOUND] > 500 && count[FREE] > 500)
      printf(" Average job: %.1f us without the limit, " GREEN "%.1f us with it" OFF ". Critical requests are never held." EOL, mean(FREE), mean(BOUND));
    else printf(EOL);
    printf("\033[J"); fflush(stdout);
  }
  std::vector<bool> held_process;
};

static int run(int pairs, int ms, uint64_t seed, double budget, const std::vector<std::string>& names) {
  View w; uname(&w.un); w.name = names; for (auto& n : names) w.o.push_back(find(n));
  const int m = int(names.size()); w.so_far.assign(size_t(m), 0); w.held_process.assign(size_t(m), false); w.h = S->head; w.col_end = now_ns() + uint64_t(COL_MS) * 1000000;
  Waker wk(S); printf("\033[2J\033[?25l");
  uint64_t t = now_ns();
  for (int i = 0; i < 6000 / FRAME_MS; i++) { w.draw(); t += uint64_t(FRAME_MS) * 1000000; sleep_until(t); }
  w.take(); w.phase = BLAME;
  // Same schedule, washout and statistics as `undertow blame`.
  auto sched = undertow::make_schedule(m, pairs, seed); std::vector<double> y; w.steps = int(sched.size()); t = now_ns();
  for (auto mask : sched) {
    for (int j = 0; j < m; j++) { auto& a = S->origin[w.o[size_t(j)]]; bool h = mask >> j & 1;
      if (a.flags & PROCESS) { kill(a.pid, h ? SIGSTOP : SIGCONT); w.held_process[size_t(j)] = h; }
      else if (h) a.flags |= HOLD_TEST; else a.flags &= ~uint32_t(HOLD_TEST); }
    wk.wake(); uint64_t h0 = S->head, st = now_ns(); w.step++; w.draw(); t += uint64_t(ms) * 1000000; sleep_until(t);
    auto x = collect(h0, st + uint64_t(ms) * 200000);
    if (x.size() < 5) { release(); printf("\033[?25h"); fprintf(stderr, "victim is not reporting\n"); return 1; }
    y.push_back(std::log(tmean(x)));
    for (int j = 0; j < m; j++) { double a[2] = {0, 0}; int k[2] = {0, 0}; for (size_t i = 0; i < y.size(); i++) { int h = sched[i] >> j & 1; a[h] += y[i]; k[h]++; } if (k[0] && k[1]) w.so_far[size_t(j)] = a[0] / k[0] - a[1] / k[1]; }
  }
  release(); w.take(); w.held_process.assign(size_t(m), false); w.verdict = undertow::blame(sched, y, m, seed, 4000, 0.05, MIN_EFFECT);
  std::vector<int> bad; for (int j = 0; j < m; j++) if (w.verdict[size_t(j)].guilty && !(S->origin[w.o[size_t(j)]].flags & PROCESS)) bad.push_back(w.o[size_t(j)]);
  for (int i : bad) { auto& a = S->origin[i]; a.budget = int64_t(budget * 1048576.0 / 1000.0); a.balance = a.budget.load(); }
  w.budget = bad.empty() ? 0 : budget; std::mt19937_64 g(seed); bool first = true; t = now_ns();
  // Pairs of 2 s blocks, limit on in one and off in the other, in random order,
  // so that slow drift of the machine is not mistaken for a benefit.
  for (int i = 0; i < 20000; i++) {
    if (i % 2000 == 0) { if (i % 4000 == 0) first = g() & 1; bool on = (i % 4000 == 0) == first && !bad.empty(); w.cut(); w.phase = on ? BOUND : FREE; S->bound_on = on; wk.wake(); }
    if (i % FRAME_MS == 0) w.draw();
    t += 1000000; sleep_until(t);
    bool need = false;
    for (int k : bad) { auto& a = S->origin[k]; int64_t q = a.budget, old = a.balance.fetch_add(q); if (old <= 0 && old + q > 0) need = true; if (old + q > q) a.balance = q; }
    if (need) wk.wake(); }
  w.draw(); release(); for (int i : bad) S->origin[i].budget = 0; printf("\033[?25h\n"); fflush(stdout); return 0;
}
}  // namespace live
