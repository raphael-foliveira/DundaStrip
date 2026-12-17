#pragma once
#include "Params.h"

namespace dundastrip {
constexpr double pi=3.14159265358979323846;
constexpr int latency=40;
inline double gain(double decibels) { return std::pow(10.,decibels*.05); }
inline double level(double x) { return 20*std::log10(std::max(1e-12,x)); }

// Shelf, bell, clip curves and FIR design adapted from DundasDSP PeakShifter.
struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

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
inline double compressionDb(double over,double slope,double width)
{
    if (over<=-.5*width) return 0;
    if (over>=.5*width) return slope*over;
    double d=over+.5*width;
    return slope*d*d/(2*width);
}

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
    int mode=0;
    int os=0;
    bool emphasize=false;
    Biquad preShelf{}, postShelf{};
    double in=1, out=1, limit=1, drive=1, wet=1, trim=1, dc=0;
    double compensation=1, thresh=0, slope=0, att=0, rel=0, width=0;
    void update(const Values& v,double rate,bool offline=false)
    {
        auto p=[&](int i){ return plain(i,v[i]); };
        dry=v[bypass]>=.5;
        order=signalFlow(v);
        for (int i=0;i<moduleCount;++i) on[i]=v[powerId(i)]>=.5;
        if (on[Gate]) {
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
            auto c=butter(rate,p(hpHz+i*2),1+int(p(hpSlope+i*2)),i==0);
            sections[2*i]=c[0];
            sections[2*i+1]=c[1];
            for (int n=0;n<6;++n) {
                auto pair=v[eqModeA+i]<.5 ? bandSections(v,band(i,n),rate)
                    : n<4 ? consoleEq::sections(v,consoleBand(i,n),n,rate) : Cut{};
                int offset=4+eqSize*i+2*n;
                sections[offset]=pair[0];
                sections[offset+1]=pair[1];
            }
        }
        in=(v[polarity]>=.5?-1:1)*gain(p(inputGain)); out=gain(p(output)); limit=gain(p(ceiling));
        clipping=v[clipOn]>=.5; hard=v[shape]>=.5;
        mode=int(p(character)); drive=gain(p(amount)); wet=p(mix)*.01; trim=gain(p(makeup));
        os=int(p(offline?renderOS:liveOS));
        emphasize=on[Drive] && v[emphasisOn]>=.5 && v[emphasisGain]!=.5;
        if (emphasize) {
            const double f=std::min(rate*.45,p(emphasisHz));
            preShelf=shelfSection(rate*(1<<os),f,p(emphasisGain),std::sqrt(.5),false);
            postShelf=preShelf.inverse();
        }
        dc=1-std::exp(-2*pi*7/(rate*(1<<os)));
        compensation=gain(p(compMakeup));
        thresh=p(threshold);
        slope=v[ratio]>=1. ? 1. : 1.-1./p(ratio);
        width=p(knee);
        att=1-std::exp(-1000/(rate*p(attack)));
        rel=1-std::exp(-1000/(rate*p(release)));
    }
};
struct Peaks { double input=0, output=0, reduction=0, compression=0, saturation=0, openness=0; };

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
// Oversample only the nonlinear residual. A purely linear signal comes back
// unchanged, including its top octave, after a 20 sample delay at each stage.
struct Shaper {
    FilterState pre{},post{};
    std::array<double,21> history{};
    std::array<double,2*maxTaps> delta{};
    int head=0;
    double bias=0;
    double process(double x,const Settings& s,const Fir& fir,bool final,Peaks& peaks)
    {
        std::copy_backward(history.begin(),history.end()-1,history.end());
        history[0]=x;
        double delayed=history.back(), correction=0;
        bool active=final?s.clipping:s.on[Drive];
        const bool emphasis=!final && s.emphasize;
        if (!emphasis) { pre={}; post={}; }
        double limit=final?s.limit:1/s.drive;
        const int factor=1<<s.os;
        const int taps=20*factor+1;
        const double* kernel=fir.coefficients(s.os);
        for (int phase=0;phase<factor;++phase) {
            double d=0, u=0;
            if (active) {
                if (factor==1) u=delayed;
                else {
                    for (int i=phase;i<taps;i+=factor) u+=history[i/factor]*kernel[i];
                    u*=factor;
                }
                if (emphasis) u=pre.process(u,s.preShelf);
                if (!final && s.mode<2) {
                    double z=u*s.drive;
                    if (s.mode==0) {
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
                    bool hard=final?s.hard:s.mode==3;
                    d=(hard?hardClip(u,limit):softClip(u,limit))-u;
                    if (final && d!=0)
                        peaks.reduction=std::max(peaks.reduction,std::abs(d/u));
                }
            }
            // Compare the mixed transfer to unity before trim and DC removal.
            // A tube's expanding half-cycle is not attenuation.
            if (active && !final && std::abs(u)>1.e-7)
                peaks.saturation=std::max(peaks.saturation,-s.wet*d/u);
            if (active && !final && s.mode==1) d-=bias;
            // PeakShifter's matched pair at the internal sample rate:
            // H^-1(shape(Hx)) = x + H^-1(shape(Hx) - Hx).
            // Only the nonlinear difference needs the inverse shelf. This
            // leaves the dry signal and unclipped samples free of EQ drift.
            if (emphasis) d=post.process(d,s.postShelf);
            if (factor==1) { correction=d; break; }
            head=(head+taps-1)%taps;
            delta[head]=delta[head+taps]=d;
            if (phase==0 && active)
                for (int i=0;i<taps;++i) correction+=delta[head+i]*kernel[i];
        }
        if (!active) return delayed;
        if (!final) return (delayed+s.wet*correction)*s.trim;
        // Enforce the sample ceiling even when decimation overshoots.
        double y=delayed+correction;
        if (std::abs(y)>limit)
            peaks.reduction=std::max(peaks.reduction,1-limit/std::abs(y));
        return hardClip(y,limit);
    }
};

struct Chain {
    Settings s;
    std::array<FilterState,Settings::sectionCount> filters[2];
    Shaper drive[2], clip[2];
    NoiseGate gate;
    double gr=0;
    void clearResamplers() {
        // Keep the base-rate history, replace only the old-rate FIR residual.
        for (auto* shaper:{&drive[0],&drive[1],&clip[0],&clip[1]}) {
            shaper->delta.fill(0);
            shaper->head=0;
            shaper->pre=shaper->post={};
        }
    }
    void resetFilters() {
        for (auto& channel:filters) channel.fill({});
        for (auto& shaper:drive) {
            shaper.bias=0;
            shaper.pre=shaper.post={};
        }
    }
    Pair run(Pair x,int channels,const Fir& fir,Peaks& peaks)
    {
        for (int c=0;c<channels;++c) x[c]*=s.in;
        for (int m:s.order) {
            if (m==Drive) {
                for (int c=0;c<channels;++c) x[c]=drive[c].process(x[c],s,fir,false,peaks);
            } else if (!s.on[m]) {
                if (m==Comp) gr=0;
            } else if (m==Gate) {
                gate.process(x,channels,s,peaks);
            } else if (m==Comp) {
                // Feed-forward, stereo-linked peak detector, exponential time
                // constants on gain reduction in dB. No sidechain lookahead.
                double peak=std::max(std::abs(x[0]),std::abs(x[1]));
                double dest=compressionDb(level(peak)-s.thresh,s.slope,s.width);
                gr+=(dest>gr?s.att:s.rel)*(dest-gr);
                if (gr<1e-12) gr=0;
                double g=gain(-gr)*s.compensation;
                for (int c=0;c<channels;++c) x[c]*=g;
                peaks.compression=std::max(peaks.compression,gr);
            } else {
                int start=m==HP?0:m==LP?2:m==A?4:4+Settings::eqSize;
                int end=start+(m<=LP?2:Settings::eqSize);
                for (int i=start;i<end;++i) {
                    const auto& b=s.sections[i];
                    if (b.b0==1 && b.b1==0 && b.a1==0 && b.b2==0 && b.a2==0) {
                        filters[0][i]=filters[1][i]={};
                        continue;
                    }
                    for (int c=0;c<channels;++c)
                        x[c]=filters[c][i].process(x[c],b);
                }
            }
        }
        for (int c=0;c<channels;++c) x[c]=clip[c].process(x[c],s,fir,true,peaks)*s.out;
        return x;
    }
};

class Engine {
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
        current.s.update(now,rate,offline);
        if (!current.s.on[Gate]) current.gate={};
        if (current.s.os!=previous) current.clearResamplers();
    }
public:
    double inputScale() const { return current.s.dry?1:current.s.in; }
    Peaks peaks;
    void prepare(double sr)
    {
        rate=sr;
        smooth=1-std::exp(-8/(.005*rate));
        duration=std::max(80,int(rate*.012));
        fir.prepare();
    }
    void reset(const Values& v,bool render=false)
    {
        offline=render;
        current={}; old={}; peaks={}; delay.fill({});
        now=target=v;
        current.s.update(now,rate,offline);
        pos=fade=tick=0; moving=false; fresh=true;
    }
    void set(const Values& v,bool render=false)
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
    Pair process(Pair x,int channels)
    {
        fresh=false;
        if (tick==0 && moving) update();
        tick=(tick+1)%8;
        Pair dry=delay[pos];
        delay[pos]=x;
        pos=(pos+1)%latency;
        for (int c=0;c<channels;++c)
            peaks.input=std::max(peaks.input,std::abs(x[c]*inputScale()));
        Pair y=current.s.dry?dry:current.run(x,channels,fir,peaks);
        if (fade) {
            Peaks ignore;
            auto prev=old.s.dry?dry:old.run(x,channels,fir,ignore);
            double blend=double(fade--)/duration;
            for (int c=0;c<channels;++c) y[c]+=blend*(prev[c]-y[c]);
        }
        for (int c=0;c<channels;++c) {
            if (!std::isfinite(y[c])) { current.resetFilters(); y[c]=0; }
            peaks.output=std::max(peaks.output,std::abs(y[c]));
        }
        return y;
    }
};
} // namespace dundastrip
