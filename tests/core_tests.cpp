#include "dsp/VoiceFilter.hpp"
#include "dsp/SpscQueue.hpp"
#include "protocol/RoomCipher.hpp"
#include "network/ReferenceTimeline.hpp"
#include "dsp/algorithms/synchronization/gcc_phat/GccPhat.hpp"
#include "dsp/algorithms/synchronization/DelayTracker.hpp"
#include "dsp/algorithms/synchronization/FractionalAligner.hpp"
#include <limits>
#include <iostream>
#include <stdexcept>
#include <random>
#include <cmath>
#include <thread>
#define CHECK(x) do{if(!(x))throw std::runtime_error("check failed: " #x);}while(0)
namespace {
void alignmentRegression(){
 using namespace srv;
 DelayTracker tracker;
 auto estimate=[](float delay){return GccPhat::Estimate{true,delay,.8f,4.f,.9f};};
 // Local-dominant and competing-peer frames cannot acquire a lock.
 for(int i=0;i<5;++i){CHECK(!tracker.observe(estimate(10),.2f,.1f).locked);CHECK(!tracker.observe(estimate(10),.01f,.1f,.08f).locked);}
 CHECK(!tracker.observe(estimate(20),.01f,.1f).locked);
 CHECK(!tracker.observe(estimate(20.5f),.01f,.1f).locked);
 CHECK(!tracker.observe({},.01f,.1f).locked);
 CHECK(!tracker.observe(estimate(-30),.01f,.1f).locked);
 CHECK(!tracker.observe(estimate(-30.5f),.01f,.1f).locked);
 auto state=tracker.observe(estimate(-29.5f),.01f,.1f);CHECK(state.locked);CHECK(std::abs(state.delaySamples+30)<.01f);
 state=tracker.observe(estimate(-27),.01f,.1f);CHECK(state.locked);CHECK(std::abs(state.delaySamples+29.5f)<.01f);
 state=tracker.observe(estimate(50),.01f,.1f);CHECK(state.locked&&state.ageBlocks==1);CHECK(std::abs(state.delaySamples+29.5f)<.01f);
 for(unsigned i=1;i<DelayTracker::expiryBlocks-1;++i)CHECK(tracker.observe({},0,0).locked);
 CHECK(!tracker.observe({},0,0).locked);
 tracker.reset();CHECK(!tracker.state().locked);
 Samples prev{},cur{},next{},out{};
 auto signal=[](double n){return static_cast<float>(.6*std::sin(n*.12)+.2*std::cos(n*.25));};
 for(int i=0;i<blockSize;++i){prev[i]=signal(i-blockSize);cur[i]=signal(i);next[i]=signal(i+blockSize);}
 CHECK(FractionalAligner::align(nullptr,cur,nullptr,0,out));CHECK(out==cur);
 for(float delay:{-117.4f,-.25f,0.f,.75f,83.6f}){
  CHECK(FractionalAligner::align(&prev,cur,&next,delay,out));
  double err=0;for(int i=0;i<blockSize;++i){const auto e=out[i]-signal(i-delay);err+=e*e;}CHECK(std::sqrt(err/blockSize)<.0002);
 }
 const auto saved=out;CHECK(!FractionalAligner::align(nullptr,cur,&next,1.25f,out));CHECK(out==saved);
 CHECK(!FractionalAligner::align(&prev,cur,nullptr,-1.25f,out));CHECK(out==saved);
 CHECK(!FractionalAligner::align(&prev,cur,&next,239.f,out));CHECK(out==saved);
 cur[0]=std::numeric_limits<float>::quiet_NaN();CHECK(!FractionalAligner::align(&prev,cur,&next,0,out));CHECK(out==saved);
 std::cout<<"PASS: delay tracking, dominance gating, outlier rejection, expiry, signed fractional alignment and missing-block safety\n";
}
void gccPhatRegression(){
 using namespace srv;
 GccPhat estimator;Samples local{},reference{};
 std::mt19937 rng(1234);std::uniform_real_distribution<float> noise(-.5f,.5f);
 for(auto& v:reference)v=noise(rng);
 for(int delay:{-117,-25,0,37,119}){
  for(int i=0;i<blockSize;++i){int j=i-delay;local[i]=(j>=0&&j<blockSize?-.6f*reference[j]:0.f)+.12f*noise(rng);}
  auto r=estimator.estimate(local,reference,150);CHECK(r.valid);CHECK(std::abs(r.delaySamples-delay)<.3f);
 }
 // Fractional delay using linear interpolation: check approximate, not exact, sub-sample recovery.
 for(int i=0;i<blockSize;++i)local[i]=i>=21?.7f*reference[i-20]+.3f*reference[i-21]:0.f;
 auto frac=estimator.estimate(local,reference,150);CHECK(frac.valid);CHECK(std::abs(frac.delaySamples-20.3f)<.35f);
 for(auto& v:local)v=noise(rng);CHECK(!estimator.estimate(local,reference,150).valid);
 local.fill(0);CHECK(!estimator.estimate(local,reference,150).valid);
 local.fill(.2f);CHECK(!estimator.estimate(local,reference,150).valid);
 local[0]=std::numeric_limits<float>::quiet_NaN();CHECK(!estimator.estimate(local,reference,150).valid);
 for(int i=0;i<blockSize;++i){reference[i]=std::sin(i*2.f*3.14159265359f/16.f);local[i]=std::sin((i-32)*2.f*3.14159265359f/16.f);}
 CHECK(!estimator.estimate(local,reference,150).valid);
 CHECK(!estimator.estimate(local,reference,240).valid);
 std::cout<<"PASS: GCC-PHAT signed delays, polarity, noise, fractional estimate and ambiguous-input rejection\n";
}
void timelineRegression(){
 using namespace srv;
 ReferenceTimeline q; Samples out{};
 auto frame=[](std::uint32_t seq,std::int64_t time,float value){ReferenceTimeline::Frame f{seq,time,{}};f.samples.fill(value);return f;};
 CHECK(q.insert(frame(12,30000,.3f)));CHECK(q.insert(frame(10,10000,.1f)));CHECK(q.insert(frame(11,20000,.2f)));
 CHECK(!q.insert(frame(11,20001,.4f)));CHECK(!q.insert(frame(15,20000,.4f)));
 CHECK(q.take(10000,out)&&out[0]==.1f);CHECK(!q.take(10000,out));CHECK(!q.insert(frame(10,40000,.8f)));
 CHECK(q.take(20000,out)&&out[0]==.2f);CHECK(q.take(30000,out)&&out[0]==.3f);
 CHECK(!q.take(40000,out));CHECK(!q.insert(frame(13,40000,.4f))); // missed deadline
 CHECK(q.insert(frame(15,50000,.5f)));CHECK(q.take(50000,out)&&out[0]==.5f); // sequence gap (e.g. heartbeat)
 CHECK(!q.take(60000,out)); // consumed frames cannot be replayed
 CHECK(q.insert(frame(16,75000,.7f)));CHECK(!q.take(70000,out));CHECK(q.take(80000,out)&&out[0]==.7f); // half-open boundary
 ReferenceTimeline full;for(std::uint32_t i=0;i<ReferenceTimeline::capacity;i++)CHECK(full.insert(frame(i+2,20000+10000*i,.2f)));
 CHECK(!full.insert(frame(90,500000,.9f)));CHECK(full.insert(frame(1,10000,.1f)));CHECK(full.take(10000,out)&&out[0]==.1f);
 CHECK(full.take(20000,out)&&out[0]==.2f);CHECK(!full.take(19999,out));
 std::cout<<"PASS: bounded reference timeline, reorder, duplicate, late packet, single consumption and overflow\n";
}
void referenceGapRegression(){
 using namespace srv;
 FilterConfig cfg;cfg.taps=32;cfg.maxReferences=1;cfg.referenceHoldBlocks=10;
 auto f=makeFilter("nlms",cfg);Samples local{},remote{},out{};
 std::mt19937 rng(77);std::uniform_real_distribution<float> noise(-.5f,.5f);
 Reference ref{42,&remote};
 auto fill=[&]{for(int i=0;i<blockSize;++i){remote[i]=noise(rng);local[i]=.25f*remote[i];}};
 auto ratio=[&]{double a=0,b=0;for(int i=0;i<blockSize;++i){a+=out[i]*out[i];b+=local[i]*local[i];}return a/b;};
 for(int i=0;i<200;++i){fill();f->process(local,std::span(&ref,1),out);}CHECK(ratio()<.03);
 // A missing frame is forwarded untouched; do not replay a previous reference.
 for(int i=0;i<3;++i){fill();f->process(local,{},out);CHECK(out==local);}
 // Resume during double-talk (adaptation prohibited). A retained filter can still cancel.
 for(int i=0;i<blockSize;++i){remote[i]=noise(rng);local[i]=.25f*remote[i]+.30f;}
 f->process(local,std::span(&ref,1),out);double residual=0,original=0;for(int i=200;i<blockSize;++i){residual+=(out[i]-.30f)*(out[i]-.30f);original+=(local[i]-.30f)*(local[i]-.30f);}
 // The gain gate may reduce cancellation when the desired voice dominates.
 CHECK(residual<original*.85);
 // Long gaps expire the cached coefficients: no stale subtraction on a new acoustic path.
 for(unsigned i=0;i<=cfg.referenceHoldBlocks;++i){f->process(local,{},out);CHECK(out==local);}
 f->process(local,std::span(&ref,1),out);CHECK(out==local);
 // Absent references must not monopolize capacity when a new peer joins.
 for(int i=0;i<200;++i){fill();f->process(local,std::span(&ref,1),out);}
 Reference replacement{43,&remote};
 for(int i=0;i<200;++i){fill();f->process(local,std::span(&replacement,1),out);}CHECK(ratio()<.03);
 f->reset();f->process(local,{},out);CHECK(out==local);
 std::cout<<"PASS: short reference gap retention, stale history exclusion, expiry and capacity replacement\n";
}
}
int main(){try{alignmentRegression();gccPhatRegression();timelineRegression();referenceGapRegression();using namespace srv;auto p=makeFilter("nlms");Samples x{},y{},ref{};x.fill(.2f);p->process(x,{},y);CHECK(x==y);auto bypass=makeFilter("passthrough");Reference r{1,&ref};bypass->process(x,std::span(&r,1),y);CHECK(x==y);
 std::mt19937 rng(12);std::uniform_real_distribution<float> rand(-.5f,.5f);double before=0,after=0;for(int k=0;k<150;k++){for(int i=0;i<blockSize;i++){ref[i]=rand(rng);x[i]=ref[i]*.25f;}p->process(x,std::span(&r,1),y);if(k>100)for(int i=0;i<blockSize;i++){before+=x[i]*x[i];after+=y[i]*y[i];}}CHECK(after<before*.03);p->process(x,{},y);CHECK(x==y);std::cout<<"NLMS synthetic attenuation: "<<10*log10(before/after)<<" dB\n";
 SpscQueue<int,8> q;for(int i=0;i<7;i++)CHECK(q.push(i));CHECK(!q.push(7));int n;for(int i=0;i<7;i++){CHECK(q.pop(n));CHECK(n==i);}CHECK(!q.pop(n));std::jthread producer([&]{for(int i=0;i<100000;i++)while(!q.push(i))std::this_thread::yield();});for(int i=0;i<100000;i++){while(!q.pop(n))std::this_thread::yield();CHECK(n==i);}producer.join();
 auto code=generateRoomCode();RoomCipher a(code),b(code),wrong(generateRoomCode());auto id=randomSession();std::vector<uint8_t> data{1,2,3,4};auto bytes=a.seal(id,3,100,data);Packet packet;CHECK(b.open(bytes,100,packet));CHECK(packet.payload==data&&packet.session==id&&packet.sequence==3);CHECK(b.open(bytes,101,packet));
 // Hourly key epochs, symmetric coarse UTC admission at +/-24 epochs.
 static_assert(epochSeconds==3600 && epochTolerance==24);
 const auto rolled=a.seal(id,8,101,data);
 CHECK(b.open(rolled,100,packet));CHECK(packet.epoch==101 && packet.sequence==8);
 ReplayWindow rollover;
 CHECK(rollover.accept(3));CHECK(rollover.accept(8));CHECK(!rollover.accept(3));
 const std::uint64_t center=100000;
 const auto old=a.seal(id,4,center-epochTolerance,data);
 const auto future=a.seal(id,5,center+epochTolerance,data);
 CHECK(b.open(old,center,packet));CHECK(packet.epoch==center-epochTolerance);
 CHECK(b.open(future,center,packet));CHECK(packet.epoch==center+epochTolerance);
 CHECK(!b.open(old,center+1,packet));
 CHECK(!b.open(future,center-1,packet));
 CHECK(!wrong.open(future,center,packet));
 auto altered=future;altered[11]^=1;CHECK(!b.open(altered,center,packet));
 // Unsigned differences must not wrap at either epoch boundary.
 const auto zero=a.seal(id,6,0,data);
 const auto max=a.seal(id,7,UINT64_MAX,data);
 CHECK(b.open(zero,epochTolerance,packet));
 CHECK(b.open(max,UINT64_MAX-epochTolerance,packet));
 CHECK(!b.open(max,0,packet));CHECK(!b.open(zero,UINT64_MAX,packet));CHECK(!wrong.open(bytes,100,packet));bytes.back()^=1;CHECK(!b.open(bytes,100,packet));CHECK(a.multicastGroup()==b.multicastGroup());ReplayWindow w;CHECK(w.accept(20));CHECK(!w.accept(20));CHECK(w.accept(18));CHECK(!w.accept(18));CHECK(w.accept(100));CHECK(!w.accept(20));std::cout<<"PASS: passthrough, adaptive FIR, SPSC ordering, authenticated encryption, wrong key, tamper, epoch and replay tests\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
