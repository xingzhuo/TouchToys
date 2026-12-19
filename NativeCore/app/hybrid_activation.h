#pragma once
#include <windows.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <winrt/base.h>
#include <filesystem>
#include <span>
#include <optional>
#include <string_view>
#include <atomic>
#include "owner_operation_gate.h"
#include "../log.h"
namespace touchtoys::app {
inline constexpr wchar_t HybridFamily[]=L"8CA9F71E.TouchToys.NativeAcceptance_pjecw6hemym0y";
inline constexpr wchar_t HybridAumid[]=L"8CA9F71E.TouchToys.NativeAcceptance_pjecw6hemym0y!HybridUi";
enum class ManualEntry{Reject,NativeDiagnostic,Hybrid};
inline ManualEntry SelectManualEntry(std::span<const std::wstring_view> args,bool companion)noexcept{
    if(args.empty())return companion?ManualEntry::Hybrid:ManualEntry::NativeDiagnostic;
    if(args.size()!=1)return ManualEntry::Reject;
    if(args.front()==L"--native-manual-test")return ManualEntry::NativeDiagnostic;
    if(args.front()==L"--native-hybrid-test"&&companion)return ManualEntry::Hybrid;
    return ManualEntry::Reject;
}
inline bool HybridCompanionInstalled()noexcept{
    try{
        wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1]{};UINT32 n=UINT32(std::size(family));
        if(GetCurrentPackageFamilyName(&n,family)!=ERROR_SUCCESS||std::wstring_view(family)!=HybridFamily)return false;
        wchar_t path[32768]{};n=UINT32(std::size(path));
        if(GetCurrentPackagePath(&n,path)!=ERROR_SUCCESS)return false;
        auto image=std::filesystem::path(path)/L"TouchToys.exe";
        const auto attrs=GetFileAttributesW(image.c_str());
        return attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
    }catch(...){return false;}
}
struct PendingHybridNavigation {
    std::optional<bool> settings;
    uint64_t deadline{};
    void Request(bool target,uint64_t now)noexcept{settings=target;deadline=now+2000;}
    void Cancel()noexcept{settings.reset();deadline=0;}
    bool Empty()const noexcept{return !settings&&!deadline;}
    std::optional<bool> Take(uint64_t now,bool releaseConfirmed,bool safe)noexcept{
        if(!settings)return {};
        if(!safe||now>deadline){Cancel();return {};}
        if(!releaseConfirmed)return {};
        const auto target=settings;Cancel();return target;
    }
};
enum class CenterDialStatus:uint8_t{None,Queued,Applied,Denied,Expired,Cancelled,WrongOwner,VisibleCenter,Unsafe};
inline bool CenterDialExitAllowed(bool exited,uint64_t now,uint64_t deadline,bool released,bool safe)noexcept{
    return exited&&deadline&&now<=deadline&&released&&safe;
}
class HybridUiActivation {
    winrt::handle host_;
    PTP_WAIT exitWait_{};
    HWND waitOwner_{};
    uintptr_t generation_{};
    std::atomic_bool fault_{};
    bool sealed_{};
    OwnerOperationGate operations_;
    bool CloseHost()noexcept{
        if(host_&&!CloseHandle(host_.detach()))fault_=true;
        return !fault_.load();
    }
    ULONGLONG pendingUntil_{};
    bool pendingSettings_{};
    std::optional<bool> pendingDial_;
    CenterDialStatus dialStatus_=CenterDialStatus::None;
    enum class RouteResult{Accepted,Unavailable,Uncertain};
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* context,PTP_WAIT,TP_WAIT_RESULT result)noexcept{
        auto* self=static_cast<HybridUiActivation*>(context);
        // Owner and generation stay stable until callbacks have drained.
        if(!PostMessageW(self->waitOwner_,ExitMessage,WPARAM(result),LPARAM(self->generation_)))
            self->fault_=true;
    }
    RouteResult Route(HWND owner,bool settings)noexcept{
        if(!host_||WaitForSingleObject(host_.get(),0)!=WAIT_TIMEOUT)return RouteResult::Unavailable;
        const DWORD pid=GetProcessId(host_.get());
        if(!pid)return RouteResult::Unavailable;
        struct Lookup{DWORD pid;HWND found;bool duplicate;};
        Lookup lookup{pid,nullptr,false};
        EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
            auto& l=*reinterpret_cast<Lookup*>(data);DWORD pid{};GetWindowThreadProcessId(hwnd,&pid);
            if(pid!=l.pid)return TRUE;
            wchar_t title[128]{};GetWindowTextW(hwnd,title,128);
            std::wstring_view value(title);
            if(value!=L"TouchToys Native TEST - WinUI center"&&value!=L"TouchToys Native TEST - WinUI settings")return TRUE;
            if(l.found)l.duplicate=true;else l.found=hwnd;
            return TRUE;
        },reinterpret_cast<LPARAM>(&lookup));
        if(!lookup.found||lookup.duplicate||WaitForSingleObject(host_.get(),0)!=WAIT_TIMEOUT)return RouteResult::Unavailable;
        DWORD actual{};GetWindowThreadProcessId(lookup.found,&actual);
        if(actual!=pid)return RouteResult::Unavailable;
        const UINT message=RegisterWindowMessageW(L"TouchToys.Hybrid.Navigation.v1");
        if(!message)return RouteResult::Unavailable;
        DWORD_PTR result{};
        if(!SendMessageTimeoutW(lookup.found,message,reinterpret_cast<WPARAM>(owner),settings?2:1,
            SMTO_ABORTIFHUNG|SMTO_BLOCK,250,&result))return RouteResult::Uncertain;
        return result==1?RouteResult::Accepted:RouteResult::Unavailable;
    }
