#include "platform/windows/CaptureBufferPolicy.hpp"
#include <iostream>
#include <stdexcept>
constexpr int v(int major, int minor, int patch) {
    return (major << 16) | (minor << 8) | patch;
}
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
int main() {
    try {
        using srv::captureBufferRequest;
        constexpr int rate = 48000, bytesPerFrame = 8;
        for (int ms : {40, 100, 250, 500}) {
            const auto desired = rate * bytesPerFrame * ms / 1000;
            const auto requested = captureBufferRequest(desired, true, v(6,8,3));
            require(requested == 10 * desired, "pinned Windows Qt capture request not compensated");
            // In the affected backend, microseconds are interpreted as 100ns.
            require(requested / 10 == desired, "effective requested duration differs");
            require(captureBufferRequest(desired, false, v(6,8,3)) == desired,
                    "non-Windows request altered");
            require(captureBufferRequest(desired, true, v(6,8,4)) == desired,
                    "unverified Qt patch version altered");
            require(captureBufferRequest(desired, true, v(6,9,0)) == desired,
                    "new Qt release altered");
        }
        std::cout << "PASS: capture buffer units, pinned version scope, other platform/version unchanged\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
