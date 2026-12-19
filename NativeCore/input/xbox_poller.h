#pragma once
#include "gamepad_state.h"
#include <xinput.h>
#include <array>
namespace touchtoys::input {
struct XboxSample {
    bool connected{};
    uint32_t buttons{};
    bool neutral{};
    XINPUT_GAMEPAD raw{};
    static XboxSample From(const XINPUT_GAMEPAD& g) noexcept {
        auto neutralStick=[](SHORT x,SHORT y){return double(x)*x+double(y)*y<12000.*12000.;};
        return {true,XboxButtons(g.wButtons,g.bLeftTrigger,g.bRightTrigger),
            neutralStick(g.sThumbLX,g.sThumbLY)&&neutralStick(g.sThumbRX,g.sThumbRY),g};
    }
};
class XboxPoller {
    // Discovery is throttled per disconnected slot; admitted connected slots
    // continue to follow their existing caller's cadence.
    static constexpr uint64_t DisconnectedSlotRetryMs=500;
    std::array<XboxState,XUSER_MAX_COUNT> states_;
    std::array<bool,XUSER_MAX_COUNT> active_{};
    std::array<uint64_t,XUSER_MAX_COUNT> retry_{};
public:
    std::optional<uint64_t> NextDeadline(const std::vector<XboxBinding>& bindings)const noexcept{
        std::optional<uint64_t> result;
        for(size_t i=0;i<states_.size();++i)if(active_[i]){
            auto due=states_[i].NextDeadline(bindings);if(due&&(!result||*due<*result))result=due;
        }
        return result;
    }
    template<class Emit,class Revoke> void Reset(Emit emit,Revoke revoke) {
        for(size_t i=0;i<states_.size();++i){
            states_[i].Reset([&](XboxEvent e){emit(i,e);});
            if(active_[i])revoke(i);
            active_[i]=false;
        }
        retry_={};
    }
    template<class Emit,class Revoke> void Feed(size_t i,XboxSample sample,const std::vector<XboxBinding>& bindings,
        bool allowed,bool navigation,uint64_t now,Emit emit,Revoke revoke) {
        if(i>=states_.size())return;
        if(!sample.connected||!allowed||navigation){
            if(active_[i]){
                states_[i].Reset([&](XboxEvent e){emit(i,e);});
                revoke(i);active_[i]=false;
            }
            return;
        }
        active_[i]=true;
        states_[i].Feed(bindings,sample.buttons,sample.neutral,true,false,now,[&](XboxEvent e){emit(i,e);});
    }
    template<class Allowed,class Navigation,class Observe,class Emit,class Revoke>
    void Poll(const std::vector<XboxBinding>& bindings,uint64_t now,Allowed allowed,Navigation navigation,
        Observe observe,Emit emit,Revoke revoke){
        for(DWORD i=0;i<XUSER_MAX_COUNT;++i){
            if(!allowed()){Reset(emit,revoke);return;}
            if(now<retry_[i])continue;
            XINPUT_STATE state{};
            XboxSample sample;
            if(XInputGetState(i,&state)==ERROR_SUCCESS){sample=XboxSample::From(state.Gamepad);retry_[i]=0;}
            else retry_[i]=now+DisconnectedSlotRetryMs;
            observe(i,sample);
            Feed(i,sample,bindings,allowed(),navigation(),now,emit,revoke);
        }
    }
};
}