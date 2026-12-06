#include "audio/ComparisonWav.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace srv;
namespace {
void check(bool condition, const char* message) {
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}
template<class B> unsigned u16(const B& b, unsigned p) {
    return b[p] | (unsigned(b[p+1]) << 8);
}
template<class B> unsigned u32(const B& b, unsigned p) {
    return u16(b,p) | (u16(b,p+2) << 16);
}
}
int main() {
    auto h = ComparisonWav::header(100);
    check(h[0]=='R' && h[8]=='W' && h[36]=='d', "WAV tags");
    check(u16(h,20)==1 && u16(h,22)==2 && u16(h,34)==16, "stereo PCM16");
    check(u32(h,24)==48000 && u32(h,28)==192000, "sample and byte rates");
    check(u32(h,40)==192000 && u32(h,4)==192036, "one second lengths");
    check(u32(ComparisonWav::header(0),40)==0, "empty recording");
    check(u32(ComparisonWav::header(999999),40)==11520000, "bounded duration");
    Samples raw{}, cleaned{};
    raw[0] = -1; cleaned[0] = 1;
    raw[1] = .5f; cleaned[1] = -.5f;
    raw[2] = std::numeric_limits<float>::quiet_NaN();
    cleaned[2] = std::numeric_limits<float>::infinity();
    auto b = ComparisonWav::encode(raw,cleaned);
    check(u16(b,0)==0x8000 && u16(b,2)==0x7fff, "saturation and channel order");
    check(u16(b,4)==0x4000 && u16(b,6)==0xc000, "signed PCM");
    check(u16(b,8)==0 && u16(b,10)==0, "nonfinite handling");
    std::cout << "Comparison WAV tests passed\n";
}
