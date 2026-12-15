// Message-borne memory budgets: work a server does is billed to the client that
// asked for it, through any depth of calls. Portable policy; no OS calls.
// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <stdexcept>
#include <unordered_map>

namespace undertow {
using Origin = std::uint32_t;

struct Account {
  std::int64_t budget = 0;   // units per period
  std::int64_t balance = 0;  // may go negative: overshoot becomes debt
  std::int64_t billed = 0;   // lifetime total
  bool critical = false;     // never held, still measured
};

class Ledger {
 public:
  void open(Origin o, std::int64_t budget, bool critical = false) {
    if (budget <= 0) throw std::invalid_argument("budget must be positive");
    if (!acc_.emplace(o, Account{budget, budget, 0, critical}).second) throw std::invalid_argument("duplicate origin");
  }
  // Bill units of memory traffic to the request's origin, not to the server.
  void bill(Origin o, std::int64_t units) {
    if (units < 0) throw std::invalid_argument("negative bill");
    auto& a = acc_.at(o);
    a.balance -= units;
    a.billed += units;
  }
  bool may_run(Origin o) const { auto& a = acc_.at(o); return a.critical || a.balance > 0; }
  // New period: refill, pay off debt, never bank more than one budget.
  void refill() {
    for (auto& [o, a] : acc_) {
      a.balance += a.budget;
      if (a.balance > a.budget) a.balance = a.budget;
    }
  }
  const Account& at(Origin o) const { return acc_.at(o); }
 private:
  std::unordered_map<Origin, Account> acc_;
};
}  // namespace undertow
