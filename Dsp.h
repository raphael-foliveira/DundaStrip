#pragma once
#include "Params.h"
#include "DriveModels.h"
#include "LevelMeter.h"
#include "PinkCalibration.h"
#include "BellCalibration.h"
#include <complex>
#include <initializer_list>

namespace dundastrip {
constexpr double pi=3.14159265358979323846;
constexpr int latency=40;
inline double gain(double decibels) { return std::pow(10.,decibels*.05); }
inline double level(double x) { return 20*std::log10(std::max(1e-12,x)); }

// Shelf, bell, clip curves and FIR design adapted from DundasDSP PeakShifter.
struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    bool isIdentity() const
    {
        return b0==1 && b1==0 && b2==0 && a1==0 && a2==0;
    }

    Biquad inverse() const
    {
        const double scale = 1.0 / b0;
        return {scale, a1 * scale, a2 * scale, b1 * scale, b2 * scale};
    }
};

inline Biquad shelfSection(double rate, double hz, double db, double q, bool low)
{
    // Bilinear shelf with equal pole and zero Q. The midpoint stays at db/2.
    const double A = std::sqrt(gain(db));
    const double k = std::tan(pi * hz / rate);
    const double damping = std::sqrt(A) * k / q;
    const double lo = low ? A : 1.0;
    const double hi = low ? 1.0 : A;
    const double num = lo * k * k;
    const double den = hi * k * k;
    const double scale = 1.0 / (lo + den + damping);
    return {A * (hi + num + damping) * scale, 2.0 * A * (num - hi) * scale,
            A * (hi + num - damping) * scale, 2.0 * (den - lo) * scale,
            (lo + den - damping) * scale};
}

inline Biquad bellSection(double rate, double hz, double db, double q)
{
    // Robert Bristow-Johnson's Audio EQ Cookbook peaking section.
    const double omega = 2.0 * pi * hz / rate;
    const double A = std::sqrt(gain(db));
    const double alpha = std::sin(omega) / (2.0 * q);
    const double scale = 1.0 / (1.0 + alpha / A);
    const double mid = -2.0 * std::cos(omega) * scale;
    return {(1.0 + alpha * A) * scale, mid, (1.0 - alpha * A) * scale,
            mid, (1.0 - alpha / A) * scale};
}

inline double responseDb(const Biquad& section, double rate, double hz)
{
    const double u = 2.0 * pi * hz / rate;
    const double c1 = std::cos(u), c2 = std::cos(2.0 * u);
    const double s1 = std::sin(u), s2 = std::sin(2.0 * u);
    const double num = std::hypot(section.b0 + section.b1 * c1 + section.b2 * c2,
                                 section.b1 * s1 + section.b2 * s2);
    const double den = std::hypot(1.0 + section.a1 * c1 + section.a2 * c2,
                                 section.a1 * s1 + section.a2 * s2);
    return 20.0 * std::log10(std::max(num / den, 1e-12));
}

struct FilterState {
    double s1 = 0.0, s2 = 0.0;

    double process(double sample, const Biquad& coeffs)
    {
        const double value = coeffs.b0 * sample + s1;
        s1 = coeffs.b1 * sample - coeffs.a1 * value + s2;
        s2 = coeffs.b2 * sample - coeffs.a2 * value;
        return value;
    }

    void clearSmall()
    {
        if (std::abs(s1) < 1e-25) s1 = 0.0;
        if (std::abs(s2) < 1e-25) s2 = 0.0;
    }
};

inline double softClip(double sample, double limit)
{
    const double magnitude = std::abs(sample);
    const double kneeStart = 0.75 * limit;
    if (magnitude <= kneeStart)
        return sample;
    const double excess = std::min(magnitude - kneeStart, 0.5 * limit);
    return std::copysign(kneeStart + excess * (1.0 - excess / limit), sample);
}

inline double hardClip(double sample, double limit)
{
    return std::clamp(sample, -limit, limit);
}

template<int ratio, size_t taps>
void designFir(std::array<double, taps>& fir)
{
    constexpr double cutoff = 0.45 / ratio;
    const int last = static_cast<int>(taps) - 1;
    double sum = 0.0;
    for (int i = 0; i <= last; ++i) {
        const int x = i - last / 2;
        const double sinc = x == 0 ? 2.0 * cutoff : std::sin(2.0 * pi * cutoff * x) / (pi * x);
        const double angle = 2.0 * pi * i / last;
        const double window = 0.42 - 0.5 * std::cos(angle) + 0.08 * std::cos(2.0 * angle);
        fir[i] = sinc * window;
        sum += fir[i];
    }
    for (auto& value : fir)
        value /= sum;
}


