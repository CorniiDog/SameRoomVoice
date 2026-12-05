#include "dsp/VoiceFilter.hpp"
#include "dsp/SpscQueue.hpp"
#include "protocol/RoomCipher.hpp"
#include <iostream>
#include <stdexcept>
#include <random>
#include <cmath>
#include <thread>
#define CHECK(x) do{if(!(x))throw std::runtime_error("check failed: " #x);}while(0)
int main(){try{using namespace srv;auto p=makeFilter("nlms");Samples x{},y{},ref{};x.fill(.2f);p->process(x,{},y);CHECK(x==y);auto bypass=makeFilter("passthrough");Reference r{1,&ref};bypass->process(x,std::span(&r,1),y);CHECK(x==y);
 std::mt19937 rng(12);std::uniform_real_distribution<float> rand(-.5f,.5f);double before=0,after=0;for(int k=0;k<150;k++){for(int i=0;i<blockSize;i++){ref[i]=rand(rng);x[i]=ref[i]*.25f;}p->process(x,std::span(&r,1),y);if(k>100)for(int i=0;i<blockSize;i++){before+=x[i]*x[i];after+=y[i]*y[i];}}CHECK(after<before*.03);p->process(x,{},y);CHECK(x==y);std::cout<<"NLMS synthetic attenuation: "<<10*log10(before/after)<<" dB\n";
 SpscQueue<int,8> q;for(int i=0;i<7;i++)CHECK(q.push(i));CHECK(!q.push(7));int n;for(int i=0;i<7;i++){CHECK(q.pop(n));CHECK(n==i);}CHECK(!q.pop(n));std::jthread producer([&]{for(int i=0;i<100000;i++)while(!q.push(i))std::this_thread::yield();});for(int i=0;i<100000;i++){while(!q.pop(n))std::this_thread::yield();CHECK(n==i);}producer.join();
 auto code=generateRoomCode();RoomCipher a(code),b(code),wrong(generateRoomCode());auto id=randomSession();std::vector<uint8_t> data{1,2,3,4};auto bytes=a.seal(id,3,100,data);Packet packet;CHECK(b.open(bytes,100,packet));CHECK(packet.payload==data&&packet.session==id&&packet.sequence==3);CHECK(b.open(bytes,101,packet));CHECK(!b.open(bytes,102,packet));CHECK(!wrong.open(bytes,100,packet));bytes.back()^=1;CHECK(!b.open(bytes,100,packet));CHECK(a.multicastGroup()==b.multicastGroup());ReplayWindow w;CHECK(w.accept(20));CHECK(!w.accept(20));CHECK(w.accept(18));CHECK(!w.accept(18));CHECK(w.accept(100));CHECK(!w.accept(20));std::cout<<"PASS: passthrough, adaptive FIR, SPSC ordering, authenticated encryption, wrong key, tamper, epoch and replay tests\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
