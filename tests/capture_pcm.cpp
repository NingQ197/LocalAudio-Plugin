// Standalone C++17 regression, no WASAPI, account or real microphone required.
#include "../shared/capture_pcm.h"
#include "../audio/src/ring_buffer.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <vector>

using Bytes=std::vector<uint8_t>;
using Audio=std::vector<int16_t>;
constexpr double pi=3.14159265358979323846;
static void put(Bytes& pcm,int value,int bits) {
    const uint32_t raw=static_cast<uint32_t>(value)<<(bits-16);
    for(int b=0;b<bits;b+=8)pcm.push_back(static_cast<uint8_t>(raw>>b));
}
static Bytes tone(int rate,int bits,int hz,bool invert=false) {
    Bytes data;
    for(int i=0;i<rate;++i){
        const int value=static_cast<int>(std::lround(24000*std::sin(2*pi*hz*i/rate)));
        put(data,value,bits);put(data,invert?-value:value,bits);
    }
    return data;
}
static Audio convert(const Bytes& raw,int rate,int bits,bool split) {
    la::CapturePcm converter;
    assert(converter.configure(rate,bits));
    Audio out;
    const size_t stride=bits/4,n=raw.size()/stride;
    const size_t chunks[]={1,2,5,9,441,480,959,960,2049,127,3};
    for(size_t index=0,i=0;index<n;++i){
        const size_t count=std::min(n-index,split?chunks[i%std::size(chunks)]:n);
        converter.feed(raw.data()+stride*index,count,[&](auto p,size_t size){
            assert(size<=1024);out.insert(out.end(),p,p+size);
        });
        index+=count;
    }
    return out;
}
static double rms(const Audio& s){
    double sum=0;
    for(size_t i=480;i<s.size();++i)sum+=double(s[i])*s[i];
    return std::sqrt(sum/(s.size()-480));
}
int main(){
    la::CapturePcm converter;
    assert(!converter.configure(0,16)&&!converter.configure(48000,12));
    for(int rate:{44100,48000,96000})for(int bits:{16,24,32}){
        auto data=tone(rate,bits,1000);
        auto a=convert(data,rate,bits,true);
        assert(a.size()==48000);
        assert(a==convert(data,rate,bits,false));
        assert(std::abs(rms(a)-24000/std::sqrt(2.0))<5);
        assert(rms(convert(tone(rate,bits,1000,true),rate,bits,true))==0);
        assert(converter.configure(rate,bits));
        converter.feed(data.data(),100,[](auto,size_t){});
        converter.reset();
        size_t silent=0;
        converter.feed(nullptr,rate,[&](auto p,size_t n){
            for(size_t i=0;i<n;++i)assert(p[i]==0);
            silent+=n;
        });
        assert(silent==48000);
    }
    Bytes extremes;
    for(int bits:{16,24,32}){
        extremes.clear();
        for(int v:{-32768,32767,-1,0,1}){put(extremes,v,bits);put(extremes,v,bits);}
        assert(convert(extremes,48000,bits,true)==Audio({-32768,32767,-1,0,1}));
    }
    const auto pass=rms(convert(tone(96000,24,18000),96000,24,true));
    const auto stop=rms(convert(tone(96000,24,30000),96000,24,true));
    assert(pass>16800&&pass<17100);
    assert(stop<pass*0.001);
    std::printf("PASS 9 formats / packet splits / reset / silence / polarity / clipping; 96k RMS: 18k %.2f, 30k alias %.2f\n",pass,stop);
    la::SpscRing ring(1u<<17);
    assert(converter.configure(48000,16));
    const auto data=tone(48000,16,1000);
    converter.feed(data.data(),480,[&](auto p,size_t n){assert(ring.write(p,n)==n);});
    int16_t chunk[480];
    assert(ring.read(chunk,480)==480&&ring.available()==0);
    for(int rate:{44100,48000,96000}){
        const auto pcm=tone(rate,16,1000);
        assert(converter.configure(rate,16));
        long long sum=0;
        const auto start=std::chrono::steady_clock::now();
        for(int n=0;n<20;++n)for(int block=0;block<100;++block){
            converter.feed(pcm.data()+4*block*(rate/100),rate/100,[&](auto p,size_t size){
                assert(size==480);sum+=p[150];
            });
        }
        const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/2000;
        std::printf("%d Hz: %.2f microseconds / 10 ms, checksum %lld\n",rate,us,sum);
    }
}
