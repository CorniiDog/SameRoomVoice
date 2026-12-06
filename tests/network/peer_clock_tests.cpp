#include "network/PeerClock.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace srv;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

ClockExchange exchange(std::int64_t t, double scale, double offset,
                       std::int64_t forward, std::int64_t reverse) {
    auto remote = [&](double local) {
        return static_cast<std::int64_t>(std::llround((local-offset)/scale));
    };
    const auto t2=remote(t+forward);
    const auto t3=t2+100;
    return {t,t2,t3,t+forward+reverse+static_cast<std::int64_t>(std::llround(100*scale))};
}

void testOffset() {
    PeerClock clock;
    constexpr std::int64_t t=10000000;
    constexpr double offset=-900000000;
    const auto x=exchange(t,1,offset,700,700);
    require(clock.observe(x), "first probe");
    require(clock.ready(x.t4), "first offset unavailable");
    require(std::abs(clock.toLocal(x.t2)-(t+700))<1,"offset mapping");
    require(std::abs(clock.toRemote(t)-(t-offset))<1,"inverse mapping");
    require(clock.rttUs()==1400,"RTT excludes peer processing");
    require(!clock.observe(x),"duplicate accepted");
    require(!clock.ready(x.t4+PeerClock::expiryUs+1),"stale estimate");
}

void testDrift() {
    PeerClock clock;
    constexpr double scale=1.00008, offset=3000000;
    for (int i=0; i<64; ++i) {
        const auto t=10000000LL+i*1000000LL;
        const bool congested=i%7==3;
        const auto x=exchange(t,scale,offset,congested?20000:600,600);
        require(clock.observe(x),"probe failed");
        if (i>35) {
            const auto mapped=clock.toLocal(x.t2);
            require(std::abs(mapped-(t+(congested?20000:600)))<500,
                    "clock fit degraded by congestion");
        }
    }
    require(std::abs(clock.scale()-scale)<10e-6,"relative system drift");
    std::cout << "Estimated system drift: " << (clock.scale()-1)*1e6 << " ppm\n";
}

void testAsymmetryAndInvalid() {
    PeerClock clock;
    const auto x=exchange(10000000,1,2000000,300,1700);
    require(clock.observe(x),"asymmetric exchange");
    const auto error=std::abs(clock.toLocal(x.t2)-(x.t1+300));
    require(error<=clock.uncertaintyUs(),"asymmetry bound");
    require(!clock.observe({0,1,2,3}),"zero time accepted");
    require(!clock.observe({11000000,3,2,11000100}),"negative processing accepted");
    require(!clock.observe({11000000,2,100000,11000100}),"impossible RTT accepted");
    require(!clock.observe({11000000,2,3,12000000}),"expired probe accepted");
    auto congested=exchange(19000000,1,2000000,25000,25000);
    require(clock.observe(congested),"valid congested measurement");
    require(!clock.ready(congested.t4),"congested probe revived expired model");
    auto later=exchange(20000000,1,-800000000,700,700);
    require(clock.observe(later),"reacquire");
    require(std::abs(clock.toLocal(later.t2)-20000700)<1,"stale model retained");
}
}

int main() {
    try {
        testOffset();
        testDrift();
        testAsymmetryAndInvalid();
        std::cout << "PASS: independent monotonic epochs, RTT, skew, jitter and expiry\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