using Pair=std::array<double,2>;
using Cut=std::array<Biquad,2>;
inline Biquad passSection(double k,double damping,bool hp)
{
    double norm=1/(1+k*damping+k*k);
    double b=(hp?1:k*k)*norm;
    return {b,hp?-2*b:2*b,b,2*(k*k-1)*norm,(1-k*damping+k*k)*norm};
}
inline Cut passSections(double rate,double freq,int order,bool hp,double resonance=smoothQ)
{
    const double k=std::tan(pi*std::min(rate*.47,freq)/rate);
    Cut c{};
    if (order%2) {
        double b=(hp?1:k)/(1+k);
        c[0]={b,hp?-b:b,0,(k-1)/(k+1),0};
    }
    // Conjugate Butterworth pole pairs, lowest Q first.
    for (int j=0;j<order/2;++j) {
        double damping=2*std::sin(pi*(2*(order/2-j)-1)/(2*order));
        // Keep the Butterworth pole ratios at the neutral setting. Adjust
        // only the last pair so the cascade's gain at cutoff equals Q.
        if (j==order/2-1) damping*=smoothQ/resonance;
        c[order%2+j]=passSection(k,damping,hp);
    }
    return c;
}
inline Cut butter(double rate,double freq,int order,bool hp)
{
    return passSections(rate,freq,order,hp);
}
inline Cut bandSections(const Values& v,int id,double rate)
{
    if (v[id]<.5) return {};
    auto type=bandShape(v,id);
    if (!isPass(type) && v[id+db]==.5) return {};
    double f=std::min(.47*rate,plain(id+hz,v[id+hz]));
    double width=plain(id+q,v[id+q]);
    if (isPass(type)) return passSections(rate,f,bandOrder(v,id),type==HighPass,width);
    double g=plain(id+db,v[id+db]);
    return {type==Bell ? bellSection(rate,f,g,width) : shelfSection(rate,f,g,width,type==LowShelf),{}};
}
// Analogue mode uses its own tapers and four minimum-phase bands. The
// calibration curves describe the sound at the printed knob positions.
namespace consoleEq {
template<size_t N> inline double interpolate(double x,const double (&values)[N])
{
    const double p=std::clamp(x,0.,1.)*(N-1);
    const int i=std::min(int(p),int(N)-2);
    return values[i]+(p-i)*(values[i+1]-values[i]);
}

// Match the analogue bell's DC, peak, lower skirt and Nyquist magnitudes.
// In the bilinear variable t = tan(w/2)/tan(w0/2), each squared magnitude
// is (1-k*t^2)^2 + d^2*t^2. Use the minimum-phase square root of each.
inline Biquad peak(double rate,double freq,double db,double width)
{
    const double f=std::min(freq,rate*.46);
    const double w=pi*f/rate, k=std::tan(w);
    const double ny=rate/(2*f), tail=1/(ny-1/ny);
    const double t=std::pow(std::tan(.65*w)/k,2);
    const double skirt=std::pow(.65/(1-.65*.65),2)*(1-t)*(1-t)/t;
    const double g=gain(db);
    auto poly=[&](double a) {
        const double b=a*tail*tail, z=std::sqrt(1+b);
        const double d=k*std::sqrt(std::max(1.e-12,2*(z-1)-b*t+a*skirt));
        return std::array<double,3>{k*k+z+d,2*(k*k-z),k*k+z-d};
    };
    const auto num=poly(g/(width*width)), den=poly(1/(g*width*width));
    return {num[0]/den[0],num[1]/den[0],num[2]/den[0],den[1]/den[0],den[2]/den[0]};
}

inline Cut sections(const Values& v,int id,int n,double rate)
{
    if (v[id+consoleGain]==.5) return {};
    const double db=plain(id+consoleGain,v[id+consoleGain]);
    const double amount=std::abs(db)/15, pos=v[id+consoleHz], shape=v[id+consoleShape];
    const double sign=db<0?-1:1;
    // The electrical centre and the front-panel legend differ. Track the
    // centre against shaft position, independently of the displayed scale.
    static constexpr double centres[][21]={
        {38.8,40.2,41.8,45.9,51.2,58.4,68.1,81.3,100.5,127.6,167.8,216,233,251,269,288,309,336,370,393,416},
        {145,151,158,171,188,212,247,294,365,472,595,832,919,1027,1163,1308,1453,1601,1760,1898,2046},
        {635,663,693,758,852,968,1117,1325,1657,2208,2725,3844,4258,4723,5122,5596,6165,6865,7742,8483,9264},
        {1365,1445,1598,1835,2125,2565,3290,4380,4820,5340,6060,6550,7230,7980,8900,10150,11820,14070,16580,18300,20000}
    };
    const double f=interpolate(pos,centres[n]);
    if (n==0) {
        if (shape<.5) {
            static constexpr double gains[]={0,1.67,3.58,5.04,6.52,7.8,8.91,11.1,12.88,15.16,17.09};
            static constexpr double corners[]={185,205,229,250,272,292,312,354,392,446,499};
            double g=interpolate(amount,gains);
            const double fc=interpolate(amount,corners)*(f+3)/171.;
            return {shelfSection(rate,fc,sign*g,.5-.056*std::pow(g/17,2),true),{}};
        }
        static constexpr double gains[]={0,2.23,4.64,6.4,8.12,9.58,10.82,13.25,15.14,17.55,19.56};
        static constexpr double widths[]={2.12,1.87,1.62,1.47,1.33,1.22,1.14,.99,.89,.77,.687};
        const double g=interpolate(amount,gains)-.45*std::abs(2*pos-1)*amount;
        const double width=interpolate(amount,widths)*(1+.22*std::max(0.,pos-.5));
        return {peak(rate,f,sign*g,width),{}};
    }
    if (n==3) {
        if (shape<.5) {
            static constexpr double gains[]={0,.55,1.66,2.79,4.03,5.43,6.83,8.75,10.59,12.59,14.43};
            static constexpr double corners[]={3950,3800,3595,3400,3190,2975,2765,2500,2270,2035,1842};
            static constexpr double mult[]={.222,.445,1.03,1.62,3.0};
            double g=interpolate(amount,gains);
            double fc=interpolate(amount,corners)*interpolate(pos,mult);
            const double edge=std::pow(1-pos,2);
            double drop=edge*g*(.73-.38*amount)+g*.045;
            double lift=.09*edge+.02;
            return {shelfSection(rate,std::min(rate*.43,fc),sign*g*(1+lift),.554-.0053*g+.015*edge,false),
                    shelfSection(rate,std::min(rate*.39,11100.),-sign*drop,.5,false)};
        }
        static constexpr double gains[]={0,.93,2.78,4.49,6.25,8.11,9.9,12.25,14.38,16.65,18.68};
        static constexpr double widths[]={.8,.75,.674,.61,.554,.50,.456,.405,.36,.32,.287};
        const double width=interpolate(amount,widths)*(1+.12*std::pow(f/(.45*rate),2));
        return {peak(rate,f,sign*(interpolate(amount,gains)+.9*(pos-.5)*amount),width),{}};
    }
    // The two midrange gain pots have different tapers. A tighter Q also
    // increases the peak gain, while large boosts and cuts broaden the bell.
    static constexpr double lowGain[]={-15.79,-15.11,-14.42,-12.59,-9.72,-8.12,-6.15,-4.72,-3,-1.63,0,.86,1.64,3.01,4.19,5.71,7,8.71,9.91,13.16,15.79};
    static constexpr double highGain[]={-15.74,-14.2,-12.55,-10.77,-8.89,-7.4,-5.86,-4.25,-2.66,-.85,0,.86,2.68,4.26,5.88,7.42,8.9,10.79,12.55,14.21,15.75};
    static constexpr double widthScale[]={3.48,3,2.59,2.07,1.74,1.52,1.37,1.25,1.155,1.073,1,.952,.88,.76,.675,.62,.58,.55,.525,.51,.5};
    static constexpr double focus[]={1,.8,.62,.41,.28,.18,.12,.08,.05,.02,0,-.01,-.02,-.03,-.04,-.05,-.05,-.04,-.03,-.01,0};
    const double tight=interpolate(shape,focus);
    const double raw=std::abs(interpolate(v[id+consoleGain],n==1?lowGain:highGain));
    const double offset=pos-.5;
    const double pot=offset*offset*.48-.92*offset;
    const double g=raw+2.45*(1-std::exp(-raw/6))*tight+
        amount*(pot*(1-tight)*(1-.48*shape)+tight*(.1+offset*offset*(offset<0?4.1:1.3)));
    const double width=1.083*std::exp(-.0576*raw)*interpolate(shape,widthScale)
        *(1+tight*(offset*offset*(offset<0?.52:.09)-.043*raw/15));
    return {peak(rate,f,sign*g,width),{}};
}
} // namespace consoleEq

