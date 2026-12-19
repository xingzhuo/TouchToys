#pragma once
#include <windows.h>
#include <cwchar>
#include <atomic>
namespace touchtoys::input {
// Match the legacy input policy: do not interact with secure desktops or
// the UAC consent process when the prompt is shown on the ordinary desktop.
class DesktopReleaseEvidence {
    std::atomic_bool failed_{};
public:
    void Record(bool clean)noexcept{if(!clean)failed_.store(true);}
    bool Confirmed()const noexcept{return !failed_.load();}
};
class DesktopGate {
    inline static DesktopReleaseEvidence processRelease_{};
    HWND foreground_{};
    bool consent_{},releaseFault_{};
public:
    bool ReleaseConfirmed()const noexcept{return !releaseFault_;}
    static bool ProcessReleaseConfirmed()noexcept{return processRelease_.Confirmed();}
    bool CanInteract() noexcept {
        HDESK desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
        if(!desktop) return false;
        wchar_t name[256]{};
        DWORD needed{};
        const bool ordinary=GetUserObjectInformationW(desktop,UOI_NAME,name,sizeof(name),&needed) &&
            CompareStringOrdinal(name,-1,L"Default",-1,TRUE)==CSTR_EQUAL;
        if(!CloseDesktop(desktop)){releaseFault_=true;processRelease_.Record(false);return false;}
        if(!ordinary) return false;
        const HWND current=GetForegroundWindow();
        if(current!=foreground_) {
            foreground_=current; consent_=false;
            DWORD pid{};
            if(current && GetWindowThreadProcessId(current,&pid) && pid) {
                HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
                if(process) {
                    wchar_t image[32768]{};
                    DWORD size=static_cast<DWORD>(sizeof(image)/sizeof(image[0]));
                    if(QueryFullProcessImageNameW(process,0,image,&size)) {
                        auto file=std::wcsrchr(image,L'\\');
                        consent_=CompareStringOrdinal(file?file+1:image,-1,L"consent.exe",-1,TRUE)==CSTR_EQUAL;
                    }
                    if(!CloseHandle(process)){releaseFault_=true;processRelease_.Record(false);foreground_=nullptr;return false;}
                }
            }
        }
        return !consent_;
    }
};
}
