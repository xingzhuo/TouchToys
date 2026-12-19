#pragma once
#include "../input/pad_router.h"
#include "../input/raw_presentation_contacts.h"
#include "../ipc/ui_runtime.h"
#include <cmath>

namespace touchtoys::app {
// Isolated visual model; deliberately has no cursor, output worker,
// persistence callback or window. Uses the actual native pad recognizers.
class PadPresentationInput {
    input::PadConfig config_;
    input::PadGestureState gesture_{config_};
    input::PadMiddleState middle_{config_};
    input::PadRouter router_;
    input::RawPresentationContacts contacts_;
    POINT position_{},start_{},initial_{};
    RECT area_{};
    double scale_=1,initialW_{},initialH_{};
    std::optional<input::PadEvent> feedback_;
    std::function<std::pair<RECT,double>(POINT)> monitor_;
    double dragScale_=1;
    void Cancel()noexcept{
        gesture_.Reset([](input::PadEvent){});middle_.Reset();router_.Reset();feedback_.reset();
    }
    auto Emit(){return [this](input::PadEvent e){feedback_=e;};}
    void Bound(){
        const LONG w=LONG(std::ceil(config_.width*scale_)),h=LONG(std::ceil(config_.height*scale_));
        position_.x=std::clamp(position_.x,area_.left,std::max(area_.left,area_.right-w));
        position_.y=std::clamp(position_.y,area_.top,std::max(area_.top,area_.bottom-h));
    }
    bool Feed(UINT msg,UINT32 id,POINT p,uint64_t now){
        using namespace input;
        double x=(double(p.x)-position_.x)/scale_,y=(double(p.y)-position_.y)/scale_;
        if(msg==WM_POINTERDOWN){
            const auto hit=PadHit(config_,x,y);
            if(hit==PadRole::Ignore||!router_.Down(id,hit))return false;
            const auto role=router_.Role(id);
            if(role==PadRole::Handle||role==PadRole::Resize){
                gesture_.Reset([](PadEvent){});middle_.Reset();feedback_.reset();
                start_=p;initial_=position_;initialW_=config_.width;initialH_=config_.height;dragScale_=scale_;
            }else if(role==PadRole::Middle)middle_.Down(x,y,now,Emit());
            else if(role==PadRole::Surface)gesture_.Feed(msg,id,p.x/scale_,p.y/scale_,now,Emit());
            else if(role==PadRole::Left||role==PadRole::Right)Emit()({PadEventKind::Down,0,0,WORD(role==PadRole::Left?0x201:0x202)});
            return true;
        }
        if(!router_.Active(id))return false;
        const auto role=router_.Role(id);const bool up=msg==WM_POINTERUP;
        if(role==PadRole::Handle||role==PadRole::Resize){
            if(role==PadRole::Resize){
                config_.width=std::clamp(initialW_+(double(p.x)-start_.x)/scale_,180.,900.);
                config_.height=std::clamp(initialH_+(double(p.y)-start_.y)/scale_,140.,700.);
            }else{
                POINT proposed{initial_.x+p.x-start_.x,initial_.y+p.y-start_.y};
                if(monitor_){
                    auto [area,scale]=monitor_(proposed);
                    if(area.right<=area.left||area.bottom<=area.top||!std::isfinite(scale)||scale<.5||scale>8)return false;
                    area_=area;scale_=scale;
                    proposed={LONG(std::lround(p.x-(start_.x-initial_.x)*scale_/dragScale_)),LONG(std::lround(p.y-(start_.y-initial_.y)*scale_/dragScale_))};
                }
                position_=proposed;
            }
            Bound();
        }else if(role==PadRole::Middle){
            if(up)middle_.Up(x,y,now,Emit());else middle_.Move(x,y,Emit());
        }else if(role==PadRole::Surface)gesture_.Feed(msg,id,p.x/scale_,p.y/scale_,now,Emit());
        else if(up&&(role==PadRole::Left||role==PadRole::Right))Emit()({PadEventKind::Up,0,0,WORD(role==PadRole::Left?0x201:0x202)});
        if(up)router_.Up(id);
        return true;
    }
public:
    struct Visual {POINT position;double width,height;size_t contacts;bool left,right,middle,geometry;std::optional<input::PadEvent> feedback;};
    bool Start(const input::PadConfig& config,POINT position,RECT area,double scale,std::function<std::pair<RECT,double>(POINT)> monitor={}){
        Stop();
        if(!std::isfinite(scale)||scale<.5||scale>8||area.right<=area.left||area.bottom<=area.top||
            !std::isfinite(config.width)||!std::isfinite(config.height)||config.width<180||config.width>900||config.height<140||config.height>700)return false;
        config_=config;position_=position;area_=area;scale_=scale;monitor_=std::move(monitor);Bound();contacts_.Start();return true;
    }
    void Stop()noexcept{contacts_.Stop();Cancel();monitor_={};}
    bool Active()const noexcept{return contacts_.Active();}
    bool Apply(const input::RawPresentationSample& sample,uint64_t now){
        return contacts_.Apply(sample,[&](UINT msg,UINT32 id,POINT p){return Feed(msg,id,p,now);},[&]{Cancel();});
    }
    std::optional<uint64_t> Deadline()const noexcept{
        if(!Active())return {};
        auto g=gesture_.NextDeadline(),m=middle_.NextDeadline();
        return g&&m?std::optional<uint64_t>(std::min(*g,*m)):g?g:m;
    }
    void Tick(uint64_t now){if(Active()){gesture_.Tick(now,Emit());middle_.Tick(now,Emit());}}
    ipc::UiRuntimeReply Reply()const{auto s=Snapshot();return ipc::PadVisualReply(s.position,s.width,s.height,s.contacts,s.left,s.right,s.middle,s.geometry);}
    Visual Snapshot()const{return {position_,config_.width,config_.height,contacts_.Count(),router_.Has(input::PadRole::Left),
        router_.Has(input::PadRole::Right),router_.Has(input::PadRole::Middle),router_.Geometry(),feedback_};}
};
}