namespace pinkEq {
using consoleEq::interpolate;
using Complex=std::complex<double>;
struct Roots { Complex main, correction; };

// Map a continuous pole or zero to a pair inside the unit circle. With
// x=sin²(pi*f/fs), approximate 4*tan²(pi*f/(2*fs)) by x(1-ax)/(1-bx+cx²).
// Match at 0.20, 0.36 and 0.46 fs to keep broad bells open at the top
// without oversampling the signal or adding latency.
inline Roots mapRoot(Complex root)
{
    constexpr double a=.8131295476201039,b=1.3213914510539886,c=.3755461421142894;
    const auto t=-root*root;
    const auto u=1.+b*t;
    const auto h=(u+std::sqrt(u*u-4.*t*(a+c*t)))*.5;
    const auto x=t/h, inv=(a+c*t)/h;
    // Solve z+1/z = 2-4x. Using reciprocal x for the second root
    // avoids a singularity when the leading quadratic term vanishes.
    auto z=1.-2.*x+2.*std::sqrt(x*(x-1.));
    if (std::norm(z)>1.) z=1./z;
    auto z2=inv/(inv-2.-2.*std::sqrt(1.-inv));
    return {z,z2};
}

// Factor s² + damping*s + f² into two real digital sections.
inline std::array<Pair,2> factors(double rate,double f,double damping)
{
    const double half=damping*.5, scale=pi/rate;
    const auto delta=std::sqrt(Complex(half*half-f*f,0));
    auto u=mapRoot((-half-delta)*scale);
    auto v=mapRoot((-half+delta)*scale);
    auto pair=[](Complex x,Complex y)->Pair { return {-(x+y).real(),(x*y).real()}; };
    return {pair(u.main,v.main),pair(u.correction,v.correction)};
}
inline Cut design(double rate,double fz,double dz,double fp,double dp,double dc)
{
    const auto num=factors(rate,fz,dz),den=factors(rate,fp,dp);
    Cut result{};
    for (int i=0;i<2;++i) {
        const auto& n=num[i];
        const auto& d=den[i];
        const double k=(i?1.:dc)*(1+d[0]+d[1])/(1+n[0]+n[1]);
        result[i]={k,n[0]*k,n[1]*k,d[0],d[1]};
    }
    return result;
}

inline Cut shelf(double rate,bool treble,double pos,double knob)
{
    const double amount=std::abs(2*knob-1);
    const auto& table=treble?high:low;
    const int row=std::min(9,int(pos*10));
    int j=0;
    while (j<13 && amount>travel[j+1]) ++j;
    const double t=(amount-travel[j])/(travel[j+1]-travel[j]);
    auto blend=[](Shelf a,Shelf b,double w)->Shelf {
        return {a.db+w*(b.db-a.db),a.corner+w*(b.corner-a.corner),a.damping+w*(b.damping-a.damping)};
    };
    auto at=[&](int i) {
        const auto& points=table[i];
        // The measured high shelf jumps at +/-16 dB. Bridge 15 to 17 dB
        // with a cubic Hermite curve matching the outer linear segments.
        // Shape the whole shelf before inverting it for cuts.
        constexpr int left=8, right=11;
        if (treble && amount>travel[left] && amount<travel[right]) {
            constexpr double span=travel[right]-travel[left];
            const double x=(amount-travel[left])/span;
            auto smooth=[&](double Shelf::*field) {
                const double a=points[left].*field, b=points[right].*field;
                const double m0=(a-points[left-1].*field)*span/(travel[left]-travel[left-1]);
                const double m1=(points[right+1].*field-b)*span/(travel[right+1]-travel[right]);
                return a+(b-a)*x*x*(3-2*x)+x*(1-x)*((1-x)*m0-x*m1);
            };
            return Shelf{smooth(&Shelf::db),smooth(&Shelf::corner),smooth(&Shelf::damping)};
        }
        return blend(points[j],points[j+1],t);
    };
    auto s=blend(at(row),at(row+1),pos*10-row);
    const double a=gain((knob<.5?-.5:.5)*s.db);
    const double f=std::sqrt(s.corner*s.damping), k=std::sqrt(a);
    // The shared damping term creates the shallow opposite lobe before
    // the shelf. Invert the frequency variable for the treble circuit.
    if (treble) return design(rate,1.e6/(f*k),1.e6/(s.corner*a),1.e6*k/f,1.e6*a/s.corner,1.);
    return design(rate,f*k,s.damping,f/k,s.damping,a*a);
}
// Interpolate the reference's piecewise-linear panel legends. Its gain
// control is asymmetric, and its frequency taper differs from the G panel.
template<size_t N> inline double position(double value,const double (&marks)[N])
{
    size_t i=0;
    while (i+2<N && value>marks[i+1]) ++i;
    return std::clamp((i+(value-marks[i])/(marks[i+1]-marks[i]))/(N-1),0.,1.);
}

inline Cut bell(double rate,bool treble,double hz,double db)
{
    static constexpr double bassHz[]={40,50,60,110,160,230,300,350,400,500,600};
    static constexpr double airHz[]={1500,1750,2000,3500,5000,7500,10000,12500,15000,18500,22000};
    static constexpr double bassDb[]={-18,-14,-9,-6,-3,0,3,6,9,14,18};
    static constexpr double airDb[]={-20,-17,-12,-7,-3,0,3,6,9,15,20};
    const double pos=position(hz,treble?airHz:bassHz);
    const double raw=interpolate(position(db,treble?airDb:bassDb),treble?hfTaper:lfTaper);
    const double x=std::abs(raw)*.05;
    auto eval=[&](const double (&c)[4]) {return c[0]+x*(c[1]+x*(c[2]+x*c[3]));};
    auto lookup=[&](const auto& table) {
        size_t i=0;
        while (i+2<std::size(table) && table[i+1].position<pos) ++i;
        const auto& l=table[i];
        const auto& r=table[i+1];
        const double t=(pos-l.position)/(r.position-l.position);
        auto blend=[&](const auto& a,const auto& b) {return (1-t)*eval(a)+t*eval(b);};
        return std::array<double,3>{blend(l.period,r.period),blend(l.levelScale,r.levelScale),
                                    blend(l.width,r.width)};
    };
    auto point=lookup(treble?hf48:lf48);
    if (treble) {
        const auto highRate=lookup(hf96);
        const double t=std::clamp((4.-std::pow(96000./rate,2))/3.,-.5,1.33);
        for (int i=0;i<3;++i) point[i]+=t*(highRate[i]-point[i]);
    }
    // Below the J's 40 Hz end stop, translate its lowest bell downward.
    const double f=1000./point[0]*std::min(1.,hz/40.);
    const double a=gain(raw*point[1]*.5);
    return design(rate,f,f*a/point[2],f,f/(a*point[2]),1.);
}

inline Cut sections(const Values& v,int side,int n,double rate)
{
    const int id=consoleBand(side,n);
    const double knob=v[id+consoleGain],pos=v[id+consoleHz];
    if (knob==.5) return {};
    if (outerBand(n)) {
        if (v[id+consoleShape]<.5) return shelf(rate,n==3,pos,knob);
        return bell(rate,n==3,plain(id+consoleHz,pos),(2*knob-1)*consoleLimit(n,true));
    }
    const bool lm=n==1;
    const double q=v[id+consoleShape];
    const double db=interpolate(knob,lm?lmGain:hmGain);
    const double trim=interpolate(q,lm?lmTrim:hmTrim);
    const double actual=db+trim*std::tanh(db/8);
    const double width=interpolate(knob,lm?lmWidth:hmWidth)*interpolate(q,lm?lmScale:hmScale);
    // The centre moves with the amount of boost or cut.
    const double lo=interpolate(pos,lm?lmCentre:hmCentre),hi=interpolate(pos,lm?lmLimit:hmLimit);
    const double amount=(std::abs(db)-(lm?3.44:3.17))/(lm?17.53:18.44);
    const double f=lo+(hi-lo)*(.23*amount+.77*amount*amount);
    const double a=gain(actual*.5);
    return design(rate,f,f*a/width,f,f/(width*a),1.);
}
} // namespace pinkEq
inline double compressionDb(double over,double slope,double width)
{
    if (over<=-.5*width) return 0;
    if (over>=.5*width) return slope*over;
    double d=over+.5*width;
    return slope*d*d/(2*width);
}

