#include "Dsp.h"
#include "Analyzer.h"
#include "DspCpuTests.h"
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
    // Before matching or Mix, this must equal the optimized wet signal.
    e.prepare(48000);
    v[liveOS]=0;
    Fir fir; fir.prepare();
    Peaks peaks;
    for (int mode=0;mode<=specs[character].steps();++mode) for (double dbs:{-24.,-12.,9.,24.}) {
        v[character]=specs[character].norm(mode);
        v[emphasisGain]=specs[emphasisGain].norm(dbs);
        auto flat=v;
        flat[emphasisOn]=0;
        Shaper drive,ref;
        Settings p,neutral;
        p.update(v,48000);
        neutral.update(flat,48000);
        auto a=shelfSection(48000,3500,dbs,std::sqrt(.5),false);
        auto b=shelfSection(48000,3500,-dbs,std::sqrt(.5),false);
        FilterState before{},after{};
        double difference=0;
        for (int i=0;i<3000;++i) {
            double x=.47*std::sin(.8*i)+.21*std::cos(.05*i);
            double wet=drive.process(x,p,fir,false,peaks);
            double target=after.process(ref.process(before.process(x,a),neutral,fir,false,peaks),b);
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
    for (int side:{0,1}) for (int n=0;n<4;++n) {
        const int base=consoleBand(side,n);
        for (int i=consoleGain;i<=consoleShape;++i)
            check(consoleIndex(base+i)==side*4+n && !retired(base+i),"G parameter layout");
    }
    for (double rate:{32000.,44100.,48000.,88200.,96000.,192000.}) {
        auto v=defaults;
        v[eqModeA]=v[consoleModelA]=1;
        Settings settings;
        for(int n=0;n<4;++n) {
            const int id=consoleBand(0,n);
            for(double f:{0.,.4,.7,.99,1.}) for(double g:{0.,.1,.3,.49999,.5,.50001,.7,.899,.9,1.})
            for(double q:{0.,.5,1.}) {
                v[id+consoleGain]=g;
                v[id+consoleHz]=f;
                v[id+consoleShape]=q;
                settings.update(v,rate);
                auto pair=pinkEq::sections(v,0,n,rate);
                for(int k=0;k<2;++k) {
                    auto section=settings.sections[4+2*n+k];
                    check(section.b0==pair[k].b0 && section.a1==pair[k].a1,"G coefficient refresh");
                    check(1+section.a2>std::abs(section.a1) && std::abs(section.a2)<1,"G stability");
                    if(g==.5) check(section.isIdentity(),"G neutral");
                }
                for(double hz:{20.,1000.,rate*.32,rate*.49})
                    check(std::abs(responseDb(pair[0],rate,hz)+responseDb(pair[1],rate,hz))<26,"G response bounded");
            }
            v[id+consoleGain]=.5;
        }
    }
    // Follow both directions of the G high shelf through the old 16 dB step.
    for (double rate:{32000.,44100.,48000.,88200.,96000.,192000.}) {
        for (int i=0;i<=20;++i) {
            const double freq=std::min(16000.,rate*.45);
            auto shelfDb=[&](double db) {
                auto pair=pinkEq::shelf(rate,true,i/20.,.5+db/40.);
                return responseDb(pair[0],rate,freq)+responseDb(pair[1],rate,freq);
            };
            double prev=shelfDb(14.9);
            for (int k=1491;k<=1710;++k) {
                const double g=k*.01, boost=shelfDb(g);
                check(boost>=prev && boost-prev<.065,"G high shelf smooth gain sweep");
                check(std::abs(boost+shelfDb(-g))<1.e-6,"G high shelf reciprocal cut");
                prev=boost;
            }
            for (double g:{15.,17.}) {
                const double bend=shelfDb(g-.001)+shelfDb(g+.001)-2*shelfDb(g);
                check(std::abs(bend)<.00001,"G high shelf matched slopes");
            }
        }
    }
    struct PinkPoint { int band; bool bell; double knob,hz,target; };
    for(auto pt:{PinkPoint{0,false,.7,200,3.66},PinkPoint{0,false,1,4000,-.81},
                 PinkPoint{1,false,1,500,17.98},PinkPoint{2,false,1,2000,21.6},
                 PinkPoint{3,false,.7,8000,3.43},PinkPoint{3,false,1,500,-1.47},
                 PinkPoint{0,true,1,240,16.4},PinkPoint{0,true,0,240,-16.4},
                 PinkPoint{3,true,1,9200,19.8},PinkPoint{3,true,0,9200,-20.1}}) {
        auto v=defaults;
        v[eqModeB]=v[consoleModelB]=1;
        v[consoleBand(1,pt.band)+consoleGain]=pt.knob;
        if(pt.bell) {
            int id=consoleBand(1,pt.band);
            v[id+consoleShape]=1;
            v[id+consoleHz]=specs[id+consoleHz].norm(pt.band==0?230:7500);
        }
        Settings s;
        s.update(v,48000);
        const auto* pair=&s.sections[4+Settings::eqSize+2*pt.band];
        double result=responseDb(pair[0],48000,pt.hz)+responseDb(pair[1],48000,pt.hz);
        check(std::abs(result-pt.target)<.35,"G calibration");
        v[clipOn]=0;
        Engine engine;
        engine.prepare(48000);
        engine.reset(v);
        double power=0;
        for(int i=0;i<12000;++i) {
            auto y=engine.process({.01*std::sin(2*pi*i*pt.hz/48000),0},1);
            if(i>=7200) power+=y[0]*y[0];
        }
        check(std::abs(level(std::sqrt(power/2400)/.01)-result)<.01,"G audio follows Curve");
        v[consoleModelB]=0;
        s.update(v,48000);
        const auto e=consoleEq::sections(v,consoleBand(1,pt.band),pt.band,48000);
        check(s.hasFilters[B] && pair[0].b0==e[0].b0 && pair[1].a2==e[1].a2,"G to E preserves shared band");
    }
    check(!defaults[eqModeA] && !defaults[eqModeB],"both modes default to Graph");
    for (int id=eqModeA;id<compMode;++id) {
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
            v[consoleModelA]=v[consoleModelB]=(step/4)%2;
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
void testDriveModels()
{
    auto v=defaults;
    v[driveOn]=1; v[clipOn]=0;
    Fir fir; fir.prepare();
    Peaks peaks;
    {
        v[character]=specs[character].norm(Cubic);
        v[amount]=0;
        Settings s; s.update(v,48000);
        Shaper stage;
        // Before the ceiling, sin(t) - 4/27 sin^3(t) has only H1 and H3.
        for (int n=0;n<480;++n) {
            const double t=2*pi*n/48;
            const double y=stage.process(std::sin(t),s,fir,false,peaks,nullptr,true);
            check(std::abs(y-(8./9.*std::sin(t)+std::sin(3*t)/27.))<1.e-13,"Cubic harmonic content");
        }
        for(double sign:{-1.,1.}) for(double x:{1.5,1.501,2.,40.})
            check(std::abs(cubicDrive(sign*x)-sign)<1.e-14,"Cubic stops at the stationary point");
    }
    for(int style:{Tanh,BiasedTanh,Cubic,SoftDrive,HardDrive}){
        v[character]=specs[character].norm(style);
        v[amount]=.5;
        Engine e;
        Settings p; p.update(v,48000);
        Shaper drive;
        // Project the raw shaper output onto the first three harmonics.
        double re[3]{},im[3]{};
        for(int i=0;i<48000;++i){
            double angle=2*pi*i/48;
            double y=drive.process(gain(-12)*std::sin(angle),p,fir,false,peaks);
            if(i>=24000) for(int k=1;k<=3;++k){
                re[k-1]+=y*std::cos(k*angle);
                im[k-1]+=y*std::sin(k*angle);
            }
        }
        double f=std::hypot(re[0],im[0]);
        double fundamental=level(f/12000)+12,h2=std::hypot(re[1],im[1])/f,h3=std::hypot(re[2],im[2])/f;
        std::printf("Drive %d fundamental %+.3f dB, H2 %.3f%% H3 %.3f%%\n",style,fundamental,100*h2,100*h3);
        if(style==Tanh)
            check(h2<1.e-6 && std::abs(h3-.1684)<.001,"Tanh harmonic signature");
        else if(style==BiasedTanh)
            check(std::abs(h2-.1154)<.001 && std::abs(h3-.1525)<.001,"Biased Tanh harmonic signature");
        else
            check(h2<1.e-6 && h3>.1,"symmetric clipping harmonics");
        for(double sr:{32000.,44100.,48000.,96000.,192000.}) for(int os=0;os<=3;++os){
            e.prepare(sr);
            auto p=v;
            p[liveOS]=os/3.;
            p[amount]=1;
            p[emphasisGain]=1;
            e.reset(p);
            for(int i=0;i<3000;++i){
                auto y=e.process({1.2*std::sin(.07*i)+.4*std::cos(.73*i),0},2);
                check(std::isfinite(y[0]) && std::abs(y[0])<10 && !y[1],"drive stability and channel isolation");
            }
            check(e.peaks.saturation>.2 && e.peaks.saturation<=1,"drive LED");
            p[mix]=0;
            e.reset(p);
            for(int i=0;i<100;++i)
                check(e.process({i==0?.5:0.,0},1)[0]==(i==latency?.5:0.),"drive dry alignment");
            check(!e.peaks.saturation,"dry drive indicator");
        }
    }
}

void testDriveMatching()
{
    auto v=defaults;
    v[driveOn]=1; v[clipOn]=0;
    DriveMatchSettings weighting;
    weighting.update(48000,false,0,0);
    for(double amplitude:{.025,.25}) for(double driveDb:{18.,36.}) {
        Engine e;
        e.prepare(48000);
        v[amount]=specs[amount].norm(driveDb);
        double referencePower=0;
        for(int mode=0;mode<=specs[character].steps();++mode) {
            v[character]=specs[character].norm(mode);
            if(mode==Tanh) e.reset(v);
            else e.set(v);
            DriveMatch::Detector meter[2]{};
            double power=0,early=0;
            for(int i=0;i<24000;++i) {
                const double x=amplitude*std::sin(2*pi*i/48);
                auto y=e.process({x,-.4*x},2);
                double energy=meter[0].energy(y[0],weighting)+meter[1].energy(y[1],weighting);
                if(i<4800) early+=energy;
                if(i>=19200) power+=energy;
            }
            if(mode==Tanh) referencePower=power;
            check(std::abs(10*std::log10(early/referencePower))<.7,"Drive switch first 100 ms");
            check(std::abs(10*std::log10(power/referencePower))<.12,"Drive steady level follows Tanh");
        }
    }
    // Verify one shared wet gain and the order of matching, Mix and Trim.
    v[character]=specs[character].norm(BiasedTanh);
    v[mix]=.5; v[makeup]=specs[makeup].norm(3);
    Settings s; s.update(v,48000);
    Shaper raw[2];
    Fir fir; fir.prepare();
    Peaks peaks;
    Engine e; e.prepare(48000); e.reset(v);
    for(int i=0;i<12000;++i) {
        Pair x{.3*std::sin(.15*i),.03*std::cos(.07*i)};
        auto y=e.process(x,2);
        if(i<latency/2) continue;
        Pair wet{},matched{};
        for(int c=0;c<2;++c) {
            int t=i-latency/2;
            wet[c]=raw[c].process(c==0?.3*std::sin(.15*t):.03*std::cos(.07*t),s,fir,false,peaks);
            matched[c]=2*y[c]/gain(3)-raw[c].history.back();
        }
        check(std::abs(wet[0]*matched[1]-wet[1]*matched[0])<1.e-12,"stereo-linked wet gain before Mix and Trim");
    }
    std::puts("Drive level matching, live switching, stereo Mix and Trim passed");
}

void testCompressors()
{
    check(!defaults[compMode] && !defaults[compOn],"Clean selected and bypassed");
    auto v=defaults;
    v[compOn]=1; v[clipOn]=0;
    v[ratio]=specs[ratio].norm(4);
    v[attack]=specs[attack].norm(10);
    v[release]=specs[release].norm(100);
    v[knee]=0;
    // 1 kHz stereo tone stepping from -6 to -40 dBFS at -18 dB threshold.
    // Integrate a full cycle at each checkpoint, accounting for both shapers.
    for (int sr:{48000,96000,192000}) {
        Engine e;
        e.prepare(sr);
        e.reset(v);
        int n=0;
        auto loss=[&](int ms) {
            double power=0;
            for (;n<(ms+1)*(sr/1000)+latency;++n) {
                double u=gain(n<sr?-6:-40)*std::cos(2*pi*n*1000/sr);
                auto y=e.process({u,-u},2);
                check(y[0]==-y[1],"Clean stereo link");
                if (n>=ms*(sr/1000)+latency) power+=y[0]*y[0];
            }
            return (ms<1000?-6.:-40.)-level(std::sqrt(2000*power/sr));
        };
        double onset=loss(9), steady=loss(999), recovering=loss(1049);
        std::printf("Clean %d Hz, onset %.2f, held %.2f, recovery %.2f dB\n",sr,onset,steady,recovering);
        check(std::abs(onset-5.44)<.5 && std::abs(steady-7.26)<.45 &&
              std::abs(recovering-2.76)<.5,"Clean response");
    }
    v[compMode]=1;
    for (double sr:{32000.,44100.,48000.,96000.,192000.}) {
        Settings s;
        auto measure=[&](int button,double drive,double speed,int count) {
            auto p=v;
            p[fetRatio]=button*.25; p[fetAttack]=speed; p[fetInput]=specs[fetInput].norm(drive);
            s.update(p,sr);
            Compressor c;
            Peaks meters;
            for (int i=0;i<count;++i) {
                double u=.5*std::cos(2*pi*i*1000/sr);
                Pair x{u,-u};
                c.process(x,2,s,meters);
                check(std::isfinite(x[0]) && x[0]==-x[1],"FET stereo link and stability");
            }
            return meters.compression;
        };
        double last=100;
        for (int button=0;button<5;++button) {
            double gr=measure(button,0,defaults[fetAttack],int(.1*sr));
            if (button<4) check(gr<last,"ratio buttons shift onset");
            else check(gr>4 && gr<6,"All response");
            last=gr;
            check(measure(button,12,defaults[fetAttack],int(.1*sr))>gr+8,"input drives FET");
        }
        check(measure(0,0,0,int(.0005*sr))>measure(0,0,1,int(.0005*sr))+2,"FET attack range");
    }
    auto wet=v, dry=v, half=v;
    dry[fetMix]=0; half[fetMix]=.5;
    wet[fetOutput]=dry[fetOutput]=half[fetOutput]=.35;
    Engine a,b,c;
    for (auto* e:{&a,&b,&c}) e->prepare(48000);
    a.reset(wet); b.reset(dry); c.reset(half);
    for (int i=0;i<4096;++i) {
        Pair x{std::cos(i*.09),0};
        double u=a.process(x,1)[0], d=b.process(x,1)[0], h=c.process(x,1)[0];
        check(d==(i<latency?0.:std::cos((i-latency)*.09)),"dry FET at fixed latency");
        check(std::abs(h-.5*(u+d))<1.e-12,"FET blend after output trim");
    }
    check(b.peaks.compression>0 && b.peaks.compression==a.peaks.compression,"FET meter before mix");
    for (double releaseSetting:{0.,1.}) {
        Settings s;
        auto p=v;
        p[fetRelease]=releaseSetting;
        s.update(p,48000);
        Compressor comp;
        Peaks meters;
        for (int i=0;i<28800;++i) {
            Pair x{i<24000?.5:0.,0};
            comp.process(x,1,s,meters);
            if (i>=24000) check(!x[0],"FET silence after release");
        }
        check(releaseSetting?comp.gr>3:comp.gr<1,"FET recovery timing");
    }
    for (int i=0;i<16000;++i) {
        if (i%384==0) {
            wet[compMode]=1-wet[compMode];
            wet[fetRatio]=(i/384%5)*.25;
            wet[fetInput]=1;
            wet[fetRelease]=0;
            wet[fetAttack]=0;
            a.set(wet);
        }
        auto y=a.process({.8*std::sin(i*.2),0},2);
        check(std::isfinite(y[0]) && y[1]==0,"mode automation and no channel bleed");
    }
}

void testFetOversampling() {
    for(int i=-5000;i<=5000;++i) {
        double x=i*.001;
        check(std::abs(x+FetColor::residual(x)-std::tanh(x))<1.e-9,"FET transfer accuracy");
    }
    auto v=defaults;
    v[compOn]=v[compMode]=v[fetRatio]=1;
    v[fetInput]=specs[fetInput].norm(12);
    v[fetAttack]=v[fetRelease]=0;
    v[clipOn]=0;
    auto fold=[&](int os,bool render) {
        auto p=v;
        p[render?renderOS:liveOS]=os/3.;
        Engine e;
        e.prepare(48000);
        e.reset(p,render);
        std::complex<double> fundamental{},spur{};
        for(int i=0;i<52800;++i) {
            double phase=2*pi*(i%48)/48;
            double y=e.process({gain(-3)*std::sin(11*phase),0},1)[0];
            if(i>=48000) {
                fundamental+=y*std::polar(1.,11*phase);
                spur+=y*std::polar(1.,15*phase);
            }
        }
        return level(std::abs(spur/fundamental));
    };
    double base=fold(0,false), improved=fold(1,false);
    std::printf("FET All, 11 kHz tone, 15 kHz spur %.2f -> %.2f dBc\n",base,improved);
    check(improved<base-32 && improved<-75,"FET reduces foldback");
    check(improved==fold(2,true) && improved==fold(3,false),"FET fixed 2x across live and render rates");

    for(int sr:{44100,48000,96000,192000}) {
        auto p=v;
        p[liveOS]=1;
        Settings a,b;
        a.update(v,sr); b.update(p,sr);
        Compressor plain,filtered;
        for(int i=0;i<4096;++i) {
            Peaks pa,pb;
            Pair x{.6*std::sin(.25*i),-.4*std::cos(.54*i)},y=x;
            plain.process(x,2,a,pa);
            filtered.process(y,2,b,pb);
            check(pa.compression==pb.compression && plain.gr==filtered.gr,"unchanged FET detector");
        }
    }
    Engine wet,dry,half;
    for(auto* e:{&wet,&dry,&half}) e->prepare(48000);
    for(int flags=0;flags<8;++flags) for(int os=1;os<=3;++os) {
        auto p=v;
        p[driveOn]=flags&1; p[clipOn]=(flags>>1)&1;
        p[routing]=(flags>>2)&1;
        p[liveOS]=os/3.;
        p[mix]=0; // Run the Drive path with a known dry reference.
        p[fetOutput]=specs[fetOutput].norm(-12);
        wet.reset(p); p[fetMix]=0; dry.reset(p); p[fetMix]=.5; half.reset(p);
        for(int i=0;i<512;++i) {
            auto signal=[](int n){return n<0?0.:n==0?.2:n<96?0.:.16*std::cos(.37*n);};
            double u=signal(i),ref=signal(i-latency);
            Pair x{u,-u};
            auto w=wet.process(x,2),d=dry.process(x,2),h=half.process(x,2);
            check(d[0]==ref && d[1]==-ref,"FET dry delay");
            check(std::abs(h[0]-.5*(w[0]+ref))<1.e-12 && h[1]==-h[0],"2x FET parallel alignment");
            if(i<96) check((std::abs(w[0])>.1)==(i==latency),"2x FET impulse peak");
        }
    }
    // Switch FIR lengths repeatedly on a continuous signal, including
    // transitions into and out of a fully dry compressor.
    auto p=defaults;
    p[compOn]=p[compMode]=p[driveOn]=1;
    p[liveOS]=1./3;
    p[mix]=0;
    wet.reset(p);
    for(int i=0;i<26000;++i) {
        if(i==1000) p[driveOn]=0;
        if(i==2000) p[clipOn]=0;
        if(i==3000) p[fetMix]=0;
        if(i==11000) p[fetMix]=1;
        if(i==13000) p[driveOn]=p[clipOn]=1;
        if(i==15000) p[liveOS]=0;
        if(i==17000) p[liveOS]=1;
        if(i==19000) p[fetRatio]=1;
        if(i==21000) p[compOn]=0;
        if(i==23000) p[compOn]=1;
        wet.set(p);
        auto y=wet.process({.01*std::sin(.6*i),0},2);
        if(i>96) check(std::abs(y[0]-.01*std::sin(.6*(i-latency)))<1.e-6 && y[1]==0,
                       "FET topology switch preserves timing");
    }
}

void zeroLatencyTests() {
    Engine e(true), live(true);
    for (int rate:{44100,48000,96000,192000}) {
        e.prepare(rate);
        live.prepare(rate);
        for (bool offline:{false,true}) for (bool bypassed:{false,true}) for (int channels:{1,2}) {
            auto v=defaults;
            v[liveOS]=v[renderOS]=1;
            v[bypass]=bypassed;
            e.reset(v,offline);
            for (int i=0;i<128;++i) {
                const Pair impulse=i==0?Pair{.5,channels==2?-.25:0.}:Pair{};
                check(e.process(impulse,channels)==impulse,"zero-latency impulse starts at sample zero");
            }
        }
        auto v=defaults;
        v[driveOn]=v[compOn]=v[compMode]=1;
        v[character]=specs[character].norm(BiasedTanh);
        auto alternate=v;
        alternate[liveOS]=alternate[renderOS]=1;
        e.reset(alternate,true);
        live.reset(v);
        for (int i=0;i<1024;++i) {
            const Pair input{.37*std::sin(i*.67),.23*std::cos(i*.53)};
            // Host mode switches must neither enable oversampling nor clear delay-free DSP state.
            e.set(alternate,i%2==0);
            live.set(v);
            check(e.process(input,2)==live.process(input,2),"zero-latency live and offline null");
        }
    }
}

void testLevelMeters()
{
    for (int sr:{32000,44100,48000,96000,192000}) {
        LevelMeter meter;
        meter.prepare(sr);
        for (int i=0;i<sr;++i) {
            if (i%127==0) meter.beginBlock();
            const double x=gain(-18)*std::sin(2*pi*1000*i/sr);
            meter.push(x,-x);
            if (i==3*sr/10) check(std::abs(meter.reading.vu-.99)<.005,"VU rise time");
        }
        check(std::abs(meter.reading.vu-1)<.004,"0 VU with antiphase stereo");
        meter.beginBlock();
        check(meter.reading.left==0 && meter.reading.right==0,"clear block peaks");
        for (int i=0;i<sr;++i) meter.push(0,0);
        check(meter.reading.vu<1.e-7,"VU release");
    }
    Engine e(true);
    auto v=defaults;
    v[inputGain]=specs[inputGain].norm(6);
    v[output]=specs[output].norm(-3);
    e.prepare(48000);
    e.reset(v);
    e.process({.2,-.1},2);
    auto in=e.inputMeter.reading, out=e.outputMeter.reading;
    check(std::abs(in.left-.2*gain(6))<1.e-10 && in.left==in.right*2,"stereo after input trim");
    check(std::abs(out.left-.2*gain(3))<1.e-10 && out.left==out.right*2,"stereo after output trim");
    e.reset(defaults);
    e.process({.4,1},1);
    check(e.inputMeter.reading.left==.4 && e.inputMeter.reading.right==.4 &&
          e.outputMeter.reading.left==.4 && e.outputMeter.reading.right==.4,"mono mirrors active channel");
}
int main()
{
    testLevelMeters();
    zeroLatencyTests();
    testDriveResampling(check);
    testCachedSettings(check);
    testIdleFir(check);
    testLinearClipFir(check);
    testDriveModels();
    testDryDriveWake(check);
    testDriveMatching();
    testCompressors();
    testFetOversampling();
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
        check(e.inputMeter.reading.left==.5 && e.inputMeter.reading.right==.25,"inverted input metering");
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
    // Compare the transfer curves before the Drive level matcher.
    for (int hard=0;hard<2;++hard) {
        v=defaults;
        v[driveOn]=1; v[clipOn]=0;
        v[character]=specs[character].norm(hard?HardDrive:SoftDrive); v[amount]=.5;
        Shaper stage;
        Settings settings; settings.update(v,48000);
        Fir fir; fir.prepare();
        Peaks peaks;
        double driveOut=0;
        for (int i=0;i<2048;++i) driveOut=stage.process(gain(-18),settings,fir,false,peaks);
        v[driveOn]=0; v[clipOn]=1; v[shape]=hard; v[ceiling]=.5;
        e.reset(v);
        for (int i=0;i<2048;++i) y=e.process({gain(-18),-.75},2);
        check(std::abs(driveOut-y[0])<1e-6,"Drive and Clip match");
        check(std::abs(y[0]/gain(-18)-(hard?1:.9375))<1e-4,"static transfer");
    }
    for (int mode=0;mode<=specs[character].steps();++mode) {
        v=defaults; v[driveOn]=1; v[character]=specs[character].norm(mode); v[amount]=.5; v[makeup]=0;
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
        v[routing]=i/719.; v[character]=specs[character].norm(i%(specs[character].steps()+1));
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
    std::puts("All routes, gate, polarity, filter slopes, EQ, stereo, clip, bypass passed");
}
