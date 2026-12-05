#include "dsp/algorithms/synchronization/ReferenceSynchronizer.hpp"

#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace srv;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void testStreamingDelay(int delay) {
    GccPhat estimator;
    ReferenceSynchronizer sync;
    std::mt19937 rng(427);
    std::uniform_real_distribution<float> distribution(-.7f,.7f);
    std::vector<float> signal(12*blockSize);
    for (auto& sample : signal) sample = distribution(rng);

    auto frame = [&](int index) {
        ReferenceTimeline::Frame result{static_cast<std::uint32_t>(2*index),
                                        1000000+10000*index, {}};
        for (int i=0;i<blockSize;++i) result.samples[i] = signal[index*blockSize+i];
        return result;
    };
    Samples local{}, aligned{};
    bool changed = false;
    for (int block=1;block<9;++block) {
        auto current = frame(block);
        auto next = frame(block+1);
        for (int i=0;i<blockSize;++i)
            local[i] = .3f*signal[block*blockSize+i-delay];
        auto result = sync.process(estimator,local,current,&next,0.f,aligned);
        changed |= result.coordinatesChanged;
        require(result.available,"continuous frame should align");
    }
    require(changed && sync.locked(),"delay tracker did not lock");
    require(std::abs(sync.appliedDelaySamples()-(delay-24))<1.f,"incorrect alignment coordinates");

    auto current = frame(9);
    auto next = frame(10);
    for (int i=0;i<blockSize;++i) local[i]=.3f*signal[9*blockSize+i-delay];
    auto result = sync.process(estimator,local,current,delay<0?nullptr:&next,0.f,aligned);
    if (delay<0) require(!result.available,"negative shift must not invent future samples");
    else require(result.available,"positive shift uses previous frame");
    require(sync.missing() && !sync.locked(),"missing frame must invalidate shifted coefficients");
    current = frame(10);
    result = sync.process(estimator,local,current,nullptr,100.f,aligned);
    require(result.available && !sync.locked() && aligned==current.samples,"unlocked fallback");
}

void testLookahead() {
    ReferenceTimeline timeline;
    ReferenceTimeline::Frame a{2,1000000,{}}, b{4,1010000,{}}, out{};
    a.samples.fill(.25f);
    b.samples.fill(.5f);
    require(timeline.insert(b) && timeline.insert(a),"reordered insert");
    require(timeline.takeFrame(a.timeUs,out) && out.sequence==a.sequence,"consume current");
    require(timeline.nextContiguous(out,b) && b.samples[0]==.5f,"peek exact next");
    require(timeline.takeFrame(1010000,out) && out.sequence==4,"peek must not consume");
    require(!timeline.takeFrame(1010000,out),"no duplicate consumption");
}
} // namespace

int main() {
    try {
        testLookahead();
        testStreamingDelay(96);
        testStreamingDelay(-72);
        std::cout << "PASS: streaming delay tracking, signed alignment, lookahead and gap invalidation\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
