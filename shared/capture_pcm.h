#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace la {

// WASAPI delivers interleaved little-endian integer stereo. The TS callback
// and the screen audio track both consume 48 kHz mono s16. One instance per
// capture stream: all history and phase survive arbitrary packet boundaries.
class CapturePcm {
    static constexpr unsigned kTaps = 64, kPhases = 160;
    using Kernel = std::array<float,kTaps>;

    // Windowed sinc, normalized for unit DC gain. Generate once on the
    // capture worker, never in the TS callback. Delay is < 0.73 ms.
    static Kernel filter(double cutoff, double phase)
    {
        constexpr double pi = 3.14159265358979323846;
        Kernel taps{};
        double sum = 0;
        for (unsigned i=0; i<kTaps; ++i) {
            const double x = i - (kTaps-1)*0.5 + phase;
            const double a = 2*pi*i/(kTaps-1);
            const double w = 0.42 - 0.5*std::cos(a) + 0.08*std::cos(2*a);
            const double sinc = x==0 ? cutoff : std::sin(pi*cutoff*x)/(pi*x);
            taps[i] = static_cast<float>(w*sinc);
            sum += taps[i];
        }
        for (auto& x:taps) x = static_cast<float>(x/sum);
        return taps;
    }

    static float sample(const uint8_t* data, int bytes)
    {
        if (bytes==2) {
            int16_t value;
            std::memcpy(&value,data,2);
            return value;
        }
        if (bytes==3) {
            int32_t value = data[0] | (data[1]<<8) | (data[2]<<16);
            if (value & 0x800000) value -= 0x1000000;
            return value*(1.0f/256);
        }
        int32_t value;
        std::memcpy(&value,data,4);
        return static_cast<float>(value)*(1.0f/65536);
    }

    static int16_t quantize(float x)
    {
        return static_cast<int16_t>(std::clamp(std::lround(x),-32768L,32767L));
    }

public:
    bool configure(int rate,int bits)
    {
        if ((rate!=44100 && rate!=48000 && rate!=96000) ||
            (bits!=16 && bits!=24 && bits!=32)) return false;
        reset();
        bytes_ = bits/8;
        // Rates are multiples of 300 Hz: 147/160, 160/160 and 320/160.
        step_ = static_cast<unsigned>(rate/300);
        if (rate==44100) {
            static const auto up = [] {
                std::array<Kernel,kPhases> table{};
                for (unsigned i=0; i<kPhases; ++i)
                    table[i] = filter(1.0,static_cast<double>(i)/kPhases);
                return table;
            }();
            taps_ = up.data();
        } else if (rate==96000) {
            // Decimation by two: suppress content above the output Nyquist
            // limit before dropping samples. The phase is always zero here.
            static const Kernel down = filter(0.5,0);
            taps_ = &down;
        } else {
            taps_ = nullptr;
        }
        return true;
    }

    void reset()
    {
        history_.fill(0);
        cursor_ = phase_ = 0;
    }

    // nullptr represents a silent packet. A fixed output chunk bounds the
    // capture thread's scratch memory even when Windows returns a large packet.
    template<class Sink>
    void feed(const uint8_t* data,size_t frames,Sink&& sink)
    {
        std::array<int16_t,1024> out;
        size_t used=0;
        const auto emit = [&](int16_t x) {
            out[used++] = x;
            if (used==out.size()) { sink(out.data(),used); used=0; }
        };

        for (size_t i=0; i<frames; ++i) {
            const uint8_t* p = data ? data+i*2*bytes_ : nullptr;
            if (!taps_ && bytes_==2) {
                // Default path: no filter delay, rounding change or heap work.
                int16_t stereo[2]{};
                if (p) std::memcpy(stereo,p,sizeof(stereo));
                emit(static_cast<int16_t>((int(stereo[0])+stereo[1])/2));
                continue;
            }
            const float mono = p ? (sample(p,bytes_)+sample(p+bytes_,bytes_))*0.5f : 0;
            if (!taps_) { emit(quantize(mono)); continue; }

            // Mirror the delay line so the convolution is a contiguous read.
            cursor_ = (cursor_+kTaps-1)%kTaps;
            history_[cursor_] = history_[cursor_+kTaps] = mono;
            while (phase_<kPhases) {
                const Kernel& coeff = taps_[phase_];
                // Independent partial sums avoid a 64-element dependency chain.
                float sums[4]{};
                for (unsigned k=0; k<kTaps; k+=4)
                    for (unsigned j=0; j<4; ++j)
                        sums[j] += history_[cursor_+k+j]*coeff[k+j];
                emit(quantize((sums[0]+sums[1])+(sums[2]+sums[3])));
                phase_ += step_;
            }
            phase_ -= kPhases;
        }
        if (used) sink(out.data(),used);
    }

private:
    const Kernel* taps_=nullptr;
    int bytes_=2;
    unsigned step_=kPhases, cursor_=0, phase_=0;
    std::array<float,2*kTaps> history_{};
};

} // namespace la
