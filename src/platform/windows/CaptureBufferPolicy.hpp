#pragma once
#include <cstdint>

namespace srv {
// Qt 6.8.3's Windows QWindowsAudioSource passes durationForBytes()
// (microseconds) directly as WASAPI REFERENCE_TIME (100 ns units).
// Its render backend already multiplies by ten. Compensate only for the
// source backend version we have verified; do not carry this workaround
// unconditionally into newer Qt releases or other operating systems.
constexpr std::int64_t captureBufferRequest(std::int64_t desiredBytes,
                                             bool windows, int qtVersion) {
    constexpr int affectedVersion = (6 << 16) | (8 << 8) | 3;
    return windows && qtVersion == affectedVersion ? desiredBytes * 10 : desiredBytes;
}
} // namespace srv
