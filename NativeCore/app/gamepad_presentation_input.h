#pragma once
#include "../input/gamepad_state.h"
#include "../input/raw_presentation_contacts.h"
#include "../input/ark_state.h"
#include "../ipc/ui_runtime.h"
#include "gamepad_presentation_layout.h"
#include <functional>
#include <algorithm>
#include <array>
#include <cmath>

namespace touchtoys::app {
// Visual-only adapter for the original gamepad. No key sender, language
// switch, layout persistence, global hooks, or worker is installed.
class GamepadPresentationInput {
public:
    struct Geometry {RECT rect{},work{};double scale=1;};
    struct Visual {Geometry geometry;int direction=-1;bool pressed{};double dx{},dy{};};
private:
    static constexpr size_t None=size_t(-1);
    struct Contact {uint32_t id{};size_t slot=None;POINT point{};};
    std::array<Contact,8> contacts_{};
    input::RawPresentationContacts transport_;
    input::GamepadLayout layout_;
    std::optional<input::GamepadConfig> presentationConfig_;
    GamepadLayoutTransition transition_;
    std::optional<Geometry> selectorGeometry_;
    uint32_t selectorContact_{};
    std::vector<Geometry> shieldGeometry_;
    std::array<Contact,8> shieldContacts_{};
    input::GamepadState state_;
    std::vector<Visual> visuals_;
    bool blocked_{};
    size_t moving_=None;
    POINT midpoint_{},origin_{};
    std::optional<input::GamepadEvent> feedback_;
    std::function<std::pair<RECT,double>(POINT)> monitor_;
    Contact* Find(uint32_t id){for(auto& c:contacts_)if(c.id==id)return &c;return nullptr;}
    size_t Count(size_t slot)const{size_t n=0;for(const auto& c:contacts_)if(c.id&&c.slot==slot)++n;return n;}
    size_t CountAll()const{size_t n=0;for(const auto& c:contacts_)if(c.id)++n;return n;}
    POINT Midpoint(size_t slot)const{
        int64_t x=0,y=0,n=0;for(const auto& c:contacts_)if(c.id&&c.slot==slot){x+=c.point.x;y+=c.point.y;++n;}
        return n?POINT{LONG(x/n),LONG(y/n)}:POINT{};
    }
    auto Emit(){return [this](input::GamepadEvent e){
        if(e.slot>=visuals_.size())return;
        feedback_=e;
        if(e.kind==input::GamepadEventKind::Activate)visuals_[e.slot].direction=e.direction;
        else if(e.kind==input::GamepadEventKind::Release)visuals_[e.slot].direction=-1;
    };}
    void ResetVisuals(){for(auto& v:visuals_){v.direction=-1;v.pressed=false;v.dx=v.dy=0;}}
    void Cancel(){state_.Cancel(Emit());ResetVisuals();contacts_={};blocked_=false;moving_=None;feedback_.reset();}
    bool Hit(size_t slot,POINT p)const{
        if(slot>=visuals_.size())return false;
        const auto& g=visuals_[slot].geometry;const auto& c=layout_.controls[slot];
        if(!PtInRect(&g.rect,p))return false;
        double x=(p.x-g.rect.left)/g.scale,y=(p.y-g.rect.top)/g.scale;
        if(c.shape==input::GamepadShape::Circle||c.shape==input::GamepadShape::Stick)
            return std::hypot(x-c.width/2,y-c.height/2)<=c.width/2;
        if(c.shape==input::GamepadShape::DPad)
            return (x>=c.width/3&&x<c.width*2/3)||(y>=c.height/3&&y<c.height*2/3);
        return true;
    }
    size_t HitControl(POINT p)const{
        for(size_t i=visuals_.size();i>0;--i)if(Hit(i-1,p))return i-1;
        return None;
    }
    void UpdatePressed(){
        for(size_t i=0;i<visuals_.size();++i){
            auto& v=visuals_[i];v.pressed=!blocked_&&(v.direction>=0||(layout_.controls[i].Directional()&&Count(i)>0));
        }
    }
    void Thumb(size_t slot,POINT p){
        auto& v=visuals_[slot];const auto& c=layout_.controls[slot];
        if(c.shape!=input::GamepadShape::Stick)return;
        v.dx=(p.x-v.geometry.rect.left)/v.geometry.scale-c.width/2;
        v.dy=(p.y-v.geometry.rect.top)/v.geometry.scale-c.height/2;
        const double limit=c.width*.28,distance=std::hypot(v.dx,v.dy);
        if(distance>limit){v.dx*=limit/distance;v.dy*=limit/distance;}
    }
    bool MoveGeometry(POINT p){
        auto& g=visuals_[moving_].geometry;
        const auto& c=layout_.controls[moving_];
        POINT next{origin_.x+p.x-midpoint_.x,origin_.y+p.y-midpoint_.y};
        if(monitor_){
            auto [work,scale]=monitor_(next);
            if(work.right<=work.left||work.bottom<=work.top||!std::isfinite(scale)||scale<.5||scale>8)return false;
            g.work=work;g.scale=scale;
        }
        int w=std::max(1,int(std::ceil(c.width*g.scale))),h=std::max(1,int(std::ceil(c.height*g.scale)));
        std::vector<RECT> peers;for(size_t i=0;i<visuals_.size();++i)if(i!=moving_)peers.push_back(visuals_[i].geometry.rect);
        next=input::ArkBound(input::ArkSnap(next,w,h,g.work,peers,g.scale),g.work,w,h);
        g.rect={next.x,next.y,next.x+w,next.y+h};return true;
    }
    bool Feed(size_t slot,UINT msg,uint32_t id,POINT p,uint64_t now){
        if(slot>=visuals_.size())return false;
        auto* contact=Find(id);
        if(msg==WM_POINTERDOWN){
            if(contact||!Hit(slot,p)||blocked_)return false;
            size_t count=Count(slot);if(count>=2)return false;
            for(auto& c:contacts_)if(!c.id){c={id,slot,p};contact=&c;break;}
            if(!contact)return false;
            if(count==1){
                state_.Cancel(Emit());ResetVisuals();blocked_=true;moving_=slot;
                midpoint_=Midpoint(slot);origin_={visuals_[slot].geometry.rect.left,visuals_[slot].geometry.rect.top};return true;
            }
            const auto& g=visuals_[slot].geometry;
            if(!state_.Down(id,slot,(p.x-g.rect.left)/g.scale,(p.y-g.rect.top)/g.scale,now,Emit()))return false;
            Thumb(slot,p);UpdatePressed();return true;
        }
        if(!contact||contact->slot!=slot)return false;
        contact->point=p;const bool up=msg==WM_POINTERUP;
        if(blocked_){
            if(moving_==slot&&Count(slot)==2&&!MoveGeometry(Midpoint(slot)))return false;
            if(up){*contact={};if(slot==moving_)moving_=None;if(!CountAll())blocked_=false;}
            return true;
        }
        auto& v=visuals_[slot];const auto& g=v.geometry;
        if(up){
            state_.Move(id,HitControl(p),(p.x-g.rect.left)/g.scale,(p.y-g.rect.top)/g.scale,Emit());
            state_.Up(id,now,Emit());*contact={};v.dx=v.dy=0;
        }else{
            state_.Move(id,HitControl(p),(p.x-g.rect.left)/g.scale,(p.y-g.rect.top)/g.scale,Emit());Thumb(slot,p);
        }
        UpdatePressed();return true;
    }
public:
    GamepadPresentationInput()=default;
    GamepadPresentationInput(const GamepadPresentationInput&)=delete;
    GamepadPresentationInput& operator=(const GamepadPresentationInput&)=delete;
    static bool ValidGeometry(const Geometry& g)noexcept{
        return std::isfinite(g.scale)&&g.scale>=.5&&g.scale<=8&&g.rect.right>g.rect.left&&g.rect.bottom>g.rect.top&&
            g.work.right>g.work.left&&g.work.bottom>g.work.top;
    }
private:
    static bool ValidShields(const input::GamepadConfig& config,size_t index,const std::vector<Geometry>& shields){
        auto plan=GamepadPresentationNodes(config,index);if(!plan)return false;
        const auto count=std::count_if(plan->begin(),plan->end(),[](const auto& node){return node.role==GamepadNodeRole::Shield;});
        return size_t(count)==shields.size()&&std::all_of(shields.begin(),shields.end(),[](const auto& g){
            return ValidGeometry(g)&&g.rect.left>=g.work.left&&g.rect.top>=g.work.top&&g.rect.right<=g.work.right&&g.rect.bottom<=g.work.bottom;
        });
    }
    bool FeedShield(size_t slot,size_t index,UINT msg,UINT32 id,POINT p,uint32_t generation){
        const auto& geometry=shieldGeometry_[index];
        auto it=std::find_if(shieldContacts_.begin(),shieldContacts_.end(),[&](const auto& c){return c.id==id;});
        if(msg==WM_POINTERDOWN){
            if(it!=shieldContacts_.end()||!PtInRect(&geometry.rect,p))return false;
            auto free=std::find_if(shieldContacts_.begin(),shieldContacts_.end(),[](const auto& c){return !c.id;});
            if(free==shieldContacts_.end()||!transition_.ContactDown(generation,id,false,p,geometry.scale))return false;
            *free={id,slot,p};return true;
        }
        if(it==shieldContacts_.end()||it->slot!=slot)return false;
        if(msg==WM_POINTERUPDATE)return transition_.ContactMove(generation,id,p);
        if(msg==WM_POINTERUP&&transition_.ContactUp(*presentationConfig_,generation,id,p)){*it={};return true;}
        return false;
    }
    bool Prepare(const input::GamepadLayout& layout,const std::vector<Geometry>& geometry,bool slide,
        std::function<std::pair<RECT,double>(POINT)> monitor){
        if(!layout.target.empty()||layout.controls.empty()||layout.controls.size()>128||layout.controls.size()!=geometry.size())return false;
        for(size_t i=0;i<geometry.size();++i){
            const auto& c=layout.controls[i];const auto& g=geometry[i];
            if(!std::isfinite(c.width)||!std::isfinite(c.height)||c.width<20||c.width>600||c.height<20||c.height>600||
                !std::isfinite(g.scale)||g.scale<.5||g.scale>8||g.rect.right<=g.rect.left||g.rect.bottom<=g.rect.top||
                g.work.right<=g.work.left||g.work.bottom<=g.work.top)return false;
        }
        layout_=layout;visuals_.clear();visuals_.reserve(geometry.size());for(auto g:geometry)visuals_.push_back({g});
        monitor_=std::move(monitor);state_.Configure(layout_,slide,Emit());transport_.Start();return true;
    }
public:
    bool Start(const input::GamepadLayout& layout,const std::vector<Geometry>& geometry,bool slide,
        std::function<std::pair<RECT,double>(POINT)> monitor={}){
        Stop();return Prepare(layout,geometry,slide,std::move(monitor));
    }
    bool StartLayout(const input::GamepadConfig& config,size_t index,const std::vector<Geometry>& geometry,
        std::optional<Geometry> selector,std::function<std::pair<RECT,double>(POINT)> monitor={},const std::vector<Geometry>& shields={}){
        Stop();
        if(index>=config.layouts.size()||config.showSelector!=selector.has_value()||(selector&&!ValidGeometry(*selector))||
            !ValidShields(config,index,shields)||!transition_.Start(config,index)||!Prepare(config.layouts[index],geometry,config.slide,std::move(monitor))){Stop();return false;}
        presentationConfig_=config;selectorGeometry_=selector;shieldGeometry_=shields;return true;
    }
    void Stop(){transport_.Stop();Cancel();monitor_={};presentationConfig_.reset();transition_.Stop();selectorGeometry_.reset();selectorContact_=0;shieldGeometry_.clear();shieldContacts_={};}
    uint32_t Generation()const noexcept{return presentationConfig_?transition_.Generation():1;}
    std::optional<GamepadLayoutTransition::ReleaseTicket> ReleaseTicket()const noexcept{return transition_.Ticket();}
    bool SelectorPressed()const noexcept{return transition_.SelectorPressed();}
    size_t CurrentLayout(size_t fallback)const noexcept{return presentationConfig_?transition_.Current():fallback;}
    bool ApplyGeneration(const ipc::GamepadPointerSample& sample,uint64_t now){
        if(!presentationConfig_)return sample.generation==1&&Apply(size_t(sample.slot),sample.pointer,now);
        if(sample.generation!=Generation()||ReleaseTicket()){Stop();return false;}
        const auto slot=size_t(sample.slot);
        const bool selector=selectorGeometry_&&slot==visuals_.size();
        const size_t shieldBase=visuals_.size()+(selectorGeometry_?1:0);
        const bool shield=slot>=shieldBase&&slot-shieldBase<shieldGeometry_.size();
        const auto cancel=[&]{Cancel();transition_.Stop();selectorContact_=0;shieldContacts_={};};
        bool accepted=transport_.Apply(sample.pointer,[&](UINT msg,UINT32 id,POINT p){
            if(!transition_.Active()||(!selector&&!shield&&slot>=visuals_.size()))return false;
            if(shield){
                if(!FeedShield(slot,slot-shieldBase,msg,id,p,sample.generation))return false;
            }else if(selector){
                if(msg==WM_POINTERDOWN){
                    if(selectorContact_||!PtInRect(&selectorGeometry_->rect,p)||
                        !transition_.ContactDown(sample.generation,id,true,p,selectorGeometry_->scale))return false;
                    selectorContact_=id;
                }else{
                    if(selectorContact_!=id)return false;
                    if(msg==WM_POINTERUP){
                        if(!transition_.ContactUp(*presentationConfig_,sample.generation,id,p))return false;
                        selectorContact_=0;
                    }else if(!transition_.ContactMove(sample.generation,id,p))return false;
                }
            }else{
                if(msg==WM_POINTERDOWN&&!transition_.ContactDown(sample.generation,id,false,p,1))return false;
                if(!Feed(slot,msg,id,p,now))return false;
                if(msg==WM_POINTERUPDATE&&!transition_.ContactMove(sample.generation,id,p))return false;
                if(msg==WM_POINTERUP&&!transition_.ContactUp(*presentationConfig_,sample.generation,id,p))return false;
            }
            if(transition_.Pending()&&transition_.Idle()){
                Cancel(); // also discard any delayed center tap before releasing the layout
                if(!transition_.BeginRelease(now))return false;
            }
            return true;
        },cancel);
        if(!accepted||!transport_.Active()||!transition_.Active()){Stop();return false;}
        return true;
    }
    bool AcknowledgeLayout(GamepadLayoutTransition::ReleaseTicket ticket,uint64_t now,bool oldWindowsReleased,
        const std::vector<Geometry>& geometry,std::optional<Geometry> selector,const std::vector<Geometry>& shields={}){
        if(!presentationConfig_||ticket.next>=presentationConfig_->layouts.size()||
            presentationConfig_->showSelector!=selector.has_value()||(selector&&!ValidGeometry(*selector))||
            !ValidShields(*presentationConfig_,ticket.next,shields)||!oldWindowsReleased||!ReleaseTicket()||*ReleaseTicket()!=ticket||now>=ticket.deadline){Stop();return false;}
        auto monitor=monitor_;
        // Geometry must be validated before the generation is committed.
        if(!Prepare(presentationConfig_->layouts[ticket.next],geometry,presentationConfig_->slide,std::move(monitor))||
            !transition_.AcknowledgeRelease(*presentationConfig_,ticket,now,true,true)){Stop();return false;}
        selectorGeometry_=selector;selectorContact_=0;shieldGeometry_=shields;shieldContacts_={};return true;
    }
    bool Active()const noexcept{return transport_.Active();}
    const std::vector<Visual>& Snapshot()const noexcept{return visuals_;}
    ipc::UiRuntimeReply Reply(size_t index)const{
        auto r=ipc::GamepadPresentationReply(index,visuals_.size(),false,false,false);
        for(const auto& v:visuals_){const auto& p=v.geometry.rect;
            for(int32_t n:{int32_t(p.left),int32_t(p.top),int32_t(p.right-p.left),int32_t(p.bottom-p.top),int32_t(std::lround(v.dx*1000)),int32_t(std::lround(v.dy*1000))})ipc::ArkAppend(r.title,n);
            r.title.push_back(char(v.direction+1));r.title.push_back(char(v.pressed));
        }return r;
    }
    std::optional<input::GamepadEvent> Feedback()const noexcept{return feedback_;}
    std::optional<uint64_t> Deadline()const noexcept{if(auto due=transition_.ReleaseDeadline())return due;return Active()&&!blocked_?state_.NextDeadline():std::nullopt;}
    void Tick(uint64_t now){if(transition_.ExpireRelease(now)){Stop();return;}if(Active()&&!blocked_&&!ReleaseTicket())state_.Tick(now,Emit());}
    bool Apply(size_t slot,const input::RawPresentationSample& sample,uint64_t now){
        return transport_.Apply(sample,[&](UINT msg,UINT32 id,POINT p){return Feed(slot,msg,id,p,now);},[&]{Cancel();});
    }
};
}
