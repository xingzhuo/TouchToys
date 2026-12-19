#include "configured_supervisor.h"
#include "device_posture.h"
#include <filesystem>
#include <string_view>
#include <utility>

namespace {
using namespace touchtoys::app;
// Test-only observation. Never opens product settings, authenticates a
// production child, registers input, or starts a second process.
struct Observation{
    DevicePosture posture=DevicePosture::Unknown;
    bool sessionRevoked{},closed{};
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<Observation*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Observation*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self){
            if(msg==WM_SETTINGCHANGE&&lp&&IsPostureNotification(reinterpret_cast<const wchar_t*>(lp))){
                self->posture=ReadDevicePosture();return 0;
            }
            if(msg==WM_WTSSESSION_CHANGE||msg==WM_POWERBROADCAST){
                if(RevokesPostureSession(msg,wp))self->sessionRevoked=true;
                return msg==WM_POWERBROADCAST?TRUE:0;
            }
            if(msg==WM_CLOSE||msg==WM_QUERYENDSESSION){self->closed=true;return msg==WM_QUERYENDSESSION?TRUE:0;}
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
struct Window{
    Observation state;
    HWND hwnd{};
    bool registered{};
    Window(bool session){
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TouchToys.Core.Footprint.Fixture";wc.lpfnWndProc=Observation::Proc;
        if(!RegisterClassW(&wc))return;
        state.posture=ReadDevicePosture();
        hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,&state);
        if(hwnd&&session)registered=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    }
    ~Window(){if(registered)WTSUnRegisterSessionNotification(hwnd);if(hwnd)DestroyWindow(hwnd);}
    bool Pump(){
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT){state.closed=true;break;}
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        return !state.closed&&!state.sessionRevoked;
    }
};
struct Sandbox{
    std::filesystem::path rootDirectory,directory,file;
    bool created{},childCreated{};
    ~Sandbox(){if(childCreated){DeleteFileW(file.c_str());RemoveDirectoryW(directory.c_str());}if(created)RemoveDirectoryW(rootDirectory.c_str());}
    bool Start(){
        wchar_t root[MAX_PATH+1]{};const auto n=GetTempPathW(MAX_PATH,root);
        if(!n||n>=MAX_PATH)return false;
        rootDirectory=std::filesystem::path(root)/(L"TouchToys.CoreFootprint."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64()));
        directory=rootDirectory/L"watched";
        file=directory/L"settings.json";
        if(!CreateDirectoryW(rootDirectory.c_str(),nullptr))return false;
        created=true;
        if(!CreateDirectoryW(directory.c_str(),nullptr))return false;
        childCreated=true;
        HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        constexpr char data[]=R"({"RunOnlyInTabletMode":true})";
        DWORD count{};const bool written=WriteFile(h,data,sizeof(data)-1,&count,nullptr)&&count==sizeof(data)-1&&FlushFileBuffers(h);
        return CloseHandle(h)&&written;
    }
};
int Wait(Window& window){
    const auto end=GetTickCount64()+15000;
    for(;;){
        const auto now=GetTickCount64();if(now>=end)return 0;
        const auto result=MsgWaitForMultipleObjectsEx(0,nullptr,DWORD(end-now),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_TIMEOUT)return 0;
        if(result!=WAIT_OBJECT_0||!window.Pump())return 4;
    }
}
int Watch(Window& window){
    Sandbox sandbox;if(!sandbox.Start())return 3;
    CoreConfigWatch watch(sandbox.file);if(!watch.Start())return 3;
    ConfiguredSupervisor supervisor(watch);
    // Synthetic laptop policy for idle-only fixture; the actual OEM metric
    // is observed but never used to allow any child creation.
    if(!supervisor.Authorize(true,true))return 3;
    supervisor.Posture(DevicePosture::Laptop);
    bool launchAttempt=false;
    auto noLaunch=[&](auto&){launchAttempt=true;return false;};
    auto pump=[&]{return window.Pump();};
    if(!supervisor.Step(0,pump,noLaunch,noLaunch)||supervisor.Phase()!=FeaturePhase::Dormant)return 4;
    const auto reads=watch.Reads();const auto end=GetTickCount64()+15000;
    while(GetTickCount64()<end){
        const auto now=GetTickCount64();if(now>=end)break;
        if(!supervisor.Step(DWORD(end-now),pump,noLaunch,noLaunch)||launchAttempt||supervisor.HasChild()||
            supervisor.Starts()||supervisor.Phase()!=FeaturePhase::Dormant||!window.Pump())return 4;
    }
    return watch.Reads()==reads?0:6;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR command,int){
    try{
        std::wstring_view mode(command?command:L"");
        while(!mode.empty()&&(mode.front()==L' '||mode.front()==L'\t'||mode.front()==L'"'))mode.remove_prefix(1);
        while(!mode.empty()&&(mode.back()==L' '||mode.back()==L'\t'||mode.back()==L'"'))mode.remove_suffix(1);
        if(mode!=L"--window"&&mode!=L"--posture"&&mode!=L"--config")return 2;
        Window window(mode!=L"--window");
        if(!window.hwnd||(mode!=L"--window"&&!window.registered)||!window.Pump())return 3;
        return mode==L"--config"?Watch(window):Wait(window);
    }catch(...){return 4;}
}
