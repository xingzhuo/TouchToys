#pragma once
#include "supervisor_trust.h"
#include "core_control_pipe.h"
#include "supervisor_timing_policy.h"
namespace touchtoys::app {
// Release-only cooperating-peer control. A transient message-only window
// supplies the caller PID; no extra resident, worker or timer.
inline CoreControlStatus RequestCoreControl(std::wstring_view core,CoreControlCommand command,SupervisorRole selfRole,SupervisorRole peerRole,HWND selected=nullptr){
    auto window=selected?selected:FindWindowW(CoreControlClass,nullptr);
    if(!CoreControlPeer(window,core,selfRole,peerRole))return CoreControlStatus::Unavailable;
    auto sender=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!sender)return CoreControlStatus::Unavailable;
    struct Cleanup{HWND h;~Cleanup(){DestroyWindow(h);}} cleanup{sender};
    uint32_t value=static_cast<uint32_t>(command);
    // The normal Host -> Core route carries a second, kernel-bound identity
    // proof. Do not use the pipe for the same-UIAccess host relay.
    touchtoys::input::TabletTrustHandle pipe;
    if(peerRole==SupervisorRole::Core){
        const auto name=CoreControlPipeName();if(name.empty())return CoreControlStatus::Unavailable;
        pipe.h=CreateFileW(name.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
            SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        if(!pipe&&GetLastError()==ERROR_PIPE_BUSY){
            // A client that timed out before sending the nudge may have
            // closed; request cleanup, then attempt exactly once.
            uint32_t status=static_cast<uint32_t>(CoreControlCommand::Status);
            COPYDATASTRUCT nudge{CoreControlCopyId,sizeof(status),&status};DWORD_PTR ignored{};
            SendMessageTimeoutW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&nudge),
                SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,SupervisorTiming::BusyPipeCleanupReplyMs,&ignored);
            pipe.h=CreateFileW(name.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
        }
        if(!pipe)return CoreControlStatus::Unavailable;
        ULONG server{};DWORD targetPid{},written{};
        if(!GetWindowThreadProcessId(window,&targetPid)||!GetNamedPipeServerProcessId(pipe.h,&server)||
           server!=targetPid||!WriteFile(pipe.h,&value,sizeof(value),&written,nullptr)||written!=sizeof(value))
            return CoreControlStatus::Unavailable;
    }
    COPYDATASTRUCT packet{CoreControlCopyId,sizeof(value),&value};DWORD_PTR reply{};
    if(!SendMessageTimeoutW(window,WM_COPYDATA,reinterpret_cast<WPARAM>(sender),reinterpret_cast<LPARAM>(&packet),
        SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,command==CoreControlCommand::RequestStandby?SupervisorTiming::HostStandbyControlReplyMs:SupervisorTiming::CoreControlReplyMs,&reply)||reply>static_cast<DWORD_PTR>(CoreControlStatus::ExitRequested))return CoreControlStatus::Unavailable;
    return static_cast<CoreControlStatus>(reply);
}
}
