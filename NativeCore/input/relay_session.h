#pragma once
#include "touch_relay.h"
#include "multi_session.h"
namespace touchtoys::input {
// Host adapter: physical frames must be forwarded successfully before recognition.
// Registration, desktop checks and OS action dispatch belong to the future host.
class RelaySession {
    TouchRelay relay_;
    MultiSession multi_;
    RelayRecovery recovery_;
    std::array<UINT32,256> physical_{};
    size_t count_{};
    bool paused_{true},blocked_{},reserved_{},physicalFault_{};
    double scale_{1};
    bool Contains(UINT32 id) const noexcept {
        return std::find(physical_.begin(),physical_.begin()+count_,id)!=physical_.begin()+count_;
    }
    void Observe(const POINTER_INFO& p) noexcept {
        if(p.pointerFlags&POINTER_FLAG_DOWN) {
            if(!p.pointerId)physicalFault_=true;
            else if(!Contains(p.pointerId)){if(count_<physical_.size())physical_[count_++]=p.pointerId;else physicalFault_=true;}
        }
        if(p.pointerFlags&(POINTER_FLAG_UP|POINTER_FLAG_CANCELED)) {
            auto end=physical_.begin()+count_;
            auto it=std::find(physical_.begin(),end,p.pointerId);
            if(it!=end) {*it=physical_[--count_];}
        }
    }
public:
    void Configure(MultiOptions options) {
        multi_.Configure(std::move(options));
        blocked_=count_!=0;
    }
    size_t PhysicalCount() const noexcept {return count_;}
    bool PhysicalTrackingValid()const noexcept{return !physicalFault_;}
    std::span<const UINT32> PhysicalIds() const noexcept {return {physical_.data(),count_};}
    size_t InjectedCount() const noexcept {return relay_.Count();}
    bool Paused() const noexcept {return paused_;}
    bool NeedsTick()const noexcept{return !paused_&&!blocked_&&multi_.NeedsTick();}
    void SuppressRecognition() {blocked_=true;multi_.Cancel();}
    template<class Dispatch> void SuppressRecognition(Dispatch dispatch) {
        multi_.CancelPanel(dispatch);SuppressRecognition();
    }
    template<class Dispatch> void GeometryChanged(Dispatch dispatch) {
        multi_.CancelPanel(dispatch);multi_.Cancel();blocked_=count_!=0;
    }
    double Scale() const noexcept {return scale_;}
    // Caller must confirm all physical contacts have ended and registration succeeded.
    bool Resume(bool desktopSafe) {
        if(!desktopSafe || physicalFault_ || count_ || relay_.Count()) return false;
        relay_.Reset();multi_.Cancel();recovery_.Success();paused_=blocked_=reserved_=false;return true;
    }
    template<class Send> bool Pause(bool desktopSafe,Send send) {
        paused_=true;blocked_=true;multi_.Cancel();recovery_.Pause();
        if(!desktopSafe) return relay_.Count()==0;
        return relay_.Cancel(send);
    }
    bool RecoveryReady(uint64_t now,bool desktopSafe) const noexcept {
        return recovery_.Ready(now,count_,desktopSafe);
    }
    template<class Send,class Dispatch>
    bool Frame(UINT32 frame,std::span<const POINTER_TOUCH_INFO> input,double scale,uint64_t now,
               bool desktopSafe,bool reserved,Send send,Dispatch dispatch) {
        if(physicalFault_)return false;
        if(!desktopSafe) {
            paused_=blocked_=true;multi_.Cancel();recovery_.Pause();
            for(const auto& t:input) Observe(t.pointerInfo);
            return false;
        }
        if(paused_) {
            for(const auto& t:input) Observe(t.pointerInfo);
            return false;
        }
        // Reserve only a fresh sequence and keep that decision until its last UP.
        if(reserved && !count_ && !relay_.Count()) { reserved_=true; blocked_=true; multi_.Cancel(); }
        const auto result=relay_.Forward(frame,reserved_?std::span<const POINTER_TOUCH_INFO>{}:input,send);
        if(result==TouchRelay::Result::Duplicate) return true;
        if(result!=TouchRelay::Result::Forwarded) {
            for(const auto& t:input) Observe(t.pointerInfo);
            paused_=blocked_=true;multi_.Cancel();
            relay_.Cancel(send);
            recovery_.Fail(now,true,true);
            return false;
        }
        // DOWN before terminal contacts, as in the managed relay.
        for(int pass=0;pass<2;++pass) for(const auto& t:input) {
            const auto& p=t.pointerInfo;
            const bool down=(p.pointerFlags&POINTER_FLAG_DOWN)!=0;
            if(down!=(pass==0)) continue;
            const bool known=Contains(p.pointerId);
            const bool start=down&&!known;
            const bool up=(p.pointerFlags&POINTER_FLAG_UP)!=0;
            const bool cancel=(p.pointerFlags&POINTER_FLAG_CANCELED)!=0;
            if(start && count_==0) scale_=std::isfinite(scale)&&scale>0?scale:1;
            Observe(p);
            if(!physicalFault_ && !blocked_ && (start||known))
                multi_.Feed(p.pointerId,p.ptPixelLocation.x/scale_,p.ptPixelLocation.y/scale_,
                    start,up,cancel,now,dispatch);
        }
        if(physicalFault_){Pause(desktopSafe,send);return false;}
        if(!count_) blocked_=reserved_=false;
        return true;
    }
    template<class Dispatch> void Tick(uint64_t now,bool desktopSafe,Dispatch dispatch) {
        if(!paused_ && !blocked_ && desktopSafe) multi_.Tick(now,dispatch);
    }
    template<class Send> bool Heartbeat(uint64_t now,bool desktopSafe,Send send) {
        if(paused_ || !desktopSafe) return false;
        if(relay_.Heartbeat(send)) return true;
        paused_=blocked_=true;multi_.Cancel();
        relay_.Cancel(send);recovery_.Fail(now,true,true);
        return false;
    }
};
}
