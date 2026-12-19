#pragma once
#include "tablet_device_identity.h"
#include "tablet_lease_status.h"
#include "tablet_binary_trust.h"
#include <shellapi.h>
namespace touchtoys::input {
// CommandLineToArgvW-compatible quoting, never PowerShell or cmd interpolation.
inline std::wstring TabletQuoteArg(std::wstring_view text){
    std::wstring out=L"\"";size_t slashes=0;
    for(auto c:text){
        if(c==L'\\'){++slashes;continue;}
        if(c==L'"'){out.append(slashes*2+1,L'\\');out.push_back(c);}
        else{out.append(slashes,L'\\');out.push_back(c);}
        slashes=0;
    }
    out.append(slashes*2,L'\\');out.push_back(L'"');return out;
}
inline std::wstring TabletLeaseArguments(std::wstring_view token,DWORD pid,uint64_t started,std::wstring_view reader,std::wstring_view target){
    return TabletQuoteArg(token)+L" "+std::to_wstring(pid)+L" "+std::to_wstring(started)+L" "+TabletQuoteArg(reader)+L" "+TabletQuoteArg(target);
}
enum class TabletClientState { Idle,Starting,Ready,Blocked,Stopping,Restored,Failed,RestoreUnknown };
inline TabletClientState TabletClientStatus(bool started,bool stopRequested,bool exited,bool ready,bool blocked,bool restored,bool failed,bool restoreFailed)noexcept{
    if(!started)return TabletClientState::Idle;
    if(restoreFailed)return TabletClientState::RestoreUnknown;
    if(exited)return restored?(failed?TabletClientState::Failed:TabletClientState::Restored):TabletClientState::RestoreUnknown;
    if(stopRequested||restored)return TabletClientState::Stopping;
    if(failed)return TabletClientState::Failed;
    if(ready)return blocked?TabletClientState::Blocked:TabletClientState::Ready;
    return TabletClientState::Starting;
}
// All methods must be called by the same owner thread. Explicit launch only;
// caller must keep the relay stopped while UAC is active. A later, separate
// fresh input confirmation is needed before allowing the pause bit.
class TabletVolumeClient {
    TabletVolumeSignals signals_;
    TabletLeaseStatusEvents status_;
    HANDLE process_{};
    uint64_t startedAt_{};
    bool attempted_{},stopping_{},closed_{},closeFault_{};
public:
    TabletVolumeClient()=default;
    TabletVolumeClient(const TabletVolumeClient&)=delete;
    ~TabletVolumeClient(){RequestStop();if(process_)CloseHandle(process_);}
    bool Launch(HWND owner,const std::wstring& reader,const std::wstring& target,bool explicitApproval){
        if(attempted_||!explicitApproval)return false;
        attempted_=true;
        if(!ParseTabletSignerPin(TabletConfiguredSignerPin))return false;
        // Validate before presenting UAC; the elevated process independently
        // repeats these checks and revalidates before every disable.
        auto identity=ValidateTabletVolumeTarget(reader,target);
        if(!identity||!signals_.Open()||!status_.Open(signals_.Token(),true))return false;
        std::wstring helper(32768,L'\0');
        DWORD n=GetModuleFileNameW(nullptr,helper.data(),DWORD(helper.size()));
        if(!n||n>=helper.size())return false;helper.resize(n);
        auto slash=helper.find_last_of(L"\\/");
        if(slash==std::wstring::npos)return false;
        const auto directory=helper.substr(0,slash+1);
        const auto ownerImage=helper;
        helper=directory+L"TouchToysTabletVolumeHelper.exe";
        auto attrs=GetFileAttributesW(helper.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
        TabletTrustedImage ownerBinary(ownerImage),helperBinary(helper);
        if(!ownerBinary.Verify(ownerImage,GetCurrentProcess())||!helperBinary.Verify(helper,GetCurrentProcess()))return false;
        FILETIME start{},exit{},kernel{},user{};
        if(!GetProcessTimes(GetCurrentProcess(),&start,&exit,&kernel,&user))return false;
        const uint64_t created=(uint64_t(start.dwHighDateTime)<<32)|start.dwLowDateTime;
        const auto args=TabletLeaseArguments(signals_.Token(),GetCurrentProcessId(),created,reader,identity->instance);
        if(args.size()>30000)return false;
        SHELLEXECUTEINFOW execute{};execute.cbSize=sizeof(execute);execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
        execute.hwnd=owner;execute.lpVerb=L"runas";execute.lpFile=helper.c_str();execute.lpParameters=args.c_str();
        execute.lpDirectory=directory.c_str();execute.nShow=SW_HIDE;
        const bool launched=ShellExecuteExW(&execute)!=FALSE;
        process_=execute.hProcess;
        if(!launched||!process_){RequestStop();return false;}
        startedAt_=GetTickCount64();return true;
    }
    TabletClientState State()const noexcept{
        if(!process_)return attempted_?TabletClientState::Failed:TabletClientState::Idle;
        const DWORD wait=WaitForSingleObject(process_,0);
        if(wait!=WAIT_TIMEOUT&&wait!=WAIT_OBJECT_0)return TabletClientState::RestoreUnknown;
        const bool ready=status_.Ready(),blocked=status_.Is(TabletLeaseStatus::Blocked),restored=status_.Restored(),failed=status_.Is(TabletLeaseStatus::Failed),restoreFailed=status_.Is(TabletLeaseStatus::RestoreFailed);
        if(!status_.Healthy()||!signals_.Healthy())return TabletClientState::RestoreUnknown;
        return TabletClientStatus(true,stopping_,wait==WAIT_OBJECT_0,ready,blocked,restored,failed,restoreFailed);
    }
    bool Tick(bool block,bool healthy,bool confirmedNeutral)noexcept{
        const auto state=State();
        if(!healthy||state==TabletClientState::Failed||state==TabletClientState::RestoreUnknown||state==TabletClientState::Restored||
            state==TabletClientState::Stopping||state==TabletClientState::Idle){RequestStop();return false;}
        if(state==TabletClientState::Starting&&GetTickCount64()-startedAt_>15000){RequestStop();return false;}
        // Heartbeat may run while unarmed; pause never does.
        const bool ready=state==TabletClientState::Ready||state==TabletClientState::Blocked;
        if(!signals_.Update(block&&confirmedNeutral&&ready,true)){RequestStop();return false;}
        return ready;
    }
    bool HasProcess()const noexcept{return process_!=nullptr;}
    bool Exited()const noexcept{return process_&&WaitForSingleObject(process_,0)==WAIT_OBJECT_0;}
    bool ConfirmedRestored()const noexcept{
        DWORD code{};return Exited()&&GetExitCodeProcess(process_,&code)&&(code==0||code==4||code==5)&&status_.Restored()&&signals_.Healthy();
    }
    bool CloseRestored(DWORD budget=0)noexcept{
        if(closed_)return !closeFault_;
        RequestStop();
        // Wait on the actual helper process, not a speculative restored event.
        // No forced termination and no polling. Verify exit code and restoration
        // only after the process has signaled within the shared exit budget.
        if(!process_||WaitForSingleObject(process_,budget)!=WAIT_OBJECT_0||!ConfirmedRestored())return false;
        const bool signalsClosed=signals_.Close(),statusClosed=status_.Close();
        const bool processClosed=CloseHandle(process_)!=FALSE;process_=nullptr;
        closed_=true;closeFault_=!signalsClosed||!statusClosed||!processClosed;return !closeFault_;
    }
    bool StopRequested()const noexcept{return stopping_;}
    void RequestStop()noexcept{stopping_=true;signals_.Stop();}
};
}