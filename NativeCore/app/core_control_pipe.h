#pragma once
#include "core_control.h"
#include <string>
namespace touchtoys::app {
// Kernel-authenticated client identity. The window message remains only a
// bounded synchronous nudge; a claimed HWND alone cannot authorize a command.
inline std::wstring CoreControlPipeName(){
    DWORD session{};if(!ProcessIdToSessionId(GetCurrentProcessId(),&session))return {};
    return L"\\\\.\\pipe\\TouchToys.Core.Control.v2."+std::to_wstring(session);
}
class CoreControlPipe {
    HANDLE pipe_=INVALID_HANDLE_VALUE;
    bool Rearm()noexcept{
        if(ConnectNamedPipe(pipe_,nullptr))return true;
        const auto error=GetLastError();
        return error==ERROR_PIPE_LISTENING||error==ERROR_PIPE_CONNECTED;
    }
public:
    CoreControlPipe()=default;
    CoreControlPipe(const CoreControlPipe&)=delete;
    ~CoreControlPipe(){if(pipe_!=INVALID_HANDLE_VALUE)CloseHandle(pipe_);}
    bool Open(const std::wstring& name){
        if(name.empty()||pipe_!=INVALID_HANDLE_VALUE)return false;
        // PIPE_NOWAIT avoids ever blocking the only event/window owner thread.
        pipe_=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_NOWAIT|PIPE_REJECT_REMOTE_CLIENTS,1,0,64,0,nullptr);
        return pipe_!=INVALID_HANDLE_VALUE&&Rearm();
    }
    void RecoverClosed()noexcept{
        if(pipe_==INVALID_HANDLE_VALUE)return;
        DWORD available{};
        if(PeekNamedPipe(pipe_,nullptr,0,nullptr,&available,nullptr))return;
        const auto error=GetLastError();
        // Retire only a closed connection, never discard a live client to
        // service an unauthenticated nudge.
        if(error==ERROR_BROKEN_PIPE||error==ERROR_NO_DATA){
            if(DisconnectNamedPipe(pipe_))Rearm();
        }
    }
    bool Consume(DWORD expectedPid,CoreControlCommand command)noexcept{
        if(pipe_==INVALID_HANDLE_VALUE||!expectedPid)return false;
        ULONG actual{};DWORD value{},read{},available{},remaining{};
        if(!GetNamedPipeClientProcessId(pipe_,&actual))return false;
        // Always retire a connected request after its bounded inspection.
        const bool ok=actual==expectedPid&&PeekNamedPipe(pipe_,nullptr,0,nullptr,&available,&remaining)&&
            available==sizeof(value)&&remaining==sizeof(value)&&
            ReadFile(pipe_,&value,sizeof(value),&read,nullptr)&&read==sizeof(value)&&
            value==static_cast<uint32_t>(command);
        const bool disconnected=DisconnectNamedPipe(pipe_)!=FALSE;
        const bool rearmed=disconnected&&Rearm();
        return ok&&rearmed;
    }
};
}
