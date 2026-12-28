#include "Plugin.h"
#include "Dsp.h"
#include "base/source/fstreamer.h"
#include "pluginterfaces/base/fstrdefs.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "public.sdk/source/main/pluginfactory.h"

#include <atomic>
#include <cstring>
#include <limits>
#include <xmmintrin.h>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace dundastrip {

const FUID processorId(0x6CD9C06C, 0x7CFB49D1, 0xBC1C19C0, 0xFD24DF79);
const FUID controllerId(0xDA59D661, 0xE9BF479A, 0xBDCD720F, 0x8D24926E);
// A private per-instance setting, deliberately outside the automation list.
constexpr char trackingOn[]="DundaStrip.TrackingOn";
constexpr char trackingOff[]="DundaStrip.TrackingOff";
constexpr int32 stateVersion=15;
constexpr char curveRateMessage[] = "DundaStrip.CurveSampleRate";
constexpr const char* requests[]={"DundaStrip.Meters","DundaStrip.Input","DundaStrip.Output"};
constexpr char fastMeters[]="DundaStrip.LevelsOnly";
constexpr char clipMeterResponse[] = "DundaStrip.ClipMeterResponse";

static bool readState(IBStream* state, Values& values,bool& zero)
{
    if (!state)
        return false;
    IBStreamer stream(state, kLittleEndian);
    int32 version = 0;
    if (!stream.readInt32(version) || (version<1 || version>stateVersion))
        return false;
    values=defaults;
    // Older presets used fixed 2x on both nonlinear stages.
    if (version<3) values[liveOS]=values[renderOS]=1./3;
    const int count=version==1?int(compMakeup):version==2?int(liveOS):
                    version<5?int(polarity):version==5?int(gateHold):
                    version==6?int(emphasisGain):version==7?int(bandSlopes):
                    version==8?int(eqModeA):version==9?int(compMode):
                    version<=12?int(consoleModelA):int(parameterCount);
    for (int i=0;i<count;++i) {
        double value;
        if (!stream.readDouble(value) || !std::isfinite(value))
            return false;
        // Both ranges originally spanned +/-18 dB. Preserve the saved dB value.
        if ((version==1 && i>=bands && (i-bands)%5==db) ||
            (version==7 && i==emphasisGain))
            value=.5+.75*(std::clamp(value,0.,1.)-.5);
        if (version<4 && i==ratio && value>ratioPivot)
            value=specs[ratio].norm(std::pow(20.,std::min(1.,value)));
        // Restore the previous four-choice interpretation first. In particular
        // the six-mode Tube and Soft positions (.4 and .6) now bracket Cubic.
        if (version<15 && i==character) {
            if (std::abs(value-.2)<1.e-6) value=specs[character].norm(Tanh); // Tape
            else if (std::abs(value-.8)<1.e-6) value=specs[character].norm(BiasedTanh); // Color Tube
            else value=std::round(std::clamp(value,0.,1.)*3.)/3.;
        }
        values[i]=snap(i,std::clamp(value,0.,1.));
    }
    // The private v13 prototype had separate G controls after the model
    // switches. Import the selected bank, fitting extended mids to the new range.
    if (version==13) {
        double bank[24];
        for (auto& x:bank) {
            if (!stream.readDouble(x) || !std::isfinite(x)) return false;
            x=std::clamp(x,0.,1.);
        }
        for (int side:{0,1}) if (values[consoleModelA+side]>=.5) {
            int k=10*side;
            for (int n=0;n<4;++n) {
                const int base=consoleBand(side,n);
                values[base+consoleGain]=bank[k++];
                double f=bank[k++];
                if (!outerBand(n) && bank[20+side*2+n-1]>=.5) {
                    const auto& scale=specs[base+consoleHz];
                    f=scale.norm(scale.plain(f)*(n==1?1./3:3.));
                }
                values[base+consoleHz]=f;
                values[base+consoleShape]=outerBand(n)?0.:bank[k++];
            }
        }
    }
    int32 mode=0;
    if (version>=12 && (!stream.readInt32(mode) || (mode!=0 && mode!=1)))
        return false;
    zero=mode!=0;
    // Older states stored a dormant B band under each link. Capture the
    // audible settings once on import, then allow independent edits.
    for (int n=0;n<6;++n) {
        if (version<=6 && values[legacyLinks+n]>=.5) {
            for (int field=enabled;field<=q;++field) {
                double a=values[band(0,n,field)];
                values[band(1,n,field)]=field==db?1.-a:a;
            }
        }
        values[legacyLinks+n]=0;
    }
    // Keep the v9 parameter layout. A previously bypassed band recalled
    // flat must stay flat, even if it had a nonzero gain behind its switch.
    for (int base=consoleBands;base<compMode;base+=4) {
        if (values[base]<.5) values[base+consoleGain]=defaults[base+consoleGain];
        values[base]=1;
    }
    return true;
}

