#pragma once
#include <algorithm>
#include <cmath>

namespace dundastrip {

// Visual ballistics only. A pair of damped stages keeps short hits visible
// and lets the needle coast back to rest independently of compressor timing.
struct ReductionMeter {
    double position=0, drive=0, last=-1;
    static double deflection(double db)
    {
        // Expand the first few dB while leaving room for heavy limiting.
        return std::log1p(std::clamp(db,0.,20.)/4.)/std::log(6.);
    }
    bool update(double db,double now)
    {
        const double dt=last<0?.04:std::clamp(now-last,0.,.25);
        last=now;
        const double target=deflection(db);
        const double previous=position;
        if (target==position && target==drive) return false;
        const double t=dt/(target>drive?.026:.064);
        const double decay=std::exp(-t);
        position=target+(position-target+(drive-target)*t)*decay;
        drive=target+(drive-target)*decay;
        if (std::abs(position-target)<.0001 && std::abs(drive-target)<.0001)
            position=drive=target;
        return previous!=position;
    }
};

} // namespace dundastrip
