#include "Plugin.h"
#include "Dsp.h"
#include "public.sdk/source/common/pluginview.h"
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstring>
#include <cwchar>
#include <memory>

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace Gdiplus;

namespace dundastrip {
namespace {


constexpr int width=1080, height=682;
constexpr float left=70, right=1028, top=220, bottom=424;
constexpr wchar_t windowClass[]=L"DundaStripEditor_6CD9C06C";
const ViewRect initialRect(0,0,width,height);
const Color back(15,19,26), panel(25,31,41), field(34,42,54), edge(49,60,75),
            white(238,244,249), dim(164,178,196), muted(110,128,149),
            mint(96,232,196), lilac(186,157,255), gold(255,185,98),
            ice(119,191,252), salmon(255,130,126);
const Color tints[]={ice,ice,mint,gold,lilac,ice};
using Str=std::wstring;
Color fade(Color c,int alpha) { return Color(BYTE(alpha),c.GetR(),c.GetG(),c.GetB()); }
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
    if (id==mix) return num(p,0)+L"%";
    if (spec.unit=="ms") return num(p,p>=100?0:1)+L" ms";
    return L"Q  "+num(p,2);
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
enum Action { Nothing, Toggle, Dial, Select, Slot, Tab, Pick, Link, Graph, Node, Menu, Scope };
struct Hit {
    Action action=Nothing;
    int id=-1, option=0;
    RectF rect{};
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
        controller->pollMeters(scope);
        inMeter = outMeter = {};
        sync();
        SetTimer(window, 1, 40, nullptr);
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
        if (window)
            SetWindowPos(window, nullptr, 0, 0, size->getWidth(), size->getHeight(),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return CPluginView::onSize(size);
    }

    tresult PLUGIN_API canResize() override { return kResultTrue; }
    tresult PLUGIN_API checkSizeConstraint(ViewRect* size) override
    {
        if (!size) return kInvalidArgument;
        int w=std::clamp(int(size->getWidth()),810,2160);
        size->right=size->left+w;
        size->bottom=size->top+int(std::round(w*double(height)/width));
        return kResultTrue;
    }

private:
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

