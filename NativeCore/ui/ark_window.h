#pragma once
#include "overlay_host.h"
#include "raster_icon.h"
#include "../render/render_host.h"
#include <dwrite.h>
#include "../input/ark_state.h"
#include "../input/ball_motion.h"
#include "../input/app_identity.h"
#include "../input/foreground_monitor.h"
#include <atomic>
#include <shellscalingapi.h>
#include <memory>
#include <functional>
namespace touchtoys::ui {
// Separate windows keep the desktop between Ark bubbles unobstructed.
class ArkWindow {
    input::ArkState state_;
    struct Node {
        OverlayHost host;RECT rect{};bool shown{},attached{},failed{},layered{};
        HMONITOR monitor{};RasterIcon icon;bool iconLoaded{};double progress{};
    };
    std::vector<std::unique_ptr<Node>> nodes_;
    bool suppressed_{},refreshing_{},refreshPending_{},closing_{};
    HWND foreground_{};DWORD foregroundPid_{};
    HINSTANCE instance_{};
    std::vector<input::ArkProfile> profiles_;
    std::shared_ptr<const std::atomic_bool> profileAvailability_;
    size_t profileIndex_{};
    bool profilesAvailable_{};
    bool ProfilesAvailable() const noexcept {return profileAvailability_ && profileAvailability_->load();}
    bool TargetValid() const noexcept {
        DWORD pid{};return foreground_ && GetForegroundWindow()==foreground_ && GetWindowThreadProcessId(foreground_,&pid) && pid==foregroundPid_ && pid!=GetCurrentProcessId() && (!profileIndex_ || ProfilesAvailable());
    }
    render::RenderHost* render_{};
    std::optional<render::GlassStyle> glass_;
    std::function<void()> wake_;
    uint64_t activity_{};
    double opacity_=1;
    input::ArkContactOwner contacts_;
    input::BallMomentum momentum_;
    input::BallShake shake_;
    bool twoMain_{},mainDirty_{},bubbleDirty_{};
    std::function<void(const input::ArkProfile&,POINT,int)> persist_;
    void Persist(int slot){if(persist_&&TargetValid()&&!suppressed_)persist_(state_.Profile(),state_.Position(),slot);}
    void PersistMain(){if(mainDirty_){mainDirty_=false;Persist(-1);}}
    void ResetMotion() {contacts_.Reset();twoMain_=false;mainDirty_=bubbleDirty_=false;momentum_.Reset(state_.Position(),GetTickCount64());}
    void CancelInput() {ResetMotion();state_.Cancel(Emit());}
    void WakeInput(){activity_=GetTickCount64();}
    void Detach(Node& n) noexcept {if(n.attached && render_) render_->Detach(n.host.Window());n.attached=false;}
    double Opacity(int slot) const noexcept {const auto& p=state_.Profile();return slot<0?opacity_*p.panelOpacity:p.bubbleOpacity*nodes_[size_t(slot+1)]->progress;}
    void SetLayered(Node& n,bool value) {
        if(n.layered==value) return;
        const auto style=GetWindowLongPtrW(n.host.Window(),GWL_EXSTYLE);
        SetLastError(ERROR_SUCCESS);
        if(SetWindowLongPtrW(n.host.Window(),GWL_EXSTYLE,value?style|WS_EX_LAYERED:style&~LONG_PTR(WS_EX_LAYERED)) || GetLastError()==ERROR_SUCCESS) n.layered=value;
    }
    std::function<bool(const input::ArkEvent&,const input::BallBinding*,POINT,bool,HWND,DWORD)> action_;
    double Scale(POINT p) const noexcept {
        UINT x=96,y=96;GetDpiForMonitor(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),MDT_EFFECTIVE_DPI,&x,&y);
        return x/96.;
    }
    RECT Area(POINT p) const noexcept {
        MONITORINFO m{sizeof(m)};
        if(GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&m)) return m.rcMonitor;
        return {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    }
    void Bound() {
        auto p=state_.Position();const int d=std::max(1,int(std::ceil(state_.Profile().size*Scale(p))));
        state_.SetPosition(input::ArkBound(p,Area(p),d,d));
    }
    void SnapBubble(int slot) {
        if(slot<0 || size_t(slot+1)>=nodes_.size() || !state_.Dragging()) return;
        const auto& p=state_.Profile();const auto anchor=state_.Position();const double scale=Scale(anchor);
        const auto proposed=input::ArkBubblePosition(p,p.bubbles[size_t(slot)],anchor,scale);
        const auto& r=nodes_[size_t(slot+1)]->rect;
        const int width=int(r.right-r.left),height=int(r.bottom-r.top);
        if(width<=0 || height<=0) return;
        std::vector<RECT> others;
        for(size_t i=1;i<nodes_.size();++i) if(i!=size_t(slot+1) && nodes_[i]->shown && state_.Visible(i-1)) others.push_back(nodes_[i]->rect);
        MONITORINFO mi{sizeof(mi)};RECT work=Area(proposed);
        if(GetMonitorInfoW(MonitorFromPoint(proposed,MONITOR_DEFAULTTONEAREST),&mi)) work=mi.rcWork;
        auto next=input::ArkSnap(proposed,width,height,work,others,Scale(proposed));
        state_.SetBubblePosition(size_t(slot),input::ArkBound(next,work,width,height),scale);
    }
    void Event(input::ArkEvent e) {
        const auto& p=state_.Profile();
        const input::BallBinding* b=nullptr;
        if(e.slot==-1 && e.gesture>=0 && e.gesture<5) b=&p.gestures[e.gesture];
        else if(e.slot>=0 && size_t(e.slot)<p.bubbles.size()) b=&p.bubbles[e.slot].action;
        POINT origin=state_.Position();
        if(e.slot>=0 && size_t(e.slot)<p.bubbles.size()) origin=input::ArkBubblePosition(p,p.bubbles[size_t(e.slot)],origin,Scale(origin));
        if(e.kind==input::ArkEventKind::Invoke && b && b->enabled && TargetValid()) {
            if(b->command==L"ArkMenu") state_.ToggleMenu(Scale(state_.Position()));
            else if(b->command==L"ArkMove") state_.EnterMove();
            else if(action_) action_(e,b,origin,profileIndex_!=0,foreground_,foregroundPid_);
        } else if(e.kind==input::ArkEventKind::Acquire) {
            if(!TargetValid() || !action_ || !action_(e,b,origin,profileIndex_!=0,foreground_,foregroundPid_)) state_.RejectHeld();
        } else if(e.kind==input::ArkEventKind::Release && action_) action_(e,b,origin,profileIndex_!=0,foreground_,foregroundPid_);
        if(e.kind==input::ArkEventKind::Changed){
            if(state_.Dragging()){if(e.slot<0)mainDirty_=true;else bubbleDirty_=true;}
            else Persist(e.slot<0?-3:e.slot);
        }
        refreshPending_=true;
    }
    auto Emit() {return [this](input::ArkEvent e){Event(e);};}
    static std::wstring Caption(const input::BallBinding& b) {
        if(!b.label.empty()) return b.label;
        if(!b.command.empty()) return b.command;
        std::wstring s;
        for(auto key:b.custom.keys) {
            if(!s.empty()) s+=L"+";
            if(key==VK_CONTROL) s+=L"Ctrl";
            else if(key==VK_SHIFT) s+=L"Shift";
            else if(key==VK_MENU) s+=L"Alt";
            else if(key==VK_RETURN) s+=L"Enter";
            else if(key==VK_LWIN || key==VK_RWIN) s+=L"Win";
            else if(key>=L'A' && key<=L'Z') s+=wchar_t(key);
            else s+=std::to_wstring(key);
        }
        return s;
    }
    void DrawGlass(int slot,ID2D1DeviceContext2* dc) {
        const auto& p=state_.Profile();auto& n=*nodes_[size_t(slot+1)];
        const float w=float(n.rect.right-n.rect.left),h=float(n.rect.bottom-n.rect.top),dpi=float(Scale({n.rect.left,n.rect.top}));
        winrt::com_ptr<ID2D1SolidColorBrush> ink;
        if(FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(0xdce1e6,float(Opacity(slot))),ink.put()))) return;
        if(slot<0) {
            const float inset=h/7;
            dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(inset,inset,w-inset,h-inset),h*.25f,h*.25f),ink.get());
            return;
        }
        const auto& b=p.bubbles[size_t(slot)];const auto& a=b.action;
        if(state_.Held()==slot) {
            ink->SetColor(D2D1::ColorF(0x0078d4,float(.65*Opacity(slot))));
            dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1,1,w-1,h-1),h*.25f,h*.25f),ink.get());
        }
        winrt::com_ptr<IDWriteFactory> factory;
        if(FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(factory.put())))) return;
        auto draw=[&](const std::wstring& value,const wchar_t* font,float size,D2D1_RECT_F rect,unsigned color,float alpha) {
            if(value.empty()) return;
            winrt::com_ptr<IDWriteTextFormat> format;
            if(FAILED(factory->CreateTextFormat(font,nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,size*dpi,L"",format.put()))) return;
            format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            ink->SetColor(D2D1::ColorF(color,alpha));
            dc->DrawTextW(value.c_str(),UINT32(value.size()),format.get(),rect,ink.get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };
        float left=6*dpi;
        if(n.icon.Valid()) {
            winrt::com_ptr<ID2D1Bitmap> bitmap;
            const auto props=D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            if(SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(n.icon.width,n.icon.height),n.icon.Data(),n.icon.width*4,props,bitmap.put()))) {
                const float factor=24*dpi/float(std::max(n.icon.width,n.icon.height));
                const float iw=n.icon.width*factor,ih=n.icon.height*factor;
                dc->DrawBitmap(bitmap.get(),D2D1::RectF(22*dpi-iw/2,h/2-ih/2,22*dpi+iw/2,h/2+ih/2),float(Opacity(slot)),D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                left=40*dpi;
            }
        } else if(!a.icon.empty()) {
            draw(a.icon,a.iconFont.c_str(),20,D2D1::RectF(6*dpi,0,36*dpi,h),0xffffff,float(Opacity(slot)));left=40*dpi;
        }
        const bool pinned=b.pinned||p.allPinned;
        draw(Caption(a),L"Segoe UI",12,D2D1::RectF(left,0,std::max(left,w-(pinned?18:6)*dpi),h),a.color,float(a.textOpacity*Opacity(slot)));
        if(pinned) {ink->SetColor(D2D1::ColorF(0x0078d4,float(Opacity(slot))));dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w-10*dpi,h/2),3*dpi,3*dpi),ink.get());}
    }
    void Draw(int slot,HDC dc,RECT r) {
        const auto& p=state_.Profile();
        unsigned rgb=slot<0?p.color:p.bubbleColor;
        if(slot>=0 && state_.Held()==slot) rgb=0x0078d4;
        auto brush=CreateSolidBrush(RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255));
        if(brush) {FillRect(dc,&r,brush);DeleteObject(brush);}
        if(slot<0) {
            auto ink=CreateSolidBrush(RGB(220,225,230));
            if(ink) {RECT inner{r.right/7,r.bottom/7,r.right-r.right/7,r.bottom-r.bottom/7};FillRect(dc,&inner,ink);DeleteObject(ink);}
            return;
        }
        const auto& b=p.bubbles[size_t(slot)];
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB((b.action.color>>16)&255,(b.action.color>>8)&255,b.action.color&255));
        auto font=CreateFontW(-std::max(1,int(r.bottom/4)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        const auto old=font?SelectObject(dc,font):nullptr;
        auto caption=Caption(b.action);RECT text=r;text.left+=6;text.right-=b.pinned||p.allPinned?17:6;
        auto& icon=nodes_[size_t(slot+1)]->icon;
        if(icon.Valid()) {icon.DrawGdi(dc,r.bottom/2,r.bottom/2,r.bottom/2);text.left+=r.bottom*3/4;}
        else if(!b.action.icon.empty()) {
            auto glyph=CreateFontW(-std::max(1,int(r.bottom* .42)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,b.action.iconFont.c_str());
            if(glyph) {auto saved=SelectObject(dc,glyph);RECT box{4,0,r.bottom*3/4,r.bottom};DrawTextW(dc,b.action.icon.c_str(),-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,saved);DeleteObject(glyph);}
            text.left+=r.bottom*3/4;
        }
        DrawTextW(dc,caption.c_str(),-1,&text,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        if(font) {SelectObject(dc,old);DeleteObject(font);}
        if(b.pinned||p.allPinned) {
            auto dot=CreateSolidBrush(RGB(0,120,212));
            if(dot) {auto saved=SelectObject(dc,dot);auto pen=SelectObject(dc,GetStockObject(NULL_PEN));Ellipse(dc,r.right-12,r.bottom/2-3,r.right-6,r.bottom/2+3);SelectObject(dc,pen);SelectObject(dc,saved);DeleteObject(dot);}
        }
    }
    bool InputPending()const noexcept{
        return contacts_.Busy()||state_.Pressed()||state_.Held()>=0||state_.NextDeadline().has_value()||momentum_.Active();
    }
    std::optional<uint64_t> NextTick(uint64_t now)const{
        const auto& p=state_.Profile();
        if(closing_||suppressed_||!p.enabled)return {};
        auto due=OverlayOpacityDeadline(now,activity_,uint64_t(std::ceil(std::clamp(p.idleMs,0.,10000.))),
            contacts_.Busy()||momentum_.Active()||state_.Expanded(),opacity_,p.opacity,p.idleOpacity);
        if(!twoMain_)if(auto next=state_.NextDeadline())OverlayEarlier(due,*next);
        if(!contacts_.Busy()&&momentum_.Active())OverlayEarlier(due,now+OverlayAnimationMs);
        if(refreshPending_)OverlayEarlier(due,now);
        if(InputPending()&&!TargetValid())OverlayEarlier(due,now);
        for(size_t j=1;j<nodes_.size();++j)
            if(nodes_[j]->progress!=(state_.Visible(j-1)?1.:0.)){
                OverlayEarlier(due,now+OverlayAnimationMs);break;
            }
        return due;
    }
    void Refresh() {
        if(closing_ || refreshing_) {refreshPending_=true;return;}
        refreshing_=true;refreshPending_=false;
        const auto& p=state_.Profile();const auto anchor=state_.Position();const double scale=Scale(anchor);
        for(size_t i=0;i<nodes_.size();++i) {
            auto& n=*nodes_[i];
            const bool permitted=!suppressed_ && p.enabled;
            const bool target=permitted && (i==0 || state_.Visible(i-1));
            if(!permitted) n.progress=0;
            else if(i==0) n.progress=1;
            const bool visible=permitted && (target || n.progress>0);
            if(i>0 && target && n.progress==0) n.progress=.01;
            if(!visible) {
                if(n.shown) {n.shown=false;n.host.Hide();}
                Detach(n);n.icon={};n.iconLoaded=false;continue;
            }
            if(i && !n.iconLoaded) {n.icon=RasterIcon::Load(p.bubbles[i-1].action.iconPath);n.iconLoaded=true;}
            POINT at=i==0?anchor:input::ArkBubblePosition(p,p.bubbles[i-1],anchor,scale);
            const double dpi=Scale(at);
            const int height=std::max(1,int(std::ceil((i==0?p.size:48)*dpi)));
            const double widthDip=i==0?p.size:std::clamp(double(Caption(p.bubbles[i-1].action).size())*8+30+((n.icon.Valid()||!p.bubbles[i-1].action.icon.empty())?30:0),48.,240.);
            const int width=std::max(1,int(std::ceil(widthDip*dpi)));
            at=input::ArkBound(at,Area(at),width,height);
            RECT next{at.x,at.y,at.x+width,at.y+height};
            if(!EqualRect(&n.rect,&next)) {
                SetWindowPos(n.host.Window(),HWND_TOPMOST,next.left,next.top,width,height,SWP_NOACTIVATE);
                const int radius=std::max(2,int(height*(i==0?.72:.5)));
                auto region=CreateRoundRectRgn(0,0,width+1,height+1,radius,radius);
                if(region && !SetWindowRgn(n.host.Window(),region,TRUE)) DeleteObject(region);
                n.rect=next;
            }
            if(!n.shown) n.shown=n.host.Show();
            if(!n.shown) continue;
            const int slot=int(i)-1;
            if(render_ && glass_ && !n.failed) {
                auto monitor=MonitorFromWindow(n.host.Window(),MONITOR_DEFAULTTONEAREST);
                if(n.attached && n.monitor!=monitor) Detach(n);
                auto style=*glass_;style.insetDip=0;style.radiusDip=float(i==0?p.size*.36:12);
                style.opacity=float(Opacity(slot));
                if(!n.attached) {
                    SetLayered(n,false);
                    n.attached=render_->Attach(n.host.Window(),style,[this,slot](ID2D1DeviceContext2* dc){DrawGlass(slot,dc);});
                    n.monitor=monitor;if(!n.attached) n.failed=true;
                }
                if(n.attached) {render_->SetStyle(n.host.Window(),style);render_->Invalidate(n.host.Window());if(wake_) wake_();}
            }
            if(!n.attached) {
                SetLayered(n,true);
                if(n.layered) SetLayeredWindowAttributes(n.host.Window(),0,BYTE(std::clamp(std::lround(Opacity(slot)*255),1L,255L)),LWA_ALPHA);
                InvalidateRect(n.host.Window(),nullptr,FALSE);
            }
        }
        refreshing_=false;
        if(!nodes_.empty())nodes_.front()->host.WakeTick();
    }
public:
    ~ArkWindow(){closing_=true;state_.Cancel(Emit());for(auto& n:nodes_) {Detach(*n);n->host.Close();}}
    void ConfigureRender(render::RenderHost& host,std::optional<render::GlassStyle> glass,std::function<void()> wake) {render_=&host;glass_=glass;wake_=std::move(wake);}
    bool HandleRenderFailure(HWND window) {
        for(auto& n:nodes_) if(n->host.Window()==window) {Detach(*n);n->failed=true;Refresh();return true;}return false;
    }
    bool Build(input::ArkProfile profile) {
        WakeInput();ResetMotion();
        const auto area=Area({0,0});const double scale=Scale({area.left,area.top});
        auto position=profile.position.value_or(POINT{area.left+LONG(200*scale),area.top+LONG(300*scale)});
        state_.Configure(std::move(profile),position,Emit());Bound();state_.InitializeFixed(Scale(state_.Position()));
        for(size_t i=0;i<=state_.Profile().bubbles.size();++i) {
            auto node=std::make_unique<Node>();const int slot=int(i)-1;
            node->host.Down=[this,slot](POINT p,uint64_t now){
                if(!TargetValid() || suppressed_ || (slot>=0 && (!state_.Visible(size_t(slot)) || nodes_[size_t(slot+1)]->progress<.75)) || !contacts_.Begin(slot)) return false;
                PersistMain();WakeInput();momentum_.Reset(p,now);const auto dpi=Scale(p);shake_.Reset(p.x/dpi,p.y/dpi,now);
                const bool accepted=state_.Down(slot,p,Scale(state_.Position()),now,Emit());
                if(!accepted) contacts_.End(slot);Refresh();return accepted;
            };
            node->host.Move=[this,slot](POINT p){
                if(!contacts_.Owns(slot) || twoMain_ || !TargetValid()) return;
                WakeInput();state_.Move(p,Scale(state_.Position()),Emit());
                if(slot==-1 && state_.Dragging()) {
                    const auto now=GetTickCount64();const double dpi=Scale(p);
                    if(state_.Profile().shake && shake_.Add(p.x/dpi,p.y/dpi,now)) {Enable(false);return;}
                    momentum_.Sample(p,now);
                } else SnapBubble(slot);
                Bound();Refresh();
            };
            node->host.Up=[this,slot](POINT p,uint64_t now){
                if(!contacts_.Owns(slot) || twoMain_) return;
                contacts_.End(slot);if(!TargetValid()) {CancelInput();Refresh();return;}
                WakeInput();state_.Move(p,Scale(state_.Position()),Emit());
                if(slot==-1 && state_.Dragging()) {momentum_.Sample(p,now);momentum_.Release(now,Scale(state_.Position()));}
                else SnapBubble(slot);
                state_.Up(now,GetDoubleClickTime(),Emit());Bound();if(slot>=0&&bubbleDirty_){bubbleDirty_=false;Persist(slot);}if(!momentum_.Active())PersistMain();Refresh();
            };
            node->host.Cancelled=[this,slot]{if(!closing_ && contacts_.Owns(slot)) {CancelInput();refreshPending_=true;}};
            node->host.DisplayChanged=[this]{Bound();Refresh();};
            node->host.Paint=[this,slot](HDC dc,RECT r){Draw(slot,dc,r);};
            if(i==0) {
                node->host.TwoBegin=[this]{if(!contacts_.Owns(-1) || !TargetValid()) return;twoMain_=true;WakeInput();state_.Cancel(Emit());momentum_.Reset(state_.Position(),GetTickCount64());Refresh();};
                node->host.TwoMove=[this](LONG x,LONG y){if(!twoMain_ || !contacts_.Owns(-1) || !TargetValid()) return;WakeInput();auto p=state_.Position();p.x+=x;p.y+=y;state_.SetPosition(p);Bound();mainDirty_=true;Refresh();};
                node->host.TwoEnd=[this]{if(twoMain_) {twoMain_=false;contacts_.End(-1);Bound();PersistMain();Refresh();}};
                node->host.TickDeadline=[this](uint64_t now){return NextTick(now);};
                node->host.Tick=[this](uint64_t now){
                    if(!TargetValid()&&InputPending()) CancelInput();
                    if(!twoMain_) state_.Tick(now,Scale(state_.Position()),Emit());
                    if(!contacts_.Busy() && momentum_.Active()) {
                        auto pos=state_.Position();const auto delta=momentum_.Step(now);pos.x+=delta.x;pos.y+=delta.y;
                        state_.SetPosition(pos);Bound();const auto bounded=state_.Position();
                        if(bounded.x!=pos.x || bounded.y!=pos.y) momentum_.Reset(bounded,now);
                        if(delta.x||delta.y) refreshPending_=true;if(!momentum_.Active())PersistMain();
                    }
                    for(size_t j=1;j<nodes_.size();++j) {
                        auto& n=*nodes_[j];const double goal=state_.Visible(j-1)?1:0;
                        const double progress=input::ArkEase(n.progress,goal,goal>.5?.25:.22);
                        if(progress!=n.progress) {n.progress=progress;refreshPending_=true;}
                    }
                    const auto& p=state_.Profile();
                    const double target=contacts_.Busy()||momentum_.Active()||state_.Expanded()||now<activity_||double(now-activity_)<p.idleMs?p.opacity:p.idleOpacity;
                    const double next=std::abs(target-opacity_)<.003?target:opacity_+(target-opacity_)*.2;
                    if(next!=opacity_) {opacity_=next;refreshPending_=true;}
                    if(refreshPending_) Refresh();
                };
            }
            if(!node->host.Create(instance_,state_.Profile().mouse)) return false;
            SetWindowTextW(node->host.Window(),i==0?L"TouchToys Native Ark":L"TouchToys Native Ark Bubble");
            nodes_.push_back(std::move(node));
        }
        Refresh();return true;
    }
    bool Create(HINSTANCE instance,std::vector<input::ArkProfile> profiles,std::shared_ptr<const std::atomic_bool> profileAvailability,
        std::function<bool(const input::ArkEvent&,const input::BallBinding*,POINT,bool,HWND,DWORD)> action) {
        if(profiles.empty()) return false;
        instance_=instance;profiles_=std::move(profiles);profileAvailability_=std::move(profileAvailability);action_=std::move(action);
        foreground_=GetForegroundWindow();GetWindowThreadProcessId(foreground_,&foregroundPid_);profilesAvailable_=ProfilesAvailable();
        profileIndex_=size_t(input::ArkSelectedProfile(input::SelectProfile(profiles_,input::WindowIdentities(foreground_),profilesAvailable_)));
        return Build(profiles_[profileIndex_]);
    }
    void PollForeground(){ApplyForeground(input::ReadForegroundSnapshot());}
    void ApplyForeground(const input::ForegroundSnapshot& snapshot) {
        const auto window=snapshot.window;const auto pid=snapshot.pid;
        if(!window || !pid) {CancelInput();Refresh();return;}
        const bool profilesAvailable=ProfilesAvailable();
        if(pid==GetCurrentProcessId() && profilesAvailable==profilesAvailable_) {CancelInput();Refresh();return;}
        if(window==foreground_ && pid==foregroundPid_ && profilesAvailable==profilesAvailable_) return;
        CancelInput();for(auto& n:nodes_) n->host.Cancel();
        foreground_=window;foregroundPid_=pid;profilesAvailable_=profilesAvailable;
        const auto next=size_t(input::ArkSelectedProfile(input::SelectProfile(profiles_,snapshot.identities,profilesAvailable)));
        if(next==profileIndex_) {Refresh();return;}
        profiles_[profileIndex_]=state_.Profile();profiles_[profileIndex_].position=state_.Position();
        closing_=true;for(auto& n:nodes_) {Detach(*n);n->host.Close();}nodes_.clear();closing_=false;
        profileIndex_=next;
        if(!Build(profiles_[profileIndex_])) {closing_=true;for(auto& n:nodes_) {Detach(*n);n->host.Close();}nodes_.clear();closing_=false;}
    }
    void Suppress(bool value) {
        if(value==suppressed_) return;
        suppressed_=value;if(value) CancelInput();else WakeInput();Refresh();
    }
    void ConfigurePersistence(std::function<void(const input::ArkProfile&,POINT,int)> fn){persist_=std::move(fn);}
    void Enable(bool value) {
        if(!value) CancelInput();
        const bool changed=state_.Profile().enabled!=value;state_.SetEnabled(value);if(changed)Persist(-2);WakeInput();Refresh();
    }
    bool RequestedVisible()const{return state_.Profile().enabled;}
    bool Displayed()const{return !nodes_.empty()&&nodes_.front()->shown&&IsWindowVisible(nodes_.front()->host.Window());}
    bool PresentationIdle()const{return !InputPending()&&!state_.Expanded();}
    POINT PresentationPosition()const{return state_.Position();}
    RECT PresentationArea()const{return Area(state_.Position());}
    double PresentationScale()const{return Scale(state_.Position());}
    const input::ArkProfile& PresentationConfig()const{return state_.Profile();}
    bool PresentationHidden()const{
        return !nodes_.empty()&&std::all_of(nodes_.begin(),nodes_.end(),[](const auto& n){return !n->shown&&!n->attached&&n->host.HiddenConfirmed();});
    }
    bool SuspendPresentation(){Suppress(true);return PresentationHidden()&&PresentationIdle();}
    bool GlobalProfile()const noexcept{return profileIndex_==0;}
    void Toggle(){Enable(!state_.Profile().enabled);}
    void ToggleMenu(){if(!suppressed_ && state_.Profile().enabled){state_.ToggleMenu(Scale(state_.Position()));Refresh();}}
    void EnterMove(){if(!suppressed_){state_.EnterMove();if(!nodes_.empty())nodes_.front()->host.WakeTick();}}
};
}
