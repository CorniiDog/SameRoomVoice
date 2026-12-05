#pragma once
#include "dsp/algorithms/synchronization/gcc_phat/GccPhat.hpp"
#include <algorithm>
#include <cmath>

namespace srv {
// Call once per consecutive 10 ms frame, including frames without a measurement.
// Gating reduces false locks but does not prove speaker identity.
class DelayTracker {
public:
    static constexpr unsigned lockObservations = 3;
    static constexpr unsigned expiryBlocks = 100;
    struct State { bool locked = false; float delaySamples = 0.f; unsigned ageBlocks = 0; };

    State observe(const GccPhat::Estimate& estimate, float localEnergy,
                  float referenceEnergy, float competingEnergy = 0.f) noexcept {
        const bool eligible = estimate.valid && std::isfinite(estimate.delaySamples) &&
            std::abs(estimate.delaySamples) < 239.f &&
            std::isfinite(estimate.correlation) && estimate.correlation >= .45f &&
            std::isfinite(estimate.peakRatio) && estimate.peakRatio >= 1.5f &&
            std::isfinite(localEnergy) && localEnergy >= 0.f &&
            std::isfinite(referenceEnergy) && referenceEnergy > 1e-6f &&
            std::isfinite(competingEnergy) && competingEnergy >= 0.f &&
            referenceEnergy > 1.6f * localEnergy && competingEnergy < .65f * referenceEnergy;
        if (state_.locked) {
            if (eligible && std::abs(estimate.delaySamples-state_.delaySamples) <= 8.f) {
                // Keep phase changes small; this is not sample-rate correction.
                state_.delaySamples += std::clamp(.2f*(estimate.delaySamples-state_.delaySamples),-.5f,.5f);
                state_.ageBlocks = 0;
            } else if (++state_.ageBlocks >= expiryBlocks) {
                reset();
            }
            return state_;
        }
        if (!eligible) { candidateCount_ = 0; return state_; }
        if (!candidateCount_ || std::abs(estimate.delaySamples-candidate_) > 1.5f) {
            candidate_ = estimate.delaySamples; candidateCount_ = 1;
        } else {
            ++candidateCount_;
            candidate_ += (estimate.delaySamples-candidate_)/static_cast<float>(candidateCount_);
        }
        if (candidateCount_ >= lockObservations) {
            state_ = {true,candidate_,0}; candidateCount_ = 0;
        }
        return state_;
    }
    State state() const noexcept { return state_; }
    void reset() noexcept { state_ = {}; candidateCount_ = 0; candidate_ = 0.f; }
private:
    State state_{};
    unsigned candidateCount_ = 0;
    float candidate_ = 0.f;
};
}
