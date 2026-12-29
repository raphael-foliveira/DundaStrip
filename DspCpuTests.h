#pragma once
#include "Dsp.h"

namespace dundastrip {
template<class Check>
void testDriveResampling(Check check)
{
    Fir fir;
    fir.prepare();
    for(int os:{1,2,3}) for(int delay:{shaperDelay,sharedDelay}) {
        const auto* kernel=fir.coefficients(os,delay);
        const int factor=1<<os, taps=delay*factor+1;
        double input[21]{}, phases[8]{};
        MatchResampler ref;
        std::array<double,2*maxTaps> wet{};
        for(int i=0;i<2*taps;++i) {
            wet[i]=std::cos(.39*i);
            ref.history[i]={std::sin(.72*i),.5*wet[i]+.27};
        }
        for(int i=0;i<=delay;++i) input[i]=std::cos(.93*i);
        if (os==1) drivePhases<2>(input,kernel,delay,phases);
        if (os==2) drivePhases<4>(input,kernel,delay,phases);
        if (os==3) drivePhases<8>(input,kernel,delay,phases);
        for(int p=0;p<factor;++p) {
            double sum=0;
            for(int i=p;i<taps;i+=factor) sum+=input[i/factor]*kernel[i];
            check(phases[p]==sum,"Drive interpolation matches scalar phase order");
        }
        for(int head=0;head<taps;++head) {
            double correction=0;
            Pair result{};
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<taps;++i) result[ch]+=ref.history[head+i][ch]*kernel[i];
            for(int i=0;i<taps;++i) correction+=wet[head+i]*kernel[i];
            check(ref.decimate(wet.data()+head,head,taps,kernel)==correction &&
                  ref.result==result,"Drive and both matching references retain exact sums");
        }
    }
}

template<class Check>
void testCachedSettings(Check check)
{
    Settings cached;
    auto v=defaults;
    const auto checkBiquad=[&](const Biquad& a,const Biquad& b,const char* label) {
        check(a.b0==b.b0 && a.b1==b.b1 && a.b2==b.b2 && a.a1==b.a1 && a.a2==b.a2,label);
    };
    for (int i=0;i<32;++i) {
        const double sr=i<28?48000:96000;
        const bool offline=i>=26;
        if (i==1) v[band(0,1)]=1;
        if (i==2) v[band(0,1,db)]=.85;
        if (i==4) v[eqModeA]=1;
        if (i==5) v[consoleBand(0,1)+consoleGain]=.85;
        if (i==7) v[hpSlope]=1;
        if (i==8) { v[driveOn]=1; v[character]=specs[character].norm(SoftDrive); }
        if (i==10) v[emphasisGain]=.75;
        if (i==11) v[character]=specs[character].norm(BiasedTanh);
        if (i==12) v[amount]=.68;
        if (i==14) v[liveOS]=1;
        if (i==16) v[emphasisOn]=0;
        if (i==17) { v[gateHP]=.6; v[gateLP]=.3; }
        if (i==19) v[gateOn]=1;
        if (i==21) { v[compMode]=1; v[fetInput]=.8; }
        if (i==23) { v[routing]=.65; v[gateSlot]=.5; }
        if (i==25) { v[eqModeA]=0; v[band(0,1,db)]=.5; }
        if (i==30) { v[driveOn]=v[gateOn]=0; }
        if (i==31) { v[driveOn]=v[gateOn]=1; }
        v[output]=.5+.25*i/32;
        cached.update(v,sr,offline);
        Settings fresh;
        fresh.update(v,sr,offline);
        check(cached.order==fresh.order && cached.hasFilters==fresh.hasFilters,"cached order and filter flags");
        for(int n=0;n<Settings::sectionCount;++n)
            checkBiquad(cached.sections[n],fresh.sections[n],"cached EQ coefficients match a fresh build");
        if(cached.on[Gate]) {
            checkBiquad(cached.keyHP,fresh.keyHP,"cached gate HP");
            checkBiquad(cached.keyLP,fresh.keyLP,"cached gate LP");
            check(cached.rise==fresh.rise && cached.fall==fresh.fall && cached.holdSamples==fresh.holdSamples,"cached gate timings");
        }
        if(cached.emphasize) {
            checkBiquad(cached.preShelf,fresh.preShelf,"cached pre shelf");
            checkBiquad(cached.postShelf,fresh.postShelf,"cached post shelf");
        }
        if(cached.on[Drive] && cached.mode!=Tanh) {
            checkBiquad(cached.match.highPass,fresh.match.highPass,"cached Drive weighting");
            checkBiquad(cached.match.shelf,fresh.match.shelf,"cached Drive shelf");
            if(cached.emphasize) checkBiquad(cached.match.pre,fresh.match.pre,"cached Drive reference emphasis");
        }
        check(cached.compressor.attackRate==fresh.compressor.attackRate &&
              cached.compressor.releaseRate==fresh.compressor.releaseRate &&
              cached.compressor.input==fresh.compressor.input && cached.out==fresh.out,"cached compressor and gain");
    }
}

template<class Check>
void testIdleFir(Check check)
{
    Fir fir;
    fir.prepare();
    for(int os:{1,2,3}) {
        auto v=defaults;
        v[liveOS]=os/3.;
        Settings off,on;
        on.update(v,48000);
        v[clipOn]=0;
        off.update(v,48000);
        Shaper shaper;
        Peaks meter;
        const int factor=1<<os,taps=20*factor+1;
        for(int n=0;n<140;++n)
            shaper.process(1.3*std::cos(n*.31),on,fir,true,meter);
        auto expected=shaper.delta;
        int head=shaper.head;
        for(int n=0;n<65;++n) {
            for(int p=0;p<factor;++p) {
                head=(head+taps-1)%taps;
                expected[head]=expected[head+taps]=0;
            }
            const double signal=n==2?.2:0.;
            const double out=shaper.process(signal,off,fir,true,meter);
            check(shaper.head==head && shaper.delta==expected,"bypassed FIR drains the same slots");
            if(n>=20) check(out==(n==22?.2:0.),"bypassed FIR retains the aligned dry history");
        }
    }
}
} // namespace dundastrip