class Processor final : public AudioEffect {
public:
    Processor()
    {
        setControllerClass(controllerId);
        store(defaults);
    }
    static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new Processor); }

    tresult PLUGIN_API initialize(FUnknown* context) override
    {
        const auto status = AudioEffect::initialize(context);
        if (status != kResultOk)
            return status;
        addAudioInput(STR16("Input"), SpeakerArr::kStereo);
        addAudioOutput(STR16("Output"), SpeakerArr::kStereo);
        return kResultOk;
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* ins, int32 nIn,
                                         SpeakerArrangement* outs, int32 nOut) override
    {
        if (nIn != 1 || nOut != 1 || ins[0] != outs[0] ||
            (ins[0] != SpeakerArr::kMono && ins[0] != SpeakerArr::kStereo))
            return kResultFalse;
        return AudioEffect::setBusArrangements(ins, nIn, outs, nOut);
    }

    tresult PLUGIN_API canProcessSampleSize(int32 size) override
    {
        return size == kSample32 || size == kSample64 ? kResultTrue : kResultFalse;
    }

    uint32 PLUGIN_API getLatencySamples() override
    {
        return zeroLatency.load()?0:latency;
    }

    uint32 PLUGIN_API getTailSamples() override
    {
        return getLatencySamples()+static_cast<uint32>(processSetup.sampleRate * 6.0);
    }

    tresult PLUGIN_API notify(IMessage* message) override
    {
        if (message && message->getMessageID()) {
            const auto* id=message->getMessageID();
            const bool zero=std::strcmp(id,trackingOn)==0;
            if (zero || std::strcmp(id,trackingOff)==0) {
                // Publish the new delay before the controller asks the host to query it.
                zeroLatency.store(zero);
                return sendMessageID(zero?trackingOn:trackingOff);
            }
            const bool levelsOnly=std::strcmp(id,fastMeters)==0;
            int mode=scopeOff;
            while (!levelsOnly && mode<=scopeOut && std::strcmp(id,requests[mode])!=0) ++mode;
            if (mode<=scopeOut) {
                if (auto reply = owned(allocateMessage())) {
                    if (auto* attributes = reply->getAttributes()) {
                        reply->setMessageID(clipMeterResponse);
                        attributes->setFloat("Reduction", peakReduction.exchange(0.0f, std::memory_order_relaxed));
                        attributes->setFloat("Drive",drivePeak.exchange(0,std::memory_order_relaxed));
                        attributes->setFloat("Gate",gatePeak.exchange(0,std::memory_order_relaxed));
                        attributes->setFloat("Comp", compPeak.exchange(0, std::memory_order_relaxed));
                        const auto in=inputMeter.consume(),out=outputMeter.consume();
                        attributes->setFloat("InputL",in.left);
                        attributes->setFloat("InputR",in.right);
                        attributes->setFloat("InputVU",in.vu);
                        attributes->setFloat("OutputL",out.left);
                        attributes->setFloat("OutputR",out.right);
                        attributes->setFloat("OutputVU",out.vu);
                        Spectrum bins{};
                        const double rate=analysisRate.load(std::memory_order_relaxed);
                        attributes->setFloat("Rate",rate);
                        if (!levelsOnly && analyzer.poll(mode,rate,bins)) {
                            attributes->setBinary(mode==scopeIn?"Pre":"Post",bins.data(),sizeof(bins));
                        }
                        return sendMessage(reply);
                    }
                }
                return kResultFalse;
            }
        }
        return AudioEffect::notify(message);
    }

    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override
    {
        if (!std::isfinite(setup.sampleRate) || setup.sampleRate <= 0)
            return kInvalidArgument;
        const auto status = AudioEffect::setupProcessing(setup);
        if (status == kResultOk) {
            analysisRate.store(setup.sampleRate,std::memory_order_relaxed);
            engine.prepare(setup.sampleRate);
            engine.reset(snapshot(),processSetup.processMode==kOffline);
            if (auto message = owned(allocateMessage())) {
                message->setMessageID(curveRateMessage);
                if (auto* attributes = message->getAttributes()) {
                    attributes->setFloat("Rate", setup.sampleRate);
                    sendMessage(message);
                }
            }
        }
        return status;
    }

    tresult PLUGIN_API setProcessing(TBool processing) override
    {
        drivePeak.store(0,std::memory_order_relaxed);
        gatePeak.store(0,std::memory_order_relaxed);
        compPeak.store(0, std::memory_order_relaxed);
        peakReduction.store(0.0f, std::memory_order_relaxed);
        inputMeter.consume();
        outputMeter.consume();
        if (processing)
            engine.reset(snapshot(),processSetup.processMode==kOffline);
        return kResultOk;
    }

    tresult PLUGIN_API getState(IBStream* state) override
    {
        if (!state)
            return kInvalidArgument;
        IBStreamer stream(state, kLittleEndian);
        const auto values = snapshot();
        return stream.writeInt32(stateVersion) && stream.writeDoubleArray(values.data(), parameterCount)
            && stream.writeInt32(zeroLatency.load()?1:0)
            ? kResultOk : kResultFalse;
    }

    tresult PLUGIN_API setState(IBStream* state) override
    {
        Values values;
        bool zero;
        if (!readState(state,values,zero))
            return kResultFalse;
        store(values);
        zeroLatency.store(zero);
        return kResultOk;
    }

    tresult PLUGIN_API process(ProcessData& data) override
    {
        auto values = snapshot();
        Automation automation(data.inputParameterChanges);
        if (data.numSamples <= 0 || data.numInputs == 0 || data.numOutputs == 0) {
            automation.apply(data.numSamples, values, parameters);
            return kResultOk;
        }
        automation.apply(0, values, parameters);
        if (data.symbolicSampleSize == kSample64)
            render(data, data.inputs[0].channelBuffers64, data.outputs[0].channelBuffers64, automation, values);
        else
            render(data, data.inputs[0].channelBuffers32, data.outputs[0].channelBuffers32, automation, values);
        return kResultOk;
    }

