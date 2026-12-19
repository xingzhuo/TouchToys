#pragma once
#include "tablet_buttons.h"
#include <mutex>
#include <climits>
namespace touchtoys::input {
enum class TabletVerifyState { Waiting,Testing,Passed,Failed,Cancelled };
enum class TabletVerifyFailure { None,Timeout,UnexpectedMask,UnexpectedGesture,Clock,Disconnected,Unsafe };
struct TabletVerifyProgress {
    TabletVerifyState state{TabletVerifyState::Waiting};
    TabletVerifyFailure failure{};
    unsigned step{},mask{},reports{},lastGesture{15},warmupSeen{};
    bool coverage{};
};
inline constexpr std::array<unsigned,15> TabletVerifyOrder{0,4,8,1,5,9,2,6,10,3,7,11,12,13,14};
inline constexpr std::array<unsigned,15> TabletVerifyMasks{1,1,1,1,2,2,2,2,4,4,4,4,3,5,6};
class TabletVerifier {
    TabletVerifyProgress p_;
    TabletGestures gestures_;
    uint64_t start_{},last_{},stepStart_{},releaseAt_{};
    bool began_{},observedExpected_{},matched_{},releaseSeen_{};
    bool Terminal()const noexcept{return p_.state==TabletVerifyState::Passed||p_.state==TabletVerifyState::Failed||p_.state==TabletVerifyState::Cancelled;}
    void Fail(TabletVerifyFailure reason)noexcept{if(!Terminal()){p_.state=TabletVerifyState::Failed;p_.failure=reason;}}
    void Emit(unsigned slot)noexcept{
        p_.lastGesture=slot;
        if(slot!=TabletVerifyOrder[p_.step]||matched_||!observedExpected_)Fail(TabletVerifyFailure::UnexpectedGesture);
        else matched_=true;
    }
    bool CheckTime(uint64_t now)noexcept{
        if(Terminal())return false;
        if(now<last_){Fail(TabletVerifyFailure::Clock);return false;}
        last_=now;
        if(now-start_>360000||now-stepStart_>30000){Fail(TabletVerifyFailure::Timeout);return false;}
        return true;
    }
    void Advance(uint64_t now){
        if(Terminal()||!matched_||!releaseSeen_||p_.mask||gestures_.Pending()||now-releaseAt_<450)return;
        if(++p_.step==TabletVerifyOrder.size()){p_.state=TabletVerifyState::Passed;return;}
        stepStart_=now;observedExpected_=matched_=releaseSeen_=false;p_.lastGesture=15;
        gestures_.Reset();gestures_.Update(0,now,[](unsigned){});
    }
public:
    explicit TabletVerifier(uint64_t now):start_(now),last_(now),stepStart_(now){}
    TabletVerifyProgress Progress()const noexcept{return p_;}
    void Abort(TabletVerifyFailure reason)noexcept{
        if(Terminal())return;
        if(reason==TabletVerifyFailure::Disconnected||reason==TabletVerifyFailure::Timeout)Fail(reason);
        else {p_.state=TabletVerifyState::Cancelled;p_.failure=reason;}
    }
    void Report(unsigned mask,bool coverage,uint64_t now){
        if(!CheckTime(now))return;
        if(p_.reports!=UINT_MAX)++p_.reports;
        p_.coverage=coverage;p_.mask=mask&7;if(!began_)p_.warmupSeen|=p_.mask;
        if(!coverage){if(began_)Fail(TabletVerifyFailure::Disconnected);return;}
        if(!began_){
            // Warm-up reports, including held-on-connect keys, never count.
            if(p_.mask==0&&p_.warmupSeen==7){began_=true;p_.state=TabletVerifyState::Testing;stepStart_=now;gestures_.Update(0,now,[](unsigned){});}
            return;
        }
        const auto expected=TabletVerifyMasks[TabletVerifyOrder[p_.step]];
        if((p_.mask&~expected)!=0){Fail(TabletVerifyFailure::UnexpectedMask);return;}
        if(p_.mask==expected)observedExpected_=true;
        if(p_.mask){releaseSeen_=false;}else if(!releaseSeen_){releaseSeen_=true;releaseAt_=now;}
        gestures_.Update(p_.mask,now,[&](unsigned slot){if(!Terminal())Emit(slot);});
        Advance(now);
    }
    void Tick(uint64_t now){
        if(!CheckTime(now)||!began_)return;
        gestures_.Flush(now,[&](unsigned slot){if(!Terminal())Emit(slot);});
        Advance(now);
    }
};
class TabletVerificationSession {
    std::mutex lock_;
    TabletVerifier verifier_;
public:
    explicit TabletVerificationSession(uint64_t now):verifier_(now){}
    void Report(unsigned mask,bool coverage,uint64_t now){std::lock_guard lock(lock_);verifier_.Report(mask,coverage,now);}
    void Tick(uint64_t now){std::lock_guard lock(lock_);verifier_.Tick(now);}
    void Abort(TabletVerifyFailure why){std::lock_guard lock(lock_);verifier_.Abort(why);}
    TabletVerifyProgress Progress(){std::lock_guard lock(lock_);return verifier_.Progress();}
    bool Finished(){
        const auto state=Progress().state;
        return state==TabletVerifyState::Passed||state==TabletVerifyState::Failed||state==TabletVerifyState::Cancelled;
    }
};
}