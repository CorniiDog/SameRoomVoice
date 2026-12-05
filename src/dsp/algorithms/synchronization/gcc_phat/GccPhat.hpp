#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>
#include <span>

namespace srv {
// Positive delay means local[n] follows reference[n-delay]. No allocations.
// Correlation cannot identify which speaker produced a common signal.
class GccPhat {
public:
    static constexpr int fftSize = 1024;
    static constexpr int maxSamples = fftSize/2;
    struct Estimate {
        bool valid = false;
        float delaySamples = 0;
        float peak = 0;
        float peakRatio = 0;
        float correlation = 0;
    };
    Estimate estimate(std::span<const float> local, std::span<const float> reference,
                      int maxLag) noexcept {
        if (local.size()!=reference.size() || local.size()<64 || local.size()>maxSamples ||
            maxLag<2 || maxLag>=static_cast<int>(local.size()/2)) return {};
        const int n=static_cast<int>(local.size());
        float ma=0,mb=0;
        for(int i=0;i<n;++i){if(!std::isfinite(local[i])||!std::isfinite(reference[i]))return {};ma+=local[i];mb+=reference[i];}
        ma/=static_cast<float>(n);mb/=static_cast<float>(n);
        a_.fill({});b_.fill({});float ea=0,eb=0;
        for(int i=0;i<n;++i){float a=local[i]-ma,b=reference[i]-mb;ea+=a*a;eb+=b*b;a_[i]=a;b_[i]=b;}
        if(!std::isfinite(ea)||!std::isfinite(eb)||ea/n<1e-8f||eb/n<1e-8f)return {};
        fft(a_,false);fft(b_,false);
        float maxMagnitude=0;
        for(int i=0;i<fftSize;++i){a_[i]*=std::conj(b_[i]);maxMagnitude=std::max(maxMagnitude,std::abs(a_[i]));}
        if(!std::isfinite(maxMagnitude)||maxMagnitude<=0)return {};
        // Reject narrowband signals: repeated cycles do not provide a unique delay.
        float spectralPower=0,spectralPowerSquared=0;
        for(const auto& z:a_){float m=std::abs(z)/maxMagnitude;float p=m*m;spectralPower+=p;spectralPowerSquared+=p*p;}
        if(spectralPower*spectralPower<12.f*spectralPowerSquared)return {};
        const float floor=maxMagnitude*1e-6f;
        for(auto& z:a_){const float m=std::abs(z);z=m>floor?z/m:Complex{};}
        fft(a_,true);
        auto value=[this](int lag){return std::abs(a_[(lag+fftSize)%fftSize].real());};
        int best=0;float peak=0;
        for(int lag=-maxLag;lag<=maxLag;++lag){float v=value(lag);if(v>peak){peak=v;best=lag;}}
        float second=0;
        for(int lag=-maxLag;lag<=maxLag;++lag)if(std::abs(lag-best)>3)second=std::max(second,value(lag));
        float xy=0,xx=0,yy=0;
        for(int i=std::max(0,best);i<std::min(n,n+best);++i){float a=local[i]-ma,b=reference[i-best]-mb;xy+=a*b;xx+=a*a;yy+=b*b;}
        const float corr=(xx>0&&yy>0)?std::abs(xy)/std::sqrt(xx*yy):0;
        Estimate result{false,static_cast<float>(best),peak,peak/std::max(second,1e-8f),corr};
        if(std::abs(best)==maxLag || peak<0.12f || result.peakRatio<1.5f || corr<0.45f || !std::isfinite(corr))return result;
        const float left=value(best-1),right=value(best+1),den=left-2*peak+right;
        if(den<-1e-8f)result.delaySamples+=std::clamp(0.5f*(left-right)/den,-0.5f,0.5f);
        result.valid=true;return result;
    }
private:
    using Complex=std::complex<float>;
    using Buffer=std::array<Complex,fftSize>;
    Buffer a_{},b_{};
    static void fft(Buffer& x,bool inverse) noexcept {
        for(int i=1,j=0;i<fftSize;++i){int bit=fftSize>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(x[i],x[j]);}
        for(int len=2;len<=fftSize;len*=2){const float angle=(inverse?2.f:-2.f)*std::numbers::pi_v<float>/static_cast<float>(len);const Complex root(std::cos(angle),std::sin(angle));
            for(int i=0;i<fftSize;i+=len){Complex w(1,0);for(int j=0;j<len/2;++j){const auto u=x[i+j],v=x[i+j+len/2]*w;x[i+j]=u+v;x[i+j+len/2]=u-v;w*=root;}}}
        if(inverse)for(auto& z:x)z/=static_cast<float>(fftSize);
    }
};
}
