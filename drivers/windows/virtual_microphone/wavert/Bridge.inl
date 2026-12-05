// Included once in the upstream WaveRT stream translation unit.
// All operations run in nonpaged code; stream position lock precedes bridge lock.
// Single active adapter, one render stream, one capture stream. No cross-device PCM.
#include "SrvPcmRing.hpp"

namespace {
class SrvBridge {
public:
    static constexpr ULONG channels = 2;
    static constexpr ULONG frameBytes = channels * sizeof(int32_t);
    static constexpr ULONG capacitySamples = 1920 * channels;

    void initialize() noexcept {
        KeInitializeSpinLock(&lock_);
    }

    bool start(PVOID adapter, PVOID stream, bool capture) noexcept {
        KIRQL previous;
        KeAcquireSpinLock(&lock_, &previous);
        auto& endpoint = capture ? capture_ : render_;
        const bool allowed = adapter &&
            (!adapter_ || adapter_ == adapter) && (!endpoint || endpoint == stream);
        if (allowed && !endpoint) {
            adapter_ = adapter;
            endpoint = stream;
            ring_.reset();
        }
        KeReleaseSpinLock(&lock_, previous);
        return allowed;
    }

    void stop(PVOID stream) noexcept {
        KIRQL previous;
        KeAcquireSpinLock(&lock_, &previous);
        if (render_ == stream || capture_ == stream) {
            if (render_ == stream) {
                render_ = nullptr;
            }
            if (capture_ == stream) {
                capture_ = nullptr;
            }
            ring_.reset();
            if (!render_ && !capture_) {
                adapter_ = nullptr;
            }
        }
        KeReleaseSpinLock(&lock_, previous);
    }

    void discontinuity(PVOID stream) noexcept {
        KIRQL previous;
        KeAcquireSpinLock(&lock_, &previous);
        if (render_ == stream || capture_ == stream) {
            ring_.reset();
        }
        KeReleaseSpinLock(&lock_, previous);
    }

    // The caller must pass aligned nonpaged DMA memory; cap work per call.
    void render(PVOID stream, const BYTE* buffer, ULONG bytes, bool protectedContent) noexcept {
        KIRQL previous;
        KeAcquireSpinLock(&lock_, &previous);
        if (stream == render_) {
            if (protectedContent) {
                ring_.reset();
            } else if (capture_) {
                const ULONG maxBytes = capacitySamples * sizeof(int32_t);
                if (bytes > maxBytes) {
                    buffer += bytes - maxBytes;
                    bytes = maxBytes;
                }
                ring_.write(reinterpret_cast<const int32_t*>(buffer), bytes / sizeof(int32_t));
            }
        }
        KeReleaseSpinLock(&lock_, previous);
    }

    void capture(PVOID stream, BYTE* buffer, ULONG bytes) noexcept {
        // Fill in bounded chunks to avoid a large spinlock-held copy.
        while (bytes) {
            const ULONG maxBytes = 480 * frameBytes;
            const ULONG chunk = bytes < maxBytes ? bytes : maxBytes;
            KIRQL previous;
            KeAcquireSpinLock(&lock_, &previous);
            if (stream == capture_ && render_) {
                ring_.read(reinterpret_cast<int32_t*>(buffer), chunk / sizeof(int32_t));
            } else {
                RtlZeroMemory(buffer, chunk);
            }
            KeReleaseSpinLock(&lock_, previous);
            buffer += chunk;
            bytes -= chunk;
        }
    }

private:
    KSPIN_LOCK lock_{};
    PVOID adapter_ = nullptr;
    PVOID capture_ = nullptr;
    PVOID render_ = nullptr;
    srv::driver::PcmRing<capacitySamples> ring_{};
};

SrvBridge g_srvBridge{};
} // namespace

// Called from DriverEntry before any device is registered.
void SrvInitializeBridge() {
    g_srvBridge.initialize();
}
