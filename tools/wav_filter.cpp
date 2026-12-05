#include "dsp/VoiceFilter.hpp"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
using namespace srv;
// PCM16 mono RIFF WAV, fixed 48 kHz; skip unrelated chunks.
uint32_t get(std::istream& f,int n){uint32_t v=0;for(int i=0;i<n;i++){int c=f.get();if(c<0)throw std::runtime_error("truncated wav");v|=uint32_t(c)<<(8*i);}return v;}
void put(std::ostream& f,uint32_t v,int n){for(int i=0;i<n;i++)f.put(char(v>>(8*i)));}
std::vector<float> load(const char* path){std::ifstream f(path,std::ios::binary);char s[4];f.read(s,4);if(!f||memcmp(s,"RIFF",4))throw std::runtime_error("not RIFF");get(f,4);f.read(s,4);if(memcmp(s,"WAVE",4))throw std::runtime_error("not WAVE");bool fmt=false;while(f.read(s,4)){auto n=get(f,4);if(!memcmp(s,"fmt ",4)){if(n<16||get(f,2)!=1||get(f,2)!=1||get(f,4)!=48000)throw std::runtime_error("expected PCM16 mono 48kHz");get(f,4);get(f,2);if(get(f,2)!=16)throw std::runtime_error("expected PCM16");f.seekg(n-16+(n%2),std::ios::cur);fmt=true;}else if(!memcmp(s,"data",4)){if(!fmt||n%2||n>200000000)throw std::runtime_error("invalid WAV data");std::vector<float> x(n/2);for(auto& v:x)v=static_cast<int16_t>(get(f,2))/32768.f;return x;}else f.seekg(n+(n%2),std::ios::cur);}throw std::runtime_error("no data");}
void save(const char* path,const std::vector<float>& x){std::ofstream f(path,std::ios::binary);f.write("RIFF",4);put(f,36+x.size()*2,4);f.write("WAVEfmt ",8);put(f,16,4);put(f,1,2);put(f,1,2);put(f,48000,4);put(f,96000,4);put(f,2,2);put(f,16,2);f.write("data",4);put(f,x.size()*2,4);for(float v:x)put(f,static_cast<uint16_t>(static_cast<int16_t>(std::lrint(std::clamp(v,-1.f,0.999969f)*32768))),2);if(!f)throw std::runtime_error("write failed");}
int main(int argc,char** argv){try{if(argc<4){std::cerr<<"Usage: srv_wav local.wav reference.wav output.wav [nlms|passthrough]\n";return 2;}auto a=load(argv[1]),b=load(argv[2]);auto filter=makeFilter(argc>4?argv[4]:"nlms");std::vector<float> out(a.size());for(size_t i=0;i<a.size();i+=blockSize){Samples x{},r{},y{};for(int j=0;j<blockSize;j++){if(i+j<a.size())x[j]=a[i+j];if(i+j<b.size())r[j]=b[i+j];}Reference ref{1,&r};filter->process(x,std::span(&ref,1),y);for(int j=0;j<blockSize&&i+j<a.size();j++)out[i+j]=y[j];}save(argv[3],out);return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
