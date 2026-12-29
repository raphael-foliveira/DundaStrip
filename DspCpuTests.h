#pragma once
#include "Dsp.h"

namespace dundastrip {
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

// Compare against an always-wet instance. The output clipper is disabled
// but still delays the old dry/wet samples until its history turns over.
template<class Check>
void testDryDriveWake(Check check)
{
    Fir fir;
    fir.prepare();
    for(int os:{0,1,2,3,4}) for(int mode:{Tanh,BiasedTanh,Cubic,SoftDrive,HardDrive})
    for(bool emphasis:{false,true}) for(int channels:{1,2}) {
        const bool zero=os==4;
        Chain dry{},warm{};
        auto v=defaults;
        v[driveOn]=1; v[clipOn]=0;
        v[liveOS]=zero?0:os/3.;
        v[amount]=.9; v[makeup]=.61;
        v[character]=specs[character].norm(mode);
        v[emphasisGain]=emphasis?.83:.5;
        Pair history[latency]{};
        for(int i=0;i<1024;++i) {
            if(i==0 || i==300 || i==768) {
                if(i==300) v[amount]=.73;
                v[mix]=i<768?0:1;
                dry.s.update(v,48000);
                v[mix]=1;
                warm.s.update(v,48000);
            }
            const double amp=i<300?.015:i<430?0:i<650?1.3:.4;
            Pair x{amp*std::sin(.37*i),amp*std::cos(.11*i)};
            const auto delayed=zero?x:history[i%latency];
            history[i%latency]=x;
            Peaks a{},b{};
            auto y=dry.run(x,channels,fir,a,zero);
            auto expected=warm.run(x,channels,fir,b,zero);
            if(i<768) {
                check(a.saturation==0,"dry mix light stays off");
                for(int c=0;c<channels;++c)
                    check(y[c]==delayed[c]*dry.s.trim,"dry mix retains exact delay and trim");
            } else if(i>=768+(zero?0:shaperDelay))
                check(y==expected && a.saturation==b.saturation,"Drive wakes with warm FIR and match");
        }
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
