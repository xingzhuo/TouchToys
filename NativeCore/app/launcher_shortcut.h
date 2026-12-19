#pragma once
#include "../input/scan_input.h"
#include "../input/desktop_gate.h"
#include <optional>
#include <utility>
namespace touchtoys::app {
struct LauncherFocus {
    HWND window{};
    DWORD pid{},thread{},session{};
    uint64_t creation{};
    bool operator==(const LauncherFocus&)const=default;
    bool Valid()const noexcept{return window&&pid&&thread&&creation;}
};
inline bool LauncherFocusMatches(const LauncherFocus& expected,const LauncherFocus& actual,bool safe)noexcept{
    return safe&&expected.Valid()&&actual.Valid()&&expected==actual;
}
inline LauncherFocus ReadLauncherFocus(HWND window)noexcept{
    LauncherFocus focus{};
    if(!window||!IsWindow(window)||!IsWindowVisible(window)||IsIconic(window)||GetAncestor(window,GA_ROOT)!=window||
       window==GetShellWindow()||window==GetDesktopWindow())return {};
    focus.thread=GetWindowThreadProcessId(window,&focus.pid);
    if(!focus.thread||!focus.pid||focus.pid==GetCurrentProcessId())return {};
    DWORD session{};
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!ProcessIdToSessionId(focus.pid,&focus.session)||session!=focus.session)return {};
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,focus.pid);
    if(!process)return {};
    FILETIME creation{},exit{},kernel{},user{};
    const bool live=WaitForSingleObject(process,0)==WAIT_TIMEOUT&&GetProcessTimes(process,&creation,&exit,&kernel,&user);
    CloseHandle(process);
    if(!live)return {};
    focus.creation=(uint64_t(creation.dwHighDateTime)<<32)|creation.dwLowDateTime;focus.window=window;
    DWORD pid{};
    if(GetWindowThreadProcessId(window,&pid)!=focus.thread||pid!=focus.pid)return {};
    return focus;
}
inline LauncherFocus CaptureLauncherFocus()noexcept{
    input::DesktopGate desktop;
    if(!desktop.CanInteract())return {};
    auto window=GetForegroundWindow();auto focus=ReadLauncherFocus(window);
    return GetForegroundWindow()==window?focus:LauncherFocus{};
}
inline bool KeyboardLauncherSupported(const input::CustomAction& action)noexcept{
    if(action.kind!=input::CustomKind::Shortcut||action.keys.empty()||action.keys.size()>32)return false;
    for(auto key:action.keys){
        if(key<8||key>=255||!input::SupportedInput(key)||input::BrightnessKey(key)||key==VK_PACKET||key==VK_PROCESSKEY)return false;
    }
    return true;
}
template<class Held> bool LauncherKeysNeutral(const input::CustomAction& action,Held held){
    if(!KeyboardLauncherSupported(action))return false;
    for(auto key:{VK_SHIFT,VK_CONTROL,VK_MENU,VK_LSHIFT,VK_RSHIFT,VK_LCONTROL,VK_RCONTROL,VK_LMENU,VK_RMENU,VK_LWIN,VK_RWIN})
        if(held(WORD(key)))return false;
    for(auto key:action.keys)if(held(key))return false;
    return true;
}
template<class Map> std::vector<INPUT> LauncherKeyboardPackets(const input::CustomAction& action,Map map){
    if(!KeyboardLauncherSupported(action))return {};
    std::vector<INPUT> packets;packets.reserve(action.keys.size()*2);
    for(auto key:action.keys)packets.push_back(input::KeyboardPacket(key,map(key),false));
    for(size_t i=action.keys.size();i>0;--i){auto up=packets[i-1];up.ki.dwFlags|=KEYEVENTF_KEYUP;packets.push_back(up);}
    return packets;
}
template<class Guard>
bool SendLauncherShortcut(const LauncherFocus& target,const input::CustomAction& action,Guard&& allowed,bool& cleanup){
    cleanup=true;
    if(!allowed())return false;
    auto held=[](WORD key){return (GetAsyncKeyState(key)&0x8000)!=0;};
    if(!LauncherFocusMatches(target,CaptureLauncherFocus(),true)||!LauncherKeysNeutral(action,held))return false;
    auto layout=GetKeyboardLayout(target.thread);
    auto packets=LauncherKeyboardPackets(action,[&](WORD key){return MapVirtualKeyExW(key,MAPVK_VK_TO_VSC_EX,layout);});
    if(packets.empty()||!LauncherFocusMatches(target,CaptureLauncherFocus(),true)||!LauncherKeysNeutral(action,held))return false;
    if(GetForegroundWindow()!=target.window||!allowed())return false;
    auto n=SendInput(UINT(packets.size()),packets.data(),sizeof(INPUT));
    if(n==packets.size())return true;
    const size_t downs=action.keys.size();
    if(n&&n<downs){
        // Release exactly accepted downs; reverse-order tail contains those keys.
        cleanup=SendInput(n,packets.data()+packets.size()-n,sizeof(INPUT))==n;
    }else if(n>=downs&&n<packets.size()){
        const auto remaining=UINT(packets.size()-n);
        cleanup=SendInput(remaining,packets.data()+n,sizeof(INPUT))==remaining;
    }
    return false;
}
}