private:
    using AtomicValues = std::array<std::atomic<double>, parameterCount>;

    struct Point {
        IParamValueQueue* queue;
        ParamID id;
        int32 index,offset;
        ParamValue value;

        void next()
        {
            if (index >= queue->getPointCount() || queue->getPoint(index++, offset, value) != kResultOk)
                queue = nullptr;
        }
    };

    struct Automation {
        // Only initialize and visit the queues actually supplied by the host.
        // All storage stays on the stack, even for sample-accurate automation.
        std::array<Point, parameterCount> points;
        unsigned count=0;
        // Most samples have no host automation event, even in an automated block.
        static constexpr auto noOffset=std::numeric_limits<int32>::max();
        int32 nextOffset=noOffset;

        explicit Automation(IParameterChanges* changes)
        {
            if (!changes)
                return;
            const int32 numQueues=changes->getParameterCount();
            for (int32 i=0;i<numQueues && count<points.size();++i) {
                auto* queue = changes->getParameterData(i);
                if (!queue) continue;
                const auto id=queue->getParameterId();
                if (id>=parameterCount || retired(id)) continue;
                auto& point=points[count];
                point={queue,id,0,0,0.};
                point.next();
                if (point.queue) {
                    nextOffset=std::min(nextOffset,point.offset);
                    ++count;
                }
            }
        }

        bool apply(int32 sample, Values& values, AtomicValues& shared)
        {
            if (sample<nextOffset || nextOffset==noOffset)
                return false;
            bool changed = false;
            nextOffset=noOffset;
            for (unsigned i=0;i<count;++i) {
                auto& point=points[i];
                const auto id=point.id;
                while (point.queue && point.offset <= sample) {
                    if (std::isfinite(point.value)) {
                        values[id] = snap(id,std::clamp(point.value,0.,1.));
                        shared[id].store(values[id], std::memory_order_relaxed);
                        changed = true;
                    }
                    point.next();
                }
                if (point.queue) nextOffset=std::min(nextOffset,point.offset);
            }
            return changed;
        }
    };

    template<class Sample>
    void render(ProcessData& data, Sample** inputs, Sample** outputs, Automation& automation, Values& values)
    {
        const int channels = std::min({2, data.inputs[0].numChannels, data.outputs[0].numChannels});
        const uint64 inputSilence = data.inputs[0].silenceFlags;
        uint64 outputSilence = (uint64{1} << channels) - 1;
        const auto csr=_mm_getcsr();
        _mm_setcsr(csr | 0x8040); // Flush denormals just for this block.
        engine.peaks={};
        engine.inputMeter.beginBlock();
        engine.outputMeter.beginBlock();
        const bool offline=data.processMode==kOffline || processSetup.processMode==kOffline;
        // Only the processing thread touches the engine during playback.
        engine.setLatencyMode(zeroLatency.load(),values,offline);
        engine.set(values,offline);
        const int capture=analyzer.beginBlock();
        for (int i = 0; i < data.numSamples; ++i) {
            if (automation.apply(i,values,parameters)) engine.set(values,offline);
            Pair samples{};
            for (int ch=0;ch<channels;++ch) {
                if (!(inputSilence & (uint64{1} << ch)) && std::isfinite(inputs[ch][i]))
                    samples[ch]=inputs[ch][i];
            }
            auto frame=engine.process(samples,channels);
            if (capture) {
                const auto& tap=capture==scopeIn?samples:frame;
                const double scale=capture==scopeIn?engine.inputScale():1.;
                analyzer.push(tap[0]*scale,tap[channels==2?1:0]*scale);
            }
            for (int ch=0;ch<channels;++ch) {
                outputs[ch][i]=static_cast<Sample>(frame[ch]);
                if (outputs[ch][i]!=Sample{})
                    outputSilence &= ~(uint64{1} << ch);
            }
        }
        analyzer.endBlock();
        _mm_setcsr(csr);
        // Collect maxima across all audio blocks between editor polls.
        publishPeak(peakReduction,engine.peaks.reduction);
        publishPeak(drivePeak,engine.peaks.saturation);
        publishPeak(gatePeak,engine.peaks.openness);
        publishPeak(compPeak,engine.peaks.compression);
        inputMeter.publish(engine.inputMeter.reading);
        outputMeter.publish(engine.outputMeter.reading);
        data.outputs[0].silenceFlags = outputSilence;
    }

    Values snapshot() const
    {
        Values values;
        for (unsigned i = 0; i < parameterCount; ++i)
            values[i] = parameters[i].load(std::memory_order_relaxed);
        return values;
    }

    void store(const Values& values)
    {
        for (unsigned i = 0; i < parameterCount; ++i)
            parameters[i].store(values[i],std::memory_order_relaxed);
    }

    std::atomic<bool> zeroLatency{false};
    Engine engine;
    Analyzer analyzer;
    std::atomic<double> analysisRate{48000};
    AtomicValues parameters;
    std::atomic<float> peakReduction {0.0f};
    MeterPort inputMeter,outputMeter;
    std::atomic<float> compPeak {0}, drivePeak {0}, gatePeak {0};
};

