// libundertow: one mechanism (hold an origin) shared by blame, bill and bound.
// An origin is a client process. The kernel attests who sent each message, so
// clients need no change. A server thread that calls another server passes its
// current origin on through a shared context table, with no wire-format change.
// SPDX-License-Identifier: MIT
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>
#include <atomic>

namespace ut {
constexpr uint32_t MAGIC = 0x55540002;
constexpr int MAX_ORIGIN = 32, MAX_SERVER = 8, MAX_CTX = 256, RING = 1 << 17, MAX_PARK = 64, MSG_MAX = 256;
constexpr int PULSE_WAKE = _PULSE_CODE_MINAVAIL + 17;
enum : uint32_t { HOLD_TEST = 1, CRITICAL = 2, PROCESS = 4 };  // PROCESS: held with SIGSTOP

struct Origin {
  std::atomic<int32_t> pid;
  std::atomic<uint32_t> flags;
  std::atomic<int64_t> budget, balance;             // bytes per period, 0 = unlimited
  std::atomic<uint64_t> billed, requests, parked;
  char name[32];
};
struct Server { std::atomic<int32_t> pid; int32_t chid; char name[16]; };
struct Ctx { std::atomic<uint64_t> key; std::atomic<int32_t> origin; };
struct Sample { uint64_t t_ns; float us; float state; };
struct Shm {
  std::atomic<uint32_t> magic;
  std::atomic<int32_t> bound_on, crit_prio;
  Origin origin[MAX_ORIGIN];
  Server server[MAX_SERVER];
  Ctx ctx[MAX_CTX];
  std::atomic<uint64_t> head;
  Sample ring[RING];
};

inline uint64_t now_ns() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return uint64_t(t.tv_sec) * 1000000000u + t.tv_nsec; }
[[noreturn]] inline void die(const char* m) { fprintf(stderr, "undertow: %s: %s\n", m, strerror(errno)); exit(1); }
inline void pin(int cpu) { if (cpu >= 0 && ThreadCtl(_NTO_TCTL_RUNMASK, (void*)(uintptr_t)(1u << cpu)) == -1) die("runmask"); }
inline void prio(int p) { sched_param s{}; s.sched_priority = p; if (sched_setscheduler(0, SCHED_FIFO, &s) == -1) die("priority"); }
inline void sleep_until(uint64_t t) { timespec s; s.tv_sec = t / 1000000000u; s.tv_nsec = t % 1000000000u; while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, nullptr) == EINTR) {} }

