#include "PcmRing.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <deque>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testBitExactAndSilence() {
    srv::driver::PcmRing<8> ring;
    const std::array<int32_t, 5> input{INT32_MIN, -123456789, 0, 123456789, INT32_MAX};
    std::array<int32_t, 8> output{};
    const auto written = ring.write(input.data(), input.size());
    require(written.retained == input.size() && written.discarded == 0, "write");
    require(ring.read(output.data(), output.size()) == input.size(), "underflow count");
    for (size_t i = 0; i < output.size(); ++i) {
        require(output[i] == (i < input.size() ? input[i] : 0), "bit exact PCM / silence");
    }
    require(ring.queued() == 0, "empty after read");
}

void testOverflowAndReset() {
    srv::driver::PcmRing<4> ring;
    const int32_t first[]{1, 2, 3};
    const int32_t second[]{4, 5, 6, 7, 8, 9};
    ring.write(first, 3);
    const auto result = ring.write(second, 6);
    require(result.retained == 4 && result.discarded == 5, "overflow accounting");
    int32_t output[4]{};
    require(ring.read(output, 4) == 4, "overflow retained count");
    for (int i = 0; i < 4; ++i) {
        require(output[i] == i + 6, "retain newest PCM");
    }
    ring.write(first, 3);
    ring.reset();
    require(ring.read(output, 4) == 0, "reset count");
    for (auto sample : output) {
        require(sample == 0, "reset silence");
    }
}

void testRandomizedAgainstQueue() {
    constexpr size_t capacity = 31;
    srv::driver::PcmRing<capacity> ring;
    std::deque<int32_t> expected;
    std::mt19937 rng(9241);
    std::array<int32_t, 80> block{};
    for (int step = 0; step < 20000; ++step) {
        const size_t count = rng() % block.size();
        if (rng() % 2 == 0) {
            for (size_t i = 0; i < count; ++i) {
                block[i] = static_cast<int32_t>(rng());
                expected.push_back(block[i]);
            }
            size_t discarded = 0;
            while (expected.size() > capacity) {
                expected.pop_front();
                ++discarded;
            }
            const auto result = ring.write(block.data(), count);
            require(result.discarded == discarded, "random overflow count");
        } else {
            const auto available = std::min(count, expected.size());
            require(ring.read(block.data(), count) == available, "random read count");
            for (size_t i = 0; i < count; ++i) {
                const auto sample = expected.empty() ? 0 : expected.front();
                require(block[i] == sample, "random sample order");
                if (!expected.empty()) expected.pop_front();
            }
        }
        require(ring.queued() == expected.size(), "bounded occupancy");
    }
}
} // namespace

int main() {
    try {
        testBitExactAndSilence();
        testOverflowAndReset();
        testRandomizedAgainstQueue();
        std::cout << "PASS: PCM32 bit-exact transport, underflow silence, bounded overflow, reset, 20000 randomized operations\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
