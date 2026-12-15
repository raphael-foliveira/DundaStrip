// Load the actual x64 binary into a hidden window and exercise the native editor.
#include "Params.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/common/memorystream.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/gui/iplugview.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace dundastrip;

void require(bool ok,const char* name)
{
    if (!ok) { std::fprintf(stderr,"Failed: %s\n",name); std::exit(1); }
}

struct TestFrame : IPlugFrame {
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID,void** out) override { *out=nullptr; return kNoInterface; }
    tresult PLUGIN_API resizeView(IPlugView* view,ViewRect* size) override {
        if (view->checkSizeConstraint(size)!=kResultTrue) return kResultFalse;
        return view->onSize(size);
    }
};

int wmain(int argc,wchar_t** argv)
{
    require(argc>=2,"binary path");
    auto lib=LoadLibraryW(argv[1]);
    require(lib,"load module");
    auto init=reinterpret_cast<bool(*)()>(GetProcAddress(lib,"InitDll"));
    auto quit=reinterpret_cast<bool(*)()>(GetProcAddress(lib,"ExitDll"));
    auto factory=reinterpret_cast<IPluginFactory*(*)()>(GetProcAddress(lib,"GetPluginFactory"));
    require(init && quit && factory && init(),"entry points");
    auto f=factory();
    PClassInfo info{};
    require(f && f->getClassInfo(1,&info)==kResultOk,"factory");
    IEditController* ctl=nullptr;
    require(f->createInstance(info.cid,IEditController::iid,(void**)&ctl)==kResultOk,"controller");
    HostApplication host;
    require(ctl->initialize(&host)==kResultOk,"init");
    require(f->getClassInfo(0,&info)==kResultOk,"audio class");
    IComponent* component=nullptr;
    require(f->createInstance(info.cid,IComponent::iid,(void**)&component)==kResultOk,"component");
    require(component->initialize(&host)==kResultOk,"audio init");
    IAudioProcessor* audio=nullptr;
    IConnectionPoint *pc=nullptr,*cc=nullptr;
    require(component->queryInterface(IAudioProcessor::iid,(void**)&audio)==kResultOk &&
            component->queryInterface(IConnectionPoint::iid,(void**)&pc)==kResultOk &&
            ctl->queryInterface(IConnectionPoint::iid,(void**)&cc)==kResultOk,"interfaces");
    pc->connect(cc); cc->connect(pc);
    auto state=[](int version,Values values) {
        auto stream=owned(new MemoryStream);
        stream->write(&version,sizeof(version),nullptr);
        const int count=version==1?int(compMakeup):version==2?int(liveOS):version<5?int(polarity):
                        version==5?int(gateHold):version==6?int(emphasisGain):version==7?int(bandSlopes):int(parameterCount);
        stream->write(values.data(),sizeof(double)*count,nullptr);
        stream->seek(0,IBStream::kIBSeekSet,nullptr);
        return stream;
    };
    auto legacy=defaults;
    legacy[band(0,4,db)]=.75;
    legacy[band(1,5,db)]=0;
    require(ctl->setComponentState(state(1,legacy))==kResultOk,"legacy load");
    auto val=[&](int id){return ctl->getParamNormalized(id);};
    require(plain(band(0,4,db),val(band(0,4,db)))==9 &&
            plain(band(1,5,db),val(band(1,5,db)))==-18 &&
            plain(compMakeup,val(compMakeup))==0,"legacy physical units");
    require(ctl->setComponentState(state(2,defaults))==kResultOk &&
            val(liveOS)==1./3 && val(renderOS)==1./3,"v2 retains fixed 2x");
    legacy[ratio]=1;
    legacy[hpHz]=specs[hpHz].norm(75);
    legacy[lpHz]=specs[lpHz].norm(16000);
    require(ctl->setComponentState(state(3,legacy))==kResultOk &&
            std::abs(plain(ratio,val(ratio))-20.)<1.e-8 &&
            val(hpHz)==legacy[hpHz] && val(lpHz)==legacy[lpHz],"preserve v3 filters and 20:1");
    legacy[band(0,4)]=1;
    legacy[routing]=513/719.;
    require(ctl->setComponentState(state(4,legacy))==kResultOk &&
            val(band(0,4))==1 && val(routing)==legacy[routing] &&
            val(gateOn)==0 && val(polarity)==0,"v4 keeps active bands and route");
    legacy[gateOn]=1;
    legacy[gateRelease]=.34;
    require(ctl->setComponentState(state(5,legacy))==kResultOk && val(gateOn)==1 &&
            val(gateRelease)==.34 && std::abs(plain(gateHold,val(gateHold))-25)<1.e-8,"v5 fixed hold");
    legacy[gateHold]=.78; legacy[driveOn]=1;
    legacy[legacyLinks+4]=1;
    legacy[band(0,4,kind)]=.5;
    legacy[band(0,4,q)]=.39;
    legacy[band(0,4,hz)]=.43;
    legacy[band(1,4,db)]=.04;
    require(ctl->setComponentState(state(6,legacy))==kResultOk && val(gateHold)==.78 &&
            val(driveOn)==1 && plain(emphasisGain,val(emphasisGain))==0,"v6 neutral emphasis");
    require(val(legacyLinks+4)==0 && val(band(1,4))==1 && val(band(1,4,kind))==.5 &&
            val(band(1,4,db))==.25 && val(band(1,4,hz))==.43 && val(band(1,4,q))==.39 &&
            val(band(1,5,db))==0,"v6 keeps audible B curve and independent bands");
    ctl->setParamNormalized(band(0,4,db),.62);
    require(val(band(1,4,db))==.25,"imported B stays independent");
    for (int n=0;n<6;++n) {
        ParameterInfo info{};
        require(ctl->getParameterInfo(legacyLinks+n,info)==kResultOk &&
                (info.flags&ParameterInfo::kIsHidden) && !(info.flags&ParameterInfo::kCanAutomate),
                "removed automation slots stay hidden");
    }
    for (double value:{0.,.25,.5,.75,1.}) {
        legacy=defaults;
        legacy[emphasisGain]=value;
        require(ctl->setComponentState(state(7,legacy))==kResultOk &&
                plain(emphasisGain,val(emphasisGain))==36*value-18 &&
                val(bandSlopes)==1./3,"v7 emphasis and slope migration");
    }
    require(ctl->setComponentState(state(8,defaults))==kResultOk,"v8 load");
    String128 label{};
    double normalized=0;
    require(ctl->getParamStringByValue(ratio,1,label)==kResultOk &&
            label[0]==0x221e && ctl->getParamValueByString(ratio,label,normalized)==kResultOk &&
            normalized==1.,"host infinity readout");
    require(ctl->getParameterCount()==parameterCount,"count");
    auto view=ctl->createView(ViewType::kEditor);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Host",WS_POPUP,0,0,1080,814,nullptr,nullptr,nullptr,nullptr);
    require(parent && view && view->attached(parent,kPlatformTypeHWND)==kResultOk,"attach");
    auto child=GetWindow(parent,GW_CHILD);
    require(child,"child");
    auto render=[&](const wchar_t* path=nullptr,bool inspectGraph=false){
        RECT rc{};
        GetClientRect(child,&rc);
        Gdiplus::Bitmap image(rc.right,rc.bottom,PixelFormat32bppRGB);
        {
            Gdiplus::Graphics g(&image);
            auto dc=g.GetHDC();
            SendMessageW(child,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT);
            g.ReleaseHDC(dc);
        }
        if (path) {
            CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            require(image.Save(path,&png)==Gdiplus::Ok,"save preview");
        }
        unsigned long long hash=0;
        if (inspectGraph) {
            Gdiplus::Rect area(70,220,958,336);
            Gdiplus::BitmapData data{};
            require(image.LockBits(&area,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&data)==Gdiplus::Ok,"graph pixels");
            for (int y=0;y<area.Height;++y) {
                auto pixels=reinterpret_cast<unsigned*>(static_cast<BYTE*>(data.Scan0)+y*data.Stride);
                for (int x=0;x<area.Width;++x) hash=hash*16777619ULL^(pixels[x]&0xffffff);
            }
            image.UnlockBits(&data);
        }
        return hash;
    };
    auto drag=[&](int x,int y,int u,int v,WPARAM keys=0) {
        SendMessageW(child,WM_LBUTTONDOWN,keys,MAKELPARAM(x,y));
        SendMessageW(child,WM_MOUSEMOVE,keys|MK_LBUTTON,MAKELPARAM(u,v));
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(u,v));
        render();
    };
    auto click=[&](int x,int y){drag(x,y,x,y);};
    auto wheel=[&](int x,int y,int step) {
        POINT pt{x,y};
        ClientToScreen(child,&pt);
        SendMessageW(child,WM_MOUSEWHEEL,MAKEWPARAM(0,step*120),MAKELPARAM(pt.x,pt.y));
        render();
    };
    render(argc>2?argv[2]:nullptr);
    auto viewHeight=[&](){ ViewRect size{}; view->getSize(&size); return size.getHeight(); };
    require(viewHeight()==814,"tall EQ by default");
    // Bypassing the other EQ must make its stored curve completely invisible.
    for (int side:{0,1}) {
        click(side?136:62,175);
        auto probe=defaults;
        int other=side?aOn:bOn;
        auto graph=[&](){
            require(ctl->setComponentState(state(8,probe))==kResultOk,"graph preset");
            SendMessageW(child,WM_TIMER,1,0);
            return render(nullptr,true);
        };
        probe[other]=0;
        auto empty=graph();
        probe[band(1-side,2)]=1;
        probe[band(1-side,2,db)]=.85;
        require(graph()==empty,"bypassed EQ leaves no shadow");
        probe[other]=1;
        require(graph()!=empty,"enabled EQ shows dashed curve");
        probe=defaults;
        graph();
        click(282,330); click(232,460); click(965,330); click(1005,460);
        click(305,465); click(917,330);
        int n=0;
        for (auto shape:{LowShelf,HighPass,HighShelf,LowPass,Bell,Bell}) {
            int id=band(side,n++);
            require(val(id)==1 && plain(id+kind,val(id+kind))==shape,"six graph placements");
            require(std::abs(plain(id+q,val(id+q))-initialQ(shape))<1.e-7,"placement Q");
            if (isPass(shape)) require(val(id+db)==.5 && val(slopeId(id))==1./3,"neutral pass defaults");
        }
        click(211,175);
        drag(960,175,960,142);
        drag(960,175,960,175,MK_CONTROL);
        require(std::abs(plain(band(side,0,q),val(band(side,0,q)))-smoothQ)<1.e-7,"shelf Q reset");
        for (auto shape:{HighPass,LowPass}) {
            probe=defaults;
            int base=band(side,0);
            probe[base]=1;
            probe[base+hz]=.5;
            probe[base+kind]=specs[base+kind].norm(shape);
            probe[base+db]=.75;
            graph();
            drag(549,388,570,346);
            require(val(base+hz)>.5 && val(base+db)==.75 &&
                    std::abs(plain(base+q,val(base+q))-std::pow(10.,.3))<1.e-6,"pass drag cutoff and Q");
            drag(570,346,570,388,MK_CONTROL);
            require(std::abs(plain(base+q,val(base+q))-1)<1.e-6 && val(base+db)==.75,"Ctrl drag retains Q gesture");
            SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(570,388));
            SendMessageW(child,WM_KEYDOWN,VK_TAB,0);
            SendMessageW(child,WM_CHAR,'3',0);
            SendMessageW(child,WM_KEYDOWN,VK_RETURN,0);
            require(std::abs(plain(base+q,val(base+q))-3)<1.e-6 && val(base+db)==.75,"Tab skips stored gain");
            render();
            wheel(820,175,-1);
            require(val(slopeId(base))==0,"6 dB slope");
            double savedQ=val(base+q);
            drag(570,409,600,330);
            wheel(600,409,1);
            drag(960,175,960,140);
            require(val(base+q)==savedQ && val(base+hz)>.54 && val(base+db)==.75,"6 dB frequency only");
            render(argc>6 && side==1 && shape==LowPass?argv[6]:nullptr);
            for (int step=1;step<=3;++step) {
                wheel(820,175,1);
                require(val(slopeId(base))==step/3. && val(base+q)==savedQ,"resonance retained on slope change");
            }
            render(argc>5 && side==0 && shape==HighPass?argv[5]:nullptr);
            drag(820,175,820,175,MK_CONTROL);
            require(val(slopeId(base))==1./3,"reset to 12 dB");
        }
        probe=defaults;
        graph();
    }
    click(62,175);
    drag(545,756,545,716);
    require(std::abs(plain(emphasisGain,val(emphasisGain))-12)<1.e-8,"emphasis gain gesture");
    click(435,756);
    require(!val(emphasisOn) && val(emphasisGain)==.75,"emphasis compare preserves gain");
    click(435,756);
    drag(545,756,545,756,MK_CONTROL);
    require(val(emphasisOn) && val(emphasisGain)==.5,"neutral shelf reset");
    TestFrame frame;
    view->setFrame(&frame);
    click(192,629);
    require(val(gateOn)==1,"shifted controls");
    click(540,388);
    require(val(band(0,0))==1 && val(band(0,0,db))==.5,"expanded graph mapping");
    SendMessageW(child,WM_RBUTTONDOWN,0,MAKELPARAM(540,388));
    render();
    drag(540,587,540,675);
    require(viewHeight()==902,"resize graph by grip");
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(540,675));
    render();
    require(viewHeight()==814,"reset grip");
    drag(314,696,314,716);
    require(val(gateHold)<defaults[gateHold],"hold dial on tall layout");
    drag(314,696,314,696,MK_CONTROL);
    require(val(gateHold)==defaults[gateHold],"hold reset");
    drag(540,587,540,455);
    require(viewHeight()==682,"compact graph");
    require(ctl->setParamNormalized(band(0,0,hz),defaults[band(0,0,hz)])==kResultOk,"reset test frequency");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    click(140,105);
    require(val(polarity)==1 && val(inputGain)==.5,"invert input");
    click(140,105);
    drag(209,564,209,549);
    drag(273,564,273,570);
    drag(314,564,314,538);
    require(val(gateHold)>defaults[gateHold],"adjust gate hold");
    drag(369,564,369,543);
    drag(241,624,241,583);
    drag(321,624,321,649);
    require(val(gateThreshold)>defaults[gateThreshold] && val(gateAttack)<defaults[gateAttack] &&
            val(gateRelease)>defaults[gateRelease] && val(gateHP)>0 && val(gateLP)<1,"gate controls");
    click(1037,35);
    require(val(bypass)==1,"icon bypass");
    click(1037,35);
    require(val(bypass)==0,"icon active");
    drag(660,566,660,369);
    require(val(ratio)==1,"ratio reaches infinity");
    drag(660,566,660,566,MK_CONTROL);
    require(val(ratio)==defaults[ratio],"ratio reset");
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(660,566));
    for (wchar_t c:std::wstring(L"inf")) SendMessageW(child,WM_CHAR,c,0);
    SendMessageW(child,WM_KEYDOWN,VK_RETURN,0);
    require(val(ratio)==1,"typed infinity");
    drag(46,106,46,96);
    require(val(inputGain)>.5,"input knob");
    drag(46,106,46,106,MK_CONTROL);
    require(val(inputGain)==.5,"input knob reset");
    drag(802,106,220,106);
    require(decode(int(plain(routing,val(routing))),int(plain(gateSlot,val(gateSlot))))[0]==B,"reorder");
    drag(220,106,802,106);
    require(val(routing)==0 && val(gateSlot)==defaults[gateSlot],"restore order");
    drag(450,106,220,106);
    require(val(gateSlot)==0 && val(routing)==0,"move gate to start");
    drag(220,106,450,106);
    click(62,175);
    click(283,175); click(439,175);
    require(val(band(0,2))==1 && !val(band(1,2)),"A enabled independently");
    drag(542,322,604,268);
    require(ctl->getParamNormalized(band(0,2,db))>.7,"drag node");
    drag(604,268,604,236,MK_CONTROL);
    require(ctl->getParamNormalized(band(0,2,q))>defaults[band(0,2,q)],"ctrl Q");
    // One held gesture with two modifier transitions.
    SendMessageW(child,WM_LBUTTONDOWN,0,MAKELPARAM(604,268));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(604,261));
    double g=val(band(0,2,db)), width=val(band(0,2,q));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON|MK_CONTROL,MAKELPARAM(604,250));
    require(g==val(band(0,2,db)) && width<val(band(0,2,q)),"switch to Q during drag");
    width=val(band(0,2,q));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(604,257));
    require(g>val(band(0,2,db)) && width==val(band(0,2,q)),"resume gain during drag");
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(604,257));
    render();
    click(136,175);
    const double originalA=val(band(0,2,db));
    click(283,175); click(439,175);
    drag(542,322,483,347);
    require(val(band(1,2,db))<.4 && val(band(0,2,db))==originalA,"independent B edit");
    click(55,175);
    click(428,497); click(605,497); click(37,526);
    drag(545,624,545,597);
    drag(486,624,486,632);
    require(val(emphasisGain)>.5 && val(emphasisHz)<defaults[emphasisHz],"compact emphasis fields");
    drag(884,566,884,548);
    require(val(compMakeup)>defaults[compMakeup],"makeup knob");
    require(ctl->getParamNormalized(hpOn)==1 && ctl->getParamNormalized(driveOn)==1 &&
            ctl->getParamNormalized(compOn)==1,"toggles");
    click(211,175); click(439,175);
    click(355,175); click(439,175);
    drag(244,322,257,342);
    drag(836,322,810,293);
    click(355,361);
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(355,361));
    require(ctl->getParamNormalized(band(0,1))==1,"double-click");
    render();
    click(114,300);
    click(998,338);
    require(val(band(0,1,kind))==0 && val(band(0,3,kind))==.5 && val(band(0,5,kind))==.75,"compact bell, shelf, pass");
    require(val(band(0,5))==1,"all slots populated");
    click(282,175);
    drag(961,566,961,620);
    Values patch{};
    for (int i=0;i<parameterCount;++i) patch[i]=val(i);
    patch[band(1,0,kind)]=specs[band(1,0,kind)].norm(HighPass);
    patch[band(1,5,kind)]=specs[band(1,5,kind)].norm(LowPass);
    patch[slopeId(band(1,0))]=0;
    patch[slopeId(band(1,5))]=1;
    require(component->setState(state(8,patch))==kResultOk,"processor state");
    auto saved=owned(new MemoryStream);
    require(component->getState(saved)==kResultOk,"save preset");
    saved->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(saved)==kResultOk,"round trip");
    for (int i=0;i<parameterCount;++i) require(patch[i]==val(i),"state mismatch");
    ProcessSetup setup{kRealtime,kSample32,512,48000};
    require(audio->setupProcessing(setup)==kResultOk && component->setActive(true)==kResultOk,"audio setup");
    audio->setProcessing(true);
    float l[512],r[512],ol[512],orr[512];
    float* in[]={l,r}; float* out[]={ol,orr};
    AudioBusBuffers ib,ob;
    ib.numChannels=ob.numChannels=2;
    ib.channelBuffers32=in; ob.channelBuffers32=out;
    ProcessData process;
    process.numSamples=512; process.numInputs=process.numOutputs=1;
    process.inputs=&ib; process.outputs=&ob;
    unsigned rng=42;
    double low=0;
    auto run=[&](int blocks) {
        for (int k=0;k<blocks;++k) {
            for (int i=0;i<512;++i) {
                double t=(512*k+i)/48000.;
                rng=1664525u*rng+1013904223u;
                double noise=double(rng)/2147483648.-1.;
                low=.96*low+.04*noise;
                double signal=low*1.3+noise*.035;
                for(int n=1;n<18;++n)
                    signal+=.36*std::sin(6.2831853*n*112.5*t)/n;
                l[i]=float(signal); r[i]=float(signal*.8);
            }
            require(audio->process(process)==kResultOk,"process audio");
            if (k%4==3) SendMessageW(child,WM_TIMER,1,0);
        }
    };
    click(821,44); run(16); // off
    click(886,44); run(24); // input
    click(951,44); run(40); // output
    render(argc>4?argv[4]:nullptr);
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(540,455));
    require(viewHeight()==814,"restore tall EQ");
    render(argc>3?argv[3]:nullptr);
    view->setFrame(nullptr);
    audio->setProcessing(false);
    component->setActive(false);
    ViewRect box(0,0,880,420);
    require(view->checkSizeConstraint(&box)==kResultTrue && view->onSize(&box)==kResultOk,"resize");
    render(argc>7?argv[7]:nullptr);
    require(view->removed()==kResultOk,"detach");
    view->release();
    pc->disconnect(cc);
    cc->disconnect(pc);
    cc->release(); pc->release(); audio->release();
    component->terminate();
    component->release();
    ctl->terminate();
    ctl->release();
    DestroyWindow(parent);
    f->release();
    quit();
    FreeLibrary(lib);
    std::puts("Editor smoke test passed.");
}
