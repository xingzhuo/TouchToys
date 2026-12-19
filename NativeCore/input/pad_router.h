#pragma once
#include "touchpad_state.h"
namespace touchtoys::input {
enum class PadRole { Ignore,Surface,Left,Right,Middle,Handle,Resize };
inline PadRole PadHit(const PadConfig& c,double x,double y) {
    if(x<0||y<0||x>=c.width||y>=c.height) return PadRole::Ignore;
    if(y<30) return PadRole::Handle;
    if(x>=c.width-28&&y>=c.height-28) return PadRole::Resize;
    switch(PadLayout(c.width,c.height,c.placement,c.middleWidth,c.middleHeight).Hit(x,y)) {
        case 0x201:return PadRole::Left;case 0x202:return PadRole::Right;case 0x203:return PadRole::Middle;default:return PadRole::Surface;
    }
}
class PadRouter {
    std::map<UINT32,PadRole> contacts_;
    bool blocked_{};
public:
    bool Active(UINT32 id) const {return contacts_.contains(id);}
    bool Busy() const {return !contacts_.empty();}
    PadRole Role(UINT32 id) const {
        auto i=contacts_.find(id);return i==contacts_.end()?PadRole::Ignore:i->second;
    }
    bool Has(PadRole role) const {return std::any_of(contacts_.begin(),contacts_.end(),[&](const auto& c){return c.second==role;});}
    bool Geometry() const {return Has(PadRole::Handle)||Has(PadRole::Resize);}
    // Return false when a sequence exceeds the supported five surface contacts.
    // All known physical IDs stay tracked until release, preventing mid-sequence restart.
    bool Down(UINT32 id,PadRole role) {
        if(Active(id)) return true;
        if(contacts_.size()>=256) {blocked_=true;return false;}
        if(blocked_ || Geometry() || (role==PadRole::Middle && Has(role))) role=PadRole::Ignore;
        if((role==PadRole::Handle||role==PadRole::Resize)&&Busy()) role=PadRole::Ignore;
        contacts_[id]=role;
        if(std::count_if(contacts_.begin(),contacts_.end(),[](const auto& c){return c.second==PadRole::Surface;})>5) {Block();return false;}
        return true;
    }
    void Block() {blocked_=true;for(auto& [id,role]:contacts_) role=PadRole::Ignore;}
    void Up(UINT32 id) {contacts_.erase(id);if(contacts_.empty()) blocked_=false;}
    void Reset() {contacts_.clear();blocked_=false;}
};
}
