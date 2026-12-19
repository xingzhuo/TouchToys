#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
namespace touchtoys::input {
enum class MultiGesture { Tap,DoubleTap,TripleTap,Hold,Up,Down,Left,Right,Custom };
struct MultiMatch { int fingers{}; MultiGesture gesture{}; double x{},y{}; int phase=-1; double distance{}; };
struct MultiDrag { MultiMatch match; double distance{}; };
inline double Accuracy(double strictness) noexcept {
    return std::clamp((std::isfinite(strictness)?strictness-30:30.)/60.,0.,1.);
}
class MultiTouchRecognizer {
    struct Finger { double x,y,lastX,lastY,maxDistance; bool active; };
    std::map<std::uint32_t,Finger> fingers_;
    std::uint64_t started_{};
    int peak_{};
    bool invalid_{},releasing_{},completedInvalid_{};
    double completedDx_{},completedDy_{};
    MultiMatch Match(MultiGesture g,bool origin=false) const {
        MultiMatch m{peak_,g};
        for(auto const& [id,f]:fingers_) { m.x+=origin?f.x:f.lastX; m.y+=origin?f.y:f.lastY; }
        m.x/=fingers_.size(); m.y/=fingers_.size(); return m;
    }
    static MultiGesture Direction(double dx,double dy) noexcept {
        return std::abs(dx)>std::abs(dy)?(dx>0?MultiGesture::Right:MultiGesture::Left):
            (dy>0?MultiGesture::Down:MultiGesture::Up);
    }
    double Delta(bool horizontal) const {
        double d=0; for(auto const& [id,f]:fingers_) d+=horizontal?f.lastX-f.x:f.lastY-f.y;
        return fingers_.empty()?0:d/fingers_.size();
    }
public:
    bool Invalid() const noexcept { return invalid_; }
    bool CompletedInvalid() const noexcept {return completedInvalid_;}
    double CompletedDistance(MultiGesture g) const noexcept {
        switch(g) {
        case MultiGesture::Up:return (std::max)(0.,-completedDy_);
        case MultiGesture::Down:return (std::max)(0.,completedDy_);
        case MultiGesture::Left:return (std::max)(0.,-completedDx_);
        case MultiGesture::Right:return (std::max)(0.,completedDx_);
        default:return 0;
        }
    }
    void Reset() noexcept { fingers_.clear(); peak_=0; invalid_=releasing_=false; }
    std::optional<MultiDrag> CurrentDrag(double strictness=60) const {
        if(invalid_ || releasing_ || peak_<2 || fingers_.size()!=size_t(peak_)) return {};
        const double dx=Delta(true),dy=Delta(false),a=Accuracy(strictness);
        const auto major=(std::max)(std::abs(dx),std::abs(dy)),minor=(std::min)(std::abs(dx),std::abs(dy));
        if(major<12 || major<(1.15+.7*a)*minor) return {};
        return MultiDrag{Match(Direction(dx,dy),true),major};
    }
    double DragDistance(MultiGesture g) const {
        switch(g) {
        case MultiGesture::Up:return (std::max)(0.,-Delta(false));
        case MultiGesture::Down:return (std::max)(0.,Delta(false));
        case MultiGesture::Left:return (std::max)(0.,-Delta(true));
        case MultiGesture::Right:return (std::max)(0.,Delta(true));
        default:return 0;
        }
    }
    std::optional<MultiMatch> Held(std::uint64_t now,double duration,double strictness) const {
        if(invalid_ || releasing_ || !peak_ || now<started_ || double(now-started_)<duration) return {};
        const double tolerance=24-20*Accuracy(strictness);
        for(auto const& [id,f]:fingers_) if(f.maxDistance>tolerance) return {};
        return Match(MultiGesture::Hold);
    }
    std::optional<MultiMatch> Feed(std::uint32_t id,double x,double y,bool down,bool up,bool cancel,
            std::uint64_t now,double spacing,double hold,double strictness=60) {
        const double a=Accuracy(strictness);
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(spacing)||spacing<=0||!std::isfinite(hold)||hold<0) {
            invalid_=true; cancel=true; x=y=0;
        }
        if(down) {
            if(fingers_.empty()) started_=now;
            if(releasing_ || now<started_ || now-started_>220 || fingers_.contains(id) || fingers_.size()>=5) invalid_=true;
            if(fingers_.size()>=256 && !fingers_.contains(id)) { invalid_=true; return {}; }
            fingers_.try_emplace(id,Finger{x,y,x,y,0,true});
            int active=0;
            for(auto const& [key,f]:fingers_) { active+=f.active; if(std::hypot(x-f.x,y-f.y)>spacing) invalid_=true; }
            peak_=(std::max)(peak_,active);
        }
        if(cancel) invalid_=true;
        if(auto it=fingers_.find(id);it!=fingers_.end()) {
            auto& f=it->second; f.lastX=x; f.lastY=y;
            f.maxDistance=(std::max)(f.maxDistance,std::hypot(x-f.x,y-f.y));
            if(up||cancel) { f.active=false; releasing_=true; }
        }
        if(fingers_.empty()) { Reset(); return {}; }
        for(auto const& [key,f]:fingers_) if(f.active) return {};
        std::optional<MultiMatch> result;
        if(!invalid_ && now>=started_ && peak_>=1 && peak_<=5 && size_t(peak_)==fingers_.size()) {
            const double elapsed=double(now-started_),dx=Delta(true),dy=Delta(false);
            bool stationary=true;
            for(auto const& [key,f]:fingers_) stationary=stationary && f.maxDistance<=24-20*a;
            if(stationary) {
                if(elapsed>=hold && elapsed<=10000) result=Match(MultiGesture::Hold);
                else if(peak_>=2 && elapsed<=500) result=Match(MultiGesture::Tap);
            } else if(peak_>=2 && elapsed<=1800) {
                const bool horizontal=std::abs(dx)>std::abs(dy);
                const double major=horizontal?dx:dy,minor=horizontal?dy:dx;
                bool aligned=std::abs(major)>=48+32*a && std::abs(major)>=(1.15+.7*a)*std::abs(minor);
                for(auto const& [key,f]:fingers_) {
                    const double primary=horizontal?f.lastX-f.x:f.lastY-f.y,secondary=horizontal?f.lastY-f.y:f.lastX-f.x;
                    aligned=aligned && primary*(major>0?1:-1)>=36+24*a && std::abs(primary)>=(1.05+.5*a)*std::abs(secondary);
                }
                if(aligned) result=Match(Direction(dx,dy));
            }
        }
        completedDx_=Delta(true);completedDy_=Delta(false);completedInvalid_=invalid_ || now<started_;
        Reset(); return result;
    }
};
class MultiTapSequence {
    std::optional<MultiMatch> pending_;
    int count_{};
    std::uint64_t deadline_{};
    bool Different(MultiMatch m,std::uint64_t now) const {
        return pending_ && (now>deadline_ || pending_->fingers!=m.fingers ||
            std::hypot(pending_->x-m.x,pending_->y-m.y)>48);
    }
public:
    bool Pending()const noexcept{return pending_.has_value();}
    void Reset() noexcept { pending_.reset(); count_=0; }
    std::optional<MultiMatch> Flush(std::uint64_t now) {
        if(!pending_ || now<deadline_) return {};
        auto m=*pending_; m.gesture=count_==3?MultiGesture::TripleTap:count_==2?MultiGesture::DoubleTap:MultiGesture::Tap;
        Reset(); return m;
    }
    std::optional<MultiMatch> Displaced(MultiMatch m,std::uint64_t now) {
        return Different(m,now)?Flush(deadline_):std::nullopt;
    }
    std::optional<MultiMatch> Feed(MultiMatch m,std::uint64_t now,int maximum) {
        if(m.gesture!=MultiGesture::Tap) { Reset(); return m; }
        if(!pending_ || Different(m,now)) count_=0;
        pending_=m; ++count_; deadline_=now+400;
        return count_>=std::clamp(maximum,1,3)?Flush(deadline_):std::nullopt;
    }
};
}