class ControlParameter final : public RangeParameter {
    Controller& owner;
    const Spec& scale() const {
        const bool pink=isConsoleGain(info.id) &&
            owner.getParamNormalized(consoleModelA+consoleIndex(info.id)/4)>=.5;
        return controlSpec(info.id,pink);
    }
public:
    ControlParameter(const TChar* title, ParamID id, const TChar* unit,Controller& controller)
        : RangeParameter(title,id,unit,specs[id].low,specs[id].high,specs[id].initial,0,
                         ParameterInfo::kCanAutomate),owner(controller)
    {
        info.defaultNormalizedValue=defaults[id];
        setNormalized(defaults[id]);
        setPrecision(specs[id].unit=="Hz" ? 0 : 2);
    }
    ParamValue toPlain(ParamValue v) const override { return scale().plain(v); }
    ParamValue toNormalized(ParamValue v) const override { return scale().norm(v); }
    void toString(ParamValue v,String128 text) const override {
        if (info.id==ratio && v>=1.)
            UString(text,128).assign(STR16("∞"));
        else RangeParameter::toString(v,text);
    }
    bool fromString(const TChar* text,ParamValue& v) const override {
        if (isConsoleGain(info.id) && text) {
            double value=0;
            if (!UString(const_cast<TChar*>(text),tstrlen(text)).scanFloat(value) || !std::isfinite(value))
                return false;
            v=toNormalized(value);
            return true;
        }
        if (info.id==ratio && text && (tstrcmp(text,STR16("∞"))==0 ||
            tstrcmp(text,STR16("inf"))==0 || tstrcmp(text,STR16("Inf"))==0)) {
            v=1.; return true;
        }
        return RangeParameter::fromString(text,v);
    }
};

