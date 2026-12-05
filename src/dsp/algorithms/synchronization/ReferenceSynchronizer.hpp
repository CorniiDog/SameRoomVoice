#pragma once

#include "dsp/algorithms/synchronization/DelayTracker.hpp"
#include "dsp/algorithms/synchronization/FractionalAligner.hpp"
#include "network/ReferenceTimeline.hpp"

#include <cmath>

namespace srv {

// One instance per authenticated peer session. The estimator sees unshifted
// audio, while the cancellation filter receives the selected coordinates.
// Leaving a short causal residual gives NLMS room to model the direct path.
class ReferenceSynchronizer {
public:
    struct Result {
        bool available = false;
        bool coordinatesChanged = false;
    };

    static float meanSquare(const Samples& samples) noexcept {
        float sum = 0.f;
        for (const float sample : samples) sum += sample * sample;
        return sum / blockSize;
    }

    Result process(GccPhat& estimator, const Samples& local,
                   const ReferenceTimeline::Frame& current,
                   const ReferenceTimeline::Frame* next,
                   float competingEnergy, Samples& output) noexcept {
        const bool contiguous = havePrevious_ && follows(previous_, current);
        bool changed = false;
        if (havePrevious_ && !contiguous) {
            changed = reset();
        }

        const auto localEnergy = meanSquare(local);
        const auto referenceEnergy = meanSquare(current.samples);
        GccPhat::Estimate estimate{};
        if (referenceEnergy > 1e-6f && referenceEnergy > 1.6f * localEnergy &&
            competingEnergy < .65f * referenceEnergy) {
            estimate = estimator.estimate(local, current.samples, 150);
        }
        const auto tracked = tracker_.observe(estimate, localEnergy, referenceEnergy, competingEnergy);
        const float proposed = tracked.locked ? tracked.delaySamples - causalMarginSamples : 0.f;
        if (tracked.locked != aligned_ ||
            (tracked.locked && std::abs(proposed - appliedDelay_) > retuneSamples)) {
            appliedDelay_ = proposed;
            aligned_ = tracked.locked;
            changed = true;
        }

        const auto* before = contiguous ? &previous_.samples : nullptr;
        const auto* after = next && follows(current, *next) ? &next->samples : nullptr;
        const bool available = FractionalAligner::align(before, current.samples, after,
                                                        appliedDelay_, output);
        previous_ = current;
        havePrevious_ = true;
        return {available, changed};
    }

    // A gap is an unknown reference, not repeated or fabricated speech.
    // Reset delay state and coordinates; the caller invalidates learned FIR
    // coefficients if the sample coordinate system changes.
    bool missing() noexcept { return reset(); }

    float appliedDelaySamples() const noexcept { return appliedDelay_; }
    bool locked() const noexcept { return aligned_; }

private:
    static constexpr float causalMarginSamples = 24.f;
    static constexpr float retuneSamples = 4.f;

    static bool follows(const ReferenceTimeline::Frame& a,
                        const ReferenceTimeline::Frame& b) noexcept {
        return a.timeUs >= 0 && b.timeUs > a.timeUs &&
               b.timeUs - a.timeUs == 10000 && b.sequence > a.sequence;
    }

    bool reset() noexcept {
        const bool changed = aligned_ || appliedDelay_ != 0.f;
        tracker_.reset();
        appliedDelay_ = 0.f;
        aligned_ = false;
        havePrevious_ = false;
        return changed;
    }

    DelayTracker tracker_;
    ReferenceTimeline::Frame previous_{};
    bool havePrevious_ = false;
    bool aligned_ = false;
    float appliedDelay_ = 0.f;
};

} // namespace srv
