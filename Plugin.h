#pragma once

#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "Analyzer.h"
#include "LevelMeter.h"
#include <atomic>
#include <cmath>
#include <algorithm>

namespace dundastrip {

struct MeterReading {
    double reduction;
    Levels input,output;
    double compression,saturation,openness;
};

inline void publishPeak(std::atomic<float>& slot,double value) {
    auto pending=slot.load(std::memory_order_relaxed);
    const float peak=static_cast<float>(value);
    while (peak>pending && !slot.compare_exchange_weak(pending,peak,std::memory_order_relaxed)) {}
}

// Peaks accumulate between editor polls. The VU already has ballistics, so
// only its latest position matters. Negative means no new audio arrived.
struct MeterPort {
    std::atomic<float> left{0},right{0},vu{-1};
    void publish(const Levels& v) {
        publishPeak(left,v.left);
        publishPeak(right,v.right);
        if (v.vu>=0) vu.store(float(std::min(v.vu,LevelMeter::fullScale)),std::memory_order_relaxed);
    }
    Levels consume() {
        return {left.exchange(0,std::memory_order_relaxed),
                right.exchange(0,std::memory_order_relaxed),
                vu.exchange(-1,std::memory_order_relaxed)};
    }
};

// Sample peak in dBFS. Fast attack, 30 dB/s fall, separate peak marker.
struct PeakDisplay {
    double level = -60, held = -60, until = 0, last = 0;
    bool update(double peak, double now)
    {
        const double db = 20 * std::log10(std::max(0.001, peak));
        const double previous = level, oldHeld = held;
        level = std::max(db, level - 30 * std::max(0.0, now - last));
        last = now;
        if (db >= held || now >= until) {
            held = db;
            until = now + 0.8;
        }
        return previous != level || oldHeld != held;
    }
};

class Controller final : public Steinberg::Vst::EditController {
public:
    static Steinberg::FUnknown* create(void*) { return static_cast<Steinberg::Vst::IEditController*>(new Controller); }
    void toggleLatency();
    bool isZeroLatency() const { return zeroLatency; }
    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID id,
                                                   Steinberg::Vst::ParamValue value) override;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString type) override;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage* message) override;
    double curveSampleRate() const { return sampleRate.load(std::memory_order_relaxed); }
    MeterReading pollMeters(int mode=scopeOff,bool pollAnalyzer=true);
    bool readSpectrum(int mode,Spectrum& result) {
        if (available.exchange(scopeOff,std::memory_order_acquire)!=mode || !mode) return false;
        for (int i=0;i<spectrumSize;++i) result[i]=spectrum[i].load(std::memory_order_relaxed);
        return true;
    }

private:
    void latencyChanged(bool zero,bool userEdit);
    bool zeroLatency=false;
    std::array<std::atomic<float>,spectrumSize> spectrum{};
    std::atomic<int> available{scopeOff};
    std::atomic<double> sampleRate {48000.0};
    std::atomic<float> clipReduction {0.0f};
    MeterPort inputMeter,outputMeter;
    std::atomic<float> compPeak {0}, drivePeak {0}, gatePeak {0};
};

} // namespace dundastrip
