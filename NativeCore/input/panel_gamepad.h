#pragma once
#include <windows.h>
#include <xinput.h>
#include <array>
#include <cmath>
#include <optional>
#include <cstdint>

namespace touchtoys::input {
enum class Nav { None, Up, Down, Left, Right, Choose, Close };
inline Nav PanelDirection(const XINPUT_GAMEPAD& input)noexcept{
    WORD buttons=input.wButtons;
    int x=bool(buttons&XINPUT_GAMEPAD_DPAD_RIGHT)-bool(buttons&XINPUT_GAMEPAD_DPAD_LEFT);
    int y=bool(buttons&XINPUT_GAMEPAD_DPAD_DOWN)-bool(buttons&XINPUT_GAMEPAD_DPAD_UP);
    if(!x&&!y){
        if(abs(input.sThumbLX)>abs(input.sThumbLY)&&abs(input.sThumbLX)>16000)x=input.sThumbLX>0?1:-1;
        else if(abs(input.sThumbLY)>16000)y=input.sThumbLY>0?-1:1;
    }
    return x>0?Nav::Right:x<0?Nav::Left:y>0?Nav::Down:y<0?Nav::Up:Nav::None;
}
class EventPanelGamepad {
    struct Pad {bool neutral{};WORD held{};Nav direction{};uint64_t repeat{};};
    std::array<Pad,XUSER_MAX_COUNT> pads_{};
public:
    void Reset()noexcept{pads_={};}
    Nav Feed(size_t index,const std::optional<XINPUT_GAMEPAD>& sample,uint64_t now)noexcept{
        if(index>=pads_.size())return Nav::None;
        auto& pad=pads_[index];
        if(!sample){pad={};return Nav::None;}
        const auto& g=*sample;const auto dir=PanelDirection(g);
        if(!pad.neutral){
            if(!g.wButtons&&g.bLeftTrigger<30&&g.bRightTrigger<30&&dir==Nav::None&&
                double(g.sThumbRX)*g.sThumbRX+double(g.sThumbRY)*g.sThumbRY<12000.*12000.)
                pad.neutral=true;
            return Nav::None;
        }
        const WORD pressed=WORD(g.wButtons&~pad.held);
        const auto previous=pad.direction;
        pad.held=g.wButtons;pad.direction=dir;
        if(dir==Nav::None)pad.repeat=0;
        else if(dir!=previous)pad.repeat=now+450;
        if(pressed&XINPUT_GAMEPAD_B)return Nav::Close;
        if(pressed&XINPUT_GAMEPAD_A)return Nav::Choose;
        if(dir==Nav::None)return Nav::None;
        if(dir!=previous)return dir;
        if(now>=pad.repeat){pad.repeat=now+125;return dir;}
        return Nav::None;
    }
    std::optional<uint64_t> NextDeadline()const noexcept{
        std::optional<uint64_t> next;
        for(const auto& p:pads_)if(p.neutral&&p.direction!=Nav::None&&p.repeat&&(!next||p.repeat<*next))next=p.repeat;
        return next;
    }
};
class PanelGamepad {
    struct Pad { bool connected{}; WORD held{}; Nav direction{}; ULONGLONG repeat{}; };
    std::array<Pad,XUSER_MAX_COUNT> pads_{};
public:
    Nav Read(HWND owner) {
        if (GetForegroundWindow()!=owner) return Nav::None;
        const auto now=GetTickCount64();
        for (DWORD index=0;index<pads_.size();++index) {
            XINPUT_STATE state{};
            auto& pad=pads_[index];
            if (XInputGetState(index,&state)!=ERROR_SUCCESS) { pad={}; continue; }
            auto& input=state.Gamepad;
            WORD buttons=input.wButtons;
            int x=(buttons&XINPUT_GAMEPAD_DPAD_RIGHT ? 1:0)-(buttons&XINPUT_GAMEPAD_DPAD_LEFT ? 1:0);
            int y=(buttons&XINPUT_GAMEPAD_DPAD_DOWN ? 1:0)-(buttons&XINPUT_GAMEPAD_DPAD_UP ? 1:0);
            if (!x && !y) {
                if (abs(input.sThumbLX)>abs(input.sThumbLY) && abs(input.sThumbLX)>16000)
                    x=input.sThumbLX>0 ? 1:-1;
                else if (abs(input.sThumbLY)>16000) y=input.sThumbLY>0 ? -1:1;
            }
            Nav dir=x>0 ? Nav::Right : x<0 ? Nav::Left : y>0 ? Nav::Down : y<0 ? Nav::Up : Nav::None;
            if (!pad.connected) { pad={true,buttons,dir,now+450}; continue; }
            auto pressed=buttons&~pad.held;
            Nav result=Nav::None;
            if (pressed&XINPUT_GAMEPAD_B) result=Nav::Close;
            else if (pressed&XINPUT_GAMEPAD_A) result=Nav::Choose;
            else if (dir!=Nav::None && (dir!=pad.direction || now>=pad.repeat)) {
                result=dir;
                pad.repeat=now+(dir==pad.direction ? 125:450);
            }
            pad.direction=dir; pad.held=buttons;
            if (result!=Nav::None) return result;
        }
        return Nav::None;
    }
};
}