#pragma once
#include "overlay_host.h"
#include "../input/pad_router.h"
#include "../input/cursor_position.h"
#include "../input/ball_motion.h"
#include "../render/render_host.h"
#include <shellscalingapi.h>
#include <atomic>
namespace touchtoys::ui {
class TouchpadWindow {
    input::PadConfig config_;
    input::PadGestureState gesture_{config_};
    input::PadMiddleState middle_{config_};
    input::PadRouter router_;
    input::BallShake shake_;
    OverlayHost host_;
    POINT position_{},start_{},initial_{},savedCursor_{};
    bool savedCursorValid_{};
    input::DesktopGate cursorDesktop_;
    double scale_=1,initialW_{},initialH_{},moveX_{},moveY_{},wheelX_{},wheelY_{},middleSteps_{},opacity_=1;
    input::PadGesture middleDirection_=input::PadGesture::Tap;
    bool enabled_{},suppressed_{},attached_{},failed_{},layered_{},layingOut_{},mouseDrag_{},closing_{},outputFailed_{};
    uint64_t activity_{};
    RECT bounds_{};
    HMONITOR monitor_{};
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    std::function<void()> wake_;
    std::function<void(POINT,double,double)> saveGeometry_;
    std::function<void(bool)> saveEnabled_;
    void PersistGeometry(){if(saveGeometry_)saveGeometry_(position_,config_.width,config_.height);}
    std::shared_ptr<std::atomic_bool> permit_;
    std::function<bool(const input::PadEvent&,const input::BallBinding*,uint64_t,std::shared_ptr<const std::atomic_bool>)> output_;
    static constexpr uint64_t DragOwner=0x5041440100000000ull;
    static uint64_t ButtonOwner(UINT32 id){return 0x5041440200000000ull|id;}
    static double Scale(POINT p) {
        UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);return x/96.;
    }
    static RECT Work(POINT p) {
        MONITORINFO mi{sizeof(mi)};if(GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi)) return mi.rcWork;
        return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    }
    bool Visible() const {return host_.Window() && IsWindowVisible(host_.Window());}
    void WakeInput(){activity_=GetTickCount64();}
    bool Send(input::PadEvent e,const input::BallBinding* a=nullptr,uint64_t owner=DragOwner) {
        if(!permit_ || !permit_->load() || !output_ || !Visible()) return false;
        if(!output_(e,a,owner,permit_)) {outputFailed_=true;permit_->store(false);return false;}
        return true;
    }
    void Event(input::PadEvent e) {
        using namespace input;
        if(e.kind==PadEventKind::Move || e.kind==PadEventKind::Wheel) {
            auto& x=e.kind==PadEventKind::Move?moveX_:wheelX_;
            auto& y=e.kind==PadEventKind::Move?moveY_:wheelY_;
            const double factor=e.kind==PadEventKind::Move?scale_:1;
            x+=e.x*factor;y+=e.y*factor;
            const LONG dx=LONG(std::clamp(x,-32767.,32767.)),dy=LONG(std::clamp(y,-32767.,32767.));
            x-=dx;y-=dy;
            if(dx||dy) {e.x=dx;e.y=dy;Send(e);}
        } else if(e.kind==PadEventKind::Gesture) {
            if(auto a=config_.Find(e.fingers,e.gesture);PadConfig::Bound(a)) Send(e,a);
        } else if(e.kind==PadEventKind::Middle) {
            const auto& a=config_.middle[size_t(e.gesture)];
            if(!PadConfig::Bound(&a)) return;
            if(e.gesture==PadGesture::Up || e.gesture==PadGesture::Down) {
                const WORD key=e.gesture==PadGesture::Up?0x204:0x205;
                if(a.custom.kind==CustomKind::Shortcut && a.custom.keys.size()==1 && a.custom.keys[0]==key) {
                    Event({PadEventKind::Wheel,0,e.y*(key==0x204?3:-3)});return;
                }
                if(middleDirection_!=e.gesture) {middleDirection_=e.gesture;middleSteps_=0;}
                middleSteps_+=e.y;
                for(int n=0;n<16&&middleSteps_>=18;++n) {middleSteps_-=18;Send(e,&a);}
            } else Send(e,&a);
        } else Send(e);
    }
    auto Emit(){return [this](input::PadEvent e){Event(e);};}
    // Revocation also releases all source-owned buttons on the action worker.
    void Cancel(bool block=false) {
        if(permit_) permit_->store(false);
        RestoreCursor();
        gesture_.Reset([](input::PadEvent){});middle_.Reset();
        if(block) router_.Block();else router_.Reset();
        moveX_=moveY_=wheelX_=wheelY_=middleSteps_=0;mouseDrag_=false;
        if(!closing_ && !outputFailed_ && enabled_ && !suppressed_ && Visible()) permit_=std::make_shared<std::atomic_bool>(true);
    }
    void Detach() noexcept {if(attached_ && render_) render_->Detach(host_.Window());attached_=false;}
    void Layer(bool value) {
        if(layered_==value) return;
        const auto old=GetWindowLongPtrW(host_.Window(),GWL_EXSTYLE);
        SetLastError(ERROR_SUCCESS);
        if(SetWindowLongPtrW(host_.Window(),GWL_EXSTYLE,value?old|WS_EX_LAYERED:old&~LONG_PTR(WS_EX_LAYERED)) || GetLastError()==ERROR_SUCCESS) layered_=value;
    }
    void Layout() {
        if(layingOut_ || !host_.Window()) return;
        layingOut_=true;
        scale_=Scale(position_);const auto area=Work(position_);
        const int w=std::max(1,int(std::min(double(area.right-area.left),std::round(config_.width*scale_))));
        const int h=std::max(1,int(std::min(double(area.bottom-area.top),std::round(config_.height*scale_))));
        position_.x=std::clamp(position_.x,area.left,std::max(area.left,area.right-w));
        position_.y=std::clamp(position_.y,area.top,std::max(area.top,area.bottom-h));
        RECT next{position_.x,position_.y,position_.x+w,position_.y+h};
        if(!EqualRect(&next,&bounds_)) {
            bounds_=next;SetWindowPos(host_.Window(),HWND_TOPMOST,next.left,next.top,w,h,SWP_NOACTIVATE);
            auto region=CreateRoundRectRgn(0,0,w+1,h+1,int(24*scale_),int(24*scale_));
            if(region && !SetWindowRgn(host_.Window(),region,TRUE)) DeleteObject(region);
        }
        if(Visible() && render_ && glass_ && !failed_) {
            auto monitor=MonitorFromWindow(host_.Window(),MONITOR_DEFAULTTONEAREST);
            if(attached_ && monitor!=monitor_) Detach();
            auto style=*glass_;style.radiusDip=12;style.insetDip=0;style.opacity=float(opacity_);
            if(!attached_) {Layer(false);attached_=render_->Attach(host_.Window(),style,[this](ID2D1DeviceContext2* dc){DrawGlass(dc);});monitor_=monitor;if(!attached_) failed_=true;}
            if(attached_) {render_->SetStyle(host_.Window(),style);render_->Invalidate(host_.Window());if(wake_) wake_();}
        }
        if(!attached_) {
            Layer(true);if(layered_) SetLayeredWindowAttributes(host_.Window(),0,BYTE(std::clamp(std::lround(opacity_*255),1L,255L)),LWA_ALPHA);
            InvalidateRect(host_.Window(),nullptr,FALSE);
        }
        layingOut_=false;
    }
    // Cursor promotion can put the mouse on top of the pad; relocate only when
    // it is actually inside the pad, never if the user already moved outside.
    void SaveCursor(){
        if(!savedCursorValid_){savedCursorValid_=cursorDesktop_.CanInteract()&&GetCursorPos(&savedCursor_);input::RecordPadCursor(savedCursorValid_);}
    }
    void RestoreCursor(){
        if(!savedCursorValid_)return;
        savedCursorValid_=false;
        OutsideCursor(savedCursor_);
    }
    void OutsideCursor(std::optional<POINT> preferred={}) {
        auto inside=[&](POINT p){return PtInRect(&bounds_,p)!=FALSE;};
        auto target=[&](POINT)->std::optional<POINT>{
            if(preferred&&!inside(*preferred))return preferred;
            const RECT r=Work(position_);
            if(r.left>=r.right||r.top>=r.bottom)return {};
            POINT candidates[]={{bounds_.left-24,bounds_.top-24},{bounds_.right+24,bounds_.top-24},
                {bounds_.right+24,bounds_.bottom+24},{bounds_.left-24,bounds_.bottom+24}};
            for(auto q:candidates){
                q.x=std::clamp(q.x,r.left,r.right-1);q.y=std::clamp(q.y,r.top,r.bottom-1);
                if(!inside(q))return q;
            }
            return {};
        };
        input::RecordPadCursor(input::RelocatePadCursor([&]{return cursorDesktop_.CanInteract();},
            []()->std::optional<POINT>{POINT p{};return GetCursorPos(&p)?std::optional<POINT>{p}:std::nullopt;},
            inside,target,[](POINT p){return SetCursorPos(p.x,p.y)!=FALSE;}));
    }
    void GeometryMove(POINT p,bool resize) {
        if(resize) {
            config_.width=std::clamp(initialW_+(double(p.x)-start_.x)/scale_,180.,900.);
            config_.height=std::clamp(initialH_+(double(p.y)-start_.y)/scale_,140.,700.);
        } else {position_={initial_.x+p.x-start_.x,initial_.y+p.y-start_.y};}
        Layout();
    }
    void Point(UINT msg,UINT32 id,POINT p,uint64_t now) {
        using namespace input;
        if(!Visible() || suppressed_ || outputFailed_ || mouseDrag_) return;
        WakeInput();
        double x=(double(p.x)-position_.x)/scale_,y=(double(p.y)-position_.y)/scale_;
        if(msg==WM_POINTERDOWN) {
            if(router_.Active(id)) return;
            if(!router_.Busy()) {SaveCursor();if(savedCursorValid_)OutsideCursor();}
            if(!router_.Down(id,PadHit(config_,x,y))) {Cancel(true);return;}
            const auto role=router_.Role(id);
            if(role==PadRole::Handle||role==PadRole::Resize) {
                Cancel(true);router_.Reset();router_.Down(id,role);SaveCursor();if(savedCursorValid_)OutsideCursor();
                start_=p;initial_=position_;initialW_=config_.width;initialH_=config_.height;shake_.Reset(p.x/scale_,p.y/scale_,now);return;
            }
            if(role==PadRole::Left||role==PadRole::Right) Send({PadEventKind::Down,0,0,WORD(role==PadRole::Left?0x201:0x202)},nullptr,ButtonOwner(id));
            else if(role==PadRole::Middle) {middleDirection_=PadGesture::Tap;middleSteps_=0;middle_.Down(x,y,now,Emit());}
            else if(role==PadRole::Surface) gesture_.Feed(msg,id,p.x/scale_,p.y/scale_,now,Emit());
            return;
        }
        if(!router_.Active(id)) return;
        const auto role=router_.Role(id);const bool up=msg==WM_POINTERUP;
        if(role==PadRole::Handle||role==PadRole::Resize) {
            if(role==PadRole::Handle && !up && config_.shake && shake_.Add(p.x/scale_,p.y/scale_,now)) {Enable(false,true);return;}
            GeometryMove(p,role==PadRole::Resize);if(up)PersistGeometry();
        } else if(role==PadRole::Left||role==PadRole::Right) {
            if(up) Send({PadEventKind::Up,0,0,WORD(role==PadRole::Left?0x201:0x202)},nullptr,ButtonOwner(id));
        } else if(role==PadRole::Middle) {
            if(up) middle_.Up(x,y,now,Emit());else middle_.Move(x,y,Emit());
        } else if(role==PadRole::Surface) gesture_.Feed(msg,id,p.x/scale_,p.y/scale_,now,Emit());
        if(up) {router_.Up(id);if(!router_.Busy()) RestoreCursor();}
    }
    template<class Line> void Lines(Line line) const {
        using namespace input;
        PadLayout l(config_.width,config_.height,config_.placement,config_.middleWidth,config_.middleHeight);
        auto border=[&](PadRect r){line(r.x,r.y,r.x+r.w,r.y);line(r.x,r.y,r.x,r.y+r.h);line(r.x+r.w,r.y,r.x+r.w,r.y+r.h);line(r.x,r.y+r.h,r.x+r.w,r.y+r.h);};
        border(l.left);border(l.right);border(l.middle);
        const double mx=l.middle.x+l.middle.w/2,my=l.middle.y+l.middle.h/2;
        for(int i=-4;i<=4;i+=4) line(mx-5,my+i,mx+5,my+i);
        line(config_.width/2-24,15,config_.width/2+24,15);
        line(config_.width-20,config_.height-6,config_.width-6,config_.height-20);
        line(config_.width-13,config_.height-6,config_.width-6,config_.height-13);
    }
    void DrawGlass(ID2D1DeviceContext2* dc) {
        winrt::com_ptr<ID2D1SolidColorBrush> brush;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(0xffffff,float(.65*opacity_)),brush.put()))) return;
        Lines([&](double x,double y,double a,double b){dc->DrawLine(D2D1::Point2F(float(x*scale_),float(y*scale_)),D2D1::Point2F(float(a*scale_),float(b*scale_)),brush.get(),float(scale_));});
    }
    void Draw(HDC dc,RECT r) {
        auto fill=CreateSolidBrush(RGB(35,39,47));if(fill){FillRect(dc,&r,fill);DeleteObject(fill);}
        auto pen=CreatePen(PS_SOLID,std::max(1,int(scale_)),RGB(175,180,190));if(!pen)return;
        auto old=SelectObject(dc,pen);
        Lines([&](double x,double y,double a,double b){MoveToEx(dc,int(x*scale_),int(y*scale_),nullptr);LineTo(dc,int(a*scale_),int(b*scale_));});
        SelectObject(dc,old);DeleteObject(pen);
    }
    std::optional<uint64_t> NextTick(uint64_t now)const noexcept{
        if(outputFailed_)return now;
        if(!enabled_||suppressed_)return {};
        auto due=OverlayOpacityDeadline(now,activity_,2000,router_.Busy()||mouseDrag_,opacity_,config_.opacity,config_.idleOpacity);
        if(auto next=gesture_.NextDeadline())OverlayEarlier(due,*next);
        if(auto next=middle_.NextDeadline())OverlayEarlier(due,*next);
        return due;
    }
    void Tick(uint64_t now) {
        if(outputFailed_) {Enable(false);return;}
        gesture_.Tick(now,Emit());middle_.Tick(now,Emit());
        const double target=router_.Busy()||mouseDrag_||now<activity_||now-activity_<2000?config_.opacity:config_.idleOpacity;
        const double next=input::ArkEase(opacity_,target,.2);
        if(next!=opacity_) {opacity_=next;Layout();}
    }
    void Sync() {
        if(enabled_&&!suppressed_&&!outputFailed_) {
            if(!Visible()) {
                WakeInput();opacity_=config_.opacity;Layout();
                if(host_.Show()) {permit_=std::make_shared<std::atomic_bool>(true);Layout();}
            }
        } else {if(permit_) permit_->store(false);if(Visible()) host_.Hide();Detach();Cancel();}
    }
