#pragma once

#ifndef SRV_WDK_BUILD
#include <stddef.h>
#include <stdint.h>
#endif

namespace srv::driver {

// The kernel translation unit already includes the WDK definitions. Avoid
// mixing user-mode CRT headers with the kernel CRT supplied by the WDK.
#ifdef SRV_WDK_BUILD
using PcmSize = SIZE_T;
using PcmSample = LONG;
#else
using PcmSize = size_t;
using PcmSample = int32_t;
#endif
static_assert(sizeof(PcmSample) == 4);


// Mono signed PCM32, 48 kHz. Caller serializes access, including reset.
// The WaveRT adapter must use nonpaged storage and appropriate synchronization.
// No allocation, floating point, operating system calls or exceptions.
template <PcmSize Capacity>
class PcmRing {
    static_assert(Capacity > 0);

public:
    struct WriteResult {
        PcmSize retained;
        PcmSize discarded;
    };

    WriteResult write(const PcmSample* source, PcmSize count) noexcept {
        if (count == 0 || source == nullptr) {
            return {0, 0};
        }
        // Prefer the newest audio when the producer gets ahead of capture.
        const PcmSize retained = count < Capacity ? count : Capacity;
        const PcmSize skipped = count - retained;
        const PcmSize free = Capacity - size_;
        const PcmSize evicted = retained > free ? retained - free : 0;
        readIndex_ = (readIndex_ + evicted) % Capacity;
        size_ -= evicted;
        source += skipped;
        for (PcmSize i = 0; i < retained; ++i) {
            samples_[(readIndex_ + size_) % Capacity] = source[i];
            ++size_;
        }
        return {retained, skipped + evicted};
    }

    // A capture period is always filled; silence replaces unavailable samples.
    // Return the number of original PCM samples delivered, not the period size.
    PcmSize read(PcmSample* destination, PcmSize count) noexcept {
        if (destination == nullptr || count == 0) {
            return 0;
        }
        const PcmSize available = count < size_ ? count : size_;
        for (PcmSize i = 0; i < available; ++i) {
            destination[i] = samples_[readIndex_];
            readIndex_ = (readIndex_ + 1) % Capacity;
        }
        size_ -= available;
        for (PcmSize i = available; i < count; ++i) {
            destination[i] = 0;
        }
        return available;
    }

    // Clear stored microphone data on stop, stream replacement or device reset.
    void reset() noexcept {
        for (PcmSize i = 0; i < Capacity; ++i) {
            samples_[i] = 0;
        }
        readIndex_ = 0;
        size_ = 0;
    }

    PcmSize queued() const noexcept { return size_; }
    static constexpr PcmSize capacity() noexcept { return Capacity; }

private:
    PcmSample samples_[Capacity]{};
    PcmSize readIndex_ = 0;
    PcmSize size_ = 0;
};

} // namespace srv::driver