struct CompressorSettings {
    bool fet=false, all=false;
    double input=1, output=1, blend=1, color=0;
    double powerRate=0, rmsWeight=0, memoryRate=0, tailRate=0;
    double loop=0, onset=0, attackRate=0, releaseRate=0;

    void update(const Values& v,double rate) {
        auto p=[&](int i){ return plain(i,v[i]); };
        auto coefficient=[rate](double ms){ return -std::expm1(-1000/(rate*ms)); };
        fet=v[compMode]>=.5;
        if (!fet) {
            // Use more energy averaging at short attacks to avoid tracking
            // every cycle. The peak path still responds to the first sample.
            double a=p(attack), r=p(release);
            powerRate=coefficient(2.5);
            rmsWeight=.44+.15/(1+a);
            attackRate=coefficient(.40*a+.01);
            releaseRate=coefficient(r*(.40+.11/(1+a)-.14*a/(a+.2*r)));
            memoryRate=coefficient(360);
            tailRate=coefficient(100+.45*r);
            return;
        }
        // Higher ratio buttons also raise the effective threshold. The loop
        // gains describe the region above the knee, not the button legends.
        constexpr double thresholds[]={-11.8,-8.95,-7.6,-5.6,-13.9};
        constexpr double feedback[]={5.3,10.5,16.,28.,17.};
        int button=int(p(fetRatio));
        all=button==4;
        onset=thresholds[button];
        loop=feedback[button];
        input=gain(p(fetInput));
        output=gain(p(fetOutput));
        blend=.01*p(fetMix);
        color=all?.95:.40;
        powerRate=coefficient(all?9.:.1);
        attackRate=coefficient(p(fetAttack)*.001)/(1+loop);
        releaseRate=coefficient(p(fetRelease)*(all?.05:.47));
        memoryRate=coefficient(85);
        tailRate=coefficient(p(fetRelease)*(all?.13:1.25));
    }
};

struct ColorSettings {
    ColorCurve curve;
    std::array<Biquad,5> pre{};
    std::array<Biquad,4> post{};
    double rate=0;
    void set(double sr,double drive) {
        if (rate!=sr) {
            rate=sr;
            // Fit the low-level response separately from the distortion.
            // Split the upper rolloff around the asymmetric stage so new
            // harmonics see only the output half. Keep the cutoff in Hz.
            auto tune=[sr](double at44,double at48,double at96){
                if (sr<48000) return at44+std::max(0.,(sr-44100)/3900)*(at48-at44);
                return at48+std::min(1.,(sr-48000)/48000)*(at96-at48);
            };
            pre[0]=passSection(std::tan(pi*23.6/sr),1/.736,true);
            pre[1]=bellSection(sr,1200,1.45,1.46);
            pre[2]=shelfSection(sr,std::min(.41*sr,tune(13880,18200,12800)),
                                tune(5.21,2.895,2.91),tune(.444,.209,.44),false);
            double k=std::tan(pi*std::min(.435,19000/sr));
            pre[3]=post[0]=passSection(k,1/tune(.691,.803,.564),false);
            pre[4]=post[1]=passSection(k,1/tune(.691,.803,1.257),false);
            // DC rejection and gentle bass lift after the nonlinear stage.
            post[2]=butter(sr,1.3,1,true)[0];
            double b=std::tan(pi*116/sr),a=gain(2.39/2),den=1+b/a;
            post[3]={(1+b*a)/den,(b*a-1)/den,0,(b/a-1)/den,0};
            auto normalize=[sr](auto& bank) {
                double dbs=0;
                for(const auto& section:bank) dbs+=responseDb(section,sr,1000);
                double g=gain(-dbs);
                bank[0].b0*=g; bank[0].b1*=g; bank[0].b2*=g;
            };
            normalize(pre);
            normalize(post);
        }
        curve.set(drive);
    }
};

struct DriveMatchSettings {
    Biquad highPass{},shelf{},audible{},pre{},post{};
    double rate=0,decay=0,slew=0,initialSlew=0,settle=0,nominal=1;
    double shortDecay=0,longDecay=0,hitSlew=0,tailSlew=0,sustainSlew=0;
    int interval=8;
    bool limitBandwidth=false;
    void update(double sr,int style,double dbs,bool emphasis,double freq,double boost) {
        limitBandwidth=sr>48000 && (style==Tape || style==ColorTube);
        if(rate!=sr) {
            rate=sr;
            // Approximate K weighting for the detector only. Ignore DC and
            // give brighter harmonics more weight than their raw RMS.
            highPass=passSection(std::tan(pi*38/sr),2.,true);
            shelf=shelfSection(sr,1682,4,.707,false);
            // At high host rates ultrasonic noise can dominate a bright
            // attack while Color Tube rolls those frequencies off.
            if(sr>48000) audible=passSection(std::tan(pi*20000/sr),std::sqrt(2.),false);
            decay=std::exp(-1/(.55*sr));
            slew=-std::expm1(-1/(.13*sr));
            initialSlew=-std::expm1(-1/(.003*sr));
            settle=-std::expm1(-1/(.022*sr));
            shortDecay=std::exp(-1/(.0025*sr));
            longDecay=std::exp(-1/(.040*sr));
            hitSlew=-std::expm1(-1/(.00058*sr));
            tailSlew=-std::expm1(-1/(.0016*sr));
            sustainSlew=-std::expm1(-1/(.021*sr));
            interval=std::max(1,int(std::round(sr/6000.)));
        }
        if(emphasis) {
            pre=shelfSection(sr,std::min(.45*sr,freq),boost,std::sqrt(.5),false);
            post=pre.inverse();
        }
        // Start near the expected difference for music. Measuring residual
        // error after this trim lets automation move without waiting for
        // the slow averaging window to catch up with the Drive knob.
        constexpr double tape[]={1.1,1.4,2,3,4.4,6.3,9,13,18};
        constexpr double color[]={1.9,2.3,3,4.4,6.2,9,13,17.5,22.5};
        double trim=0;
        if(style==Tape || style==ColorTube) {
            const auto& curve=style==Tape?tape:color;
            double position=dbs/4.5;
            int i=std::min(7,int(position));
            trim=curve[i]+(curve[i+1]-curve[i])*(position-i);
        }
        nominal=gain(-trim);
    }
};

