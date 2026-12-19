#pragma once
#include "overlay_host.h"
#include "../render/render_host.h"
#include "../input/mouse_stick.h"
#include "../input/ball_motion.h"
#include <shellscalingapi.h>
#include <atomic>
#include <memory>
namespace touchtoys::ui {
class MouseStickWindow {
    input::MouseStickConfig config_;
    input::MouseStick stick_;
    input::StickMotion motion_;
    input::BallShake shake_;
    OverlayHost host_;
    POINT position_{},gripStart_{},gripPosition_{};
    std::optional<UINT32> grip_;
    std::map<UINT32,bool> ignored_;
    double scale_=1;
    RECT bounds_{};
    bool right_{},held_{},suppressed_{},failed_{},layingOut_{};
    uint64_t lastTick_{};
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    std::function<void()> wake_;
    HMONITOR monitor_{};
    bool attached_{},glassFailed_{};
    void DetachGlass()noexcept{if(attached_&&render_)render_->Detach(host_.Window());attached_=false;monitor_=nullptr;}
    bool Layer(bool enable){
        auto hwnd=host_.Window();if(!hwnd)return false;
        SetLastError(ERROR_SUCCESS);const auto old=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        if(!old&&GetLastError()!=ERROR_SUCCESS)return false;
        const auto next=enable?old|LONG_PTR(WS_EX_LAYERED):old&~LONG_PTR(WS_EX_LAYERED);
        if(next!=old){SetLastError(ERROR_SUCCESS);if(!SetWindowLongPtrW(hwnd,GWL_EXSTYLE,next)&&GetLastError()!=ERROR_SUCCESS)return false;}
        return !enable||SetLayeredWindowAttributes(hwnd,0,BYTE(std::clamp(std::lround(config_.opacity*255),1L,255L)),LWA_ALPHA)!=FALSE;
    }
    void DrawGlass(ID2D1DeviceContext2* dc){
        const float s=float(Size()),g=float(Grip()),scale=float(scale_);
        const auto alpha=float(std::clamp(config_.opacity,0.,1.));
        winrt::com_ptr<ID2D1SolidColorBrush> brush;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(0xb9bec8,alpha),brush.put())))return;
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(s/2,g+s/2),(std::max)(0.f,s/2-1),(std::max)(0.f,s/2-1)),brush.get(),scale);
        dc->DrawLine(D2D1::Point2F(s/2-8*scale,g/2),D2D1::Point2F(s/2+8*scale,g/2),brush.get(),scale);
        if(right_){
            // Match the original right-button cue without changing its hit region.
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(s/2,g+s/2),(std::max)(0.f,s/2-5),(std::max)(0.f,s/2-5)),brush.get(),scale);
        }
        brush->SetColor(D2D1::ColorF(held_?0x0078d4:0xd2d7e1,alpha));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(s/2+float(stick_.DX())*s*.25f,g+s/2+float(stick_.DY())*s*.25f),s*.21f,s*.21f),brush.get());
    }
    void RefreshGlass(){
        if(!Visible()||suppressed_||failed_){DetachGlass();return;}
        auto hwnd=host_.Window();
        if(render_&&glass_&&!glassFailed_){
            auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
            if(attached_&&monitor!=monitor_)DetachGlass();
            auto style=*glass_;style.radiusDip=0;style.insetDip=0;style.opacity=float(config_.opacity);
            // The existing union window region clips the circular stick and grip.
            if(!attached_){if(Layer(false))attached_=render_->Attach(hwnd,style,[this](ID2D1DeviceContext2* dc){DrawGlass(dc);});monitor_=monitor;if(!attached_)glassFailed_=true;}
            if(attached_){render_->SetStyle(hwnd,style);render_->Invalidate(hwnd);if(wake_)wake_();return;}
        }
        if(!Layer(true)){failed_=true;Cancel();host_.Hide();return;}
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    std::shared_ptr<std::atomic_bool> permit_;
    using Output=std::function<bool(const input::PadEvent&,const input::BallBinding*,uint64_t,std::shared_ptr<const std::atomic_bool>)>;
    Output output_;
    std::function<void(POINT)> savePosition_;
    std::function<void(bool)> saveEnabled_;
    uint64_t Owner() const noexcept{return 0x5354494300000000ull|uint64_t(right_?2:1);}
    static RECT Work(POINT p) {
        MONITORINFO m{sizeof(m)};if(GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&m))return m.rcWork;
        return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    }
    static double Scale(POINT p){UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);return x/96.;}
    int Grip() const{return int(std::ceil(24*scale_));}
    int Size() const{return int(std::ceil(stick_.Size()*scale_));}
    bool Visible() const{return host_.Window()&&IsWindowVisible(host_.Window());}
    void Cancel() {
        if(permit_)permit_->store(false);
        held_=false;stick_.Reset();motion_.Reset();grip_.reset();ignored_.clear();lastTick_=0;
    }
    void Renew(){if(permit_)permit_->store(false);permit_=std::make_shared<std::atomic_bool>(true);}
    bool Send(input::PadEvent e,const input::BallBinding* b=nullptr) {
        if(!permit_||!permit_->load()||!Visible()||!output_) return false;
        if(!output_(e,b,Owner(),permit_)){failed_=true;Cancel();return false;}return true;
    }
    void Layout() {
        if(layingOut_||!host_.Window())return;
        layingOut_=true;
        scale_=Scale(position_);auto area=Work(position_);const int s=Size(),g=Grip();
        position_.x=std::clamp(position_.x,area.left,std::max(area.left,area.right-s));
        position_.y=std::clamp(position_.y,area.top+g,std::max(area.top+g,area.bottom-s));
        stick_.Geometry(position_.x/scale_+stick_.Size()/2,position_.y/scale_+stick_.Size()/2,stick_.Size());
        RECT r{position_.x,position_.y-g,position_.x+s,position_.y+s};
        if(!EqualRect(&r,&bounds_)) {
            bounds_=r;
            auto region=CreateEllipticRgn(0,g,s+1,s+g+1);
            auto grip=CreateRoundRectRgn(std::max(0,s/2-int(18*scale_)),0,std::min(s,s/2+int(18*scale_)),g+1,g,g);
            if(region&&grip){CombineRgn(region,region,grip,RGN_OR);if(!SetWindowRgn(host_.Window(),region,TRUE))DeleteObject(region);}
            else if(region)DeleteObject(region);
            if(grip)DeleteObject(grip);
            SetWindowPos(host_.Window(),HWND_TOPMOST,r.left,r.top,s,s+g,SWP_NOACTIVATE);
        }
        RefreshGlass();layingOut_=false;
    }
    void Draw(HDC dc,RECT r) {
        const auto s=Size(),g=Grip();
        auto bg=CreateSolidBrush(RGB(35,39,47));if(bg){FillRect(dc,&r,bg);DeleteObject(bg);}
        auto pen=CreatePen(PS_SOLID,std::max(1,int(scale_)),RGB(185,190,200));
        auto old=SelectObject(dc,pen);auto oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Ellipse(dc,1,g+1,s-1,g+s-1);
        MoveToEx(dc,s/2-int(8*scale_),g/2,nullptr);LineTo(dc,s/2+int(8*scale_),g/2);
        auto thumb=CreateSolidBrush(held_?RGB(0,120,212):RGB(210,215,225));
        if(thumb){SelectObject(dc,thumb);const int radius=int(s*.21),x=s/2+int(stick_.DX()*s*.25),y=g+s/2+int(stick_.DY()*s*.25);Ellipse(dc,x-radius,y-radius,x+radius,y+radius);SelectObject(dc,oldBrush);DeleteObject(thumb);}
        if(right_)Arc(dc,5,g+5,s-5,g+s-5,s/2,g,s/2,g+s);
        SelectObject(dc,oldBrush);SelectObject(dc,old);DeleteObject(pen);
    }
    void Point(UINT msg,UINT32 id,POINT p,uint64_t now) {
        using namespace input;
        if(!Visible()||suppressed_||failed_)return;
        if(ignored_.contains(id)){if(msg==WM_POINTERUP)ignored_.erase(id);return;}
        if(grip_ && *grip_!=id){if(msg==WM_POINTERDOWN)ignored_[id]=true;return;}
        if(msg==WM_POINTERDOWN && p.y<position_.y && PtInRect(&bounds_,p)) {
            if(!grip_) {
                // Stop active pointer motion and revoke its queued requests before editing.
                Cancel();Renew();grip_=id;gripStart_=p;gripPosition_=position_;shake_.Reset(p.x/scale_,p.y/scale_,now);
            }
            return;
        }
        if(grip_==id) {
            if(msg==WM_POINTERUPDATE&&config_.shake&&shake_.Add(p.x/scale_,p.y/scale_,now)){Enable(false,true);return;}
            position_={gripPosition_.x+p.x-gripStart_.x,gripPosition_.y+p.y-gripStart_.y};Layout();
            if(msg==WM_POINTERUP){grip_.reset();if(savePosition_&&(position_.x!=gripPosition_.x||position_.y!=gripPosition_.y))savePosition_(position_);}return;
        }
        const bool tap=stick_.Feed(msg,id,p.x/scale_,p.y/scale_,now);
        if(right_ && held_!=stick_.Moving()) {
            const bool next=stick_.Moving();
            if(!Send({next?PadEventKind::Down:PadEventKind::Up,0,0,0x202}))return;
            held_=next;
        }
        if(!stick_.Moving()){motion_.Reset();lastTick_=0;}
        position_={LONG(std::lround((stick_.X()-stick_.Size()/2)*scale_)),LONG(std::lround((stick_.Y()-stick_.Size()/2)*scale_))};
        Layout();if(tap&&PadConfig::Bound(&config_.tap))Send({PadEventKind::Gesture},&config_.tap);
    }
    void Tick(uint64_t now) {
        if(failed_){Enable(false,false);return;}
        if(!stick_.Moving()){lastTick_=0;return;}
        const auto elapsed=lastTick_?now-lastTick_:25;lastTick_=now;
        auto delta=motion_.Step(stick_.DX(),stick_.DY(),scale_,elapsed);
        if(delta.x||delta.y)Send({input::PadEventKind::Move,double(delta.x),double(delta.y)});
    }
    void Sync() {
        if(config_.enabled&&!suppressed_&&!failed_) {
            if(!Visible()){Layout();if(host_.Show()){Renew();RefreshGlass();}}
        }else{DetachGlass();Cancel();if(Visible())host_.Hide();}
    }
