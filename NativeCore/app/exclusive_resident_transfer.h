#pragma once
#include <windows.h>
#include "supervisor_lifecycle.h"

namespace touchtoys::app {
// Only for an already authenticated, generation-scoped handoff. This is
// not authorization, journal recovery or evidence of external OS restoration.
// The successor may bootstrap but must not acquire input/settings resources
// until the predecessor has exited cleanly AND the exclusive lease is owned.
enum class ResidentTransferResult { Acquired, Invalid, Timeout, Unconfirmed, Busy, Abandoned };
class ExclusiveResidentTransfer {
    HANDLE lease_{};
    bool owned_{};
public:
    explicit ExclusiveResidentTransfer(const wchar_t* name) noexcept {
        if(name&&*name) lease_=CreateMutexW(nullptr,FALSE,name);
    }
    ExclusiveResidentTransfer(const ExclusiveResidentTransfer&)=delete;
    ExclusiveResidentTransfer& operator=(const ExclusiveResidentTransfer&)=delete;
    ~ExclusiveResidentTransfer(){
        if(owned_) ReleaseMutex(lease_);
        if(lease_) CloseHandle(lease_);
    }
    bool OwnsLease() const noexcept { return owned_; }
    ResidentTransferResult AcquireAfterExit(HANDLE predecessor,HANDLE clean,DWORD timeout) noexcept {
        if(!lease_||owned_||!predecessor||!clean||predecessor==clean||
           !GetProcessId(predecessor)||GetProcessId(predecessor)==GetCurrentProcessId()||
           timeout==INFINITE) return ResidentTransferResult::Invalid;
        const DWORD wait=WaitForSingleObject(predecessor,timeout);
        if(wait==WAIT_TIMEOUT)return ResidentTransferResult::Timeout;
        if(wait!=WAIT_OBJECT_0||!ConfirmResidentHandoffExit(predecessor,clean))
            return ResidentTransferResult::Unconfirmed;
        // No waiting on a competing successor; duplicate activation loses.
        const DWORD claim=WaitForSingleObject(lease_,0);
        if(claim==WAIT_OBJECT_0){owned_=true;return ResidentTransferResult::Acquired;}
        // An abandoned lease is not evidence of a clean release.
        if(claim==WAIT_ABANDONED){ReleaseMutex(lease_);return ResidentTransferResult::Abandoned;}
        return claim==WAIT_TIMEOUT?ResidentTransferResult::Busy:ResidentTransferResult::Unconfirmed;
    }
};
}