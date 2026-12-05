#include "audio/PcmConversion.hpp"

#include <cmath>
#include <iostream>
#include <limits>

int main() {
    using srv::floatToPcm32;
    const bool valid =
        floatToPcm32(0.f) == 0 &&
        floatToPcm32(1.f) == INT32_MAX &&
        floatToPcm32(-1.f) == INT32_MIN &&
        floatToPcm32(2.f) == INT32_MAX &&
        floatToPcm32(-2.f) == INT32_MIN &&
        floatToPcm32(.5f) == 1073741824 &&
        floatToPcm32(-.5f) == -1073741824 &&
        floatToPcm32(1.f / 2147483648.f) == 1 &&
        floatToPcm32(std::nextafter(1.f, 0.f)) == 2147483520 &&
        floatToPcm32(std::numeric_limits<float>::quiet_NaN()) == 0 &&
        floatToPcm32(std::numeric_limits<float>::infinity()) == 0;
    if (!valid) {
        std::cerr << "PCM32 conversion regression failed\n";
        return 1;
    }
    std::cout << "PASS: PCM32 scale, saturation, low-level signal and nonfinite input\n";
    return 0;
}
