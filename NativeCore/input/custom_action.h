#pragma once
#include <windows.h>
#include "input_packets.h"
#include "brightness.h"
#include "touch_keyboard.h"
#include <shellapi.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
namespace touchtoys::input {
enum class CustomKind { None, Shortcut, Launch, TouchKeyboard };
struct CustomAction {
    CustomKind kind{};
    std::wstring target;
    std::vector<WORD> keys;
    bool operator==(const CustomAction&) const=default;
    bool Valid() const noexcept { return kind!=CustomKind::None; }
};
inline CustomAction DecodeCustom(bool enabled,double kind,std::wstring_view command,const std::vector<int>& keys) {
    if(!enabled) return {};
    if(kind==2 && !command.empty() && command.size()<=32767 && command.find(L'\0')==std::wstring_view::npos)
        return {CustomKind::Launch,std::wstring(command),{}};
    std::vector<WORD> vk;
    if(kind==1) {
        if(command==L"TouchKeyboard") return {CustomKind::TouchKeyboard,{},{}};
        if(command==L"NotificationCenter") vk={VK_LWIN,'N'};
        else if(command==L"TaskView") vk={VK_LWIN,VK_TAB};
        else if(command==L"StartMenu") vk={VK_LWIN};
        else if(command==L"Desktop") vk={VK_LWIN,'D'};
        else if(command==L"NextApp") vk={VK_MENU,VK_TAB};
        else if(command==L"PreviousApp") vk={VK_MENU,VK_SHIFT,VK_TAB};
    } else if(kind==3 && keys.size()<=32) {
        for(auto k:keys) {
            if(!SupportedInput(k) && !BrightnessKey(static_cast<WORD>(k))) return {};
            if(k<1 || k>0x205) return {};
            if(std::find(vk.begin(),vk.end(),WORD(k))==vk.end()) vk.push_back(WORD(k));
        }
    }
    if(vk.empty()) return {};
    return {CustomKind::Shortcut,{},std::move(vk)};
}
inline bool DiscreteCommit(int edge,double distance) noexcept {
    return edge>=0 && edge<=4 && std::isfinite(distance) && distance >= (edge==2?48.:edge==1?18.:36.);
}
inline bool ExtendedKey(WORD key) noexcept {
    switch(key) {
    case VK_RCONTROL: case VK_RMENU: case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_NUMLOCK: case VK_DIVIDE: case VK_LWIN: case VK_RWIN: case VK_APPS: return true;
    default: return false;
    }
}
inline std::vector<INPUT> MakeShortcut(const std::vector<WORD>& keys) {
    std::vector<INPUT> out;
    for(auto key:keys) {
        if(BrightnessKey(key)) continue;
        if(key>=0x201 && key<=0x205) { out.push_back(MousePacket(key,false)); continue; }
        INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wVk=key;
        if(ExtendedKey(key)) i.ki.dwFlags=KEYEVENTF_EXTENDEDKEY;
        out.push_back(i);
    }
    for(auto it=keys.rbegin();it!=keys.rend();++it) {
        if(WheelInput(*it) || BrightnessKey(*it)) continue;
        if(*it>=0x201 && *it<=0x203) { out.push_back(MousePacket(*it,true)); continue; }
        INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wVk=*it;
        i.ki.dwFlags=KEYEVENTF_KEYUP|(ExtendedKey(*it)?KEYEVENTF_EXTENDEDKEY:0);
        out.push_back(i);
    }
    return out;
}
inline bool IsLockShortcut(const std::vector<WORD>& keys) noexcept {
    return keys.size()==2&&std::find(keys.begin(),keys.end(),WORD(0x4c))!=keys.end()&&
        (std::find(keys.begin(),keys.end(),WORD(VK_LWIN))!=keys.end()||std::find(keys.begin(),keys.end(),WORD(VK_RWIN))!=keys.end());
}
inline bool ExecuteCustom(const CustomAction& a) {
    if(a.kind==CustomKind::Shortcut&&IsLockShortcut(a.keys))return LockWorkStation()!=FALSE;
    if(a.kind==CustomKind::TouchKeyboard) return ToggleTouchKeyboard([]{return true;});
    if(a.kind==CustomKind::Shortcut) {
        const bool brightnessOk=ExecuteBrightness(a.keys);
        std::vector<WORD> keys;
        for(auto k:a.keys) if(SupportedInput(k) && (WheelInput(k) || !(GetAsyncKeyState(PhysicalKey(k))&0x8000))) keys.push_back(k);
        auto packets=MakeShortcut(keys);
        if(packets.empty()) return brightnessOk;
        const UINT n=SendInput(static_cast<UINT>(packets.size()),packets.data(),sizeof(INPUT));
        if(n==packets.size()) return brightnessOk;
        // Best-effort release of only keys whose down packets were accepted.
        if(n<keys.size()) {
            // Only release accepted, non-wheel downs. Wheel pulses have no up packet.
            std::vector<WORD> held;
            for(size_t j=0;j<n;++j) if(!WheelInput(keys[j])) held.push_back(keys[j]);
            auto cleanup=MakeShortcut(held);
            if(!held.empty()) SendInput(static_cast<UINT>(held.size()),cleanup.data()+held.size(),sizeof(INPUT));
        } else if(n<packets.size()) {
            SendInput(static_cast<UINT>(packets.size()-n),packets.data()+n,sizeof(INPUT));
        }
        return false;
    }
    if(a.kind==CustomKind::Launch) {
        std::wstring target=a.target;
        const auto first=target.find_first_not_of(L" \t\r\n"),last=target.find_last_not_of(L" \t\r\n");
        if(first==std::wstring::npos) return false;
        target=target.substr(first,last-first+1);
        if(target.find(L'!')!=std::wstring::npos && GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES &&
            _wcsnicmp(target.c_str(),L"shell:AppsFolder\\",17)!=0) target=L"shell:AppsFolder\\"+target;
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask=SEE_MASK_FLAG_NO_UI; info.lpVerb=L"open"; info.lpFile=target.c_str(); info.nShow=SW_SHOWNORMAL;
        return ShellExecuteExW(&info)!=FALSE;
    }
    return false;
}
}
