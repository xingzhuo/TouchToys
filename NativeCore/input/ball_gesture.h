#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include "custom_action.h"
#include "gesture_settings_defaults.h"
namespace touchtoys::input {
using BallActionId = gesture_defaults::BallActionId;
inline constexpr int BallSlot(BallActionId action) noexcept {return static_cast<int>(action);}
inline constexpr BallActionId BallTapAction(int taps) noexcept {
    return taps<=0?BallActionId::None:taps==1?BallActionId::Tap:taps==2?BallActionId::DoubleTap:BallActionId::TripleTap;
}
static_assert(BallSlot(BallActionId::Tap)==gesture_defaults::BallDirectionCount);
static_assert(BallSlot(BallActionId::Hold)+1==gesture_defaults::BallActionCount);
struct BallBinding {
    bool enabled{};
    std::wstring command,label,icon,iconPath,iconFont=L"Segoe Fluent Icons";
    unsigned appearance=3,color=0xffffff;
    double textOpacity=.8;
    CustomAction custom;
};
struct BallConfig {
    bool enabled=true,mouse=true,cancelOutside=false,shakeToClose=true,confirmWithA=false;
    double size=58,holdMs=200,cancelRadius=2,opacity=1,idleOpacity=.2,idleMs=2000;
    std::optional<POINT> position;
    std::array<BallBinding,gesture_defaults::BallActionCount> actions{};
    BallConfig() {
        constexpr const wchar_t* names[]={L"TaskView",L"ControlCenter",L"NextApp",L"AppSettings",L"Desktop",L"ArkToggle",L"PreviousApp",L"VirtualDial",L"ControlCenter",L"",L"",L"Move",L"Wheel"};
        static_assert(std::size(names)==gesture_defaults::BallActionCount);for(size_t i=0;i<actions.size();++i) {
            actions[i].command=names[i];actions[i].enabled=*names[i]!=0;
            actions[i].custom=DecodeCustom(actions[i].enabled,1,names[i],{});
        }
    }
};
struct BallProfile {std::wstring target;std::array<BallBinding,gesture_defaults::BallActionCount> actions;};
inline unsigned BallTextColor(std::wstring_view color) noexcept {
    if(color.size()!=7 || color[0]!=L'#') return 0xffffff;
    unsigned result=0;for(wchar_t c:color.substr(1)) {
        unsigned v=c>=L'0'&&c<=L'9'?unsigned(c-L'0'):c>=L'a'&&c<=L'f'?unsigned(c-L'a'+10):c>=L'A'&&c<=L'F'?unsigned(c-L'A'+10):16;
        if(v>15) return 0xffffff;result=(result<<4)|v;
    }
    return result;
}
inline std::wstring BallIconFont(std::wstring_view value) {
    return value==L"Segoe MDL2 Assets" || value==L"Segoe UI Symbol"?std::wstring(value):L"Segoe Fluent Icons";
}
inline bool BallSuppressed(bool live,bool center,bool stage,bool overview) noexcept {
    return !live || center || stage || overview;
}
inline double BallOpacity(const BallConfig& c,uint64_t now,uint64_t activity,bool active) noexcept {
    return active || now<activity || double(now-activity)<c.idleMs?c.opacity:c.idleOpacity;
}
inline int BallDirection(double x,double y) noexcept {
    if(!std::isfinite(x)||!std::isfinite(y)) return -1;
    return int(std::floor((std::atan2(x,-y)*180/std::numbers::pi+382.5)/45))%gesture_defaults::BallDirectionCount;
}
inline POINT BallConstrain(POINT p,RECT r,double scale,double radius=110) noexcept {
    if(!std::isfinite(scale)||scale<=0||r.right<=r.left||r.bottom<=r.top) return p;
    const auto pad=std::ceil(radius*scale);
    const auto x=LONG(std::min(pad,double(r.right-r.left)/2));
    const auto y=LONG(std::min(pad,double(r.bottom-r.top)/2));
    return {std::clamp(p.x,r.left+x,r.right-x),std::clamp(p.y,r.top+y,r.bottom-y)};
}
// Pure input state; callback may synchronously enter Move or Wheel for slots 11/12.
class BallGesture {
    POINT center_{},start_{},origin_{},offset_{};
    double scale_=1,holdMs_=200,cancelRadius_=2;
    bool cancelOutside_{},pressed_{},moving_{},armed_{},wheel_{},consumed_{};
    std::optional<POINT> anchor_;
    double anchorScale_=1;
    int selected_=-1,taps_{};
    uint64_t started_{},deadline_{};
    double Distance(POINT a,POINT b) const noexcept {return std::hypot(double(a.x)-b.x,double(a.y)-b.y)/scale_;}
public:
    void Configure(const BallConfig& c) {Cancel();holdMs_=c.holdMs;cancelOutside_=c.cancelOutside;cancelRadius_=c.cancelRadius;}
    POINT Center() const noexcept {return center_;}
    void Position(POINT p,double scale) noexcept {center_=p;if(std::isfinite(scale)&&scale>0) scale_=scale;}
    bool Pressed() const noexcept {return pressed_;}
    bool Idle() const noexcept {return !pressed_ && !wheel_ && !taps_;}
    bool Wheel() const noexcept {return wheel_;}
    bool Moving() const noexcept {return moving_;}
    int Selected() const noexcept {return selected_;}
    void SelectWheel(int direction) noexcept {if(wheel_ && !pressed_ && direction>=0 && direction<gesture_defaults::BallDirectionCount) selected_=direction;}
    void EnterMove() noexcept {moving_=pressed_;armed_=!pressed_;consumed_=pressed_;CloseWheel();}
    void OpenWheel(RECT screen) noexcept {
        if(wheel_) return;
        anchor_=center_;anchorScale_=scale_;center_=BallConstrain(center_,screen,scale_);
        wheel_=true;selected_=-1;taps_=0;deadline_=0;
    }
    void OpenExternalWheel(POINT p,double scale,RECT screen) noexcept {
        Cancel();anchor_=center_;anchorScale_=scale_;Position(p,scale);
        center_=BallConstrain(center_,screen,scale_);wheel_=true;selected_=-1;
    }
    void CloseWheel() noexcept {
        if(anchor_) {center_=*anchor_;scale_=anchorScale_;anchor_.reset();}
        wheel_=false;selected_=-1;
    }
    void Cancel() noexcept {CloseWheel();pressed_=moving_=armed_=consumed_=false;taps_=0;deadline_=0;}
    std::optional<uint64_t> NextDeadline()const noexcept{
        if(pressed_&&!wheel_&&!moving_&&!consumed_)
            return started_+uint64_t(std::ceil(std::clamp(holdMs_,0.,3000.)));
        if(!pressed_&&taps_)return deadline_;
        return {};
    }
    template<class Emit> void Tick(uint64_t now,Emit emit) {
        if(pressed_ && !wheel_ && !moving_ && !consumed_ && now>=started_ && double(now-started_)>=holdMs_) {
            consumed_=true;taps_=0;deadline_=0;emit(BallSlot(BallActionId::Hold));
        } else if(!pressed_ && taps_ && now>=deadline_) {
            const int n=taps_;taps_=0;deadline_=0;emit(BallSlot(BallTapAction(n)));
        }
    }
    template<class Emit> bool Down(POINT p,uint64_t now,Emit emit) {
        if(pressed_) return false;
        if(wheel_ && Distance(p,center_)>150) {CloseWheel();return false;}
        if(!wheel_ && Distance(p,center_)>35) return false;
        Tick(now,emit);pressed_=true;start_=p;origin_=center_;started_=now;
        offset_={p.x-center_.x,p.y-center_.y};
        moving_=armed_;armed_=false;consumed_=moving_;
        if(wheel_ && Distance(p,center_)>43) selected_=BallDirection(double(p.x)-origin_.x,double(p.y)-origin_.y);
        return true;
    }
    template<class Emit> void Move(POINT p,Emit emit) {
        if(!pressed_) return;
        if(!wheel_ && !moving_ && !consumed_ && Distance(p,start_)>12) {
            consumed_=true;taps_=0;deadline_=0;emit(BallSlot(BallActionId::Drag));
        }
        if(moving_) center_={p.x-offset_.x,p.y-offset_.y};
        else if(wheel_) {
            const double r=Distance(p,origin_);
            if(cancelOutside_ && r>110*cancelRadius_) {CloseWheel();consumed_=true;}
            else selected_=r>48?BallDirection(double(p.x)-origin_.x,double(p.y)-origin_.y):-1;
        }
    }
    template<class Emit> void Up(POINT p,uint64_t now,uint32_t doubleClick,Emit emit) {
        if(!pressed_) return;
        Move(p,emit);pressed_=false;
        if(moving_) {moving_=false;return;}
        if(wheel_) {
            const int slot=selected_;CloseWheel();if(slot>=0) emit(slot);
        } else if(!consumed_) {
            if(++taps_==3) {taps_=0;deadline_=0;emit(BallSlot(BallActionId::TripleTap));}
            else deadline_=now+doubleClick;
        }
    }
};
}