            case WM_TIMER: {
                auto m=controller->pollMeters(scope);
                double now=GetTickCount64()*.001;
                bool redraw=inMeter.update(m.input,now);
                redraw|=outMeter.update(m.output,now);
                double gr=std::max(m.compression,compMeter-1.2);
                double reduction=std::max({0.,-level(1-std::min(.999999,m.reduction)),clipMeter-1.});
                redraw|=gr!=compMeter || reduction!=clipMeter;
                compMeter=gr; clipMeter=reduction;
                double driveDb=-level(1-std::min(.999999,m.saturation));
                // Suppress inaudible low-level curvature in the analog modes.
                if (driveDb<.01) driveDb=0;
                double driveGR=v[driveOn]>=.5 && v[bypass]<.5
                    ? std::max(driveDb,driveMeter-1.2) : 0.;
                redraw|=driveMeter!=driveGR;
                driveMeter=driveGR;
                if (driveDb>=lightDb || now>=holdUntil || v[driveOn]<.5 || v[bypass]>=.5) {
                    redraw|=driveDb!=lightDb;
                    lightDb=driveDb;
                    holdUntil=now+.16;
                }
                if (scope) {
                    Spectrum bins{};
                    bool fresh=controller->readSpectrum(scope,bins);
                    for (int i=0;i<spectrumSize;++i) {
                        float dbfs=fresh?std::clamp(bins[i],-96.f,0.f):-96.f;
                        float next=dbfs>trace[i]?trace[i]+.73f*(dbfs-trace[i]):std::max(dbfs,trace[i]-2.3f);
                        redraw|=trace[i]!=next;
                        trace[i]=next;
                    }
                }
                if (sync()) invalidate();
                else if (redraw) InvalidateRect(hwnd,nullptr,FALSE);
                return 0;
            }
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN:
                SetFocus(hwnd);
                down(GET_X_LPARAM(l)/sx(),GET_Y_LPARAM(l)/sy(),message,w);
                return 0;
            case WM_MOUSEMOVE:
                move(GET_X_LPARAM(l)/sx(),GET_Y_LPARAM(l)/sy(),w);
                return 0;
            case WM_LBUTTONUP:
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
                int id=h.action==Node?band(side,h.id,(w&MK_CONTROL)?db:q):h.id;
                if (h.action==Node || h.action==Dial) {
                    edit(id,v[id]+(w&MK_SHIFT?.003:.02)*GET_WHEEL_DELTA_WPARAM(w)/120.);
                    return 0;
                }
                break;
            }
            case WM_GETDLGCODE: return typing>=0?DLGC_WANTALLKEYS:DLGC_WANTARROWS;
            case WM_KILLFOCUS: commit(); break;
            case WM_KEYDOWN:
                if (typing>=0) {
                    if (w==VK_ESCAPE) { typing=-1; invalidate(); }
                    else if (w==VK_RETURN || w==VK_TAB) {
                        int id=typing;
                        commit();
                        if (w==VK_TAB && id>=bands && id<compMakeup) startType(band(side,selected,hz+(id-bands-hz+1)%5%3));
                    } else if (w==VK_BACK && !typed.empty()) { typed.pop_back(); invalidate(); }
                    return 0;
                }
                if (w==VK_DELETE) { edit(band(side,selected),0); return 0; }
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
        if (graphicsToken) { GdiplusShutdown(graphicsToken); graphicsToken=0; }
    }
    float sx() const { return float(rect.getWidth())/width; }
    float sy() const { return float(rect.getHeight())/height; }
    void invalidate() { dirty=true; if (window) InvalidateRect(window,nullptr,FALSE); }
    bool sync() {
        Values raw{};
        for (int i=0;i<parameterCount;++i) raw[i]=controller->getParamNormalized(i);
        auto next=effective(raw);
        double sr=controller->curveSampleRate();
        if (next==v && sr==rate) return false;
        v=next; rate=sr;
        return true;
    }
    void zone(Action a,int id,float x,float y,float w,float h,int option=0) {
        zones.push_back({a,id,option,RectF(x,y,w,h)});
    }
    Hit hit(float x,float y) const {
        for (auto it=zones.rbegin();it!=zones.rend();++it)
            if (it->rect.Contains(x,y)) return *it;
        return {};
    }
    int source(int id) const {
        return id>=band(1,0) && id<compMakeup && v[links+(id-band(1,0))/5]>=.5 ? id-30:id;
    }
    void setValue(int id,double norm) {
        int dest=source(id);
        if (dest!=id && (id-bands)%5==db) norm=1-norm;
        norm=snap(dest,norm);
        controller->setParamNormalized(dest,norm);
        controller->performEdit(dest,norm);
        sync(); invalidate();
    }
    void edit(int id,double n) {
        int dest=source(id);
        controller->beginEdit(dest);
        setValue(id,n);
        controller->endEdit(dest);
    }
    void linkBand() {
        int link=links+selected;
        if (v[link]>=.5) {
            // Materialise the current mirror on unlink, so no audible jump.
            for (int i=0;i<5;++i) {
                int id=band(1,selected,i);
                controller->beginEdit(id);
                controller->setParamNormalized(id,v[id]);
                controller->performEdit(id,v[id]);
                controller->endEdit(id);
            }
            edit(link,0);
        } else {
            if (side==1 || (v[band(0,selected)]<.5 && v[band(1,selected)]>=.5))
                for (int i=0;i<5;++i) {
                    double n=v[band(1,selected,i)];
                    edit(band(0,selected,i),i==db?1-n:n);
                }
            edit(link,1);
        }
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
            edit(id,specs[id].norm(p));
        }
        invalidate();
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
        if (result) edit(id,specs[id].norm(result-1));
    }

    void down(float x,float y,UINT message,WPARAM keys) {
        commit();
        auto h=hit(x,y);
        bool ctrl=(keys&MK_CONTROL)!=0, dbl=message==WM_LBUTTONDBLCLK;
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
            for (int i=0;i<6;++i) {
                const int base=band(side,i);
                if (v[base]>=.5) continue;
                selected=i;
                edit(base+hz,(x-left)/(right-left));
                edit(base+db,(bottom-y)/(bottom-top));
                double f=plain(base+hz,v[base+hz]);
                edit(base+kind,f<50?.5:f>10000?1.:0.);
                edit(base+q,defaults[base+q]);
                edit(base,1);
                justPlaced=true;
                h={Node,i};
                break;
            }
        } else if (dbl) {
            if (h.action==Node) {
                selected=h.id; startType(band(side,selected,hz));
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
            case Toggle: edit(id,1-v[id]); break;
            case Tab: side=id; invalidate(); break;
            case Pick: selected=id; invalidate(); break;
            case Link: linkBand(); break;
            case Menu: choose(id); break;
            case Select: edit(id,specs[id].norm(h.option)); break;
            case Slot:
            case Node:
            case Dial: {
                if (h.action==Dial && ctrl) { edit(id,defaults[id]); break; }
                drag=h;
                lastX=anchorX=x; lastY=anchorY=y;
                alt=(GetKeyState(VK_MENU)&0x8000)!=0;
                ctrlDrag=ctrl; axis=0;
                first=second=-1;
                if (drag.action==Slot) {
                    dest=id;
                    route=decode(int(plain(routing,v[routing])));
                    if (route[id]==A || route[id]==B) side=route[id]==B;
                } else if (drag.action==Node) {
                    selected=id;
                    first=band(side,id,hz);
                    second=band(side,id,ctrl?q:db);
                } else first=id;
                if (first>=0) controller->beginEdit(gesture1=source(first));
                if (second>=0) controller->beginEdit(gesture2=source(second));
                SetCapture(window); invalidate();
                break;
            }
            default: break;
        }
    }
    void move(float x,float y,WPARAM keys) {
        auto h=hit(x,y);
        if (drag.action==Nothing) {
            LPCWSTR cursor=h.action==Dial?IDC_SIZENS:h.action==Node?IDC_SIZEALL:
                h.action==Graph?IDC_CROSS:h.action==Nothing?IDC_ARROW:IDC_HAND;
            SetCursor(LoadCursorW(nullptr,cursor));
            return;
        }
        if (drag.action==Slot) {
            int slot=std::clamp(int((x-14)/131)-1,0,5);
            if (dest!=slot) { dest=slot; invalidate(); }
            return;
        }
        double fine=(keys&MK_SHIFT)?.15:1.;
        double dx=(x-lastX)*fine,dy=(lastY-y)*fine;
        if (drag.action==Node) {
            // Change the vertical gesture in place. Use incremental deltas so
            // switching modes never replays earlier mouse travel.
            const bool editQ=(keys&MK_CONTROL)!=0;
            if (editQ!=ctrlDrag) {
                controller->endEdit(gesture2);
                ctrlDrag=editQ;
                second=band(side,selected,editQ?q:db);
                controller->beginEdit(gesture2=source(second));
                invalidate();
            }
            if (alt && !axis) {
                if (std::hypot(x-anchorX,y-anchorY)<3) return;
                axis=std::abs(x-anchorX)>std::abs(y-anchorY)?1:2;
            }
            if (axis!=2 && dx) setValue(first,v[first]+dx/(right-left));
            if (axis!=1 && dy) setValue(second,v[second]+dy/(bottom-top));
        } else if (first>=0 && dy) setValue(first,v[first]+dy/160);
        lastX=x; lastY=y;
    }
    void finishDrag(bool apply) {
        if (drag.action==Nothing) return;
        auto h=drag; drag={};
        if (first>=0) controller->endEdit(gesture1);
        if (second>=0) controller->endEdit(gesture2);
        if (apply && h.action==Slot && h.id!=dest)
            edit(routing,encode(moveSlot(route,h.id,dest))/719.);
        if (apply && h.action==Node && alt && !axis) {
            int id=band(side,selected);
            if (ctrlDrag) edit(id+kind,std::fmod(plain(id+kind,v[id+kind])+1,3.)*.5);
            else edit(id,1-v[id]);
        }
        invalidate();
    }

    void meter(Art a,float x,float y,float w,const Str& label,double value,float frac,Color c) {
        a.text(label,x,y-10,38,20,11,dim,true,false);
        float u=x+35;
        a.box(u,y-3,w,6,Color(45,56,70),Color(45,56,70),5);
        if (frac>.002f) a.line(u,y,u+frac*w,y,c,5);
        int divisions=w>200?22:10;
        for (int j=1;j<divisions;++j) a.line(u+j*w/divisions,y-3,u+j*w/divisions,y+3,back);
        a.text(value<=-60?L"−∞":num(value),u+w+3,y-11,44,22,12,c,true);
    }
    void meters(Art a) {
        meter(a,205,23,226,L"IN",inMeter.held,float(inMeter.fraction()),inMeter.held>0?salmon:mint);
        meter(a,205,46,226,L"OUT",outMeter.held,float(outMeter.fraction()),outMeter.held>0?salmon:mint);
        meter(a,217,627,160,L"GR",driveMeter,float(std::min(1.,driveMeter/18)),gold);
        meter(a,490,627,284,L"GR",compMeter,float(std::min(1.,compMeter/18)),ice);
        meter(a,883,627,85,L"CLIP",clipMeter,float(std::min(1.,clipMeter/18)),salmon);
        const Color led=lightDb>=6?Color(255,83,77):lightDb>=3?Color(255,159,55):
            lightDb>=1?Color(249,224,91):lightDb>0?Color(76,224,129):Color(48,59,69);
        if (lightDb>0) {
            a.dot(289,500,10,fade(led,20),fade(led,14));
            a.dot(289,500,7,fade(led,65),fade(led,55));
        }
        a.dot(289,500,4.5f,led,lightDb>0?fade(white,95):muted);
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
        a.text(L"OVERSAMPLING",533,6,232,20,10.5f,dim,true);
        for (int i=0;i<2;++i) {
            int id=i?renderOS:liveOS;
            float x=i?645:533,w=i?120:106;
            a.box(x,29,w,31,panel,edge,10);
            const wchar_t* rates[]={L"Off",L"2×",L"4×",L"8×"};
            Str label=i?L"Render  ":L"Live  ";
            a.text(label+rates[int(plain(id,v[id]))]+L"  ▾",x,29,w,31,12,white,true);
            zone(Menu,id,x,29,w,31);
        }
        a.text(L"ANALYZER",791,6,190,20,10.5f,dim,true);
        const wchar_t* sources[]={L"Off",L"In",L"Out"};
        for (int i=0;i<3;++i) {
            float x=791+65*i;
            bool chosen=scope==i;
            a.box(x,29,60,31,chosen?fade(ice,33):panel,chosen?fade(ice,120):edge,10);
            a.text(sources[i],x,29,60,31,12.5f,chosen?ice:dim,true);
            zone(Scope,i,x,29,60,31);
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
        auto r=preview?moveSlot(route,drag.id,dest):decode(int(plain(routing,v[routing])));
        const wchar_t* labels[]={L"High-pass",L"Low-pass",L"EQ A",L"Drive",L"EQ B",L"Comp"};
        for (int i=0;i<8;++i) {
            float x=20+131*i;
            bool fixed=i==0||i==7;
            int m=fixed?0:r[i-1], id=i==7?clipOn:hpOn+m;
            bool on=i==0||v[id]>=.5, lift=preview&&i==dest+1;
            Color c=i==0?white:i==7?salmon:tints[m];
            a.box(x,80,122,51,lift?field:panel,lift?c:edge);
            if (on) a.line(x+10,80,x+112,80,c,2);
            if (!fixed) zone(Slot,i-1,x,80,122,51);
            if (i>0) {
                a.power(x+17,106,on?c:muted);
                zone(Toggle,id,x,81,32,49);
            }
            if (i==0) {
                dial(a,x+26,106,16,inputGain,mint);
                a.text(L"Input",x+45,85,74,18,12,white,true);
                a.text(readout(inputGain),x+45,103,74,22,12,mint,true);
                zone(Dial,inputGain,x,80,122,51);
            } else {
                a.text(i==7?L"Clip out":labels[m],x+28,80,i==7?83:74,51,13,on?white:dim,true);
                if (!fixed) for (int j=0;j<6;++j)
                    a.dot(x+106+4*(j%2),101+5*(j/2),.8f,muted,muted);
            }
            if (i<7) {
                a.line(x+124,103,x+127,106,muted);
                a.line(x+124,109,x+127,106,muted);
            }
        }
    }
    Str readout(int id) const { return typing==id?typed+L"│":valueText(id,v[id]); }

    void spectrumPlot(Art a) {
        if (!scope) return;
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

    void equalizer(Art a) {
        Color c=side?lilac:mint;
        a.box(20,147,1039,314,panel,edge,18);
        for (int i=0;i<2;++i) {
            float x=33+i*72;
            Color tint=i?lilac:mint;
            a.box(x,159,68,32,side==i?fade(tint,30):field,side==i?tint:field,9);
            a.text(i?L"EQ B":L"EQ A",x,159,68,32,13,side==i?tint:dim,true);
            zone(Tab,i,x,159,68,32);
        }
        for (int n=0;n<6;++n) {
            float x=197+36*n;
            bool sel=selected==n, active=v[band(side,n)]>=.5;
            a.dot(x+14,175,13,sel?c:back,active?c:edge);
            a.text(std::to_wstring(n+1),x,161,28,27,12,sel?back:active?white:muted,true);
            if (v[links+n]>=.5) a.dot(x+23,165,3,gold,back);
            zone(Pick,n,x,158,30,34);
        }
        int id=band(side,selected);
        a.power(439,175,v[id]>=.5?c:muted);
        zone(Toggle,id,420,157,38,36);
        a.box(462,159,113,32,field,edge,9);
        a.text(readout(id+kind)+L"  ▾",462,159,113,32,13,white,true);
        zone(Menu,id+kind,462,159,113,32);
        for (int j=0;j<3;++j) {
            float x=586+111*j;
            int p=id+hz+j;
            bool editing=drag.action==Node && p==second;
            a.box(x,159,105,32,editing?fade(c,22):back,typing==p||editing?c:edge,9);
            a.text(readout(p),x,159,105,32,13,c,true);
            zone(Dial,p,x,159,105,32);
        }
        bool linked=v[links+selected]>=.5;
        a.box(925,159,120,32,linked?fade(gold,27):field,linked?gold:edge,9);
        a.text(linked?L"⇄   Linked":L"⇄   Inverse",925,159,120,32,13,linked?gold:dim,true);
        zone(Link,selected,925,159,120,32);

        a.box(31,203,1017,246,Color(16,22,30),Color(37,46,59),10);
        zone(Graph,0,left-10,top-10,right-left+20,bottom-top+20);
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
            a.text((i>0?L"+":L"")+std::to_wstring(i*6),33,y-9,34,18,11,dim);
        }
        for (int f:{20,30,40,50,60,70,80,90,100,150,200,300,400,500,600,700,800,900,
                     1000,1500,2000,3000,4000,5000,6000,7000,8000,9000,10000,15000,20000}) {
            float x=left+float(specs[id+hz].norm(f))*(right-left);
            bool major=f==20||f==50||f==100||f==200||f==500||f==1000||f==2000||f==5000||f==10000||f==20000;
            a.line(x,top,x,bottom,major?edge:Color(28,36,46));
            if (major) a.text(f>=1000?std::to_wstring(f/1000)+L"k":std::to_wstring(f),x-22,426,44,20,11,dim);
        }
        Settings s;
        s.update(v,rate);
        const float mid=(top+bottom)*.5f;
        for (int curve:{2,1-side,side}) {
            bool filter=curve==2;
            if (filter && !s.on[HP] && !s.on[LP]) continue;
            bool active=filter||s.on[curve==0?A:B];
            Color tint=filter?ice:curve==0?mint:lilac;
            bool main=curve==side;
            std::array<PointF,482> path{};
            for (int i=0;i<480;++i) {
                double f=std::min(.499*rate,20*std::pow(1000.,i/479.));
                double sum=0;
                int offset=filter?0:4+curve*6;
                for (int k=offset;k<offset+(filter?4:6);++k) {
                    if (filter && !s.on[k/2]) continue;
                    const auto& b=s.sections[k];
                    if (b.b0!=1 || b.b1!=b.a1 || b.b2!=b.a2) sum+=responseDb(b,rate,f);
                }
                path[i]={left+i*(right-left)/479,mid-float(std::clamp(sum,-24.,24.))*(bottom-top)/48};
            }
            if (main) {
                path[480]={right,mid}; path[481]={left,mid};
                SolidBrush fill(fade(tint,active?30:12));
                a.g.FillPolygon(&fill,path.data(),482);
            }
            Pen line(fade(tint,active?(main?255:190):75),main?2.3f:1.6f);
            if (!main) line.SetDashStyle(filter?DashStyleDot:DashStyleDash);
            a.g.DrawLines(&line,path.data(),480);
        }
        for (int step=0;step<7;++step) {
            if (step==selected) continue;
            int n=step==6?selected:step, base=band(side,n);
            if (v[base]<.5) continue;
            float x=left+float(v[base+hz])*(right-left);
            float y=bottom-float(v[base+db])*(bottom-top);
            bool sel=n==selected;
            if (sel) a.dot(x,y,16,fade(c,35),fade(c,115));
            a.dot(x,y,10,sel?c:panel,c,1.8f);
            a.text(std::to_wstring(n+1),x-10,y-11,20,21,12,sel?back:c,true);
            zone(Node,n,x-13,y-13,26,26);
        }
    }

    void dial(Art a,float x,float y,float radius,int id,Color tint) {
        float ang=float(v[id])*270;
        Pen base(edge,radius*.17f), arc(tint,radius*.17f);
        for (auto* p:{&base,&arc}) p->SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        RectF ring(x-radius,y-radius,2*radius,2*radius);
        a.g.DrawArc(&base,ring,135,270);
        float start=specs[id].low<0 && specs[id].high>0 ? float(specs[id].norm(0))*270:0;
        if (std::abs(ang-start)>.1f) a.g.DrawArc(&arc,ring,135+start,ang-start);
        a.dot(x,y,.74f*radius,field,Color(63,75,91));
        float dx=float(std::cos((ang+135)*pi/180)),dy=float(std::sin((ang+135)*pi/180));
        a.line(x+.29f*radius*dx,y+.29f*radius*dy,x+.65f*radius*dx,y+.65f*radius*dy,white,2.2f);
    }
    void knob(Art a,float x,int id,const Str& name,Color tint) {
        dial(a,x,566,21,id,tint);
        a.text(name,x-37,519,74,20,12,dim,true);
        a.text(readout(id),x-39,588,78,23,12,tint,true);
        zone(Dial,id,x-31,518,62,95);
    }
    void modes(Art a,int id,float x,float w,Color c) {
        int count=specs[id].steps()+1;
        float cell=w/count;
        for (int i=0;i<count;++i) {
            bool chosen=plain(id,v[id])==i;
            float u=x+cell*i;
            a.box(u,487,cell-3,26,chosen?fade(c,30):field,chosen?fade(c,120):field,7);
            a.text(wide(specs[id].options[i]),u,487,cell-3,26,11.5f,chosen?c:dim,true);
            zone(Select,id,u,487,cell,26,i);
        }
    }
    void controls(Art a) {
        auto group=[&](float x,float w,const Str& name,int id,Color c) {
            a.box(x,474,w,170,panel,edge,16);
            if (id>=0) {
                a.power(x+20,500,v[id]>=.5?c:muted);
                zone(Toggle,id,x+3,480,34,40);
            }
            a.text(name,x+(id>=0?34:13),483,w-36,33,14,white,true,false);
        };
        group(20,175,L"",-1,ice);
        for (int i=0;i<2;++i) {
            float x=65+85*i;
            int id=hpSlope+2*i;
            a.power(x-26,529,v[hpOn+i]>=.5?ice:muted);
            a.box(x-10,518,47,22,field,edge,7);
            a.text(readout(id)+L" ▾",x-10,518,47,22,12,ice,true);
            knob(a,x,id-1,L"",ice);
            zone(Toggle,hpOn+i,x-42,516,31,26);
            zone(Menu,id,x-10,516,48,26);
            a.text(i?L"Low-pass":L"High-pass",x-43,487,86,26,12,dim,true);
        }
        a.text(L"SLOPE   /   dB PER OCTAVE",20,617,175,20,10,dim,true);
        group(206,262,L"Drive",driveOn,gold);
        modes(a,character,306,155,gold);
        knob(a,252,amount,L"Drive",gold);
        knob(a,337,mix,L"Mix",gold);
        knob(a,422,makeup,L"Trim",gold);
        group(479,383,L"Compressor",compOn,ice);
        a.text(L"STEREO LINK",737,488,120,24,10,dim,true);
        const wchar_t* labels[]={L"Thresh",L"Ratio",L"Attack",L"Release",L"Knee"};
        for (int i=0;i<5;++i) knob(a,513+63*i,threshold+i,labels[i],ice);
        knob(a,828,compMakeup,L"Makeup",ice);
        group(873,186,L"Clip",clipOn,salmon);
        modes(a,shape,950,101,salmon);
        knob(a,920,ceiling,L"Thresh",salmon);
        knob(a,1011,output,L"Output",salmon);
    }
    void paintControls(Art a)
    {
        zones.clear();
        header(a);
        flow(a);
        equalizer(a);
        controls(a);
        {
            Str tip=L"Drag stages to reorder    ·    Click to add a band    ·    Hold Ctrl or scroll for Q    ·    Shift  fine    ·    Alt  axis lock    ·    Right-click a band to remove";
            if (v[bypass]>=.5) tip=L"Bypassed    ·    The original signal is passing through with latency compensation.";
            else if (typing>=0) tip=L"Enter a value, then press Enter to apply or Esc to cancel. Use k for kilohertz.";
            else if (drag.action==Slot) tip=L"Release to place the stage in the highlighted position.";
            else if (drag.action==Dial) tip=wide(specs[drag.id].title)+L"    ·    Shift for precision    ·    Ctrl-click to reset    ·    Double-click to type";
            a.text(tip,20,650,922,24,11.7f,dim,false,false);
            a.text(L"DundaStrip   0.2.3",945,650,116,24,11,muted,true);
        }
    }
    void draw(HDC dc)
    {
        RECT rc{};
        GetClientRect(window,&rc);
        int w=rc.right,h=rc.bottom;
        if (w<=0 || h<=0) return;
        if (!layer || layer->GetWidth()!=unsigned(w) || layer->GetHeight()!=unsigned(h)) {
            layer=std::make_unique<Bitmap>(w,h,PixelFormat32bppPARGB);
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
            dirty=false;
        }
        Bitmap bmp(w,h,PixelFormat32bppPARGB);
        {
            Graphics g(&bmp);
            g.Clear(Color(16,22,30));
            configure(g);
            spectrumPlot({g});
            g.ResetTransform();
            g.DrawImage(layer.get(),0,0,w,h);
            g.ScaleTransform(sx(),sy());
            meters({g});
        }
        Graphics target(dc);
        target.DrawImage(&bmp,0,0,w,h);
    }

    std::unique_ptr<Bitmap> layer;
    bool dirty=true;
    IPtr<Controller> controller;
    HMODULE instance=nullptr;
    HWND window=nullptr;
    ULONG_PTR graphicsToken=0;
    int scope=scopeOut;
    Spectrum trace{};
    double lightDb=0,holdUntil=0;
    bool justPlaced=false;
    PeakDisplay inMeter,outMeter;
    double driveMeter=0,compMeter=0,clipMeter=0,rate=48000;
    Values v{};
    std::vector<Hit> zones;
    Hit drag{};
    Route route{};
    int dest=0,side=0,selected=2,first=-1,second=-1,gesture1=-1,gesture2=-1;
    int typing=-1,axis=0;
    bool alt=false,ctrlDrag=false;
    float lastX=0,lastY=0,anchorX=0,anchorY=0;
    Str typed;
};
} // namespace

IPlugView* PLUGIN_API Controller::createView(FIDString type)
{
    return type && std::strcmp(type, ViewType::kEditor) == 0 ? new Editor(this) : nullptr;
}

} // namespace dundastrip