struct Settings {
    Route order{};
    std::array<bool,moduleCount> on{};
    Biquad keyHP{}, keyLP{};
    bool highCut=false, lowCut=false;
    double openAt=0,closeAt=0,rise=0,fall=0;
    int holdSamples=0;
    bool dry=false, clipping=false, hard=false;
    static constexpr int eqSize=12, sectionCount=4+2*eqSize;
    std::array<Biquad,sectionCount> sections{};
    std::array<bool,moduleCount> hasFilters{};
    int mode=0;
    int os=0;
    bool emphasize=false;
    Biquad preShelf{}, postShelf{};
    TapeCurve tape;
    ColorSettings color;
    DriveMatchSettings match;
    double in=1, out=1, limit=1, drive=1, wet=1, trim=1, dc=0;
    CompressorSettings compressor;
    double compensation=1, thresh=0, slope=0, width=0;
    void update(const Values& v,double rate,bool offline=false)
    {
        auto p=[&](int i){ return plain(i,v[i]); };
        const bool rateChanged=rate!=previousRate;
        auto changed=[&](std::initializer_list<int> ids) {
            if (rateChanged) return true;
            for (const auto id:ids)
                if (v[id]!=previous[id]) return true;
            return false;
        };
        dry=v[bypass]>=.5;
        if (changed({routing,gateSlot})) order=signalFlow(v);
        for (int i=0;i<moduleCount;++i) on[i]=v[powerId(i)]>=.5;
        if (on[Gate] && changed({gateOn,gateHP,gateLP,gateThreshold,gateAttack,gateRelease,gateHold})) {
            lowCut=v[gateHP]>0;
            highCut=v[gateLP]<1;
            if (lowCut) keyHP=butter(rate,p(gateHP),2,true)[0];
            if (highCut) keyLP=butter(rate,p(gateLP),2,false)[0];
            openAt=gain(p(gateThreshold));
            closeAt=openAt*gain(-3);
            // Match the original 25 ms truncation, allowing for round-off
            // when an exact sample count passes through the quadratic taper.
            holdSamples=int(rate*p(gateHold)*.001+1.e-8);
            rise=1-std::exp(-4605.170186/(rate*p(gateAttack))); // 99% open
            fall=1-std::exp(-6907.755279/(rate*p(gateRelease))); // -60 dB
        }
        for (int i=0;i<2;++i) {
            if (changed({hpHz+i*2,hpSlope+i*2})) {
                auto c=butter(rate,p(hpHz+i*2),1+int(p(hpSlope+i*2)),i==0);
                sections[2*i]=c[0];
                sections[2*i+1]=c[1];
                hasFilters[i]=!c[0].isIdentity() || !c[1].isIdentity();
            }
            const bool graphic=v[eqModeA+i]<.5;
            const bool pink=!graphic && v[consoleModelA+i]>=.5;
            const bool modelChanged=changed({eqModeA+i,consoleModelA+i});
            bool nonFlat=false;
            for (int n=0;n<6;++n) {
                const int g=band(i,n), c=consoleBand(i,n);
                const int offset=4+eqSize*i+2*n;
                if (modelChanged || (graphic ? changed({g,g+kind,g+hz,g+db,g+q,slopeId(g)})
                    : n<4 && changed({c+consoleGain,c+consoleHz,c+consoleShape}))) {
                    auto pair=graphic ? bandSections(v,g,rate)
                        : n>=4 ? Cut{} : pink ? pinkEq::sections(v,i,n,rate)
                                               : consoleEq::sections(v,c,n,rate);
                    sections[offset]=pair[0];
                    sections[offset+1]=pair[1];
                }
                nonFlat|=!sections[offset].isIdentity() || !sections[offset+1].isIdentity();
            }
            hasFilters[i==0?A:B]=nonFlat;
        }
        if (changed({polarity,inputGain})) in=(v[polarity]>=.5?-1:1)*gain(p(inputGain));
        if (changed({output})) out=gain(p(output));
        if (changed({ceiling})) limit=gain(p(ceiling));
        clipping=v[clipOn]>=.5; hard=v[shape]>=.5;
        mode=int(p(character));
        if (changed({amount})) drive=gain(p(amount));
        if (changed({mix})) wet=p(mix)*.01;
        if (changed({makeup})) trim=gain(p(makeup));
        const int previousOS=os;
        os=int(p(offline?renderOS:liveOS));
        const bool internalRateChanged=rateChanged || previousOS!=os;
        if (mode==Tape && changed({character,amount})) tape.set(v[amount]);
        if (mode==ColorTube && (internalRateChanged || changed({character,amount})))
            color.set(rate*(1<<os),v[amount]);
        emphasize=on[Drive] && v[emphasisOn]>=.5 && v[emphasisGain]!=.5;
        const bool emphasisChanged=changed({driveOn,emphasisOn,emphasisHz,emphasisGain});
        if (on[Drive] && mode!=Line && (emphasisChanged || changed({character,amount})))
            match.update(rate,mode,p(amount),emphasize,p(emphasisHz),p(emphasisGain));
        if (emphasize && (internalRateChanged || emphasisChanged)) {
            const double f=std::min(rate*.45,p(emphasisHz));
            preShelf=shelfSection(rate*(1<<os),f,p(emphasisGain),std::sqrt(.5),false);
            postShelf=preShelf.inverse();
        }
        if (internalRateChanged) dc=1-std::exp(-2*pi*7/(rate*(1<<os)));
        if (changed({compMakeup})) compensation=gain(p(compMakeup));
        if (changed({threshold})) thresh=p(threshold);
        if (changed({ratio})) slope=v[ratio]>=1. ? 1. : 1.-1./p(ratio);
        if (changed({knee})) width=p(knee);
        if (changed({compMode,attack,release,fetInput,fetRatio,fetAttack,fetRelease,fetMix,fetOutput}))
            compressor.update(v,rate);
        previous=v;
        previousRate=rate;
    }

private:
    Values previous{};
    double previousRate=0;
};
struct Peaks { double reduction=0, compression=0, saturation=0, openness=0; };

struct NoiseGate {
    FilterState hp[2]{}, lp[2]{};
    int below=0;
    bool open=false;
    double envelope=0;

    void process(Pair& x,int channels,const Settings& s,Peaks& peaks)
    {
        // Filter only the detector. Link after rectification, so out-of-phase
        // channels cannot cancel and a hit on either side opens both.
        double peak=0;
        for (int c=0;c<channels;++c) {
            double key=x[c];
            if (s.lowCut) key=hp[c].process(key,s.keyHP); else hp[c]={};
            if (s.highCut) key=lp[c].process(key,s.keyLP); else lp[c]={};
            peak=std::max(peak,std::abs(key));
        }
        if (peak >= (open?s.closeAt:s.openAt)) {
            open=true;
            below=0;
        } else if (open && below<s.holdSamples) ++below;
        else open=false;
        envelope+=(open?s.rise:s.fall)*((open?1.:0.)-envelope);
        if (envelope<1.e-10) envelope=0;
        peaks.openness=std::max(peaks.openness,envelope);
        for (int c=0;c<channels;++c) x[c]*=envelope;
    }
};

