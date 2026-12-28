#include "Plugin.h"
#include "Dsp.h"
#include "ReductionMeter.h"
#include "public.sdk/source/common/pluginview.h"
#include "pluginterfaces/base/keycodes.h"
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstring>
#include <cwchar>
#include <memory>
#include <optional>
#include <chrono>

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace Gdiplus;

namespace dundastrip {
namespace {


constexpr int width=1208, height=682;
constexpr float defaultBottom=424;
constexpr int defaultExtra=132, maxExtra=320;
constexpr wchar_t windowClass[]=L"DundaStripEditor_6CD9C06C";
const ViewRect initialRect(0,0,width,height+defaultExtra);
const Color back(15,19,26), panel(25,31,41), field(34,42,54), edge(49,60,75),
            white(238,244,249), dim(164,178,196), muted(110,128,149),
            mint(96,232,196), lilac(186,157,255), gold(255,185,98),
            ice(119,191,252), salmon(255,130,126);
const Color keyTint(148,222,161);
const Color tints[]={ice,ice,mint,gold,lilac,ice,keyTint};
using Str=std::wstring;
// Only the panel travel is reversed. Host values, presets and typed times
// retain the original time calibration.
bool speedDial(int id) { return id==fetAttack || id==fetRelease; }
bool fetGain(int id) { return id==fetInput || id==fetOutput; }
Color fade(Color c,int alpha) { return Color(BYTE(alpha),c.GetR(),c.GetG(),c.GetB()); }
Color shade(Color c,float factor) {
    auto channel=[factor](BYTE v){return BYTE(std::min(255.f,v*factor));};
    return Color(channel(c.GetR()),channel(c.GetG()),channel(c.GetB()));
}
Str wide(const std::string& s) { return {s.begin(),s.end()}; }
Str num(double x,int digits=1)
{
    wchar_t buf[40];
    swprintf_s(buf,L"%.*f",digits,x);
    return buf;
}
Str valueText(int id,double norm)
{
    const auto& spec=specs[id];
    double p=plain(id,norm);
    if (spec.steps()) return wide(spec.options[int(p)]);
    if (spec.unit=="Hz") return p>=1000?num(p/1000,2)+L" kHz":num(p,0)+L" Hz";
    if (spec.unit=="dB") return (p>0?L"+":L"")+num(p)+L" dB";
    if (id==ratio) return norm>=1. ? L"∞:1" : num(p,p>=100?0:1)+L":1";
    if (id==fetAttack) return num(p,0)+L" µs";
    if (id==mix || id==fetMix) return num(p,0)+L"%";
    if (id==gateHold && p<.05) return L"0 ms";
    if (spec.unit=="ms") return num(p,p>=100?0:p<.1?2:1)+L" ms";
    return L"Q  "+num(p,p<1?3:2);
}

void roundedPath(GraphicsPath& path, float x, float y, float w, float h, float r)
{
    path.AddArc(x, y, r, r, 180.f, 90.f);
    path.AddArc(x + w - r, y, r, r, 270.f, 90.f);
    path.AddArc(x + w - r, y + h - r, r, r, 0.f, 90.f);
    path.AddArc(x, y + h - r, r, r, 90.f, 90.f);
    path.CloseFigure();
}

void rounded(Graphics& canvas, float x, float y, float w, float h, float r, Color fill, Color edge)
{
    GraphicsPath path;
    roundedPath(path, x, y, w, h, r);
    SolidBrush brush(fill);
    Pen pen(edge);
    canvas.FillPath(&brush, &path);
    canvas.DrawPath(&pen, &path);
}


struct Art {
    Graphics& g;
    void box(float x,float y,float w,float h,Color fill,Color rim,float radius=12) {
        rounded(g,x,y,w,h,radius,fill,rim);
    }
    void text(const Str& t,float x,float y,float w,float h,float size,Color c,bool bold=false,bool center=true) {
        Font font(L"Segoe UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
        SolidBrush brush(c);
        StringFormat fmt;
        fmt.SetAlignment(center?StringAlignmentCenter:StringAlignmentNear);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetFormatFlags(StringFormatFlagsNoWrap|StringFormatFlagsNoClip);
        g.DrawString(t.c_str(),-1,&font,RectF(x,y,w,h),&fmt,&brush);
    }
    void line(float x,float y,float u,float v,Color c,float w=1) {
        Pen p(c,w);
        p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawLine(&p,x,y,u,v);
    }
    void dot(float x,float y,float r,Color fill,Color rim,float w=1) {
        SolidBrush b(fill);
        Pen p(rim,w);
        g.FillEllipse(&b,x-r,y-r,2*r,2*r);
        g.DrawEllipse(&p,x-r,y-r,2*r,2*r);
    }
    void power(float x,float y,Color c) {
        Pen p(c,1.8f);
        p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawArc(&p,x-6.f,y-5.5f,12.f,12.f,-53.f,286.f);
        line(x,y-7,x,y-.5f,c,1.8f);
    }
};
enum Action { Nothing, Toggle, LatencySwitch, Dial, Select, Slot, Tab, Pick, Graph, Node, Menu, Scope, Grip,
              EqView, ConsolePick, ConsoleNode, ConsoleTitle, Probe, Focus };
struct Hit {
    Action action=Nothing;
    int id=-1, option=0;
    RectF rect{};
    int stage=-1;
};

// Values in panel units, independent of the two EQs' knob tapers.
struct BandData {
    BandShape type;
    double frequency,gainDb,width,slope;
    bool active;
};

class Editor final : public CPluginView {
public:
    explicit Editor(Controller* owner) : CPluginView(&initialRect), controller(owner)
    {
        v=defaults;
    }
    ~Editor() override { close(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override
    {
        return type && std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API attached(void* parent, FIDString type) override
    {
        if (!parent || window || isPlatformTypeSupported(type) != kResultTrue)
            return kResultFalse;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           windowClass, &instance);
        if (!instance)
            return kResultFalse;
        WNDCLASSW wc {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = dispatch;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = windowClass;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return kResultFalse;
        GdiplusStartupInput startup;
        if (GdiplusStartup(&graphicsToken, &startup, nullptr) != Ok)
            return kResultFalse;
        window = CreateWindowExW(0, windowClass, L"DundaStrip", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 0, 0, rect.getWidth(), rect.getHeight(), static_cast<HWND>(parent),
                                 nullptr, instance, this);
        if (!window) {
            close();
            return kResultFalse;
        }
        trace.fill(-96.f);
        lastPoll=lastSpectrum=-1;
        lastMode=-1;
        controller->pollMeters(scope);
        inMeter = outMeter = {};
        needle={};
        sync();
        SetTimer(window, 1, 15, nullptr);
        return CPluginView::attached(parent, type);
    }

    tresult PLUGIN_API removed() override
    {
        close();
        return CPluginView::removed();
    }

    tresult PLUGIN_API onSize(ViewRect* size) override
    {
        if (!size || size->getWidth() <= 0 || size->getHeight() <= 0)
            return kInvalidArgument;
        float extra=size->getHeight()*float(width)/size->getWidth()-height;
        extraHeight=extra<1 ? 0 : std::min(extra,float(maxExtra));
        bottom=defaultBottom+extraHeight;
        invalidate();
        if (window)
            SetWindowPos(window, nullptr, 0, 0, size->getWidth(), size->getHeight(),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return CPluginView::onSize(size);
    }

    tresult PLUGIN_API canResize() override { return kResultTrue; }
    tresult PLUGIN_API onKeyDown(char16 key,int16,int16 modifiers) override
    {
        return modifiers==kCommandKey && bandKey(key) ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API checkSizeConstraint(ViewRect* size) override
    {
        if (!size) return kInvalidArgument;
        int w=std::clamp(int(size->getWidth()),906,2416);
        size->right=size->left+w;
        auto scaled=[w](int h){ return int(std::round(w*double(h)/width)); };
        size->bottom=size->top+std::clamp(int(size->getHeight()),scaled(height),scaled(height+maxExtra));
        return kResultTrue;
    }

private:
    void resizeGraph(float extra) {
        int desired=int(std::round((height+std::clamp(extra,0.f,float(maxExtra)))*sx()));
        if (desired==rect.getHeight()) return;
        ViewRect request(0,0,rect.getWidth(),desired);
        // The host commits the requested resize via onSize.
        if (plugFrame) plugFrame->resizeView(this,&request);
    }
    static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l)
    {
        if (message == WM_NCCREATE) {
            auto* editor = static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(editor));
            editor->window = hwnd;
        }
        auto* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return editor ? editor->handle(hwnd, message, w, l) : DefWindowProcW(hwnd, message, w, l);
    }

    void tickMeters(HWND hwnd,double now)
    {
        lastPoll=now;
        const int mode=hasPlot()?scope:scopeOff;
        // Keep collecting samples between FFTs. Meter-only requests must
        // not switch the analyzer off or discard its ring buffer.
        const bool spectrumDue=mode!=lastMode || (mode && now-lastSpectrum>=.035);
        if (spectrumDue) { lastMode=mode; lastSpectrum=now; }
        auto m=controller->pollMeters(mode,spectrumDue);
        // A long host block can span several UI ticks. Don't treat a missing
        // audio message as silence and bounce the GR needle back to zero.
        const bool waiting=m.input.vu<0 && now-inMeter.lastAudio<.09;
        if (!waiting) lastCompression=m.compression;
        bool redraw=inMeter.update(m.input,now);
        redraw|=outMeter.update(m.output,now);
        redraw|=needle.update(v[compOn]>=.5 && v[bypass]<.5 ? lastCompression:0.,now);
        auto updateLight=[&](int i,int id,double attenuation) {
            double db=-level(1-std::min(.999999,attenuation));
            bool off=v[id]<.5 || v[bypass]>=.5;
            if (db<.01 || off) db=0;
            if (db>=lightDb[i] || now>=holdUntil[i] || off) {
                redraw|=db!=lightDb[i];
                lightDb[i]=db;
                holdUntil[i]=now+.16;
            }
        };
        if (!waiting) {
            updateLight(0,driveOn,m.saturation);
            updateLight(1,clipOn,m.reduction);
        }
        bool passing=(waiting?gateOpen:m.openness>.01) && v[gateOn]>=.5 && v[bypass]<.5;
        redraw|=passing!=gateOpen;
        gateOpen=passing;
        if (mode && spectrumDue) {
            Spectrum bins{};
            bool fresh=controller->readSpectrum(mode,bins);
            for (int i=0;i<spectrumSize;++i) {
                float dbfs=fresh?std::clamp(bins[i],-96.f,0.f):-96.f;
                float next=dbfs>trace[i]?trace[i]+.73f*(dbfs-trace[i]):std::max(dbfs,trace[i]-2.3f);
                plotDirty|=trace[i]!=next;
                trace[i]=next;
            }
        }
        if (sync() || redraw || plotDirty || pendingKnobs()) InvalidateRect(hwnd,nullptr,FALSE);
    }

    LRESULT handle(HWND hwnd, UINT message, WPARAM w, LPARAM l)
    {
        switch (message) {
            case WM_PAINT: {
                PAINTSTRUCT paint;
                HDC dc = BeginPaint(hwnd, &paint);
                draw(dc);
                EndPaint(hwnd, &paint);
                return 0;
            }
            case WM_PRINTCLIENT:
                draw(reinterpret_cast<HDC>(w));
                return 0;
            case WM_ERASEBKGND:
                return 1;

            case WM_TIMER:
                if (w==1) tickMeters(hwnd,seconds());
                return 0;
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN:
                SetFocus(hwnd);
                down(GET_X_LPARAM(l)/sx(),GET_Y_LPARAM(l)/sy(),message,w);
                return 0;
            case WM_MOUSEMOVE:
                move(GET_X_LPARAM(l)/sx(),GET_Y_LPARAM(l)/sy(),w);
                // WM_TIMER is lower priority than mouse and paint messages.
                // Serve a due tick during continuous drags, even under capture.
                if (drag.action!=Nothing) {
                    const auto now=seconds();
                    if (now-lastPoll>=.015) {
                        tickMeters(hwnd,now);
                        UpdateWindow(hwnd);
                    }
                }
                return 0;
            case WM_MOUSELEAVE:
                hover={};
                if (!hint.empty() || probeX>=0) {
                    plotDirty|=probeX>=0;
                    probeX=-1;
                    hint.clear();
                    refreshTip();
                }
                return 0;
            case WM_LBUTTONUP:
                if (isBandLabel(drag.action)) {
                    const auto target=hit(GET_X_LPARAM(l)/sx(),GET_Y_LPARAM(l)/sy());
                    if (target.stage>=0 && target.stage!=drag.stage && dragBand)
                        pasteBand(*dragBand,target);
                }
                finishDrag(true);
                if (GetCapture()==hwnd) ReleaseCapture();
                return 0;
            case WM_CAPTURECHANGED:
                finishDrag(false);
                return 0;
            case WM_MOUSEWHEEL: {
                POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                ScreenToClient(hwnd,&pt);
                auto h=hit(pt.x/sx(),pt.y/sy());
                if (drag.action!=Nothing) return 0;
                if (h.stage>=0 && typing<0) {
                    hover=h;
                    side=h.stage;
                    selectBand(h);
                }
                if ((h.action==Menu && h.id>=bandSlopes && h.id<eqModeA) ||
                    (h.action==Dial && h.id==fetRatio)) {
                    int step=GET_WHEEL_DELTA_WPARAM(w)>0?1:-1;
                    edit(h.id,specs[h.id].norm(plain(h.id,v[h.id])+step));
                    return 0;
                }
                if (h.action==Node || h.action==ConsoleNode || h.action==Dial) {
                    int id=h.id;
                    double step=(w&MK_SHIFT?.003:.02)*GET_WHEEL_DELTA_WPARAM(w)/120.;
                    if (h.action==ConsoleNode) {
                        bool gain=(w&MK_CONTROL)!=0;
                        if (!gain && outerBand(h.id)) return 0;
                        id=consoleBand(h.stage,h.id)+(gain?consoleGain:consoleShape);
                        if (!gain) step=-step; // Up narrows the bell, like Digital.
                    } else if (h.action==Node) {
                        int base=band(h.stage,h.id);
                        if (!hasQ(v,base)) return 0;
                        id=base+((w&MK_CONTROL) && !isPass(bandShape(v,base))?db:q);
                    }
                    edit(id,v[id]+(speedDial(id)?-step:step));
                    return 0;
                }
                break;
            }
            case WM_GETDLGCODE: return typing>=0?DLGC_WANTALLKEYS:DLGC_WANTARROWS;
            case WM_KILLFOCUS: hover={}; bandSelected=false; commit(); break;
            case WM_COPY: if (bandKey('C')) return 0; break;
            case WM_PASTE: if (bandKey('V')) return 0; break;
            case WM_SYSKEYDOWN:
                if (w==VK_MENU && (drag.action==Node || drag.action==ConsoleNode)) return 0;
                break;
            case WM_SYSKEYUP: case WM_KEYUP:
                // Release even if Alt is pressed again before the mouse moves.
                if (w==VK_MENU && (drag.action==Node || drag.action==ConsoleNode)) {
                    axis=0;
                    altClickPending=false;
                    return 0;
                }
                break;
            case WM_KEYDOWN:
                if (typing>=0) {
                    if (w==VK_ESCAPE) { typing=-1; invalidate(); }
                    else if (w==VK_RETURN || w==VK_TAB) {
                        int id=typing;
                        commit();
                        if (w==VK_TAB && id>=bands && id<compMakeup) {
                            int base=band(side,selection[side]);
                            int next=id==base+q || !hasQ(v,base)?hz:id==base+hz && !isPass(bandShape(v,base))?db:q;
                            startType(base+next);
                        } else if (w==VK_TAB && isConsoleParam(id)) {
                            int index=consoleIndex(id);
                            int base=consoleBand(index/4,index%4);
                            int firstField=inspect[index/4]?consoleHz:consoleGain;
                            int nextField=inspect[index/4]?consoleGain:consoleHz;
                            if (id==base+firstField) startType(base+nextField);
                            else if (id==base+nextField && !outerBand(index%4)) startType(base+consoleShape);
                            else startType(consoleBand(index/4,(index+1)%4)+firstField);
                            consoleSelection[index/4]=consoleIndex(typing)%4;
                        }
                    } else if (w==VK_BACK && !typed.empty()) { typed.pop_back(); invalidate(); }
                    return 0;
                }
                if ((GetKeyState(VK_CONTROL)&0x8000) && !(GetKeyState(VK_SHIFT)&0x8000) &&
                    !(GetKeyState(VK_MENU)&0x8000) && (w=='C' || w=='V') &&
                    ((l&(1L<<30)) || bandKey(char16(w)))) return 0;
                if (w==VK_DELETE && !analogue(side)) { edit(band(side,selection[side]),0); return 0; }
                if (w==VK_DELETE && inspect[side] && nodeFocus) {
                    zeroGain(consoleBand(side,consoleSelection[side]));
                    nodeFocus=false;
                    return 0;
                }
                break;
            case WM_CHAR:
                if (typing>=0 && typed.size()<12 && w && (wcschr(L"0123456789.-+kK,",wchar_t(w)) ||
                    (typing==ratio && wcschr(L"inftyINFTY∞",wchar_t(w))))) {
                    typed+=w==','?L'.':wchar_t(w);
                    invalidate();
                    return 0;
                }
                break;
            case WM_NCDESTROY:
                SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
                window=nullptr;
                break;
        }
        return DefWindowProcW(hwnd,message,w,l);
    }

    void close()
    {
        finishDrag(false);
        if (window) { KillTimer(window,1); controller->pollMeters(scopeOff); DestroyWindow(window); }
        if (instance) { UnregisterClassW(windowClass,instance); instance=nullptr; }
        layer.reset();
        layerPixels.clear();
        framePixels.clear();
        if (graphicsToken) { GdiplusShutdown(graphicsToken); graphicsToken=0; }
    }
    static double seconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    float sx() const { return float(rect.getWidth())/width; }
    float sy() const { return float(rect.getHeight())/(height+extraHeight); }
    bool analogue(int stage) const { return v[eqModeA+stage]>=.5; }
    bool pink(int stage) const { return v[consoleModelA+stage]>=.5; }
    const Spec& scaleFor(int id) const {
        return controlSpec(id,isConsoleGain(id) && pink(consoleIndex(id)/4));
    }
    bool showKnobs(int stage) const { return analogue(stage) && !inspect[stage]; }
    bool hasPlot() const { return !showKnobs(side) || (!focused && !showKnobs(1-side)); }
    static float panelX(int stage) { return 32+520*stage; }
    struct Plot { float left,right,top; };
    Plot plot(int stage) const {
        if (focused) return {70,1028,220};
        const float x=panelX(stage);
        return {x+36,x+476,264};
    }
    void invalidate() { dirty=true; if (window) InvalidateRect(window,nullptr,FALSE); }
    void refreshTip() {
        tipDirty=true;
        if (window) InvalidateRect(window,nullptr,FALSE);
    }
    bool pendingKnobs() const {
        return std::any_of(knobs.begin(),knobs.end(),[](const auto& k){return k.changed;});
    }
    void followPower() {
        // Don't move a captured control out from under a gesture.
        pendingFocus=drag.action!=Nothing;
        if (pendingFocus) return;
        const bool a=v[aOn]>=.5,b=v[bOn]>=.5;
        if (a!=b) {
            side=b?1:0;
            if (!focused) autoFocus=true;
            focused=true;
        } else if (autoFocus) {
            focused=autoFocus=false;
        }
        nodeFocus=bandSelected=false;
        probeX=-1;
        hover={};
        hint.clear();
        dirty=true;
    }
    bool sync() {
        Values next{};
        for (int i=0;i<parameterCount;++i) next[i]=controller->getParamNormalized(i);
        double sr=controller->curveSampleRate();
        if (next==v && sr==rate && zero==controller->isZeroLatency()) return false;
        if (sr!=rate || zero!=controller->isZeroLatency()) dirty=true;
        // Lower-row dials have fixed hit areas. Updating them doesn't require
        // rebuilding EQ paths, labels, meter faces or the hit list.
        for (int id=0;!dirty && id<parameterCount;++id) {
            if (v[id]==next[id]) continue;
            auto it=std::find_if(knobs.begin(),knobs.end(),[id](const auto& k){return k.id==id;});
            if (it==knobs.end()) dirty=true;
            else it->changed=true;
        }
        zero=controller->isZeroLatency();
        const bool powerChanged=v[aOn]!=next[aOn] || v[bOn]!=next[bOn];
        if (v[eqModeA]!=next[eqModeA] || v[eqModeB]!=next[eqModeB]) {
            hover={};
            bandSelected=false;
        }
        v=next; rate=sr;
        if (powerChanged) followPower();
        return true;
    }
    void zone(Action a,int id,float x,float y,float w,float h,int option=0) {
        zones.push_back({a,id,option,RectF(x,y+zoneOffset,w,h),zoneStage});
    }
    Hit hit(float x,float y) const {
        for (auto it=zones.rbegin();it!=zones.rend();++it)
            if (it->rect.Contains(x,y)) return *it;
        return {};
    }
    void setValue(int id,double norm) {
        norm=snap(id,norm);
        controller->setParamNormalized(id,norm);
        controller->performEdit(id,norm);
        sync();
        // Send every edit to the host, but coalesce high-rate pointer events
        // into the next meter frame instead of repainting for each event.
        if (window && (dirty || drag.action!=Dial)) InvalidateRect(window,nullptr,FALSE);
    }
    void edit(int id,double n) {
        controller->beginEdit(id);
        setValue(id,n);
        controller->endEdit(id);
    }
    void startType(int id) { typing=id; typed.clear(); invalidate(); }
    void commit() {
        if (typing<0) return;
        int id=typing; typing=-1;
        if (id==ratio && (typed==L"∞" || !_wcsicmp(typed.c_str(),L"inf") ||
                          !_wcsicmp(typed.c_str(),L"infinity"))) {
            edit(ratio,1.); return;
        }
        wchar_t* end=nullptr;
        double p=wcstod(typed.c_str(),&end);
        if (end!=typed.c_str() && std::isfinite(p)) {
            if (*end=='k'||*end=='K') p*=1000;
            edit(id,scaleFor(id).norm(p));
        }
        invalidate();
    }
    void setShape(int base,BandShape type) {
        const auto& width=specs[base+q];
        // Keep user-edited Q when switching shapes.
        if (std::abs(plain(base+q,v[base+q])-initialQ(bandShape(v,base)))<1.e-8)
            edit(base+q,width.norm(initialQ(type)));
        edit(base+kind,specs[base+kind].norm(type));
    }
    int verticalField(int base,bool ctrl) const {
        if (!hasQ(v,base)) return -1;
        return base+(isPass(bandShape(v,base)) || ctrl?q:db);
    }
    int consoleVertical(int base,bool ctrl) const {
        if (!ctrl) return base+consoleGain;
        return outerBand(consoleIndex(base+consoleGain)%4)?-1:base+consoleShape;
    }
    void zeroGain(int base) {
        const int p=base+consoleGain;
        if (v[p]!=defaults[p]) edit(p,defaults[p]);
        else invalidate();
    }
    static bool isBandLabel(Action action) {
        return action==Pick || action==ConsolePick || action==ConsoleTitle;
    }
    // A band can be addressed by its label, node, or any of its controls.
    int bandIndex(const Hit& h) const {
        if (h.stage<0) return -1;
        const bool control=h.action==Dial || h.action==Toggle;
        if (analogue(h.stage)) {
            if (h.action==ConsoleNode || h.action==ConsolePick) return h.id;
            if (h.action==ConsoleTitle || (control && isConsoleParam(h.id))) return consoleIndex(h.id)%4;
            return -1;
        }
        if (h.action==Pick || h.action==Node) return h.id;
        if (!control && h.action!=Menu) return -1;
        if (h.id>=bands && h.id<compMakeup) return (h.id-bands)/5%6;
        if (h.id>=bandSlopes && h.id<eqModeA) return (h.id-bandSlopes)%6;
        return -1;
    }
    int& selectedBand(int stage) {
        return analogue(stage)?consoleSelection[stage]:selection[stage];
    }
    void selectBand(const Hit& h) {
        const int n=bandIndex(h);
        if (n>=0) {
            if (selectedBand(h.stage)!=n) invalidate();
            selectedBand(h.stage)=n;
            bandSelected=true;
        }
    }
    BandData readBand(int stage,int n) const {
        if (!analogue(stage)) {
            const int id=band(stage,n);
            return {bandShape(v,id),plain(id+hz,v[id+hz]),plain(id+db,v[id+db]),
                    plain(id+q,v[id+q]),v[slopeId(id)],v[id]>=.5};
        }
        const int id=consoleBand(stage,n);
        const auto type=!outerBand(n) || v[id+consoleShape]>=.5?Bell:n==0?LowShelf:HighShelf;
        return {type,plain(id+consoleHz,v[id+consoleHz]),scaleFor(id+consoleGain).plain(v[id+consoleGain]),
                outerBand(n)?initialQ(type):plain(id+consoleShape,v[id+consoleShape]),1./3,true};
    }
    int destination(const BandData& data,const Hit& h) const {
        if (h.stage<0) return -1;
        if (h.action==Graph && !analogue(h.stage)) {
            for (int i=0;i<6;++i) if (v[band(h.stage,i)]<.5) return i;
            return -1;
        }
        const int n=bandIndex(h);
        if (!analogue(h.stage)) return n;
        if (n<0 || n>=4 || !data.active || isPass(data.type)) return -1;
        if ((data.type==LowShelf && n!=0) || (data.type==HighShelf && n!=3)) return -1;
        const auto& freq=specs[consoleBand(h.stage,n)+consoleHz];
        return data.frequency>=freq.low-1.e-7 && data.frequency<=freq.high+1.e-7?n:-1;
    }
    void pasteBand(const BandData& data,const Hit& h) {
        const int n=destination(data,h);
        if (n<0) return;
        side=h.stage;
        selectedBand(side)=n;
        bandSelected=true;
        nodeFocus=false;
        auto write=[&](int id,double norm) {
            if (std::abs(v[id]-norm)>1.e-12) edit(id,norm);
        };
        const bool grouped=controller->startGroupEdit()==kResultOk;
        if (analogue(side)) {
            const int id=consoleBand(side,n);
            write(id+consoleHz,specs[id+consoleHz].norm(data.frequency));
            write(id+consoleShape,outerBand(n)?double(data.type==Bell):specs[id+consoleShape].norm(data.width));
            write(id+consoleGain,scaleFor(id+consoleGain).norm(data.gainDb));
        } else {
            const int id=band(side,n);
            write(id+kind,specs[id+kind].norm(data.type));
            write(id+hz,specs[id+hz].norm(data.frequency));
            write(id+db,specs[id+db].norm(data.gainDb));
            write(id+q,specs[id+q].norm(data.width));
            write(slopeId(id),data.slope);
            write(id,data.active);
        }
        if (grouped) controller->finishGroupEdit();
        invalidate();
    }
    bool bandKey(char16 key) {
        const bool copy=key=='c' || key=='C';
        if (!window || typing>=0 || drag.action!=Nothing || (!copy && key!='v' && key!='V')) return false;
        Hit target=hover;
        if (bandIndex(target)<0 && (copy || target.action!=Graph)) {
            if (!bandSelected || (target.stage>=0 && target.stage!=side)) return false;
            target={analogue(side)?ConsolePick:Pick,selectedBand(side),0,{},side};
        }
        if (copy) copiedBand=readBand(target.stage,bandIndex(target));
        else if (copiedBand) pasteBand(*copiedBand,target);
        else return false;
        return true;
    }
    BandShape graphShape(int stage,float x,float y) const {
        const auto [left,right,top]=plot(stage);
        double frequency=plain(band(0,0,hz),std::clamp((x-left)/(right-left),0.f,1.f));
        return placement(frequency,y>(top+bottom)*.5f);
    }
    void choose(int id) {
        HMENU menu=CreatePopupMenu();
        if (!menu) return;
        for (int i=0;i<=specs[id].steps();++i) {
            Str label=wide(specs[id].options[i]);
            if (id==hpSlope || id==lpSlope) label+=L" dB/oct";
            AppendMenuW(menu,MF_STRING|(plain(id,v[id])==i?MF_CHECKED:0),i+1,label.c_str());
        }
        POINT pt;
        GetCursorPos(&pt);
        int result=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,pt.x,pt.y,0,window,nullptr);
        DestroyMenu(menu);
        if (!result) return;
        if (id>=bands && id<compMakeup) setShape(id-kind,BandShape(result-1));
        else edit(id,specs[id].norm(result-1));
    }

    void down(float x,float y,UINT message,WPARAM keys) {
        commit();
        auto h=hit(x,y);
        hover={};
        bandSelected=h.action==Tab || h.action==Focus || h.action==EqView;
        if (h.stage>=0) side=h.stage;
        selectBand(h);
        int& selected=selection[side];
        plotDirty|=probeX>=0;
        probeX=-1;
        nodeFocus=h.action==ConsoleNode;
        bool ctrl=(keys&MK_CONTROL)!=0, dbl=message==WM_LBUTTONDBLCLK;
        const bool altDown=(GetKeyState(VK_MENU)&0x8000)!=0;
        const int base=analogue(side) && bandIndex(h)>=0?consoleBand(side,consoleSelection[side]):-1;
        // Delay Alt-click on points until mouse up to preserve Alt axis lock.
        if (base>=0 && (message==WM_RBUTTONDOWN || (altDown && h.action!=ConsoleNode))) {
            zeroGain(base);
            return;
        }
        if (h.action==Grip) {
            if (dbl || ctrl) resizeGraph(defaultExtra);
            else if (message==WM_LBUTTONDOWN) {
                drag=h;
                anchorY=y;
                startHeight=extraHeight;
                first=second=-1;
                SetCapture(window);
            }
            return;
        }
        if (h.action==Dial && h.id==fetRatio && (dbl || message==WM_RBUTTONDOWN)) {
            choose(h.id);
            return;
        }
        if (message==WM_RBUTTONDOWN) {
            if (h.action==Node) { selected=h.id; edit(band(side,h.id),0); }
            else if (h.action==Dial) startType(h.id);
            return;
        }
        // A click creates a band and can immediately become a drag. Ignore
        // the second click of a double-click on the just-created point.
        if (dbl && justPlaced) { justPlaced=false; return; }
        justPlaced=false;
        if (h.action==Graph) {
            const auto [left,right,top]=plot(side);
            for (int i=0;i<6;++i) {
                const int base=band(side,i);
                if (v[base]>=.5) continue;
                selected=i;
                edit(base+hz,(x-left)/(right-left));
                BandShape type=graphShape(side,x,y);
                edit(base+db,isPass(type)?.5:(bottom-y)/(bottom-top));
                edit(base+kind,specs[base+kind].norm(type));
                edit(base+q,specs[base+q].norm(initialQ(type)));
                edit(slopeId(base),defaults[slopeId(base)]);
                edit(base,1);
                justPlaced=true;
                bandSelected=true;
                h.action=Node;
                h.id=i;
                break;
            }
        } else if (dbl) {
            if (h.action==Node) {
                selected=h.id; startType(band(side,selected,hz));
            } else if (h.action==ConsoleNode) {
                startType(consoleBand(side,h.id)+consoleHz);
            } else if (h.action==Dial) startType(h.id);
            return;
        }
        int id=h.id;
        switch (h.action) {
            case Scope:
                scope=id;
                trace.fill(-96.f);
                controller->pollMeters(scope);
                invalidate();
                break;
            case LatencySwitch:
                controller->toggleLatency();
                hint.clear();
                sync(); invalidate();
                break;
            case Toggle: edit(id,1-v[id]); break;
            case Tab: side=id; hint.clear(); invalidate(); break;
            case Focus:
                autoFocus=false;
                focused=!focused;
                hint.clear();
                invalidate();
                break;
            case EqView:
                side=id;
                inspect[side]=!inspect[side];
                probeX=-1;
                hint.clear();
                invalidate();
                break;
            case ConsoleTitle: case ConsolePick: case Pick:
                if (!focused) {
                    dragBand=readBand(side,selectedBand(side));
                    drag=h;
                    first=second=-1;
                    SetCapture(window);
                }
                invalidate();
                break;
            case Menu:
                if (ctrl && id>=bandSlopes && id<eqModeA) edit(id,defaults[id]);
                else choose(id);
                break;
            case Select:
                if (id==eqModeA || id==eqModeB) {
                    if (v[id]==h.option) break;
                    side=id-eqModeA;
                    probeX=-1;
                    hint.clear();
                }
                edit(id,specs[id].norm(h.option)); break;
            case Slot:
            case Node:
            case ConsoleNode:
            case Dial: {
                if (h.action==Dial && ctrl) {
                    if (id>=bands && id<compMakeup && (id-bands)%5==q)
                        edit(id,specs[id].norm(initialQ(bandShape(v,id-q))));
                    else edit(id,defaults[id]);
                    break;
                }
                drag=h;
                lastX=x; lastY=y;
                if (h.action==Dial && id==fetRatio) ratioPosition=112*v[id];
                altClickPending=altDown;
                ctrlDrag=ctrl; axis=0;
                first=second=-1;
                if (drag.action==Slot) {
                    dest=id;
                    route=signalFlow(v);
                    if (!autoFocus && (route[id]==A || route[id]==B)) side=route[id]==B;
                } else if (drag.action==Node) {
                    selected=id;
                    first=band(side,id,hz);
                    second=verticalField(band(side,id),ctrl);
                } else if (drag.action==ConsoleNode) {
                    const int base=consoleBand(side,id);
                    first=base+consoleHz;
                    second=consoleVertical(base,ctrl);
                } else first=id;
                if (first>=0) controller->beginEdit(first);
                if (second>=0) controller->beginEdit(second);
                SetCapture(window);
                if (drag.action==Dial) refreshTip();
                else invalidate();
                break;
            }
            default: break;
        }
    }
    void move(float x,float y,WPARAM keys) {
        auto h=hit(x,y);
        if (drag.action==Nothing) {
            hover=h;
            const wchar_t* next=L"";
            float probe=h.action==Probe?x:-1;
            if (probe!=probeX) { probeX=probe; probeStage=h.stage; plotDirty=true; InvalidateRect(window,nullptr,FALSE); }
            if (h.action==Focus)
                next=focused?L"Exit Focus and return to both EQs.":L"Expand this EQ for finer adjustment. Both EQs keep their settings.";
            if (h.action==Probe)
                next=L"Drag a point to edit    ·    Points show knob settings    ·    Solid line shows the EQ response    ·    Dashed line shows the other EQ";
            if (h.action==ConsoleNode)
                next=outerBand(h.id)
                    ? L"Drag for frequency and gain    ·    Ctrl+Alt-click toggles Bell    ·    Right-click or Alt-click for 0 dB"
                    : L"Drag for frequency and gain    ·    Hold Ctrl or scroll for Q    ·    Right-click or Alt-click for 0 dB";
            if (h.action==ConsoleTitle || h.action==ConsolePick)
                next=L"Right-click or Alt-click to set this band to 0 dB and keep the other settings.";
            if (h.action==Toggle && isConsoleParam(h.id))
                next=L"Bell on selects a bell curve. Bell off selects a shelf. Right-click or Alt-click resets gain only.";
            if (h.action==Toggle && (h.id==consoleModelA || h.id==consoleModelB))
                next=L"Switch E Black / G Pink    ·    Knob positions stay fixed    ·    G has wider gain ranges";
            if (h.action==EqView)
                next=L"Switch between Curve and Knobs without changing the sound.";
            if (h.action==Graph) {
                switch (graphShape(h.stage,x,y)) {
                    case LowShelf: next=L"Click to add a low shelf    ·    Click below 0 dB for a high-pass filter"; break;
                    case HighShelf: next=L"Click to add a high shelf    ·    Click below 0 dB for a low-pass filter"; break;
                    case HighPass: next=L"Click to add a high-pass filter    ·    Click above 0 dB for a low shelf"; break;
                    case LowPass: next=L"Click to add a low-pass filter    ·    Click above 0 dB for a high shelf"; break;
                    default: break;
                }
            }
            if (h.action==Menu && h.id>=bandSlopes && h.id<eqModeA)
                next=L"Click or scroll to select slope    ·    6 dB/oct has no resonance    ·    Ctrl-click resets to 12 dB/oct";
            if (h.action==Select && h.id==compMode)
                next=L"Clean and FET remember separate controls. Use the power button to enable compression.";
            if (h.action==Dial && h.id==fetRatio)
                next=L"Drag or scroll to step through ratios    ·    Right-click to choose    ·    All adds color and a faster recovery.";
            if (h.action==Dial && fetGain(h.id))
                next=L"Alt-drag Input or Output to move the other gain by the opposite amount. Hold Shift for fine adjustment.";
            if (h.action==Menu && h.id==character)
                next=L"Wet levels follow Tanh at the same Drive setting. Use Trim to match bypass.";
            if (h.action==Menu && (h.id==liveOS || h.id==renderOS))
                next=L"Drive and Clip use the selected rate. FET saturation runs at 2× whenever oversampling is enabled.";
            if (h.action==Dial && h.id==fetMix)
                next=L"Blend dry and compressed audio. Output trims the wet side before the blend.";
            if (h.action==Dial && speedDial(h.id))
                next=L"Turn clockwise for faster timing. Attack is in microseconds, Release in milliseconds.";
            if (h.action==Select && (h.id==eqModeA || h.id==eqModeB))
                next=L"Switch EQ models for this stage. Graphic and Console keep their own settings.";
            if (h.action==Dial && specs[h.id].consoleQ)
                next=L"Turn left for a narrower band, right for a broader one. Double-click to enter Q.";
            if (h.action==Grip) next=L"Drag to resize the EQ panel. Double-click to restore the default height.";
            if (h.action==Toggle && h.id==polarity) next=L"Invert input polarity on both channels.";
            if (h.action==LatencySwitch)
                next=zero ? L"Zero Latency uses 1× for playback and export. Click to restore Live and Render settings."
                          : L"Track with zero added delay and 1× processing. Switch while stopped to avoid interrupting playback.";
            if (h.action==Dial && h.id==gateHold) next=L"Hold keeps the gate open before release. Each new peak restarts the timer.";
            if (h.action==Toggle && h.id==emphasisOn)
                next=L"Emphasis    ·    Click to compare with and without the two shelves. Drive and both EQs keep their settings.";
            if (h.action==Dial && (h.id==emphasisGain || h.id==emphasisHz))
                next=v[emphasisOn]>=.5
                    ? L"Emphasis    ·    The high shelf before Drive is mirrored after saturation. Drag to adjust or double-click to type."
                    : L"Emphasis is bypassed. Click Emph to hear the high shelf and its inverse.";
            if (h.action==Dial && (h.id==gateHP || h.id==gateLP))
                next=L"Gate sidechain only    ·    Drag HP up or LP down to filter the detector    ·    Ctrl-click to turn the filter off";
            if (h.stage>=0 || (hint!=next && *next)) {
                TRACKMOUSEEVENT event{sizeof(TRACKMOUSEEVENT),TME_LEAVE,window,0};
                TrackMouseEvent(&event);
            }
            if (hint!=next) {
                hint=next;
                refreshTip();
            }
            LPCWSTR cursor=h.action==Dial||h.action==Grip?IDC_SIZENS:(h.action==Node||h.action==ConsoleNode)?IDC_SIZEALL:
                (h.action==Graph||h.action==Probe)?IDC_CROSS:h.action==Nothing?IDC_ARROW:IDC_HAND;
            SetCursor(LoadCursorW(nullptr,cursor));
            return;
        }
        if (isBandLabel(drag.action)) {
            const bool allowed=h.stage!=drag.stage && dragBand && destination(*dragBand,h)>=0;
            SetCursor(LoadCursorW(nullptr,allowed?IDC_HAND:IDC_NO));
            return;
        }
        if (drag.action==Grip) {
            resizeGraph(startHeight+y-anchorY);
            return;
        }
        if (drag.action==Slot) {
            int slot=std::clamp(int((x-167)/116),0,6);
            if (dest!=slot) { dest=slot; invalidate(); }
            return;
        }
        double fine=(keys&MK_SHIFT)?.15:1.;
        double dx=(x-lastX)*fine,dy=(lastY-y)*fine;
        if (drag.action==Node || drag.action==ConsoleNode) {
            const auto [left,right,top]=plot(drag.stage);
            // Change the vertical gesture in place. Use incremental deltas so
            // switching modes never replays earlier mouse travel.
            const bool console=drag.action==ConsoleNode;
            const int base=first-(console?int(consoleHz):int(hz));
            const bool pass=!console && isPass(bandShape(v,base));
            ctrlDrag=(keys&MK_CONTROL)!=0;
            const int vertical=console?consoleVertical(base,ctrlDrag):verticalField(base,ctrlDrag);
            if (vertical!=second) {
                if (second>=0) controller->endEdit(second);
                second=vertical;
                if (second>=0) controller->beginEdit(second);
                invalidate();
            }
            // Only a gesture that began with Alt can be an Alt-click.
            // Mid-drag locks use the next movement, independent of earlier travel.
            if (!(GetKeyState(VK_MENU)&0x8000)) {
                axis=0;
                altClickPending=false;
            } else if (!axis && (dx || dy)) {
                if (altClickPending && std::hypot(x-lastX,y-lastY)<3) return;
                altClickPending=false;
                axis=std::abs(dx)>std::abs(dy)?1:2;
            }
            if (axis!=2 && dx) {
                // The graph spans three decades. Map motion in Hz back
                // through each console pot's own calibrated frequency scale.
                const double travel=dx/(right-left);
                if (console) setValue(first,specs[first].norm(plain(first,v[first])*std::pow(1000.,travel)));
                else setValue(first,v[first]+travel);
            }
            if (second>=0 && axis!=1 && dy) {
                // At cutoff the gain of a resonant pass filter is Q. Match
                // the node's vertical movement to the dB grid.
                double delta=dy/(bottom-top);
                if (pass) delta*=48/level(specs[second].high/specs[second].low);
                if (console) delta*=ctrlDrag?-1.:24./scaleFor(second).high;
                setValue(second,v[second]+delta);
            }
        } else if (first==fetRatio && dy) {
            // Keep sub-step travel across mouse events. Only send full
            // detents to the host, even on a very slow drag.
            ratioPosition=std::clamp(ratioPosition+dy,0.,112.);
            double next=snap(first,ratioPosition/112);
            if (v[first]!=next) setValue(first,next);
        } else if (fetGain(first)) {
            // Alt may be pressed or released during the drag. Only open a
            // second host edit while both controls are moving together.
            const bool linked=(GetKeyState(VK_MENU)&0x8000)!=0;
            if (linked && second<0) {
                second=first==fetInput?fetOutput:fetInput;
                controller->beginEdit(second);
                invalidate();
            } else if (!linked && second>=0) {
                controller->endEdit(second);
                second=-1;
                invalidate();
            }
            if (dy && linked) {
                // Both gains are linear +/-24 dB. Stop together at either limit.
                const double delta=std::clamp(dy/160,std::max(-v[first],v[second]-1.),
                                                      std::min(1.-v[first],v[second]));
                const double other=v[second]-delta;
                if (delta) {
                    setValue(first,v[first]+delta);
                    setValue(second,other);
                }
            } else if (dy) setValue(first,v[first]+dy/160);
        } else if (first>=0 && dy) setValue(first,v[first]+(speedDial(first)?-dy:dy)/160);
        lastX=x; lastY=y;
    }
    void finishDrag(bool apply) {
        if (drag.action==Nothing) return;
        auto h=drag; drag={};
        dragBand.reset();
        if (pendingFocus) followPower();
        if (first>=0) controller->endEdit(first);
        if (second>=0) controller->endEdit(second);
        if (apply && h.action==Slot && h.id!=dest) {
            auto next=moveSlot(route,h.id,dest);
            if (encode(next)!=encode(route)) edit(routing,encode(next)/719.);
            if (gateIndex(next)!=gateIndex(route)) edit(gateSlot,gateIndex(next)/6.);
        }
        if (apply && h.action==Node && altClickPending) {
            int id=band(h.stage,h.id);
            if (ctrlDrag) {
                const auto& spec=specs[id+kind];
                setShape(id,BandShape((int(bandShape(v,id))+1)%(spec.steps()+1)));
            }
            else edit(id,1-v[id]);
        }
        if (apply && h.action==ConsoleNode && altClickPending) {
            const int base=first-consoleHz;
            if (!ctrlDrag) zeroGain(base);
            else if (outerBand(h.id)) edit(base+consoleShape,1-v[base+consoleShape]);
        }
        if (h.action==Dial && !(fetGain(h.id) && second>=0)) refreshTip();
        else invalidate();
    }

    struct StageDisplay {
        PeakDisplay left,right;
        double vu=0,lastAudio=-1,lastTick=-1;
        bool update(const Levels& levels,double now) {
            const double previous=vu;
            if(levels.vu>=0) {
                vu=levels.vu;
                lastAudio=now;
            } else if(now-lastAudio>.09) {
                // Hosts can stop sending blocks altogether when transport stops.
                vu=vu<.001?0:vu*std::exp(-std::max(0.,now-lastTick)/.078);
            }
            lastTick=now;
            if (levels.vu<0 && now-lastAudio<.09) return false;
            bool redraw=left.update(levels.left,now);
            redraw|=right.update(levels.right,now);
            return redraw || std::abs(previous-vu)>.00001;
        }
        bool over() const { return left.held>0 || right.held>0; }
    };
    static constexpr float railMid=1133, barTop=125;
    float pitch() const { return (483+extraHeight)/66; }
    static float railX(int stage) { return railMid+(stage?36:-36); }
    static float vuX(int stage) { return 280+161*stage; }
    static float vuAngle(double position) {
        return float(-30+60*std::clamp(position/LevelMeter::fullScale,0.,1.));
    }
    void vuFace(Art a,int stage) {
        const float cx=vuX(stage);
        a.box(cx-78,5,156,63,Color(8,11,17),Color(62,71,80),11);
        GraphicsPath face;
        roundedPath(face,cx-75,8,150,57,7);
        LinearGradientBrush paper(PointF(cx,8),PointF(cx,65),Color(248,227,186),Color(230,194,138));
        a.g.FillPath(&paper,&face);
        LinearGradientBrush inset(PointF(cx,7),PointF(cx,16),Color(105,55,33,12),Color(0,55,33,12));
        a.g.FillRectangle(&inset,cx-74,8.f,148.f,8.f);
        const Color ink(56,46,37),red(167,49,36);
        const float zeroAngle=vuAngle(1);
        RectF arc(cx-124,25,248,248);
        Pen normal(ink,1.2f),hot(red,2.6f);
        a.g.DrawArc(&normal,arc,240.f,30+zeroAngle);
        a.g.DrawArc(&hot,arc,270+zeroAngle,30-zeroAngle);
        for(int db:{-20,-15,-10,-7,-5,-4,-3,-2,-1,0,1,2,3}) {
            const bool major=db==-20 || db==-10 || db==-5 || db==-3 || db>=0;
            const float angle=vuAngle(gain(db))*float(pi/180);
            const float s=std::sin(angle),c=std::cos(angle),r=major?118.f:121.f;
            const auto color=db>=0?red:ink;
            a.line(cx+124*s,149-124*c,cx+r*s,149-r*c,color,major?1.3f:1.f);
            if(major) a.text((db==1?L"+":L"")+std::to_wstring(db),cx+132*s-10,149-132*c-7,20,14,9.5f,color,true);
        }
        a.text(stage?L"OUT":L"IN",cx-29,42,58,17,10.7f,ink,true);
        for(int sign:{-1,1}) a.line(cx+29*sign,50,cx+39*sign,50,fade(ink,100));
    }
    void railFace(Art a) {
        const float floor=608+extraHeight,step=pitch();
        a.box(1073,80,120,565+extraHeight,Color(18,24,32),Color(55,65,76),16);
        a.box(1076,83,114,559+extraHeight,Color(12,15,19),Color(5,7,10),12);
        for(int stage:{0,1}) {
            const float x=railX(stage);
            a.text(stage?L"OUT":L"IN",x-17,88,34,20,12,white,true);
            for(int ch:{0,1}) {
                const float u=x+(ch?2:-14);
                a.text(ch?L"R":L"L",u-2,floor+3,16,16,10,dim,true);
                for(int i=0;i<66;++i) {
                    SolidBrush off(i<48?Color(43,26,27):i<60?Color(52,32,28):Color(54,22,28));
                    a.g.FillRectangle(&off,u,barTop+(65-i)*step+1,12.f,step-2);
                }
            }
        }
        a.text(L"dBFS",railMid-20,floor+13,40,20,10,dim,true);
        for(int db=-60;db<=6;db+=3) {
            const float y=barTop+(6-db)*step;
            const bool major=db%6==0;
            const Color ink=db>=0?Color(255,144,121):db>=-12?Color(239,199,131):Color(174,184,193);
            for(int sign:{-1,1})
                a.line(railMid+20*sign,y,railMid+(major?15:18)*sign,y,major?ink:muted);
            if(major) {
                Str sign=db<0?L"−":db>0?L"+":L"";
                a.text(sign+std::to_wstring(std::abs(db)),railMid-15,y-9,30,18,11,ink,true);
            }
        }
    }
    void stageMeters(Art a,int stage,const StageDisplay& m) {
        const float cx=vuX(stage),x=railX(stage),step=pitch();
        const float angle=vuAngle(m.vu)*float(pi/180);
        const float end=cx+85*std::tan(angle),tip=cx+125*std::sin(angle),y=149-125*std::cos(angle);
        a.line(end+1.6f,64,tip+1.6f,y+1,Color(80,50,33,14),2.3f);
        a.line(end,64,tip,y,Color(43,33,30),1.65f);
        auto lamp=[&](float u,float v) {
            if(m.over()) a.dot(u,v,5,Color(60,255,67,51),Color(35,255,67,51));
            a.dot(u,v,2.8f,m.over()?Color(255,70,54):Color(48,35,38),
                  m.over()?Color(255,184,149):Color(70,45,43));
        };
        lamp(cx+63,18);
        lamp(x+(stage?-19:19),98);
        SolidBrush ember(Color(225,89,63)),warm(Color(244,133,90)),hot(Color(255,69,67));
        SolidBrush shine(Color(75,255,242,199));
        auto segments=[](double db) { return int(std::ceil(std::clamp(db+60.,0.,66.))); };
        for(int ch:{0,1}) {
            const auto& p=ch?m.right:m.left;
            const float u=x+(ch?2:-14);
            const int count=segments(p.level);
            for(int i=0;i<count;++i) {
                const float top=barTop+(65-i)*step+1;
                a.g.FillRectangle(i<48?&ember:i<60?&warm:&hot,u,top,12.f,step-2);
                a.g.FillRectangle(&shine,u,top,12.f,.9f);
            }
            if(p.held>-60 && p.held>=p.level) {
                SolidBrush mark(p.held>0?Color(255,122,96):Color(255,221,176));
                a.g.FillRectangle(&mark,u,barTop+(66-segments(p.held))*step+1,12.f,2.6f);
            }
        }
    }
    // Keep the scale in the cached controls layer. The moving needle and
    // the engraved ticks use the same angular mapping and off-screen pivot.
    static constexpr float pivotX=812, pivotY=668, radiusGR=168, sweepGR=29;
    static float grAngle(double value) { return sweepGR*float(1.-2.*value); }
    static PointF grPoint(float angle,float radius) {
        float radians=float(angle*pi/180.);
        return {pivotX+radius*std::sin(radians),pivotY-radius*std::cos(radians)};
    }
    void grFace(Art a) {
        const bool on=v[compOn]>=.5 && v[bypass]<.5;
        a.box(710,480,204,64,Color(9,12,16),Color(62,72,83),11);
        GraphicsPath face;
        roundedPath(face,713,483,198,58,7);
        LinearGradientBrush paper(PointF(812,483),PointF(812,541),
            on?Color(255,236,191):Color(170,169,155),on?Color(247,212,151):Color(140,138,125));
        a.g.FillPath(&paper,&face);
        auto saved=a.g.Save();
        a.g.SetClip(&face);
        LinearGradientBrush inset(PointF(812,482),PointF(812,491),Color(115,55,33,12),Color(0,55,33,12));
        a.g.FillRectangle(&inset,713,483,198,7);
        const Color ink(48,39,32), red=on?Color(174,49,28):Color(116,58,43);
        const float knee=grAngle(ReductionMeter::deflection(10));
        RectF arc(pivotX-radiusGR,pivotY-radiusGR,2*radiusGR,2*radiusGR);
        Pen normal(ink,1.25f), hot(red,2.6f);
        a.g.DrawArc(&normal,arc,270+knee,sweepGR-knee);
        a.g.DrawArc(&hot,arc,270-sweepGR,knee+sweepGR);
        for (int half=0;half<=40;++half) {
            if (half>10 && half%2) continue;
            int db=half/2;
            bool major=half%2==0 && (db<=3 || db==5 || db==7 || db==10 || db==15 || db==20);
            float angle=grAngle(ReductionMeter::deflection(.5*half));
            auto outer=grPoint(angle,radiusGR), inner=grPoint(angle,radiusGR-(major?7.f:3.5f));
            Color c=db>=10?red:ink;
            a.line(outer.X,outer.Y,inner.X,inner.Y,c,major?1.6f:1.f);
            if (major) {
                auto pos=grPoint(angle,radiusGR+8);
                a.text(std::to_wstring(db),pos.X-10,pos.Y-7,20,14,10.5f,c,true);
            }
        }
        a.line(777,525,788,525,fade(ink,115));
        a.line(836,525,847,525,fade(ink,115));
        a.text(L"GR",790,515,44,19,11,ink,true);
        a.g.Restore(saved);
    }
    void grNeedle(Art a) {
        const float angle=grAngle(needle.position);
        const auto tip=grPoint(angle,radiusGR+1);
        const float x=pivotX+(pivotY-540)*std::tan(float(angle*pi/180.));
        float y=extraHeight;
        a.line(x+1.4f,540+y,tip.X+1.4f,tip.Y+1+y,Color(72,55,30,10),2.3f);
        a.line(x,540+y,tip.X,tip.Y+y,Color(37,31,29),1.8f);
    }
    void meters(Art a) {
        stageMeters(a,0,inMeter);
        stageMeters(a,1,outMeter);
        grNeedle(a);
        auto light=[&](float x,Color led,bool active) {
            float y=497+extraHeight;
            if (active) {
                a.dot(x,y,10,fade(led,20),fade(led,14));
                a.dot(x,y,7,fade(led,65),fade(led,55));
            }
            a.dot(x,y,4.5f,active?led:Color(48,59,69),active?fade(white,95):muted);
        };
        light(380,keyTint,gateOpen && v[gateOn]>=.5 && v[bypass]<.5);
        for (int i=0;i<2;++i) {
            const double db=lightDb[i];
            Color led=db>=6?Color(255,83,77):db>=3?Color(255,159,55):
                      db>=1?Color(249,224,91):Color(76,224,129);
            light(i?1039:566,led,db>0 && v[i?clipOn:driveOn]>=.5 && v[bypass]<.5);
        }
    }
    void keyFace(Art a,float x,float y,float w,float h,bool active) {
        a.box(x,y,w,h,Color(7,9,12),Color(5,7,10),8);
        GraphicsPath face;
        roundedPath(face,x+1,y+1,w-2,h-2,6);
        LinearGradientBrush fill(PointF(x,y),PointF(x,y+h),
            active?Color(85,65,45):Color(54,60,70),
            active?Color(49,39,32):Color(32,38,46));
        a.g.FillPath(&fill,&face);
        Pen edge(active?Color(154,108,60):Color(65,73,85));
        a.g.DrawPath(&edge,&face);
        a.line(x+4,y+2,x+w-4,y+2,active?Color(144,102,61):Color(88,94,101));
        a.line(x+4,y+h-2,x+w-4,y+h-2,active?Color(154,108,60):Color(21,23,27));
        if(active) a.line(x+w*.36f,y+h-3,x+w*.64f,y+h-3,Color(231,163,88),1.6f);
    }
    Color keyText(bool active) const {
        return active?Color(255,214,156):Color(205,210,219);
    }
    void header(Art a) {
        for (int i=0;i<3;++i) {
            float y=28.f+i*8;
            Pen p(i==1?mint:fade(mint,175),3.3f);
            p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            a.g.DrawBezier(&p,21.f,y+3,33.f,y-16,41.f,y+14,55.f,y-5);
        }
        a.text(L"DundaStrip",65,7,140,33,23,white,true,false);
        a.text(L"D U N D A S   D S P",68,37,132,20,10,dim,true,false);
        vuFace(a,0);
        vuFace(a,1);
        railFace(a);
        a.text(L"OVERSAMPLING",529,6,190,20,10.5f,zero?muted:dim,true);
        for (int i=0;i<2;++i) {
            int id=i?renderOS:liveOS;
            float x=i?618:529,w=i?101:84;
            a.box(x,29,w,31,panel,edge,10);
            const wchar_t* rates[]={L"Off",L"2×",L"4×",L"8×"};
            Str label=i?L"Render  ":L"Live  ";
            a.text(label+(zero?L"1×":rates[int(plain(id,v[id]))])+(zero?L"":L"  ▾"),x,29,w,31,12,zero?muted:white,true);
            if (!zero) zone(Menu,id,x,29,w,31);
        }
        a.box(735,29,116,31,zero?fade(mint,36):panel,zero?fade(mint,150):edge,10);
        a.dot(750,44.5f,3.5f,zero?mint:muted,zero?mint:muted);
        a.text(L"Zero Latency",757,29,89,31,12,zero?mint:dim,true);
        zone(LatencySwitch,-1,735,29,116,31);
        a.text(L"ANALYZER",867,6,130,20,10.5f,dim,true);
        if (!hasPlot()) {
            a.text(L"Curve view only",867,29,130,31,12,muted,true);
        } else {
            const wchar_t* sources[]={L"Off",L"In",L"Out"};
            for (int i=0;i<3;++i) {
                float x=867+45*i;
                bool chosen=scope==i;
                keyFace(a,x,29,40,31,chosen);
                a.text(sources[i],x,29,40,31,12.5f,keyText(chosen),true);
                zone(Scope,i,x,29,40,31);
            }
        }
        bool off=v[bypass]>=.5;
        a.dot(1037,35,21,off?fade(gold,34):panel,off?gold:edge);
        auto saved=a.g.Save();
        a.g.TranslateTransform(1037,35);
        a.g.ScaleTransform(1.42f,1.42f);
        a.power(0,0,off?gold:mint);
        a.g.Restore(saved);
        zone(Toggle,bypass,1014,12,46,46);
    }
    void flow(Art a) {
        bool preview=drag.action==Slot;
        auto r=preview?moveSlot(route,drag.id,dest):signalFlow(v);
        const wchar_t* labels[]={L"High-pass",L"Low-pass",L"EQ A",L"Drive",L"EQ B",L"Comp",L"Gate"};
        for (int i=0;i<9;++i) {
            float x=i==0?20:171+116*(i-1);
            float w=i==0?142:i==8?76:107;
            bool fixed=i==0||i==8;
            int m=fixed?0:r[i-1], id=i==8?clipOn:powerId(m);
            bool on=i==0||v[id]>=.5, lift=preview&&i==dest+1;
            Color c=i==0?white:i==8?salmon:tints[m];
            if (m==Comp && v[compMode]>=.5) c=lilac;
            a.box(x,80,w,51,lift?field:panel,lift?c:edge);
            if (on) a.line(x+10,80,x+w-10,80,c,2);
            if (!fixed) zone(Slot,i-1,x,80,w,51);
            if (i>0) {
                a.power(x+15,106,on?c:muted);
                zone(Toggle,id,x,81,28,49);
            }
            if (i==0) {
                dial(a,x+24,106,16,inputGain,mint);
                a.text(L"Input",x+42,85,62,18,12,white,true);
                a.text(readout(inputGain),x+42,103,62,22,12,mint,true);
                zone(Dial,inputGain,x,80,104,51);
                bool inv=v[polarity]>=.5;
                a.box(x+106,91,28,29,inv?fade(mint,32):field,inv?mint:edge,8);
                Color ink=inv?mint:dim;
                a.dot(x+120,105.5f,6,Color(0,0,0,0),ink,1.6f);
                a.line(x+113,113,x+127,98,ink,1.7f);
                zone(Toggle,polarity,x+104,85,36,41);
            } else {
                a.text(i==8?L"Clip":labels[m],x+25,80,i==8?44:65,51,12.5f,on?white:dim,true);
                if (!fixed) for (int j=0;j<6;++j)
                    a.dot(x+94+4*(j%2),101+5*(j/2),.8f,muted,muted);
            }
            if (i<8) {
                a.line(x+w+3,103,x+w+6,106,muted);
                a.line(x+w+3,109,x+w+6,106,muted);
            }
        }
    }
    Str readout(int id) const {
        if (typing==id) return typed+L"│";
        if (isConsoleGain(id)) {
            const double db=scaleFor(id).plain(v[id]);
            return (db>0?L"+":L"")+num(db)+L" dB";
        }
        return valueText(id,v[id]);
    }

    void spectrumPlot(Art a,int stage) {
        if (!scope || showKnobs(stage)) return;
        const auto [left,right,top]=plot(stage);
        std::array<PointF,spectrumSize+2> path{};
        for (int i=0;i<spectrumSize;++i)
            path[i]={left+i*(right-left)/(spectrumSize-1),
                     bottom-(trace[i]+96)*(bottom-top)/96};
        path[spectrumSize]={right,bottom};
        path[spectrumSize+1]={left,bottom};
        LinearGradientBrush fill(PointF(left,top),PointF(left,bottom),fade(ice,108),fade(ice,20));
        a.g.FillPolygon(&fill,path.data(),int(path.size()));
        Pen outline(fade(ice,144),1.2f);
        a.g.DrawLines(&outline,path.data(),spectrumSize);
    }

    void modelButtons(Art a,int stage,float x) {
        float w=87;
        if (analogue(stage)) {
            if (focused) { x=878; w=83; }
            Color tint=pink(stage)?Color(255,145,190):white;
            a.box(x-119,159,41,32,fade(tint,26),fade(tint,180),8);
            a.text(pink(stage)?L"G":L"E",x-119,159,41,32,13,tint,true);
            zone(Toggle,consoleModelA+stage,x-119,159,41,32);
            a.box(x-70,159,63,32,field,edge,8);
            a.text(inspect[stage]?L"Knobs":L"Curve",x-70,159,63,32,12.5f,white,true);
            zone(EqView,stage,x-70,159,63,32);
        }
        for (int i=0;i<2;++i,x+=w+2) {
            bool active=(v[eqModeA+stage]>=.5)==bool(i);
            keyFace(a,x,159,w,32,active);
            a.text(i?L"Console":L"Graphic",x,159,w,32,12.5f,keyText(active),true);
            zone(Select,eqModeA+stage,x,159,w,32,i);
        }
    }
    void equalizer(Art a) {
        a.box(20,147,1039,bottom-110,panel,edge,18);
        a.line(514,bottom+31,566,bottom+31,muted,2.5f);
        zone(Grip,0,468,bottom+21,144,20);
        if (hasPlot()) curveSettings.update(v,rate);
        if (focused) {
            for (int i=0;i<2;++i) {
                float x=32+i*37;
                Color c=i?lilac:mint;
                a.box(x,159,34,32,side==i?fade(c,30):field,side==i?c:field,8);
                a.text(i?L"B":L"A",x,159,34,32,13,side==i?c:dim,true);
                zone(Tab,i,x,159,34,32);
            }
            a.box(108,159,71,32,field,edge,8);
            a.line(119,171,127,179,white,1.7f);
            a.line(119,179,127,171,white,1.7f);
            a.text(L"Focus",130,159,44,32,12,white,true);
            zone(Focus,side,108,159,71,32);
            eqPanel(a,side);
        } else {
            a.line(540,160,540,bottom+16,edge,1.5f);
            eqPanel(a,0);
            eqPanel(a,1);
        }
        zoneStage=-1;
    }
    void eqPanel(Art a,int stage) {
        zoneStage=stage;
        const Color c=stage?lilac:mint;
        const int power=stage?bOn:aOn;
        const bool active=v[power]>=.5;
        const float x=panelX(stage);
        if (!focused) {
            a.power(x+17,175,active?c:muted);
            zone(Toggle,power,x,157,34,36);
            a.text(stage?L"EQ B":L"EQ A",x+36,159,55,32,15,active?c:muted,true,false);
            a.box(x+100,159,92,32,field,edge,8);
            for (int dx:{-1,1}) for (int dy:{-1,1}) {
                float u=x+121+dx*6, y=175+dy*6;
                a.line(u,y,u-dx*4,y,dim,1.6f);
                a.line(u,y,u,y-dy*4,dim,1.6f);
            }
            a.text(L"Focus",x+133,159,53,32,12,white,true);
            zone(Focus,stage,x+100,159,92,32);
        }
        modelButtons(a,stage,focused?869:x+321);
        if (showKnobs(stage)) {
            if (focused && !active) a.text(L"EQ bypassed",193,159,120,32,12,gold,true);
            consolePanel(a,stage,!focused);
        } else {
            if (analogue(stage)) consoleFields(a,stage);
            else digitalFields(a,stage,c);
            graphPanel(a,stage,c);
        }
    }
    void digitalFields(Art a,int stage,Color c) {
        const int selected=selection[stage];
        const float x0=panelX(stage), y=focused?175.f:219.f;
        for (int n=0;n<6;++n) {
            float x=focused?211+36*n:x0+12+25*n;
            bool sel=selected==n, active=v[band(stage,n)]>=.5;
            a.dot(x,y,focused?13.f:10.5f,sel&&active?c:back,active||sel?c:edge);
            a.text(std::to_wstring(n+1),x-14,y-14,28,27,focused?12.f:11.f,sel?(active?back:c):active?white:muted,true);
            zone(Pick,n,x-(focused?15:12),y-17,focused?30.f:24.f,34);
        }
        int id=band(stage,selected);
        const float px=focused?439:x0+164, shapeX=focused?462:x0+180, shapeW=focused?113:87;
        a.power(px,y,v[id]>=.5?c:muted);
        zone(Toggle,id,px-15,y-17,30,34);
        const float font=focused?12.5f:11.5f;
        a.box(shapeX,y-16,shapeW,32,field,edge,9);
        a.text(readout(id+kind)+L" ▾",shapeX,y-16,shapeW,32,font,white,true);
        zone(Menu,id+kind,shapeX,y-16,shapeW,32);
        for (int j=0;j<3;++j) {
            float x=focused?582+94*j:x0+271+76*j, w=focused?88:72;
            int p=id+hz+j;
            if (p==id+db && isPass(bandShape(v,id))) {
                int slope=slopeId(id);
                a.box(x,y-16,w,32,field,edge,9);
                a.text(readout(slope)+L" ▾",x,y-16,w,32,font,c,true);
                zone(Menu,slope,x,y-16,w,32);
                continue;
            }
            if (p==id+q && !hasQ(v,id)) {
                a.text(L"Q   —",x,y-16,w,32,font,muted,true);
                continue;
            }
            bool editing=drag.action==Node && p==second;
            a.box(x,y-16,w,32,editing?fade(c,22):back,typing==p||editing?c:edge,9);
            a.text(readout(p),x,y-16,w,32,font,c,true);
            zone(Dial,p,x,y-16,w,32);
        }
    }
    // Narrow on the left, wide on the right, following the reversed Q pot.
    void qMarks(Art a,float x,float y,float r,Color ink) {
        for (int i:{-1,1}) {
            float w=r<18?6.5f:9.f, h=r<18?7.f:10.f;
            float u=x+i*(r+w+3), b=y+r*.45f+h*.5f;
            float neck=w*(i<0?.20f:.82f);
            GraphicsPath path;
            path.AddBezier(u-w,b,u-neck,b,u-neck,b-h,u,b-h);
            path.AddBezier(u,b-h,u+neck,b-h,u+neck,b,u+w,b);
            Pen pen(ink,1.45f);
            pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            a.g.DrawPath(&pen,&path);
        }
    }
    void bellButton(Art a,int id,float cx,float cy) {
        const bool bell=v[id]>=.5;
        keyFace(a,cx-38,cy-15,76,30,bell);
        a.text(L"Bell",cx-20.5f,cy-15,41,30,12.5f,keyText(bell),true);
        zone(Toggle,id,cx-40,cy-17,80,34);
    }
    void consoleFields(Art a,int stage) {
        const float origin=panelX(stage), y=focused?175.f:219.f;
        const wchar_t* names[]={L"LF",L"LMF",L"HMF",L"HF"};
        const int n=consoleSelection[stage],base=consoleBand(stage,n);
        for (int k=0;k<4;++k) {
            float x=focused?185+52*k:origin+37*k, w=focused?48:34;
            Color tint=consoleColor(stage,k);
            a.box(x,y-16,w,32,n==k?fade(tint,30):back,n==k?tint:edge,8);
            a.text(names[k],x,y-16,w,32,focused?12.f:10.5f,tint,true);
            zone(ConsolePick,k,x,y-16,w,32);
        }
        Color c=consoleColor(stage,n);
        float x=focused?407:origin+150;
        for (int fieldId:{consoleGain,consoleHz,consoleShape}) {
            const int p=base+fieldId;
            if (specs[p].steps()) {
                bellButton(a,p,x+65,y);
                continue;
            }
            bool width=specs[p].consoleQ;
            float w=width?126.f:fieldId==consoleGain?105.f:115.f;
            float cx=x+(width?35:21), valueX=x+(width?69:41);
            bool editing=typing==p || (drag.action==ConsoleNode && (p==first || p==second));
            if (editing) a.box(x,y-21,w-2,42,back,fade(c,155),9);
            dial(a,cx,y,16,p,c);
            if (width) qMarks(a,cx,y,16,dim);
            a.text(readout(p),valueX,y-16,x+w-valueX-2,32,12,c,true);
            zone(Dial,p,x,y-22,w,44);
            x+=w;
        }
    }
    void consoleNodes(Art a,int stage,float mid) {
        const auto bounds=plot(stage);
        const float left=bounds.left,right=bounds.right,top=bounds.top;
        const auto& scale=specs[band(0,0,hz)];
        auto atHz=[&](double f){return left+float(scale.norm(f))*(right-left);};
        const int selectedBand=consoleSelection[stage];
        const float pxPerDb=(bottom-top)/48;
        if (drag.action==ConsoleNode && drag.stage==stage) {
            const auto& freq=specs[first];
            const auto& gain=scaleFor(first-consoleHz+consoleGain);
            float x=atHz(freq.low), y=mid-float(gain.high)*pxPerDb;
            Color c=consoleColor(stage,drag.id);
            a.box(x,y,atHz(freq.high)-x,float(gain.high-gain.low)*pxPerDb,fade(c,11),fade(c,95),7);
        }
        // Use the panel markings for handles. The summed line remains the
        // actual response, including the model's gain-dependent bandwidths.
        const wchar_t* labels[]={L"LF",L"LMF",L"HMF",L"HF"};
        for (int step=0;step<5;++step) {
            if (step==selectedBand) continue;
            int n=step==4?selectedBand:step, base=consoleBand(stage,n);
            float x=atHz(plain(base+consoleHz,v[base+consoleHz]));
            float y=mid-float(scaleFor(base+consoleGain).plain(v[base+consoleGain]))*pxPerDb;
            bool sel=n==selectedBand;
            Color c=consoleColor(stage,n);
            if (sel) a.dot(x,y,19,fade(c,33),fade(c,110));
            a.dot(x,y,14,sel?c:panel,c,1.8f);
            a.text(labels[n],x-16,y-11,32,21,10.5f,sel?back:c,true);
            zone(ConsoleNode,n,x-15,y-15,30,30);
        }
    }
    void graphPanel(Art a,int stage,Color c) {
        const auto [left,right,top]=plot(stage);
        const int selected=selection[stage];
        const int id=band(stage,selected);
        a.box(left-36,top-17,right-left+56,bottom-top+42,Color(16,22,30),Color(37,46,59),10);
        if (analogue(stage)) zone(Probe,stage,left,top,right-left,bottom-top);
        else zone(Graph,0,left-10,top-10,right-left+20,bottom-top+20);
        // Leave the spectrum behind the grid and EQ points. Cache this
        // transparent overlay until parameters or geometry change.
        if (scope) {
            SolidBrush clear(Color(0,0,0,0));
            a.g.SetCompositingMode(CompositingModeSourceCopy);
            a.g.FillRectangle(&clear,left,top,right-left,bottom-top);
            a.g.SetCompositingMode(CompositingModeSourceOver);
        }
        for (int i=-4;i<=4;++i) {
            float y=(top+bottom)*.5f-i*(bottom-top)/8;
            a.line(left,y,right,y,i==0?muted:Color(37,46,59));
            a.text((i>0?L"+":L"")+std::to_wstring(i*6),left-36,y-9,34,18,11,dim);
        }
        for (int f:{20,30,40,50,60,70,80,90,100,150,200,300,400,500,600,700,800,900,
                     1000,1500,2000,3000,4000,5000,6000,7000,8000,9000,10000,15000,20000}) {
            float x=left+float(specs[id+hz].norm(f))*(right-left);
            bool major=f==20||f==50||f==100||f==200||f==500||f==1000||f==2000||f==5000||f==10000||f==20000;
            a.line(x,top,x,bottom,major?edge:Color(28,36,46));
            if (major) a.text(f>=1000?std::to_wstring(f/1000)+L"k":std::to_wstring(f),x-22,bottom+2,44,20,11,dim);
        }
        const Settings& s=curveSettings;
        const float mid=(top+bottom)*.5f;
        for (int curve:{2,1-stage,stage}) {
            bool filter=curve==2;
            if (filter && !s.on[HP] && !s.on[LP]) continue;
            bool active=filter||s.on[curve==0?A:B];
            Color tint=filter?ice:curve==0?mint:lilac;
            bool main=curve==stage;
            if (!main && !active) continue;
            std::array<PointF,482> path{};
            for (int i=0;i<480;++i) {
                double f=std::min(.499*rate,20*std::pow(1000.,i/479.));
                double sum=curveDb(curve,f);
                path[i]={left+i*(right-left)/479,mid-float(std::clamp(sum,-24.,24.))*(bottom-top)/48};
            }
            if (main) {
                path[480]={right,mid}; path[481]={left,mid};
                SolidBrush fill(fade(tint,active?30:12));
                a.g.FillPolygon(&fill,path.data(),482);
            }
            const bool bothCurves=!focused && !showKnobs(1-stage);
            int opacity=!active?75:main?255:(!filter && bothCurves)?115:190;
            Pen line(fade(tint,opacity),main?2.3f:1.6f);
            if (!main) line.SetDashStyle(filter?DashStyleDot:DashStyleDash);
            a.g.DrawLines(&line,path.data(),480);
        }
        if (analogue(stage)) { consoleNodes(a,stage,mid); return; }
        for (int step=0;step<7;++step) {
            if (step==selected) continue;
            int n=step==6?selected:step, base=band(stage,n);
            if (v[base]<.5) continue;
            float x=left+float(v[base+hz])*(right-left);
            float y=bottom-float(v[base+db])*(bottom-top);
            if (isPass(bandShape(v,base))) {
                double cutoff=std::min(.47*rate,plain(base+hz,v[base+hz]));
                x=left+float(specs[base+hz].norm(cutoff))*(right-left);
                double resonance=hasQ(v,base)?plain(base+q,v[base+q]):smoothQ;
                y=mid-float(level(resonance))*(bottom-top)/48;
            }
            bool sel=n==selected;
            if (sel) a.dot(x,y,16,fade(c,35),fade(c,115));
            a.dot(x,y,10,sel?c:panel,c,1.8f);
            a.text(std::to_wstring(n+1),x-10,y-11,20,21,12,sel?back:c,true);
            zone(Node,n,x-13,y-13,26,26);
        }
    }

    double curveDb(int curve,double f) const {
        const bool filter=curve==2;
        const int offset=filter?0:4+curve*Settings::eqSize;
        double sum=0;
        for (int k=offset;k<offset+(filter?4:Settings::eqSize);++k) {
            if (filter && !curveSettings.on[k/2]) continue;
            const auto& b=curveSettings.sections[k];
            if (b.b0!=1 || b.b1!=b.a1 || b.b2!=b.a2) sum+=responseDb(b,rate,f);
        }
        return sum;
    }
    void responseProbe(Art a) const {
        const int stage=probeStage;
        if (stage<0 || (focused && stage!=side) || !analogue(stage) || !inspect[stage]) return;
        const auto [left,right,top]=plot(stage);
        if (probeX<left || probeX>right) return;
        const double f=std::min(.499*rate,20*std::pow(1000.,(probeX-left)/(right-left)));
        const double d=curveDb(stage,f);
        const float y=(top+bottom)*.5f-float(std::clamp(d,-24.,24.))*(bottom-top)/48;
        const Color c=curveSettings.on[stage?B:A]?(stage?lilac:mint):muted;
        a.line(probeX,top,probeX,bottom,fade(c,140));
        a.dot(probeX,y,5,back,c,2);
        // Place the readout outside the handles' normal editing range.
        const float x=std::clamp(probeX-80,left+3,right-163);
        const float yy=y<top+52?bottom-34:top+4;
        a.box(x,yy,160,30,back,fade(c,170),8);
        Str label=(f>=1000?num(f/1000,2)+L" kHz":num(f,1)+L" Hz");
        label+=d>0?L"    +":L"    ";
        a.text(label+num(d,2)+L" dB",x,yy,160,30,12.5f,c,true);
    }
    void dial(Art a,float x,float y,float r,int id,Color tint,bool large=false) {
        const float angle=float(speedDial(id)?1.-v[id]:v[id])*270;
        const float start=specs[id].low<0 && specs[id].high>0 ? float(specs[id].norm(0))*270:0;
        auto spoke=[&](float deg,float from,float to,Color color,float w) {
            float dx=float(std::cos((135+deg)*pi/180)),dy=float(std::sin((135+deg)*pi/180));
            a.line(x+from*dx,y+from*dy,x+to*dx,y+to*dy,color,w);
        };
        if (large) {
            for (int j=0;j<=30;j++) {
                bool major=j%5==0;
                spoke(9.f*j,r+2,r+(major?8:4),major?white:muted,major?1.7f:1);
            }
        }
        auto disc=[&](float radius,Color hi,Color lo) {
            LinearGradientBrush b(PointF(x-radius*.4f,y-radius),PointF(x+radius*.4f,y+radius),hi,lo);
            a.g.FillEllipse(&b,x-radius,y-radius,radius*2,radius*2);
        };
        const bool black=isConsoleParam(id) && consoleIndex(id)%4==0;
        const bool console=isConsoleParam(id);
        const Color ink(11,12,14), ivory(255,240,203), porcelain(255,250,232);
        auto mixColor=[](Color a,Color b,float t) {
            auto lerp=[t](int p,int q){ return BYTE(p+(q-p)*t+.5f); };
            return Color(lerp(a.GetR(),b.GetR()),lerp(a.GetG(),b.GetG()),lerp(a.GetB(),b.GetB()));
        };
        auto arc=[&](float f,float from,float to,Color c,float w) {
            Pen p(c,w);
            const float R=f*r;
            p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            if (std::abs(to-from)>.1f)
                a.g.DrawArc(&p,RectF(x-R,y-R,R*2,R*2),135.f+from,to-from);
        };
        auto slot=[&](float from,float to,float w,Color c) {
            const float rad=(135+angle)*float(pi/180.);
            const float X=cosf(rad)*r,Y=sinf(rad)*r;
            Pen p(c,w);
            a.g.DrawLine(&p,x+from*X,y+from*Y,x+to*X,y+to*Y);
        };
        const Color neutral(51,53,57);
        const Color enamel=black?neutral:mixColor(tint,Color(115,82,42),.12f);
        // Dark recess, then a raking highlight across the knurled skirt.
        a.dot(x,y+r*.10f,r*.90f,Color(142,0,0,0),Color(61,0,0,0),r*.11f);
        disc(r*.923f,ink,Color(62,64,65));
        disc(r*.895f,Color(9,9,11),Color(3,4,6));
        disc(r*.838f,Color(93,95,98),Color(22,23,25));
        disc(r*.808f,Color(49,51,55),Color(10,11,13));
        if(console) {
            int count=r>=30?32:r>=24?26:20;
            for(int j=0;j<count;j++) {
                const float d=360.f*j/count+angle;
                const float light=.5f+.5f*cosf((d-110)*float(pi/180.));
                spoke(d,r*.675f,r*.807f,Color(185,0,0,0),r*.06f);
                spoke(d+111.f/count,r*.696f,r*.806f,fade(porcelain,int(12+49*light)),r*.036f);
            }

            disc(.715f*r,shade(enamel,.33f),shade(enamel,.15f));
            disc(.681f*r,mixColor(enamel,porcelain,.56f),shade(enamel,.41f));
            disc(.606f*r,mixColor(enamel,porcelain,.11f),shade(enamel,.72f));
            arc(.59f,73.f,143.f,fade(porcelain,58),.83f);
            // One long ivory inlay, visually aligned with the outer scale.
            slot(.095f,.875f,r*.168f,Color(153,8,8,9));
            slot(.12f,.852f,r*.119f,porcelain);
        } else {
            disc(.764f*r,Color(113,115,117),Color(6,7,8));
            disc(.727f*r,Color(55,57,59),Color(24,25,27));
            arc(.655f,0.f,359.94f,fade(ink,110),.85f);
            arc(.622f,130.f,308.f,fade(porcelain,16),.86f);
            slot(.164f,.855f,.165f*r,ink);
            slot(.19f,.84f,.11f*r,ivory);
        }
        if(id==fetRatio) {
            for (int i=0;i<=specs[id].steps();++i)
                spoke(270.f*i/specs[id].steps(),r+.8f,r+4.5f,i==specs[id].steps()?salmon:ivory,1.5f);
        } else if(!large) {
            if(console) for(int j=0;j<=12;j++) {
                const bool key=j%6==0;
                spoke(22.5f*j,r-.5f,r+(key?2.f:.37f),fade(ivory,key?210:107),key?1.22f:1.f);
            }
            else spoke(135,r+1.5f,r+3,ivory,1.1f);
        }
        if(!console) {
            arc(.98f,0,270,Color(69,74,79),1.6f);
            arc(.98f,start,angle,tint,r*.035f+1.32f);
        }
    }
    Color consoleColor(int stage,int n) const {
        if (n==3 && pink(stage)) return Color(255,141,186);
        const Color colors[]={Color(217,224,235),Color(71,154,255),Color(50,213,145),Color(248,94,87)};
        return colors[n];
    }
    void consolePanel(Art a,int stage,bool dual) {
        const bool active=v[stage?bOn:aOn]>=.5;
        const float origin=panelX(stage);
        const wchar_t* names[]={L"LOW",L"LOW MID",L"HIGH MID",L"HIGH"};
        const wchar_t* ranges[]={L"30 – 450 Hz",L"200 Hz – 2.5 kHz",L"600 Hz – 7 kHz",L"1.5 – 16 kHz"};
        const float stretch=std::min(1.f,extraHeight/defaultExtra);
        const float spare=std::max(0.f,extraHeight-defaultExtra);
        const float row=(bottom+18-236)/3;
        const float gainY=dual?236+row*.45f:284+37*stretch+.32f*spare;
        const float big=dual?20+14*stretch:30+15*stretch;
        const float lowerY=378+97*stretch+.73f*spare, minorRadius=21+9*stretch;
        a.box(dual?origin:32,203,dual?496.f:1015.f,bottom-185,Color(18,24,33),Color(18,24,33),12);
        for (int n=0;n<4;++n) {
            int id=consoleBand(stage,n);
            float x=dual?origin+126*n:32+256*n, w=dual?118.f:247.f, cx=x+w*.5f;
            Color c=consoleColor(stage,n), ink=active?c:muted;
            float titleY=dual?219.f:223.f;
            zone(ConsoleTitle,id,x,203,w,dual?32.f:36.f);
            if (dual) a.text(names[n],x,titleY-14,w,27,12,ink,true);
            else {
                a.text(names[n],x+14,209,95,27,12.5f,ink,true,false);
                a.text(ranges[n],x+117,209,114,27,11,dim,true);
            }
            a.line(x+12,titleY+17,x+w-12,titleY+17,fade(ink,100),1.3f);
            auto value=[&](int p,float u,float y,float width,float size) {
                if (typing==p) a.box(u-width/2,y-11,width,22,back,ink,6);
                a.text(readout(p),u-width/2,y-11,width,22,size,ink,true);
            };
            int g=id+consoleGain;
            dial(a,cx,gainY,big,g,c,true);
            if (!dual) for (int j=0;j<=6;j++) {
                if (j==3) continue;
                float ang=float((135+45*j)*pi/180), d=big+23;
                double mark=(j-3)*scaleFor(g).high/3.;
                Str label=(mark>0?L"+":L"−")+num(std::abs(mark),mark==std::round(mark)?0:1);
                if (j==1 || j==5) d+=5;
                a.text(label,cx+d*std::cos(ang)-21,gainY+d*std::sin(ang)-8,42,16,10.5f,dim,true);
            }
            value(g,cx,gainY+big+(dual?9:12),100,dual?12.5f:13.5f);
            if (dual) zone(Dial,g,x+2,236,w-4,row);
            else zone(Dial,g,cx-big-27,gainY-big-9,2*(big+27),2*big+33);
            for (int k=0;k<2;k++) {
                int p=id+(k?consoleShape:consoleHz);
                float u=dual?cx:cx+(k?57:-57);
                float y=dual?gainY+(k+1)*row:lowerY;
                float radius=dual?19+7*stretch:minorRadius;
                bool switchable=k && outerBand(n);
                if (!dual && !switchable) a.text(k?L"Q":L"FREQ",u-48,y-radius-20,96,14,10.5f,dim,true);
                if (switchable) {
                    bellButton(a,p,u,y);
                } else {
                    dial(a,u,y,radius,p,c);
                    if (specs[p].consoleQ) qMarks(a,u,y,radius,active?dim:muted);
                    value(p,u,y+radius+(dual?10:13),110,12.5f);
                    if (dual) zone(Dial,p,x+2,236+(k+1)*row,w-4,row);
                    else zone(Dial,p,u-54,y-radius-17,108,2*radius+41);
                }
            }
        }
    }
    struct Knob {
        float x,y;
        int id;
        Str name;
        Color tint;
        bool changed=false;
    };
    void paintKnob(Art a,float x,int id,const Str& name,Color tint,float y,bool label=true) {
        bool linked=drag.action==Dial && fetGain(first) && second>=0 && fetGain(id);
        if (id==fetRatio && v[id]==1) tint=salmon;
        if (linked) tint=mint;
        dial(a,x,y,20,id,tint);
        if (label) a.text(name,x-31,y-50,62,23,11.7f,linked?mint:dim,true);
        a.text(readout(id),x-34,y+22,68,22,11.5f,tint,true);
    }
    void knob(Art a,float x,int id,const Str& name,Color tint,float y=564) {
        knobs.push_back({x,y,id,name,tint});
        paintKnob(a,x,id,name,tint,y);
        zone(Dial,id,x-27,y-50,54,94);
    }
    void modes(Art a,int id,float x,float w,float y=612) {
        int count=specs[id].steps()+1;
        float cell=w/count;
        for (int i=0;i<count;++i) {
            bool chosen=plain(id,v[id])==i;
            float u=x+cell*i;
            keyFace(a,u,y,cell-3,24,chosen);
            a.text(wide(specs[id].options[i]),u,y,cell-3,24,11.5f,keyText(chosen),true);
            zone(Select,id,u,y-1,cell,26,i);
        }
    }
    void controls(Art a) {
        auto group=[&](float x,float w,const Str& name,int id,Color c) {
            a.box(x,474,w,170,panel,edge,16);
            if (id>=0) {
                a.power(x+19,497,v[id]>=.5?c:muted);
                zone(Toggle,id,x+2,477,34,36);
                a.text(name,x+34,480,w-46,33,14,white,true,false);
            }
        };
        group(20,145,L"",-1,ice);
        for (int i=0;i<2;++i) {
            float x=58+69*i;
            int id=hpSlope+2*i;
            knob(a,x,id-1,L"",ice);
            a.power(x-21,526,v[hpOn+i]>=.5?ice:muted);
            a.box(x-7,515,37,22,field,edge,7);
            a.text(readout(id)+L" ▾",x-7,515,37,22,11.5f,ice,true);
            zone(Toggle,hpOn+i,x-34,512,26,28);
            zone(Menu,id,x-8,512,41,28);
            a.text(i?L"Low-pass":L"High-pass",x-34,484,68,26,11.8f,dim,true);
        }
        a.text(L"SLOPE   /   dB PER OCTAVE",20,612,145,24,9.5f,dim,true);
        group(173,227,L"Gate",gateOn,keyTint);
        knob(a,204,gateThreshold,L"Thresh",keyTint);
        knob(a,259,gateAttack,L"Attack",keyTint);
        knob(a,314,gateHold,L"Hold",keyTint);
        knob(a,369,gateRelease,L"Release",keyTint);
        a.text(L"SC",178,612,24,24,11,dim,true);
        for (int i=0;i<2;++i) {
            int id=i?gateLP:gateHP;
            float x=204+96*i;
            bool off=v[id]==defaults[id] && typing!=id;
            Str value=readout(id);
            if (off) value=L"Off";
            else if (typing!=id) {
                double f=plain(id,v[id]);
                value=f>=1000?num(f/1000,2)+L"k":num(f,0);
            }
            a.box(x,612,91,24,back,typing==id?keyTint:edge,7);
            a.text(i?L"LP":L"HP",x+2,612,24,24,10.5f,dim,true);
            a.text(value,x+24,612,65,24,11.5f,off?muted:keyTint,true);
            zone(Dial,id,x,611,91,26);
        }
        group(409,169,L"",-1,gold);
        a.power(424,497,v[driveOn]>=.5?gold:muted);
        zone(Toggle,driveOn,410,477,29,36);
        a.text(L"Drive",434,480,68,33,13.f,white,true,false);
        a.box(476,485,79,24,field,edge,7);
        const float modeSize=plain(character,v[character])==BiasedTanh?10.5f:11.5f;
        a.text(readout(character)+L" ▾",476,485,79,24,modeSize,gold,true);
        zone(Menu,character,476,483,79,28);
        knob(a,438,amount,L"Drive",gold);
        knob(a,493,mix,L"Mix",gold);
        knob(a,548,makeup,L"Trim",gold);
        const bool emph=v[emphasisOn]>=.5;
        keyFace(a,415,612,40,24,emph);
        a.text(L"Emph",415,612,40,24,11,keyText(emph),true);
        zone(Toggle,emphasisOn,415,611,40,26);
        for (int id:{emphasisHz,emphasisGain}) {
            float x=id==emphasisHz?459:519, w=id==emphasisHz?56:53;
            a.box(x,612,w,24,back,typing==id?gold:edge,7);
            a.text(readout(id),x,612,w,24,10.8f,emph||typing==id?gold:muted,true);
            zone(Dial,id,x,611,w,26);
        }
        bool fet=v[compMode]>=.5;
        Color tint=fet?lilac:ice;
        group(586,336,L"Compressor",compOn,tint);
        modes(a,compMode,595,110,514);
        grFace(a);
        constexpr float rowY=594;
        if (fet) {
            knob(a,616,fetInput,L"Input",tint,rowY);
            knob(a,671,fetRatio,L"Ratio",tint,rowY);
            knob(a,726,fetAttack,L"Attack",tint,rowY);
            knob(a,781,fetRelease,L"Release",tint,rowY);
            knob(a,836,fetMix,L"Mix",tint,rowY);
            knob(a,891,fetOutput,L"Output",tint,rowY);
        } else {
            const wchar_t* labels[]={L"Thresh",L"Ratio",L"Attack",L"Release",L"Knee"};
            for (int i=0;i<5;++i) knob(a,616+55*i,threshold+i,labels[i],ice,rowY);
            knob(a,891,compMakeup,L"Makeup",ice,rowY);
        }
        group(930,129,L"Clip",clipOn,salmon);
        modes(a,shape,938,116);
        knob(a,961,ceiling,L"Thresh",salmon);
        knob(a,1023,output,L"Output",salmon);
    }
    void paintControls(Art a)
    {
        zones.clear();
        knobs.clear();
        header(a);
        flow(a);
        equalizer(a);
        auto previous=a.g.Save();
        a.g.TranslateTransform(0,extraHeight);
        zoneOffset=extraHeight;
        controls(a);
        zoneOffset=0;
        paintTip(a);
        a.g.Restore(previous);
    }
    void paintTip(Art a) {
        tipDirty=false;
        {
            Str tip=L"Drag stages to reorder    ·    Click to add a band    ·    Hold Ctrl or scroll for Q    ·    Shift  fine    ·    Alt  axis lock    ·    Right-click a band to remove";
            if (drag.action==Grip) tip=L"Drag to resize the EQ graph. Double-click the grip to restore its default height.";
            else if (v[bypass]>=.5) tip=zero?L"Bypassed    ·    Zero added delay.":L"Bypassed    ·    The original signal is passing through with latency compensation.";
            else if (typing>=0) tip=L"Enter a value, then press Enter to apply or Esc to cancel. Use k for kilohertz.";
            else if (drag.action==Slot) tip=L"Release to place the stage in the highlighted position.";
            else if (drag.action==Dial && fetGain(drag.id))
                tip=second>=0 ? L"Input and Output linked    ·    Equal and opposite dB changes    ·    Release Alt to unlink"
                              : L"Hold Alt for opposite Input and Output moves    ·    Shift for precision    ·    Ctrl-click to reset";
            else if (drag.action==Dial && speedDial(drag.id))
                tip=L"Clockwise is faster    ·    Shift for precision    ·    Ctrl-click to reset    ·    Double-click to type";
            else if (drag.action==Dial && drag.id==fetRatio)
                tip=L"FET ratio    ·    4:1    /    8:1    /    12:1    /    20:1    /    All    ·    Ctrl-click to reset";
            else if (drag.action==Dial) tip=wide(specs[drag.id].title)+L"    ·    Shift for precision    ·    Ctrl-click to reset    ·    Double-click to type";
            else if (drag.action==ConsoleNode)
                tip=outerBand(drag.id)?L"Drag within the highlighted range    ·    Shift for precision    ·    Ctrl+Alt-click for Shelf or Bell"
                                      :L"Drag within the highlighted range    ·    Hold Ctrl for Q, release for gain    ·    Shift for precision";
            else if (drag.action==Nothing && !hint.empty()) tip=hint;
            else if (showKnobs(side))
                tip=L"Curve shows the current response    ·    Right-click or Alt-click for 0 dB    ·    Shift for precision    ·    Double-click to type";
            else if (analogue(side))
                tip=L"Drag points for frequency and gain    ·    Ctrl-drag or scroll for mid Q    ·    Hover to read the response    ·    Knobs returns to the console";
            else if (!hasQ(v,band(side,selection[side])))
                tip=L"Drag horizontally for cutoff    ·    Choose 12, 18 or 24 dB/oct to enable resonance";
            else if (isPass(bandShape(v,band(side,selection[side]))))
                tip=L"Drag horizontally for cutoff    ·    Drag vertically or scroll for resonance    ·    Q 0.707 gives a smooth Butterworth roll-off";
            a.text(tip,20,650,922,24,11.7f,dim,false,false);
            a.text(L"DundaStrip   0.14.1",1073,650,120,24,11,muted,true);
        }
    }
    void draw(HDC dc)
    {
        RECT rc{};
        GetClientRect(window,&rc);
        int w=rc.right,h=rc.bottom;
        if (w<=0 || h<=0) return;
        if (!layer || layer->GetWidth()!=unsigned(w) || layer->GetHeight()!=unsigned(h)) {
            layer.reset();
            layerPixels.resize(size_t(w)*h);
            framePixels.resize(size_t(w)*h);
            layer=std::make_unique<Bitmap>(w,h,4*w,PixelFormat32bppPARGB,
                                           reinterpret_cast<BYTE*>(layerPixels.data()));
            dirty=true;
        }
        auto configure=[&](Graphics& g) {
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform(sx(),sy());
        };
        if (dirty) {
            Graphics g(layer.get());
            g.Clear(back);
            configure(g);
            paintControls({g});
            plotDirty=true;
            dirty=false;
        } else if (tipDirty || pendingKnobs()) {
            Graphics g(layer.get());
            configure(g);
            g.TranslateTransform(0,extraHeight);
            SolidBrush fill(panel);
            for (auto& k:knobs) {
                if (!k.changed) continue;
                // Only erase the dial and readout, leaving its label and the
                // filter slope selector directly above it intact.
                const float half=k.name.empty()?33.f:27.f;
                g.FillRectangle(&fill,k.x-half,k.y-25,2*half,69.f);
                paintKnob({g},k.x,k.id,k.name,k.tint,k.y,false);
                k.changed=false;
            }
            if (tipDirty) {
                SolidBrush background(back);
                g.FillRectangle(&background,0,647,width,height-647);
                paintTip({g});
            }
        }
        Bitmap bmp(w,h,4*w,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(framePixels.data()));
        {
            Graphics g(&bmp);
            if (plotDirty) {
                g.Clear(Color(16,22,30));
                configure(g);
                spectrumPlot({g},side);
                if (!focused) spectrumPlot({g},1-side);
                g.ResetTransform();
                g.DrawImage(layer.get(),0,0,w,h);
                g.ScaleTransform(sx(),sy());
                responseProbe({g});
                plotDirty=false;
            } else {
                // The plot is unchanged. Restore just the opaque regions
                // behind needles, LEDs and the lower knob row.
                auto restore=[&](int left,int top,int right,int bottom) {
                    int x=std::clamp(int(left*sx()),0,w);
                    int stop=std::clamp(int(std::ceil(right*sx())),x,w);
                    int end=std::min(h,int(std::ceil(bottom*sy())));
                    for (int y=std::max(0,int(top*sy()));y<end;++y) {
                        size_t start=size_t(y)*w+x;
                        std::copy_n(layerPixels.data()+start,stop-x,framePixels.data()+start);
                    }
                };
                restore(200,3,521,69);
                restore(1072,79,1195,646+int(extraHeight));
                restore(0,472+int(extraHeight),width,height+int(std::ceil(extraHeight)));
                configure(g);
            }
            meters({g});
        }
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof(header);
        header.biWidth=w;
        header.biHeight=-h;
        header.biPlanes=1;
        header.biBitCount=32;
        SetDIBitsToDevice(dc,0,0,w,h,0,0,0,h,framePixels.data(),&info,DIB_RGB_COLORS);
    }

    std::vector<unsigned> layerPixels,framePixels;
    std::unique_ptr<Bitmap> layer;
    bool dirty=true,plotDirty=true,tipDirty=false,zero=false;
    double lastPoll=-1,lastSpectrum=-1,lastCompression=0;
    int lastMode=-1;
    std::vector<Knob> knobs;
    IPtr<Controller> controller;
    HMODULE instance=nullptr;
    HWND window=nullptr;
    ULONG_PTR graphicsToken=0;
    int scope=scopeOut;
    Spectrum trace{};
    double lightDb[2]{},holdUntil[2]{};
    float bottom=defaultBottom+defaultExtra,extraHeight=defaultExtra,startHeight=0,zoneOffset=0;
    bool gateOpen=false;
    bool justPlaced=false;
    bool focused=false,autoFocus=false,pendingFocus=false,inspect[2]{},nodeFocus=false;
    Hit hover{};
    bool bandSelected=false;
    std::optional<BandData> copiedBand,dragBand;
    int zoneStage=-1,probeStage=-1;
    float probeX=-1;
    Settings curveSettings{};
    int consoleSelection[2]{};
    StageDisplay inMeter,outMeter;
    ReductionMeter needle;
    double rate=48000;
    Values v{};
    std::vector<Hit> zones;
    Hit drag{};
    Route route{};
    int dest=0,side=0,selection[2]{},first=-1,second=-1;
    int typing=-1,axis=0;
    bool altClickPending=false,ctrlDrag=false;
    float lastX=0,lastY=0,anchorY=0;
    double ratioPosition=0;
    Str typed,hint;
};
} // namespace

IPlugView* PLUGIN_API Controller::createView(FIDString type)
{
    return type && std::strcmp(type, ViewType::kEditor) == 0 ? new Editor(this) : nullptr;
}

} // namespace dundastrip
