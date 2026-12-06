#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>

namespace srv {

struct ClockExchange {
    std::int64_t t1 = 0, t2 = 0, t3 = 0, t4 = 0;
};

// All timestamps are monotonic microseconds in their respective local domains.
// Never set the OS clock. Fit local = anchorLocal + scale*(remote-anchorRemote).
class PeerClock {
public:
    static constexpr std::int64_t maxStamp = 1LL << 50;
    static constexpr std::int64_t expiryUs = 5000000;
    static constexpr double maxRttUs = 100000;
    static constexpr double usableRttUs = 20000;

    static bool validStamp(std::int64_t value) noexcept {
        return value > 0 && value <= maxStamp;
    }

    bool observe(const ClockExchange& x) noexcept {
        if (!validStamp(x.t1) || !validStamp(x.t2) || !validStamp(x.t3) ||
            !validStamp(x.t4) || x.t4 < x.t1 || x.t3 < x.t2 ||
            x.t1 <= lastProbe_) return false;
        const auto elapsed = x.t4-x.t1;
        const auto processing = x.t3-x.t2;
        if (elapsed > 200000 || processing > 100000 || processing > elapsed) return false;
        const auto rtt = static_cast<double>(elapsed-processing);
        if (rtt > maxRttUs) return false;

        if (lastUpdate_ && x.t4-lastUpdate_ > expiryUs) reset();
        lastProbe_ = x.t1;
        // A congested exchange is valid but cannot establish or refresh a
        // usable timing model. Keep room membership independent of this gate.
        if (rtt > usableRttUs) return true;
        lastUpdate_ = x.t4;
        const Point point{(static_cast<double>(x.t2)+x.t3)*0.5,
                          (static_cast<double>(x.t1)+x.t4)*0.5, rtt};
        history_[next_] = point;
        next_ = (next_+1)%history_.size();
        count_ = std::min(count_+1, history_.size());
        fit(point);
        return true;
    }

    bool ready(std::int64_t now) const noexcept {
        return initialized_ && now >= lastUpdate_ && now-lastUpdate_ <= expiryUs;
    }
    double scale() const noexcept { return scale_; }
    double rttUs() const noexcept { return rttUs_; }
    double uncertaintyUs() const noexcept { return rttUs_*0.5; }

    double toLocal(double remote) const noexcept {
        return anchorLocal_ + scale_*(remote-anchorRemote_);
    }
    double toRemote(double local) const noexcept {
        return anchorRemote_ + (local-anchorLocal_)/scale_;
    }
    void reset() noexcept { *this = PeerClock{}; }

private:
    struct Point { double remote = 0, local = 0, rtt = 0; };
    std::array<Point, 32> history_{};
    std::size_t count_ = 0, next_ = 0;
    std::int64_t lastProbe_ = 0, lastUpdate_ = 0;
    bool initialized_ = false;
    double anchorLocal_ = 0, anchorRemote_ = 0, scale_ = 1, rttUs_ = 0;

    void fit(const Point& newest) noexcept {
        const Point* best = &history_[0];
        for (std::size_t i=1; i<count_; ++i)
            if (history_[i].rtt < best->rtt) best = &history_[i];

        // Only near-minimum-delay measurements influence the model.
        // RTT/2 is an asymmetry bound, not a one-way latency measurement.
        const double limit = best->rtt + 1000;
        double sx=0, sy=0, sxx=0, sxy=0, low=0, high=0;
        unsigned n=0;
        for (std::size_t i=0; i<count_; ++i) {
            const auto& p=history_[i];
            if (p.rtt>limit) continue;
            const double x=(p.remote-best->remote)/1e6;
            const double y=(p.local-best->local)/1e6;
            sx+=x; sy+=y; sxx+=x*x; sxy+=x*y;
            low=std::min(low,x); high=std::max(high,x);
            ++n;
        }
        double fittedScale=scale_;
        const double variance=sxx-sx*sx/n;
        if (n>=5 && high-low>=8 && variance>0) {
            const double candidate=(sxy-sx*sy/n)/variance;
            if (std::isfinite(candidate) && std::abs(candidate-1)<=0.001)
                fittedScale=candidate;
        }
        const double intercept=(sy-fittedScale*sx)/n*1e6;
        const double proposed=best->local+intercept+
            fittedScale*(newest.remote-best->remote);
        if (!initialized_) {
            anchorLocal_=proposed;
            scale_=fittedScale;
            initialized_=true;
        } else {
            // No abrupt sample-coordinate changes on each one-second probe.
            const double previous=toLocal(newest.remote);
            anchorLocal_=previous+std::clamp(proposed-previous,-500.0,500.0);
            scale_+=std::clamp(fittedScale-scale_,-20e-6,20e-6);
        }
        anchorRemote_=newest.remote;
        rttUs_=best->rtt;
    }
};

} // namespace srv
