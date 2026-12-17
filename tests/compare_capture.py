"""Use the verified local v2.5.5 Git object to measure the old/new converters on synthetic input."""
import subprocess,tempfile,pathlib
ROOT=pathlib.Path(__file__).resolve().parents[1]
old=subprocess.check_output(['git','show','f80411d7af38d82d8cf1653b9c3d04c0c295963e:audio/src/process_loopback.cpp'],cwd=ROOT).decode()
old=old[old.index('void ProcessLoopbackSession::Feed('):old.index('bool ProcessLoopbackSession::Pump(')]
prefix=r'''
#include "shared/capture_pcm.h"
#include "audio/src/ring_buffer.h"
#include <vector>
#include <chrono>
#include <cstdio>
#include <cassert>
using BYTE=uint8_t;
using UINT32=unsigned;
using la::SpscRing;
struct ProcessLoopbackSession {
    int rate_=48000,bits_=16;
    double phase_=0,previousSample_=0;
    std::vector<int16_t> pcm_;
    void Feed(const BYTE*,UINT32,SpscRing&);
};
'''
bench=r'''
int main(){
    for(int rate:{48000,44100,96000}){
        for(int freq:{1000,18000,30000}) {
            if(rate!=96000&&freq!=1000)continue;
            std::array<std::vector<double>,2> timings;
            double rms[2]{};
            for(int repeat=0;repeat<5;++repeat)for(int variant=0;variant<=1;++variant){
                const bool newer=(variant+repeat)%2;
                ProcessLoopbackSession oldPcm;
                oldPcm.rate_=rate;
                la::CapturePcm newPcm;
                assert(newPcm.configure(rate,16));
                SpscRing ring(1u<<17);
                const int frames=rate/100;
                std::vector<int16_t> input;
                for(int i=0;i<frames;++i){
                    const auto x=static_cast<int16_t>(std::lround(24000*std::sin(2.0*3.14159265358979323846*freq*i/rate)));
                    input.push_back(x);input.push_back(x);
                }
                int16_t buf[480];
                double sum=0;
                const int count=freq==1000?5000:200;
                auto start=std::chrono::steady_clock::now();
                for(int j=0;j<count;++j){
                    auto p=reinterpret_cast<const BYTE*>(input.data());
                    if(newer)newPcm.feed(p,frames,[&](auto data,size_t n){ring.write(data,n);});
                    else oldPcm.Feed(p,frames,ring);
                    size_t n=ring.read(buf,480);
                    if(j>0){
                        assert(n==480);
                        for(int k=0;k<480;++k)sum+=double(buf[k])*buf[k];
                    }
                }
                double elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
                timings[newer].push_back(elapsed/count);
                rms[newer]=std::sqrt(sum/(count-1)/480);
            }
            for(auto& values:timings)std::sort(values.begin(),values.end());
            std::printf("%d Hz input %d Hz signal: RMS old %.3f -> %.3f; median us per 10 ms old %.2f -> %.2f\n",rate,freq,rms[0],rms[1],timings[0][2],timings[1][2]);
        }
    }
}'''
with tempfile.TemporaryDirectory() as d:
    cpp=pathlib.Path(d)/"compare.cpp"
    test=pathlib.Path(d)/"compare"
    cpp.write_text(prefix+old+bench)
    subprocess.run(['g++','-std=c++17','-O2','-I',str(ROOT),str(cpp),'-o',str(test)],check=True)
    subprocess.run([str(test)],check=True)
