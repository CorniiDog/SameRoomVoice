#pragma once

#include <stddef.h>
#include <stdint.h>

namespace srv::driver {

// Mono signed PCM32, 48 kHz. Caller serializes access, including reset.
// The WaveRT adapter must use nonpaged storage and appropriate synchronization.
// No allocation, floating point, operating system calls or exceptions.
template <size_t Capacity>
class PcmRing {
    static_assert(Capacity > 0);

public:
    struct WriteResult {
        size_t retained;
        size_t discarded;
    };

    WriteResult write(const int32_t* source, size_t count) noexcept {
        if (count == 0 || source == nullptr) {
            return {0, 0};
        }
        // Prefer the newest audio when the producer gets ahead of capture.
        const size_t retained = count < Capacity ? count : Capacity;
        const size_t skipped = count - retained;
        const size_t free = Capacity - size_;
        const size_t evicted = retained > free ? retained - free : 0;
        readIndex_ = (readIndex_ + evicted) % Capacity;
        size_ -= evicted;
        source += skipped;
        for (size_t i = 0; i < retained; ++i) {
            samples_[(readIndex_ + size_) % Capacity] = source[i];
            ++size_;
        }
        return {retained, skipped + evicted};
    }

    // A capture period is always filled; silence replaces unavailable samples.
    // Return the number of original PCM samples delivered, not the period size.
    size_t read(int32_t* destination, size_t count) noexcept {
        if (destination == nullptr || count == 0) {
            return 0;
        }
        const size_t available = count < size_ ? count : size_;
        for (size_t i = 0; i < available; ++i) {
            destination[i] = samples_[readIndex_];
            readIndex_ = (readIndex_ + 1) % Capacity;
        }
        size_ -= available;
        for (size_t i = available; i < count; ++i) {
            destination[i] = 0;
        }
        return available;
    }

    // Clear stored microphone data on stop, stream replacement or device reset.
    void reset() noexcept {
        for (size_t i = 0; i < Capacity; ++i) {
            samples_[i] = 0;
        }
        readIndex_ = 0;
        size_ = 0;
    }

    size_t queued() const noexcept { return size_; }
    static constexpr size_t capacity() noexcept { return Capacity; }

private:
    int32_t samples_[Capacity]{};
    size_t readIndex_ = 0;
    size_t size_ = 0;
};

} // namespace srv::driver