// All paths share a 20-sample group delay per shaper. Never renegotiate
// latency while the host switches between playback and offline rendering.
constexpr int maxTaps=161;
struct Fir {
    std::array<double,41> x2{};
    std::array<double,81> x4{};
    std::array<double,161> x8{};
    void prepare() { designFir<2>(x2); designFir<4>(x4); designFir<8>(x8); }
    const double* coefficients(int os) const {
        return os==1?x2.data():os==2?x4.data():x8.data();
    }
};
// Decimate the dry and Line references with the same kernel and phase as
// the wet path. The part of the dry signal outside the FIR passband skips
// the shaper entirely and must skip gain matching as well.
struct MatchResampler {
    std::array<Pair,2*maxTaps> history{};
    FilterState post{};
    Pair result{};
    void push(double dry,double u,const Settings& s,int head,int taps,const double* kernel,bool emit) {
        double d=std::tanh(u*s.drive)/s.drive-u;
        if(s.emphasize) d=post.process(d,s.postShelf);
        history[head]=history[head+taps]=Pair{dry,dry+d};
        if(emit) {
            result={};
            for(int i=0;i<taps;++i) {
                result[0]+=history[head+i][0]*kernel[i];
                result[1]+=history[head+i][1]*kernel[i];
            }
        }
    }
};

// Oversample only the nonlinear residual. A purely linear signal comes back
// unchanged, including its top octave, after a 20 sample delay at each stage.
struct Shaper {
    FilterState pre{},post{};
    std::array<FilterState,9> colorState{};
    std::array<double,21> history{};
    std::array<double,2*maxTaps> delta{};
    int head=0, residual=0;
    double bias=0;
    double process(double x,const Settings& s,const Fir& fir,bool final,Peaks& peaks,
                   MatchResampler* reference=nullptr,bool zeroLatency=false)
    {
        double delayed=x;
        if (!zeroLatency) {
            std::copy_backward(history.begin(),history.end()-1,history.end());
            history[0]=x;
            delayed=history.back();
        }
        double correction=0;
        bool active=final?s.clipping:s.on[Drive];
        const bool emphasis=!final && s.emphasize;
        if (!emphasis) { pre={}; post={}; }
        const int factor=1<<s.os;
        const int taps=20*factor+1;
        if (!active) {
            if (factor>1) {
                // Equivalent to pushing factor zero residuals. Once no
                // prior residual can remain, only rotate the write cursor.
                const int next=head-factor;
                if (residual) {
                    const int lower=std::max(0,next);
                    auto zero=[&](int first,int last) {
                        std::fill(delta.begin()+first,delta.begin()+last,0.);
                        std::fill(delta.begin()+first+taps,delta.begin()+last+taps,0.);
                    };
                    zero(lower,head);
                    if (next<0) zero(next+taps,taps);
                    residual=std::max(0,residual-factor);
                }
                head=next<0?next+taps:next;
            }
            return delayed;
        }
        double limit=final?s.limit:1/s.drive;
        const double* kernel=fir.coefficients(s.os);
        if (factor>1) residual=taps;
        for (int phase=0;phase<factor;++phase) {
            double d=0, u=0;
            const int nextHead=head ? head-1 : taps-1;
            if (factor==1) u=delayed;
            else {
                for (int i=phase;i<taps;i+=factor) u+=history[i/factor]*kernel[i];
                u*=factor;
            }
            double clean=u;
            if (emphasis) u=pre.process(u,s.preShelf);
            if(reference)
                reference->push(clean,u,s,nextHead,taps,kernel,phase==0);
            if (!final && s.mode==Tape) {
                double y=s.tape.process(u);
                if (std::abs(u)>1.e-7)
                    peaks.saturation=std::max(peaks.saturation,s.wet*(1-y/(s.tape.linear*u)));
                d=y-u;
            } else if (!final && s.mode==ColorTube) {
                const auto& color=s.color;
                double key=u;
                for (int i=0;i<5;++i) key=colorState[i].process(key,color.pre[i]);
                double y=color.curve.process(key);
                // Measure at the transfer curve, excluding EQ, phase
                // rotation and makeup. Zero crossings cannot light it.
                if (std::abs(key)>1.e-7)
                    peaks.saturation=std::max(peaks.saturation,
                        s.wet*(1-y/(key*color.curve.input*color.curve.output)));
                for (int i=0;i<4;++i) y=colorState[5+i].process(y,color.post[i]);
                d=y-u;
            } else if (!final && (s.mode==Line || s.mode==Tube)) {
                double z=u*s.drive;
                if (s.mode==Line) {
                    // Symmetric, unity small-signal slope with a rounded overload.
                    d=std::tanh(z)*limit-u;
                } else {
                    // Biased transfer, normalized slope and a 7 Hz DC servo.
                    constexpr double b=.32;
                    const double offset=std::tanh(b);
                    d=(std::tanh(z+b)-offset)*limit/(1-offset*offset)-u;
                    bias+=s.dc*(d-bias);

                }
            } else {
                bool hard=final?s.hard:s.mode==HardDrive;
                d=(hard?hardClip(u,limit):softClip(u,limit))-u;
                if (final && d!=0)
                    peaks.reduction=std::max(peaks.reduction,std::abs(d/u));
            }
            // Compare the mixed transfer to unity before trim and DC removal.
            // A tube's expanding half-cycle is not attenuation.
            if (!final && s.mode!=Tape && s.mode!=ColorTube && std::abs(u)>1.e-7)
                peaks.saturation=std::max(peaks.saturation,-s.wet*d/u);
            if (!final && s.mode==Tube) d-=bias;
            // PeakShifter's matched pair at the internal sample rate:
            // H^-1(shape(Hx)) = x + H^-1(shape(Hx) - Hx).
            // Only the nonlinear difference needs the inverse shelf. This
            // leaves the dry signal and unclipped samples free of EQ drift.
            if (emphasis) d=post.process(d,s.postShelf);
            if (factor==1) { correction=d; break; }
            head=nextHead;
            delta[head]=delta[head+taps]=d;
            if (phase==0)
                for (int i=0;i<taps;++i) correction+=delta[head+i]*kernel[i];
        }
        if (!final) return delayed+correction;
        // Enforce the sample ceiling even when decimation overshoots.
        double y=delayed+correction;
        if (std::abs(y)>limit)
            peaks.reduction=std::max(peaks.reduction,1-limit/std::abs(y));
        return hardClip(y,limit);
    }
};

// Measure the selected wet path against Line on the same delayed input.
// Both channels share one correction. No gain is learned from the dry mix,
// user trim, downstream clipper or compressor.
struct DriveMatch {
    struct Detector {
        FilterState hp{},shelf{},audible{};
        double energy(double x,const DriveMatchSettings& m) {
            if(m.limitBandwidth) x=audible.process(x,m.audible);
            const double y=shelf.process(hp.process(x,m.highPass),m.shelf);
            return y*y;
        }
    };
    Detector reference[2]{},actual[2]{};
    MatchResampler resampled[2]{};
    FilterState pre[2]{},post[2]{};
    double refPower=0,wetPower=0,correction=1,target=1;
    int tick=0,active=0,quiet=0;
    double recent=0,average=0,envelope=0,follow=0,window=0;

