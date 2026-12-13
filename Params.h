#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace dundastrip {
enum Module { HP, LP, A, Drive, B, Comp };
inline constexpr const char* modules[] = {"HP", "LP", "EQ A", "Drive", "EQ B", "Comp"};
using Route = std::array<int, 6>;

// Factorial number system. A single parameter always describes a complete permutation.
inline Route decode(int rank)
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
    return result;
}
inline int encode(Route r)
{
    int rank = 0;
    for (int i=0; i<6; ++i) {
        rank *= 6-i;
        for (int j=i+1; j<6; ++j) rank += r[j] < r[i];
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
    links, bands=links+6, compMakeup=bands+60, liveOS, renderOS, parameterCount
};
enum Field { enabled, kind, hz, db, q };
constexpr int band(int side,int n,int field=0) { return bands + (side*6+n)*5 + field; }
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
    int steps() const { return options.empty() ? 0 : int(options.size())-1; }
    double plain(double v) const {
        if (hasInfinity) {
            if (v<=ratioPivot) return std::pow(20.,v);
            if (v>=1) return ratioEndpoint;
            double t=(v-ratioPivot)/(1-ratioPivot);
            return 1/((1-t)/pivotRatio+t/ratioEndpoint);
        }
        if (log) return low * std::pow(high/low,v);
        return steps() ? std::round(v*high) : low+v*(high-low);
    }
    double norm(double value) const {
        value = std::clamp(value,low,high);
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
            if (!label.empty()) label+=" > ";
            label+=modules[m];
        }
        routes.push_back(label);
    }
    choice(routing,"Signal flow",std::move(routes));
    for (int m=0;m<6;++m) toggle(hpOn+m,std::string(modules[m])+" enabled",m==A||m==B);
    s[hpHz]={"High-pass","Hz",10,4000,20,true};
    s[lpHz]={"Low-pass","Hz",300,22000,22000,true};
    choice(hpSlope,"HP slope",{"6","12","18","24"},1);
    choice(lpSlope,"LP slope",{"6","12","18","24"},1);
    choice(character,"Drive character",{"Line","Tube","Soft","Hard"});
    s[amount]={"Drive","dB",0,36,9};
    s[mix]={"Drive mix","%",0,100,100};
    s[makeup]={"Drive trim","dB",-18,18,0};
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
        toggle(links+n,"Inverse link "+std::to_string(n+1));
        for (int side=0;side<2;++side) {
            std::string prefix=(side?"B":"A")+std::to_string(n+1)+" ";
            int id=band(side,n);
            toggle(id,prefix+"enabled",n==0||n==2||n==4);
            choice(id+kind,prefix+"shape",{"Bell","Low shelf","High shelf"});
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
inline double snap(int id, double value) {
    return specs[id].steps() ? specs[id].norm(plain(id,value)) : std::clamp(value,0.,1.);
}
// While linked, EQ A is the automation source. The editor redirects edits from B.
inline Values effective(Values v)
{
    for (int n=0;n<6;++n)
        if (v[links+n]>=.5)
            for (int i=0;i<5;++i) {
                double a=v[band(0,n,i)];
                v[band(1,n,i)] = i==db ? 1-a : a;
            }
    return v;
}
} // namespace dundastrip
