#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
namespace srv {
struct Packet { std::uint64_t session=0; std::uint32_t sequence=0; std::uint64_t epoch=0; std::vector<std::uint8_t> payload; };
std::string generateRoomCode();
std::uint64_t randomSession();
// UTC is only a coarse cryptographic admission bound, not an audio clock.
inline constexpr std::uint64_t epochSeconds = 60ULL * 60;
inline constexpr std::uint64_t epochTolerance = 24ULL * 60 * 60 / epochSeconds;
std::uint64_t currentEpoch();
class RoomCipher {
 std::array<unsigned char,32> master_{};
 std::array<unsigned char,32> key(std::uint64_t epoch) const;
public:
 explicit RoomCipher(std::string_view code);
 ~RoomCipher();
 RoomCipher(const RoomCipher&)=delete;
 RoomCipher& operator=(const RoomCipher&)=delete;
 std::vector<std::uint8_t> seal(std::uint64_t session,std::uint32_t sequence,std::uint64_t epoch,std::span<const std::uint8_t> payload) const;
 bool open(std::span<const std::uint8_t> bytes,std::uint64_t now,Packet& result) const;
 std::string multicastGroup() const;
};
class ReplayWindow {
 std::uint32_t highest_=0; std::uint64_t bitmap_=0; bool initialized_=false;
public:
 bool accept(std::uint32_t seq) noexcept;
};
}
