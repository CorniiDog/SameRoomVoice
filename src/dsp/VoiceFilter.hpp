#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>
namespace srv {
inline constexpr int sampleRate = 48000;
inline constexpr int blockSize = 480;
using Samples = std::array<float, blockSize>;
struct Reference { std::uint64_t id; const Samples* samples; };
struct FilterConfig { unsigned taps=512; float step=0.35f; float dominance=1.6f; unsigned maxReferences=8; };
class IVoiceFilter {
public:
    virtual ~IVoiceFilter()=default;
    virtual void process(const Samples& local, std::span<const Reference> references, Samples& out) noexcept=0;
    virtual void reset() noexcept=0;
    virtual std::string_view name() const noexcept=0;
    virtual unsigned latencySamples() const noexcept=0;
};
std::unique_ptr<IVoiceFilter> makeFilter(std::string_view name, FilterConfig config={});
// A bounded single-producer/single-consumer queue; usable capacity N-1.
}
