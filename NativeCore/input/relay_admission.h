#pragma once
#include <windows.h>
#include <atomic>
namespace touchtoys::input {
// Borrowed stop signal and sticky revocation owned by the joined worker's owner.
// Fail closed on an invalid handle; a synchronous OS call cannot be recalled.
// Borrowed supervisor handles remain valid until all input workers are joined.
struct SupervisorAdmission {
    HANDLE owner{},stop{};
    bool Open()const noexcept{
        if(!owner&&!stop)return true; // ordinary unsupervised session
        return owner&&stop&&WaitForSingleObject(owner,0)==WAIT_TIMEOUT&&WaitForSingleObject(stop,0)==WAIT_TIMEOUT;
    }
};
struct RelayAdmission {
    const std::atomic_bool* revoked{};
    HANDLE stop{};
    SupervisorAdmission supervisor{};
    bool Open()const noexcept{
        return (!revoked||!revoked->load(std::memory_order_acquire))&&
            (!stop||WaitForSingleObject(stop,0)==WAIT_TIMEOUT)&&supervisor.Open();
    }
};
}