inline Shm* attach(bool create = false) {
  int fd = shm_open("/undertow", O_RDWR | (create ? O_CREAT : 0), 0600);
  if (fd == -1) die("shm_open (run `undertow init` first)");
  if (create && ftruncate(fd, sizeof(Shm)) == -1) die("ftruncate");
  void* p = mmap(nullptr, sizeof(Shm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (p == MAP_FAILED) die("mmap");
  close(fd);
  Shm* s = static_cast<Shm*>(p);
  if (create) { memset(p, 0, sizeof(Shm)); s->crit_prio = 40; s->magic = MAGIC; }
  if (s->magic != MAGIC) { errno = EPROTO; die("shared memory version"); }
  return s;
}
// Find or add the origin for a client process.
inline int origin_for(Shm* s, int pid, const char* name = nullptr) {
  for (int i = 0; i < MAX_ORIGIN; i++) {
    int32_t cur = s->origin[i].pid.load();
    if (cur == 0) { if (s->origin[i].pid.compare_exchange_strong(cur, pid)) { snprintf(s->origin[i].name, 32, "%s", name ? name : ""); return i; } }
    if (cur == pid) { if (name) snprintf(s->origin[i].name, 32, "%s", name); return i; }
  }
  return -1;  // table full: unbilled and never held
}
inline bool held(Shm* s, int o) {
  if (o < 0) return false;
  auto& a = s->origin[o];
  uint32_t f = a.flags.load(std::memory_order_acquire);
  if (f & CRITICAL) return false;
  if (f & HOLD_TEST) return true;
  return s->bound_on.load() && a.budget.load() > 0 && a.balance.load() <= 0;
}
inline uint64_t ctx_key(int pid, int tid) { return uint64_t(uint32_t(pid)) << 32 | uint32_t(tid); }
inline Ctx* ctx_slot(Shm* s, uint64_t k, bool add) {
  for (unsigned n = 0, h = unsigned((k * 0x9E3779B97F4A7C15ull) >> 56); n < unsigned(MAX_CTX); n++, h++) {
    Ctx& c = s->ctx[h % MAX_CTX];
    uint64_t v = c.key.load();
    if (v == k) return &c;
    if (v == 0) { if (!add) return nullptr; if (c.key.compare_exchange_strong(v, k) || v == k) return &c; }
  }
  return nullptr;
}

class Receiver {  // one receiving thread per channel
 public:
  Receiver(Shm* s, const char* name) : s_(s) {
    if ((chid_ = ChannelCreate(0)) == -1) die("ChannelCreate");
    if (!(self_ = ctx_slot(s, ctx_key(getpid(), gettid()), true))) { errno = ENOSPC; die("context table"); }
    self_->origin = -1;
    for (auto& v : s->server) {
      int32_t z = 0;
      if (v.pid.compare_exchange_strong(z, -1)) { v.chid = chid_; snprintf(v.name, sizeof v.name, "%s", name); v.pid = getpid(); return; }
    }
    errno = ENOSPC; die("server table");
  }
  // Next request that may run. Held origins are parked; critical requests never are.
  rcvid_t next(void* buf, size_t n, _msg_info* info) {
    for (;;) {
      for (int i = 0; i < nparked_; i++) if (!held(s_, park_[i].origin)) {
        Park p = park_[i];
        memmove(&park_[i], &park_[i + 1], size_t(--nparked_ - i) * sizeof(Park));
        memcpy(buf, p.msg, n < sizeof p.msg ? n : sizeof p.msg);
        *info = p.info; begin(p.origin); return p.id;
      }
      rcvid_t id = MsgReceive(chid_, buf, n, info);
      if (id == -1) return -1;
      if (id == 0) { if (static_cast<_pulse*>(buf)->code == PULSE_WAKE) continue; return 0; }
      // A sender that is itself a server thread is working for someone else.
      Ctx* c = ctx_slot(s_, ctx_key(info->pid, info->tid), false);
      bool nested = c && c->origin >= 0;
      int o = nested ? c->origin.load() : origin_for(s_, info->pid);
      // Hold only at the first server. Parking a nested request would block the
      // calling server, and with it every other client behind it.
      if (!nested && held(s_, o) && info->priority < s_->crit_prio && nparked_ < MAX_PARK) {
        Park& p = park_[nparked_++];
        p.id = id; p.origin = o; p.info = *info; memcpy(p.msg, buf, n < sizeof p.msg ? n : sizeof p.msg);
        s_->origin[o].parked++; continue;
      }
      if (o >= 0) s_->origin[o].requests++;
      begin(o); return id;
    }
  }
  void bill(uint64_t bytes) { int o = self_->origin; if (o >= 0) { s_->origin[o].billed += bytes; s_->origin[o].balance -= int64_t(bytes); } }
  int origin() const { return self_->origin; }
  void reply(rcvid_t id, long status, const void* m, size_t n) { self_->origin = -1; MsgReply(id, status, m, n); }
 private:
  struct Park { rcvid_t id; int origin; _msg_info info; char msg[MSG_MAX]; };
  void begin(int o) { self_->origin = o; }
  Shm* s_; int chid_; Ctx* self_; Park park_[MAX_PARK]; int nparked_ = 0;
};

inline int connect(Shm* s, const char* name) {
  for (int tries = 0; tries < 500; tries++, usleep(10000))
    for (auto& v : s->server) if (v.pid > 0 && !strcmp(v.name, name)) {
      int c = ConnectAttach(0, v.pid, v.chid, _NTO_SIDE_CHANNEL, 0);
      if (c != -1) return c;
    }
  errno = ESRCH; die(name);
}
class Waker {  // tells servers to look at their parked requests again
 public:
  explicit Waker(Shm* s) { for (auto& v : s->server) if (v.pid > 0) { int c = ConnectAttach(0, v.pid, v.chid, _NTO_SIDE_CHANNEL, 0); if (c != -1) co_[n_++] = c; } }
  void wake() { for (int i = 0; i < n_; i++) MsgSendPulse(co_[i], -1, PULSE_WAKE, 0); }
 private:
  int co_[MAX_SERVER], n_ = 0;
};
inline void publish(Shm* s, uint64_t t, float us, float state) { uint64_t h = s->head.load(std::memory_order_relaxed); s->ring[h % RING] = {t, us, state}; s->head.store(h + 1, std::memory_order_release); }
}  // namespace ut