public:
    explicit MouseStickWindow(bool right):config_(right),right_(right){}
    ~MouseStickWindow(){DetachGlass();Cancel();host_.Close();}
    void ConfigureRender(render::RenderHost& host,std::optional<render::GlassStyle> style,std::function<void()> wake){render_=&host;glass_=style;wake_=std::move(wake);}
    bool HandleRenderFailure(HWND window){if(window!=host_.Window())return false;DetachGlass();glassFailed_=true;RefreshGlass();return true;}
    bool Create(HINSTANCE instance,input::MouseStickConfig config,Output output) {
        config_=std::move(config);output_=std::move(output);POINT p{};GetCursorPos(&p);auto area=Work(p);
        position_=config_.position.value_or(POINT{right_?area.left+40:area.right-160,area.bottom-220});
        scale_=Scale(position_);stick_.Geometry(position_.x/scale_+config_.size/2,position_.y/scale_+config_.size/2,config_.size);
        host_.RawPointer=[this](UINT m,UINT32 id,POINT p,uint64_t now){Point(m,id,p,now);};
        host_.RawActive=[this](UINT32 id){return grip_==id||stick_.Contains(id)||ignored_.contains(id);};
        host_.MousePass=[](POINT,DWORD){return true;};
        host_.Cancelled=[this]{Cancel();if(Visible()&&!suppressed_&&!failed_){Renew();RefreshGlass();}else DetachGlass();};
        host_.DisplayChanged=[this]{Layout();};host_.Tick=[this](uint64_t t){Tick(t);};host_.TickNeeded=[this]{return failed_||stick_.Moving();};host_.Paint=[this](HDC dc,RECT r){if(!attached_)Draw(dc,r);};
        if(!host_.Create(instance,false))return false;
        if(!Layer(true))return false;
        Layout();Sync();return true;
    }
    void ConfigurePersistence(std::function<void(POINT)> pos,std::function<void(bool)> flag){savePosition_=std::move(pos);saveEnabled_=std::move(flag);}
    void Enable(bool v,bool persist=true){const bool changed=config_.enabled!=v;config_.enabled=v;if(persist&&changed&&saveEnabled_)saveEnabled_(v);Sync();}
    void Suppress(bool v){if(v!=suppressed_){suppressed_=v;Sync();}}
};
}
