#include "dsp/VoiceFilter.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace srv { namespace {
float energy(const Samples& x) { float e=0; for(float v:x)e+=v*v; return e/blockSize; }
class Pass final: public IVoiceFilter {
public:
 void process(const Samples& x,std::span<const Reference>,Samples& y) noexcept override {y=x;}
 void reset() noexcept override {}
 std::string_view name()const noexcept override{return "passthrough";}
 unsigned latencySamples()const noexcept override{return 0;}
};
struct State {
 std::uint64_t id=0; bool active=false;
 std::vector<float> w, hist; unsigned pos=0, learnedBlocks=0, missingBlocks=0; float power=0, gain=0, confidence=0;
 explicit State(unsigned n):w(n),hist(2*n){}
 void clearHistory() noexcept {std::fill(hist.begin(),hist.end(),0);pos=0;power=gain=0;}
 void clear() noexcept {std::fill(w.begin(),w.end(),0);clearHistory();learnedBlocks=missingBlocks=0;confidence=0;active=false;}
};
// Conservative multireference adaptive FIR. References must already be aligned.
// Only learn during peer-dominant blocks; gate cancellation to protect local speech.
class Nlms final: public IVoiceFilter {
 FilterConfig c; std::vector<State> states;
public:
 explicit Nlms(FilterConfig cfg):c(cfg) { if(c.taps<1||c.taps>8192||c.maxReferences<1||c.maxReferences>64||!(c.step>0&&c.step<2)||c.dominance<1)throw std::invalid_argument("filter config"); for(unsigned i=0;i<c.maxReferences;++i)states.emplace_back(c.taps); }
 void reset() noexcept override {for(auto& s:states)s.clear();}
 std::string_view name()const noexcept override{return "nlms";}
 unsigned latencySamples()const noexcept override{return 0;}
 void process(const Samples& local,std::span<const Reference> refs,Samples& out) noexcept override {
  out=local;
  // Retain the learned acoustic path through a short reference outage, but
  // discard sample history immediately: stale speech must never be subtracted.
  for(auto& s:states) {
   if(!s.active)continue;
   const bool present=std::any_of(refs.begin(),refs.end(),[&](const Reference& r){return r.id==s.id&&r.samples;});
   if(present){s.missingBlocks=0;continue;}
   if(s.missingBlocks++==0)s.clearHistory();
   if(s.missingBlocks>c.referenceHoldBlocks)s.clear();
  }
  const float localE=energy(local);
  for(const auto& r:refs) {
   if(!r.samples)continue;
   auto it=std::find_if(states.begin(),states.end(),[&](const State& s){return s.active&&s.id==r.id;});
   if(it==states.end()){
    it=std::find_if(states.begin(),states.end(),[](const State& s){return !s.active;});
    if(it==states.end()){
     // A live reference takes precedence over an absent cached reference.
     it=std::max_element(states.begin(),states.end(),[](const State& a,const State& b){return a.missingBlocks<b.missingBlocks;});
     if(it==states.end()||it->missingBlocks==0)continue;
     it->clear();
    }
    it->active=true;it->id=r.id;
   }
   auto& s=*it; const auto& x=*r.samples; const float refE=energy(x);
   bool learn=refE>1e-6f && refE>c.dominance*localE;
   // For multiple references learn only if this is the dominant reference.
   for(const auto& other:refs) if(other.samples&&other.id!=r.id&&energy(*other.samples)>refE*0.65f)learn=false;
   float desired=std::clamp((refE/(localE+1e-8f)-0.2f)/0.9f,0.f,1.f);
   if(refE<1e-8f)desired=0;
   const float targetGain=desired*s.confidence;
   float sumPred=0,sumErr=0;
   for(int i=0;i<blockSize;++i){
    s.pos=s.pos==0?c.taps-1:s.pos-1;
    float old=s.hist[s.pos]; s.hist[s.pos]=s.hist[s.pos+c.taps]=x[i];
    s.power=std::max(0.f,s.power+x[i]*x[i]-old*old);
    const float* h=s.hist.data()+s.pos; float pred=0;
    for(unsigned k=0;k<c.taps;++k)pred+=s.w[k]*h[k];
    float err=out[i]-pred;
    if(learn && s.learnedBlocks<180 && s.power>1e-7f){float g=c.step*err/(s.power+1e-5f);for(unsigned k=0;k<c.taps;++k)s.w[k]=std::clamp(s.w[k]+g*h[k],-2.f,2.f);}
    s.gain+=(targetGain-s.gain)*0.015f;
    out[i]-=s.gain*pred;
    sumPred+=pred*pred;sumErr+=err*err;
   }
   if(learn && s.learnedBlocks<180){ ++s.learnedBlocks; float quality=std::clamp(1.f-sumErr/(localE*blockSize+1e-8f),0.f,1.f); if(sumPred>1e-7f)s.confidence=std::max(s.confidence,quality); }
  }
  for(auto& v:out)v=std::clamp(v,-1.f,1.f);
 }
};
}
std::unique_ptr<IVoiceFilter> makeFilter(std::string_view name,FilterConfig c){if(name=="nlms")return std::make_unique<Nlms>(c);if(name=="passthrough")return std::make_unique<Pass>();throw std::invalid_argument("unknown filter");}
}
