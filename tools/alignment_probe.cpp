#include "dsp/algorithms/synchronization/DelayTracker.hpp"
#include "dsp/VoiceFilter.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <vector>

namespace {
// Read the canonical PCM16 mono WAV files produced by tools/speech_test.py.
// Reject other formats rather than silently interpreting their headers as audio.
std::uint32_t le(const unsigned char* p, int n) {
    std::uint32_t value=0;
    for(int i=0;i<n;++i) value|=std::uint32_t(p[i])<<(8*i);
    return value;
}
std::vector<float> load(const char* path) {
    std::ifstream in(path,std::ios::binary);
    unsigned char h[44]{};
    if(!in.read(reinterpret_cast<char*>(h),sizeof h) ||
       std::memcmp(h,"RIFF",4) || std::memcmp(h+8,"WAVEfmt ",8) ||
       le(h+16,4)!=16 || le(h+20,2)!=1 || le(h+22,2)!=1 ||
       le(h+24,4)!=48000 || le(h+32,2)!=2 || le(h+34,2)!=16 ||
       std::memcmp(h+36,"data",4)) throw std::runtime_error("Expected canonical 48 kHz mono PCM16 WAV");
    auto bytes=le(h+40,4);
    if(bytes%2 || bytes>200000000) throw std::runtime_error("Invalid WAV data length");
    std::vector<float> out(bytes/2);
    for(auto& value:out){unsigned char b[2]{};if(!in.read(reinterpret_cast<char*>(b),2))throw std::runtime_error("Truncated WAV");value=static_cast<std::int16_t>(le(b,2))/32768.f;}
    return out;
}
struct Counts {unsigned frames=0, gated=0, locked=0, within2=0;};
}

int main(int argc,char** argv) {
    try {
        if(argc!=5){std::cerr<<"Usage: srv_alignment_probe mixed.wav reference.wav local_clean.wav peer_clean.wav\n";return 2;}
        const auto local=load(argv[1]), reference=load(argv[2]), clean=load(argv[3]), peer=load(argv[4]);
        if(local.size()!=reference.size()||local.size()!=clean.size()||local.size()!=peer.size())throw std::runtime_error("WAV lengths differ");
        srv::GccPhat gcc; srv::DelayTracker tracker;
        Counts counts[3]{};
        for(std::size_t i=0;i+srv::blockSize<=local.size();i+=srv::blockSize){
            const std::span a(local.data()+i,srv::blockSize), b(reference.data()+i,srv::blockSize);
            float ea=0,eb=0,ec=0,ep=0;
            for(int j=0;j<srv::blockSize;++j){ea+=a[j]*a[j];eb+=b[j]*b[j];ec+=clean[i+j]*clean[i+j];ep+=peer[i+j]*peer[i+j];}
            ea/=srv::blockSize;eb/=srv::blockSize;ec/=srv::blockSize;ep/=srv::blockSize;
            const auto estimate=gcc.estimate(a,b,150);
            const auto state=tracker.observe(estimate,ea,eb);
            const int region=ep>1e-5f&&ec<1e-8f?0:ep>1e-5f&&ec>1e-5f?1:ec>1e-5f&&ep<1e-8f?2:-1;
            if(region<0)continue;
            auto& c=counts[region];++c.frames;
            if(estimate.valid&&eb>1.6f*ea)++c.gated;
            if(state.locked){++c.locked;if(std::abs(state.delaySamples-96.f)<2.f)++c.within2;}
        }
        // The 96-sample direct path is specific to the generated speech fixture.
        std::cout<<"region,frames,gated_estimates,locked,locked_within_2_samples_of_96\n";
        const char* names[]={"peer_only","overlap","local_only"};
        for(int i=0;i<3;++i){const auto& c=counts[i];std::cout<<names[i]<<','<<c.frames<<','<<c.gated<<','<<c.locked<<','<<c.within2<<'\n';}
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
