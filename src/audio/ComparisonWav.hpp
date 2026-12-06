#pragma once

#include "dsp/VoiceFilter.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace srv {

// Canonical little-endian stereo PCM16 WAV: left = raw, right = cleaned.
// Both channels come from the exact same captured block.
class ComparisonWav {
public:
    static constexpr unsigned maxBlocks = 6000; // 60 seconds
    static constexpr unsigned bytesPerBlock = blockSize * 4;
    using Block = std::array<std::uint8_t, bytesPerBlock>;
    using Header = std::array<std::uint8_t, 44>;

    static Block encode(const Samples& raw, const Samples& cleaned) noexcept {
        Block bytes{};
        for (int i = 0; i < blockSize; ++i) {
            put16(bytes, 4 * i, quantize(raw[i]));
            put16(bytes, 4 * i + 2, quantize(cleaned[i]));
        }
        return bytes;
    }

    static Header header(unsigned blocks) noexcept {
        Header bytes{};
        const auto size = std::min(blocks, maxBlocks) * bytesPerBlock;
        tag(bytes, 0, "RIFF");
        put32(bytes, 4, size + 36);
        tag(bytes, 8, "WAVE");
        tag(bytes, 12, "fmt ");
        put32(bytes, 16, 16);
        put16(bytes, 20, 1);
        put16(bytes, 22, 2);
        put32(bytes, 24, sampleRate);
        put32(bytes, 28, sampleRate * 4);
        put16(bytes, 32, 4);
        put16(bytes, 34, 16);
        tag(bytes, 36, "data");
        put32(bytes, 40, size);
        return bytes;
    }
private:
    static std::uint16_t quantize(float value) noexcept {
        if (!std::isfinite(value)) return 0;
        const auto sample = std::clamp(value, -1.f, 1.f);
        const auto scaled = std::clamp(std::lround(sample * 32768.f), -32768L, 32767L);
        return static_cast<std::uint16_t>(static_cast<std::int16_t>(scaled));
    }
    template<class Buffer>
    static void put16(Buffer& b, unsigned p, std::uint16_t v) noexcept {
        b[p] = static_cast<std::uint8_t>(v);
        b[p+1] = static_cast<std::uint8_t>(v >> 8);
    }
    template<class Buffer>
    static void put32(Buffer& b, unsigned p, std::uint32_t v) noexcept {
        put16(b, p, static_cast<std::uint16_t>(v));
        put16(b, p+2, static_cast<std::uint16_t>(v >> 16));
    }
    static void tag(Header& b, unsigned p, const char* text) noexcept {
        for (unsigned i = 0; i < 4; ++i) b[p+i] = static_cast<std::uint8_t>(text[i]);
    }
};
} // namespace srv
