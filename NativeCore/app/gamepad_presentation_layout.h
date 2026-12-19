#pragma once
#include "../input/gamepad_state.h"
#include "../input/ark_state.h"
#include <array>
#include <cstdint>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace touchtoys::app {
// A stable compact slot list for one layout generation. Disabled shields
// retain their original config indices but never acquire a presentation slot.
enum class GamepadNodeRole:uint8_t{Control,Selector,Shield};
struct GamepadNodeKey{
    GamepadNodeRole role{};
    size_t configIndex{};
    size_t nativeIndex{};
    bool operator==(const GamepadNodeKey&)const=default;
};
inline std::optional<std::vector<GamepadNodeKey>> GamepadPresentationNodes(const input::GamepadConfig& config,size_t index){
    if(index>=config.layouts.size()||index>65535)return {};
    const auto& layout=config.layouts[index];
    if(!layout.target.empty()||layout.controls.empty()||layout.controls.size()>128)return {};
    std::vector<GamepadNodeKey> nodes;nodes.reserve(layout.controls.size());
    for(size_t i=0;i<layout.controls.size();++i)nodes.push_back({GamepadNodeRole::Control,i,i});
    if(config.showSelector)nodes.push_back({GamepadNodeRole::Selector,0,layout.controls.size()});
    for(size_t i=0;i<layout.shields.size();++i)if(layout.shields[i].enabled){
        if(i>65535)return {};
        nodes.push_back({GamepadNodeRole::Shield,i,layout.controls.size()+(config.showSelector?1:0)+i});
        if(nodes.size()>128)return {};
    }
    if(nodes.size()>128)return {};
    return nodes;
}
template<class Exists> bool GamepadPresentationNodePresence(const std::vector<GamepadNodeKey>& plan,size_t nativeCount,Exists exists){
    if(plan.empty()||plan.size()>128)return false;
    size_t cursor=0;
    for(size_t i=0;i<nativeCount;++i){
        const bool required=cursor<plan.size()&&plan[cursor].nativeIndex==i;
        if(exists(i)!=required)return false;
        if(required)++cursor;
    }
    return cursor==plan.size();
}
inline std::optional<size_t> NextGlobalGamepadLayout(const input::GamepadConfig& config,size_t current){
    if(current>=config.layouts.size()||config.layouts.size()>65536)return {};
    for(size_t n=1;n<config.layouts.size();++n){
        const auto i=(current+n)%config.layouts.size();
        if(GamepadPresentationNodes(config,i))return i;
    }
    return {};
}
// Same initial placement for physical native windows and hidden layout plans.
struct GamepadNodePlacement{RECT rect{},work{};double scale=1;};
template<class Work>
POINT GamepadInitialPosition(const input::GamepadConfig& config,size_t layout,GamepadNodeKey key,RECT work,double scale,Work monitorWork){
    const auto& l=config.layouts[layout];
    if(key.role==GamepadNodeRole::Shield){
        const auto& s=l.shields[key.configIndex];
        return s.position.value_or(POINT{work.left+LONG((work.right-work.left-s.width*scale)/2),work.top+LONG((work.bottom-work.top-s.height*scale)/2)});
    }
    const bool selector=key.role==GamepadNodeRole::Selector;
    const auto& c=selector?config.selector:l.controls[key.configIndex];const auto i=key.nativeIndex;
    POINT p=c.position.value_or(POINT{
        selector?work.left+(work.right-work.left)/2-LONG(c.width*scale/2):
            c.shape==input::GamepadShape::Stick?work.left+LONG((40+(i%4)*88)*scale):work.right-LONG((c.width+40+(i%4)*88)*scale),
        selector?work.top+LONG(48*scale):work.bottom-LONG((c.height+40+(i/4)*100)*scale)});
    if(c.position&&c.oldWork.right>c.oldWork.left&&c.oldWork.bottom>c.oldWork.top){
        const auto current=monitorWork(POINT{(c.oldWork.left+c.oldWork.right)/2,(c.oldWork.top+c.oldWork.bottom)/2});
        p={LONG(std::lround(input::GamepadReflow(p.x,c.oldWork.left,c.oldWork.right-c.oldWork.left,current.left,current.right-current.left,c.width*scale))),
           LONG(std::lround(input::GamepadReflow(p.y,c.oldWork.top,c.oldWork.bottom-c.oldWork.top,current.top,current.bottom-current.top,c.height*scale)))};
    }
    return p;
}
inline std::optional<GamepadNodePlacement> GamepadBoundPlacement(POINT point,RECT work,double scale,double width,double height){
    if(!std::isfinite(scale)||scale<.5||scale>8||!std::isfinite(width)||!std::isfinite(height)||
       width<=0||height<=0||work.right<=work.left||work.bottom<=work.top)return {};
    const int w=std::max(1,int(std::min(double(work.right-work.left),std::ceil(width*scale))));
    const int h=std::max(1,int(std::min(double(work.bottom-work.top),std::ceil(height*scale))));
    point=input::ArkBound(point,work,w,h);
    return GamepadNodePlacement{{point.x,point.y,point.x+w,point.y+h},work,scale};
}
template<class Work,class Scale>
std::optional<std::vector<GamepadNodePlacement>> GamepadPrepareLayout(const input::GamepadConfig& config,size_t index,POINT anchor,Work work,Scale scale){
    auto plan=GamepadPresentationNodes(config,index);if(!plan)return {};
    const RECT initialWork=work(anchor);const double initialScale=scale(anchor);
    if(initialWork.right<=initialWork.left||initialWork.bottom<=initialWork.top||!std::isfinite(initialScale)||initialScale<.5||initialScale>8)return {};
    std::vector<GamepadNodePlacement> result;result.reserve(plan->size());
    const auto& layout=config.layouts[index];
    for(auto key:*plan){
        const auto& c=key.role==GamepadNodeRole::Selector?config.selector:layout.controls[key.role==GamepadNodeRole::Control?key.configIndex:0];
        const auto width=key.role==GamepadNodeRole::Shield?layout.shields[key.configIndex].width:c.width;
        const auto height=key.role==GamepadNodeRole::Shield?layout.shields[key.configIndex].height:c.height;
        if(!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||width>3840||height>2160)return {};
        const auto p=GamepadInitialPosition(config,index,key,initialWork,initialScale,work);
        auto g=GamepadBoundPlacement(p,work(p),scale(p),width,height);if(!g)return {};
        result.push_back(*g);
    }
    return result;
}
// No side effects: no layout persistence, no input injection, no HWND operations.
// A committed switch requires that every old contact has lifted, and the caller
// has confirmed old-window release and validated the replacement geometry.
class GamepadLayoutTransition {
public:
    struct ReleaseTicket{uint32_t generation;size_t next;uint64_t deadline;bool operator==(const ReleaseTicket&)const=default;};
private:
    std::optional<ReleaseTicket> release_;
    size_t current_{};
    uint32_t generation_{};
    bool active_{},selectorMoved_{},selectorEnabled_{};
    uint32_t selector_{};
    POINT selectorStart_{};
    double selectorScale_=1;
    std::array<uint32_t,8> ids_{};
    std::optional<size_t> pending_;
    size_t Count()const noexcept{size_t n=0;for(auto id:ids_)if(id)++n;return n;}
    bool Owns(uint32_t id)const noexcept{for(auto i:ids_)if(i&&i==id)return true;return false;}
    bool Add(uint32_t id)noexcept{
        if(!id||Owns(id))return false;
        for(auto& i:ids_)if(!i){i=id;return true;}
        return false;
    }
    bool Remove(uint32_t id)noexcept{for(auto& i:ids_)if(i&&i==id){i=0;return true;}return false;}
public:
    bool Start(const input::GamepadConfig& config,size_t index){
        Stop();if(!GamepadPresentationNodes(config,index))return false;
        current_=index;generation_=1;active_=true;selectorEnabled_=config.showSelector;return true;
    }
    void Stop()noexcept{active_=false;ids_={};pending_.reset();release_.reset();selector_=0;selectorMoved_=selectorEnabled_=false;generation_=0;}
    bool Active()const noexcept{return active_;}
    size_t Current()const noexcept{return current_;}
    uint32_t Generation()const noexcept{return generation_;}
    std::optional<size_t> Pending()const noexcept{return pending_;}
    std::optional<ReleaseTicket> Ticket()const noexcept{return release_;}
    bool SelectorPressed()const noexcept{return selector_!=0;}
    bool Idle()const noexcept{return Count()==0;}
    bool ContactDown(uint32_t generation,uint32_t id,bool selector,POINT p,double scale){
        if(!active_||generation!=generation_||pending_||!Add(id)){Stop();return false;}
        if(selector){
            if(!selectorEnabled_||selector_||!std::isfinite(scale)||scale<.5||scale>8){Stop();return false;}
            selector_=id;selectorStart_=p;selectorScale_=scale;selectorMoved_=false;
        }
        return true;
    }
    bool ContactMove(uint32_t generation,uint32_t id,POINT p){
        if(!active_||generation!=generation_||!Owns(id)){Stop();return false;}
        if(id==selector_&&std::abs(double(p.x)-selectorStart_.x)+std::abs(double(p.y)-selectorStart_.y)>=8*selectorScale_)selectorMoved_=true;
        return true;
    }
    bool ContactUp(const input::GamepadConfig& config,uint32_t generation,uint32_t id,POINT p){
        if(!ContactMove(generation,id,p))return false;
        if(id==selector_){
            if(!selectorMoved_)pending_=NextGlobalGamepadLayout(config,current_);
            selector_=0;selectorMoved_=false;
        }
        return Remove(id);
    }
    // A release ticket is issued once after the last contact lifts.
    // The owner must independently prove that its old HWNDs were released.
    std::optional<ReleaseTicket> BeginRelease(uint64_t now){
        if(!active_||!pending_||!Idle()||release_)return {};
        if(generation_==UINT32_MAX||now>UINT64_MAX-2000){Stop();return {};}
        release_=ReleaseTicket{generation_,*pending_,now+2000};return release_;
    }
    std::optional<uint64_t> ReleaseDeadline()const noexcept{
        return release_?std::optional<uint64_t>{release_->deadline}:std::nullopt;
    }
    bool ExpireRelease(uint64_t now)noexcept{
        if(!release_||now<release_->deadline)return false;
        Stop();return true;
    }
    bool AcknowledgeRelease(const input::GamepadConfig& config,ReleaseTicket ticket,uint64_t now,bool oldWindowsReleased,bool newGeometryReady){
        if(!active_||!release_||ticket!=*release_||now>=ticket.deadline||!pending_||!Idle()||
            !oldWindowsReleased||!newGeometryReady||!GamepadPresentationNodes(config,ticket.next)){Stop();return false;}
        current_=ticket.next;pending_.reset();release_.reset();++generation_;return true;
    }
};
}
