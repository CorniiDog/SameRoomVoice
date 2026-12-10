#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace srv::probe {
inline constexpr int rate = 48000, span = rate / 5;
struct Match { int offset = -1; double correlation = -1, gain = 0; };
inline Match score(const std::vector<double>& expected, const std::vector<double>& got,
                   int start, int pos, int stride) {
    double aa = 0, bb = 0, ab = 0;
    for (int j = 0; j < span; j += stride) {
        const double a = expected[start+j], b = got[pos+j];
        aa += a*a; bb += b*b; ab += a*b;
    }
    if (!(aa > 0 && bb > 1e-12) || !std::isfinite(aa) || !std::isfinite(bb) || !std::isfinite(ab))
        return {};
    return {pos, ab/std::sqrt(aa*bb), std::sqrt(bb/aa)};
}
inline Match match(const std::vector<double>& expected, const std::vector<double>& got,
                   int start, int lower, int upper) {
    if (start < 0 || start + span > static_cast<int>(expected.size())) return {};
    lower = std::max(0, lower);
    upper = std::min(upper, static_cast<int>(got.size())-span);
    Match sparse;
    // Evaluate every candidate offset, not just every eighth sample.
    for (int pos = lower; pos <= upper; ++pos) {
        const auto m = score(expected, got, start, pos, 12);
        if (m.correlation > sparse.correlation) sparse = m;
    }
    if (sparse.offset < 0) return {};
    Match best;
    // Acceptance uses all 9,600 samples, not the decimated search score.
    for (int pos = std::max(lower, sparse.offset-8); pos <= std::min(upper, sparse.offset+8); ++pos) {
        const auto m = score(expected, got, start, pos, 1);
        if (m.correlation > best.correlation) best = m;
    }
    return best;
}
inline bool valid(const Match& m) {
    return m.offset >= 0 && m.correlation >= .90 && m.gain >= .70 && m.gain <= 1.30;
}
inline bool continuous(int previous, int current) {
    return std::abs(current-previous-rate) <= rate/50;
}
} // namespace srv::probe
