#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace dundastrip {
enum Module { HP, LP, A, Drive, B, Comp, Gate, moduleCount };
inline constexpr const char* modules[] = {"HP", "LP", "EQ A", "Drive", "EQ B", "Comp", "Gate"};
using Route = std::array<int, moduleCount>;

// Keep all 720 normalized automation values for the original six stages.
// A separate insertion index adds the gate without reinterpreting old sessions.
inline Route decode(int rank,int slot=2)
{
    Route pool{HP, LP, A, Drive, B, Comp}, result{};
    int step = 720;
    for (int i=0; i<6; ++i) {
        step /= 6-i;
        const int index = rank / step;
        rank %= step;
        result[i] = pool[index];
        for (int j=index; j<5-i; ++j) pool[j] = pool[j+1];
    }
    for (int i=6;i>slot;--i) result[i]=result[i-1];
    result[slot]=Gate;
    return result;
}
inline int gateIndex(const Route& r)
{
    return int(std::find(r.begin(),r.end(),Gate)-r.begin());
}
inline int encode(const Route& r)
{
    int rank = 0, remaining=6;
    for (int i=0; i<moduleCount; ++i) {
        if (r[i]==Gate) continue;
        rank *= remaining--;
        for (int j=i+1; j<moduleCount; ++j) rank += r[j] < r[i];
    }
    return rank;
}
inline Route moveSlot(Route route, int src, int dest)
{
    const int which = route[src];
    for (int i=src; i!=dest;) {
        int next = i + (dest>src ? 1 : -1);
        route[i] = route[next];
        i = next;
    }
    route[dest] = which;
    return route;
}