public:
    static constexpr UINT ExitMessage=WM_APP+123;
    ~HybridUiActivation(){Seal();}
    void CancelPending()noexcept{
        if(pendingDial_)dialStatus_=CenterDialStatus::Cancelled;
        pendingDial_.reset();pendingUntil_=0;pendingSettings_=false;
        if(exitWait_){
            SetThreadpoolWait(exitWait_,nullptr,nullptr);
            WaitForThreadpoolWaitCallbacks(exitWait_,TRUE);
            CloseThreadpoolWait(exitWait_);exitWait_=nullptr;
        }
        waitOwner_=nullptr;++generation_;
    }
    void Seal()noexcept{
        sealed_=true;OwnerOperationGate::Scope stopping(operations_,true);
        CancelPending();CloseHost();
    }
    bool Confirmed()const noexcept{
        return sealed_&&operations_.Idle()&&!fault_.load()&&!host_&&!exitWait_&&!waitOwner_&&!pendingUntil_&&!pendingDial_&&!pendingSettings_;
    }
    CenterDialStatus DialStatus()const noexcept{return dialStatus_;}
    void RejectDial(CenterDialStatus status)noexcept{if(!pendingDial_)dialStatus_=status;}
    bool QueueDial(HWND owner,DWORD pid,bool desired)noexcept{
        if(sealed_||fault_.load()||pendingDial_)return false;
        if(!host_||!pid||GetProcessId(host_.get())!=pid||WaitForSingleObject(host_.get(),0)!=WAIT_TIMEOUT){
            dialStatus_=CenterDialStatus::WrongOwner;return false;
        }
        struct Lookup{DWORD pid;unsigned count;bool hidden;};Lookup lookup{pid,0,false};
        EnumWindows([](HWND h,LPARAM data)->BOOL{
            auto& l=*reinterpret_cast<Lookup*>(data);DWORD p{};GetWindowThreadProcessId(h,&p);
            if(p!=l.pid)return TRUE;
            wchar_t title[128]{};GetWindowTextW(h,title,128);
            if(std::wstring_view(title)==L"TouchToys Native TEST - WinUI center"){++l.count;l.hidden=!IsWindowVisible(h);}
            return TRUE;
        },reinterpret_cast<LPARAM>(&lookup));
        if(lookup.count!=1||!lookup.hidden){dialStatus_=CenterDialStatus::VisibleCenter;return false;}
        CancelPending();
        if(fault_.load())return false;
        waitOwner_=owner;exitWait_=CreateThreadpoolWait(Exited,this,nullptr);
        if(!exitWait_){waitOwner_=nullptr;dialStatus_=CenterDialStatus::Denied;return false;}
        pendingDial_=desired;pendingUntil_=GetTickCount64()+2000;dialStatus_=CenterDialStatus::Queued;
        LARGE_INTEGER interval{};interval.QuadPart=-20000000LL;
        FILETIME timeout{interval.LowPart,DWORD(interval.HighPart)};
        SetThreadpoolWait(exitWait_,host_.get(),&timeout);
        return true;
    }
    // An explicit negative/absent window can be followed by a bounded
    // process-exit continuation, never by an ambiguous message timeout.
    template<class ApplyDial> bool ObserveExit(HWND owner,TP_WAIT_RESULT result,uintptr_t generation,ApplyDial applyDial)noexcept{
        if(sealed_||fault_.load()||!exitWait_||generation!=generation_)return false;
        if(pendingDial_){
            const bool exited=host_&&WaitForSingleObject(host_.get(),0)==WAIT_OBJECT_0;
            if(!exited&&result!=WAIT_TIMEOUT&&GetTickCount64()<pendingUntil_)return false;
            const bool desired=*pendingDial_;const auto deadline=pendingUntil_;
            CancelPending();
            if(!exited||GetTickCount64()>deadline){dialStatus_=CenterDialStatus::Expired;return false;}
            if(!CloseHost()){dialStatus_=CenterDialStatus::Unsafe;return false;}
            // No new independently launched WinUI owner may have acquired the mutex.
            winrt::handle existing(OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\TouchToys.WinUI.Settings.Manual.v1"));
            if(existing||GetLastError()!=ERROR_FILE_NOT_FOUND){dialStatus_=CenterDialStatus::Unsafe;return false;}
            dialStatus_=applyDial(desired,deadline)?CenterDialStatus::Applied:CenterDialStatus::Denied;
            return dialStatus_==CenterDialStatus::Applied;
        }
        if(!host_||WaitForSingleObject(host_.get(),0)!=WAIT_OBJECT_0){
            if(result==WAIT_TIMEOUT||!pendingUntil_||GetTickCount64()>pendingUntil_)CancelPending();
            return false;
        }
        const bool resume=pendingUntil_&&GetTickCount64()<=pendingUntil_;
        const bool settings=pendingSettings_;
        CancelPending();if(!CloseHost())return false;
        return resume&&Open(owner,settings);
    }
    // Demand only. No resident listener/thread and no CreateProcess fallback.
    bool Open(HWND owner,bool settings,bool stage=false)noexcept{
        if(sealed_||fault_.load()||!owner)return false;
        OwnerOperationGate::Scope operation(operations_);if(!operation)return false;
        if(!HybridCompanionInstalled()){atrium::Log(L"Hybrid activation refused: companion unavailable");return false;}
        CancelPending();
        if(fault_.load())return false;
        if(host_&&WaitForSingleObject(host_.get(),0)!=WAIT_OBJECT_0){
            // Stage shares the exclusive original UI sentinel. Never create
            // another host or replace a live Settings/Center session.
            if(stage){atrium::Log(L"Hybrid Stage refused: close the existing original UI first");return false;}
            const auto routed=Route(owner,settings);
            if(!operation)return false;
            if(routed==RouteResult::Accepted)return true;
            if(routed==RouteResult::Uncertain){atrium::Log(L"Hybrid activation refused: existing host navigation uncertain");return false;}
            // Only on a fresh user request; do not launch after an unrelated
            // settings window eventually closes minutes later.
            pendingUntil_=GetTickCount64()+2000;pendingSettings_=settings;
            waitOwner_=owner;exitWait_=CreateThreadpoolWait(Exited,this,nullptr);
            if(!exitWait_){atrium::Log(L"Hybrid activation exit wait failed: %lu",GetLastError());CancelPending();return false;}
            LARGE_INTEGER interval{};interval.QuadPart=-20000000LL;
            FILETIME timeout{interval.LowPart,DWORD(interval.HighPart)};
            SetThreadpoolWait(exitWait_,host_.get(),&timeout);
            return true;
        }
        if(!CloseHost())return false;
        // A separate explicitly launched isolated preview also owns this mutex.
        winrt::handle existing(OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\TouchToys.WinUI.Settings.Manual.v1"));
        if(existing){atrium::Log(L"Hybrid activation refused: isolated UI sentinel held");return false;}
        const DWORD mutexError=GetLastError();if(mutexError!=ERROR_FILE_NOT_FOUND){atrium::Log(L"Hybrid activation sentinel query failed: %lu",mutexError);return false;}
        winrt::com_ptr<IApplicationActivationManager> manager;
        const HRESULT create=CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,
            __uuidof(IApplicationActivationManager),manager.put_void());
        if(FAILED(create)){atrium::Log(L"Hybrid activation manager failed: 0x%08X",unsigned(create));return false;}
        DWORD pid{};
        if(!operation)return false;
        const HRESULT activation=manager->ActivateApplication(HybridAumid,stage?L"--native-ui-stage-test":settings?L"--native-ui-settings-test":L"--native-ui-center-test",AO_NONE,&pid);
        if(FAILED(activation)||!pid){atrium::Log(L"Hybrid activation request failed: 0x%08X pid=%lu settings=%d",unsigned(activation),pid,int(settings));return false;}
        if(!operation){fault_=true;return false;} // activation may already have escaped
        host_.attach(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
        if(!host_){fault_=true;atrium::Log(L"Hybrid activation process scope failed: pid=%lu error=%lu",pid,GetLastError());}
        else atrium::Log(L"Hybrid activation requested: pid=%lu settings=%d",pid,int(settings));
        // Activation is a request, not proof that a window was presented.
        return bool(host_);
    }
};
}