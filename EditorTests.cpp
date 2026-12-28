// Load the actual x64 binary into a hidden window and exercise the native editor.
#include "Params.h"
#include "ReductionMeter.h"
#include "Plugin.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/common/memorystream.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/base/keycodes.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/gui/iplugview.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <cstring>
using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace dundastrip;

void require(bool ok,const char* name)
{
    if (!ok) { std::fprintf(stderr,"Failed: %s\n",name); std::exit(1); }
}

struct TestHandler final : IComponentHandler {
    IAudioProcessor* audio=nullptr;
    int restarts=0;
    uint32 delay=0;
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID,void** out) override { *out=nullptr; return kNoInterface; }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID,ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override {
        if (flags & kLatencyChanged) {
            ++restarts;
            delay=audio->getLatencySamples();
        }
        return kResultOk;
    }
};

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
    {
        ReductionMeter meter;
        require(!meter.update(0,0) && ReductionMeter::deflection(0)==0 &&
                ReductionMeter::deflection(25)==1,"GR scale endpoints");
        for (int db=1;db<=20;++db)
            require(ReductionMeter::deflection(db)>ReductionMeter::deflection(db-1),"GR tick order");
        meter.update(6,.04);
        const double struck=meter.position;
        require(struck>0 && struck<ReductionMeter::deflection(6),"needle responds to a short hit");
        for (int i=2;i<=25;++i) meter.update(6,i*.04);
        require(meter.position==ReductionMeter::deflection(6),"needle settles on calibrated tick");
        meter.update(0,1.04);
        require(meter.position>struck,"needle returns more slowly than it rises");
        for (int i=27;i<=55;++i) meter.update(0,i*.04);
        require(meter.position==0 && !meter.update(0,2.4),"needle comes to rest");
    }
    {
        MeterPort port;
        port.publish({.125,.75,.5});
        port.publish({.5,.25,.375});
        const auto levels=port.consume();
        require(levels.left==.5 && levels.right==.75 && levels.vu==.375,
                "per-channel maxima and most recent VU");
        const auto empty=port.consume();
        require(empty.left==0 && empty.right==0 && empty.vu<0,"meter poll consumes peaks");
        PeakDisplay led;
        led.update(1.2,0);
        led.update(0,.79);
        require(led.held>0 && led.level<0,"overload holds while bar falls");
        led.update(0,.81);
        require(led.held<0,"overload clears after 800 ms");
    }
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
    auto state=[](int version,Values values,int tracking=-1) {
        auto stream=owned(new MemoryStream);
        stream->write(&version,sizeof(version),nullptr);
        const int count=version==1?int(compMakeup):version==2?int(liveOS):version<5?int(polarity):
                        version==5?int(gateHold):version==6?int(emphasisGain):version==7?int(bandSlopes):version==8?int(eqModeA):version==9?int(compMode):
                        version<=12?int(consoleModelA):int(parameterCount);
        stream->write(values.data(),sizeof(double)*count,nullptr);
        if (tracking>=0) stream->write(&tracking,sizeof(tracking),nullptr);
        stream->seek(0,IBStream::kIBSeekSet,nullptr);
        return stream;
    };
    auto legacy=defaults;
    legacy[band(0,4,db)]=.75;
    legacy[band(1,5,db)]=0;
    require(ctl->setComponentState(state(1,legacy))==kResultOk,"legacy load");
    auto val=[&](int id){return ctl->getParamNormalized(id);};
    auto oldConsole=defaults;
    oldConsole[eqModeB]=1;
    oldConsole[consoleBand(1,0)+consoleGain]=.87;
    require(ctl->setComponentState(state(12,oldConsole,0))==kResultOk &&
            val(eqModeB)==1 && val(consoleModelB)==0 && val(consoleBand(1,0)+consoleGain)==.87,
            "v0.9.2 recalls E");
    oldConsole[consoleModelB]=1;
    auto prototype=state(13,oldConsole);
    prototype->seek(0,IBStream::kIBSeekEnd,nullptr);
    double bank[24]{};
    bank[10]=.72;
    bank[11]=.3;
    bank[12]=.75;
    bank[13]=.5;
    bank[14]=.7;
    bank[22]=1;
    prototype->write(bank,sizeof(bank),nullptr);
    int32 trackingFlag=0;
    prototype->write(&trackingFlag,sizeof(trackingFlag),nullptr);
    prototype->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(prototype)==kResultOk && val(consoleModelB)==1 &&
            val(consoleBand(1,0)+consoleGain)==.72 && val(consoleBand(1,0)+consoleShape)==0 &&
            std::abs(plain(consoleBand(1,1)+consoleHz,val(consoleBand(1,1)+consoleHz))-1000./3)<.01,
            "private G prototype migration");
    require(ctl->setComponentState(state(1,legacy))==kResultOk,"restore legacy test");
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
    legacy=defaults;
    for (int base=consoleBands;base<compMode;base+=4) {
        ParameterInfo param{};
        require(ctl->getParameterInfo(base,param)==kResultOk && (param.flags&ParameterInfo::kIsHidden) &&
                !(param.flags&ParameterInfo::kCanAutomate),"legacy console band switches hidden");
        legacy[base]=0;
        legacy[base+consoleGain]=.83;
        legacy[base+consoleHz]=.3;
        legacy[base+consoleShape]=1;
    }
    require(ctl->setComponentState(state(9,legacy))==kResultOk,"v9 legacy console switches");
    for (int id=compMode;id<parameterCount;++id) {
        ParameterInfo info{};
        require(val(id)==defaults[id] && ctl->getParameterInfo(id,info)==kResultOk &&
                info.id==id && (info.flags&ParameterInfo::kCanAutomate),"new compressor parameters");
    }
    for (int base=consoleBands;base<compMode;base+=4)
        require(val(base)==1 && val(base+consoleGain)==.5 && val(base+consoleHz)==.3 &&
                val(base+consoleShape)==1,"bypassed console bands recall flat");
    require(ctl->setComponentState(state(8,defaults))==kResultOk && !val(eqModeA) && !val(eqModeB),"v8 loads in Graphic mode");
    for(int old=0;old<4;++old) {
        const int styles[]={Tanh,BiasedTanh,SoftDrive,HardDrive};
        auto prev=defaults;
        prev[character]=old/3.;
        prev[amount]=.68;
        for(int version:{10,14})
            require(ctl->setComponentState(state(version,prev,0))==kResultOk &&
                    plain(character,val(character))==styles[old] && val(amount)==.68,"old drive state");
        require(ctl->setParamNormalized(character,old/3.)==kResultOk &&
                plain(character,val(character))==styles[old],"old drive automation");
    }
    ParameterInfo driveList{};
    require(ctl->getParameterInfo(character,driveList)==kResultOk && driveList.stepCount==4 &&
            (driveList.flags&ParameterInfo::kIsList),"Drive exposes five host choices");
    const wchar_t* driveNames[]={L"Tanh",L"Biased Tanh",L"Cubic",L"Soft",L"Hard"};
    for(int i=0;i<5;++i) {
        String128 name{};
        require(ctl->getParamStringByValue(character,i/4.,name)==kResultOk &&
                std::wcscmp(reinterpret_cast<const wchar_t*>(name),driveNames[i])==0,"Drive order");
        require(ctl->setParamNormalized(character,i/4.)==kResultOk && val(character)==i/4.,"Drive automation");
    }
    for(int old=0;old<6;++old) {
        constexpr int fallback[]={Tanh,Tanh,BiasedTanh,SoftDrive,BiasedTanh,HardDrive};
        auto prev=defaults;
        prev[character]=old/5.;
        prev[amount]=.42; prev[mix]=.64; prev[makeup]=.55; prev[emphasisGain]=.6;
        require(ctl->setComponentState(state(14,prev,0))==kResultOk &&
                plain(character,val(character))==fallback[old],"six-mode Drive migration");
        for(int id:{amount,mix,makeup,emphasisGain})
            require(val(id)==prev[id],"keep shared Drive settings");
    }
    require(ctl->setComponentState(state(11,defaults))==kResultOk,"new defaults");
    String128 label{};
    double normalized=0;
    require(ctl->getParamStringByValue(ratio,1,label)==kResultOk &&
            label[0]==0x221e && ctl->getParamValueByString(ratio,label,normalized)==kResultOk &&
            normalized==1.,"host infinity readout");
    require(ctl->getParameterCount()==parameterCount,"count");
    auto view=ctl->createView(ViewType::kEditor);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Host",WS_POPUP,0,0,1208,814,nullptr,nullptr,nullptr,nullptr);
    require(parent && view && view->attached(parent,kPlatformTypeHWND)==kResultOk,"attach");
    auto child=GetWindow(parent,GW_CHILD);
    require(child,"child");
    auto render=[&](const wchar_t* path=nullptr,bool inspectGraph=false,bool inspectMeters=false,bool inspectGR=false){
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
        auto hashArea=[&](Gdiplus::Rect area) {
            Gdiplus::BitmapData data{};
            require(image.LockBits(&area,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&data)==Gdiplus::Ok,"graph pixels");
            for (int y=0;y<area.Height;++y) {
                auto pixels=reinterpret_cast<unsigned*>(static_cast<BYTE*>(data.Scan0)+y*data.Stride);
                for (int x=0;x<area.Width;++x) hash=hash*16777619ULL^(pixels[x]&0xffffff);
            }
            image.UnlockBits(&data);
        };
        if(inspectGraph) hashArea({70,220,958,324});
        if(inspectGR) hashArea({714,604,196,57});
        if(inspectMeters) {
            hashArea({202,5,317,63});
            hashArea({1073,80,120,697});
            for(int x:{1089,1105,1161,1177}) {
                Gdiplus::Color lit,dark;
                image.GetPixel(x,409,&lit);  // -24 dBFS
                image.GetPixel(x,297,&dark); // -12 dBFS
                require(lit.GetR()>150 && dark.GetR()<100,"-18 dBFS tone on all four peak bars");
            }
        }
        return hash;
    };
    auto beginDrag=[&](int x,int y,WPARAM keys=0) {
        // A physical Alt press must not turn a simulated drag into an
        // axis lock or a simulated click into a bypass. Thread-local only.
        BYTE keyboard[256]{};
        GetKeyboardState(keyboard);
        keyboard[VK_MENU]=keyboard[VK_LMENU]=keyboard[VK_RMENU]=0;
        SetKeyboardState(keyboard);
        SendMessageW(child,WM_LBUTTONDOWN,keys,MAKELPARAM(x,y));
    };
    auto drag=[&](int x,int y,int u,int v,WPARAM keys=0) {
        beginDrag(x,y,keys);
        SendMessageW(child,WM_MOUSEMOVE,keys|MK_LBUTTON,MAKELPARAM(u,v));
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(u,v));
        render();
    };
    auto click=[&](int x,int y){drag(x,y,x,y);};
    auto altClick=[&](int x,int y){
        BYTE keys[256]{};
        GetKeyboardState(keys);
        keys[VK_MENU]=keys[VK_LMENU]=0x80;
        SetKeyboardState(keys);
        SendMessageW(child,WM_LBUTTONDOWN,0,MAKELPARAM(x,y));
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(x,y));
        keys[VK_MENU]=keys[VK_LMENU]=0;
        SetKeyboardState(keys);
        render();
    };
    auto wheel=[&](int x,int y,int step) {
        POINT pt{x,y};
        ClientToScreen(child,&pt);
        SendMessageW(child,WM_MOUSEWHEEL,MAKEWPARAM(0,step*120),MAKELPARAM(pt.x,pt.y));
        render();
    };
    render(argc>2?argv[2]:nullptr);
    auto viewHeight=[&](){ ViewRect size{}; view->getSize(&size); return size.getHeight(); };
    require(viewHeight()==814,"tall EQ by default");
    // Both Graphic EQs open independently. Edits stay with the panel
    // that captured the mouse, even when it crosses the centre divider.
    click(222,380);
    click(876,440);
    require(val(band(0,0)) && val(band(1,0)) && val(band(0,0,db))>.5 &&
            val(band(1,0,db))<.5,"split graph placements");
    drag(222,380,760,402);
    require(val(band(0,0,hz))==1 && val(band(1,0,hz))<.7,"drag remains on A");
    wheel(876,440,1);
    require(val(band(1,0,q))>defaults[band(1,0,q)] && val(band(0,0,q))==defaults[band(0,0,q)],"split wheel edits B");
    click(687,175);
    drag(722,175,722,130);
    require(val(band(1,0,db))>.5 && val(band(0,0,db))<.6,"focus B edits selected band");
    auto gainBeforeExit=val(band(1,0,db));
    click(123,175); // Click the X itself.
    require(val(band(1,0,db))==gainBeforeExit && !val(eqModeA) && !val(eqModeB),"exit focus preserves both EQs");
    {
        auto recall=[&](const Values& preset) {
            require(ctl->setComponentState(state(14,preset,0))==kResultOk,"EQ workflow preset");
            SendMessageW(child,WM_TIMER,1,0);
            render();
        };
        auto key=[&](char c){
            require(view->onKeyDown(c,0,kCommandKey)==kResultTrue,"VST3 band shortcut");
            render();
        };
        auto point=[&](int x,int y){SendMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(x,y));};
        // Keep the mouse down while pressing, releasing and rearming Alt.
        for (bool console:{false,true}) {
            auto patch=defaults;
            patch[bOn]=0;
            patch[eqModeA]=console;
            const int base=console?consoleBand(0,1):band(0,0);
            const int freq=base+(console?int(consoleHz):int(hz));
            const int gainId=base+(console?int(consoleGain):int(db));
            const int widthId=base+(console?int(consoleShape):int(q));
            patch[base]=1;
            patch[freq]=.5;
            recall(patch);
            const int x=std::lround(70+958*std::log10(plain(freq,.5)/20)/3);
            auto alt=[&](bool held) {
                BYTE keys[256]{};
                GetKeyboardState(keys);
                keys[VK_MENU]=keys[VK_LMENU]=held?0x80:0;
                SetKeyboardState(keys);
                SendMessageW(child,held?WM_SYSKEYDOWN:WM_SYSKEYUP,VK_MENU,0);
            };
            auto move=[&](int dx,int dy,WPARAM flags=0) {
                SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON|flags,MAKELPARAM(x+dx,382+dy));
            };
            beginDrag(x,382);
            move(45,-3);
            const double f=val(freq),g=val(gainId),w=val(widthId);
            require(f>.5 && g>.5,"free movement before Alt");
            alt(true);
            move(46,-9);
            const double locked=val(gainId);
            require(val(freq)==f && locked>g,"Alt follows new vertical motion");
            move(75,-12,MK_CONTROL);
            require(val(freq)==f && val(gainId)==locked && val(widthId)!=w,"Ctrl Q under vertical lock");
            alt(false);
            alt(true);
            move(84,-14);
            const double shifted=val(freq);
            require(shifted>f && val(gainId)==locked,"Alt re-locks horizontally without intervening motion");
            move(84,12);
            require(val(gainId)==locked,"horizontal lock ignores vertical movement");
            alt(false);
            move(86,10);
            require(val(freq)>shifted && std::abs(plain(gainId,val(gainId))-plain(gainId,locked)-2.*48/324)<1.e-6,
                    "releasing Alt never replays discarded movement");
            const double endGain=val(gainId);
            alt(true);
            move(87,10);
            SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(x+87,392));
            alt(false);
            require(val(base)==1 && val(gainId)==endGain,"late Alt cannot trigger Alt-click");
        }
        recall(defaults);
        auto p=defaults;
        p[bOn]=0;
        recall(p);
        click(980,333);
        require(val(band(0,0)) && !val(band(1,0)) && !val(bOn),"host bypass focuses A");
        click(766,106);
        click(980,333);
        require(val(bOn) && val(band(1,0)),"enabling B restores split");
        click(49,175);
        click(230,345);
        require(!val(aOn) && val(band(1,1)) && !val(band(0,1)),"panel bypass focuses B");
        click(140,175);
        click(49,175);
        require(val(aOn) && val(bOn),"exit automatic Focus to access bypassed EQ");
        p[aOn]=0;
        recall(p);
        click(569,175);
        require(val(bOn) && !val(aOn),"both off show both panels");
        recall(defaults);

        p=defaults;
        int src=band(0,2),dst=band(1,4);
        p[src]=1; p[src+kind]=specs[src+kind].norm(HighPass);
        p[src+hz]=.22; p[src+q]=.64; p[slopeId(src)]=1;
        recall(p);
        click(94,219);
        key('c');
        click(664,219);
        key('v');
        for (int j=0;j<5;++j)
            require(std::abs(val(dst+j)-p[src+j])<1.e-9,"copy Graphic parameters");
        require(val(slopeId(dst))==1 && !val(band(1,0)),"explicit Graphic destination and slope");
        point(930,350);
        key('v');
        require(val(band(1,0)) && val(slopeId(band(1,0)))==1,"blank graph uses first free slot");
        drag(94,219,589,219);
        require(val(band(1,1)) && val(src),"drag label copies without moving");
        for(int n=0;n<6;++n)p[band(1,n)]=1;
        recall(p);
        point(910,340); key('v');
        for(int j=0;j<parameterCount;++j)require(val(j)==p[j],"full graph protects existing bands");

        p[eqModeB]=p[consoleModelB]=1;
        recall(p);
        point(606,219);
        key('v');
        for(int j=0;j<parameterCount;++j)require(val(j)==p[j],"Console rejects pass filters");
        p[src+kind]=0;
        p[src+hz]=specs[src+hz].norm(900);
        p[src+db]=.75;
        p[src+q]=specs[src+q].norm(2.25);
        recall(p);
        int bm=consoleBand(1,1),am=consoleBand(0,1);
        drag(94,219,606,219);
        require(std::abs(plain(bm+consoleHz,val(bm+consoleHz))-900)<1.e-7 &&
                std::abs(plain(bm+consoleShape,val(bm+consoleShape))-2.25)<1.e-7 &&
                std::abs(ctl->normalizedParamToPlain(bm+consoleGain,val(bm+consoleGain))-12)<1.e-7,
                "Graphic to G in panel units");
        click(606,219);
        SendMessageW(child,WM_COPY,0,0);
        click(480,175);
        click(86,219);
        SendMessageW(child,WM_PASTE,0,0);
        render();
        require(val(eqModeA) && !val(consoleModelA) && val(consoleModelB) &&
                std::abs(val(am+consoleGain)-.9)<1.e-8 &&
                std::abs(val(am+consoleShape)-val(bm+consoleShape))<1.e-8,"G to E retains dB and Q");
        click(395,175);
        point(44,219);
        key('v');
        require(val(band(0,0)) && std::abs(val(band(0,0,db))-.75)<1.e-8 &&
                std::abs(val(band(0,0,q))-p[src+q])<1.e-8,"Console to Graphic");
        auto ctrlKey=[&](int code) {
            BYTE old[256]{},keys[256]{};
            GetKeyboardState(old);
            keys[VK_CONTROL]=keys[VK_LCONTROL]=0x80;
            SetKeyboardState(keys);
            SendMessageW(child,WM_KEYDOWN,code,0);
            SetKeyboardState(old);
            render();
        };
        p=defaults;
        const int hf=consoleBand(1,3);
        p[eqModeB]=p[consoleModelB]=1;
        p[hf+consoleGain]=.95;
        p[hf+consoleHz]=.63;
        recall(p);
        click(690,175);
        click(365,175);
        ctrlKey('C');
        click(50,175);
        click(283,175);
        ctrlKey('V');
        require(val(src) && plain(src+kind,val(src+kind))==HighShelf &&
                std::abs(plain(src+hz,val(src+hz))-plain(hf+consoleHz,p[hf+consoleHz]))<.001 &&
                std::abs(plain(src+db,val(src+db))-18)<.001 &&
                std::abs(plain(src+q,val(src+q))-smoothQ)<1.e-7,"focused G shelf to Graphic via Ctrl keys");
        click(1000,175);
        click(209,175);
        key('v');
        require(val(consoleBand(0,0)+consoleGain)==.5,"wrong shelf stays untouched");
        click(365,175);
        key('v');
        require(val(consoleBand(0,3)+consoleGain)==1 && val(hf+consoleGain)==.95,
                "E gain limit without changing G source");
        click(143,175);
        click(49,219); click(569,219);
        recall(defaults);
        click(44,219); click(564,219);
    }
    require(ctl->setComponentState(state(9,defaults))==kResultOk,"restore flat EQs");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    click(175,175);
    click(1000,175);
    require(val(eqModeA)==1 && val(eqModeB)==0,"independent analogue modes");
    int lf=consoleBand(0,0),lm=consoleBand(0,1);
    click(209,175);
    drag(428,175,428,144);
    drag(533,175,533,202);
    click(693,175);
    click(261,175);
    drag(428,175,428,195);
    drag(662,175,662,202);
    click(313,175);
    drag(428,175,428,161);
    click(365,175);
    drag(428,175,428,150);
    require(val(lf+consoleGain)>.5 && val(lf+consoleHz)<.5 && val(lf+consoleShape)==1 &&
            plain(lm+consoleShape,val(lm+consoleShape))>1.5,"console gestures");
    render(argc>8?argv[8]:nullptr);
    auto oldGain=val(lf+consoleGain);
    click(905,175);
    require(!val(eqModeA) && val(lf+consoleGain)==oldGain && !val(band(0,0)),"graph recall");
    click(1000,175);
    require(val(lf+consoleGain)==oldGain,"analogue recall");
    click(143,175);
    click(1000,175);
    require(val(eqModeA) && val(eqModeB),"enable both analogue panels");
    click(569,219);
    drag(723,219,723,237);
    click(606,219);
    drag(723,219,723,197);
    click(643,219);
    drag(723,219,723,251);
    drag(957,219,957,198);
    click(680,219);
    drag(723,219,723,208);
    drag(828,219,828,250);
    click(987,219);
    click(86,219);
    drag(308,219,308,246);
    require(val(consoleBand(1,0)+consoleGain)<.5 && val(lf+consoleGain)==oldGain &&
            val(consoleBand(1,3)+consoleShape)==1 && val(consoleBand(1,2)+consoleShape)>.5 &&
            val(lm+consoleHz)<.5 && val(consoleBand(1,1)+consoleHz)==.5,"independent dual editing");
    render(argc>10?argv[10]:nullptr);
    Values original{};
    for (int i=0;i<parameterCount;++i) original[i]=val(i);
    const int bass=consoleBand(1,0),mid=consoleBand(1,1),high=consoleBand(1,3);
    click(844,175);
    require(val(consoleModelB) && !val(consoleModelA),"independent G switch");
    for (int i=0;i<parameterCount;++i) if(i!=consoleModelB)
        require(val(i)==original[i],"switch retains every dial and Bell button");
    require(ctl->normalizedParamToPlain(bass+consoleGain,1.)==18 &&
            ctl->normalizedParamToPlain(mid+consoleGain,1.)==22 &&
            ctl->normalizedParamToPlain(high+consoleGain,1.)==20,"host G scales");
    click(569,219);
    click(987,219);
    click(680,219);
    click(987,219);
    require(val(bass+consoleShape)==1 && val(high+consoleShape)==0,"independent G bell latches");
    click(569,219);
    drag(723,219,723,180);
    click(680,219);
    drag(723,219,723,202);
    render(argc>25?argv[25]:nullptr);
    click(566,219);
    click(988,219);
    require(val(bass+consoleShape)==0,"G low Bell in split curve");
    click(988,219);
    click(604,219);
    render(argc>26?argv[26]:nullptr);
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(725,219));
    for (auto c:std::wstring(L"17")) SendMessageW(child,WM_CHAR,c,0);
    SendMessageW(child,WM_KEYDOWN,VK_RETURN,0);
    require(std::abs((val(mid+consoleGain)-.5)*44-17)<.01,"G typed gain uses full range");
    drag(725,219,725,219,MK_CONTROL);
    click(690,175);
    const int nodeX=int(std::lround(70+958*std::log10(1000./20)/3));
    drag(nodeX,382,nodeX,355);
    require(std::abs((val(mid+consoleGain)-.5)*44-4)<1.e-6,"G mid follows gain grid");
    click(365,175);
    click(693,175);
    require(val(high+consoleShape)==1,"G high Bell in focused curve");
    render(argc>27?argv[27]:nullptr);
    const double gLow=val(bass+consoleGain);
    click(840,175);
    require(!val(consoleModelB) && val(bass+consoleGain)==gLow && val(bass+consoleShape)==1 &&
            val(high+consoleShape)==1 && ctl->normalizedParamToPlain(mid+consoleGain,1.)==15,
            "one button returns to E with G edits");
    click(143,175);
    require(ctl->setComponentState(state(14,original,0))==kResultOk,"restore test controls");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    Values before{};
    for (int p=0;p<parameterCount;++p) before[p]=val(p);
    auto checkConsoleRecall=[&](int stage,int graphic,int console) {
        const auto panel=render(nullptr,true);
        click(graphic,175);
        require(!val(eqModeA+stage) && render(nullptr,true)!=panel,"switch to Graphic");
        click(console,175);
        require(val(eqModeA+stage) && render(nullptr,true)==panel,"restore Console view after Graphic");
    };
    checkConsoleRecall(1,905,1000);
    checkConsoleRecall(0,395,480);
    render(argc>16?argv[16]:nullptr);
    click(690,175);
    checkConsoleRecall(1,905,1000); // focused B
    auto inspected=render(nullptr,true);
    SendMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(515,382));
    require(render(argc>14?argv[14]:nullptr,true)!=inspected,"analogue response probe");
    click(600,382);
    SendMessageW(child,WM_KEYDOWN,VK_DELETE,0);
    click(50,175);
    require(render(nullptr,true)!=inspected,"inspect EQ A from EQ B");
    click(90,175);
    require(render(nullptr,true)==inspected,"inspect EQ B again");
    for (int p=0;p<parameterCount;++p) require(val(p)==before[p],"viewing graph changed audio parameters");
    auto handle=[&](int base,int height=324) {
        double f=plain(base+consoleHz,val(base+consoleHz));
        double gain=plain(base+consoleGain,val(base+consoleGain));
        return POINT{std::lround(70+958*std::log10(f/20.)/3),std::lround(220+height*(.5-gain/48.))};
    };
    int highB=consoleBand(1,3);
    auto highPos=handle(highB);
    click(highPos.x,highPos.y);
    click(693,175);
    require(!val(highB+consoleShape),"Curve Bell off");
    click(693,175);
    require(val(highB+consoleShape)==1,"Curve Bell on");
    SendMessageW(child,WM_RBUTTONDOWN,0,MAKELPARAM(highPos.x,highPos.y));
    render();
    for (int p=0;p<parameterCount;++p)
        require(val(p)==(p==highB+consoleGain?.5:before[p]),"right-click resets only high gain");
    drag(highPos.x,382,highPos.x,361);
    require(val(highB+consoleGain)>.5,"flat point still editable");
    auto qPos=handle(consoleBand(1,2));
    altClick(qPos.x,qPos.y);
    require(val(consoleBand(1,2)+consoleGain)==.5 &&
            val(consoleBand(1,2)+consoleShape)==before[consoleBand(1,2)+consoleShape],"Alt-click retains mid Q");
    require(ctl->setComponentState(state(9,before))==kResultOk,"restore after gain resets");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    const int midB=consoleBand(1,1);
    auto start=handle(midB);
    click(start.x,start.y);
    SendMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(516,382));
    render(argc>12?argv[12]:nullptr);
    beginDrag(start.x,start.y);
    auto motion=[&](int dx,int dy,WPARAM flags) {
        SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON|flags,MAKELPARAM(start.x+dx,start.y+dy));
    };
    motion(-60,-14,0);
    double levelB=val(midB+consoleGain);
    require(std::abs((levelB-before[midB+consoleGain])*30-14.*48/324)<1.e-6 &&
            handle(midB).x==start.x-60,"handle follows graph grid across calibrated taper");
    motion(-60,-40,MK_CONTROL);
    double widthB=val(midB+consoleShape);
    require(widthB<before[midB+consoleShape] && val(midB+consoleGain)==levelB,"live Ctrl narrows mid Q");
    render(argc>13?argv[13]:nullptr);
    motion(-60,-33,0);
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(start.x-60,start.y-33));
    require(std::abs((levelB-val(midB+consoleGain))*30-7.*48/324)<1.e-6 &&
            val(midB+consoleShape)==widthB,"release Ctrl resumes gain without jump");
    render();
    auto moved=handle(midB);
    wheel(moved.x,moved.y,1);
    require(val(midB+consoleShape)<widthB,"analogue wheel narrows Q");
    double oldB=val(midB+consoleGain);
    drag(483,175,483,156);
    require(val(midB+consoleGain)>oldB && render(nullptr,true)!=inspected,"edit analogue gain from graph");
    drag(533,175,533,175,MK_CONTROL);
    drag(663,175,663,175,MK_CONTROL);
    require(val(midB+consoleHz)==.5 && val(midB+consoleShape)==.5,"analogue graph knob resets");
    for (int n=0;n<4;++n) {
        int id=consoleBand(1,n);
        auto pos=handle(id);
        double shape=val(id+consoleShape), g=val(id+consoleGain);
        drag(pos.x,pos.y,pos.x,pos.y-500,MK_CONTROL);
        require(val(id+consoleGain)==g && val(id+consoleShape)==(outerBand(n)?shape:0.),"respect Q limits");
        drag(pos.x,pos.y,pos.x+1000,pos.y-300);
        require(val(id+consoleHz)==1 && val(id+consoleGain)==1,"upper analogue limits");
        pos=handle(id);
        drag(pos.x,pos.y,pos.x-1000,pos.y+300);
        require(val(id+consoleHz)==0 && val(id+consoleGain)==0,"lower analogue limits");
        pos=handle(id);
        drag(pos.x,pos.y,pos.x,pos.y+500,MK_CONTROL);
        require(val(id+consoleShape)==(outerBand(n)?shape:1.),"outer shapes and broad Q limit");
    }
    for (int p=0;p<consoleBand(1,0);++p) require(before[p]==val(p),"analogue B edits stay isolated");
    require(ctl->setComponentState(state(9,before))==kResultOk,"restore before dual gestures");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    click(143,175);
    click(680,219);
    click(987,219);
    require(val(highB+consoleShape)==0,"Bell state shared between focused and split curves");
    click(987,219);
    altClick(828,219);
    require(val(highB+consoleGain)==.5 && val(highB+consoleShape)==1 &&
            val(highB+consoleHz)==before[highB+consoleHz],"Alt-click on frequency resets gain only");
    click(570,175);
    require(!val(bOn) && val(aOn),"dual EQ B bypass");
    click(766,106); // The bypassed panel is hidden. Use the signal chain.
    require(val(bOn),"dual EQ B restored from chain");
    click(905,175);
    require(val(eqModeA) && !val(eqModeB),"open EQ B graph from dual view");
    click(175,175);
    click(209,175);
    SendMessageW(child,WM_RBUTTONDOWN,0,MAKELPARAM(693,175));
    render();
    require(val(lf+consoleGain)==.5 && val(lf+consoleHz)==before[lf+consoleHz] &&
            val(lf+consoleShape)==1,"right-click on Bell clears only gain");
    require(ctl->setComponentState(state(9,defaults))==kResultOk,"reset modes");
    SendMessageW(child,WM_TIMER,1,0);
    render();
    // Bypassing the other EQ must make its stored curve completely invisible.
    for (int side:{0,1}) {
        click(side?90:50,175);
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
            if (val(id)!=1 || plain(id+kind,val(id+kind))!=shape)
                std::fprintf(stderr,"EQ %d band %d expected %d, got %.2f enabled %.1f freq %.3f\n",side,n,int(shape),plain(id+kind,val(id+kind)),val(id),val(id+hz));
            require(val(id)==1 && plain(id+kind,val(id+kind))==shape,"six graph placements");
            require(std::abs(plain(id+q,val(id+q))-initialQ(shape))<1.e-7,"placement Q");
            if (isPass(shape)) require(val(id+db)==.5 && val(slopeId(id))==1./3,"neutral pass defaults");
        }
        click(211,175);
        drag(814,175,814,142);
        drag(814,175,814,175,MK_CONTROL);
        require(std::abs(plain(band(side,0,q),val(band(side,0,q)))-smoothQ)<1.e-7,"shelf Q reset");
        for (auto shape:{HighPass,LowPass}) {
            probe=defaults;
            int base=band(side,0);
            probe[base]=1;
            probe[base+hz]=.5;
            probe[base+kind]=specs[base+kind].norm(shape);
            probe[base+db]=.75;
            graph();
            drag(549,382,570,340);
            require(val(base+hz)>.5 && val(base+db)==.75 &&
                    std::abs(plain(base+q,val(base+q))-std::pow(10.,42.*48/324/20))<1.e-6,"pass drag cutoff and Q");
            drag(570,340,570,382,MK_CONTROL);
            require(std::abs(plain(base+q,val(base+q))-1)<1.e-6 && val(base+db)==.75,"Ctrl drag retains Q gesture");
            SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(570,382));
            SendMessageW(child,WM_KEYDOWN,VK_TAB,0);
            SendMessageW(child,WM_CHAR,'3',0);
            SendMessageW(child,WM_KEYDOWN,VK_RETURN,0);
            require(std::abs(plain(base+q,val(base+q))-3)<1.e-6 && val(base+db)==.75,"Tab skips stored gain");
            render();
            wheel(720,175,-1);
            require(val(slopeId(base))==0,"6 dB slope");
            double savedQ=val(base+q);
            drag(570,402,600,330);
            wheel(600,402,1);
            drag(814,175,814,140);
            require(val(base+q)==savedQ && val(base+hz)>.54 && val(base+db)==.75,"6 dB frequency only");
            render(argc>6 && side==1 && shape==LowPass?argv[6]:nullptr);
            for (int step=1;step<=3;++step) {
                wheel(720,175,1);
                require(val(slopeId(base))==step/3. && val(base+q)==savedQ,"resonance retained on slope change");
            }
            render(argc>5 && side==0 && shape==HighPass?argv[5]:nullptr);
            drag(720,175,720,175,MK_CONTROL);
            require(val(slopeId(base))==1./3,"reset to 12 dB");
        }
        probe=defaults;
        graph();
    }
    click(62,175);
    auto typeValue=[&](int x,int y,const wchar_t* text) {
        SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(x,y));
        for (auto c:std::wstring(text)) SendMessageW(child,WM_CHAR,c,0);
        SendMessageW(child,WM_KEYDOWN,VK_RETURN,0);
        render();
    };
    typeValue(486,766,L"12.5k");
    require(std::abs(plain(emphasisHz,val(emphasisHz))-12500)<.01,"type into emphasis readout");
    wheel(486,748,-1);
    require(plain(emphasisHz,val(emphasisHz))<12500,"emphasis frequency wheel");
    drag(486,748,486,748,MK_CONTROL);
    require(val(emphasisHz)==defaults[emphasisHz],"emphasis frequency reset");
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
    click(540,382);
    require(val(band(0,0))==1 && val(band(0,0,db))==.5,"expanded graph mapping");
    SendMessageW(child,WM_RBUTTONDOWN,0,MAKELPARAM(540,382));
    render();
    drag(540,575,540,663);
    require(viewHeight()==902,"resize graph by grip");
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(540,663));
    render();
    require(viewHeight()==814,"reset grip");
    drag(314,696,314,716);
    require(val(gateHold)<defaults[gateHold],"hold dial on tall layout");
    drag(314,696,314,696,MK_CONTROL);
    require(val(gateHold)==defaults[gateHold],"hold reset");
    drag(540,575,540,443);
    require(viewHeight()==682,"compact graph");
    click(1000,175);
    render(argc>9?argv[9]:nullptr);
    click(143,175);
    click(1000,175);
    render(argc>11?argv[11]:nullptr);
    click(606,219);
    drag(957,219,957,200);
    require(val(eqModeB) && val(consoleBand(1,1)+consoleShape)>.5 &&
            val(consoleBand(0,1)+consoleShape)==.5,"compact dual panel");
    drag(957,219,957,219,MK_CONTROL);
    click(49,219);
    click(175,175);
    auto compactPos=handle(lf,192);
    drag(compactPos.x,compactPos.y,compactPos.x+45,compactPos.y-16);
    require(val(lf+consoleHz)>.5 && std::abs(plain(lf+consoleGain,val(lf+consoleGain))-4)<1.e-6,"compact handle mapping");
    drag(428,175,428,175,MK_CONTROL);
    drag(533,175,533,175,MK_CONTROL);
    require(val(eqModeA) && val(eqModeB),"compact A graph leaves model unchanged");
    click(143,175);
    click(395,175);
    require(!val(eqModeA) && val(eqModeB),"open EQ A graph from dual view");
    click(905,175);
    click(175,175);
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
    typeValue(277,616,L"120");
    typeValue(357,634,L"8k");
    require(std::abs(plain(gateHP,val(gateHP))-120)<.01 &&
            std::abs(plain(gateLP,val(gateLP))-8000)<.01,"sidechain knob and readout entry");
    drag(277,634,277,634,MK_CONTROL);
    drag(357,616,357,616,MK_CONTROL);
    require(val(gateHP)==0 && val(gateLP)==1,"reset both sidechain filters to Off");
    drag(277,616,277,575);
    drag(357,616,357,641);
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
    drag(542,316,604,268);
    require(ctl->getParamNormalized(band(0,2,db))>.7,"drag node");
    drag(604,268,604,236,MK_CONTROL);
    require(ctl->getParamNormalized(band(0,2,q))>defaults[band(0,2,q)],"ctrl Q");
    // One held gesture with two modifier transitions.
    beginDrag(604,268);
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(604,261));
    double g=val(band(0,2,db)), width=val(band(0,2,q));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON|MK_CONTROL,MAKELPARAM(604,250));
    require(g==val(band(0,2,db)) && width<val(band(0,2,q)),"switch to Q during drag");
    width=val(band(0,2,q));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(604,257));
    require(g>val(band(0,2,db)) && width==val(band(0,2,q)),"resume gain during drag");
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(604,257));
    render();
    click(90,175);
    const double originalA=val(band(0,2,db));
    click(283,175); click(439,175);
    drag(542,316,483,347);
    require(val(band(1,2,db))<.4 && val(band(0,2,db))==originalA,"independent B edit");
    click(55,175);
    click(428,497); click(605,497); click(37,514);
    drag(545,624,545,597);
    drag(486,624,486,632);
    require(val(emphasisGain)>.5 && val(emphasisHz)<defaults[emphasisHz],"compact emphasis knobs");
    drag(884,594,884,576);
    require(val(compMakeup)>defaults[compMakeup],"makeup knob");
    const double cleanMakeup=val(compMakeup), cleanRatio=val(ratio);
    const double cleanAttack=val(attack);
    drag(726,594,726,584);
    require(val(attack)>cleanAttack,"Clean retains conventional timing travel");
    drag(726,594,726,604);
    click(676,517);
    require(val(compMode)==1 && val(compOn)==1,"switch to FET");
    for (int id:{fetAttack,fetRelease}) {
        const int x=id==fetAttack?726:781;
        wheel(x,594,1);
        require(val(id)<defaults[id],"FET wheel up shortens time");
        drag(x,594,x,390);
        require(val(id)==0,"clockwise endpoint is fastest");
        drag(x,594,x,804);
        require(val(id)==1,"counterclockwise endpoint is slowest");
        drag(x,594,x,594,MK_CONTROL);
        require(val(id)==defaults[id],"FET timing reset");
    }
    // Exercise both directions and live modifier changes. Only the hidden
    // host's thread-local keyboard state changes during these gestures.
    for (int x:{616,891}) {
        const int lead=x==616?fetInput:fetOutput, other=x==616?fetOutput:fetInput;
        beginDrag(x,594);
        BYTE keys[256]{};
        GetKeyboardState(keys);
        auto moveGain=[&](int y,bool linked,WPARAM flags=0) {
            keys[VK_MENU]=keys[VK_LMENU]=linked?0x80:0;
            SetKeyboardState(keys);
            SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON|flags,MAKELPARAM(x,y));
        };
        moveGain(578,false);
        require(std::abs(plain(lead,val(lead))-4.8)<1e-8 && val(other)==.5,"unlinked FET gain");
        moveGain(558,true);
        require(std::abs(plain(lead,val(lead))-10.8)<1e-8 &&
                std::abs(plain(other,val(other))+6.)<1e-8,"Alt applies equal and opposite dB changes");
        moveGain(538,true,MK_SHIFT);
        require(std::abs(plain(other,val(other))+6.9)<1e-8,"fine linked adjustment");
        moveGain(810,true);
        require(std::abs(plain(lead,val(lead))+19.2)<1e-8 && val(other)==1.,"stop at linked gain limit");
        moveGain(800,false);
        require(val(other)==1. && plain(lead,val(lead))>-19.2,"release Alt resumes one knob");
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(x,800));
        drag(616,594,616,594,MK_CONTROL);
        drag(891,594,891,594,MK_CONTROL);
    }
    for (int i=1;i<=5;++i) {
        wheel(671,594,1);
        require(val(fetRatio)==std::min(i,4)*.25,"FET ratio wheel");
    }
    wheel(671,594,-1);
    require(val(fetRatio)==.75,"FET ratio wheel down from All");
    drag(671,594,671,594,MK_CONTROL);
    require(val(fetRatio)==0,"reset to 4:1");
    beginDrag(671,594);
    for (int px=1;px<=112;++px) {
        SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(671,594-px));
        require(val(fetRatio)==.25*std::round(px/28.),"slow FET ratio drag");
    }
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(671,482));
    drag(616,594,616,568);
    drag(726,594,726,567);
    drag(781,594,781,584);
    drag(836,594,836,632);
    drag(891,594,891,608);
    require(val(fetInput)>.5 && val(fetAttack)<defaults[fetAttack] && val(fetRelease)<defaults[fetRelease] &&
            val(fetMix)<1 && val(fetOutput)<.5,"FET dials");
    double fetDrive=val(fetInput);
    click(622,517);
    require(val(compMode)==0 && val(compMakeup)==cleanMakeup && val(ratio)==cleanRatio &&
            val(fetInput)==fetDrive && val(fetRatio)==1,"compressors retain independent values");
    require(ctl->getParamNormalized(hpOn)==1 && ctl->getParamNormalized(driveOn)==1 &&
            ctl->getParamNormalized(compOn)==1,"toggles");
    click(211,175); click(439,175);
    click(355,175); click(439,175);
    drag(244,316,257,342);
    drag(836,316,810,293);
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
    patch[eqModeB]=1;
    patch[consoleBand(1,1)+consoleGain]=.35;
    patch[consoleBand(1,3)+consoleShape]=1;
    patch[compMode]=1;
    patch[consoleModelA]=1;
    patch[consoleBand(0,3)+consoleShape]=1;
    patch[consoleBand(0,3)+consoleGain]=.65;
    patch[character]=specs[character].norm(Cubic);
    require(component->setState(state(15,patch,0))==kResultOk,"processor state");
    auto saved=owned(new MemoryStream);
    require(component->getState(saved)==kResultOk,"save preset");
    saved->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(saved)==kResultOk,"round trip");
    for (int i=0;i<parameterCount;++i) require(patch[i]==val(i),"state mismatch");
    render();
    click(622,517);
    patch[compMode]=0;
    require(component->setState(state(15,patch,0))==kResultOk,"restore Clean");
    ProcessSetup setup{kRealtime,kSample32,512,48000};
    require(audio->setupProcessing(setup)==kResultOk && audio->getLatencySamples()==40 && component->setActive(true)==kResultOk,"audio setup");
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
                l[i]=float(signal*.31); r[i]=float(signal*.21);
            }
            require(audio->process(process)==kResultOk,"process audio");
            if (k%4==3) SendMessageW(child,WM_TIMER,1,0);
        }
    };
    click(887,44); run(16); // off
    click(932,44); run(24); // input
    click(977,44); run(40); // output
    render(argc>4?argv[4]:nullptr);
    SendMessageW(child,WM_LBUTTONDBLCLK,0,MAKELPARAM(540,443));
    require(viewHeight()==814,"restore tall EQ");
    click(143,175);
    render(argc>3?argv[3]:nullptr);
    click(480,175);
    click(160,219);
    require(val(eqModeA) && val(eqModeB),"dual Console curves with the analyzer running");
    render(argc>18?argv[18]:nullptr);
    click(395,175);
    click(905,175);
    render(argc>17?argv[17]:nullptr);
    click(676,649);
    require(val(compMode)==1 && val(fetRatio)==1,"FET recall in tall layout");
    patch[compMode]=1;
    require(component->setState(state(15,patch,0))==kResultOk,"FET audio preview");
    run(40);
    render(argc>19?argv[19]:nullptr);
    // Withhold WM_TIMER during a busy drag. The needle must still move
    // before button-up, even with no timer messages from the host loop.
    const double previousInput=val(fetInput);
    beginDrag(616,726);
    auto previousNeedle=render(nullptr,false,false,true);
    int movements=0;
    for(int i=1;i<=6;++i) {
        const float amplitude=i<4?.8f:.001f;
        for(int j=0;j<512;++j) l[j]=r[j]=float(amplitude*std::sin(6.283185307179586*j/32));
        for(int block=0;block<8;++block)
            require(audio->process(process)==kResultOk,"audio while dragging FET Input");
        Sleep(20);
        SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(616,726-3*i));
        auto current=render(nullptr,false,false,true);
        if(current!=previousNeedle) ++movements;
        previousNeedle=current;
    }
    require(movements>=3 && val(fetInput)>previousInput,"GR stays live during FET Input drag");
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(616,708));
    require(ctl->setParamNormalized(fetInput,previousInput)==kResultOk,"restore FET Input");
    for(int style:{SoftDrive,BiasedTanh,Cubic}){
        patch[character]=specs[character].norm(style);
        require(component->setState(state(15,patch,0))==kResultOk,"new drive audio state");
        require(ctl->setComponentState(state(15,patch,0))==kResultOk && val(amount)==patch[amount] &&
                val(character)==patch[character],"drive state with shared gain");
        run(48);
        int pic=style==SoftDrive?20:style==BiasedTanh?21:29;
        render(argc>pic?argv[pic]:nullptr);
    }
    require(f->countClasses()==2,"only one processor and its controller");
    TestHandler handler;
    handler.audio=audio;
    ctl->setComponentHandler(&handler);
    auto load=[&](const Values& preset){
        require(component->setState(state(11,preset))==kResultOk &&
                ctl->setComponentState(state(11,preset))==kResultOk,"load original 0.8.0 preset");
        SendMessageW(child,WM_TIMER,1,0); render();
    };
    auto tracking=defaults;
    tracking[liveOS]=1./3;
    tracking[renderOS]=2./3;
    auto colored=tracking;
    colored[compOn]=colored[compMode]=colored[fetRatio]=colored[driveOn]=1;
    for (int os=1;os<=3;++os) {
        // Start each impulse with empty histories, outside the preset crossfade.
        audio->setProcessing(false);
        colored[liveOS]=os/3.;
        load(colored);
        require(audio->setProcessing(true)==kResultOk,"start FET impulse");
        std::fill_n(l,512,0.f); std::fill_n(r,512,0.f);
        l[0]=.25f;
        ib.silenceFlags=ob.silenceFlags=0;
        require(audio->getLatencySamples()==40 && audio->process(process)==kResultOk,"FET reported delay");
        require(std::max_element(ol,ol+512)==ol+40 && ol[40]>.1f,"FET + Drive + Clip impulse alignment");
        for (float x:orr) require(x==0,"no FET channel bleed");
    }
    load(tracking);
    auto impulse=[&](int delay) {
        std::fill_n(l,512,0.f); std::fill_n(r,512,0.f);
        l[0]=.5f; r[0]=-.25f;
        ib.silenceFlags=ob.silenceFlags=0;
        require(audio->getLatencySamples()==delay && audio->process(process)==kResultOk,"reported delay");
        for (int i=0;i<512;++i)
            require(ol[i]==(i==delay?.5f:0.f) && orr[i]==(i==delay?-.25f:0.f),"actual sample delay");
    };
    click(791,44);
    require(handler.restarts==1 && handler.delay==0,"host sees new delay on first notification");
    render(argc>23?argv[23]:nullptr);
    click(565,44); click(667,44);
    require(val(liveOS)==tracking[liveOS] && val(renderOS)==tracking[renderOS],"menus disabled while tracking");
    auto tracked=owned(new MemoryStream);
    require(component->getState(tracked)==kResultOk,"save tracking mode");
    impulse(0);
    click(791,44);
    require(handler.restarts==2 && handler.delay==40,"restore latency");
    require(val(liveOS)==tracking[liveOS] && val(renderOS)==tracking[renderOS],"restore oversampling");
    auto recall=[&] {
        tracked->seek(0,IBStream::kIBSeekSet,nullptr);
        require(component->setState(tracked)==kResultOk,"recall tracking processor");
        tracked->seek(0,IBStream::kIBSeekSet,nullptr);
        require(ctl->setComponentState(tracked)==kResultOk && val(liveOS)==tracking[liveOS] &&
                val(renderOS)==tracking[renderOS],"recall tracking controller");
        SendMessageW(child,WM_TIMER,1,0); render();
    };
    recall(); recall();
    require(handler.restarts==3 && handler.delay==0,"recall only notifies on change");
    require(component->setState(state(12,defaults))!=kResultOk && audio->getLatencySamples()==0,"truncated mode");
    load(defaults);
    require(handler.restarts==4 && handler.delay==40,"legacy presets return to normal latency");
    audio->setProcessing(false);
    component->setActive(false);
    require(component->setActive(true)==kResultOk && audio->setProcessing(true)==kResultOk,"resume normal");
    impulse(40);
    for(int repeat=0;repeat<3;++repeat) {
        click(791,44); impulse(0);
        click(791,44); impulse(40);
    }
    audio->setProcessing(false);
    component->setActive(false);
    recall();
    ParameterChanges changes(3);
    auto point=[&](ParamID id,int32 offset,double value) {
        int32 queueIndex=0,pointIndex=0;
        auto* queue=changes.addParameterData(id,queueIndex);
        require(queue && queue->addPoint(offset,value,pointIndex)==kResultOk,"queue test automation");
    };
    process.inputParameterChanges=&changes;
    for (auto mode:{kRealtime,kOffline}) {
        setup.processMode=process.processMode=mode;
        require(audio->setupProcessing(setup)==kResultOk && audio->getLatencySamples()==0 &&
                component->setActive(true)==kResultOk && audio->setProcessing(true)==kResultOk,
                "zero-latency setup and reported latency");
        std::fill_n(l,512,0.f); std::fill_n(r,512,0.f);
        l[0]=.5f; r[0]=-.25f;
        changes.clearQueue();
        point(liveOS,11,1); point(renderOS,47,1);
        ib.silenceFlags=ob.silenceFlags=0;
        require(audio->process(process)==kResultOk &&
                std::equal(l,l+512,ol) && std::equal(r,r+512,orr),"sample-zero signal through VST3 wrapper");

        changes.clearQueue();
        // A sparse queue must take effect at the correct block offset, including
        // its second point. The engine smooths edits on an eight-sample grid.
        point(inputGain,24,.625); point(inputGain,256,defaults[inputGain]);
        std::fill_n(l,512,.25f);
        std::fill_n(r,512,-.125f);
        ib.silenceFlags=ob.silenceFlags=0;
        require(audio->process(process)==kResultOk,"process sparse automation");
        // A 6 dB step has a 5 ms time constant, so the ramp is still moving
        // when the second point arrives. Check both sides of each boundary.
        constexpr double tau=48000*.005;
        for(int i:{0,23,24,255,256,511}) {
            int elapsed=(i/8+1)*8;
            double rise=std::clamp(elapsed-24,0,256-24);
            double fall=std::max(0,elapsed-256);
            double dbs=6*(1-std::exp(-rise/tau))*std::exp(-fall/tau);
            require(std::abs(ol[i]-.25*std::pow(10.,dbs/20))<1.e-6,
                    "zero-latency sparse automation timing");
        }
        audio->setProcessing(false);
        component->setActive(false);
    }
    ctl->setComponentHandler(nullptr);
    view->setFrame(nullptr);
    // Reset display holds for each bus layout. Compare both moving needles
    // and the four LED columns from the actual VST3 editor.
    load(defaults);
    process.inputParameterChanges=nullptr;
    setup.processMode=process.processMode=kRealtime;
    auto referenceTone=[&](int channels,bool invert=false) {
        require(view->removed()==kResultOk,"detach for bus change");
        SpeakerArrangement bus=channels==1?SpeakerArr::kMono:SpeakerArr::kStereo;
        require(audio->setBusArrangements(&bus,1,&bus,1)==kResultTrue &&
                audio->setupProcessing(setup)==kResultOk && component->setActive(true)==kResultOk &&
                audio->setProcessing(true)==kResultOk,"meter bus setup");
        require(view->attached(parent,kPlatformTypeHWND)==kResultOk,"attach meter view");
        child=GetWindow(parent,GW_CHILD);
        ib.numChannels=ob.numChannels=channels;
        in[1]=channels==1?nullptr:r;
        out[1]=channels==1?nullptr:orr;
        for(int block=0;block<64;++block) {
            for(int i=0;i<512;++i) {
                l[i]=float(std::pow(10.,-.9)*std::sin(6.283185307179586*(block*512+i)/48.));
                if(channels==2) r[i]=invert?-l[i]:l[i];
            }
            ib.silenceFlags=ob.silenceFlags=0;
            require(audio->process(process)==kResultOk,"process reference tone");
        }
        SendMessageW(child,WM_TIMER,1,0);
        auto result=render(argc>24 && channels==1?argv[24]:nullptr,false,true);
        audio->setProcessing(false);
        component->setActive(false);
        return result;
    };
    const auto mono=referenceTone(1);
    require(referenceTone(2)==mono && referenceTone(2,true)==mono,"mono, dual mono and opposite polarity meters agree");
    ViewRect box(0,0,1080,814);
    require(view->checkSizeConstraint(&box)==kResultTrue && view->onSize(&box)==kResultOk,"resize");
    render(argc>7?argv[7]:nullptr);
    ViewRect minimum(0,0,810,500);
    require(view->checkSizeConstraint(&minimum)==kResultTrue && view->onSize(&minimum)==kResultOk,"minimum width");
    require(minimum.getWidth()==906 && minimum.getHeight()==512,"minimum size includes shared meter scale");
    render(argc>22?argv[22]:nullptr);
    require(view->removed()==kResultOk,"detach");
    view->release();
    DestroyWindow(parent);
    pc->disconnect(cc);
    cc->disconnect(pc);
    cc->release(); pc->release(); audio->release();
    component->terminate();
    component->release();
    ctl->terminate();
    ctl->release();
    f->release();
    quit();
    FreeLibrary(lib);
    std::puts("Editor smoke test passed.");
}
