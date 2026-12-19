#pragma once
#include <cstdint>
namespace touchtoys::app {
// UI thread only. A Stop invalidates any active operation immediately,
// but cleanup evidence cannot be issued until its local references unwind.
// Nested acquisitions are rejected, not queued; the owner may retry later.
class OwnerOperationGate {
    uint64_t epoch_{};
    unsigned flights_{};
public:
    class Scope {
        OwnerOperationGate* owner_{};
        uint64_t epoch_{};
    public:
        explicit Scope(OwnerOperationGate& gate,bool invalidate=false)noexcept{
            if(invalidate)++gate.epoch_;
            else if(gate.flights_)return;
            owner_=&gate;epoch_=gate.epoch_;++gate.flights_;
        }
        Scope(const Scope&)=delete;
        ~Scope(){if(owner_)--owner_->flights_;}
        explicit operator bool()const noexcept{return owner_&&owner_->epoch_==epoch_;}
    };
    bool Idle()const noexcept{return flights_==0;}
};
}
