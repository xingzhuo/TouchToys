#pragma once
#include "shape_gesture.h"
namespace touchtoys::input {
class ShapeRecording {
    std::map<uint32_t,ShapePoint> contacts_;
    std::map<uint32_t,Stroke> strokes_;
    Stroke center_;
    uint64_t started_{};
    size_t peak_{};
    bool invalid_{},releasing_{};
    static void Append(Stroke& stroke,ShapePoint p) {
        if(stroke.empty() || std::abs(stroke.back().x-p.x)+std::abs(stroke.back().y-p.y)>=2) stroke.push_back(p);
        if(stroke.size()>512) {
            Stroke reduced; reduced.reserve(257);
            for(size_t i=0;i<stroke.size();i+=2) reduced.push_back(stroke[i]);
            if((stroke.size()-1)%2) reduced.push_back(stroke.back());
            stroke=std::move(reduced);
        }
    }
    void Sample() {
        if(invalid_ || releasing_ || contacts_.empty() || contacts_.size()!=peak_) return;
        ShapePoint p{};
        for(auto const& [id,v]:contacts_) { p.x+=v.x; p.y+=v.y; }
        p.x/=contacts_.size(); p.y/=contacts_.size(); Append(center_,p);
    }
public:
    struct Result { int fingers{}; Stroke center; ShapePaths paths; ShapePoint end; };
    void Reset() {contacts_.clear();strokes_.clear();center_.clear();peak_=0;invalid_=releasing_=false;}
    std::optional<Result> Feed(uint32_t id,double x,double y,bool down,bool up,bool cancel,uint64_t now,double spacing) {
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(spacing)||spacing<=0) {invalid_=true;cancel=true;x=y=0;}
        const ShapePoint p{x,y};
        if(down) {
            if(contacts_.empty() && peak_==0) started_=now;
            if(releasing_ || now<started_ || now-started_>220 || strokes_.contains(id)) invalid_=true;
            for(auto const& [key,v]:contacts_) if(Distance(v,p)>spacing) invalid_=true;
            if(strokes_.size()>=256 && !strokes_.contains(id)) {invalid_=true;return {};}
            contacts_[id]=p; strokes_[id]={p};
            if(contacts_.size()>peak_) {peak_=contacts_.size();center_.clear();}
            if(peak_>5) invalid_=true;
        }
        if(cancel) invalid_=true;
        if(auto it=contacts_.find(id);it!=contacts_.end()) {it->second=p;Append(strokes_[id],p);}
        Sample();
        if(up||cancel) {contacts_.erase(id);releasing_=true;}
        if(!contacts_.empty()) return {};
        std::optional<Result> result;
        if(!invalid_ && peak_>0 && now>=started_ && now-started_<=10000 && strokes_.size()==peak_) {
            Result r; r.fingers=int(peak_);r.center=std::move(center_);
            for(auto& [key,stroke]:strokes_) {r.end.x+=stroke.back().x;r.end.y+=stroke.back().y;r.paths.push_back(std::move(stroke));}
            r.end.x/=peak_;r.end.y/=peak_;result=std::move(r);
        }
        Reset();return result;
    }
};
}
