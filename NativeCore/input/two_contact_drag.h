#pragma once
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdint>
namespace touchtoys::input {
// A two-contact sequence consumes all remaining contacts until their last UP.
// Third contacts invalidate movement instead of changing the centroid abruptly.
class TwoContactDrag {
    struct Contact {UINT32 id{};POINT point{};};
    std::array<Contact,16> contacts_{};
    size_t count_{};
    bool consumed_{},invalid_{};
    double carryX_{},carryY_{};
public:
    bool Consumed() const noexcept {return consumed_;}
    size_t Count() const noexcept {return count_;}
    void Reset() noexcept {count_=0;consumed_=invalid_=false;carryX_=carryY_=0;}
    template<class Begin,class Move,class End>
    bool Feed(UINT32 id,POINT p,bool down,bool up,Begin begin,Move move,End end) {
        size_t i=0;while(i<count_ && contacts_[i].id!=id) ++i;
        if(down && i==count_) {
            if(count_==contacts_.size()) {invalid_=true;return consumed_;}
            contacts_[count_++]={id,p};
            if(count_==2 && !consumed_) {consumed_=true;begin();}
            if(count_>2) invalid_=true;
            return consumed_;
        }
        if(i==count_) return consumed_;
        if(consumed_ && !invalid_ && count_==2) {
            carryX_+=(double(p.x)-contacts_[i].point.x)/2;
            carryY_+=(double(p.y)-contacts_[i].point.y)/2;
            const auto dx=LONG(std::lround(carryX_)),dy=LONG(std::lround(carryY_));
            carryX_-=dx;carryY_-=dy;
            if(dx||dy) move(dx,dy);
        }
        contacts_[i].point=p;
        const bool was=consumed_;
        if(up) {
            contacts_[i]=contacts_[--count_];
            if(!count_) {Reset();if(was) end();}
        }
        return was;
    }
};
}