    // Tape and Color Tube let more of an attack through than Line. A
    // whole-phrase average lets that attack turn down the entire decay.
    // Use the dry envelope to choose the time scale independently of tone.
    double matchEnvelope(double input,double ref,double signal,const DriveMatchSettings& m) {
        recent+=(1-m.shortDecay)*(input-recent);
        envelope+=(1-m.shortDecay)*(recent-envelope);
        average+=(1-m.longDecay)*(input-average);
        if(input>=1.e-10) quiet=0;
        else if(quiet<.006*m.rate) ++quiet;
        if(quiet>=.006*m.rate) {
            // Return to the nominal trim in gaps so that the quiet end
            // of one hit never sets the starting gain of the next one.
            tick=active=0;
            refPower=wetPower=0;
            target=1;
            follow=m.hitSlew;
        } else {
            if(active<.05*m.rate) ++active;
            if(active==1) window=m.shortDecay;
            refPower=window*refPower+ref;
            wetPower=window*wetPower+signal;
            if(++tick>=m.interval) {
                tick=0;
                // Smooth the falling envelope twice to avoid reacting to
                // each zero crossing of a sustained bass note.
                bool hit=active<.003*m.rate || recent>2.4*average;
                bool changing=hit || active<.045*m.rate || envelope<.45*average;
                window=changing?m.shortDecay:m.longDecay;
                follow=hit?m.hitSlew:changing?m.tailSlew:m.sustainSlew;
                if(refPower>1.e-10 && wetPower>1.e-10)
                    target=std::clamp(std::sqrt(refPower/wetPower),.35,1./m.nominal);
            }
        }
        correction+=follow*(target-correction);
        return std::min(1.,m.nominal*correction);
    }

    double process(const Pair& dry,const Pair& wet,int channels,const Settings& s,bool useResampled) {
        const auto& m=s.match;
        double ref=0,signal=0,input=0;
        for(int c=0;c<channels;++c) {
            double u=dry[c];
            input+=u*u;
            double line=resampled[c].result[1];
            if(!useResampled) {
                if(s.emphasize) u=pre[c].process(u,m.pre);
                double d=std::tanh(u*s.drive)/s.drive-u;
                if(s.emphasize) d=post[c].process(d,m.post);
                line=dry[c]+d;
            }
            ref+=reference[c].energy(line,m);
            signal+=actual[c].energy(wet[c]*m.nominal,m);
        }
        if(s.mode==Tape || s.mode==ColorTube)
            return matchEnvelope(input,ref,signal,m);
        // Stop the averaging window in gaps. After a long rest, let the
        // next phrase establish its own level without learning filter tails.
        if (input>=1.e-10) quiet=0;
        else if (quiet<m.rate*.4) ++quiet;
        if(quiet>=m.rate*.4) {
            refPower=wetPower=0;
            target=1;
            tick=active=0;
        } else if(quiet<.002*m.rate) {
            refPower=m.decay*refPower+ref;
            wetPower=m.decay*wetPower+signal;
            if(++tick==32) {
                tick=0;
                if(refPower>1.e-9 && wetPower>1.e-9) {
                    target=std::clamp(std::sqrt(refPower/wetPower),.35,1./m.nominal);
                    // Ignore differences below 0.05 dB on unity-gain modes.
                    // This keeps quiet, unclipped signals bit-transparent.
                    if(m.nominal==1 && target>.99426) target=1;
                    if(active<.35*m.rate) active+=32;
                }
            }
        }
        // Settle quickly within the mode crossfade, then slow the response
        // so the gain doesn't chase individual notes in a phrase.
        double speed=active<.012*m.rate?m.initialSlew:active<.35*m.rate?m.settle:m.slew;
        correction+=speed*(target-correction);
        return std::min(1.,m.nominal*correction);
    }
};

struct Compressor {
    double power=0, gr=0, memory=0;
    void process(Pair& x,int channels,const Settings& s,Peaks& peaks) {
        const auto& c=s.compressor;
        double peak=std::abs(x[0]);
        if (channels==2) peak=std::max(peak,std::abs(x[1]));
        power+=c.powerRate*(peak*peak-power);
        if (power<1.e-24) power=0;
        if (c.fet) {
            // Sense the compressed level. Divide the attack step by the
            // closed-loop gain so even the fastest button stays stable.
            double key=c.all?std::sqrt(power):peak;
            double over=level(key*c.input)-gr-c.onset;
            double demand=compressionDb(over,c.loop,c.all?.5:2.);
            double releaseSpeed=c.releaseRate/(1+.075*memory);
            gr+=(demand-gr)*(demand>gr?c.attackRate:releaseSpeed);
        } else {
            double fast=compressionDb(level(peak)-s.thresh,s.slope,s.width);
            double average=compressionDb(level(std::sqrt(power))-s.thresh,s.slope,s.width);
            // Let the fast path start recovery as soon as a burst ends.
            double demand=fast+c.rmsWeight*std::min(2.,average-fast);
            gr+=(demand-gr)*(demand>gr?c.attackRate:c.releaseRate);
        }
        // A sustained note charges the slower recovery path. An isolated
        // transient releases quickly without leaving the same long tail.
        memory+=(gr-memory)*(gr>memory?c.memoryRate:c.tailRate);
        if (gr<1.e-12) gr=0;
        if (memory<1.e-12) memory=0;
        double reduction=gr+(c.fet?.08:.18)*std::max(0.,memory-gr);
        peaks.compression=std::max(peaks.compression,reduction);
        double g=gain(-reduction);
        if (c.fet) {
            if (c.blend==0) return;
            for (int i=0;i<channels;++i) {
                double wet=x[i]*c.input*g;
                wet=std::tanh(wet*c.color)/c.color*c.output;
                x[i]+=c.blend*(wet-x[i]);
            }
        } else {
            for (int i=0;i<channels;++i) x[i]*=g*s.compensation;
        }
    }
};

