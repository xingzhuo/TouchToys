#pragma once
#include <windows.h>
#include <vector>
namespace touchtoys::input {
inline bool SupportedInput(int k) noexcept { return (k>0 && k<256) || (k>=0x201 && k<=0x205); }
inline bool WheelInput(WORD k) noexcept { return k==0x204 || k==0x205; }
inline WORD PhysicalKey(WORD k) noexcept {
    switch(k) { case 0x201:return VK_LBUTTON; case 0x202:return VK_RBUTTON; case 0x203:return VK_MBUTTON; default:return k; }
}
inline INPUT MousePacket(WORD k,bool up) noexcept {
    INPUT i{}; i.type=INPUT_MOUSE;
    switch(k) {
    case 0x201: i.mi.dwFlags=up?MOUSEEVENTF_LEFTUP:MOUSEEVENTF_LEFTDOWN; break;
    case 0x202: i.mi.dwFlags=up?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_RIGHTDOWN; break;
    case 0x203: i.mi.dwFlags=up?MOUSEEVENTF_MIDDLEUP:MOUSEEVENTF_MIDDLEDOWN; break;
    case 0x204: case 0x205:
        if(!up) { i.mi.dwFlags=MOUSEEVENTF_WHEEL; i.mi.mouseData=k==0x204?120:static_cast<DWORD>(-120); }
        break;
    }
    return i;
}
}
