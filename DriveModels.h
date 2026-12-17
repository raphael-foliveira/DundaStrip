#pragma once
#include <algorithm>
#include <cmath>

namespace dundastrip {

// Drive is normalized over the existing 0-36 dB control. Interpolate the
// calibration only on parameter updates, never allocate in the audio path.
inline double driveCalibration(const double (&a)[21],double drive) {
    int i=std::min(19,int(drive*20));
    double t=drive*20-i,delta=a[i+1]-a[i];
    // Hermite interpolation with zero slope on either side of a plateau.
    auto tangent=[](double x,double y){return x*y>0?2*x*y/(x+y):0.;};
    double l=i?tangent(a[i]-a[i-1],delta):delta;
    double r=i<19?tangent(delta,a[i+2]-a[i+1]):delta;
    return a[i]+t*(l+t*(3*delta-2*l-r+t*(l+r-2*delta)));
}

struct TapeCurve {
    double scale=1, bend=1, limit=1, linear=1;
    void set(double drive) {
        // Small-signal gain, maximum output, and curvature of the first
        // rounding stage, fitted at 5% intervals using ramp and sine tests.
        constexpr double gains[]={1.127,1.1276,1.1287,1.1303,1.1324,1.1355,1.1398,1.146,1.1548,1.1673,1.1855,1.2118,1.2502,1.3077,1.3953,1.5345,1.767,2.1,2.496,2.9664,3.5254};
        constexpr double limits[]={.99691,.94584,.86008,.76251,.66539,.57487,.49361,.4224,.36103,.30882,.26493,.22848,.19874,.17513,.15738,.14568,.14121,.14121,.14121,.14121,.14121};
        constexpr double bends[]={.630,.624,.573,.506,.438,.380,.327,.278,.236,.203,.175,.150,.130,.115,.104,.095,.092,.092,.092,.092,.092};
        linear=driveCalibration(gains,drive);
        limit=driveCalibration(limits,drive);
        bend=driveCalibration(bends,drive);
        scale=linear*bend/limit;
    }
    double process(double u) const {
        constexpr double quarter=1.5707963267948966;
        double x=std::sin(std::clamp(u*scale,-quarter,quarter))/bend;
        return limit*std::sin(std::clamp(x,-quarter,quarter));
    }
};

struct ColorCurve {
    // Cubic Hermite splines fitted to the odd and even harmonics of
    // stepped 1 kHz sines. Interpolate between drive settings, then
    // combine both parts into one polynomial per interval and polarity.
    static constexpr double knots[]={0,.18,.36,.55,.72,.85,1,1.2,1.48,1.95,2.65,3.6,5.2,8,12.5,17,24};
    static constexpr int count=sizeof(knots)/sizeof(knots[0]);
    struct Cubic { double a,b,c,d; };
    Cubic curves[2][count]{};
    double input=1,output=1;
    void set(double drive) {
        static constexpr double shape[][count]={
            {0,.17845,.3493,.51068,.62955,.69337,.74337,.76975,.79972,.81496,.80892,.80892,.80892,.80892,.80892,.80892,.80892},
            {0,-.00558,-.02063,-.04002,-.05279,-.04514,-.0339,.01057,.03188,.0536,.05456,.05456,.05456,.05456,.05456,.05456,.05456},
            {0,.17918,.35415,.5285,.66997,.76374,.84663,.9247,.99109,1.04151,1.06804,1.0617,1.0617,1.0617,1.0617,1.0617,1.0617},
            {0,-.00569,-.0218,-.04635,-.07038,-.08401,-.08709,-.07367,-.04409,.00429,.03066,.03615,.03615,.03615,.03615,.03615,.03615},
            {0,.17955,.35677,.53825,.69195,.80216,.90194,1.01344,1.11824,1.22924,1.29116,1.30297,1.31834,1.31834,1.31834,1.31834,1.31834},
            {0,-.00575,-.02245,-.04997,-.08022,-.10469,-.11458,-.12163,-.10882,-.08354,-.06331,-.07305,-.08444,-.08444,-.08444,-.08444,-.08444},
            {0,.17975,.35822,.54351,.70437,.82203,.93439,1.06096,1.18942,1.33288,1.42268,1.44994,1.47953,1.47953,1.47953,1.47953,1.47953},
            {0,-.00578,-.02281,-.05189,-.0859,-.11426,-.13225,-.14699,-.1471,-.13181,-.12433,-.15081,-.17585,-.17585,-.17585,-.17585,-.17585},
            {0,.17986,.35902,.54637,.71135,.83293,.95301,1.0864,1.22913,1.38907,1.49485,1.52964,1.57354,1.63298,1.63298,1.63298,1.63298},
            {0,-.0058,-.02301,-.05292,-.08905,-.11974,-.14269,-.16109,-.16849,-.15699,-.16017,-.19263,-.23187,-.29164,-.29164,-.29164,-.29164},
            {0,.17988,.35937,.5477,.71523,.83766,.96356,1.0982,1.2496,1.41833,1.53103,1.5724,1.62015,1.69426,1.80559,1.80559,1.80559},
            {0,-.0058,-.0231,-.05337,-.09094,-.12241,-.14852,-.16797,-.17858,-.17054,-.17838,-.21399,-.25864,-.33109,-.44093,-.44093,-.44093},
            {0,.17995,.35964,.54855,.717,.83992,.96828,1.10428,1.25944,1.4322,1.54911,1.59288,1.64333,1.72151,1.84593,1.90917,1.90917},
            {0,-.00581,-.02316,-.0536,-.09186,-.12295,-.15127,-.17055,-.18308,-.17769,-.18649,-.22384,-.27079,-.34819,-.46323,-.52617,-.52617},
            {0,.17996,.35973,.54894,.71756,.84205,.96978,1.109,1.26353,1.43869,1.55881,1.60333,1.65515,1.73536,1.8663,1.93463,1.93463},
            {0,-.00581,-.02319,-.05376,-.09181,-.12434,-.15203,-.1726,-.18547,-.18198,-.19008,-.22912,-.27715,-.35554,-.47633,-.54235,-.54235},
            {0,.17997,.35978,.54914,.7178,.84353,.97017,1.11184,1.26548,1.44159,1.56434,1.60834,1.66165,1.74171,1.87784,1.94484,1.93522},
            {0,-.00581,-.0232,-.0538,-.09174,-.12555,-.15182,-.17456,-.18618,-.1847,-.19136,-.23188,-.28078,-.35825,-.48533,-.55164,-.54151},
            {0,.17998,.3598,.54925,.71775,.84472,.96899,1.11337,1.26554,1.44321,1.56639,1.60975,1.66444,1.74296,1.88421,1.94328,1.94056},
            {0,-.00581,-.0232,-.05383,-.09181,-.12622,-.15063,-.17522,-.18601,-.1858,-.19129,-.23266,-.2824,-.35722,-.49204,-.54887,-.54716},
            {0,.17998,.35977,.54926,.71777,.8445,.96881,1.1135,1.26615,1.44467,1.56707,1.6103,1.66562,1.74438,1.88611,1.94265,1.94291},
            {0,-.00582,-.02321,-.05385,-.09204,-.12549,-.15112,-.17481,-.18783,-.1852,-.19168,-.23326,-.28313,-.35763,-.49468,-.54549,-.54919}
        };
        static constexpr double gains[]={1.23014,1.22986,1.22987,1.22986,1.22983,1.22986,1.22987,1.22986,1.22984,1.2332,1.25501,1.29595,1.35784,1.4429,1.55507,1.70066,1.8896,2.13847,2.44886,2.80867,3.22189};
        int row=std::min(9,int(10*drive))*2;
        input=std::pow(10.,1.3*drive);
        output=driveCalibration(gains,drive)/input;
        for(int side=0;side<2;++side){
            double y[count],slope[count];
            for(int i=0;i<count;i++){
                auto value=[&](int r){return shape[r][i]+(side?-1.:1.)*shape[r+1][i];};
                y[i]=value(row)+(drive*10-row*.5)*(value(row+2)-value(row));
            }
            slope[0]=1; slope[count-1]=0;
            for(int i=1;i<count-1;i++)
                slope[i]=(y[i+1]-y[i-1])/(knots[i+1]-knots[i-1]);
            for(int i=0;i<count-1;i++){
                double h=knots[i+1]-knots[i],m=(y[i+1]-y[i])/h;
                curves[side][i]={y[i],slope[i],(3*m-2*slope[i]-slope[i+1])/h,
                                 (slope[i]+slope[i+1]-2*m)/(h*h)};
            }
            curves[side][count-1]={y[count-1],0,0,0};
        }
    }
    double process(double x) const {
        const double v=std::min(std::abs(x)*input,knots[count-1]);
        int i=0;
        while(i<count-1 && v>knots[i+1]) ++i;
        const auto& p=curves[x<0][i];
        double t=v-knots[i];
        return (p.a+t*(p.b+t*(p.c+t*p.d)))*(x<0?-output:output);
    }
};
} // namespace dundastrip
