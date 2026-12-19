#pragma once
#include "../input/foreground_monitor.h"
#include "overlay_host.h"
#include "presentation_window_set.h"
#include "../app/gamepad_presentation_layout.h"
#include "../app/gamepad_edit_geometry.h"
#include "../render/render_host.h"
#include "../app/material_config.h"
#include "raster_icon.h"
#include "../input/gamepad_state.h"
#include "../input/ark_state.h"
#include <shellscalingapi.h>
#include <set>
#include <atomic>
namespace touchtoys::ui {
class GamepadWindow {
    using Shape=input::GamepadShape;
    struct Node {
        OverlayHost host;
        RECT rect{};
        double scale=1,alpha=1;
        int direction=-1;
        uint64_t activity{};
        std::set<UINT32> contacts;
        input::TwoContactDrag two;
        RasterIcon icon;
        bool shield{},selector{},shown{},glassAttached{},glassFailed{};
        HMONITOR glassMonitor{};
        POINT start{},initial{};
        double initialW{},initialH{};
        bool resizing{},geometryDirty{};
    };
    input::GamepadConfig config_;
    input::GamepadState state_;
    std::vector<std::unique_ptr<Node>> nodes_;
    std::shared_ptr<const std::atomic_bool> profileAvailability_;
    std::shared_ptr<std::atomic_bool> permit_;
    HINSTANCE instance_{};
    HWND target_{};DWORD pid_{};
    size_t active_{};
    bool profilesAvailable_{},suppressed_{},closing_{},failed_{},editing_{},nextLayout_{},refreshing_{},blocked_{};
    uint64_t lastPoll_{};bool foregroundEventDriven_{};
    bool presentationSuspended_{},presentationInvalid_{},presentationFault_{};
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    std::function<void()> renderWake_;
    // Small layouts only: never create dozens of swap chains for a large gamepad.
    void DetachGlass(Node& n)noexcept{if(n.glassAttached&&render_)render_->Detach(n.host.Window());n.glassAttached=false;n.glassMonitor=nullptr;}
    bool Layer(Node& n,bool enable){
        auto hwnd=n.host.Window();if(!hwnd)return false;
        SetLastError(ERROR_SUCCESS);const auto old=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        if(!old&&GetLastError()!=ERROR_SUCCESS)return false;
        const auto next=enable?old|LONG_PTR(WS_EX_LAYERED):old&~LONG_PTR(WS_EX_LAYERED);
        if(next!=old){SetLastError(ERROR_SUCCESS);if(!SetWindowLongPtrW(hwnd,GWL_EXSTYLE,next)&&GetLastError()!=ERROR_SUCCESS)return false;}
        return !enable||SetLayeredWindowAttributes(hwnd,0,n.shield?BYTE(editing_?55:1):BYTE(std::clamp(std::lround(n.alpha*255),1L,255L)),LWA_ALPHA)!=FALSE;
    }
    bool GlassEligible(const Node& n)const noexcept{return render_&&glass_&&!closing_&&!editing_&&!suppressed_&&!failed_&&!n.glassFailed&&n.shown&&app::GamepadGlassAllowed(ControlCount(),config_.showSelector,n.shield,editing_);}
    void RefreshVisual(size_t i){
        if(i>=nodes_.size())return;auto& n=*nodes_[i];auto hwnd=n.host.Window();if(!hwnd)return;
        if(presentationSuspended_){DetachGlass(n);return;}
        if(!GlassEligible(n)||!IsWindowVisible(hwnd)){DetachGlass(n);}
        else {
            auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
            if(n.glassAttached&&monitor!=n.glassMonitor)DetachGlass(n);
            auto style=*glass_;const auto& c=Control(i);
            style.radiusDip=c.shape==Shape::Circle||c.shape==Shape::Stick?256.f:c.shape==Shape::DPad?0.f:float(c.radius);
            style.insetDip=0;style.opacity=float(n.alpha);
            if(!n.glassAttached){if(Layer(n,false))n.glassAttached=render_->Attach(hwnd,style,[this,i](ID2D1DeviceContext2* dc){if(i<nodes_.size()&&!closing_)DrawGlass(i,dc);});n.glassMonitor=monitor;if(!n.glassAttached)n.glassFailed=true;}
            if(n.glassAttached){render_->SetStyle(hwnd,style);render_->Invalidate(hwnd);if(renderWake_)renderWake_();return;}
        }
        if(!Layer(n,true)){failed_=true;Revoke();Wake();return;}
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    using Output=std::function<bool(const input::GamepadEvent&,const input::BallBinding*,POINT,bool,HWND,DWORD,std::shared_ptr<const std::atomic_bool>)>;
    Output output_;
    using Language=std::function<bool(HWND,DWORD,std::shared_ptr<const std::atomic_bool>)>;
    Language language_;
    std::function<bool()> wake_;
    void Wake(){
        if(wake_&&!closing_&&!refreshing_&&!wake_()){failed_=true;Revoke();}
    }
    std::function<void(bool)> saveEnabled_;
    std::function<void(size_t,std::wstring_view)> saveLayout_;
    std::function<void(size_t,std::wstring_view,const wchar_t*,size_t,POINT,double,double,RECT)> saveGeometry_;
    using EditGeometrySink=std::function<bool(size_t,std::wstring_view,const wchar_t*,size_t,POINT,double,double,RECT)>;
    std::optional<input::GamepadConfig> editOriginal_;
    size_t editOriginalActive_{};
    EditGeometrySink editSink_;
    std::function<bool()> editLive_;
    bool editFault_{},editReleaseFault_{};
    bool ScopedEditValid()const noexcept{
        if(!editOriginal_||editFault_||failed_||suppressed_||presentationSuspended_||!editLive_)return false;
        try{return editLive_();}catch(...){return false;}
    }
    void PersistGeometry(size_t i){
        auto& n=*nodes_[i];if(!n.geometryDirty)return;n.geometryDirty=false;
        if(editOriginal_){
            if(!ScopedEditValid()||!editSink_){editFault_=true;return;}
            try{
                bool accepted=false;
                if(n.shield){auto& s=Shield(i);if(s.position)accepted=editSink_(active_,Layout().target,L"Shield",i-ControlCount()-(config_.showSelector?1:0),*s.position,s.width,s.height,{});}
                else{auto& c=Control(i);if(c.position)accepted=editSink_(active_,Layout().target,n.selector?L"Selector":L"Control",n.selector?0:i,*c.position,c.width,c.height,c.oldWork);}
                if(!accepted)editFault_=true;
            }catch(...){editFault_=true;}
            return;
        }
        if(!saveGeometry_||!TargetValid())return;
        if(n.shield){auto& s=Shield(i);if(s.position)saveGeometry_(active_,Layout().target,L"Shield",i-ControlCount()-(config_.showSelector?1:0),*s.position,s.width,s.height,{});}
        else {auto& c=Control(i);if(c.position)saveGeometry_(active_,Layout().target,n.selector?L"Selector":L"Control",n.selector?0:i,*c.position,c.width,c.height,c.oldWork);}
    }
    HWND englishWindow_{};DWORD englishPid_{};
    bool ProfilesAvailable()const{return profileAvailability_&&profileAvailability_->load();}
    bool TargetValid()const{DWORD pid{};return target_&&GetForegroundWindow()==target_&&GetWindowThreadProcessId(target_,&pid)&&pid==pid_&&pid!=GetCurrentProcessId()&&(config_.layouts[active_].target.empty()||ProfilesAvailable());}
    static double Scale(POINT p){UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);return x/96.;}
    static RECT Work(POINT p){MONITORINFO m{sizeof(m)};if(GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&m))return m.rcWork;return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};}
    static COLORREF Color(unsigned c){return RGB((c>>16)&255,(c>>8)&255,c&255);}
    input::GamepadLayout& Layout(){return config_.layouts[active_];}
    size_t ControlCount()const{return config_.layouts[active_].controls.size();}
    void Revoke(){if(permit_)permit_->store(false);}
    bool ContactsActive()const{return std::any_of(nodes_.begin(),nodes_.end(),[](const auto& n){return !n->contacts.empty();});}
    void Renew(){Revoke();if(!presentationSuspended_&&!blocked_&&!suppressed_&&!failed_&&config_.enabled&&!editing_&&TargetValid())permit_=std::make_shared<std::atomic_bool>(true);}
    void Event(input::GamepadEvent e){
        if(e.slot>=ControlCount()||e.slot>=nodes_.size())return;
        auto& n=*nodes_[e.slot];const auto& c=Layout().controls[e.slot];
        n.direction=e.kind==input::GamepadEventKind::Activate?e.direction:-1;
        n.activity=GetTickCount64();RefreshVisual(e.slot);
        const input::BallBinding* a=nullptr;
        if(e.kind==input::GamepadEventKind::Activate)a=c.Directional()?&c.directions[size_t(e.direction)]:&c.action;
        else if(e.kind==input::GamepadEventKind::CenterTap)a=&c.centerTap;
        else if(e.kind==input::GamepadEventKind::CenterDouble)a=&c.centerDouble;
        if(e.kind!=input::GamepadEventKind::Release&&(!permit_||!permit_->load()||!TargetValid()||!a||!input::GamepadBound(*a)))return;
        POINT p{(n.rect.left+n.rect.right)/2,(n.rect.top+n.rect.bottom)/2};
        if(output_&&!output_(e,a,p,!Layout().target.empty(),target_,pid_,permit_)){failed_=true;Revoke();}
    }
    auto Emit(){return [this](input::GamepadEvent e){Event(e);};}
    void Cancel(bool clear=true){
        Revoke();state_.Cancel(Emit());if(clear)blocked_=false;
        for(auto& n:nodes_){n->direction=-1;if(clear){n->contacts.clear();n->two.Reset();n->geometryDirty=false;}if(n->host.Window()){if(n->glassAttached&&render_){render_->Invalidate(n->host.Window());if(renderWake_)renderWake_();}else InvalidateRect(n->host.Window(),nullptr,FALSE);}}
    }
    void DestroyNodes(){closing_=true;Cancel();for(auto& n:nodes_){DetachGlass(*n);n->host.Close();}nodes_.clear();closing_=false;}
    bool ReleaseEditNodes(){
        closing_=true;Cancel();
        bool released=!failed_;
        for(auto& n:nodes_){
            const auto h=n->host.Window();
            if(!h)continue;
            DetachGlass(*n);
            n->host.Hide();n->shown=false;
            if(!n->host.HiddenConfirmed()||(render_&&render_->HasSurface(h)))released=false;
            n->host.Close();
            if(IsWindow(h))released=false;
        }
        nodes_.clear();closing_=false;
        if(!released){editReleaseFault_=true;failed_=true;Revoke();}
        return released;
    }
    input::GamepadControl& Control(size_t i){return i<ControlCount()?Layout().controls[i]:config_.selector;}
    input::GamepadShieldConfig& Shield(size_t i){return Layout().shields[i-ControlCount()-(config_.showSelector?1:0)];}
    bool Hit(size_t i,POINT p) const{
        if(i>=nodes_.size()||i>=ControlCount())return false;
        const auto& n=*nodes_[i];if(!n.shown||!PtInRect(&n.rect,p))return false;
        const auto& c=config_.layouts[active_].controls[i];
        if(c.shape==Shape::Circle||c.shape==Shape::Stick){const double x=(p.x-n.rect.left)/n.scale-c.width/2,y=(p.y-n.rect.top)/n.scale-c.height/2;return std::hypot(x,y)<=c.width/2;}
        return true;
    }
    size_t HitControl(POINT p)const{for(size_t i=ControlCount();i>0;--i)if(Hit(i-1,p))return i-1;return size_t(-1);}
    void Position(size_t i,POINT p,bool snap=false){
        auto& n=*nodes_[i];n.scale=Scale(p);const auto work=Work(p);
        const double w=n.shield?Shield(i).width:Control(i).width,h=n.shield?Shield(i).height:Control(i).height;
        const int width=std::max(1,int(std::min(double(work.right-work.left),std::ceil(w*n.scale)))),height=std::max(1,int(std::min(double(work.bottom-work.top),std::ceil(h*n.scale))));
        if(snap&&!n.shield){std::vector<RECT> peers;for(size_t j=0;j<ControlCount();++j)if(j!=i&&nodes_[j]->shown)peers.push_back(nodes_[j]->rect);p=input::ArkSnap(p,width,height,work,peers,n.scale);}
        p=input::ArkBound(p,work,width,height);
        if(n.shield)Shield(i).position=p;else{Control(i).position=p;Control(i).oldWork=work;}
        RECT next{p.x,p.y,p.x+width,p.y+height};if(EqualRect(&next,&n.rect))return;
        n.rect=next;SetWindowPos(n.host.Window(),nullptr,p.x,p.y,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
        HRGN region{};
        if(!n.shield&&!editing_){const auto& c=Control(i);
            if(c.shape==Shape::Circle||c.shape==Shape::Stick)region=CreateEllipticRgn(0,0,width,height);
            else if(c.shape==Shape::DPad){region=CreateRectRgn(width/3,0,width-width/3,height);auto arm=CreateRectRgn(0,height/3,width,height-height/3);if(region&&arm)CombineRgn(region,region,arm,RGN_OR);if(arm)DeleteObject(arm);}
            else {const int r=int(std::min({c.radius*n.scale,width/2.,height/2.}));region=CreateRoundRectRgn(0,0,width,height,2*r,2*r);}
        }
        if(!SetWindowRgn(n.host.Window(),region,TRUE)&&region)DeleteObject(region);
        RefreshVisual(i);
    }
    void DrawGlass(size_t i,ID2D1DeviceContext2* dc){
        auto& n=*nodes_[i];const auto& c=Control(i);
        const float w=float(n.rect.right-n.rect.left),h=float(n.rect.bottom-n.rect.top),scale=float(n.scale),alpha=float(n.alpha);
        winrt::com_ptr<ID2D1SolidColorBrush> ink;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(c.outline,alpha),ink.put())))return;
        // Original button colors remain visible as a tint, not an opaque backdrop.
        ink->SetColor(D2D1::ColorF(n.direction>=0?c.center:c.background,alpha*(n.direction>=0?.45f:.16f)));
        if(c.shape==Shape::Circle||c.shape==Shape::Stick)dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w/2,h/2),w/2,h/2),ink.get());
        else if(c.shape==Shape::DPad){dc->FillRectangle(D2D1::RectF(w/3,0,2*w/3,h),ink.get());dc->FillRectangle(D2D1::RectF(0,h/3,w,2*h/3),ink.get());}
        else {const float r=(std::min)({float(c.radius)*scale,w/2,h/2});dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0,0,w,h),r,r),ink.get());}
        ink->SetColor(D2D1::ColorF(c.outline,alpha));
        if(c.shape==Shape::Stick){
            const float radius=w*.18f;const double a=n.direction*std::numbers::pi/4;
            const float dx=n.direction<0?0.f:float(std::sin(a)*w*.28),dy=n.direction<0?0.f:float(-std::cos(a)*h*.28);
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(w/2+dx,h/2+dy),radius,radius),ink.get(),scale);return;
        }
        winrt::com_ptr<IDWriteFactory> factory;
        if(FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(factory.put()))))return;
        auto draw=[&](std::wstring_view value,const wchar_t* font,float size,D2D1_RECT_F rect,unsigned color){
            if(value.empty())return;winrt::com_ptr<IDWriteTextFormat> format;
            if(FAILED(factory->CreateTextFormat(font,nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size*scale,L"",format.put())))return;
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            ink->SetColor(D2D1::ColorF(color,alpha));dc->DrawTextW(value.data(),UINT32(value.size()),format.get(),rect,ink.get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };
        if(c.shape==Shape::DPad){
            for(int d:{0,2,4,6}){auto cell=D2D1::RectF(w/3,h/3,2*w/3,2*h/3);
                if(d==0){cell.top=0;cell.bottom=h/3;}if(d==2){cell.left=2*w/3;cell.right=w;}if(d==4){cell.top=2*h/3;cell.bottom=h;}if(d==6){cell.left=0;cell.right=w/3;}
                if(n.direction==d){ink->SetColor(D2D1::ColorF(c.center,.65f*alpha));dc->FillRectangle(cell,ink.get());}
                draw(d==0?L"^":d==2?L">":d==4?L"v":L"<",L"Segoe UI",14,cell,c.outline);
            }return;
        }
        float top=0;const auto color=n.direction>=0?c.background:c.appearance.color;
        if(n.icon.Valid()){
            winrt::com_ptr<ID2D1Bitmap> bitmap;const auto props=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            if(SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(n.icon.width,n.icon.height),n.icon.Data(),n.icon.width*4,props,bitmap.put()))){
                const float factor=(std::min)(24*scale,h/2)/float((std::max)(n.icon.width,n.icon.height));const float iw=n.icon.width*factor,ih=n.icon.height*factor;
                dc->DrawBitmap(bitmap.get(),D2D1::RectF(w/2-iw/2,h/3-ih/2,w/2+iw/2,h/3+ih/2),alpha,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);top=h/3;
            }
        }else if(!c.appearance.icon.empty()){draw(c.appearance.icon,c.appearance.iconFont.c_str(),20,D2D1::RectF(0,0,w,h/2),color);top=h/3;}
        const auto label=n.selector?Layout().name:c.appearance.label;
        draw(label,L"Segoe UI",12,D2D1::RectF(0,top,w,h),color);
    }
    void Draw(size_t i,HDC dc,RECT r){
        auto& n=*nodes_[i];
        if(n.shield){auto b=CreateSolidBrush(RGB(0,0,0));if(b){FillRect(dc,&r,b);DeleteObject(b);}if(editing_){SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(255,255,255));DrawTextW(dc,L"Touch shield",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}return;}
        const auto& c=Control(i);auto brush=CreateSolidBrush(Color(n.direction>=0?c.center:c.background));
        if(brush){FillRect(dc,&r,brush);DeleteObject(brush);}
        auto pen=CreatePen(PS_SOLID,std::max(1,int(n.scale)),Color(c.outline));auto oldPen=SelectObject(dc,pen);auto oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        if(c.shape==Shape::Stick){const int cx=r.right/2,cy=r.bottom/2,rad=int(r.right*.18);double a=n.direction*std::numbers::pi/4;
            const int dx=n.direction<0?0:int(std::sin(a)*r.right*.28),dy=n.direction<0?0:int(-std::cos(a)*r.bottom*.28);
            Ellipse(dc,cx-rad+dx,cy-rad+dy,cx+rad+dx,cy+rad+dy);
        }else if(c.shape==Shape::DPad){for(int d:{0,2,4,6}){RECT cell{r.right/3,r.bottom/3,2*r.right/3,2*r.bottom/3};
            if(d==0){cell.top=0;cell.bottom=r.bottom/3;}if(d==2){cell.left=2*r.right/3;cell.right=r.right;}if(d==4){cell.top=2*r.bottom/3;cell.bottom=r.bottom;}if(d==6){cell.left=0;cell.right=r.right/3;}
            if(n.direction==d){auto b=CreateSolidBrush(Color(c.center));if(b){FillRect(dc,&cell,b);DeleteObject(b);}}
            SetBkMode(dc,TRANSPARENT);SetTextColor(dc,Color(c.outline));DrawTextW(dc,d==0?L"^":d==2?L">":d==4?L"v":L"<",-1,&cell,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}
        }else{
            auto label=n.selector?Layout().name:c.appearance.label;
            SetBkMode(dc,TRANSPARENT);SetTextColor(dc,Color(n.direction>=0?c.background:c.appearance.color));
            if(n.icon.Valid()){n.icon.DrawGdi(dc,r.right/2,r.bottom/3,std::min(int(24*n.scale),int(r.bottom/2)));r.top+=r.bottom/3;}
            else if(!c.appearance.icon.empty()){auto f=CreateFontW(-std::max(1,int(20*n.scale)),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,c.appearance.iconFont.c_str());if(f){auto old=SelectObject(dc,f);RECT box=r;box.bottom/=2;DrawTextW(dc,c.appearance.icon.c_str(),-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);SelectObject(dc,old);DeleteObject(f);}r.top+=r.bottom/3;}
            DrawTextW(dc,label.c_str(),-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        }
        if(editing_){RECT full{};GetClientRect(n.host.Window(),&full);MoveToEx(dc,full.right-24,full.bottom-4,nullptr);LineTo(dc,full.right-4,full.bottom-24);}
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);if(pen)DeleteObject(pen);
    }
    void Point(size_t i,UINT msg,UINT32 id,POINT p,uint64_t now){
        PointCore(i,msg,id,p,now);Wake();
    }
    void PointCore(size_t i,UINT msg,UINT32 id,POINT p,uint64_t now){
        if(closing_||presentationSuspended_||suppressed_||failed_||i>=nodes_.size())return;
        if(editOriginal_&&!ScopedEditValid()){editFault_=true;return;}
        auto& n=*nodes_[i];if(!n.shown)return;
        bool down=msg==WM_POINTERDOWN,up=msg==WM_POINTERUP;
        if(down){if(n.contacts.size()>=16||n.contacts.contains(id))return;n.contacts.insert(id);n.activity=now;}
        else if(!n.contacts.contains(id))return;
        if(up)n.contacts.erase(id);
        if(n.shield||n.selector||editing_){
            if(!editing_){if(n.selector&&up&&!blocked_&&n.contacts.empty()&&std::abs(p.x-n.start.x)+std::abs(p.y-n.start.y)<8*n.scale)nextLayout_=true;if(down&&n.contacts.size()==1)n.start=p;if(blocked_&&!ContactsActive()){blocked_=false;Renew();}return;}
            if(down&&n.contacts.size()==1){n.start=p;n.initial={n.rect.left,n.rect.top};n.initialW=n.shield?Shield(i).width:Control(i).width;n.initialH=n.shield?Shield(i).height:Control(i).height;n.resizing=p.x>n.rect.right-32*n.scale&&p.y>n.rect.bottom-32*n.scale;}
            else if(!down&&n.contacts.size()<=1&&(n.geometryDirty||p.x!=n.start.x||p.y!=n.start.y)){
                const auto geometry=[&]{
                    return app::GamepadEditGeometry{
                        n.shield?Shield(i).position.value_or(POINT{n.rect.left,n.rect.top}):Control(i).position.value_or(POINT{n.rect.left,n.rect.top}),
                        n.shield?Shield(i).width:Control(i).width,
                        n.shield?Shield(i).height:Control(i).height};
                };
                const auto before=geometry();
                if(n.resizing){double w=n.initialW+(p.x-n.start.x)/n.scale,h=n.initialH+(p.y-n.start.y)/n.scale;
                    if(n.shield){Shield(i).width=std::clamp(w,100.,3840.);Shield(i).height=std::clamp(h,80.,2160.);}
                    else{auto& c=Control(i);c.width=std::clamp(w,c.Directional()?48.:20.,c.Directional()?400.:600.);c.height=c.Directional()||c.shape==Shape::Circle||c.shape==Shape::Square?c.width:std::clamp(h,20.,400.);}
                    n.rect.right=n.rect.left;Position(i,n.initial);
                }else Position(i,{n.initial.x+p.x-n.start.x,n.initial.y+p.y-n.start.y},true);
                n.geometryDirty=n.geometryDirty||app::GamepadGeometryChanged(before,geometry());
            }
            if(up&&n.contacts.empty())PersistGeometry(i);
            return;
        }
        if(!TargetValid()) {Cancel();return;}
        POINT editDelta{};
        const bool consumed=n.two.Feed(id,p,down,up,[this,i]{blocked_=true;Cancel(false);nodes_[i]->activity=GetTickCount64();},
            [&](LONG dx,LONG dy){editDelta={dx,dy};},[]{});
        if(editDelta.x||editDelta.y){Position(i,{n.rect.left+editDelta.x,n.rect.top+editDelta.y},true);n.geometryDirty=true;}
        if(blocked_){if(!ContactsActive()){for(size_t j=0;j<nodes_.size();++j)PersistGeometry(j);blocked_=false;Renew();}return;}
        if(consumed)return;
        const double x=(p.x-n.rect.left)/n.scale,y=(p.y-n.rect.top)/n.scale;
        if(down){if(!permit_||!permit_->load())return;state_.Down(id,i,x,y,now,Emit());}
        else if(up){state_.Up(id,now,Emit());}
        else state_.Move(id,HitControl(p),x,y,Emit());
    }
    bool Build(){
        if(!config_.enabled||suppressed_)return true;
        if(!Layout().target.empty()&&!ProfilesAvailable())return true;
        state_.Configure(Layout(),config_.slide,Emit());
        const size_t count=ControlCount()+(config_.showSelector?1:0)+Layout().shields.size();
        POINT cursor{};GetCursorPos(&cursor);auto work=Work(cursor);const auto scale=Scale(cursor);
        for(size_t i=0;i<count;++i){
            auto n=std::make_unique<Node>();n->shield=i>=ControlCount()+(config_.showSelector?1:0);n->selector=!n->shield&&i>=ControlCount();
            if(n->shield&&!Shield(i).enabled){nodes_.push_back(std::move(n));continue;}
            n->host.RawPointer=[this,i](UINT m,UINT32 id,POINT p,uint64_t t){Point(i,m,id,p,t);};
            n->host.RawActive=[this,i](UINT32 id){return i<nodes_.size()&&nodes_[i]->contacts.contains(id);};
            n->host.MousePass=[this,i](POINT,DWORD){return !editing_&&!nodes_[i]->shield;};
            n->host.Down=[this,i](POINT p,uint64_t now){if(!editing_)return false;Point(i,WM_POINTERDOWN,0,p,now);return true;};
            n->host.Move=[this,i](POINT p){Point(i,WM_POINTERUPDATE,0,p,GetTickCount64());};
            n->host.Up=[this,i](POINT p,uint64_t t){Point(i,WM_POINTERUP,0,p,t);};
            n->host.Cancelled=[this]{if(!closing_&&!refreshing_&&!presentationSuspended_){if(editOriginal_&&ContactsActive())editFault_=true;Cancel();Renew();Wake();}};
            n->host.DisplayChanged=[this,i]{if(presentationSuspended_){presentationInvalid_=true;Wake();return;}if(!closing_&&!refreshing_&&i<nodes_.size()){auto& q=*nodes_[i];Position(i,{q.rect.left,q.rect.top});}};
            n->host.Paint=[this,i](HDC dc,RECT r){if(i<nodes_.size()&&!nodes_[i]->glassAttached)Draw(i,dc,r);};
            if(!n->host.Create(instance_,false)){DestroyNodes();return false;}

            SetWindowTextW(n->host.Window(),n->shield?L"TouchToys Native Gamepad Shield":n->selector?L"TouchToys Native Gamepad Selector":L"TouchToys Native Gamepad Control");
            auto& node=*n;nodes_.push_back(std::move(n));
            app::GamepadNodeKey key{node.shield?app::GamepadNodeRole::Shield:node.selector?app::GamepadNodeRole::Selector:app::GamepadNodeRole::Control,
                node.shield?i-ControlCount()-(config_.showSelector?1:0):node.selector?0:i,i};
            auto monitorWork=[&](POINT p){return Work(p);};
            auto p=app::GamepadInitialPosition(config_,active_,key,work,scale,monitorWork);
            if(!node.shield){auto& c=Control(i);node.icon=RasterIcon::Load(c.appearance.iconPath);node.alpha=c.opacity;node.activity=GetTickCount64();}
            Position(i,p);if(!Layer(node,true)){DestroyNodes();return false;}
        }
        // Raise shields first, then controls above them.
        for(bool shields:{true,false})for(auto& n:nodes_)if(n->host.Window()&&n->shield==shields){n->shown=n->host.Show();if(!n->shown){DestroyNodes();return false;}SetWindowPos(n->host.Window(),HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
        for(size_t i=0;i<nodes_.size();++i)if(nodes_[i]->shown&&!nodes_[i]->shield)RefreshVisual(i);
        if(failed_){DestroyNodes();return false;}
        Renew();return true;
    }
    void Rebuild(){if(presentationSuspended_){presentationInvalid_=true;Revoke();return;}DestroyNodes();refreshing_=true;bool ok=Build();refreshing_=false;if(!ok){failed_=true;Revoke();}}
public:
    ~GamepadWindow(){wake_={};DestroyNodes();}
    void ConfigureRender(render::RenderHost& host,std::optional<render::GlassStyle> style,std::function<void()> wake){render_=&host;glass_=style;renderWake_=std::move(wake);}
    bool HandleRenderFailure(HWND hwnd){for(size_t i=0;i<nodes_.size();++i)if(nodes_[i]->host.Window()==hwnd){auto& n=*nodes_[i];DetachGlass(n);n.glassFailed=true;RefreshVisual(i);return true;}return false;}
    bool Create(HINSTANCE instance,input::GamepadConfig c,std::shared_ptr<const std::atomic_bool> profileAvailability,Output output,Language language={}){
        if(c.layouts.empty())return false;instance_=instance;config_=std::move(c);profileAvailability_=std::move(profileAvailability);output_=std::move(output);language_=std::move(language);
        active_=std::min(config_.active,config_.layouts.size()-1);Poll(GetTickCount64());if(nodes_.empty()&&config_.enabled&&!failed_)Rebuild();return !failed_;
    }
    void ConfigureWake(std::function<bool()> wake){wake_=std::move(wake);}
    void SetForegroundEventDriven(bool enabled){foregroundEventDriven_=enabled;Wake();}
    std::optional<uint64_t> NextWake(uint64_t now)const{
        std::optional<uint64_t> due;
        if(presentationSuspended_)return due;
        if(failed_)return nodes_.empty()?due:std::optional<uint64_t>(now);
        if(!config_.enabled||suppressed_)return due;
        if(!foregroundEventDriven_)input::EarlierWake(due,lastPoll_+250);
        if(nextLayout_){input::EarlierWake(due,now);return due;}
        if(editing_||!TargetValid())return due;
        if(ContactsActive())input::EarlierWake(due,now+40);
        if(!blocked_)if(auto deadline=state_.NextDeadline())input::EarlierWake(due,*deadline);
        if(config_.autoEnglish&&language_&&permit_&&permit_->load()&&(englishWindow_!=target_||englishPid_!=pid_))
            input::EarlierWake(due,now+250);
        for(size_t i=0;i<nodes_.size();++i){
            const auto& n=*nodes_[i];if(!n.shown||n.shield)continue;
            const auto& c=i<ControlCount()?config_.layouts[active_].controls[i]:config_.selector;
            if(auto next=input::GamepadOpacityWake(now,n.activity,n.direction>=0||!n.contacts.empty(),n.alpha,c.opacity,c.idleOpacity))
                input::EarlierWake(due,*next);
        }
        return due;
    }
    void ApplyForeground(const input::ForegroundSnapshot& snapshot){
        ApplyForegroundCore(snapshot);Wake();
    }
    void ApplyForegroundCore(const input::ForegroundSnapshot& snapshot){
        if(failed_)return;
        if(editOriginal_){Revoke();return;}
        if(presentationSuspended_){
            Revoke();
            if(snapshot.External()&&input::GamepadLayoutIndex(config_,snapshot.identities,ProfilesAvailable())!=active_)presentationInvalid_=true;
            return;
        }
        auto h=snapshot.window;auto pid=snapshot.pid;const bool profilesAvailable=ProfilesAvailable();
        if(!snapshot.External()){if(permit_&&permit_->load())Cancel();return;}
        if(h!=target_||pid!=pid_||profilesAvailable!=profilesAvailable_){Cancel();target_=h;pid_=pid;profilesAvailable_=profilesAvailable;
            auto next=input::GamepadLayoutIndex(config_,snapshot.identities,profilesAvailable);
            if(next!=active_||(!profilesAvailable&&!Layout().target.empty())){DestroyNodes();active_=next;Rebuild();}else Renew();}
    }
    void Poll(uint64_t now){
        if(presentationSuspended_)return;
        if(editOriginal_)return; // owner checks scope and cancels before ticking
        if(failed_){if(!nodes_.empty())DestroyNodes();return;}
        if(!foregroundEventDriven_&&(now-lastPoll_>=250||!target_)){lastPoll_=now;ApplyForegroundCore(input::ReadForegroundSnapshot());}
        if(nextLayout_){nextLayout_=false;Cancel();for(size_t offset=1;offset<=config_.layouts.size();++offset){const size_t next=(active_+offset)%config_.layouts.size();if(config_.layouts[next].target.empty()||ProfilesAvailable()){DestroyNodes();active_=config_.active=next;if(saveLayout_)saveLayout_(next,Layout().target);Rebuild();break;}}}
        if(!config_.enabled||suppressed_||editing_){englishWindow_=nullptr;englishPid_=0;return;}
        if(!TargetValid()){englishWindow_=nullptr;englishPid_=0;if((permit_&&permit_->load())||ContactsActive()||state_.NextDeadline())Cancel();return;}
        if(!blocked_&&!ContactsActive()&&(!permit_||!permit_->load()))Renew();
        if(config_.autoEnglish&&language_&&permit_&&permit_->load()&&(englishWindow_!=target_||englishPid_!=pid_)){
            if(language_(target_,pid_,permit_)){englishWindow_=target_;englishPid_=pid_;}
        }
        if(!blocked_)state_.Tick(now,Emit());
        for(size_t i=0;i<nodes_.size();++i){auto& n=*nodes_[i];if(!n.shown||n.shield)continue;const auto& c=Control(i);const double target=n.direction>=0||!n.contacts.empty()||now-n.activity<2000?c.opacity:c.idleOpacity;
            const double next=input::ArkEase(n.alpha,target,.2);if(next!=n.alpha){n.alpha=next;RefreshVisual(i);}}
    }
    void Suppress(bool v){
        if(editOriginal_&&v){suppressed_=true;EndScopedEdit(false);return;}
        if(presentationSuspended_){if(v)presentationInvalid_=true;suppressed_=v;Revoke();return;}
        if(v!=suppressed_){suppressed_=v;Rebuild();Wake();}
    }
    bool PresentationIdle()const noexcept{
        return !failed_&&!editing_&&!blocked_&&!nextLayout_&&!ContactsActive()&&!state_.NextDeadline()&&
            std::none_of(nodes_.begin(),nodes_.end(),[](const auto& n){return n->direction>=0||n->geometryDirty;});
    }
    bool PresentationDisplayed()const noexcept{
        return !nodes_.empty()&&ControlCount()>0&&nodes_.size()>=ControlCount()&&
            std::all_of(nodes_.begin(),nodes_.begin()+ControlCount(),[](const auto& n){return n->host.Window()!=nullptr;})&&
            std::all_of(nodes_.begin(),nodes_.end(),[](const auto& n){return !n->host.Window()||(n->shown&&IsWindowVisible(n->host.Window()));});
    }
    bool PresentationHidden()const noexcept{
        return presentationSuspended_&&!nodes_.empty()&&
            std::all_of(nodes_.begin(),nodes_.end(),[](const auto& n){return !n->host.Window()||(!n->shown&&!n->glassAttached&&n->contacts.empty()&&n->host.HiddenConfirmed());});
    }
    bool PresentationValid()const noexcept{
        return presentationSuspended_&&!presentationInvalid_&&!presentationFault_&&!failed_&&PresentationHidden();
    }
    bool PresentationSuspended()const noexcept{return presentationSuspended_;}
    size_t PresentationLayoutIndex()const noexcept{return active_;}
    const input::GamepadLayout& PresentationLayout()const noexcept{return config_.layouts[active_];}
    bool PresentationSlide()const noexcept{return config_.slide;}
    const input::GamepadConfig& PresentationConfig()const noexcept{return config_;}
    auto PreparePresentationGeometry(size_t index,POINT anchor)const{
        return app::GamepadPrepareLayout(config_,index,anchor,[&](POINT p){return Work(p);},[&](POINT p){return Scale(p);});
    }
    struct PresentationNodeGeometry{app::GamepadNodeKey key;RECT rect,work;double scale;};
    std::optional<std::vector<PresentationNodeGeometry>> PresentationNodeInventory()const{
        auto plan=app::GamepadPresentationNodes(config_,active_);
        if(!plan||!app::GamepadPresentationNodePresence(*plan,nodes_.size(),[&](size_t i){return bool(nodes_[i]->host.Window());}))return {};
        std::vector<PresentationNodeGeometry> result;result.reserve(plan->size());
        for(const auto& key:*plan){
            const auto& n=*nodes_[key.nativeIndex];
            if(n.selector!=(key.role==app::GamepadNodeRole::Selector)||n.shield!=(key.role==app::GamepadNodeRole::Shield)||
                n.rect.right<=n.rect.left||n.rect.bottom<=n.rect.top||!std::isfinite(n.scale)||n.scale<.5||n.scale>8)return {};
            auto work=Work({n.rect.left,n.rect.top});
            if(work.right<=work.left||work.bottom<=work.top)return {};
            result.push_back({key,n.rect,work,n.scale});
        }
        return result;
    }
    struct PresentationGeometry{RECT rect,work;double scale;};
    std::vector<PresentationGeometry> PresentationControls()const{
        std::vector<PresentationGeometry> result;
        auto inventory=PresentationNodeInventory();
        if(!inventory)return result;
        result.reserve(ControlCount());
        for(const auto& n:*inventory)if(n.key.role==app::GamepadNodeRole::Control)result.push_back({n.rect,n.work,n.scale});
        return result;
    }
    bool SuspendPresentation(){
        if(presentationSuspended_||suppressed_||!config_.enabled||!PresentationLayout().target.empty()||!PresentationIdle()||!PresentationDisplayed())return false;
        presentationSuspended_=true;presentationInvalid_=presentationFault_=false;
        Cancel();englishWindow_=nullptr;englishPid_=0;
        auto exists=[&](size_t i){return bool(nodes_[i]->host.Window());};
        auto hide=[&](size_t i){auto& n=*nodes_[i];n.shown=false;DetachGlass(n);n.host.Hide();};
        auto hidden=[&](size_t i){const auto& n=*nodes_[i];return !n.shown&&!n.glassAttached&&n.host.HiddenConfirmed()&&n.contacts.empty();};
        presentationFault_=!HidePresentationSet(nodes_.size(),exists,hide,hidden);
        Wake();
        return PresentationValid();
    }
    // Caller must prove the external presentation owner has exited (or that
    // no lease was acquired). No generic suppression path may restore nodes.
    bool ResumePresentation(bool ownerExited,bool displayAllowed){
        if(!presentationSuspended_||!ownerExited)return false;
        const auto snapshot=input::ReadForegroundSnapshot();
        if(snapshot.External()&&input::GamepadLayoutIndex(config_,snapshot.identities,ProfilesAvailable())!=active_)presentationInvalid_=true;
        const bool hiddenConfirmed=PresentationHidden(),valid=PresentationValid();
        if(!valid||!displayAllowed||suppressed_){
            presentationSuspended_=false;
            if(!displayAllowed)suppressed_=true;
            if(presentationFault_||!hiddenConfirmed){failed_=true;Revoke();Wake();return false;}
            DestroyNodes();presentationInvalid_=presentationFault_=false;
            if(!suppressed_&&!failed_){ApplyForegroundCore(input::ReadForegroundSnapshot());if(nodes_.empty())Rebuild();}
            Wake();return false; // no same-HWND restoration evidence
        }
        auto exists=[&](size_t i){return bool(nodes_[i]->host.Window());};
        auto hide=[&](size_t i){auto& n=*nodes_[i];n.shown=false;DetachGlass(n);n.host.Hide();};
        auto hidden=[&](size_t i){const auto& n=*nodes_[i];return !n.shown&&!n.glassAttached&&n.host.HiddenConfirmed();};
        auto visible=[&](size_t i){auto& n=*nodes_[i];return n.shown&&IsWindowVisible(n.host.Window());};
        // Restore windows, then establish shield/control Z-order.
        auto show=[&](size_t i){auto& n=*nodes_[i];n.shown=n.host.Show();return n.shown;};
        if(!RestorePresentationSet(nodes_.size(),exists,show,visible,hide,hidden)){
            presentationSuspended_=false;failed_=true;Revoke();Wake();return false;
        }
        for(bool shields:{true,false})for(auto& n:nodes_)if(n->host.Window()&&n->shield==shields)
            if(!SetWindowPos(n->host.Window(),HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE)){
                HidePresentationSet(nodes_.size(),exists,hide,hidden);presentationSuspended_=false;failed_=true;Revoke();Wake();return false;
            }
        presentationSuspended_=false;presentationInvalid_=presentationFault_=false;
        for(size_t i=0;i<nodes_.size();++i)if(nodes_[i]->shown&&!nodes_[i]->shield)RefreshVisual(i);
        if(failed_){HidePresentationSet(nodes_.size(),exists,hide,hidden);Revoke();return false;}
        ApplyForegroundCore(snapshot);Renew();Wake();return !failed_;
    }
    void ConfigurePersistence(std::function<void(bool)> enabled,decltype(saveLayout_) layout,decltype(saveGeometry_) geometry){saveEnabled_=std::move(enabled);saveLayout_=std::move(layout);saveGeometry_=std::move(geometry);}
    bool RequestedVisible()const noexcept{return config_.enabled;}
    void Toggle(){if(presentationSuspended_||editOriginal_)return;config_.enabled=!config_.enabled;if(saveEnabled_)saveEnabled_(config_.enabled);Rebuild();Wake();}
    // Caller admits only the layout-only native core and exact Settings scope.
    // Temporarily enable a global layout without changing persisted Enabled.
    bool BeginScopedEdit(size_t layout,EditGeometrySink sink,std::function<bool()> live){
        if(editOriginal_||!PresentationIdle()||presentationSuspended_||suppressed_||
            layout>=config_.layouts.size()||!config_.layouts[layout].target.empty()||
            config_.layouts[layout].controls.empty()||!sink||!live)return false;
        try{
            if(!live())return false;
            editOriginal_=config_;editOriginalActive_=active_;
            editSink_=std::move(sink);editLive_=std::move(live);editFault_=false;
            if(!ReleaseEditNodes()){EndScopedEdit(false);return false;}
            active_=layout;config_.enabled=true;editing_=true;
            Rebuild();
            if(!PresentationDisplayed()||!ScopedEditValid()){EndScopedEdit(false);return false;}
            Wake();return true;
        }catch(...){if(editOriginal_)EndScopedEdit(false);return false;}
    }
    bool ScopedEditing()const noexcept{return editOriginal_.has_value();}
    bool ScopedEditHealthy()const noexcept{return ScopedEditValid();}
    bool EditReleaseHealthy()const noexcept{return !editReleaseFault_;}
    // Always restore the pre-edit runtime configuration. The committed draft
    // becomes visible only through the normal settings reload path.
    bool EndScopedEdit(bool save,bool suppress=false){
        if(!editOriginal_)return false;
        if(save&&(!ScopedEditValid()||ContactsActive()||
            std::any_of(nodes_.begin(),nodes_.end(),[](const auto& n){return n->geometryDirty;})))return false;
        if(suppress)suppressed_=true;
        const bool released=ReleaseEditNodes();
        config_=std::move(*editOriginal_);editOriginal_.reset();active_=editOriginalActive_;
        editSink_={};editLive_={};editFault_=false;editing_=false;
        if(released&&!suppressed_&&!failed_){Rebuild();ApplyForegroundCore(input::ReadForegroundSnapshot());}
        Wake();return released&&!failed_;
    }
    void SetEditing(bool value){if(presentationSuspended_||editOriginal_)return;if(value!=editing_){editing_=value;Rebuild();Wake();}}
};
}
