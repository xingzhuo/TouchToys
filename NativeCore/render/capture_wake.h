#pragma once
#include "../app/async_drain.h"
namespace atrium {
// All notifications and disconnects serialize on this gate. A stale delegate
// can outlive the source but can never signal a closed/reused borrowed HANDLE.
class CaptureWake {
    std::mutex mutex_;
    HANDLE event_{};
    bool fault_{};
public:
    explicit CaptureWake(HANDLE event)noexcept:event_(event){}
    void Signal()noexcept{std::lock_guard lock(mutex_);if(event_&&!SetEvent(event_))fault_=true;}
    bool Disconnect()noexcept{std::lock_guard lock(mutex_);event_=nullptr;return !fault_;}
};
}
