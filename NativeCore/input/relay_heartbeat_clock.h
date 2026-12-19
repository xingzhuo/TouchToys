#pragma once
#include "relay_heartbeat_policy.h"
#include <windows.h>
namespace touchtoys::input {
// Owner-thread synchronization timer: no user-mode heartbeat worker.
// A successful cadence change resets the due time, just as the former
// worker's cadence event restarted its timed wait.
class RelayHeartbeatClock {
    HANDLE timer_{};
    DWORD interval_{};
    bool stopFault_{};
public:
    RelayHeartbeatClock()=default;
    RelayHeartbeatClock(const RelayHeartbeatClock&)=delete;
    RelayHeartbeatClock& operator=(const RelayHeartbeatClock&)=delete;
    ~RelayHeartbeatClock(){Stop();}
    HANDLE Handle()const noexcept{return timer_;}
    DWORD Interval()const noexcept{return interval_;}
    bool SetInterval(DWORD interval)noexcept{
        if(!timer_||!interval){SetLastError(ERROR_INVALID_PARAMETER);return false;}
        if(interval_==interval)return true;
        LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(interval)*10000;
        if(!SetWaitableTimer(timer_,&due,LONG(interval),nullptr,nullptr,FALSE))return false;
        interval_=interval;return true;
    }
    bool Start(DWORD interval)noexcept{
        if(timer_||stopFault_){SetLastError(ERROR_ALREADY_EXISTS);return false;}
        timer_=CreateWaitableTimerW(nullptr,FALSE,nullptr);
        if(!timer_)return false;
        if(SetInterval(interval))return true;
        auto error=GetLastError();Stop();SetLastError(error);return false;
    }
    void Stop()noexcept{
        if(timer_){
            if(interval_&&!CancelWaitableTimer(timer_))stopFault_=true;
            if(!CloseHandle(timer_))stopFault_=true;
            timer_=nullptr;
        }
        interval_=0;
    }
    bool StopConfirmed()const noexcept{return !stopFault_&&!timer_&&!interval_;}
};
}