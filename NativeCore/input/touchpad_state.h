#pragma once
#include "ball_gesture.h"
#include <array>
#include <map>
#include <cmath>
namespace touchtoys::input {
enum class PadGesture { Tap,DoubleTap,TripleTap,Hold,Up,Down,Left,Right,PinchIn,PinchOut };
inline constexpr std::array<std::wstring_view,10> PadGestureNames{L"Tap",L"DoubleTap",L"TripleTap",L"Hold",L"Up",L"Down",L"Left",L"Right",L"PinchIn",L"PinchOut"};
enum class PadPlacement {Bottom,Top,Left,Right};
struct PadRect {
    double x{},y{},w{},h{};
    bool Contains(double px,double py) const noexcept {return px>=x && py>=y && px<x+w && py<y+h;}
};
struct PadLayout {
    PadRect left,right,middle,surface;
    PadLayout(double w,double h,PadPlacement placement,double mw,double mh) {
        mw=std::clamp(mw,20.,std::min(160.,w/3));mh=std::clamp(mh,24.,std::min(120.,h-60));
        if(placement==PadPlacement::Left || placement==PadPlacement::Right) {
            const double x=placement==PadPlacement::Left?0:w-64-mw,half=(h-30)/2;
            left={x,30,64,half};right={x,30+half,64,half};middle={x+64,30,mw,h-30};
            surface={placement==PadPlacement::Left?64+mw:0.,30,w-64-mw,h-30};
        } else {
            const double y=placement==PadPlacement::Top?30:h-mh,side=(w-mw)/2;
            left={0,y,side,mh};middle={side,y,mw,mh};right={side+mw,y,side,mh};
            surface={0,placement==PadPlacement::Top?30+mh:30,w,h-30-mh};
        }
    }
    WORD Hit(double x,double y) const noexcept {return middle.Contains(x,y)?0x203:left.Contains(x,y)?0x201:right.Contains(x,y)?0x202:0;}
};
struct PadConfig {
    bool enabled{},shake=true;
    double width=360,height=260,opacity=.75,idleOpacity=.4,holdMs=500,middleWidth=36,middleHeight=64;
    PadPlacement placement=PadPlacement::Bottom;
    std::optional<POINT> position;
    std::array<BallBinding,10> middle;
    std::map<std::pair<int,PadGesture>,BallBinding> gestures;
    PadConfig() {
        auto key=[](std::initializer_list<WORD> keys){BallBinding a;a.enabled=true;a.custom={CustomKind::Shortcut,{},keys};return a;};
        middle[size_t(PadGesture::Tap)]=key({0x203});
        middle[size_t(PadGesture::Up)]=key({0x204});middle[size_t(PadGesture::Down)]=key({0x205});
        gestures[{2,PadGesture::PinchOut}]=key({VK_CONTROL,0x204});gestures[{2,PadGesture::PinchIn}]=key({VK_CONTROL,0x205});
    }
    const BallBinding* Find(int fingers,PadGesture kind) const noexcept {
        auto it=gestures.find({fingers,kind});return it==gestures.end()?nullptr:&it->second;
    }
    static bool Bound(const BallBinding* a) noexcept {return a && a->enabled && (!a->command.empty()||a->custom.Valid());}
};
enum class PadEventKind {Move,Wheel,Click,Down,Up,Gesture,Middle};
struct PadEvent {PadEventKind kind;double x{},y{};WORD key{};int fingers{};PadGesture gesture{};};
class PadGestureState {
    struct Contact {double sx,sy,x,y;double Travel()const noexcept{return std::hypot(x-sx,y-sy);}};
    std::map<UINT32,Contact> sequence_;
    std::array<UINT32,5> ids_{};
    size_t count_{};
    int maximum_{},pendingTaps_{},pendingFingers_{};
    uint64_t began_{},pairBegan_{},deadline_{};
    UINT32 scrolling_{};
    bool moved_{},held_{},invalid_{},pinching_{},dragging_{},twoScroll_{},blocked_{};
    double pinchDistance_{};
    const PadConfig* config_{};
    bool Bound(int n,PadGesture g) const noexcept {return config_ && PadConfig::Bound(config_->Find(n,g));}
    bool Swipes(int n) const noexcept {return Bound(n,PadGesture::Up)||Bound(n,PadGesture::Down)||Bound(n,PadGesture::Left)||Bound(n,PadGesture::Right);}
    Contact& At(size_t i) {return sequence_.at(ids_[i]);}
    template<class Emit> void ReleaseDrag(Emit emit) {if(dragging_){dragging_=false;emit(PadEvent{PadEventKind::Up,0,0,0x201});}}
    template<class Emit> void Clear(Emit emit) {
        ReleaseDrag(emit);sequence_.clear();count_=0;maximum_=0;scrolling_=0;
        moved_=held_=invalid_=pinching_=twoScroll_=blocked_=false;
    }
    template<class Emit> void Flush(Emit emit) {
        const int n=pendingFingers_,taps=pendingTaps_;pendingTaps_=0;
        if(!taps) return;
        const auto kind=taps>=3?PadGesture::TripleTap:taps==2?PadGesture::DoubleTap:PadGesture::Tap;
        if(Bound(n,kind)) emit(PadEvent{PadEventKind::Gesture,0,0,0,n,kind});
        else if(taps==1 && n>=1 && n<=3) emit(PadEvent{PadEventKind::Click,0,0,WORD(0x200+n)});
    }
    template<class Emit> void Tap(int n,uint64_t now,Emit emit) {
        if(pendingTaps_ && (pendingFingers_!=n || now>=deadline_)) Flush(emit);
        pendingFingers_=n;++pendingTaps_;deadline_=now+350;
        if(pendingTaps_>=(Bound(n,PadGesture::TripleTap)?3:Bound(n,PadGesture::DoubleTap)?2:1)) Flush(emit);
    }
public:
    explicit PadGestureState(const PadConfig& config):config_(&config){}
    size_t Count() const noexcept {return count_;}
    std::optional<uint64_t> NextDeadline()const noexcept{
        if(!blocked_&&count_&&!moved_&&!held_&&!invalid_&&Bound(maximum_,PadGesture::Hold))
            return began_+uint64_t(std::ceil(std::clamp(config_->holdMs,0.,3000.)));
        if(!count_&&pendingTaps_)return deadline_;
        return {};
    }
    template<class Emit> void Reset(Emit emit){Clear(emit);pendingTaps_=0;}
    template<class Emit> void Tick(uint64_t now,Emit emit){
        if(!blocked_ && count_ && !moved_&&!held_&&!invalid_ && now>=began_ && double(now-began_)>=config_->holdMs && Bound(maximum_,PadGesture::Hold)) {
            held_=true;pendingTaps_=0;ReleaseDrag(emit);emit(PadEvent{PadEventKind::Gesture,0,0,0,maximum_,PadGesture::Hold});
        }
        if(!count_ && pendingTaps_ && now>=deadline_) Flush(emit);
    }
    template<class Emit> void Feed(UINT msg,UINT32 id,double x,double y,uint64_t now,Emit emit) {
        if(!std::isfinite(x)||!std::isfinite(y)) {Reset(emit);return;}
        size_t index=0;while(index<count_ && ids_[index]!=id) ++index;
        if(msg==WM_POINTERDOWN) {
            if(index<count_) return;
            Tick(now,emit);
            if(!count_) {Clear(emit);began_=now;}
            if(blocked_) return;
            if(count_==ids_.size() || sequence_.size()>=32) {ReleaseDrag(emit);blocked_=true;pendingTaps_=0;return;}
            if(count_ && (now-began_>220 || sequence_.contains(id))) invalid_=true;
            sequence_.insert_or_assign(id,Contact{x,y,x,y});ids_[count_++]=id;maximum_=std::max(maximum_,int(count_));
            if(count_==2) {pairBegan_=now;pinchDistance_=std::hypot(At(0).x-At(1).x,At(0).y-At(1).y);}
            if(count_>=3) {ReleaseDrag(emit);scrolling_=id;pairBegan_=now;}
            return;
        }
        if(index==count_) return;
        auto& p=At(index);const double dx=x-p.x,dy=y-p.y;p.x=x;p.y=y;if(p.Travel()>6) moved_=true;
        if(msg==WM_POINTERUPDATE && !blocked_ && !held_) {
            if(maximum_==2 && count_==2 && (Bound(2,PadGesture::PinchIn)||Bound(2,PadGesture::PinchOut))) {
                auto& a=At(0);auto& b=At(1);
                const double ax=a.x-a.sx,ay=a.y-a.sy,bx=b.x-b.sx,by=b.y-b.sy;
                const double distance=std::hypot(a.x-b.x,a.y-b.y),original=std::hypot(a.sx-b.sx,a.sy-b.sy);
                if(!pinching_ && std::abs(distance-original)>12 && a.Travel()>4 && b.Travel()>4 && ax*bx+ay*by<0 && std::abs(distance-original)>std::hypot((ax+bx)/2,(ay+by)/2)*1.3) {
                    pinching_=true;twoScroll_=false;ReleaseDrag(emit);
                }
                if(pinching_) {
                    const int steps=int(std::clamp((distance-pinchDistance_)/12,-16.,16.));
                    pinchDistance_+=steps*12;
                    auto g=steps>0?PadGesture::PinchOut:PadGesture::PinchIn;
                    if(Bound(2,g)) for(int i=0;i<std::abs(steps);++i) emit(PadEvent{PadEventKind::Gesture,0,0,0,2,g});
                    return;
                }
            }
            if(!invalid_ && Swipes(maximum_)) {ReleaseDrag(emit);return;}
            if(maximum_==1) emit(PadEvent{PadEventKind::Move,dx,dy});
            else if(maximum_==2 && count_==2) {
                auto& b=At(1-index);
                if(p.Travel()>6 && b.Travel()>6 && (p.x-p.sx)*(b.x-b.sx)+(p.y-p.sy)*(b.y-b.sy)>0) {ReleaseDrag(emit);twoScroll_=true;}
                if(twoScroll_) emit(PadEvent{PadEventKind::Wheel,dx*1.5,-dy*1.5});
                else if(p.Travel()>6 && b.Travel()<8 && now-pairBegan_>=130) {
                    if(!dragging_) {dragging_=true;emit(PadEvent{PadEventKind::Down,0,0,0x201});}
                    emit(PadEvent{PadEventKind::Move,dx,dy});
                }
            } else if(maximum_==3 && count_==3 && id==scrolling_ && now-pairBegan_>=130 && p.Travel()>6) {
                auto& a=At((index+1)%3);auto& b=At((index+2)%3);
                if(a.Travel()<8 && b.Travel()<8 && p.sx>=std::min(a.sx,b.sx)-24 && p.sx<=std::max(a.sx,b.sx)+24)
                    emit(PadEvent{PadEventKind::Wheel,0,-dy*3});
            }
        }
        if(msg!=WM_POINTERUP) return;
        ReleaseDrag(emit);ids_[index]=ids_[--count_];
        if(count_) {twoScroll_=false;scrolling_=0;return;}
        const int n=maximum_;const bool tap=!blocked_&&!moved_&&!held_&&!invalid_&&now-began_<=600;
        std::optional<PadGesture> swipe;
        if(!blocked_&&!pinching_&&!held_&&!invalid_&&moved_&&now-began_<=1800&&sequence_.size()==size_t(n)) {
            double ax=0,ay=0;for(auto& [key,c]:sequence_) {ax+=c.x-c.sx;ay+=c.y-c.sy;}
            ax/=n;ay/=n;const bool horizontal=std::abs(ax)>std::abs(ay);
            const double major=horizontal?ax:ay,minor=horizontal?ay:ax;
            if(std::abs(major)>=40 && std::abs(major)>1.4*std::abs(minor) &&
                std::all_of(sequence_.begin(),sequence_.end(),[&](auto& v){const auto& c=v.second;return (horizontal?c.x-c.sx:c.y-c.sy)*(major>0?1:-1)>=24;}))
                swipe=horizontal?(major>0?PadGesture::Right:PadGesture::Left):(major>0?PadGesture::Down:PadGesture::Up);
        }
        Clear(emit);if(tap) Tap(n,now,emit);else {pendingTaps_=0;if(swipe && Bound(n,*swipe)) emit(PadEvent{PadEventKind::Gesture,0,0,0,n,*swipe});}
    }
};
class PadMiddleState {
    const PadConfig* config_;
    bool active_{},scrolled_{},held_{};
    double sx_{},sy_{},lastY_{},travel_{};
    uint64_t began_{},deadline_{};
    int taps_{};
    bool Bound(PadGesture g) const {return PadConfig::Bound(&config_->middle[size_t(g)]);}
    template<class Emit> void Flush(Emit emit) {
        const int n=taps_;taps_=0;if(n) emit(PadEvent{PadEventKind::Middle,0,0,0,0,n>=3?PadGesture::TripleTap:n==2?PadGesture::DoubleTap:PadGesture::Tap});
    }
public:
    explicit PadMiddleState(const PadConfig& config):config_(&config){}
    void Reset() noexcept {active_=scrolled_=held_=false;taps_=0;travel_=0;}
    std::optional<uint64_t> NextDeadline()const noexcept{
        if(active_&&!scrolled_&&!held_&&travel_<=6&&Bound(PadGesture::Hold))
            return began_+uint64_t(std::ceil(std::clamp(config_->holdMs,0.,3000.)));
        if(!active_&&taps_)return deadline_;
        return {};
    }
    template<class Emit> void Tick(uint64_t now,Emit emit) {
        if(active_&&!scrolled_&&!held_&&travel_<=6&&now>=began_&&double(now-began_)>=config_->holdMs&&Bound(PadGesture::Hold)) {
            held_=true;taps_=0;emit(PadEvent{PadEventKind::Middle,0,0,0,0,PadGesture::Hold});
        }
        if(!active_ && taps_ && now>=deadline_) Flush(emit);
    }
    template<class Emit> void Down(double x,double y,uint64_t now,Emit emit) {Tick(now,emit);active_=true;scrolled_=held_=false;travel_=0;sx_=x;sy_=lastY_=y;began_=now;}
    template<class Emit> void Move(double x,double y,Emit emit) {
        if(!active_) return;
        travel_=std::max(travel_,std::hypot(x-sx_,y-sy_));const double delta=y-lastY_;lastY_=y;
        if(held_) return;
        if(std::abs(y-sy_)>6) scrolled_=true;
        if(scrolled_) {taps_=0;if(delta) emit(PadEvent{PadEventKind::Middle,0,std::abs(delta),0,0,delta<0?PadGesture::Up:PadGesture::Down});}
    }
    template<class Emit> void Up(double x,double y,uint64_t now,Emit emit) {
        if(!active_) return;
        Move(x,y,emit);Tick(now,emit);active_=false;
        if(scrolled_||held_||travel_>6) return;
        ++taps_;deadline_=now+350;if(taps_>=(Bound(PadGesture::TripleTap)?3:Bound(PadGesture::DoubleTap)?2:1)) Flush(emit);
    }
};
}
