#pragma once
#include "dsp/VoiceFilter.hpp"
#include <cmath>

namespace srv {
// Align reference to local time: y[n] = reference[n-delaySamples].
// Caller must provide contiguous neighboring blocks from the same peer/session,
// or nullptr for a gap. Negative delays require future reference samples.
class FractionalAligner {
public:
    static bool align(const Samples* previous, const Samples& current, const Samples* next,
                      float delaySamples, Samples& output) noexcept {
        if (!std::isfinite(delaySamples) || std::abs(delaySamples) >= 239.f) return false;
        Samples result{};
        auto sample = [&](int i, float& v) noexcept {
            if (i < 0) { if (!previous || i < -blockSize) return false; v=(*previous)[i+blockSize]; }
            else if (i >= blockSize) { if (!next || i >= 2*blockSize) return false; v=(*next)[i-blockSize]; }
            else v=current[i];
            return std::isfinite(v);
        };
        // Split the signed shift once, avoiding loss of fractional precision
        // when adding the shift to larger sample indices.
        const float shift=-delaySamples;
        const int whole=static_cast<int>(std::floor(shift));
        const float f=shift-static_cast<float>(whole);
        const float w0=-f*(f-1.f)*(f-2.f)/6.f;
        const float w1=(f+1.f)*(f-1.f)*(f-2.f)/2.f;
        const float w2=-(f+1.f)*f*(f-2.f)/2.f;
        const float w3=(f+1.f)*f*(f-1.f)/6.f;
        for(int n=0;n<blockSize;++n){
            const int i=n+whole;
            if(f==0.f){if(!sample(i,result[n]))return false;continue;}
            float a,b,c,d;
            if(!sample(i-1,a)||!sample(i,b)||!sample(i+1,c)||!sample(i+2,d))return false;
            result[n]=w0*a+w1*b+w2*c+w3*d;
            if(!std::isfinite(result[n]))return false;
        }
        output=result; // All-or-nothing; never return partially aligned samples.
        return true;
    }
};
}
