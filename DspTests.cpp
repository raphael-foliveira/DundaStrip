#include "Dsp.h"
#include "Analyzer.h"
#include <memory>
#include <cstdio>
#include <cstdlib>
using namespace dundastrip;
void check(bool ok,const char* test) {
    if (!ok) { std::fprintf(stderr,"FAIL %s\n",test); std::exit(1); }
}
void testEmphasis()
{
    Engine e;
    auto v=defaults;
    v[driveOn]=1; v[clipOn]=0;
    check(v[emphasisOn]==1 && plain(emphasisGain,v[emphasisGain])==0 &&
          std::abs(plain(emphasisHz,v[emphasisHz])-3500)<1.e-8,"neutral shelf defaults");
    for (double sr:{32000.,44100.,48000.,96000.,192000.}) {
        e.prepare(sr);
        for (int os=0;os<4;++os) for (double dbs:{-24.,-18.,6.,18.,24.}) {
            v[liveOS]=os/3.;
            v[emphasisGain]=specs[emphasisGain].norm(dbs);
            v[character]=1;
            Settings s;
            s.update(v,sr);
            const double rate=sr*(1<<os);
            check(std::abs(responseDb(s.preShelf,rate,3500)-dbs/2)<1.e-7,"emphasis shelf midpoint");
            for (double f:{30.,1000.,3500.,10000.,14000.})
                check(std::abs(responseDb(s.preShelf,rate,f)+responseDb(s.postShelf,rate,f))<1.e-7,
                      "equal and opposite emphasis");
            e.reset(v);
            for (int i=0;i<500;++i) {
                auto signal=[](int t){return Pair{.002*std::sin(t*.77),-.001*std::cos(t*.23)};};
                auto out=e.process(signal(i),2);
                check(out==(i<latency?Pair{}:signal(i-latency)),"unclipped shelf path is bit-transparent");
            }
        }
    }
    // Directly bracket the shaper with two independent, opposite shelves.
    // At native rate this must match the optimized residual implementation.
    e.prepare(48000);
    v[liveOS]=0;
    for (int mode=0;mode<4;++mode) for (double dbs:{-24.,-12.,9.,24.}) {
        v[character]=mode/3.;
        v[emphasisGain]=specs[emphasisGain].norm(dbs);
        auto flat=v;
        flat[emphasisOn]=0;
        Engine ref;
        ref.prepare(48000);
        e.reset(v); ref.reset(flat);
        auto a=shelfSection(48000,3500,dbs,std::sqrt(.5),false);
        auto b=shelfSection(48000,3500,-dbs,std::sqrt(.5),false);
        FilterState before{},after{};
        double difference=0;
        for (int i=0;i<3000;++i) {
            double x=.47*std::sin(.8*i)+.21*std::cos(.05*i);
            double wet=e.process({x,0},2)[0];
            double target=after.process(ref.process({before.process(x,a),0},2)[0],b);
            check(std::abs(wet-target)<1.e-9,"matches explicit pre/post shelves");
            difference=std::max(difference,std::abs(wet-x));
        }
        check(difference>.01,"saturation active");
    }
    for (int os=0;os<4;++os) {
        v[liveOS]=os/3.; v[character]=1;
        auto power=[&](double dbs,double freq,bool enabled=true) {
            auto p=v;
            p[emphasisGain]=specs[emphasisGain].norm(dbs);
            p[emphasisHz]=specs[emphasisHz].norm(freq);
            p[emphasisOn]=enabled;
            e.reset(p);
            double sum=0;
            for (int i=0;i<2400;++i) {
                auto x=e.process({.22*std::sin(2*pi*i*7/48),0},2);
                check(x[1]==0,"emphasis channel isolation");
                if (i>=480) sum+=x[0]*x[0];
            }
            return sum;
        };
        double neutral=power(0,3500), driven=power(12,3500);
        check(driven<.6*neutral && driven<.6*power(12,15000),"high shelf drives high frequencies harder");
        check(power(12,3500,false)==neutral,"emphasis bypass matches zero gain");
        auto dry=v;
        dry[mix]=0;
        e.reset(dry);
        for (int i=0;i<500;++i)
            check(e.process({.7,-.42},2)==(i<latency?Pair{}:Pair{.7,-.42}),"dry mix excludes both shelves");
    }
    std::puts("Drive emphasis, inverse shelf, all modes and oversampling rates passed");
}
void testPassBands()
{
    for (bool below:{true,false}) {
        check(placement(99.99,below)==(below?HighPass:LowShelf),"low edge");
        check(placement(100,below)==Bell && placement(10000,below)==Bell,"inclusive bell range");
        check(placement(10001,below)==(below?LowPass:HighShelf),"high edge");
    }
    for (int side:{0,1}) for (int n=0;n<6;++n) {
        int id=band(side,n);
        auto v=defaults;
        v[clipOn]=0;
        for (auto shape:{Bell,LowShelf,HighShelf})
            check(specs[id+kind].norm(shape)==(shape==Bell?0:shape==LowShelf?.5:1),"legacy shapes");
        for (auto shape:{HighPass,LowPass}) {
            v[id+kind]=specs[id+kind].norm(shape);
            v[id]=0;
            check(bandSections(v,id,48000)[0].b0==1,"disabled cut is flat");
            v[id]=1;
            for (double sr:{32000.,44100.,48000.,96000.,192000.})
            for (double f:{20.,1000.,20000.}) for (double resonance:{.25,std::sqrt(.5),1.,4.,12.}) {
                v[id+hz]=specs[id+hz].norm(f);
                v[id+q]=specs[id+q].norm(resonance);
                v[id+db]=.5;
                auto cut=bandSections(v,id,sr)[0];
                double corner=std::min(f,sr*.47);
                check(std::abs(responseDb(cut,sr,corner)-level(resonance))<1.e-5,"Q at cutoff");
                check(std::abs(responseDb(cut,sr,shape==HighPass?sr*.5:0))<1.e-5,"unity passband");
                check(responseDb(cut,sr,shape==HighPass?0:sr*.5)<-100,"reject stopband");
                check(std::abs(cut.a2)<1 && 1+cut.a2>std::abs(cut.a1),"stable poles");
                v[id+db]=1;
                auto other=bandSections(v,id,sr)[0];
                check(other.b0==cut.b0 && other.a1==cut.a1 && other.a2==cut.a2,"cuts ignore stored gain");
                if (f==1000 && resonance==std::sqrt(.5)) {
                    double stop=shape==HighPass?100:8000;
                    auto reference=butter(sr,f,2,shape==HighPass)[0];
                    check(std::abs(responseDb(cut,sr,stop)-responseDb(reference,sr,stop))<1.e-7,"12 dB/oct");
                }
            }
            for (int order=1;order<=4;++order) {
                v[slopeId(id)]=(order-1)/3.;
                v[id+hz]=specs[id+hz].norm(1000);
                v[id+db]=.5;
                for (double width:{.25,smoothQ,4.,12.}) {
                    v[id+q]=specs[id+q].norm(width);
                    auto cut=bandSections(v,id,48000);
                    auto response=[&](double f) {
                        return responseDb(cut[0],48000,f)+responseDb(cut[1],48000,f);
                    };
                    check(std::abs(response(1000)-level(order==1?smoothQ:width))<1.e-7,"Q across slopes");
                    if (width==smoothQ || order==1) {
                        for (double f:{100.,250.,500.,2000.,4000.,8000.}) {
                            double r=std::tan(pi*f/48000)/std::tan(pi*1000/48000);
                            double expected=-10*std::log10(1+std::pow(r,shape==HighPass?-2*order:2*order));
                            check(std::abs(response(f)-expected)<1.e-6,"Butterworth slope and fixed first order");
                        }
                    }
                }
                v[id+q]=specs[id+q].norm(4);
                Engine e;
                e.prepare(48000); e.reset(v);
                double power=0;
                for (int i=0;i<4800;++i) {
                    auto out=e.process({.1*std::sin(2*pi*i/48),0},2);
                    if (i>=2400) power+=out[0]*out[0];
                }
                check(std::abs(std::sqrt(power/1200)-.1*(order==1?smoothQ:4))<1.e-6,"pass band audio path");
            }
            v[slopeId(id)]=defaults[slopeId(id)];
        }
    }
}
void testAnalogue()
{
    check(!defaults[eqModeA] && !defaults[eqModeB],"both modes default to Graph");
    for (int id=eqModeA;id<parameterCount;++id) {
        const auto& s=specs[id];
        if (!s.steps()) for (int i=0;i<=100;++i) {
            double v=i*.01;
            check(std::abs(s.norm(s.plain(v))-v)<1.e-9,"console scale round-trip");
        }
    }
    for (double rate:{32000.,44100.,48000.,88200.,96000.,192000.}) {
        Engine engine;
        engine.prepare(rate);
        auto v=defaults;
        v[clipOn]=0;
        v[eqModeA]=v[eqModeB]=1;
        v[band(0,0)]=v[band(1,5)]=1;
        v[band(0,0,db)]=1; v[band(1,5,db)]=0;
        engine.reset(v);
        for(int i=0;i<500;++i) {
            auto y=engine.process({.3,-.8},2);
            check(y==(i<latency?Pair{}:Pair{.3,-.8}),"neutral Analogue ignores Graph settings");
        }
        for (int n=0;n<4;++n) {
            const int base=consoleBand(0,n);
            for (double f:{0.,.1,.5,.8,1.}) for (double g:{0.,.3,.49999,.5,.50001,.8,1.})
            for(double type:{0.,.5,1.}) {
                v[base+consoleHz]=f;
                v[base+consoleGain]=g;
                v[base+consoleShape]=type;
                for (auto section:consoleEq::sections(v,base,n,rate)) {
                    check(1+section.a2>std::abs(section.a1) && std::abs(section.a2)<1,"console stability");
                    for (double hz:{20.,500.,6000.,16000.}) {
                        double dbs=responseDb(section,rate,hz);
                        check(std::isfinite(dbs) && std::abs(dbs)<24,"console response bounded");
                    }
                }
            }
            v[base+consoleGain]=.5;
        }
        // Independent switches must remove old filter history and crossfade
        // without leaking audio between channels or leaving stale sections.
        v[band(0,0)]=v[band(1,5)]=0;
        // Flush the previous stereo test's delayed right channel before
        // feeding only the left input. Keep the engine live across switches.
        for (int i=0;i<latency;++i) engine.process({},2);
        for(int step=0;step<12;++step) {
            v[eqModeA]=step%2; v[eqModeB]=(step/2)%2;
            v[consoleBand(0,1)+consoleGain]=.8;
            v[consoleBand(1,3)+consoleGain]=.2;
            engine.set(v);
            for (int i=0;i<rate*.022;++i) {
                auto y=engine.process({.1*std::sin(2*pi*i*600/rate),0},2);
                check(std::isfinite(y[0]) && std::abs(y[0])<2 && y[1]==0,"live console switch");
            }
        }
    }
    // Calibration checks at representative panel positions on the Black EQ.
    struct Point {int n;double shape,hz,target;};
    for (auto test:{Point{0,0,200,6.22},Point{0,1,168,10.82},Point{1,.5,595,6.99},
                    Point{2,.5,2725,8.9},Point{3,0,8000,6.3},Point{3,1,8000,9.05}}) {
        auto v=defaults;
        int id=consoleBand(1,test.n);
        v[eqModeB]=1;
        v[clipOn]=0;
        v[id+consoleGain]=.8;
        v[id+consoleShape]=test.shape;
        Engine engine;
        engine.prepare(48000); engine.reset(v);
        double energy=0;
        for (int i=0;i<60000;++i) {
            auto y=engine.process({.05*std::sin(2*pi*i*test.hz/48000),0},1);
            if (i>=12000) energy+=y[0]*y[0];
        }
        auto dbs=level(std::sqrt(energy/24000)/.05);
        std::printf("Console band %d Hz %.0f response %.3f dB\n",test.n,test.hz,dbs);
        check(std::abs(dbs-test.target)<.45,"analogue calibration");
    }
}
int main()
{
    testAnalogue();
    testPassBands();
    testEmphasis();
    // Choose an FFT bin close to 1 kHz. Opposite polarities must not cancel.
    auto analyzer=std::make_unique<Analyzer>();
    Spectrum plot{};
    check(!analyzer->poll(scopeIn,48000,plot),"scope begins empty");
    check(analyzer->beginBlock()==scopeIn,"enable input capture");
    for (int i=0;i<Analyzer::size;++i) {
        double tone=.5*std::sin(2*pi*171*i/Analyzer::size);
        analyzer->push(tone,-tone);
    }
    analyzer->endBlock();
    check(analyzer->poll(scopeIn,48000,plot),"scope has audio");
    auto peak=std::max_element(plot.begin(),plot.end());
    double f=20*std::pow(1000.,(peak-plot.begin())/double(spectrumSize-1));
    std::printf("Anti-phase spectrum %.2f Hz, %.2f dBFS\n",f,*peak);
    check(std::abs(f-1002)<12 && std::abs(*peak+6.02)<.1,"analyzer frequency and level");
    check(!analyzer->poll(scopeOut,48000,plot),"discard old input");
    check(analyzer->beginBlock()==scopeOut,"enable output capture");
    for (int i=0;i<30000;++i) analyzer->push(0,0);
    analyzer->endBlock();
    check(analyzer->poll(scopeOut,48000,plot) && *std::max_element(plot.begin(),plot.end())<=-96,
          "silent scope and overrun");
    analyzer->poll(scopeOff,48000,plot);
    check(analyzer->beginBlock()==scopeOff,"disable capture");
    check(plain(band(0,0,db),0)==-24 && plain(band(1,5,db),1)==24,"EQ limits");
    Engine e;
    for (int side=0;side<2;++side) for (int n=0;n<6;++n)
        check(!defaults[band(side,n)],"empty EQ by default");
    check(!defaults[gateOn] && !defaults[polarity],"new stages inactive");
    check(std::abs(plain(hpHz,defaults[hpHz])-20)<1e-8 &&
          std::abs(plain(lpHz,defaults[lpHz])-22000)<1e-8 &&
          !defaults[hpOn] && !defaults[lpOn],"filter defaults");
    for (double r:{1.,3.,12.,17.,20.,50.,100.,500.})
        check(std::abs(plain(ratio,specs[ratio].norm(r))-r)<1.e-8,"ratio taper");
    for (double sr:{32000.,44100.,48000.,96000.,192000.}) {
        e.prepare(sr);
        auto v=defaults;
        v[polarity]=1;
        e.reset(v);
        for (int i=0;i<=latency;++i)
            check(e.process({.5,-.25},2)==(i<latency?Pair{}:Pair{-.5,.25}),"polarity");
        check(e.peaks.input==.5,"inverted input metering");
        v[polarity]=0;
        e.reset(v);
        for (int i=0;i<200;++i) {
            auto y=e.process(i==0?Pair{.5,-.25}:Pair{},2);
            check(y==(i==40?Pair{.5,-.25}:Pair{}),"default unity + latency");
        }
        for (int order=1;order<=4;++order) for (bool hp:{false,true}) {
            auto c=butter(sr,500,order,hp);
            auto response=[&](double f){
                return responseDb(c[0],sr,f)+responseDb(c[1],sr,f);
            };
            check(std::abs(response(500)+3.0103)<1e-4,"Butterworth corner");
            check(response(hp?125:2000)<-11.9*order,"slope");
        }
        v[clipOn]=0;
        for (int n=0;n<6;++n) {
            int id=band(0,n);
            v[id]=1;
            v[id+kind]=(n%3)*.5;
            v[id+db]=(n%2)?.22:.8;
            v[id+q]=.4;
            for (int field=enabled;field<=q;++field)
                v[band(1,n,field)]=field==db?1-v[id+field]:v[id+field];
        }
        e.reset(v);
        double error=0;
        for (int i=0;i<12000;++i) {
            auto y=e.process({.24*std::sin(i*.21),0},1);
            error=std::max(error,std::abs(y[0]-(i<40?0:.24*std::sin((i-40)*.21))));
        }
        check(error<1e-8,"inverse six-band null");
        std::printf("%.0f Hz, inverse peak error %.3g\n",sr,error);
    }
    e.prepare(48000);
    auto v=defaults;
    {
        auto gate=defaults;
        gate[gateOn]=1;
        gate[gateThreshold]=specs[gateThreshold].norm(-20);
        gate[gateRelease]=specs[gateRelease].norm(50);
        Settings s;
        s.update(gate,48000);
        NoiseGate detector{};
        Peaks peaks{};
        auto feed=[&](double key,int length) {
            Pair sample;
            for(int i=0;i<length;++i) {
                sample={.01,key};
                detector.process(sample,2,s,peaks);
            }
            return sample;
        };
        check(feed(.09,4000)[0]==0,"closed below threshold");
        auto opened=feed(-.11,48);
        check(std::abs(opened[0]-.0099)<1e-9 && std::abs(opened[1]+.1089)<1e-9,"linked gate attack");
        check(feed(.08,4000)[0]>.00999,"hysteresis");
        check(feed(0,1200)[0]>.00999,"hold");
        check(std::abs(feed(0,2400)[0]-.00001)<1e-10,"release");
        check(feed(0,10000)[0]==0,"fully closes");
        for (double rate:{44100.,48000.,96000.,192000.}) {
            for (double ms:{0.,.5,25.,125.,500.}) {
                auto timed=gate;
                timed[gateHold]=specs[gateHold].norm(ms);
                s.update(timed,rate);
                const int samples=int(ms*rate/1000);
                check(s.holdSamples==samples,"hold time conversion");
                detector={};
                feed(.2,1);
                feed(0,samples);
                check(detector.open,"gate stays open through hold");
                feed(0,1);
                check(!detector.open,"gate starts release after hold");
            }
        }
        s.update(gate,48000);
        feed(.2,1); feed(0,900); feed(.2,1); feed(0,1199);
        check(detector.open,"a new peak restarts hold");
        s.holdSamples=0;
        feed(0,1);
        check(!detector.open,"automation shortens a running hold");
        auto filtered=[&](int id,double freq) {
            auto p=gate;
            p[id]=specs[id].norm(1000);
            e.reset(p);
            double maxLevel=0;
            for(int i=0;i<18000;++i) {
                double tone=.3*std::sin(2*pi*freq*i/48000);
                Pair out=e.process({tone,.02},2);
                if (i>16000) maxLevel=std::max(maxLevel,std::abs(out[1]));
            }
            return maxLevel;
        };
        check(filtered(gateHP,80)==0 && filtered(gateLP,9000)==0,"detector stop bands");
        check(std::abs(filtered(gateHP,3000)-.02)<1.e-10 &&
              std::abs(filtered(gateLP,300)-.02)<1.e-10,"detector passes key without filtering audio");
        gate[driveOn]=1; gate[character]=1; gate[amount]=1;
        for(int slot:{0,6}) {
            gate[gateSlot]=specs[gateSlot].norm(slot);
            e.reset(gate);
            double out=0;
            for (int i=0;i<2000;++i) out=e.process({.5,0},1)[0];
            check(slot==0?out>.01:out==0,"gate before and after hard drive");
        }
    }
    check(v[liveOS]==0 && v[renderOS]==2./3,"native playback, 4x render");
    // 7 kHz at 48 kHz has a fifth harmonic that folds to 13 kHz.
    // Measure the alias in Drive before the final sample-ceiling guard.
    auto folded=[&](int mode,bool offline) {
        auto preset=defaults;
        preset[driveOn]=1; preset[clipOn]=0;
        preset[character]=1; preset[amount]=.5;
        preset[liveOS]=mode/3.;
        e.reset(preset,offline);
        double re=0,im=0;
        for (int i=0;i<5280;++i) {
            auto f=e.process({.4*std::sin(2*pi*i*7/48),0},1);
            if(i>=480) {
                re+=f[0]*std::cos(2*pi*i*13/48);
                im+=f[0]*std::sin(2*pi*i*13/48);
            }
        }
        return level(std::hypot(re,im)/2400);
    };
    double baseAlias=folded(0,false);
    for (int k=0;k<=3;++k) {
        auto preset=defaults;
        preset[liveOS]=k/3.;
        for (bool dry:{false,true}) {
            preset[bypass]=dry;
            e.reset(preset);
            for (int i=0;i<120;++i)
                check(e.process({i==0?.25:0.,0},1)[0]==(i==latency?.25:0.),"OS alignment");
        }
        double alias=folded(k,false);
        std::printf("%dx alias %.2f dBFS\n",1<<k,alias);
        if (k) check(alias<baseAlias-10,"alias improvement");
        if (k==2) check(std::abs(alias-folded(0,true))<.001,"automatic render oversampling");
    }
    e.reset(defaults);
    for (int i=0;i<4000;++i) {
        auto patch=defaults;
        patch[liveOS]=((i/640)%4)/3.;
        patch[driveOn]=1;
        e.set(patch);
        auto sample=e.process({.3,.1},2);
        check(std::isfinite(sample[0]) && std::abs(sample[0])<1.01,"OS switching");
    }
    v[compOn]=1; v[knee]=0; v[attack]=0;
    Pair y{};
    e.reset(v);
    for (int i=0;i<2000;++i) y=e.process({1,-.2},2);
    check(std::abs(level(y[0])+12)<.001 && std::abs(y[1]/y[0]+.2)<1e-9,"linked compression ratio");
    v[ratio]=1;
    Settings limiting;
    limiting.update(v,48000);
    check(limiting.slope==1.,"infinite ratio has zero output slope above knee");
    for (double amplitude:{.2,.5,1.,4.}) {
        e.reset(v);
        for (int i=0;i<2000;++i) y=e.process({amplitude,-amplitude*.2},2);
        check(std::abs(level(y[0])+18)<.00001 && std::abs(y[1]/y[0]+.2)<1e-9,
              "infinite ratio settles to threshold with stereo link");
    }
    v[ratio]=defaults[ratio];
    v[compMakeup]=specs[compMakeup].norm(6);
    e.reset(v);
    for (int i=0;i<2000;++i) y=e.process({1,-.2},2);
    check(std::abs(level(y[0])+6)<.001 && std::abs(e.peaks.compression-12)<.001,"makeup after GR");
    v[compOn]=0; e.reset(v);
    for (int i=0;i<200;++i) y=e.process({.25,0},1);
    check(y[0]==.25,"comp bypass disables makeup");
    check(compressionDb(0,.5,8)==.5 && compressionDb(0,.5,0)==0,"knee");
    check(softClip(1,1)==.9375 && hardClip(-2,1)==-1,"clip curves");
    v=defaults; v[ceiling]=.5;
    e.reset(v);
    for (int i=0;i<3000;++i) {
        y=e.process({4*std::sin(i*.44),-8},2);
        check(std::abs(y[0])<=gain(-18) && std::abs(y[1])<=gain(-18),"sample ceiling");
    }
    check(e.peaks.reduction>.9,"clip meter");
    // A steady low-frequency signal should see the same static clip curves at
    // both positions, apart from the final stage's sample overshoot guard.
    for (int hard=0;hard<2;++hard) {
        v=defaults;
        v[driveOn]=1; v[clipOn]=0;
        v[character]=(2+hard)/3.; v[amount]=.5;
        e.reset(v);
        for (int i=0;i<2048;++i) y=e.process({gain(-18),-.75},2);
        double driveOut=y[0];
        v[driveOn]=0; v[clipOn]=1; v[shape]=hard; v[ceiling]=.5;
        e.reset(v);
        for (int i=0;i<2048;++i) y=e.process({gain(-18),-.75},2);
        check(std::abs(driveOut-y[0])<1e-6,"Drive and Clip match");
        check(std::abs(y[0]/gain(-18)-(hard?1:.9375))<1e-4,"static transfer");
    }
    for (int mode=0;mode<4;++mode) {
        v=defaults; v[driveOn]=1; v[character]=mode/3.; v[amount]=.5; v[makeup]=0;
        e.reset(v);
        for (int i=0;i<600;++i) e.process({0,.5},2);
        check(e.peaks.saturation>.6 && e.peaks.saturation<.95,"drive indicator right channel");
        double wet=e.peaks.saturation;
        v[mix]=.5; v[makeup]=1; e.reset(v);
        for (int i=0;i<600;++i) e.process({0,.5},2);
        check(std::abs(e.peaks.saturation-wet*.5)<1.e-8,"indicator ignores trim and tracks mix");
        v[mix]=0; e.reset(v);
        for (int i=0;i<600;++i) e.process({0,.5},2);
        check(e.peaks.saturation==0,"dry drive has no light");
    }
    // Two independently configured bands on either side of Drive.
    auto render=[&](Route order) {
        v=defaults;
        v[clipOn]=0; v[driveOn]=1;
        v[band(1,2)]=v[band(0,2)]=1;
        v[band(0,2,db)]=.9; v[band(1,2,db)]=.1;
        v[routing]=encode(order)/719.;
        v[gateSlot]=gateIndex(order)/6.;
        e.reset(v);
        double power=0;
        for (int i=0;i<4800;++i) {
            y=e.process({.2*std::sin(2*pi*i/80),0},1);
            if (i>=2400) power+=y[0]*y[0];
        }
        return power;
    };
    check(render(decode(0))<.6*render(moveSlot(decode(0),4,5)),"emphasis around drive");
    v=defaults;
    v[driveOn]=v[compOn]=v[hpOn]=v[lpOn]=1;
    v[emphasisGain]=.75;
    v[band(0,2,db)]=.8; v[band(1,2,db)]=.3;
    v[band(1,2)]=v[band(0,2)]=v[gateOn]=1;
    for (int i=0;i<720;++i) for(int slot=0;slot<7;++slot) {
        v[gateSlot]=slot/6.;
        auto route=decode(i,slot);
        check(encode(route)==i && gateIndex(route)==slot,"route roundtrip");
        std::sort(route.begin(),route.end());
        check(route==decode(0,6),"route permutation");
        v[routing]=i/719.; v[character]=(i%4)/3.;
        e.set(v);
        for (int j=0;j<750;++j) {
            y=e.process({std::sin(.05*j),.33*std::cos(.08*j)},2);
            check(std::isfinite(y[0]+y[1]) && std::abs(y[0])<=1.001 && std::abs(y[1])<=1.001,"live routing");
        }
    }
    v[bypass]=1;
    e.reset(v);
    for (int i=0;i<200;++i)
        check(e.process({2,-3},2)==(i<40?Pair{}:Pair{2,-3}),"delayed bypass");
    std::puts("5040 routes, gate, polarity, filter slopes, EQ, stereo, clip, bypass passed");
}