enum Param {
    bypass, inputGain, routing, hpOn, lpOn, aOn, driveOn, bOn, compOn,
    hpHz, hpSlope, lpHz, lpSlope, character, amount, mix, makeup,
    threshold, ratio, attack, release, knee, clipOn, shape, ceiling, output,
    legacyLinks, bands=legacyLinks+6, compMakeup=bands+60, liveOS, renderOS,
    polarity, gateOn, gateSlot, gateThreshold, gateAttack, gateRelease, gateHP, gateLP,
    gateHold, emphasisGain, emphasisHz, emphasisOn, bandSlopes, parameterCount=bandSlopes+12
};
constexpr int powerId(int module) { return module==Gate ? gateOn : hpOn+module; }
constexpr bool retired(unsigned id) { return id>=legacyLinks && id<bands; }
enum Field { enabled, kind, hz, db, q };
// Preserve the original normalized shape values (0, 0.5, 1) in host automation.
enum BandShape { Bell, HighPass, LowShelf, LowPass, HighShelf };
constexpr int band(int side,int n,int field=0) { return bands + (side*6+n)*5 + field; }
constexpr int slopeId(int base) { return bandSlopes+(base-bands)/5; }
constexpr double smoothQ=0.7071067811865475244;
constexpr double initialQ(BandShape shape) { return shape==Bell?1.:smoothQ; }
constexpr BandShape placement(double freq,bool below) {
    if (freq<100) return below?HighPass:LowShelf;
    if (freq>10000) return below?LowPass:HighShelf;
    return Bell;
}
using Values = std::array<double,parameterCount>;
// Preserve the original logarithmic travel through 95%. Above that, taper
// the reciprocal toward zero. Keep the VST plain-value endpoint finite.
constexpr double ratioPivot=.95, ratioEndpoint=1000;
inline const double pivotRatio=std::pow(20.,ratioPivot);
struct Spec {
    std::string title, unit;
    double low=0, high=1, initial=0;
    bool log=false;
    std::vector<std::string> options;
    bool hasInfinity=false;
    bool quadratic=false;
    int steps() const { return options.empty() ? 0 : int(options.size())-1; }
    double plain(double v) const {
        if (hasInfinity) {
            if (v<=ratioPivot) return std::pow(20.,v);
            if (v>=1) return ratioEndpoint;
            double t=(v-ratioPivot)/(1-ratioPivot);
            return 1/((1-t)/pivotRatio+t/ratioEndpoint);
        }
        if (quadratic) return low+v*v*(high-low);
        if (log) return low * std::pow(high/low,v);
        return steps() ? std::round(v*high) : low+v*(high-low);
    }
    double norm(double value) const {
        value = std::clamp(value,low,high);
        if (quadratic) return std::sqrt((value-low)/(high-low));
        if (hasInfinity) {
            if (value<=pivotRatio) return std::log(value)/std::log(20.);
            double t=(1/pivotRatio-1/value)/(1/pivotRatio-1/ratioEndpoint);
            return ratioPivot+(1-ratioPivot)*t;
        }
        return log ? std::log(value/low)/std::log(high/low) : (value-low)/(high-low);
    }
};
inline const auto specs = [] {
    std::array<Spec,parameterCount> s;
    auto choice = [&](int id,std::string name,std::vector<std::string> items,int start=0) {
        s[id]={name,"",0,double(items.size()-1),double(start),false,std::move(items)};
    };
    auto toggle = [&](int id,std::string name,bool active=false) {
        choice(id,name,{"Off","On"},active);
    };
    toggle(bypass,"Bypass");
    s[inputGain]={"Input gain","dB",-24,24,0};
    std::vector<std::string> routes;
    for (int i=0;i<720;++i) {
        std::string label;
        for (int m:decode(i)) {
            if (m==Gate) continue;
            if (!label.empty()) label+=" > ";
            label+=modules[m];
        }
        routes.push_back(label);
    }
    choice(routing,"Signal flow",std::move(routes));
    toggle(polarity,"Invert input polarity");
    toggle(gateOn,"Gate enabled");
    choice(gateSlot,"Gate position",{"1","2","3","4","5","6","7"},2);
    s[gateThreshold]={"Gate threshold","dB",-90,0,-42};
    s[gateAttack]={"Gate attack","ms",0.05,100,1,true};
    s[gateHold]={"Gate hold","ms",0,500,25};
    s[gateHold].quadratic=true; // Extra precision at short times, including zero.
    s[gateRelease]={"Gate release","ms",5,2000,120,true};
    s[gateHP]={"Gate sidechain high-pass","Hz",20,4000,20,true};
    s[gateLP]={"Gate sidechain low-pass","Hz",100,22000,22000,true};
    for (int m=0;m<6;++m) toggle(hpOn+m,std::string(modules[m])+" enabled",m==A||m==B);
    s[hpHz]={"High-pass","Hz",10,4000,20,true};
    s[lpHz]={"Low-pass","Hz",300,22000,22000,true};
    choice(hpSlope,"HP slope",{"6","12","18","24"},1);
    choice(lpSlope,"LP slope",{"6","12","18","24"},1);
    choice(character,"Drive character",{"Line","Tube","Soft","Hard"});
    s[amount]={"Drive","dB",0,36,9};
    s[mix]={"Drive mix","%",0,100,100};
    s[makeup]={"Drive trim","dB",-18,18,0};
    s[emphasisGain]={"Drive emphasis gain","dB",-24,24,0};
    s[emphasisHz]={"Drive emphasis frequency","Hz",100,16000,3500,true};
    toggle(emphasisOn,"Drive emphasis enabled",true);
    s[threshold]={"Compressor threshold","dB",-60,0,-18};
    s[ratio]={"Ratio",":1",1,ratioEndpoint,3,true,{},true};
    s[attack]={"Attack","ms",0.1,200,12,true};
    s[release]={"Release","ms",5,2000,120,true};
    s[knee]={"Knee","dB",0,24,6};
    s[compMakeup]={"Compressor makeup","dB",-12,24,0};
    choice(liveOS,"Live oversampling",{"Off","2x","4x","8x"});
    choice(renderOS,"Render oversampling",{"Off","2x","4x","8x"},2);
    toggle(clipOn,"Clip enabled",true);
    choice(shape,"Clip mode",{"Soft","Hard"},1);
    s[ceiling]={"Clip threshold","dB",-36,0,0};
    s[output]={"Output trim","dB",-24,12,0};
    constexpr double freqs[]={70,200,600,1800,5000,12000};
    for (int n=0;n<6;++n) {
        // Keep all later VST parameter IDs and host indices stable.
        toggle(legacyLinks+n,"Reserved "+std::to_string(n+1));
        for (int side=0;side<2;++side) {
            std::string prefix=(side?"B":"A")+std::to_string(n+1)+" ";
            int id=band(side,n);
            toggle(id,prefix+"enabled");
            choice(id+kind,prefix+"shape",{"Bell","High-pass","Low shelf","Low-pass","High shelf"});
            choice(slopeId(id),prefix+"slope",{"6 dB/oct","12 dB/oct","18 dB/oct","24 dB/oct"},1);
            s[id+hz]={prefix+"frequency","Hz",20,20000,freqs[n],true};
            s[id+db]={prefix+"gain","dB",-24,24,0};
            s[id+q]={prefix+"Q","",0.25,12,1,true};
        }
    }
    return s;
}();
inline const Values defaults=[] {
    Values v{};
    for (int i=0;i<parameterCount;++i) v[i]=specs[i].norm(specs[i].initial);
    return v;
}();
inline double plain(int id, double value) { return specs[id].plain(value); }
inline BandShape bandShape(const Values& v,int base) {
    return BandShape(int(plain(base+kind,v[base+kind])));
}
inline bool isPass(BandShape type) { return type==HighPass || type==LowPass; }
inline int bandOrder(const Values& v,int base) {
    int id=slopeId(base);
    return 1+int(plain(id,v[id]));
}
inline bool hasQ(const Values& v,int base) {
    return !isPass(bandShape(v,base)) || bandOrder(v,base)>1;
}
inline Route signalFlow(const Values& v) {
    return decode(int(plain(routing,v[routing])),int(plain(gateSlot,v[gateSlot])));
}
inline double snap(int id, double value) {
    return specs[id].steps() ? specs[id].norm(plain(id,value)) : std::clamp(value,0.,1.);
}
} // namespace dundastrip
