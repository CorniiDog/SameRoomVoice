#pragma once

#include "dsp/VoiceFilter.hpp"
#include "dsp/algorithms/synchronization/CaptureClock.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace srv {

// A bounded, sequence-independent sample store. Output phase is in the peer's
// sample domain and advances by remoteRate/localRate for every local sample.
// It must not re-anchor to the nearest packet at every block.
class DriftResampler {
public:
    static constexpr std::size_t capacity = 32;
    static constexpr double maxRelativePpm = 2.01 * CaptureClock::maxPpm;

    void reset() noexcept { *this = DriftResampler{}; }
    void stop() noexcept { active_ = false; }
    bool active() const noexcept { return active_; }
    double position() const noexcept { return position_; }

    bool insert(std::uint64_t index, const Samples& samples) noexcept {
        if (index > CaptureClock::maxIndex || index % blockSize) return false;
        if (active_ && static_cast<double>(index + blockSize + 2) < position_) return false;
        auto& slot = slots_[(index / blockSize) % capacity];
        if (slot.valid && slot.index >= index) return false;
        slot = {index, samples, true};
        return true;
    }

    bool start(std::uint64_t index, double ratio) noexcept {
        if (index > CaptureClock::maxIndex || !validRatio(ratio)) return false;
        position_ = static_cast<double>(index);
        ratio_ = ratio;
        active_ = true;
        return true;
    }

    // Missing input invalidates this entire output block, but phase advances.
    // Never repeat stale audio, jump to another packet, or fill a missing peer
    // reference with artificial samples for the cancellation filter.
    bool process(double targetRatio, Samples& output) noexcept {
        if (!active_ || !validRatio(targetRatio)) return false;
        constexpr double maxRatioStep = 10e-6; // 10 ppm per 10 ms block
        const double endRatio = ratio_ + std::clamp(targetRatio - ratio_, -maxRatioStep, maxRatioStep);
        const double slope = (endRatio - ratio_) / blockSize;
        Samples result{};
        bool available = true;
        double cursor = position_;
        for (int i = 0; i < blockSize; ++i) {
            const auto base = static_cast<std::uint64_t>(std::floor(cursor));
            const float t = static_cast<float>(cursor - static_cast<double>(base));
            float b = 0, c = 0;
            if (t < 1e-7f) {
                if (!sample(base, b)) available = false;
                result[i] = b;
            } else {
                float a = 0, d = 0;
                if (base == 0 || !sample(base-1, a) || !sample(base, b) ||
                    !sample(base+1, c) || !sample(base+2, d)) available = false;
                // Four-point Lagrange interpolation. Adequate for evaluating
                // small rate offsets; band-limited quality remains a gate.
                const float w0 = -t*(t-1)*(t-2)/6;
                const float w1 = (t+1)*(t-1)*(t-2)/2;
                const float w2 = -(t+1)*t*(t-2)/2;
                const float w3 = (t+1)*t*(t-1)/6;
                result[i] = w0*a + w1*b + w2*c + w3*d;
            }
            if (!std::isfinite(result[i])) available = false;
            cursor += ratio_ + slope * i;
        }
        position_ = cursor;
        ratio_ = endRatio;
        if (available) output = result;
        return available;
    }

    static bool validRatio(double ratio) noexcept {
        return std::isfinite(ratio) && std::abs(ratio - 1.0)*1e6 <= maxRelativePpm;
    }

private:
    struct Slot {
        std::uint64_t index = 0;
        Samples samples{};
        bool valid = false;
    };
    std::array<Slot, capacity> slots_{};
    bool active_ = false;
    double position_ = 0, ratio_ = 1;

    bool sample(std::uint64_t index, float& value) const noexcept {
        const auto start = index - index % blockSize;
        const auto& slot = slots_[(start / blockSize) % capacity];
        if (!slot.valid || slot.index != start) return false;
        value = slot.samples[index - start];
        return std::isfinite(value);
    }
};

} // namespace srv
