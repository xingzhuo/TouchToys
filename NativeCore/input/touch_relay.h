#pragma once
#include <windows.h>
#include <array>
#include <span>
#include <optional>
#include <algorithm>
#include <limits>
namespace touchtoys::input {
// Transactional, allocation-free forwarding state. Only the relay thread may use it.
class TouchRelay {
    struct Slot { UINT32 source{}; bool used{}; POINTER_TOUCH_INFO touch{}; };
    std::array<Slot,256> active_{},next_{};
    std::array<POINTER_TOUCH_INFO,256> packet_{};
    std::optional<UINT32> lastFrame_;
    static bool Terminal(POINTER_FLAGS flags) noexcept {
        return (flags&(POINTER_FLAG_UP|POINTER_FLAG_CANCELED))!=0;
    }
    static POINTER_TOUCH_INFO Normalize(UINT32 id,POINT p,POINTER_FLAGS flags) noexcept {
        POINTER_TOUCH_INFO t{};
        t.pointerInfo.pointerType=PT_TOUCH;t.pointerInfo.pointerId=id;
        t.pointerInfo.ptPixelLocation=p;t.pointerInfo.pointerFlags=flags;
        t.touchMask=TOUCH_MASK_CONTACTAREA;
        const auto bounded=[](LONG n,int delta){return static_cast<LONG>(std::clamp(
            static_cast<long long>(n)+delta,static_cast<long long>(LONG_MIN),static_cast<long long>(LONG_MAX)));};
        t.rcContact={bounded(p.x,-2),bounded(p.y,-2),bounded(p.x,2),bounded(p.y,2)};
        return t;
    }
    static constexpr POINTER_FLAGS Update=POINTER_FLAG_UPDATE|POINTER_FLAG_INRANGE|POINTER_FLAG_INCONTACT;
    static constexpr POINTER_FLAGS Down=POINTER_FLAG_DOWN|POINTER_FLAG_INRANGE|POINTER_FLAG_INCONTACT;
public:
    enum class Result { Forwarded, Duplicate, Rejected, SendFailed };
    size_t Count() const noexcept {
        return std::count_if(active_.begin(),active_.end(),[](const Slot& s){return s.used;});
    }
    void Reset() noexcept {active_={};lastFrame_.reset();}
    template<class Send> Result Forward(UINT32 frame,std::span<const POINTER_TOUCH_INFO> input,Send send) {
        if(lastFrame_ && *lastFrame_==frame) return Result::Duplicate;
        if(input.size()>256) return Result::Rejected;
        next_=active_;
        for(auto& s:next_) if(s.used) s.touch.pointerInfo.pointerFlags=Update;
        for(const auto& raw:input) {
            const auto& p=raw.pointerInfo;
            if(p.pointerType!=PT_TOUCH) return Result::Rejected;
            auto slot=std::find_if(next_.begin(),next_.end(),[&](const Slot& s){return s.used&&s.source==p.pointerId;});
            const bool down=(p.pointerFlags&POINTER_FLAG_DOWN)!=0,up=Terminal(p.pointerFlags);
            if(slot==next_.end()) {
                if(!down || up) continue;
                slot=std::find_if(next_.begin(),next_.end(),[](const Slot& s){return !s.used;});
                if(slot==next_.end()) return Result::Rejected;
                slot->used=true;slot->source=p.pointerId;
                slot->touch=Normalize(static_cast<UINT32>(slot-next_.begin()+1),p.ptPixelLocation,Down);
            } else {
                if(Terminal(slot->touch.pointerInfo.pointerFlags)) continue;
                if(up) {
                    // UP must use the last successfully injected coordinates.
                    slot->touch.pointerInfo.pointerFlags=POINTER_FLAG_UP|(p.pointerFlags&POINTER_FLAG_CANCELED);
                } else {
                    const auto flags=slot->touch.pointerInfo.pointerFlags==Down?Down:Update;
                    slot->touch=Normalize(slot->touch.pointerInfo.pointerId,p.ptPixelLocation,flags);
                }
            }
        }
        size_t n=0;
        for(const auto& s:next_) if(s.used) packet_[n++]=s.touch;
        if(n && !send(std::span<const POINTER_TOUCH_INFO>(packet_.data(),n))) return Result::SendFailed;
        for(auto& s:next_) if(s.used && Terminal(s.touch.pointerInfo.pointerFlags)) s={};
        active_=next_;lastFrame_=frame;return Result::Forwarded;
    }
    template<class Send> bool Heartbeat(Send send) {
        size_t n=0;
        for(const auto& s:active_) if(s.used) {
            packet_[n]=s.touch;packet_[n++].pointerInfo.pointerFlags=Update;
        }
        return !n || send(std::span<const POINTER_TOUCH_INFO>(packet_.data(),n));
    }
    template<class Send> bool Cancel(Send send) {
        size_t n=0;
        for(const auto& s:active_) if(s.used) {
            packet_[n]=s.touch;packet_[n++].pointerInfo.pointerFlags=POINTER_FLAG_UP|POINTER_FLAG_CANCELED;
        }
        if(n && !send(std::span<const POINTER_TOUCH_INFO>(packet_.data(),n))) return false;
        Reset();return true;
    }
};
inline unsigned RetryDelay(int failures) noexcept {
    return (std::min)(30000u,1500u<<std::clamp(failures-1,0,5));
}
inline bool RelayCanReset(size_t active,double idleMs,DWORD error,bool onlyDown) noexcept {
    return active==0 && idleMs>=60000 && onlyDown && (error==0 || error==ERROR_TIMEOUT);
}
class RelayRecovery {
    int attempts_{};
    unsigned long long deadline_{};
    bool pending_{};
public:
    bool Fail(unsigned long long now,bool retryable,bool desktopSafe) noexcept {
        pending_=desktopSafe && retryable && attempts_<6;
        if(pending_) deadline_=now+RetryDelay(++attempts_);
        return pending_;
    }
    bool Ready(unsigned long long now,size_t physicalContacts,bool desktopSafe) const noexcept {
        return pending_ && desktopSafe && !physicalContacts && now>=deadline_;
    }
    void Pause() noexcept {pending_=false;}
    void Success() noexcept {pending_=false;attempts_=0;}
    int Attempts() const noexcept {return attempts_;}
};
}
