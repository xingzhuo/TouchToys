#pragma once
#include <cstdint>
#include <limits>

namespace touchtoys::render {
// Separate layout generation from the immutable GPU channel generation.
// Single owner thread; all times use GetTickCount64's monotonic clock.
struct SharedLayoutTicket {
    uint32_t layout{},next{};
    uint64_t deadline{};
    bool operator==(const SharedLayoutTicket&)const noexcept=default;
};
class SharedLayoutTransition {
    enum class Phase{Disabled,Active,Paused,Released,Revoked};
    Phase phase_=Phase::Disabled;
    uint32_t layout_{};
    SharedLayoutTicket ticket_{};
public:
    explicit SharedLayoutTransition(uint32_t layout=0)noexcept:phase_(layout?Phase::Active:Phase::Disabled),layout_(layout){}
    uint32_t Layout()const noexcept{return layout_;}
    bool Paused()const noexcept{return phase_==Phase::Paused||phase_==Phase::Released;}
    bool Active()const noexcept{return phase_==Phase::Active;}
    bool Pause(SharedLayoutTicket ticket,uint64_t now)noexcept{
        if(Paused())return phase_==Phase::Paused&&ticket_==ticket&&now<ticket_.deadline;
        if(!Active()||ticket.layout!=layout_||layout_==UINT32_MAX||ticket.next!=layout_+1||now>=ticket.deadline)return false;
        ticket_=ticket;phase_=Phase::Paused;return true;
    }
    bool Valid(uint64_t now)const noexcept{
        return phase_==Phase::Disabled||Active()||(Paused()&&now<ticket_.deadline);
    }
    bool Matches(SharedLayoutTicket ticket,uint64_t now)const noexcept{return Paused()&&ticket_==ticket&&now<ticket_.deadline;}
    bool ConfirmReleased(SharedLayoutTicket ticket,uint64_t now,bool absent)noexcept{
        if(phase_!=Phase::Paused||!Matches(ticket,now)||!absent)return false;
        phase_=Phase::Released;return true;
    }
    bool CanResume(uint32_t next,uint64_t now)const noexcept{
        return phase_==Phase::Released&&ticket_.next==next&&now<ticket_.deadline;
    }
    bool Resume(uint32_t next,uint64_t now)noexcept{
        if(!CanResume(next,now))return false;
        layout_=next;ticket_={};phase_=Phase::Active;return true;
    }
    void Revoke()noexcept{phase_=Phase::Revoked;ticket_={};}
};
}
