#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

namespace srv {

// Convert once at the native output boundary; avoid undefined conversions
// of NaN, infinities or +1.0 to signed integer PCM.
inline std::int32_t floatToPcm32(float sample) noexcept {
    if (!std::isfinite(sample)) {
        return 0;
    }
    if (sample >= 1.f) {
        return std::numeric_limits<std::int32_t>::max();
    }
    if (sample <= -1.f) {
        return std::numeric_limits<std::int32_t>::min();
    }
    return static_cast<std::int32_t>(std::llround(static_cast<double>(sample) * 2147483648.0));
}

} // namespace srv
