#pragma once
#include "input_packets.h"
#include <array>
#include <algorithm>
#include <cstdint>
#include <map>
#include <span>
namespace touchtoys::input {
inline bool RepeatingKey(WORD k) noexcept {
    return SupportedInput(k) && k!=VK_SHIFT && k!=VK_CONTROL && k!=VK_MENU &&
        k!=VK_LWIN && k!=VK_RWIN && k!=VK_CAPITAL && k!=VK_NUMLOCK && k!=VK_SCROLL &&
        !(k>=VK_LSHIFT && k<=VK_RMENU) && !(k>=0x201 && k<=0x203);
}
// Single-threaded, source-keyed ownership. Send receives one key and a
// down/up flag; a successful wheel pulse never has an associated UP.
class HeldInput {
    struct State { unsigned refs{}; bool injected{},borrowed{}; uint64_t due{},neutralUntil{},order{}; };
    std::array<State,0x206> states_{};
    std::map<uint64_t,std::vector<WORD>> owners_;
    unsigned neutralDelay_=22;
    uint64_t nextOrder_{};
    // Preserve acquisition order, not numeric virtual-key order.
    template<class Predicate> size_t Ordered(std::array<WORD,0x206>& keys,Predicate include) const {
        size_t n=0;
        for(WORD k=1;k<states_.size();++k)if(include(k,states_[k]))keys[n++]=k;
        std::sort(keys.begin(),keys.begin()+n,[&](WORD a,WORD b){return states_[a].order<states_[b].order;});
        return n;
    }
    static uint64_t After(uint64_t now,unsigned delay) noexcept {
        return now>UINT64_MAX-delay?UINT64_MAX:now+delay;
    }
    template<class Send> bool Drop(WORD k,uint64_t now,Send send) {
        auto& s=states_[k];
        if(s.refs) --s.refs;
        if(s.refs) return true;
        s.due=0;s.borrowed=false;
        if(!s.injected) return true;
        if(!send(k,false)) return false;
        s.injected=false;s.neutralUntil=After(now,neutralDelay_);return true;
    }
public:
    explicit HeldInput(unsigned neutralDelay=22) noexcept:neutralDelay_(std::min(neutralDelay,22u)){}
    unsigned WaitForKeys(std::span<const WORD> keys,uint64_t now) const noexcept {
        unsigned delay=0;
        for(auto k:keys)if(SupportedInput(k)&&!states_[k].refs&&now<states_[k].neutralUntil)
            delay=std::max(delay,unsigned(std::min<uint64_t>(22,states_[k].neutralUntil-now)));
        return delay;
    }
    bool HasOwners() const noexcept {return !owners_.empty();}
    bool HasInjected() const noexcept {
        return std::any_of(states_.begin(),states_.end(),[](const State& s){return s.injected;});
    }
    template<class Send> bool Suspend(uint64_t now,Send send) {
        bool ok=true;
        std::array<WORD,0x206> keys{};
        const auto count=Ordered(keys,[](WORD,const State& s){return s.refs||s.injected;});
        for(size_t i=count;i>0;--i) {
            const auto k=keys[i-1];auto& s=states_[k];s.due=0;
            if(s.injected) {
                if(send(k,false)) {s.injected=false;s.neutralUntil=After(now,neutralDelay_);}
                else ok=false;
            }
        }
        return ok;
    }
    template<class Physical> void Resume(uint64_t now,Physical physical) {
        for(WORD k=1;k<states_.size();++k) {
            auto& s=states_[k];
            if(!s.refs || s.injected) continue;
            s.borrowed=!WheelInput(k)&&physical(PhysicalKey(k));
            if(!s.borrowed) s.due=std::max(s.neutralUntil,After(now,neutralDelay_));
        }
    }
    unsigned Owners(WORD k) const noexcept {return k<states_.size()?states_[k].refs:0;}
    template<class Send,class Physical> bool Acquire(uint64_t owner,std::span<const WORD> keys,uint64_t now,Send send,Physical physical) {
        if(!owner || keys.empty() || keys.size()>32 || owners_.contains(owner) || owners_.size()>=256) return false;
        std::vector<WORD> unique;
        for(auto k:keys) {
            if(!SupportedInput(k)) return false;
            if(std::find(unique.begin(),unique.end(),k)==unique.end()) unique.push_back(k);
        }
        // Allocate before changing output state; rollback on any failed packet.
        std::vector<WORD> accepted;accepted.reserve(unique.size());
        auto [entry,inserted]=owners_.emplace(owner,std::move(accepted));
        if(!inserted) return false;
        for(auto k:unique) {
            auto& s=states_[k];
            if(!s.refs) {
                if(s.injected) {Release(owner,now,send);return false;}
                s.order=++nextOrder_;
                s.borrowed=!WheelInput(k) && physical(PhysicalKey(k));
                if(!s.borrowed && now>=s.neutralUntil) {
                    if(!send(k,true)) {Release(owner,now,send);return false;}
                    s.injected=!WheelInput(k);
                    s.due=RepeatingKey(k)?After(now,WheelInput(k)?80:350):0;
                } else if(!s.borrowed) s.due=s.neutralUntil;
            }
            ++s.refs;entry->second.push_back(k);
        }
        return true;
    }
    template<class Send> bool Release(uint64_t owner,uint64_t now,Send send) {
        auto it=owners_.find(owner);if(it==owners_.end()) return true;
        bool ok=true;
        for(auto k=it->second.rbegin();k!=it->second.rend();++k) if(!Drop(*k,now,send)) ok=false;
        owners_.erase(it);return ok;
    }
    bool HasUnownedInjected() const noexcept {
        return std::any_of(states_.begin(),states_.end(),[](const State& s){return s.injected&&!s.refs;});
    }
    template<class Send> bool Tick(uint64_t now,Send send) {
        // Deferred first presses and resumed chords use original order.
        bool pending=false;
        for(WORD k=1;k<states_.size();++k){
            const auto& s=states_[k];
            if(s.refs&&!s.borrowed&&!s.injected&&!WheelInput(k)&&s.due&&now>=s.due){pending=true;break;}
        }
        if(pending){
            std::array<WORD,0x206> keys{};
            const auto count=Ordered(keys,[](WORD k,const State& s){return s.refs&&!s.borrowed&&!s.injected&&!WheelInput(k)&&s.due;});
            for(size_t i=0;i<count;++i){
                const auto k=keys[i];auto& s=states_[k];
                if(now<s.due)break;
                if(!send(k,true))return false;
                s.injected=true;s.due=RepeatingKey(k)?After(now,350):0;
            }
        }
        bool ok=true;
        for(WORD k=1;k<states_.size();++k) {
            auto& s=states_[k];
            if(!s.refs && s.injected) {
                if(send(k,false)) {s.injected=false;s.neutralUntil=After(now,neutralDelay_);} else ok=false;
                continue;
            }
            if(!s.refs || s.borrowed || !s.due || now<s.due || (!s.injected&&!WheelInput(k))) continue;
            if(!send(k,true)) {ok=false;continue;}
            const bool first=!s.injected && !WheelInput(k);
            s.injected=!WheelInput(k);
            s.due=RepeatingKey(k)?After(now,WheelInput(k)?80:first?350:40):0;
        }
        return ok;
    }
    template<class Send> bool ReleaseAll(uint64_t now,Send send) {
        bool ok=true;
        while(!owners_.empty()) if(!Release(owners_.begin()->first,now,send)) ok=false;
        return Tick(now,send)&&ok;
    }
};
}
