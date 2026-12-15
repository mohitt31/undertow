#include <cstdio>
#include <cstdlib>
#include "undertow/blame.hpp"
#include "undertow/ledger.hpp"
using namespace undertow;
#define CHECK(c) do{ if(!(c)){ std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c); std::exit(1);} }while(0)
template<class F> bool throws(F f){ try{ f(); }catch(const std::exception&){ return true; } return false; }

// Synthetic epochs: drift + AR(1) noise + known additive effects.
static std::vector<double> synth(const std::vector<Mask>& s, std::vector<double> tau, std::uint64_t seed){
  std::mt19937_64 g(seed); std::normal_distribution<double> N(0,.03); double ar=0; std::vector<double> y;
  for(std::size_t e=0;e<s.size();++e){ ar=.8*ar+N(g); double v=7+.3*std::sin(e/90.)+ar;
    for(std::size_t j=0;j<tau.size();++j) if(!(s[e]>>j&1)) v+=tau[j];
    y.push_back(v); }
  return y; }

int main(){
  auto s=make_schedule(3,500,1); CHECK(s.size()==1000);
  for(std::size_t i=0;i<s.size();i+=2) CHECK((s[i]^s[i+1])==7u);
  CHECK(throws([]{make_schedule(0,5,1);}));
  CHECK(throws([&]{blame(s,std::vector<double>(3),3,1);}));
  { auto y=synth(s,{0,0,0},1); y[5]=NAN; CHECK(throws([&]{blame(s,y,3,1);})); }
  // effect recovered
  { auto v=blame(s,synth(s,{.08,0,0},9),3,5); CHECK(v[0].guilty && !v[1].guilty && !v[2].guilty);
    CHECK(std::fabs(v[0].effect-.08)<.01); CHECK(v[0].lo<.08 && .08<v[0].hi); }
  // calibration: family-wise false accusation rate, and power for a 2% effect
  int fp=0,tp=0,wrong=0,cover=0; const int R=400;
  for(int r=0;r<R;++r){ auto q=make_schedule(3,150,100+r);
    auto a=blame(q,synth(q,{0,0,0},5000+r),3,r,500); for(auto&x:a) if(x.p_holm<=.05){++fp;break;}
    auto b=blame(q,synth(q,{0,.02,0},9000+r),3,r,500); tp+=b[1].guilty; wrong+=b[0].guilty||b[2].guilty; cover+=b[1].lo<=.02&&.02<=b[1].hi; }
  std::printf("null: any accusation %.1f%% | 2%% culprit found %.1f%%, innocent blamed %.1f%%, CI coverage %.1f%% (%d runs, 150 pairs)\n",100.*fp/R,100.*tp/R,100.*wrong/R,100.*cover/R,R);
  CHECK(fp<=.05*R+2.6*std::sqrt(R*.05*.95)); CHECK(cover>=.90*R);
  // ledger
  Ledger L; L.open(1,100); L.open(2,100); L.open(9,10,true);
  CHECK(throws([&]{L.open(1,5);})); CHECK(throws([&]{L.open(3,0);})); CHECK(throws([&]{L.bill(1,-1);})); CHECK(throws([&]{L.bill(77,1);}));
  L.bill(1,250); CHECK(!L.may_run(1)); CHECK(L.may_run(2));            // neighbour is unaffected
  L.refill(); CHECK(!L.may_run(1)); L.refill(); CHECK(L.may_run(1));    // debt is carried
  for(int i=0;i<50;++i) L.refill();
  CHECK(L.at(2).balance==100);        // no banking
  L.bill(9,1000); CHECK(L.may_run(9)); CHECK(L.at(9).billed==1000);     // critical is measured, never held
  // long-run bound: admitted traffic <= budget*periods + one overshoot
  std::mt19937_64 g(3); Ledger M; M.open(1,100); const int P=10000; std::int64_t mx=0;
  for(int t=0;t<P;++t){ while(M.may_run(1)){ std::int64_t u=1+g()%70; mx=std::max(mx,u); M.bill(1,u);} M.refill(); }
  CHECK(M.at(1).billed<=100LL*P+mx);
  std::puts("all core tests passed");
}