tresult PLUGIN_API Controller::initialize(FUnknown* context)
{
    const auto status=EditController::initialize(context);
    if (status!=kResultOk) return status;
    for (unsigned i=0;i<parameterCount;++i) {
        const auto& spec=specs[i];
        String128 title{}, unit{}, text{};
        UString(title,128).fromAscii(spec.title.c_str());
        UString(unit,128).fromAscii(spec.unit.c_str());
        if (retired(i))
            parameters.addParameter(title,nullptr,1,defaults[i],ParameterInfo::kIsHidden|ParameterInfo::kIsReadOnly,i);
        else if (i==bypass)
            parameters.addParameter(title,nullptr,1,0,ParameterInfo::kCanAutomate|ParameterInfo::kIsBypass,i);
        else if (spec.steps()) {
            auto* list=new StringListParameter(title,i,nullptr,ParameterInfo::kCanAutomate|ParameterInfo::kIsList);
            for (const auto& item:spec.options) {
                UString(text,128).fromAscii(item.c_str());
                list->appendString(text);
            }
            list->getInfo().defaultNormalizedValue=defaults[i];
            list->setNormalized(defaults[i]);
            parameters.addParameter(list);
        } else parameters.addParameter(new ControlParameter(title,i,unit,*this));
    }
    return kResultOk;
}

void Controller::toggleLatency()
{
    sendMessageID(zeroLatency?trackingOff:trackingOn);
}

void Controller::latencyChanged(bool zero,bool userEdit)
{
    if (zeroLatency==zero) return;
    zeroLatency=zero;
    if (componentHandler) componentHandler->restartComponent(kLatencyChanged);
    if (userEdit) setDirty(true);
}

