// Randomised blame: which suspect *causes* a victim's slowdown?
// Suspects are throttled on a random schedule. Epochs come in antithetic pairs
// (an assignment and its complement) so slow drift cancels inside each pair.
// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <vector>

namespace undertow {

using Mask = std::uint32_t;  // bit j set: suspect j is throttled in this epoch

// 2*pairs epochs; epochs 2i and 2i+1 are complements, so each suspect is
// throttled in exactly one epoch of every pair.
inline std::vector<Mask> make_schedule(int suspects, int pairs, std::uint64_t seed) {
  if (suspects < 1 || suspects > 31 || pairs < 1) throw std::invalid_argument("schedule");
  std::mt19937_64 g(seed);
  const Mask all = (Mask(1) << suspects) - 1;
  std::vector<Mask> s;
  s.reserve(2 * std::size_t(pairs));
  for (int i = 0; i < pairs; ++i) {
    Mask m = Mask(g()) & all;
    s.push_back(m);
    s.push_back(~m & all);
  }
  return s;
}

struct Verdict {
  double effect = 0;      // log-latency added when the suspect runs freely
  double lo = 0, hi = 0;  // 95% percentile bootstrap over pairs
  double p = 1, p_holm = 1;
  bool guilty = false;    // Holm-adjusted p <= alpha, effect > 0, lo > min_effect
};

namespace detail {
// Solve A x = b (symmetric positive definite, small) by Gaussian elimination.
inline std::vector<double> solve(std::vector<double> A, std::vector<double> b) {
  const int n = int(b.size());
  for (int c = 0; c < n; ++c) {
    int p = c;
    for (int r = c + 1; r < n; ++r) if (std::fabs(A[r*n+c]) > std::fabs(A[p*n+c])) p = r;
    if (std::fabs(A[p*n+c]) < 1e-12) throw std::runtime_error("suspects not separable: add pairs");
    if (p != c) { for (int k = 0; k < n; ++k) std::swap(A[p*n+k], A[c*n+k]); std::swap(b[p], b[c]); }
    for (int r = c + 1; r < n; ++r) {
      double f = A[r*n+c] / A[c*n+c];
      for (int k = c; k < n; ++k) A[r*n+k] -= f * A[c*n+k];
      b[r] -= f * b[c];
    }
  }
  for (int r = n - 1; r >= 0; --r) {
    for (int k = r + 1; k < n; ++k) b[r] -= A[r*n+k] * b[k];
    b[r] /= A[r*n+r];
  }
  return b;
}
// Least squares of d on the +-1 matrix S (n x m), optional row resampling.
inline std::vector<double> fit(const std::vector<double>& S, const std::vector<double>& d, int m,
                               const std::vector<int>* idx = nullptr) {
  const int n = int(d.size());
  std::vector<double> A(std::size_t(m) * m, 0), b(m, 0);
  for (int q = 0; q < n; ++q) {
    const int i = idx ? (*idx)[q] : q;
    for (int j = 0; j < m; ++j) {
      b[j] += S[i*m+j] * d[i];
      for (int k = 0; k < m; ++k) A[j*m+k] += S[i*m+j] * S[i*m+k];
    }
  }
  return solve(std::move(A), std::move(b));
}
}  // namespace detail

// y[e] = log of the victim's average latency in epoch e (washout already dropped).
// Test: under "suspect j has no effect", y does not depend on bit j, so
// re-drawing column j leaves d fixed. That gives an exact randomisation p-value
// (up to Monte Carlo error), provided effects do not leak across epochs.
inline std::vector<Verdict> blame(const std::vector<Mask>& sched, const std::vector<double>& y,
                                  int m, std::uint64_t seed, int draws = 4000, double alpha = 0.05,
                                  double min_effect = 0) {
  if (sched.size() != y.size() || y.size() % 2 || y.empty()) throw std::invalid_argument("blame");
  const int n = int(y.size() / 2);
  std::vector<double> S(std::size_t(n) * m), d(n);
  for (int i = 0; i < n; ++i) {
    d[i] = y[2*i] - y[2*i+1];
    if (!std::isfinite(d[i])) throw std::invalid_argument("non-finite latency");
    for (int j = 0; j < m; ++j) S[i*m+j] = (sched[2*i] >> j & 1) ? -1.0 : 1.0;
  }
  std::mt19937_64 g(seed);
  auto beta = detail::fit(S, d, m);
  std::vector<Verdict> v(m);
  for (int j = 0; j < m; ++j) {
    auto T = S;
    int ge = 0;
    for (int r = 0; r < draws; ++r) {
      std::uint64_t bits = 0;
      for (int i = 0; i < n; ++i) { if (i % 64 == 0) bits = g(); T[i*m+j] = (bits >> (i % 64) & 1) ? 1 : -1; }
      ge += std::fabs(detail::fit(T, d, m)[j]) >= std::fabs(beta[j]);
    }
    v[j].effect = beta[j];
    v[j].p = (1.0 + ge) / (1.0 + draws);
  }
  std::vector<std::vector<double>> bs(m);
  std::vector<int> idx(n);
  for (int r = 0; r < 1000; ++r) {
    for (auto& i : idx) i = int(g() % std::uint64_t(n));
    auto b = detail::fit(S, d, m, &idx);
    for (int j = 0; j < m; ++j) bs[j].push_back(b[j]);
  }
  for (int j = 0; j < m; ++j) { std::sort(bs[j].begin(), bs[j].end()); v[j].lo = bs[j][24]; v[j].hi = bs[j][974]; }
  std::vector<int> o(m);
  for (int j = 0; j < m; ++j) o[j] = j;
  std::sort(o.begin(), o.end(), [&](int a, int b) { return v[a].p < v[b].p; });
  double run = 0;
  for (int r = 0; r < m; ++r) {
    run = std::max(run, std::min(1.0, (m - r) * v[o[r]].p));
    v[o[r]].p_holm = run;
    v[o[r]].guilty = run <= alpha && v[o[r]].effect > 0 && v[o[r]].lo > min_effect;
  }
  return v;
}
}  // namespace undertow
