#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>

namespace dundastrip {
constexpr int spectrumSize=384;
using Spectrum=std::array<float,spectrumSize>;
enum ScopeMode { scopeOff, scopeIn, scopeOut };

// Single audio writer, single message-thread reader. Full buffers drop new
// frames instead of blocking. Only one index exchange is needed per block.
class Analyzer {
public:
    static constexpr int size=8192;
    using Bin=std::complex<float>;
    Analyzer() {
        constexpr double tau=6.2831853071795864769;
        for (int i=0;i<size;++i) {
            double phase=tau*i/size;
            window[i]=float(.5-.5*std::cos(phase));
            if (i<size/2) roots[i]=Bin(float(std::cos(phase)),float(-std::sin(phase)));
        }
    }
    int beginBlock() {
        writing=request.load(std::memory_order_relaxed);
        space=capacity-(cursor-read.load(std::memory_order_acquire));
        return space?writing:scopeOff;
    }
    void push(double l,double r) {
        if (!space) return;
        fifo[cursor++%capacity]={float(l),float(r),writing};
        --space;
    }
    void endBlock() { published.store(cursor,std::memory_order_release); }

    // Called from VST3 message handling, never from process().
    bool poll(int mode,double sampleRate,Spectrum& out) {
        if (request.exchange(mode,std::memory_order_relaxed)!=mode || rate!=sampleRate) {
            rate=sampleRate;
            history.fill({});
            position=0;
            read.store(published.load(std::memory_order_acquire),std::memory_order_release);
            return false;
        }
        if (!mode) return false;
        auto start=read.load(std::memory_order_relaxed);
        auto end=published.load(std::memory_order_acquire);
        bool received=false;
        while (start!=end) {
            const auto& f=fifo[start++%capacity];
            if (f.mode!=mode) continue;
            history[position]=Bin(f.l,f.r);
            position=(position+1)%size;
            received=true;
        }
        read.store(end,std::memory_order_release);
        if (!received) return false;
        transform();
        // For packed real L and R, the sum of the two conjugate-bin
        // powers is twice the sum of the individual channel powers.
        // Scale to 0 dB for a full-scale, bin-centred sine on both sides.
        auto power=[&](int k) {
            return (std::norm(data[k])+std::norm(data[size-k]))*(4.f/(size*size));
        };
        for (int i=0;i<spectrumSize;++i) {
            const double center=20*std::pow(1000.,i/double(spectrumSize-1));
            const double k=center*size/rate;
            if (k>=size/2 || k<1) { out[i]=-96; continue; }
            int j=int(k);
            double p=power(j)*(1-(k-j))+power(j+1)*(k-j);
            // Retain narrow peaks when many bins share one log-frequency point.
            for (int b=int(std::ceil(k*.991));b<=std::min(size/2,int(k*1.009));++b)
                p=std::max(p,double(power(b)));
            out[i]=float(10*std::log10(std::max(1.e-10,p)));
        }
        return true;
    }
private:
    void transform() {
        int rev=0;
        for (int i=0;i<size;++i) {
            data[rev]=history[(position+i)%size]*window[i];
            int bit=size/2;
            while (bit && (rev&bit)) { rev^=bit; bit>>=1; }
            rev|=bit;
        }
        for (int span=2;span<=size;span*=2)
            for (int start=0;start<size;start+=span)
                for (int i=0;i<span/2;++i) {
                    auto a=data[start+i], b=data[start+i+span/2]*roots[i*(size/span)];
                    data[start+i]=a+b;
                    data[start+i+span/2]=a-b;
                }
    }
    struct Frame { float l,r; int mode; };
    static constexpr uint32_t capacity=16384;
    std::array<Frame,capacity> fifo{};
    std::atomic<uint32_t> published{0},read{0};
    std::atomic<int> request{scopeOff};
    uint32_t cursor=0,space=0;
    int writing=scopeOff,position=0;
    double rate=0;
    std::array<Bin,size> history{},data{};
    std::array<Bin,size/2> roots{};
    std::array<float,size> window{};
};
} // namespace dundastrip
