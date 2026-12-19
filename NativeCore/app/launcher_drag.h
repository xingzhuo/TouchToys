#pragma once
#include <windows.h>
#include <optional>
#include <cstdint>
namespace touchtoys::app {
// UI-thread owned timer. A fresh ID prevents an already queued WM_TIMER
// from acting on a different drag after cancellation/restart.
class LauncherDragTimer {
    HWND owner_{};
    UINT_PTR id_{},next_{0x540000};
    bool fault_{};
public:
    bool Start(HWND owner,UINT delay=50)noexcept{
        if(owner_||fault_||!owner||next_==UINT_PTR(-1))return false;
        const auto id=++next_;
        if(!SetTimer(owner,id,delay,nullptr))return false;
        owner_=owner;id_=id;return true;
    }
    bool Matches(HWND owner,UINT_PTR id)const noexcept{return owner_&&owner_==owner&&id_==id;}
    UINT_PTR Id()const noexcept{return id_;}
    bool Stop()noexcept{
        if(owner_){
            if(!KillTimer(owner_,id_)){fault_=true;return false;}
            owner_=nullptr;id_=0;
        }
        return !fault_;
    }
    bool Confirmed()const noexcept{return !owner_&&!id_&&!fault_;}
};
enum class LauncherRelease { Cancel,Click,Move };
struct LauncherDrag {
    bool active{},editing{},moved{},cancelled{};
    size_t source{};
    uint64_t started{};
    POINT origin{};
    void Begin(size_t index,POINT point,uint64_t now,bool edit)noexcept{
        *this={true,edit,false,false,index,now,point};
    }
    bool Hold(uint64_t now,bool allowed)noexcept{
        if(!active||editing||cancelled||moved||!allowed||now<started||now-started<500)return false;
        editing=true;return true;
    }
    void Move(POINT point,int slop)noexcept{
        if(!active)return;
        const auto dx=int64_t(point.x)-origin.x,dy=int64_t(point.y)-origin.y;
        if(dx>slop||dx< -slop||dy>slop||dy< -slop){
            moved=true;if(!editing)cancelled=true;
        }
    }
    LauncherRelease Release(std::optional<size_t> target,bool valid)noexcept{
        auto result=LauncherRelease::Cancel;
        if(active&&valid&&!cancelled&&target){
            if(editing){if(moved&&*target!=source)result=LauncherRelease::Move;}
            else if(!moved&&*target==source)result=LauncherRelease::Click;
        }
        *this={};return result;
    }
};
}