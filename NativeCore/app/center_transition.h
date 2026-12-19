#pragma once
#include <windows.h>
#include <optional>
#include <cstdint>
namespace touchtoys::app {
inline bool CenterActionCurrent(uint64_t captured,uint64_t current,bool interactive,bool safe)noexcept{
    return captured==current&&interactive&&safe;
}
inline bool CenterActionAfterHide(uint64_t captured,uint64_t current,bool visible,bool safe)noexcept{
    return current==captured+1&&!visible&&safe;
}
// Owner-thread transition queue. A nested visibility request invalidates the
// old generation immediately, but acquisition waits for all scopes to unwind.
class CenterTransition {
    HWND owner_{};
    std::optional<bool> pending_;
    unsigned depth_{};
    bool queued_{},fault_{},terminal_{};
    void Schedule()noexcept{
        if(depth_||!pending_||queued_)return;
        queued_=owner_&&PostMessageW(owner_,Message,0,0);
        if(!queued_)fault_=true;
    }
public:
    static constexpr UINT Message=WM_APP+89;
    class Scope {
        CenterTransition& owner_;
    public:
        explicit Scope(CenterTransition& owner)noexcept:owner_(owner){++owner_.depth_;}
        Scope(const Scope&)=delete;
        ~Scope(){--owner_.depth_;owner_.Schedule();}
    };
    void Seal()noexcept{terminal_=true;if(pending_)pending_=false;}
    void Request(HWND owner,bool visible)noexcept{if(terminal_&&visible)return;owner_=owner;pending_=visible;}
    std::optional<bool> Take()noexcept{
        queued_=false;
        if(depth_)return {};
        auto result=pending_;pending_.reset();return result;
    }
    bool Settled()const noexcept{return !depth_&&!pending_&&!fault_;}
    bool TerminalSettled()const noexcept{return terminal_&&Settled()&&!queued_;}
};
}
