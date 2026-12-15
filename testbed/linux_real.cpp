// Mechanism test on Linux (NOT QNX). Real memory contention between two cores.
// cpu0: victim, pointer-chasing 64 MiB. cpu1: one server loop doing work for
//   0 camera  - heavy copies through the server (the real culprit)
//   1 logger  - light copies through the same server
//   2 planner - CPU-only, active at exactly the same moments as camera (innocent)
// Each source has its own time slot, so holding one never speeds up another.
// The message layer is emulated with shared memory; QNX IPC is not exercised.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include "undertow/blame.hpp"
using namespace undertow;
static double us(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1e6+t.tv_nsec/1e3; }
static void pin(int c){ cpu_set_t s; CPU_ZERO(&s); CPU_SET(c,&s); if(sched_setaffinity(0,sizeof s,&s)){ perror("affinity"); exit(1);} }
struct Shared { std::atomic<unsigned> hold, active, placebo; std::atomic<long> bytes[3]; };

[[noreturn]] static void server(Shared* S){
  prctl(PR_SET_PDEATHSIG,SIGKILL); pin(1);
  const std::size_t n=512u<<20; char* b=(char*)malloc(n); memset(b,1,n); std::size_t o=0;
  auto copy=[&](double until,int who){ while(us()<until){ memset(b+o,int(o>>15),1<<15); o=(o+(1<<15))%n; S->bytes[who]+=1<<15; } };
  auto spin=[&](double until){ volatile unsigned x=1; while(us()<until) for(int i=0;i<200;++i) x=x*33+1; };
  auto idle=[&](double until){ while(us()<until) for(int i=0;i<50;++i) __builtin_ia32_pause(); };
  for(;;){ double t=us(); unsigned on=S->active&~S->hold.load();
    if(!(on&1)) idle(t+750); else if(S->placebo) spin(t+750); else copy(t+750,0);
    if(on&2) copy(t+760,1); 
    idle(t+800);
    if(on&4) spin(t+1000); else idle(t+1000); }
}
static double corr(const std::vector<double>& a,const std::vector<double>& b){
  double n=a.size(),ma=std::accumulate(a.begin(),a.end(),0.)/n,mb=std::accumulate(b.begin(),b.end(),0.)/n,x=0,y=0,z=0;
  for(std::size_t i=0;i<a.size();++i){ x+=(a[i]-ma)*(b[i]-mb); y+=(a[i]-ma)*(a[i]-ma); z+=(b[i]-mb)*(b[i]-mb);} return x/std::sqrt(y*z); }

int main(int c,char**v){
  const int runs=c>1?atoi(v[1]):1, pairs=c>2?atoi(v[2]):400, placebo=c>3?atoi(v[3]):0;
  auto* S=(Shared*)mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
  S->placebo=placebo; pid_t pid=fork(); if(!pid) server(S);
  pin(0);
  const std::size_t N=1u<<20; struct alignas(64) L{ std::size_t nx; }; L* a=(L*)aligned_alloc(64,N*64);
  std::mt19937_64 g(42); std::vector<std::size_t> p(N); std::iota(p.begin(),p.end(),0); std::shuffle(p.begin(),p.end(),g);
  for(std::size_t i=0;i<N;++i) a[p[i]].nx=p[(i+1)%N];
  sleep(1); std::size_t k=0; volatile std::size_t sink;
  auto epoch=[&](unsigned hold,unsigned active){ S->hold=hold; S->active=active; double t0=us(); std::vector<double> x;
    while(us()-t0<20000){ double t=us(); for(int s=0;s<4000;++s) k=a[k].nx; double d=us()-t; if(t-t0>3000) x.push_back(d);} sink=k;
    std::nth_element(x.begin(),x.begin()+x.size()/2,x.end()); return std::log(x[x.size()/2]); };
  unsigned cam=1,lg=1; auto natural=[&]{ if(g()%10<3) cam^=1; if(g()%10<3) lg^=1; return cam|lg<<1|cam<<2; };
  puts("run,placebo,source,passive_corr,effect_pct,lo_pct,hi_pct,p_holm,guilty,MiB");
  for(int r=0;r<runs;++r){ std::vector<double> y; std::vector<double> act[3];
    for(int e=0;e<500;++e){ unsigned n=natural(); y.push_back(epoch(0,n)); for(int j=0;j<3;++j) act[j].push_back(n>>j&1); }
    double pc[3]; for(int j=0;j<3;++j) pc[j]=corr(act[j],y);
    long b0[3]; for(int j=0;j<3;++j) b0[j]=S->bytes[j];
    auto s=make_schedule(3,pairs,1000+r+100*placebo); y.clear(); for(auto h:s) y.push_back(epoch(h,natural()));
    auto res=blame(s,y,3,r); const char* nm[]={"camera","logger","planner"};
    for(int j=0;j<3;++j) printf("%d,%d,%s,%.3f,%.2f,%.2f,%.2f,%.4f,%d,%ld\n",r,placebo,nm[j],pc[j],100*std::expm1(res[j].effect),100*std::expm1(res[j].lo),100*std::expm1(res[j].hi),res[j].p_holm,res[j].guilty,(S->bytes[j]-b0[j])>>20);
    fflush(stdout); }
  kill(pid,SIGKILL);
}
