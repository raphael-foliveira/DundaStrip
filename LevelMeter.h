#pragma once

#include <algorithm>
#include <cmath>

namespace dundastrip {

struct Levels {
    double left=0, right=0, vu=0;
};

// One tap per stage. Average the rectified channels so opposite polarities
// cannot cancel. A sine with a peak of -18 dBFS settles at 0 VU (unity).
struct LevelMeter {
    Levels reading{};
    double first=0, coefficient=0;
    static constexpr double fullScale=1.4125375446227544; // +3 VU
    static constexpr double calibration=12.47727873374376; // pi/2 * 10^(18/20)

    void prepare(double rate) {
        coefficient=-std::expm1(-1./(.045*rate));
        reset();
    }
    void reset() { reading={}; first=0; }
    void beginBlock() { reading.left=reading.right=0; }
    void push(double left,double right) {
        const double l=std::abs(left), r=std::abs(right);
        reading.left=std::max(reading.left,l);
        reading.right=std::max(reading.right,r);
        // Two damped stages reach 99% in about 300 ms. Run in audio time,
        // independent of the editor refresh rate and host buffer size.
        const double target=(l+r)*(.5*calibration);
        first+=coefficient*(target-first);
        reading.vu+=coefficient*(first-reading.vu);
    }
};

} // namespace dundastrip
