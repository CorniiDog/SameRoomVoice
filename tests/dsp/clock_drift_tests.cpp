#include "dsp/algorithms/synchronization/CaptureClock.hpp"
#include "dsp/algorithms/synchronization/DriftResampler.hpp"

#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace srv;
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
constexpr std::int64_t origin = 1000000000;

ClockObservation observation(unsigned i, double rate, int jitterUs, std::uint64_t stream = 1) {
    const auto index = static_cast<std::uint64_t>(i) * CaptureClock::observationSamples;
    return {stream, index, 1000000 + static_cast<std::int64_t>(std::llround(index*1e6/rate)) + jitterUs,
        origin + static_cast<std::int64_t>(index/blockSize)*10000};
}

void testClock() {
    CaptureClock local, remote;
    std::mt19937 generator(71);
    std::uniform_int_distribution<int> jitter(-1600, 1600);
    for (unsigned i = 0; i < 121; ++i) {
        require(local.observe(observation(i, 48002, jitter(generator))), "local observation");
        require(remote.observe(observation(i, 47998, jitter(generator))), "remote observation");
        if (i == 10) require(!local.locked(), "premature lock");
    }
    require(local.locked() && remote.locked(), "clock estimates did not lock");
    const double ppm = (remote.rateHz()/local.rateHz()-1)*1e6;
    require(std::abs(ppm - (47998.0/48002.0-1)*1e6) < 30, "relative clock estimate");
    require(!local.observe(observation(100, 48002, 0)), "reordered observation accepted");
    auto inconsistent = observation(121, 48002, 0);
    ++inconsistent.nominalUs;
    require(!local.observe(inconsistent), "inconsistent nominal grid accepted");
    std::uint64_t index = 0;
    require(local.sampleIndexAt(origin + 120000, index) && index == 5760, "sample coordinate");
    require(!local.sampleIndexAt(origin + 120001, index), "off-grid coordinate");
    require(local.observe(observation(0, 48002, 0, 2)) && !local.locked(), "stream reset");
    require(!local.observe(observation(122, 48002, 0, 1)), "old stream rollback");
    std::cout << "estimated relative drift ppm: " << ppm << '\n';
}

double signal(double sample) {
    return 0.4*std::sin(sample*0.031) + 0.25*std::sin(sample*0.19) +
        0.12*std::sin(sample*0.61);
}
Samples source(std::uint64_t start) {
    Samples block{};
    for (int i = 0; i < blockSize; ++i) block[i] = static_cast<float>(signal(start+i));
    return block;
}

void testResampling(double ratio) {
    DriftResampler resampler;
    constexpr unsigned blocks = 6000; // 60 seconds, not a wall-clock wait
    constexpr std::uint64_t start = 4*blockSize;
    std::uint64_t next = 0;
    require(resampler.start(start, ratio), "start resampler");
    double corrected = 0, baseline = 0;
    for (unsigned block = 0; block < blocks; ++block) {
        const double expected = start + static_cast<double>(block)*blockSize*ratio;
        while (next <= expected + 3*blockSize) {
            resampler.insert(next, source(next));
            next += blockSize;
        }
        Samples out{};
        require(resampler.process(ratio, out), "unexpected resampling gap");
        for (int i = 0; i < blockSize; ++i) {
            const double truth = signal(expected+i*ratio);
            const double a = out[i]-truth;
            const double b = signal(start+static_cast<double>(block)*blockSize+i)-truth;
            corrected += a*a;
            baseline += b*b;
        }
    }
    const double improvement = 10*std::log10(baseline/corrected);
    require(improvement > 35, "drift compensation did not reduce sample error");
    require(std::abs(resampler.position()-(start+blocks*blockSize*ratio)) < 0.01, "phase accumulated incorrectly");
    std::cout << "60-second resampling error reduction, ratio " << ratio << ": " << improvement << " dB\n";
}

// End-to-end rate estimation and phase advancement use distinct physical
// clocks and source-local monotonic epochs, with jitter and missing anchors.
void testEstimatedPhase() {
    CaptureClock local, peer;
    constexpr double localRate = 48004, peerRate = 47996;
    for (unsigned i = 0; i < 120; ++i) {
        const int jitter = static_cast<int>((i*7919)%1001)-500;
        auto a = observation(i, localRate, jitter);
        auto b = observation(i, peerRate, -jitter);
        b.observedUs += 500000000;
        local.observe(a);
        if (i % 7 != 2) peer.observe(b);
    }
    require(local.locked() && peer.locked(), "estimated phase clocks did not lock");
    const double ratio = peer.rateHz()/local.rateHz();
    const double ideal = peerRate/localRate;
    require(std::abs(ratio-ideal)*1e6 < 20, "estimated rate mismatch");
    DriftResampler r;
    constexpr std::uint64_t start = 4*blockSize;
    require(r.start(start, ratio), "estimated ratio start");
    constexpr unsigned blocks = 6000;
    std::uint64_t next = 0;
    Samples out{};
    for (unsigned i = 0; i < blocks; ++i) {
        while (next <= r.position()+3*blockSize) {
            r.insert(next, source(next));
            next += blockSize;
        }
        require(r.process(ratio, out), "estimated phase output missing");
    }
    const double target = start + blocks*blockSize*ideal;
    const double baselineError = std::abs(start+blocks*blockSize-target);
    const double correctedError = std::abs(r.position()-target);
    require(correctedError < baselineError*0.12, "estimated rate did not reduce drift");
    std::cout << "60-second estimated phase error: " << correctedError
              << " samples (uncorrected " << baselineError << ")\n";
}

void testGap() {
    DriftResampler r;
    require(r.insert(0, source(0)) && r.insert(480, source(480)), "insert frames");
    require(!r.insert(480, source(480)), "duplicate frame");
    require(r.start(480, 1.0), "start");
    Samples out{};
    require(r.process(1.0, out), "integer identity");
    require(out == source(480), "identity altered samples");
    out.fill(0.75f);
    require(!r.process(1.0, out) && out[0] == 0.75f, "missing block changed output");
    require(r.position() == 1440, "phase must advance over gap");
    require(r.insert(1920, source(1920)) && r.insert(1440, source(1440)), "out of order insert");
    require(r.process(1.0, out) && out == source(1440), "gap recovery");
    require(!r.start(480, 1.5), "invalid ratio");
    r.reset();
    require(!r.active(), "reset");
}
}

int main() {
    try {
        testClock();
        testResampling(47998.0/48002.0);
        testResampling(48006.0/47994.0);
        testEstimatedPhase();
        testGap();
        std::cout << "PASS: clock estimation, continuous phase, bounded gaps and resets\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
