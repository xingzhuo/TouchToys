#pragma once
#include "overlay_host.h"
#include "../input/dial_state.h"
#include "../input/ball_motion.h"
#include "../input/app_identity.h"
#include "../input/foreground_monitor.h"
#include "../render/render_host.h"
#include <shellscalingapi.h>
#include <dwrite.h>
#include <atomic>
#include <set>
namespace touchtoys::ui {
class DialWindow {
    input::DialConfig config_,global_;
    input::DialState state_{config_};
    input::BallMomentum momentum_;
    input::BallShake shake_;
    input::TwoContactDrag two_;
    std::set<UINT32> contacts_;
    OverlayHost host_;
    std::vector<input::DialProfile> profiles_;
    std::shared_ptr<const std::atomic_bool> profileAvailability_;
    std::shared_ptr<std::atomic_bool> permit_;
    HWND target_{};DWORD pid_{};int profile_=-1;
    bool profilesAvailable_{},enabled_{},suppressed_{},closing_{},layout_{},attached_{},failed_{},layered_{},outputFailed_{},mouse_{},positionDirty_{};
    std::function<void(std::wstring_view,POINT)> persist_;
    void PersistPosition(){
        if(!positionDirty_)return;positionDirty_=false;Save();
        if(persist_&&TargetValid()&&!suppressed_&&config_.position)persist_(profile_<0?std::wstring_view{}:std::wstring_view(profiles_[size_t(profile_)].target),*config_.position);
    }
    RECT bounds_{};HMONITOR monitor_{};
    double scale_=1,opacity_=1,expansion_=1;
    uint64_t activity_{},soundAt_{};
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    std::function<void()> wake_;
    using Output=std::function<bool(const input::DialEvent&,const input::DialTool&,POINT,bool,HWND,DWORD,std::shared_ptr<const std::atomic_bool>)>;
    Output output_;
    bool ProfilesAvailable()const{return profileAvailability_&&profileAvailability_->load();}
    bool Visible()const{return host_.Window()&&IsWindowVisible(host_.Window());}
    bool TargetValid() const {
        DWORD p{};return target_&&GetForegroundWindow()==target_&&GetWindowThreadProcessId(target_,&p)&&p==pid_&&p!=GetCurrentProcessId()&&(profile_<0||ProfilesAvailable());
    }
    static double Scale(POINT p){UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);return x/96.;}
    static RECT Area(POINT p){MONITORINFO m{sizeof(m)};if(GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&m))return m.rcMonitor;return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};}
    void Revoke(){if(permit_)permit_->store(false);}
    void Renew(){Revoke();permit_=std::make_shared<std::atomic_bool>(true);}
    void Cancel(){positionDirty_=false;Revoke();state_.Cancel();two_.Reset();contacts_.clear();mouse_=false;momentum_.Reset(state_.Center(),GetTickCount64());}
    void Detach(){if(attached_&&render_)render_->Detach(host_.Window());attached_=false;}
    void Wake(){activity_=GetTickCount64();}
    void Event(input::DialEvent e){
        if(e.kind==input::DialEventKind::Changed)return;
        if(!TargetValid()||!permit_||!permit_->load()||e.tool<0||size_t(e.tool)>=config_.tools.size())return;
        if(!output_||!output_(e,config_.tools[size_t(e.tool)],state_.Center(),profile_>=0,target_,pid_,permit_)){outputFailed_=true;Revoke();return;}
        if(config_.sound&&e.kind!=input::DialEventKind::Tap){
            const auto now=GetTickCount64();if(now-soundAt_>=45){MessageBeep(MB_OK);soundAt_=now;}
        }
    }
    auto Emit(){return [this](input::DialEvent e){Event(e);};}
    void Bound(){
        auto p=state_.Center();scale_=Scale(p);auto r=Area(p);
        const LONG radius=LONG(std::ceil(config_.size*scale_*.5));
        if(r.right-r.left>=2*radius)p.x=std::clamp(p.x,r.left+radius,r.right-radius);
        else p.x=r.left+(r.right-r.left)/2;
        if(r.bottom-r.top>=2*radius)p.y=std::clamp(p.y,r.top+radius,r.bottom-radius);
        else p.y=r.top+(r.bottom-r.top)/2;
        state_.Geometry(p,scale_);
    }
    std::wstring Name() const {const int i=state_.Tool();return i>=0&&size_t(i)<config_.tools.size()?config_.tools[size_t(i)].name:L"";}
    void DrawGlass(ID2D1DeviceContext2* dc){
        const float side=float(bounds_.right-bounds_.left),c=side/2,base=float(config_.size*scale_*.5),inner=float(std::min(70*config_.size/164,32.)*scale_);
        winrt::com_ptr<ID2D1SolidColorBrush> b;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(config_.innerColor,float(.75*opacity_)),b.put())))return;
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c,c),inner,inner),b.get());
        b->SetColor(D2D1::ColorF(0xffffff,float(.6*opacity_)));
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c,c),base*.94f,base*.94f),b.get(),float(scale_));
        if(state_.Menu()||(state_.Pressed()&&!state_.Inner())){
            const double angle=(state_.RotationAngle()+180)*std::numbers::pi/180;
            const float r=state_.Menu()?c*.93f:base*.9f;
            b->SetColor(D2D1::ColorF(state_.Menu()?0x0078d4:0xffffff,float(opacity_)));
            dc->DrawLine(D2D1::Point2F(c+float(std::cos(angle))*(r-12*float(scale_)),c+float(std::sin(angle))*(r-12*float(scale_))),D2D1::Point2F(c+float(std::cos(angle))*r,c+float(std::sin(angle))*r),b.get(),float(3*scale_));
        }
        if(config_.moveOutline&&state_.Moving()&&state_.Inner()){b->SetColor(D2D1::ColorF(0x0078d4));dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(c,c),c-2,c-2),b.get(),float(3*scale_));}
        if(!config_.hint&&!state_.Menu())return;
        auto name=Name();winrt::com_ptr<IDWriteFactory> factory;winrt::com_ptr<IDWriteTextFormat> format;
        if(!name.empty()&&SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(factory.put())))&&
            SUCCEEDED(factory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(12*scale_),L"",format.put()))){
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            b->SetColor(D2D1::ColorF(0xffffff,float(opacity_)));
            dc->DrawTextW(name.c_str(),UINT32(name.size()),format.get(),D2D1::RectF(c-base*.8f,c-inner,c+base*.8f,c+inner),b.get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }
    void Draw(HDC dc,RECT r){
        auto fill=[&](unsigned color,int radius){auto brush=CreateSolidBrush(RGB((color>>16)&255,(color>>8)&255,color&255));if(!brush)return;auto old=SelectObject(dc,brush);auto pen=SelectObject(dc,GetStockObject(NULL_PEN));const int c=r.right/2;Ellipse(dc,c-radius,c-radius,c+radius,c+radius);SelectObject(dc,pen);SelectObject(dc,old);DeleteObject(brush);};
        const int c=r.right/2,base=int(config_.size*scale_*.5);
        fill(config_.outerColor,c);fill(config_.innerColor,int(std::min(70*config_.size/164,32.)*scale_));
        auto pen=CreatePen(PS_SOLID,std::max(1,int(scale_*2)),RGB(200,205,215));if(pen){auto old=SelectObject(dc,pen);auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));Ellipse(dc,c-base+3,c-base+3,c+base-3,c+base-3);
        if(state_.Menu()||(state_.Pressed()&&!state_.Inner())){const double a=(state_.RotationAngle()+180)*std::numbers::pi/180;const int radius=state_.Menu()?c-3:base-4;MoveToEx(dc,c+int(std::cos(a)*(radius-12*scale_)),c+int(std::sin(a)*(radius-12*scale_)),nullptr);LineTo(dc,c+int(std::cos(a)*radius),c+int(std::sin(a)*radius));}
        SelectObject(dc,brush);SelectObject(dc,old);DeleteObject(pen);}
        if(config_.hint||state_.Menu()){SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));auto name=Name();DrawTextW(dc,name.c_str(),-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);}
    }
    void Layer(bool value){if(layered_==value)return;auto old=GetWindowLongPtrW(host_.Window(),GWL_EXSTYLE);SetLastError(0);if(SetWindowLongPtrW(host_.Window(),GWL_EXSTYLE,value?old|WS_EX_LAYERED:old&~LONG_PTR(WS_EX_LAYERED))||!GetLastError())layered_=value;}
    void Layout(){
        if(layout_||!host_.Window())return;layout_=true;
        Bound();const auto p=state_.Center();const int r=std::max(1,int(std::ceil(config_.size*scale_*.5*expansion_)));
        RECT next{p.x-r,p.y-r,p.x+r,p.y+r};
        if(!EqualRect(&bounds_,&next)){bounds_=next;SetWindowPos(host_.Window(),HWND_TOPMOST,next.left,next.top,2*r,2*r,SWP_NOACTIVATE);auto region=CreateEllipticRgn(0,0,2*r,2*r);if(region&&!SetWindowRgn(host_.Window(),region,TRUE))DeleteObject(region);}
        if(Visible()&&render_&&glass_&&!failed_){
            auto monitor=MonitorFromWindow(host_.Window(),MONITOR_DEFAULTTONEAREST);if(attached_&&monitor!=monitor_)Detach();
            auto style=*glass_;style.insetDip=0;style.radiusDip=256;style.opacity=float(opacity_);
            if(!attached_){Layer(false);attached_=render_->Attach(host_.Window(),style,[this](ID2D1DeviceContext2* dc){DrawGlass(dc);});monitor_=monitor;if(!attached_)failed_=true;}
            if(attached_){render_->SetStyle(host_.Window(),style);render_->Invalidate(host_.Window());if(wake_)wake_();}
        }
        if(!attached_){Layer(true);if(layered_)SetLayeredWindowAttributes(host_.Window(),0,BYTE(std::clamp(std::lround(opacity_*255),1L,255L)),LWA_ALPHA);InvalidateRect(host_.Window(),nullptr,FALSE);}
        layout_=false;
    }
    bool Down(POINT p,uint64_t now){
        if(!TargetValid()||!Visible()||outputFailed_)return false;
        PersistPosition();Wake();momentum_.Reset(p,now);shake_.Reset(p.x/scale_,p.y/scale_,now);
        bool accepted=state_.Down(p,now,Emit());Layout();return accepted;
    }
    void Move(POINT p,uint64_t now){
        if(!TargetValid()){Cancel();return;}
        state_.Move(p,Emit());Wake();
        if(state_.Inner()&&state_.Moving()){if(config_.shake&&shake_.Add(p.x/scale_,p.y/scale_,now)){Enable(false);return;}momentum_.Sample(p,now);positionDirty_=true;}
        Layout();
    }
    void Up(uint64_t now){
        if(!TargetValid()){Cancel();return;}
        const bool drag=state_.Moving()&&state_.Inner();state_.Up(now,GetDoubleClickTime(),Emit());
        if(drag){positionDirty_=true;momentum_.Release(now,scale_);}Wake();Layout();if(!momentum_.Active())PersistPosition();
    }
    void Pointer(UINT msg,UINT32 id,POINT p,uint64_t now){
        if(mouse_||!TargetValid()||!Visible()||suppressed_||outputFailed_)return;
        if(msg==WM_POINTERDOWN && contacts_.empty() && !Down(p,now)) return;
        if(msg==WM_POINTERDOWN){if(contacts_.contains(id)||contacts_.size()>=256)return;contacts_.insert(id);}
        else if(!contacts_.contains(id))return;
        const bool up=msg==WM_POINTERUP;
        if(up)contacts_.erase(id);
        if(two_.Feed(id,p,msg==WM_POINTERDOWN,up,[this]{state_.BeginTwo();momentum_.Reset(state_.Center(),GetTickCount64());},
            [this](LONG x,LONG y){if(!TargetValid())return;auto c=state_.Center();c.x+=x;c.y+=y;state_.Geometry(c,scale_);positionDirty_=true;Wake();},
            [this]{state_.EndTwo();Layout();PersistPosition();})) {Layout();return;}
        if(up)Up(now);else if(msg==WM_POINTERUPDATE)Move(p,now);
    }
    std::optional<uint64_t> NextTick(uint64_t now)const noexcept{
        if(!enabled_||suppressed_)return {};
        if(outputFailed_)return now;
        // The periodic shared security watchdog still reevaluates this predicate.
        // Never keep pending actions or held contacts when the real target is lost.
        if(!TargetValid()){
            if((permit_&&permit_->load())||state_.Pressed()||state_.Menu()||
                momentum_.Active()||state_.NextDeadline(now)||!contacts_.empty()||mouse_)return now;
            return {};
        }
        auto due=OverlayOpacityDeadline(now,activity_,
            uint64_t(std::ceil(std::clamp(config_.idleMs,0.,10000.))),
            state_.Pressed()||state_.Menu()||momentum_.Active(),opacity_,config_.opacity,config_.idleOpacity);
        if(!permit_||!permit_->load())OverlayEarlier(due,now+OverlayAnimationMs);
        if(auto next=state_.NextDeadline(now))OverlayEarlier(due,*next);
        if(momentum_.Active()||expansion_!=(state_.Menu()?1.5:1.))
            OverlayEarlier(due,now+OverlayAnimationMs);
        return due;
    }
    void Tick(uint64_t now){
        if(outputFailed_){Enable(false);return;}
        if(!TargetValid()){
            if((permit_&&permit_->load())||state_.Pressed()||state_.Menu()||
                momentum_.Active()||state_.NextDeadline(now)||!contacts_.empty()||mouse_){
                Cancel();host_.Cancel();expansion_=1;Layout();
            }
            return;
        }
        if(!permit_||!permit_->load())Renew();

        const bool oldMenu=state_.Menu();const int oldTool=state_.Tool();
        state_.Tick(now,Emit());
        bool changed=oldMenu!=state_.Menu()||oldTool!=state_.Tool();
        if(!state_.Pressed()&&momentum_.Active()){auto p=state_.Center();auto d=momentum_.Step(now);p.x+=d.x;p.y+=d.y;state_.Geometry(p,scale_);Bound();auto b=state_.Center();if(b.x!=p.x||b.y!=p.y)momentum_.Reset(b,now);changed|=d.x||d.y;if(!momentum_.Active())PersistPosition();}
        const bool active=state_.Pressed()||state_.Menu()||momentum_.Active();
        const double target=active||now<activity_||double(now-activity_)<config_.idleMs?config_.opacity:config_.idleOpacity;
        const double alpha=std::abs(opacity_-target)<.003?target:opacity_+(target-opacity_)*.2;
        const double extent=state_.Menu()?1.5:1;
        const double zoom=std::abs(expansion_-extent)<.005?extent:expansion_+(extent-expansion_)*.25;
        changed|=alpha!=opacity_||zoom!=expansion_;opacity_=alpha;expansion_=zoom;
        if(changed)Layout();
    }
    void Sync(){
        if(enabled_&&!suppressed_&&!outputFailed_){
            if(!Visible()){Wake();opacity_=config_.opacity;expansion_=1;Layout();if(host_.Show()){Renew();Layout();host_.WakeTick();}}
        }else{Revoke();if(Visible())host_.Hide();Detach();Cancel();}
    }
    void Save(){auto& c=profile_<0?global_:profiles_[size_t(profile_)].options;auto p=state_.Center();const LONG r=LONG(config_.size*scale_*.5);c.position=POINT{p.x-r,p.y-r};config_.position=c.position;}
    void LoadPosition(POINT origin){scale_=Scale(origin);const LONG r=LONG(config_.size*scale_*.5);auto p=config_.position.value_or(POINT{origin.x-r,origin.y-r});state_.Geometry({p.x+r,p.y+r},scale_);Bound();}
