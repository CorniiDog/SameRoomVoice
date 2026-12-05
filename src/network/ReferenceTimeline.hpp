#pragma once
#include "dsp/VoiceFilter.hpp"
#include <array>
#include <cstdint>
#include <cstddef>
#include <limits>

namespace srv {
// Single-consumer bounded per-session audio timeline. Packet sequences include
// heartbeats; gaps are legal. A session changes before its sequence wraps.
class ReferenceTimeline {
public:
    static constexpr std::size_t capacity = 24;
    static constexpr std::int64_t halfWindowUs = 5000;
    struct Frame { std::uint32_t sequence; std::int64_t timeUs; Samples samples; };

    bool insert(const Frame& frame) noexcept {
        if (frame.timeUs < 0 || frame.timeUs > maxTime ||
            (consumed_ && frame.sequence <= lastSequence_) ||
            (advanced_ && frame.timeUs < closedBefore_)) return false;
        Slot* free = nullptr;
        Slot* newest = nullptr;
        for (auto& slot : slots_) {
            if (!slot.used) { if (!free) free = &slot; continue; }
            if (slot.frame.sequence == frame.sequence || slot.frame.timeUs == frame.timeUs) return false;
            if (!newest || slot.frame.timeUs > newest->frame.timeUs) newest = &slot;
        }
        // Keep the earliest pending frames on overflow; they have the nearest deadlines.
        if (!free) {
            if (!newest || frame.timeUs >= newest->frame.timeUs) return false;
            free = newest;
        }
        free->frame = frame;
        free->used = true;
        return true;
    }

    // Consume at most one frame in [target-5ms, target+5ms). A missed slot
    // is closed too: late packets cannot be reused on the next local block.
    bool take(std::int64_t targetUs, Samples& out) noexcept {
        Frame frame{};
        if (!takeFrame(targetUs, frame)) return false;
        out = frame.samples;
        return true;
    }

    bool takeFrame(std::int64_t targetUs, Frame& out) noexcept {
        if (targetUs < halfWindowUs || targetUs > maxTime ||
            (advanced_ && targetUs <= lastTarget_)) return false;
        const auto lower = targetUs - halfWindowUs;
        const auto upper = targetUs + halfWindowUs;
        Slot* best = nullptr;
        auto bestDistance = halfWindowUs + 1;
        for (auto& slot : slots_) {
            if (!slot.used) continue;
            const auto t = slot.frame.timeUs;
            if (t < lower || (consumed_ && slot.frame.sequence <= lastSequence_)) {
                slot.used = false; continue;
            }
            if (t >= upper) continue;
            const auto distance = t >= targetUs ? t-targetUs : targetUs-t;
            if (!best || distance < bestDistance ||
                (distance == bestDistance && slot.frame.sequence < best->frame.sequence)) {
                best = &slot; bestDistance = distance;
            }
        }
        advanced_ = true;
        lastTarget_ = targetUs;
        closedBefore_ = upper;
        if (best) {
            out = best->frame;
            lastSequence_ = best->frame.sequence;
            consumed_ = true;
        }
        for (auto& slot : slots_) {
            if (slot.used && (slot.frame.timeUs < closedBefore_ ||
                (consumed_ && slot.frame.sequence <= lastSequence_))) slot.used = false;
        }
        return best != nullptr;
    }

    // Look ahead only to the immediate contiguous source block. This does
    // not consume a frame or advance the deadline; normal takeFrame still
    // decides whether it is eligible on the next local tick.
    bool nextContiguous(const Frame& current, Frame& out) const noexcept {
        if (current.timeUs > maxTime - 10000) return false;
        for (const auto& slot : slots_) {
            if (slot.used && slot.frame.timeUs == current.timeUs + 10000 &&
                slot.frame.sequence > current.sequence) {
                out = slot.frame;
                return true;
            }
        }
        return false;
    }

private:
    static constexpr auto maxTime = std::numeric_limits<std::int64_t>::max() - halfWindowUs;
    struct Slot { bool used = false; Frame frame{}; };
    std::array<Slot, capacity> slots_{};
    bool consumed_ = false, advanced_ = false;
    std::uint32_t lastSequence_ = 0;
    std::int64_t lastTarget_ = 0, closedBefore_ = 0;
};
}
