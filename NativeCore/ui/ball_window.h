#pragma once
#include "overlay_host.h"
#include "raster_icon.h"
#include "../input/wheel_gamepad.h"
#include "../input/ball_gesture.h"
#include "../input/ball_motion.h"
#include "../input/outside_watch.h"
#include "../input/app_identity.h"
#include "../input/foreground_monitor.h"
#include "../app/material_config.h"
#include "../render/render_host.h"
#include <shellscalingapi.h>
#include <atomic>
namespace touchtoys::ui {
class BallWindow {
    input::BallConfig config_;
    input::BallGesture gesture_;
    OverlayHost host_;
    double scale_=1;
    RECT bounds_{};
    bool shapedWheel_{},watchArmed_{};
    std::shared_ptr<input::OutsideWatch> outside_;
    std::shared_ptr<const std::atomic_bool> profileAvailability_;
    std::vector<input::BallProfile> profiles_;
    int profile_=-1;
    HWND profileWindow_{};
    DWORD profilePid_{};
    uint64_t activity_{};
    input::BallShake shake_;
    input::BallMomentum momentum_;
    input::WheelGamepad gamepad_;
    std::array<RasterIcon,8> icons_;
    bool wheelResources_{};
    uint64_t wheelSession_{};
    std::optional<bool> externalConfirm_;
    bool sharedGamepadPolling_{},positionDirty_{};
    std::function<void()> wheelChanged_;
    std::function<void(POINT)> savePosition_;
    std::function<void(bool)> saveEnabled_;
    void PersistPosition(){
        if(positionDirty_&&!gesture_.Wheel()){
            positionDirty_=false;if(savePosition_)savePosition_(gesture_.Center());
        }
    }
    void RefreshWheelResources() {
        const bool open=gesture_.Wheel();
        if(open==wheelResources_) return;
        wheelResources_=open;gamepad_.Reset();if(open)++wheelSession_;else externalConfirm_.reset();
        for(size_t i=0;i<icons_.size();++i) icons_[i]=open && Actions()[i].enabled?RasterIcon::Load(Actions()[i].iconPath):RasterIcon{};
        if(wheelChanged_)wheelChanged_();
    }
    const RasterIcon& Icon(const input::BallBinding& action) const {return icons_[size_t(&action-Actions().data())];}
    bool normalEnabled_=true,suppressed_{};
    double DpiScale(POINT p) const {UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);return x/96.;}
    double opacity_=1;
    bool layered_{};
    const auto& Actions() const {return profile_>=0?profiles_[size_t(profile_)].actions:config_.actions;}
    bool ProfilesAvailable() const {return profileAvailability_ && profileAvailability_->load();}
    bool foregroundEventDriven_{};
    input::ForegroundSnapshot pendingForeground_;
    void RefreshProfile(bool gestureBoundary=false) {
        if(foregroundEventDriven_){
            if(gestureBoundary&&!input::ForegroundMatches(pendingForeground_))pendingForeground_=input::ReadForegroundSnapshot();
            ApplyForeground(pendingForeground_);
            // An unresolved or own foreground cannot activate a stale app-specific action.
            if(gestureBoundary&&profile_>=0&&!pendingForeground_.External()&&gesture_.Idle()){
                profile_=-1;profileWindow_=nullptr;profilePid_=0;Layout();
            }
            return;
        }
        if(profile_>=0&&!ProfilesAvailable()){gesture_.Cancel();profile_=-1;profileWindow_=nullptr;Layout();}
        if(!gesture_.Idle()||profiles_.empty()||!ProfilesAvailable())return;
        auto h=GetForegroundWindow();DWORD pid{};
        if(!h||!GetWindowThreadProcessId(h,&pid)||pid==GetCurrentProcessId()||input::SameForeground(h,pid,profileWindow_,profilePid_))return;
        ApplyForeground(input::ReadForegroundSnapshot());
    }
    void ApplyForeground(const input::ForegroundSnapshot& snapshot) {
        if(profile_>=0 && !ProfilesAvailable()) {gesture_.Cancel();profile_=-1;profileWindow_=nullptr;Layout();}
        if(!gesture_.Idle() || profiles_.empty() || !ProfilesAvailable()) return;
        const auto window=snapshot.window;const auto pid=snapshot.pid;
        if(!snapshot.External()) return;
        if(window==profileWindow_ && pid==profilePid_) return;
        profileWindow_=window;profilePid_=pid;
        profile_=input::SelectProfile(profiles_,snapshot.identities,true);Layout();
    }
    void WakeInput(){activity_=GetTickCount64();}
    std::optional<uint64_t> NextTick(uint64_t now)const{
        if(suppressed_)return {};
        const bool wheel=gesture_.Wheel();
        auto due=wheel?(opacity_!=1?std::optional<uint64_t>(now+OverlayAnimationMs):std::nullopt):
            OverlayOpacityDeadline(now,activity_,uint64_t(std::ceil(std::clamp(config_.idleMs,0.,3600000.))),
                !gesture_.Idle()||momentum_.Active(),opacity_,config_.opacity,config_.idleOpacity);
        if(auto next=gesture_.NextDeadline())OverlayEarlier(due,*next);
        if(gesture_.Idle()&&momentum_.Active())OverlayEarlier(due,now+OverlayAnimationMs);
        if(wheel&&!sharedGamepadPolling_&&!gesture_.Pressed()&&wheelResources_)OverlayEarlier(due,now+OverlayAnimationMs);
        // A failed cross-thread PostMessage still leaves a pending bit for the safety watchdog.
        if(wheel&&outside_&&outside_->Pending())OverlayEarlier(due,now);
        if(profile_>=0&&!ProfilesAvailable())OverlayEarlier(due,now);
        if(gesture_.Idle()&&!profiles_.empty()&&ProfilesAvailable()){
            if(!foregroundEventDriven_)OverlayEarlier(due,now+OverlayAnimationMs);
            else if(pendingForeground_.External()&&!input::SameForeground(pendingForeground_.window,pendingForeground_.pid,profileWindow_,profilePid_))
                OverlayEarlier(due,now);
        }
        return due;
    }
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    bool attached_{},glassFailed_{};
    HMONITOR surfaceMonitor_{};
    std::function<void()> wake_;
    void DetachGlass() noexcept {
        if(attached_ && render_) render_->Detach(host_.Window());
        attached_=false;
    }
    std::function<void(const input::BallBinding&,POINT,bool)> dispatch_;
    RECT MonitorArea(POINT p) {
        const auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        if(!GetMonitorInfoW(monitor,&mi)) return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
        return mi.rcMonitor;
    }
    double Scale(POINT p) const {
        UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);
        return x/96.*config_.size/58.;
    }
    void Constrain() {
        auto p=gesture_.Center();scale_=Scale(p);
        gesture_.Position(input::BallConstrain(p,MonitorArea(p),scale_),scale_);
    }
    void Fire(int slot) {
        if(slot<0 || slot>=13) return;
        if(profile_>=0){
            DWORD pid{};auto current=GetForegroundWindow();
            if(!ProfilesAvailable()||!current||!GetWindowThreadProcessId(current,&pid)||!input::SameForeground(current,pid,profileWindow_,profilePid_)){gesture_.Cancel();return;}
        }
        const auto& a=Actions()[slot];
        if(!a.enabled) return;
        if(a.command==L"Move") gesture_.EnterMove();
        else if(a.command==L"Wheel") gesture_.OpenWheel(MonitorArea(gesture_.Center()));
        else if(dispatch_) dispatch_(a,gesture_.Center(),profile_>=0);
    }
    void Layout() {
        if(!host_.Window()) return;
        RefreshWheelResources();
        const bool wheel=gesture_.Wheel();
        if(!normalEnabled_ && !wheel && IsWindowVisible(host_.Window())) {
            Hide();return;
        }
        scale_=Scale(gesture_.Center());gesture_.Position(gesture_.Center(),scale_);
        const int radius=std::max(1,int(std::ceil((wheel?110:29)*scale_)));
        const auto p=gesture_.Center();
        RECT next{p.x-radius,p.y-radius,p.x+radius,p.y+radius};
        const int d=radius*2;
        if(!EqualRect(&bounds_,&next) || shapedWheel_!=wheel) {
            const bool resize=next.right-next.left!=bounds_.right-bounds_.left || next.bottom-next.top!=bounds_.bottom-bounds_.top;
            SetWindowPos(host_.Window(),HWND_TOPMOST,next.left,next.top,d,d,SWP_NOACTIVATE);
            if(resize || shapedWheel_!=wheel) {
                HRGN region=CreateEllipticRgn(0,0,d,d);
                if(region && !SetWindowRgn(host_.Window(),region,TRUE)) DeleteObject(region);
            }
            bounds_=next;shapedWheel_=wheel;
        }
        if(outside_) {
            if(wheel && IsWindowVisible(host_.Window())) {
                if(!watchArmed_) {outside_->Arm(bounds_);watchArmed_=true;}else outside_->Update(bounds_);
            } else if(watchArmed_) {outside_->Disarm();watchArmed_=false;}
        }
        if(render_ && glass_ && !glassFailed_ && IsWindowVisible(host_.Window())) {
            auto monitor=MonitorFromWindow(host_.Window(),MONITOR_DEFAULTTONEAREST);
            if(attached_ && monitor!=surfaceMonitor_) DetachGlass();
            auto style=*glass_;
            style.radiusDip=256;style.insetDip=0;style.opacity=float(opacity_);
            if(!attached_) {
                if(layered_) {SetWindowLongPtrW(host_.Window(),GWL_EXSTYLE,GetWindowLongPtrW(host_.Window(),GWL_EXSTYLE)&~WS_EX_LAYERED);layered_=false;}
                attached_=render_->Attach(host_.Window(),style,[this](ID2D1DeviceContext2* dc){DrawGlass(dc);});
                surfaceMonitor_=monitor;
                if(!attached_) glassFailed_=true;
            }
            if(attached_) {render_->SetStyle(host_.Window(),style);render_->Invalidate(host_.Window());if(wake_) wake_();}
        }
        if(!attached_) {
            if(!layered_) {SetWindowLongPtrW(host_.Window(),GWL_EXSTYLE,GetWindowLongPtrW(host_.Window(),GWL_EXSTYLE)|WS_EX_LAYERED);layered_=true;}
            SetLayeredWindowAttributes(host_.Window(),0,BYTE(std::clamp(std::lround(opacity_*255),1L,255L)),LWA_ALPHA);
        }
        InvalidateRect(host_.Window(),nullptr,FALSE);
    }
    void DrawGlass(ID2D1DeviceContext2* dc) {
        if(!gesture_.Wheel()) return;
        const float radius=float(std::min(bounds_.right-bounds_.left,bounds_.bottom-bounds_.top))/2;
        winrt::com_ptr<ID2D1SolidColorBrush> brush;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(0x0078D4,.85f),brush.put()))) return;
        winrt::com_ptr<ID2D1Factory> factory;dc->GetFactory(factory.put());
        winrt::com_ptr<IDWriteFactory> textFactory;
        winrt::com_ptr<IDWriteTextFormat> format;
        if(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(textFactory.put())))) {
            if(SUCCEEDED(textFactory->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(11*scale_),L"",format.put()))) {
                format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        }
        auto drawAppearance=[&](const input::BallBinding& action,D2D1_POINT_2F p,float half,unsigned destination) {
            if(!action.enabled || !(action.appearance&destination) || !textFactory) return;
            const auto& raster=Icon(action);
            const bool hasIcon=raster.Valid() || !action.icon.empty();
            const auto& label=action.label;
            if(raster.Valid()) {
                winrt::com_ptr<ID2D1Bitmap> image;
                const auto props=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
                if(SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(raster.width,raster.height),raster.Data(),raster.width*4,props,image.put()))) {
                    const float extent=float(23*scale_),factor=extent/float(std::max(raster.width,raster.height));
                    const float w=raster.width*factor/2,h=raster.height*factor/2,y=p.y-(label.empty()?0:float(7*scale_));
                    dc->DrawBitmap(image.get(),D2D1::RectF(p.x-w,y-h,p.x+w,y+h),1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            } else if(hasIcon) {
                winrt::com_ptr<IDWriteTextFormat> iconFormat;
                if(SUCCEEDED(textFactory->CreateTextFormat(action.iconFont.c_str(),nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                    DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(23*scale_),L"",iconFormat.put()))) {
                    iconFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    iconFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    const float y=p.y-(label.empty()?0:float(7*scale_));
                    brush->SetColor(D2D1::ColorF(0xffffff));
                    dc->DrawTextW(action.icon.c_str(),UINT32(action.icon.size()),iconFormat.get(),
                        D2D1::RectF(p.x-half,y-half,p.x+half,y+half),brush.get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
            if(format && !label.empty()) {
                const float y=p.y+(hasIcon?float(12*scale_):0);
                brush->SetColor(D2D1::ColorF(action.color,float(action.textOpacity)));
                dc->DrawTextW(label.c_str(),UINT32(label.size()),format.get(),
                    D2D1::RectF(p.x-half,y-float(8*scale_),p.x+half,y+float(8*scale_)),brush.get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        };
        for(int i=0;i<8;++i) {
            brush->SetColor(i==gesture_.Selected()?D2D1::ColorF(0x0078D4,.85f):D2D1::ColorF(0x404650,.55f));
            const double from=(-112.5+i*45+1)*std::numbers::pi/180;
            const double to=from+43*std::numbers::pi/180;
            auto point=[&](double a,float r){return D2D1::Point2F(radius+r*float(std::cos(a)),radius+r*float(std::sin(a)));};
            winrt::com_ptr<ID2D1PathGeometry> path;winrt::com_ptr<ID2D1GeometrySink> sink;
            if(factory && SUCCEEDED(factory->CreatePathGeometry(path.put())) && SUCCEEDED(path->Open(sink.put()))) {
                sink->BeginFigure(point(from,radius*.98f),D2D1_FIGURE_BEGIN_FILLED);
                for(int j=1;j<=12;++j) sink->AddLine(point(from+(to-from)*j/12,radius*.98f));
                for(int j=12;j>=0;--j) sink->AddLine(point(from+(to-from)*j/12,radius*.45f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                if(SUCCEEDED(sink->Close())) dc->FillGeometry(path.get(),brush.get());
            }
            drawAppearance(Actions()[i],point((-90+i*45)*std::numbers::pi/180,radius*.72f),radius*.24f,1);
        }
        brush->SetColor(D2D1::ColorF(0x2a2f38,.45f));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(radius,radius),float(29*scale_),float(29*scale_)),brush.get());
        if(gesture_.Selected()>=0) drawAppearance(Actions()[gesture_.Selected()],D2D1::Point2F(radius,radius),float(25*scale_),2);
    }
    void Draw(HDC dc,RECT r) {
        const int w=r.right,h=r.bottom;if(w<=0 || h<=0) return;
        HDC mem=CreateCompatibleDC(dc);HBITMAP bitmap=CreateCompatibleBitmap(dc,w,h);
        if(!mem || !bitmap) {if(bitmap) DeleteObject(bitmap);if(mem) DeleteDC(mem);return;}
        const auto oldBitmap=SelectObject(mem,bitmap);
        FillRect(mem,&r,GetSysColorBrush(COLOR_WINDOW));
        SetBkMode(mem,TRANSPARENT);SetTextColor(mem,RGB(255,255,255));
        const int radius=w/2,center=w/2;
        auto fill=[&](COLORREF color,const POINT* points,int count) {
            HBRUSH b=CreateSolidBrush(color);auto old=SelectObject(mem,b);auto pen=SelectObject(mem,GetStockObject(NULL_PEN));
            Polygon(mem,points,count);SelectObject(mem,pen);SelectObject(mem,old);DeleteObject(b);
        };
        auto drawAppearance=[&](const input::BallBinding& action,int x,int y,int half,unsigned destination) {
            if(!action.enabled || !(action.appearance&destination)) return;
            auto draw=[&](const std::wstring& value,const wchar_t* family,int size,int at,COLORREF color) {
                if(value.empty()) return;
                HFONT font=CreateFontW(-std::max(1,int(size*scale_)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,family);
                if(!font) return;
                auto oldFont=SelectObject(mem,font);SetTextColor(mem,color);
                RECT rect{x-half,at-int(size*scale_),x+half,at+int(size*scale_)};
                DrawTextW(mem,value.c_str(),-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
                SelectObject(mem,oldFont);DeleteObject(font);
            };
            const auto& raster=Icon(action);
            const bool icon=raster.Valid() || !action.icon.empty();
            if(raster.Valid()) raster.DrawGdi(mem,x,y-(action.label.empty()?0:int(7*scale_)),int(23*scale_));
            else if(icon) draw(action.icon,action.iconFont.c_str(),23,y-(action.label.empty()?0:int(7*scale_)),RGB(255,255,255));
            auto blend=[&](unsigned c){return BYTE(std::lround(c*action.textOpacity+76*(1-action.textOpacity)));};
            draw(action.label,L"Segoe UI",10,y+(icon?int(12*scale_):0),RGB(blend((action.color>>16)&255),blend((action.color>>8)&255),blend(action.color&255)));
        };
        if(gesture_.Wheel()) {
            for(int i=0;i<8;++i) {
                std::array<POINT,26> pts{};
                const double from=(-112.5+i*45+1)*std::numbers::pi/180;
                const double to=from+43*std::numbers::pi/180;
                for(int j=0;j<13;++j) {
                    const auto a=from+(to-from)*j/12.;
                    pts[j]={center+LONG(std::lround(radius*.98*std::cos(a))),center+LONG(std::lround(radius*.98*std::sin(a)))};
                    pts[25-j]={center+LONG(std::lround(radius*.45*std::cos(a))),center+LONG(std::lround(radius*.45*std::sin(a)))};
                }
                fill(i==gesture_.Selected()?RGB(0,120,212):RGB(76,81,89),pts.data(),int(pts.size()));
                const double theta=(-90+i*45)*std::numbers::pi/180;
                const int x=center+int(radius*.72*std::cos(theta)),y=center+int(radius*.72*std::sin(theta));
                drawAppearance(Actions()[i],x,y,radius/4,1);
            }
        }
        const int ball=std::max(1,int(std::lround(29*scale_)));
        HBRUSH b=CreateSolidBrush(RGB(42,47,56));auto old=SelectObject(mem,b);
        auto pen=SelectObject(mem,GetStockObject(NULL_PEN));
        Ellipse(mem,center-ball,center-ball,center+ball,center+ball);
        SelectObject(mem,pen);SelectObject(mem,old);DeleteObject(b);
        if(gesture_.Wheel() && gesture_.Selected()>=0) drawAppearance(Actions()[gesture_.Selected()],center,center,ball,2);
        BitBlt(dc,0,0,w,h,mem,0,0,SRCCOPY);
        SelectObject(mem,oldBitmap);DeleteObject(bitmap);DeleteDC(mem);
    }
public:
    BallWindow() {
        host_.Down=[this](POINT p,uint64_t now){if(outside_ && outside_->Consume()) {gesture_.Cancel();Layout();return false;}PersistPosition();RefreshProfile(true);WakeInput();momentum_.Reset(p,now);shake_.Reset(p.x/DpiScale(p),p.y/DpiScale(p),now);bool ok=gesture_.Down(p,now,[this](int i){Fire(i);});if(ok)gamepad_.Reset();Layout();return ok;};
        host_.Move=[this](POINT p){
            WakeInput();gesture_.Move(p,[this](int i){Fire(i);});
            if(gesture_.Moving()) {
                const auto now=GetTickCount64();const double dpi=DpiScale(p);
                if(config_.shakeToClose && shake_.Add(p.x/dpi,p.y/dpi,now)) {normalEnabled_=false;positionDirty_=false;if(saveEnabled_)saveEnabled_(false);Hide();return;}
                momentum_.Sample(p,now);Constrain();positionDirty_=true;
            }
            Layout();
        };
        host_.Up=[this](POINT p,uint64_t now){
            WakeInput();const bool dragged=gesture_.Moving();gesture_.Up(p,now,GetDoubleClickTime(),[this](int i){Fire(i);});
            if(dragged) {positionDirty_=true;momentum_.Sample(p,now);momentum_.Release(now,scale_);}
            if(!gesture_.Wheel()) Constrain();if(!momentum_.Active())PersistPosition();Layout();
        };
        host_.Cancelled=[this]{positionDirty_=false;gesture_.Cancel();momentum_.Reset(gesture_.Center(),GetTickCount64());Layout();};
        host_.TwoBegin=[this]{WakeInput();gesture_.Cancel();momentum_.Reset(gesture_.Center(),GetTickCount64());Layout();};
        host_.TwoMove=[this](LONG x,LONG y){WakeInput();auto p=gesture_.Center();p.x+=x;p.y+=y;gesture_.Position(p,Scale(p));Constrain();positionDirty_=true;Layout();};
        host_.TwoEnd=[this]{Constrain();PersistPosition();Layout();};
        host_.DisplayChanged=[this]{Constrain();Layout();};
        host_.Tick=[this](uint64_t now){
            ConsumeOutside();
            RefreshProfile();
            const auto oldWheel=gesture_.Wheel();const auto oldMove=gesture_.Moving();
            gesture_.Tick(now,[this](int i){Fire(i);});
            if(!sharedGamepadPolling_ && gesture_.Wheel() && !gesture_.Pressed() && wheelResources_) {
                const auto nav=gamepad_.Read(externalConfirm_.value_or(config_.confirmWithA));
                ApplyWheelNavigation(nav);

            } else if(gesture_.Pressed()) gamepad_.Reset();
            if(gesture_.Idle() && momentum_.Active()) {
                auto p=gesture_.Center();const auto delta=momentum_.Step(now);p.x+=delta.x;p.y+=delta.y;
                const auto bounded=input::BallConstrain(p,MonitorArea(p),Scale(p));
                gesture_.Position(bounded,Scale(bounded));scale_=Scale(bounded);
                if(bounded.x!=p.x || bounded.y!=p.y) momentum_.Reset(bounded,now);
                if(delta.x || delta.y) Layout();if(!momentum_.Active())PersistPosition();
            }
            const double target=gesture_.Wheel()?1:input::BallOpacity(config_,now,activity_,!gesture_.Idle() || momentum_.Active());
            const auto oldOpacity=opacity_;opacity_=std::abs(target-opacity_)<.002?target:opacity_+(target-opacity_)*.18;
            if(oldWheel!=gesture_.Wheel() || oldMove!=gesture_.Moving() || oldOpacity!=opacity_) Layout();
        };
        host_.TickDeadline=[this](uint64_t t){return NextTick(t);};
        host_.Paint=[this](HDC dc,RECT r){Draw(dc,r);};
    }
    ~BallWindow(){if(outside_){outside_->SetNotify(nullptr);outside_->Disarm();}DetachGlass();render_=nullptr;host_.Close();}
    void ConsumeOutside(){
        if(outside_&&outside_->Consume()&&gesture_.Wheel()){gesture_.Cancel();WakeInput();Layout();host_.WakeTick();}
    }
    void SetForegroundEventDriven(bool enabled){foregroundEventDriven_=enabled;host_.WakeTick();}
    void ForegroundChanged(const input::ForegroundSnapshot& snapshot){pendingForeground_=snapshot;ApplyForeground(pendingForeground_);host_.WakeTick();}
    void ConfigureInput(std::shared_ptr<input::OutsideWatch> outside,std::vector<input::BallProfile> profiles,std::shared_ptr<const std::atomic_bool> profileAvailability,HWND notify=nullptr) {
        outside_=std::move(outside);if(outside_)outside_->SetNotify(notify);profiles_=std::move(profiles);profileAvailability_=std::move(profileAvailability);
    }
    void ConfigureRender(render::RenderHost& render,std::optional<render::GlassStyle> glass,std::function<void()> wake) {
        render_=&render;glass_=glass;wake_=std::move(wake);
    }
    bool HandleRenderFailure(HWND window) {
        if(window!=host_.Window()) return false;
        DetachGlass();glassFailed_=true;Layout();return true;
    }
    bool Create(HINSTANCE instance,input::BallConfig config,std::function<void(const input::BallBinding&,POINT,bool)> dispatch,bool initiallySuppressed=false) {
        suppressed_=initiallySuppressed;
        config_=std::move(config);dispatch_=std::move(dispatch);gesture_.Configure(config_);
        normalEnabled_=config_.enabled;
        if(!host_.Create(instance,config_.mouse)) return false;
        SetWindowTextW(host_.Window(),L"TouchToys Native Ball");
        auto r=MonitorArea({0,0});POINT p=config_.position.value_or(POINT{(r.left+r.right)/2,(r.top+r.bottom)/2});
        gesture_.Position(p,Scale(p));Constrain();Layout();return suppressed_||!normalEnabled_ || Show();
    }
    void Hide(){host_.Hide();DetachGlass();}
    bool Visible() const {return host_.Window() && IsWindowVisible(host_.Window());}
    bool Show(){if(suppressed_ || (!normalEnabled_ && !gesture_.Wheel())) return false;WakeInput();if(!host_.Show()) return false;Layout();host_.WakeTick();return true;}
    void Suppress(bool value) {
        if(value==suppressed_) return;
        suppressed_=value;
        if(value) Hide();else if(normalEnabled_) Show();
    }
    void ConfigurePersistence(std::function<void(POINT)> position,std::function<void(bool)> enabled){
        savePosition_=std::move(position);saveEnabled_=std::move(enabled);
    }
    bool RequestedVisible()const noexcept{return normalEnabled_;}
    POINT PresentationCenter()const noexcept{return gesture_.Center();}
    const input::BallConfig& PresentationConfig()const noexcept{return config_;}
    double PresentationScale()const{return Scale(gesture_.Center());}
    RECT PresentationArea(){return MonitorArea(gesture_.Center());}
    bool SuspendPresentation(){
        Suppress(true);
        return host_.HiddenConfirmed()&&!gesture_.Pressed()&&!gesture_.Wheel()&&!wheelResources_&&!attached_;
    }
    void ToggleBall() {
        normalEnabled_=!normalEnabled_;if(saveEnabled_)saveEnabled_(normalEnabled_);if(!normalEnabled_) Hide();else if(!suppressed_) Show();
    }
    void ApplyWheelNavigation(input::WheelNavigation nav) {
        if(nav.cancel||nav.commit>=0){gesture_.Cancel();if(nav.commit>=0)Fire(nav.commit);Layout();host_.WakeTick();}
        else if(nav.direction>=0&&gesture_.Selected()!=nav.direction){gesture_.SelectWheel(nav.direction);Layout();}
    }
    void ConfigureWheelChanged(std::function<void()> callback){wheelChanged_=std::move(callback);}
    void SharedGamepadPolling(bool enabled) {sharedGamepadPolling_=enabled;gamepad_.Reset();host_.WakeTick();}
    void PreferWheelGamepad(size_t pad) {gamepad_.Prefer(pad);}
    void ReadWheelGamepad(const input::WheelPadSamples& samples,const input::WheelReserved& reserved){
        if(sharedGamepadPolling_&&WheelOpen()&&!gesture_.Pressed()&&wheelResources_)
            ApplyWheelNavigation(gamepad_.ReadSamples(samples,reserved,externalConfirm_.value_or(config_.confirmWithA)));
    }
    bool WheelOpen() const {return gesture_.Wheel()&&Visible();}
    uint64_t WheelSession() const noexcept {return wheelSession_;}
    void CloseExternalWheel(uint64_t session) {
        if(gesture_.Wheel()&&wheelSession_==session){gesture_.Cancel();Layout();host_.WakeTick();}
    }
    void ToggleExternalWheel(POINT origin,std::optional<bool> confirm={}) {
        if(suppressed_) return;
        if(gesture_.Wheel()) {gesture_.Cancel();Layout();host_.WakeTick();return;}
        RefreshProfile(true);host_.Cancel();
        const auto r=MonitorArea(origin);const POINT center{r.left+(r.right-r.left)/2,r.top+(r.bottom-r.top)/2};
        externalConfirm_=confirm;
        gesture_.OpenExternalWheel(center,Scale(center),r);
        if(!Show()) {gesture_.Cancel();Layout();host_.WakeTick();}
    }
    void ToggleWheel() {
        if(suppressed_)return;
        WakeInput();
        if(gesture_.Wheel()) gesture_.CloseWheel();else gesture_.OpenWheel(MonitorArea(gesture_.Center()));
        Layout();host_.WakeTick();
    }
};
}
