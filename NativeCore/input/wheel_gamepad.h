#pragma once
#include "ball_gesture.h"
#include <xinput.h>
namespace touchtoys::input {
inline int WheelDirection(WORD buttons,SHORT x,SHORT y) noexcept {
    const int dx=bool(buttons&XINPUT_GAMEPAD_DPAD_RIGHT)-bool(buttons&XINPUT_GAMEPAD_DPAD_LEFT);
    const int dy=bool(buttons&XINPUT_GAMEPAD_DPAD_DOWN)-bool(buttons&XINPUT_GAMEPAD_DPAD_UP);
    if(dx||dy) return BallDirection(dx,dy);
    return double(x)*x+double(y)*y<12000.*12000.?-1:BallDirection(x,-double(y));
}
struct WheelNavigation {int direction=-1,commit=-1;bool cancel{};};
class WheelMenuSelection {
    int selected_=-1;
public:
    void Reset() noexcept {selected_=-1;}
    WheelNavigation Feed(int direction,WORD pressed,bool confirmWithA) noexcept {
        if(pressed&XINPUT_GAMEPAD_B) {Reset();return {-1,-1,true};}
        if(direction>=0 && direction<8) selected_=direction;
        if((pressed&XINPUT_GAMEPAD_A) || (direction<0 && !confirmWithA)) {
            const int result=selected_;Reset();return {direction,result,false};
        }
        return {direction,-1,false};
    }
};
using WheelPadSamples=std::array<std::optional<XINPUT_GAMEPAD>,XUSER_MAX_COUNT>;
using WheelReserved=std::array<uint32_t,XUSER_MAX_COUNT>;
class WheelGamepad {
    struct Pad {bool neutral{};WORD held{};};
    std::array<Pad,XUSER_MAX_COUNT> pads_{};
    int owner_=-1;
    WheelMenuSelection menu_;
public:
    void Reset() noexcept {pads_={};owner_=-1;menu_.Reset();}
    void Prefer(size_t i) noexcept {
        if(i<pads_.size()){owner_=int(i);pads_[i].neutral=true;}
    }
    WheelNavigation ReadSamples(const WheelPadSamples& samples,const WheelReserved& reserved,bool confirmWithA) {
        WheelNavigation result;
        for(size_t i=0;i<pads_.size();++i) {
            auto& pad=pads_[i];
            if(!samples[i]) {
                pad={};if(owner_==int(i)){Reset();return {-1,-1,true};}continue;
            }
            const auto& g=*samples[i];
            const WORD buttons=WORD(g.wButtons&~reserved[i]);
            const bool triggers=(g.bLeftTrigger>=30&&!(reserved[i]&0x10000u))||
                (g.bRightTrigger>=30&&!(reserved[i]&0x20000u));
            int direction=WheelDirection(buttons,g.sThumbLX,g.sThumbLY);
            if(direction<0)direction=WheelDirection(0,g.sThumbRX,g.sThumbRY);
            if(!pad.neutral){pad.neutral=!buttons&&!triggers&&direction<0;pad.held=buttons;continue;}
            const WORD pressed=WORD(buttons&~pad.held);pad.held=buttons;
            if(owner_<0&&(direction>=0||pressed&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_B)))owner_=int(i);
            if(owner_==int(i))result=menu_.Feed(direction,pressed,confirmWithA);
        }
        return result;
    }
    WheelNavigation Read(bool confirmWithA) {
        WheelPadSamples samples;
        for(DWORD i=0;i<samples.size();++i){
            XINPUT_STATE state{};
            if(XInputGetState(i,&state)==ERROR_SUCCESS)samples[i]=state.Gamepad;
        }
        return ReadSamples(samples,{},confirmWithA);
    }
};
}