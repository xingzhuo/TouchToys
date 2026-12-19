#pragma once
#include "async_drain.h"
#include <objbase.h>
namespace touchtoys::app {
enum class SupervisedDrainResult { Drained, Failed, TimedOut, OwnerExited, WaitFailed };
// Owner apartment only. Caller must first disable ALL interactive entry
// points and cancel producers: COM can reenter during its modal wait.
// Do not explicitly dispatch the application's queued messages or render.
// Owner is a real process handle in production, a manual event in tests.
inline SupervisedDrainResult WaitForSupervisedDrain(AsyncDrain& drain,HANDLE owner,DWORD budget)noexcept{
    drain.Close(budget);
    if(!owner||!drain.Event()||owner==drain.Event())return SupervisedDrainResult::WaitFailed;
    HANDLE handles[]{owner,drain.Event()};
    for(;;){
        auto parent=WaitForSingleObject(owner,0);
        if(parent==WAIT_OBJECT_0)return SupervisedDrainResult::OwnerExited;
        if(parent!=WAIT_TIMEOUT)return SupervisedDrainResult::WaitFailed;
        const auto status=drain.Status();
        if(status!=DrainStatus::Pending){
            // Owner loss wins even if completion arrived concurrently.
            parent=WaitForSingleObject(owner,0);
            if(parent==WAIT_OBJECT_0)return SupervisedDrainResult::OwnerExited;
            if(parent!=WAIT_TIMEOUT)return SupervisedDrainResult::WaitFailed;
            switch(status){
            case DrainStatus::Drained:return SupervisedDrainResult::Drained;
            case DrainStatus::Failed:return SupervisedDrainResult::Failed;
            case DrainStatus::TimedOut:return SupervisedDrainResult::TimedOut;
            default:return SupervisedDrainResult::WaitFailed;
            }
        }
        const DWORD remaining=drain.RemainingMs();
        if(!remaining)continue; // status/deadline changed, recheck once
        DWORD index{};
        const HRESULT hr=CoWaitForMultipleHandles(COWAIT_DISPATCH_CALLS,remaining,2,handles,&index);
        if(hr==RPC_S_CALLPENDING)continue; // deadline is authoritative
        if(FAILED(hr)||index>1)return SupervisedDrainResult::WaitFailed;
        if(index==0)return SupervisedDrainResult::OwnerExited;
        // Recheck terminal status and owner after wake.
    }
}
// Manual test exit: no synthetic supervisor or clean ACK.
inline SupervisedDrainResult WaitForManualDrain(AsyncDrain& drain,DWORD budget)noexcept{
    drain.Close(budget);
    HANDLE event=drain.Event();if(!event)return SupervisedDrainResult::WaitFailed;
    for(;;){
        switch(drain.Status()){
        case DrainStatus::Drained:return SupervisedDrainResult::Drained;
        case DrainStatus::Failed:return SupervisedDrainResult::Failed;
        case DrainStatus::TimedOut:return SupervisedDrainResult::TimedOut;
        case DrainStatus::Pending:break;
        default:return SupervisedDrainResult::WaitFailed;
        }
        const DWORD remaining=drain.RemainingMs();if(!remaining)continue;
        DWORD index{};const HRESULT hr=CoWaitForMultipleHandles(COWAIT_DISPATCH_CALLS,remaining,1,&event,&index);
        if(hr==RPC_S_CALLPENDING)continue;
        if(FAILED(hr)||index!=0)return SupervisedDrainResult::WaitFailed;
    }
}
}