#include "PcmRoundTripCheck.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
using namespace srv::probe;
void require(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
int main() {
    try {
        std::vector<double> signal(3*rate);
        std::uint32_t state = 0x6ac21e53;
        double a = 0;
        for (auto& x : signal) {
            state ^= state<<13; state ^= state>>17; state ^= state<<5;
            a = .97*a + .03*(static_cast<double>(state)/2147483648.0-1.0);
            x = .8*a;
        }
        for (int offset = 0; offset < 8; ++offset) {
            std::vector<double> got(100+offset, 0);
            got.insert(got.end(), signal.begin(), signal.end());
            const auto m = match(signal, got, rate, rate+80, rate+120);
            require(valid(m) && m.offset == rate+100+offset && m.correlation > .999999,
                    "sub-grid offset failed");
        }
        auto gap = signal;
        gap.insert(gap.begin()+rate+span/2, 530, 0.0);
        require(!valid(match(signal, gap, rate, rate-600, rate+600)), "530-frame in-window gap accepted");
        auto dropped = signal;
        dropped.erase(dropped.begin()+rate+span/2, dropped.begin()+rate+span/2+530);
        require(!valid(match(signal, dropped, rate, rate-600, rate+600)), "530-frame deletion accepted");
        auto quiet = signal;
        for (auto& x : quiet) x *= .5;
        require(!valid(match(signal, quiet, rate, rate-10, rate+10)), "half gain accepted");
        std::vector<double> silence(signal.size(), 0);
        require(!valid(match(signal, silence, rate, rate-10, rate+10)), "silence accepted");
        require(continuous(100, rate+100) && !continuous(100, rate+1100), "continuity threshold changed");
        std::cout << "PASS: all eight offsets, inserted/deleted frames, gain, silence and continuity\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
