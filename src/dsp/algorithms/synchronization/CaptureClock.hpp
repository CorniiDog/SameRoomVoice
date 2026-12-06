#pragma once

#include "dsp/VoiceFilter.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace srv {

// Observations are source-local monotonic time, never network arrival time.
// A stream ID changes whenever capture restarts or its nominal time grid resets.
// This is a delivery-clock estimate, not an authoritative hardware timestamp.
struct ClockObservation {
    std::uint64_t stream = 0;
    std::uint64_t sampleIndex = 0;
    std::int64_t observedUs = 0;
    std::int64_t nominalUs = 0;
};

class CaptureClock {
public:
    static constexpr std::uint64_t observationSamples = sampleRate / 2;
    static constexpr std::uint64_t maxIndex = 1ULL << 48;
    static constexpr double maxPpm = 2000.0;

    static bool valid(const ClockObservation& point) noexcept {
        return point.stream && point.sampleIndex <= maxIndex &&
            point.sampleIndex % blockSize == 0 && point.observedUs > 0 &&
            point.nominalUs > 0 &&
            point.nominalUs >= static_cast<std::int64_t>(point.sampleIndex / blockSize) * 10000;
    }

    // Return true for accepted observations. Duplicate/reordered observations
    // do not corrupt the regression. A new stream invalidates the old estimate.
    bool observe(const ClockObservation& point) noexcept {
        if (!valid(point)) return false;
        if (stream_ && point.stream < stream_) return false;
        const auto origin = point.nominalUs -
            static_cast<std::int64_t>(point.sampleIndex / blockSize) * 10000;
        if (point.stream != stream_) {
            *this = CaptureClock{};
            stream_ = point.stream;
            originUs_ = origin;
        } else if (origin != originUs_) {
            return false;
        }
        if (count_) {
            const auto& last = points_[(next_ + capacity - 1) % capacity];
            if (point.sampleIndex <= last.sampleIndex || point.observedUs <= last.observedUs)
                return false;
            if (point.sampleIndex - last.sampleIndex < observationSamples)
                return false;
            // A long capture interruption is not oscillator drift.
            const double elapsed = static_cast<double>(point.observedUs - last.observedUs);
            const double expected = static_cast<double>(point.sampleIndex - last.sampleIndex)
                * 1000000.0 / sampleRate;
            if (elapsed > 5000000.0 || std::abs(elapsed - expected) > 100000.0) {
                count_ = next_ = 0;
                locked_ = false;
                rateHz_ = sampleRate;
            }
        }
        points_[next_] = point;
        next_ = (next_ + 1) % capacity;
        if (count_ < capacity) ++count_;
        estimate();
        return true;
    }

    bool locked() const noexcept { return locked_; }
    double rateHz() const noexcept { return rateHz_; }
    std::uint64_t stream() const noexcept { return stream_; }
    std::int64_t originUs() const noexcept { return originUs_; }

    bool sampleIndexAt(std::int64_t nominalUs, std::uint64_t& index) const noexcept {
        if (!stream_ || nominalUs < originUs_) return false;
        const auto delta = nominalUs - originUs_;
        if (delta % 10000 != 0 ||
            static_cast<std::uint64_t>(delta / 10000) > maxIndex / blockSize) return false;
        index = static_cast<std::uint64_t>(delta / 10000) * blockSize;
        return true;
    }

private:
    static constexpr std::size_t capacity = 120; // about 60 seconds
    std::array<ClockObservation, capacity> points_{};
    std::size_t count_ = 0, next_ = 0;
    std::uint64_t stream_ = 0;
    std::int64_t originUs_ = 0;
    bool locked_ = false;
    double rateHz_ = sampleRate;

    void estimate() noexcept {
        const auto& first = points_[(next_ + capacity - count_) % capacity];
        const auto& last = points_[(next_ + capacity - 1) % capacity];
        if (count_ < 30 || last.observedUs - first.observedUs < 20000000) {
            locked_ = false;
            return;
        }

        // Fit elapsed delivery time (seconds) against source sample position.
        // Center coordinates to avoid subtracting large absolute timestamps.
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& p = points_[(next_ + capacity - count_ + i) % capacity];
            const double x = static_cast<double>(p.sampleIndex - first.sampleIndex) / sampleRate;
            const double y = static_cast<double>(p.observedUs - first.observedUs) / 1000000.0;
            sx += x; sy += y; sxx += x*x; sxy += x*y;
        }
        const double n = static_cast<double>(count_);
        const double variance = sxx - sx*sx/n;
        if (variance <= 0) { locked_ = false; return; }
        const double slope = (sxy - sx*sy/n) / variance;
        if (!std::isfinite(slope) || slope <= 0) { locked_ = false; return; }
        const double candidate = sampleRate / slope;
        if (std::abs(candidate / sampleRate - 1.0) * 1e6 > maxPpm) {
            locked_ = false;
            return;
        }
        const double intercept = (sy - slope*sx)/n;
        double residual = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& p = points_[(next_ + capacity - count_ + i) % capacity];
            const double x = static_cast<double>(p.sampleIndex - first.sampleIndex) / sampleRate;
            const double y = static_cast<double>(p.observedUs - first.observedUs) / 1000000.0;
            const double error = y - intercept - slope*x;
            residual += error*error;
        }
        // Reject noisy estimates rather than claiming sample-clock lock from
        // short or highly variable application delivery intervals.
        const double slopeErrorPpm = std::sqrt(residual / (n-2) / variance) * 1e6;
        if (slopeErrorPpm > 50.0 || std::sqrt(residual / n) > 0.010) {
            locked_ = false;
            return;
        }
        rateHz_ = locked_ ? 0.9*rateHz_ + 0.1*candidate : candidate;
        locked_ = true;
    }
};

} // namespace srv
