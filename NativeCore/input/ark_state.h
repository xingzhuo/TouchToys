#pragma once
#include "ball_gesture.h"
#include <limits>
#include <span>
namespace touchtoys::input {
struct ArkBubble {
    bool pinned{},keyBinding{};
    double x{},y{};
    std::optional<POINT> fixed;
    BallBinding action;
};
struct ArkProfile {
    std::wstring target;
    bool enabled{},mouse=true,follow=true,allPinned{},shake=true;
    double size=58,opacity=1,idleOpacity=.2,idleMs=2000,holdMs=200;
    double panelOpacity=1,bubbleOpacity=1;
    unsigned color=0x30343b,bubbleColor=0x30343b;
    std::optional<POINT> position;
    std::array<BallBinding,5> gestures; // tap,double,triple,drag,hold
    std::vector<ArkBubble> bubbles;
    ArkProfile() {
        gestures[0].enabled=true;gestures[0].command=L"ArkMenu";
        for(int i:{3,4}) {gestures[i].enabled=true;gestures[i].command=L"ArkMove";}
        constexpr WORD keys[]={'C','V','A','Z','Y',VK_RETURN};
        for(int i=0;i<6;++i) {
            ArkBubble b;b.keyBinding=true;b.x=i%2==0?-145:70;b.y=(i/2-1)*58;
            b.action.enabled=true;b.action.custom={CustomKind::Shortcut,{},i==5?std::vector<WORD>{keys[i]}:std::vector<WORD>{VK_CONTROL,keys[i]}};
            bubbles.push_back(std::move(b));
        }
    }
};
inline double ArkEase(double current,double target,double step) noexcept {
    const auto next=current+(target-current)*std::clamp(step,0.,1.);
    return std::abs(next-target)<.01?target:next;
}
inline POINT ArkSnap(POINT proposed,int width,int height,RECT work,std::span<const RECT> others,double scale) noexcept {
    const double tolerance=8*scale;
    double bestX=tolerance+1,bestY=tolerance+1,dx=0,dy=0;
    auto align=[&](RECT r) {
        for(double d:{double(r.left)-proposed.x,(double(r.left)+r.right-width)/2-proposed.x,double(r.right)-width-proposed.x})
            if(std::abs(d)<=tolerance && std::abs(d)<bestX) {bestX=std::abs(d);dx=d;}
        for(double d:{double(r.top)-proposed.y,(double(r.top)+r.bottom-height)/2-proposed.y,double(r.bottom)-height-proposed.y})
            if(std::abs(d)<=tolerance && std::abs(d)<bestY) {bestY=std::abs(d);dy=d;}
    };
    for(auto r:others) align(r);align(work);
    return {proposed.x+LONG(std::lround(dx)),proposed.y+LONG(std::lround(dy))};
}
class ArkContactOwner {
    int slot_=-2;
public:
    bool Begin(int slot) noexcept {if(slot_!=-2) return false;slot_=slot;return true;}
    bool Owns(int slot) const noexcept {return slot_==slot;}
    bool Busy() const noexcept {return slot_!=-2;}
    void End(int slot) noexcept {if(Owns(slot)) slot_=-2;}
    void Reset() noexcept {slot_=-2;}
};
inline int ArkSelectedProfile(int match) noexcept {return match<0?0:match;}
inline bool ArkBubbleVisible(const ArkProfile& p,size_t index,bool expanded) noexcept {
    return p.enabled && index<p.bubbles.size() && (expanded || p.allPinned || p.bubbles[index].pinned);
}
inline bool ArkHoldable(const BallBinding& a) noexcept {
    return a.enabled && a.custom.kind==CustomKind::Shortcut && !a.custom.keys.empty() &&
        std::all_of(a.custom.keys.begin(),a.custom.keys.end(),[](WORD k){return SupportedInput(k);});
}
inline POINT ArkBound(POINT p,RECT r,int width,int height) noexcept {
    return {std::clamp(p.x,r.left,std::max(r.left,r.right-width)),std::clamp(p.y,r.top,std::max(r.top,r.bottom-height))};
}
inline POINT ArkBubblePosition(const ArkProfile& p,const ArkBubble& b,POINT main,double scale) noexcept {
    if(!p.follow && b.fixed) return *b.fixed;
    return {main.x+LONG(std::lround(b.x*scale)),main.y+LONG(std::lround(b.y*scale))};
}
enum class ArkEventKind { Invoke,Acquire,Release,Changed };
struct ArkEvent {ArkEventKind kind;int slot;int gesture=-1;}; // slot -1 main, >=0 bubble
class ArkState {
    ArkProfile profile_;
    bool expanded_{},armed_{},dragging_{},consumed_{};
    int pressed_=-2,pending_=-2,taps_{},held_=-1;
    POINT origin_{},initial_{},position_{};
    uint64_t started_{},deadline_{};
public:
    const ArkProfile& Profile() const noexcept {return profile_;}
    bool Expanded() const noexcept {return expanded_;}
    int Held() const noexcept {return held_;}
    bool Pressed() const noexcept {return pressed_!=-2;}
    bool Dragging() const noexcept {return dragging_;}
    int PressedSlot() const noexcept {return pressed_;}
    POINT Position() const noexcept {return position_;}
    bool Visible(size_t i) const noexcept {return ArkBubbleVisible(profile_,i,expanded_);}
    template<class Emit> void Release(Emit emit) {
        if(held_>=0) {const int old=held_;held_=-1;emit(ArkEvent{ArkEventKind::Release,old});}
    }
    template<class Emit> void Cancel(Emit emit) {
        pressed_=pending_=-2;taps_=0;deadline_=0;dragging_=armed_=consumed_=false;Release(emit);
    }
    template<class Emit> void Configure(ArkProfile p,POINT position,Emit emit) {
        Cancel(emit);profile_=std::move(p);position_=position;expanded_=false;
    }
    void SetPosition(POINT p) noexcept {position_=p;}
    void SetBubblePosition(size_t i,POINT p,double scale) {
        if(i>=profile_.bubbles.size() || scale<=0) return;
        auto& b=profile_.bubbles[i];
        if(profile_.follow) {b.x=(double(p.x)-position_.x)/scale;b.y=(double(p.y)-position_.y)/scale;}else b.fixed=p;
    }
    void SetEnabled(bool enabled) noexcept {profile_.enabled=enabled;}
    void InitializeFixed(double scale) {
        if(!profile_.follow) for(auto& b:profile_.bubbles)
            if(!b.fixed) b.fixed=ArkBubblePosition(profile_,b,position_,scale);
    }
    void ToggleMenu(double scale) {expanded_=!expanded_;InitializeFixed(scale);}
    void EnterMove() noexcept {armed_=pressed_==-2;dragging_=pressed_==-1;consumed_=dragging_;}
    void RejectHeld() noexcept {held_=-1;}
    template<class Emit> void Flush(Emit emit) {
        const int slot=pending_,count=taps_;pending_=-2;taps_=0;deadline_=0;
        if(!count) return;
        if(slot==-1) {
            if(profile_.allPinned) {Release(emit);profile_.allPinned=false;expanded_=false;emit(ArkEvent{ArkEventKind::Changed,-1});}
            else emit(ArkEvent{ArkEventKind::Invoke,-1,std::min(count,3)-1});
        } else if(slot>=0 && size_t(slot)<profile_.bubbles.size()) {
            auto& b=profile_.bubbles[slot];
            if(count>=2 && (b.pinned || profile_.allPinned)) {
                if(held_==slot) {Release(emit);return;}
                Release(emit);
                if(b.keyBinding && ArkHoldable(b.action)) {held_=slot;emit(ArkEvent{ArkEventKind::Acquire,slot});}
            } else {
                Release(emit);expanded_=false;emit(ArkEvent{ArkEventKind::Invoke,slot});
            }
        }
    }
    template<class Emit> bool Down(int slot,POINT p,double scale,uint64_t now,Emit emit) {
        if(!profile_.enabled || Pressed() || slot< -1 || (slot>=0 && !Visible(size_t(slot)))) return false;
        if(taps_ && (slot!=pending_ || now>=deadline_)) Flush(emit);
        if(!profile_.enabled || (slot>=0 && !Visible(size_t(slot)))) return false;
        pressed_=slot;origin_=p;initial_=slot==-1?position_:ArkBubblePosition(profile_,profile_.bubbles[slot],position_,scale);
        started_=now;dragging_=armed_&&slot==-1;armed_=false;consumed_=false;return true;
    }
    template<class Emit> void Move(POINT p,double scale,Emit emit) {
        if(!Pressed() || scale<=0) return;
        const double dx=double(p.x)-origin_.x,dy=double(p.y)-origin_.y;
        if(!dragging_ && std::max(std::abs(dx),std::abs(dy))<8*scale) return;
        if(!dragging_ && pressed_==-1 && !consumed_) {
            const auto& a=profile_.gestures[3];
            if(!a.enabled || a.command!=L"ArkMove") {consumed_=true;emit(ArkEvent{ArkEventKind::Invoke,-1,3});return;}
        }
        if(consumed_ && !dragging_) return;
        dragging_=consumed_=true;taps_=0;pending_=-2;Release(emit);
        POINT next{initial_.x+LONG(dx),initial_.y+LONG(dy)};
        if(pressed_==-1) position_=next;
        else SetBubblePosition(size_t(pressed_),next,scale);
        emit(ArkEvent{ArkEventKind::Changed,pressed_});
    }
    std::optional<uint64_t> NextDeadline()const noexcept{
        if(Pressed()&&!dragging_&&!consumed_)
            return started_+(pressed_==-1?uint64_t(std::ceil(std::clamp(profile_.holdMs,0.,3000.))):500);
        if(!Pressed()&&taps_)return deadline_;
        return {};
    }
    template<class Emit> void Tick(uint64_t now,double scale,Emit emit) {
        if(Pressed() && !dragging_ && !consumed_ && now>=started_ &&
            double(now-started_)>=(pressed_==-1?profile_.holdMs:500)) {
            consumed_=true;taps_=0;pending_=-2;
            if(pressed_==-1) {profile_.allPinned=true;InitializeFixed(scale);}
            else {auto& b=profile_.bubbles[pressed_];b.pinned=!b.pinned;if(held_==pressed_) Release(emit);}
            emit(ArkEvent{ArkEventKind::Changed,pressed_});
        }
        if(!Pressed() && taps_ && now>=deadline_) Flush(emit);
    }
    template<class Emit> void Up(uint64_t now,uint32_t interval,Emit emit) {
        if(!Pressed()) return;
        const int slot=pressed_;pressed_=-2;
        if(dragging_ || consumed_) {dragging_=false;return;}
        pending_=slot;++taps_;
        if(slot>=0 && (!(profile_.bubbles[slot].pinned||profile_.allPinned)||taps_>=2)) Flush(emit);
        else if(slot==-1 && (taps_>=3 || (!profile_.gestures[1].enabled && !profile_.gestures[2].enabled))) Flush(emit);
        else deadline_=now+interval;
    }
};
}
