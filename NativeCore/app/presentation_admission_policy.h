#pragma once
#include "presentation_lease.h"
namespace touchtoys::app {
// Owner-thread snapshot. A held lease and its capture record must agree in
// both identity and generation, and the peer must be live and published.
struct PresentationPeerState{
    bool confirmed{},shared{},active{},published{};
    DWORD held{},live{},reserved{},observed{};
    uint32_t generation{},observedGeneration{};
};
using PresentationPeers=std::array<PresentationPeerState,PresentationRoleCount>;
inline bool CanJoinSharedPresentation(PresentationRole role,DWORD pid,const PresentationPeers& peers)noexcept{
    if(!ValidPresentationRole(role)||!pid)return false;
    for(size_t i=0;i<peers.size();++i){
        const auto& p=peers[i];const auto r=static_cast<PresentationRole>(i);
        if(!p.held){
            if(!p.confirmed||p.live||p.reserved||p.observed||p.generation||p.observedGeneration||p.active||p.published)return false;
            continue;
        }
        if(r==role||p.confirmed||p.held==pid||!p.shared||p.live!=p.held||p.reserved!=p.held||p.observed!=p.held||
            !p.generation||p.generation!=p.observedGeneration||!p.active||!p.published)return false;
        // Until cross-role shield inventory is proven, no Gamepad cohabitation.
        if(r==PresentationRole::Gamepad||role==PresentationRole::Gamepad)return false;
    }
    return true;
}
// Guard release is asynchronous after exact process exit. A failure or
// timeout latches the role hidden; a new lease must not clear that latch.
struct PresentationRestore {
    enum class State:uint8_t { Clear, Waiting, Fault };
    State state{State::Clear};
    uint64_t deadline{};
    bool shared{};
    bool Blocked()const noexcept{return state!=State::Clear;}
    bool Waiting()const noexcept{return state==State::Waiting;}
    void Begin(bool released,bool wasShared,uint64_t now)noexcept{
        if(state!=State::Clear||!released){Fail();return;}
        shared=wasShared;deadline=now+1000;state=State::Waiting;
    }
    void Fail()noexcept{state=State::Fault;deadline=0;}
    bool Ready(bool leaseClear,bool otherLeasesSafe,bool guardAbsent,uint64_t now)noexcept{
        if(!Waiting())return false;
        if(!leaseClear||!otherLeasesSafe||now>=deadline){Fail();return false;}
        if(!guardAbsent)return false;
        state=State::Clear;deadline=0;return true;
    }
};
}