tresult PLUGIN_API Controller::notify(IMessage* message)
{
    if (message && message->getMessageID()) {
        const auto* id=message->getMessageID();
        const bool zero=std::strcmp(id,trackingOn)==0;
        if (zero || std::strcmp(id,trackingOff)==0) {
            latencyChanged(zero,true);
            return kResultOk;
        }
    }
    if (message && message->getMessageID() && std::strcmp(message->getMessageID(), clipMeterResponse) == 0) {
        double peak = 0.0;
        if (auto* attributes = message->getAttributes()) {
            double rate=0;
            if (attributes->getFloat("Rate",rate)==kResultOk && rate>0 && std::isfinite(rate))
                sampleRate.store(rate,std::memory_order_relaxed);
            for (int mode:{scopeIn,scopeOut}) {
                const void* raw=nullptr;
                uint32 bytes=0;
                if (attributes->getBinary(mode==scopeIn?"Pre":"Post",raw,bytes)==kResultOk &&
                    raw && bytes==sizeof(Spectrum)) {
                    Spectrum bins;
                    std::memcpy(bins.data(),raw,bytes);
                    for (int i=0;i<spectrumSize;++i)
                        spectrum[i].store(std::isfinite(bins[i])?bins[i]:-96.f,std::memory_order_relaxed);
                    available.store(mode,std::memory_order_release);
                }
            }
            if (attributes->getFloat("Reduction", peak) == kResultOk && std::isfinite(peak)) {
                clipReduction.store(static_cast<float>(std::clamp(peak, 0.0, 1.0)), std::memory_order_relaxed);
                if (attributes->getFloat("Drive",peak)==kResultOk && std::isfinite(peak))
                    drivePeak.store(static_cast<float>(std::clamp(peak,0.,1.)),std::memory_order_relaxed);
                if (attributes->getFloat("Gate",peak)==kResultOk && std::isfinite(peak))
                    gatePeak.store(static_cast<float>(std::clamp(peak,0.,1.)),std::memory_order_relaxed);
                if (attributes->getFloat("Comp",peak)==kResultOk && std::isfinite(peak))
                    compPeak.store(static_cast<float>(peak),std::memory_order_relaxed);
                auto read=[&](const char* key,double missing=0.) {
                    double value;
                    return attributes->getFloat(key,value)==kResultOk && std::isfinite(value)?value:missing;
                };
                inputMeter.publish({read("InputL"),read("InputR"),read("InputVU",-1)});
                outputMeter.publish({read("OutputL"),read("OutputR"),read("OutputVU",-1)});
                return kResultOk;
            }
        }
        return kResultFalse;
    }
    if (message && message->getMessageID() && std::strcmp(message->getMessageID(), curveRateMessage) == 0) {
        double rate = 0.0;
        if (auto* attributes = message->getAttributes()) {
            if (attributes->getFloat("Rate", rate) == kResultOk && std::isfinite(rate) && rate > 0.0)
                sampleRate.store(rate, std::memory_order_relaxed);
        }
        return kResultOk;
    }
    return EditController::notify(message);
}

MeterReading Controller::pollMeters(int mode,bool pollAnalyzer)
{
    sendMessageID(pollAnalyzer?requests[mode]:fastMeters);
    return {clipReduction.exchange(0, std::memory_order_relaxed),
            inputMeter.consume(),outputMeter.consume(),
            compPeak.exchange(0, std::memory_order_relaxed),
            drivePeak.exchange(0,std::memory_order_relaxed),
            gatePeak.exchange(0,std::memory_order_relaxed)};
}

tresult PLUGIN_API Controller::setComponentState(IBStream* state)
{
    Values values;
    bool zero;
    if (!readState(state,values,zero))
        return kResultFalse;
    for (unsigned i=0;i<parameterCount;++i)
        EditController::setParamNormalized(i,values[i]);
    latencyChanged(zero,false);
    return kResultOk;
}

tresult PLUGIN_API Controller::setParamNormalized(ParamID id,ParamValue value)
{
    if (id>=parameterCount || !std::isfinite(value)) return kInvalidArgument;
    if (retired(id)) return kResultFalse;
    return EditController::setParamNormalized(id,snap(id,std::clamp(value,0.,1.)));
}

} // namespace dundastrip

BEGIN_FACTORY_DEF("DundasDSP", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(dundastrip::processorId), PClassInfo::kManyInstances, kVstAudioEffectClass,
           "DundaStrip", Vst::kDistributable, "Fx|Channel Strip", "0.15.0", kVstVersionString,
           dundastrip::Processor::create)
DEF_CLASS2(INLINE_UID_FROM_FUID(dundastrip::controllerId), PClassInfo::kManyInstances, kVstComponentControllerClass,
           "DundaStrip Controller", 0, "", "0.15.0", kVstVersionString, dundastrip::Controller::create)
END_FACTORY