struct Chain {
    Settings s;
    std::array<FilterState,Settings::sectionCount> filters[2];
    std::array<bool,moduleCount> filterDirty{};
    Shaper drive[2], clip[2];
    DriveMatch match;
    NoiseGate gate;
    Compressor compressor;
    void clearResamplers() {
        match={};
        // Keep the base-rate history, replace only the old-rate FIR residual.
        for (auto* shaper:{&drive[0],&drive[1],&clip[0],&clip[1]}) {
            shaper->delta.fill(0);
            shaper->head=shaper->residual=0;
            shaper->pre=shaper->post={};
            shaper->colorState={};
        }
    }
    void resetFilters() {
        for (auto& channel:filters) channel.fill({});
        filterDirty.fill(false);
        for (auto& ref:match.resampled) ref.post={};
        for (auto& shaper:drive) {
            shaper.bias=0;
            shaper.pre=shaper.post={};
        }
    }
    Pair run(Pair x,int channels,const Fir& fir,Peaks& peaks,bool zeroLatency)
    {
        for (int c=0;c<channels;++c) x[c]*=s.in;
        for (int m:s.order) {
            if (m==Drive) {
                bool matchedOS=s.on[Drive] && s.os && s.mode!=Line;
                Pair dry{},wetBand{};
                for (int c=0;c<channels;++c) {
                    auto* ref=matchedOS?&match.resampled[c]:nullptr;
                    const double input=x[c];
                    x[c]=drive[c].process(input,s,fir,false,peaks,ref,zeroLatency);
                    dry[c]=zeroLatency?input:drive[c].history.back();
                    wetBand[c]=ref?x[c]-(dry[c]-ref->result[0]):x[c];
                }
                if (s.on[Drive]) {
                    double scale=s.mode==Line?1.:match.process(dry,wetBand,channels,s,matchedOS);
                    for(int c=0;c<channels;++c) {
                        double wet=matchedOS?x[c]+(scale-1)*wetBand[c]:x[c]*scale;
                        x[c]=(dry[c]+s.wet*(wet-dry[c]))*s.trim;
                    }
                }
            } else if (!s.on[m]) {
                if (m==Comp) compressor={};
            } else if (m==Gate) {
                gate.process(x,channels,s,peaks);
            } else if (m==Comp) {
                compressor.process(x,channels,s,peaks);
            } else {
                if (!s.hasFilters[m] && !filterDirty[m]) continue;
                int start=m==HP?0:m==LP?2:m==A?4:4+Settings::eqSize;
                int end=start+(m<=LP?2:Settings::eqSize);
                filterDirty[m]=s.hasFilters[m];
                for (int i=start;i<end;++i) {
                    const auto& b=s.sections[i];
                    if (b.isIdentity()) {
                        filters[0][i]=filters[1][i]={};
                        continue;
                    }
                    for (int c=0;c<channels;++c)
                        x[c]=filters[c][i].process(x[c],b);
                }
            }
        }
        for (int c=0;c<channels;++c) x[c]=clip[c].process(x[c],s,fir,true,peaks,nullptr,zeroLatency)*s.out;
        return x;
    }
};

class Engine {
    bool zeroLatency;
    Values processingValues(Values v) const {
        if (zeroLatency) v[liveOS]=v[renderOS]=0;
        return v;
    }
    double rate=48000, smooth=0;
    Fir fir{};
    Chain current{}, old{};
    Values now{}, target{};
    std::array<Pair,latency> delay{};
    int pos=0, fade=0, duration=0, tick=0;
    bool moving=false, fresh=true, offline=false;
    // Continuous parameters move on a short control ramp. Crossfade discrete
    // edits between two delay-aligned paths, coalescing rapid routing changes.
    void update()
    {
        bool switched=false;
        moving=false;
        for (int i=0;i<parameterCount;++i) {
            if (now[i]==target[i]) continue;
            if (specs[i].steps()) {
                if (fade) { moving=true; continue; }
                now[i]=target[i];
                switched=true;
            } else {
                double diff=target[i]-now[i];
                if (std::abs(diff)<1e-7) now[i]=target[i];
                else { now[i]+=smooth*diff; moving=true; }
            }
        }
        if (switched) {
            old=current;
            fade=duration;
            current.resetFilters();
        }
        int previous=current.s.os;
        int previousMode=current.s.mode;
        double previousDrive=current.s.drive;
        bool hadEmphasis=current.s.emphasize;
        bool wasFet=current.s.compressor.fet;
        current.s.update(now,rate,offline);
        if (previousMode!=current.s.mode || !current.s.on[Drive])
            current.match={};
        else if(hadEmphasis!=current.s.emphasize) {
            // Crossing zero emphasis while dragging must not empty the FIR
            // history or change the gain on a hit already in progress.
            if(current.s.os || current.s.mode==Tape || current.s.mode==ColorTube) {
                for(auto& ref:current.match.resampled) ref.post={};
                for(auto& f:current.match.pre) f={};
                for(auto& f:current.match.post) f={};
            } else current.match={};
        }
        else if (previousDrive!=current.s.drive && current.s.mode!=Line) {
            // Retire measurements from the previous drive setting as the
            // knob moves. Keep the actual gain continuous through automation.
            double retain=std::min(previousDrive,current.s.drive)/std::max(previousDrive,current.s.drive);
            current.match.refPower*=retain*retain;
            current.match.wetPower*=retain*retain;
            current.match.active=std::min(current.match.active,int(.05*rate));
        }
        if (previousMode!=current.s.mode || !current.s.on[Drive])
            for (auto& shaper:current.drive) shaper.colorState={};
        if (wasFet!=current.s.compressor.fet || !current.s.on[Comp]) current.compressor={};
        if (!current.s.on[Gate]) current.gate={};
        if (current.s.os!=previous) current.clearResamplers();
    }
public:
    explicit Engine(bool zero=false):zeroLatency(zero) {}
    double inputScale() const { return current.s.dry?1:current.s.in; }
    Peaks peaks;
    LevelMeter inputMeter,outputMeter;
    void prepare(double sr)
    {
        inputMeter.prepare(sr);
        outputMeter.prepare(sr);
        rate=sr;
        smooth=1-std::exp(-8/(.005*rate));
        duration=std::max(80,int(rate*.012));
        // The host can switch modes without calling prepare again.
        fir.prepare();
    }
    void setLatencyMode(bool zero,const Values& v,bool render)
    {
        if (zero==zeroLatency) return;
        // Never blend two paths with different delays or reuse stale FIR history.
        zeroLatency=zero;
        reset(v,render);
    }
    void reset(const Values& v,bool render=false)
    {
        offline=render && !zeroLatency;
        current={}; old={}; peaks={}; delay.fill({});
        inputMeter.reset();
        outputMeter.reset();
        now=target=processingValues(v);
        current.s.update(now,rate,offline);
        pos=fade=tick=0; moving=false; fresh=true;
    }
    void set(const Values& v,bool render=false)
    {
        if (zeroLatency && (v[liveOS]!=0 || v[renderOS]!=0)) {
            // Ignore host/preset oversampling values even in offline processing.
            const auto effective=processingValues(v);
            setEffective(effective,false);
        } else {
            setEffective(v,render && !zeroLatency);
        }
    }
private:
    void setEffective(const Values& v,bool render)
    {
        if (offline!=render) reset(v,render);
        if (fresh) {
            now=target=v;
            current.s.update(now,rate,offline);
            fresh=false;
        } else if (v!=target) {
            target=v; moving=true;
        }
    }
public:
    Pair process(Pair x,int channels)
    {
        fresh=false;
        if (tick==0 && moving) update();
        tick=(tick+1)%8;
        Pair dry=x;
        if (!zeroLatency) {
            dry=delay[pos];
            delay[pos]=x;
            pos=(pos+1)%latency;
        }
        const int right=channels==2?1:0;
        const double scale=inputScale();
        inputMeter.push(x[0]*scale,x[right]*scale);
        Pair y=current.s.dry?dry:current.run(x,channels,fir,peaks,zeroLatency);
        if (fade) {
            Peaks ignore;
            auto prev=old.s.dry?dry:old.run(x,channels,fir,ignore,zeroLatency);
            double blend=double(fade--)/duration;
            for (int c=0;c<channels;++c) y[c]+=blend*(prev[c]-y[c]);
        }
        for (int c=0;c<channels;++c) {
            if (!std::isfinite(y[c])) { current.resetFilters(); y[c]=0; }
        }
        outputMeter.push(y[0],y[right]);
        return y;
    }
};
} // namespace dundastrip