public:
    ~DialWindow(){closing_=true;Cancel();Detach();host_.Close();}
    void ConfigureRender(render::RenderHost& render,std::optional<render::GlassStyle> glass,std::function<void()> wake){render_=&render;glass_=glass;wake_=std::move(wake);}
    bool Create(HINSTANCE instance,input::DialConfig config,std::vector<input::DialProfile> profiles,std::shared_ptr<const std::atomic_bool> profileAvailability,Output output){
        global_=std::move(config);config_=global_;profiles_=std::move(profiles);profileAvailability_=std::move(profileAvailability);output_=std::move(output);
        host_.RawPointer=[this](UINT msg,UINT32 id,POINT p,uint64_t t){Pointer(msg,id,p,t);};
        host_.RawActive=[this](UINT32 id){return contacts_.contains(id);};
        host_.MousePass=[this](POINT,DWORD){return !config_.mouse&&!mouse_;};
        host_.Down=[this](POINT p,uint64_t t){if(!config_.mouse||!contacts_.empty())return false;mouse_=Down(p,t);return mouse_;};
        host_.Move=[this](POINT p){if(mouse_)Move(p,GetTickCount64());};
        host_.Up=[this](POINT,uint64_t t){if(mouse_){mouse_=false;Up(t);}};
        host_.Cancelled=[this]{Cancel();if(!closing_&&!suppressed_&&Visible()&&TargetValid())Renew();};
        host_.DisplayChanged=[this]{if(!layout_)Layout();};
        host_.Tick=[this](uint64_t t){Tick(t);};host_.TickDeadline=[this](uint64_t t){return NextTick(t);};host_.Paint=[this](HDC dc,RECT r){Draw(dc,r);};
        if(!host_.Create(instance,false))return false;
        SetWindowTextW(host_.Window(),L"TouchToys Native Dial");
        POINT p{};GetCursorPos(&p);auto area=Area(p);LoadPosition({area.left+(area.right-area.left)/2,area.top+(area.bottom-area.top)/2});PollForeground();return true;
    }
    void PollForeground(){ApplyForeground(input::ReadForegroundSnapshot());}
    void ApplyForeground(const input::ForegroundSnapshot& snapshot){
        auto h=snapshot.window;auto pid=snapshot.pid;
        if(!snapshot.External()){
            if(permit_&&permit_->load()){Cancel();host_.Cancel();expansion_=1;if(Visible())Layout();}
            host_.WakeTick();return;
        }
        const bool profilesAvailable=ProfilesAvailable();
        if(h==target_&&pid==pid_&&profilesAvailable==profilesAvailable_){
            if(Visible()&&TargetValid()&&(!permit_||!permit_->load()))Renew();
            host_.WakeTick();return;
        }
        Cancel();host_.Cancel();Revoke();target_=h;pid_=pid;profilesAvailable_=profilesAvailable;
        const int next=input::SelectProfile(profiles_,snapshot.identities,profilesAvailable);
        if(next!=profile_){Save();profile_=next;config_=profile_<0?global_:profiles_[size_t(profile_)].options;state_.Select(0);auto p=state_.Center();LoadPosition(p);expansion_=1;}
        if(Visible()&&TargetValid()){Renew();Layout();}host_.WakeTick();
    }
    void ConfigurePersistence(std::function<void(std::wstring_view,POINT)> fn){persist_=std::move(fn);}
    void Enable(bool value){if(!value){PersistPosition();Save();}enabled_=value;Sync();}
    bool RequestedVisible()const noexcept{return enabled_;}
    bool Displayed()const{return Visible();}
    bool GlobalProfile()const noexcept{return profile_<0;}
    POINT PresentationCenter()const noexcept{return state_.Center();}
    bool PresentationMenu()const noexcept{return state_.Menu();}
    int PresentationTool()const noexcept{return state_.Tool();}
    const input::DialConfig& PresentationConfig()const noexcept{return config_;}
    double PresentationScale()const noexcept{return scale_;}
    RECT PresentationArea()const{return Area(state_.Center());}
    bool SuspendPresentation(){
        Suppress(true);
        return host_.HiddenConfirmed()&&!attached_&&!state_.Pressed()&&!state_.Menu()&&
            !state_.Moving()&&!momentum_.Active()&&contacts_.empty()&&!mouse_&&
            !(permit_&&permit_->load())&&!positionDirty_;
    }
    void Toggle(POINT origin){PollForeground();if(!enabled_){if(!TargetValid())return;if(!config_.position)LoadPosition(origin);Enable(true);}else Enable(false);}
    void Suppress(bool value){if(suppressed_!=value){suppressed_=value;Sync();}}
    bool HandleRenderFailure(HWND h){if(h!=host_.Window())return false;Detach();failed_=true;Layout();return true;}
};
}
