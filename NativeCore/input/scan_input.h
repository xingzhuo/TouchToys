#pragma once
#include "custom_action.h"
#include <array>
#include <optional>
namespace touchtoys::input {
inline INPUT KeyboardPacket(WORD key,UINT scan,bool up) noexcept {
    INPUT packet{};packet.type=INPUT_KEYBOARD;
    const bool useScan=(scan&0xffu)!=0&&key!=VK_PAUSE&&(scan&0xff00u)!=0xe100u;
    packet.ki.wVk=useScan?0:key;
    packet.ki.wScan=useScan?WORD(scan&0xffu):0;
    packet.ki.dwFlags=(up?KEYEVENTF_KEYUP:0)|(useScan?KEYEVENTF_SCANCODE:0)|
        (((scan&0xff00u)==0xe000u||ExtendedKey(key))?KEYEVENTF_EXTENDEDKEY:0);
    return packet;
}
inline UINT ForegroundScan(WORD key) noexcept {
    const auto thread=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
    const HKL layout=GetKeyboardLayout(thread);
    return MapVirtualKeyExW(key,MAPVK_VK_TO_VSC_EX,layout);
}
// Cache the actual accepted down packet; repeats and releases must use the
// original scan code even when the foreground keyboard layout changes.
class ScanPacketCache {
    std::array<std::optional<INPUT>,256> active_{};
public:
    template<class Map,class Deliver> bool Send(WORD key,bool down,Map map,Deliver deliver) {
        if(!SupportedInput(key)||(!down&&WheelInput(key)))return false;
        if(key>=0x201)return deliver(MousePacket(key,!down));
        auto& saved=active_[key];
        if(down){
            INPUT packet=saved?*saved:KeyboardPacket(key,map(key),false);
            if(!deliver(packet))return false;
            saved=packet;return true;
        }
        if(!saved)return false;
        auto packet=*saved;packet.ki.dwFlags|=KEYEVENTF_KEYUP;
        if(!deliver(packet))return false;
        saved.reset();return true;
    }
};
}