public:
    ~TouchpadWindow(){closing_=true;if(permit_)permit_->store(false);Detach();host_.Close();}
    void ConfigureRender(render::RenderHost& host,std::optional<render::GlassStyle> style,std::function<void()> wake){render_=&host;glass_=style;wake_=std::move(wake);}
    bool Create(HINSTANCE instance,input::PadConfig c,decltype(output_) output) {
        config_=std::move(c);enabled_=config_.enabled;opacity_=config_.opacity;output_=std::move(output);
        POINT cursor{};GetCursorPos(&cursor);const auto r=Work(cursor);const auto dpi=Scale(cursor);
        position_=config_.position.value_or(POINT{r.right-LONG(config_.width*dpi)-24,r.bottom-LONG(config_.height*dpi)-24});
        host_.RawPointer=[this](UINT msg,UINT32 id,POINT p,uint64_t t){Point(msg,id,p,t);};
        host_.RawActive=[this](UINT32 id){return router_.Active(id);};
        host_.MousePass=[this](POINT p,DWORD flags){return !mouseDrag_ && ((flags&LLMHF_INJECTED) || router_.Busy() || p.y>=position_.y+30*scale_);};
        host_.Down=[this](POINT p,uint64_t){if(router_.Busy()||mouseDrag_)return false;mouseDrag_=true;start_=p;initial_=position_;WakeInput();return true;};
        host_.Move=[this](POINT p){if(mouseDrag_){WakeInput();GeometryMove(p,false);}};
        host_.Up=[this](POINT p,uint64_t){if(mouseDrag_){GeometryMove(p,false);mouseDrag_=false;PersistGeometry();WakeInput();}};
        host_.Cancelled=[this]{Cancel();};host_.DisplayChanged=[this]{if(!layingOut_)Layout();};
        host_.Tick=[this](uint64_t t){Tick(t);};host_.TickDeadline=[this](uint64_t t){return NextTick(t);};host_.Paint=[this](HDC dc,RECT r){Draw(dc,r);};
        if(!host_.Create(instance,false)) return false;
        SetWindowTextW(host_.Window(),L"TouchToys Native Pad");Layout();Sync();return true;
    }
    void Suppress(bool value){if(value!=suppressed_){suppressed_=value;Sync();}}
    void ConfigurePersistence(std::function<void(POINT,double,double)> geometry,std::function<void(bool)> enabled){
        saveGeometry_=std::move(geometry);saveEnabled_=std::move(enabled);
    }
    void Enable(bool value,bool persist=false){const bool changed=enabled_!=value;enabled_=value;if(persist&&changed&&saveEnabled_)saveEnabled_(value);if(!value&&permit_)permit_->store(false);Sync();}
    bool RequestedVisible()const noexcept{return enabled_;}
    bool Displayed()const{return Visible();}
    bool PresentationIdle()const{return !router_.Busy()&&!mouseDrag_&&!gesture_.NextDeadline()&&!middle_.NextDeadline()&&!savedCursorValid_;}
    POINT PresentationPosition()const noexcept{return position_;}
    RECT PresentationArea()const{return Work(position_);}
    double PresentationScale()const noexcept{return scale_;}
    const input::PadConfig& PresentationConfig()const noexcept{return config_;}
    bool SuspendPresentation(){
        Suppress(true);
        return host_.HiddenConfirmed()&&PresentationIdle()&&!attached_;
    }
    void Toggle(){Enable(!enabled_,true);}
    bool HandleRenderFailure(HWND window){if(window!=host_.Window())return false;Detach();failed_=true;Layout();return true;}
};
}
