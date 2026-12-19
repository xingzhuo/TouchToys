#pragma once
#include "shared_backdrop_delivery.h"
#include "capture.h"
#include "shared_layout_transition.h"
#include <vector>
#include <array>
#include <algorithm>
#include <functional>

namespace touchtoys::render {
// Exact expected windows are derived by the owner from independent inventory,
// not accepted from an untrusted request. This is a cooperative presentation
// contract. It is not an isolation boundary for hostile same-user processes.
struct SharedDemandNode{
    HWND hwnd{};
    DWORD thread{};
    bool operator==(const SharedDemandNode&)const noexcept=default;
};
struct SharedDemandMonitor{
    HMONITOR monitor{};
    RECT rect{};
    bool Valid()const noexcept{
        const auto w=int64_t(rect.right)-rect.left,h=int64_t(rect.bottom)-rect.top;
        return monitor&&w>0&&h>0&&w<=8192&&h<=8192&&uint64_t(w)*uint64_t(h)*4<=128ull*1024*1024;
    }
    bool Current()const noexcept{
        MONITORINFO info{sizeof(info)};
        return Valid()&&GetMonitorInfoW(monitor,&info)&&EqualRect(&info.rcMonitor,&rect);
    }
};
inline bool SameDemandInventory(const std::vector<SharedDemandNode>& expected,const std::vector<SharedDemandNode>& actual)noexcept{
    if(expected.empty()||expected.size()>129||actual.size()!=expected.size())return false;
    // Bounded stack scratch; sort identities, no heap allocation and no
    // repeated linear searches for each of up to 129 authorized HWNDs.
    std::array<SharedDemandNode,129> a{},b{};
    std::copy(expected.begin(),expected.end(),a.begin());
    std::copy(actual.begin(),actual.end(),b.begin());
    const auto count=expected.size();
    const auto less=[](const auto& x,const auto& y){return UINT_PTR(x.hwnd)<UINT_PTR(y.hwnd);};
    std::sort(a.begin(),a.begin()+count,less);std::sort(b.begin(),b.begin()+count,less);
    for(size_t i=0;i<count;++i){
        if(!a[i].hwnd||!a[i].thread||a[i]!=b[i]||(i&&a[i-1].hwnd==a[i].hwnd))return false;
    }
    return true;
}
inline bool DemandWindowExcluded(DWORD pid,const SharedDemandNode& node,const SharedDemandMonitor& monitor,bool hiddenOnly)noexcept{
    DWORD owner{},affinity{};
    RECT rect{};
    if(!node.hwnd||!node.thread||!pid)return false;
    SetLastError(ERROR_SUCCESS);
    const auto style=GetWindowLongPtrW(node.hwnd,GWL_EXSTYLE);
    if((!style&&GetLastError()!=ERROR_SUCCESS)||GetWindowThreadProcessId(node.hwnd,&owner)!=node.thread||owner!=pid||
        GetAncestor(node.hwnd,GA_ROOT)!=node.hwnd||IsIconic(node.hwnd)||(hiddenOnly&&IsWindowVisible(node.hwnd))||
        (style&WS_EX_LAYERED)||
        !GetWindowDisplayAffinity(node.hwnd,&affinity)||affinity!=WDA_EXCLUDEFROMCAPTURE||
        !GetWindowRect(node.hwnd,&rect)||MonitorFromWindow(node.hwnd,MONITOR_DEFAULTTONULL)!=monitor.monitor)return false;
    return rect.left>=monitor.rect.left&&rect.top>=monitor.rect.top&&rect.right<=monitor.rect.right&&rect.bottom<=monitor.rect.bottom&&
        rect.right>rect.left&&rect.bottom>rect.top;
}
// Owned by the native render thread. Recheck actual inventory, exclusion,
// topology and live lease before every frame. A failed check is terminal for
// this generation; no automatic recapture or reassignment.
class SharedBackdropDemand {
public:
    using Inventory=std::function<std::optional<std::vector<SharedDemandNode>>()>;
    using LeaseCheck=std::function<bool()>;
private:
    DWORD pid_{};
    uint32_t generation_{};
    SharedDemandMonitor monitor_{};
    std::vector<SharedDemandNode> expected_;
    Inventory inventory_;
    LeaseCheck lease_;
    std::shared_ptr<SharedBackdropDelivery> delivery_;
    SharedLayoutTransition transition_;
public:
    SharedBackdropDemand(DWORD pid,uint32_t generation,SharedDemandMonitor monitor,std::vector<SharedDemandNode> expected,
        Inventory inventory,LeaseCheck lease,std::shared_ptr<SharedBackdropDelivery> delivery,uint32_t layoutGeneration=0)
        :pid_(pid),generation_(generation),monitor_(monitor),expected_(std::move(expected)),inventory_(std::move(inventory)),
        lease_(std::move(lease)),delivery_(std::move(delivery)),transition_(layoutGeneration){}
    HMONITOR Monitor()const noexcept{return monitor_.monitor;}
    uint32_t Generation()const noexcept{return generation_;}
    DWORD OwnerPid()const noexcept{return pid_;}
    const std::shared_ptr<SharedBackdropDelivery>& Delivery()const noexcept{return delivery_;}
    uint32_t Layout()const noexcept{return transition_.Layout();}
    bool Paused()const noexcept{return transition_.Paused();}
    bool ScopeValid(uint64_t now)const noexcept{
        try{return pid_&&generation_&&delivery_&&delivery_->OwnerPid()==pid_&&delivery_->Live(generation_)&&monitor_.Current()&&
            !atrium::RemoteVisible()&&lease_&&lease_()&&transition_.Valid(now);}catch(...){return false;}
    }
    bool KnownWindowsSafe()const noexcept{
        for(const auto& n:expected_)if(IsWindow(n.hwnd)&&IsWindowVisible(n.hwnd)&&
            (!monitor_.Current()||!DemandWindowExcluded(pid_,n,monitor_,false)))return false;
        return true;
    }
    bool ExitedWithNoWindows()const noexcept{
        return delivery_&&delivery_->Exited()&&std::none_of(expected_.begin(),expected_.end(),[](auto n){return IsWindow(n.hwnd)!=FALSE;});
    }
    bool InventoryValid(bool hiddenOnly)const noexcept{
        try{
            if(!inventory_||!monitor_.Current())return false;
            auto actual=inventory_();
            if(!actual||!SameDemandInventory(expected_,*actual))return false;
            return std::all_of(expected_.begin(),expected_.end(),[&](const auto& node){return DemandWindowExcluded(pid_,node,monitor_,hiddenOnly);});
        }catch(...){return false;}
    }
    bool Valid(bool hiddenOnly)const noexcept{return ScopeValid(GetTickCount64())&&!Paused()&&InventoryValid(hiddenOnly);}
    bool PauseLayout(SharedLayoutTicket ticket,uint64_t now)noexcept{
        if(!ScopeValid(now)||(!Paused()&&!Valid(false)))return false;
        return transition_.Pause(ticket,now);
    }
    bool ConfirmLayoutReleased(SharedLayoutTicket ticket,uint64_t now)noexcept{
        if(!ScopeValid(now))return false;
        const bool absent=std::none_of(expected_.begin(),expected_.end(),[](auto n){return IsWindow(n.hwnd)!=FALSE;});
        return transition_.ConfirmReleased(ticket,now,absent);
    }
    bool ResumeLayout(uint32_t next,uint64_t now,std::vector<SharedDemandNode> expected)noexcept{
        try{
            if(!ScopeValid(now)||!transition_.CanResume(next,now)||!inventory_)return false;
            auto actual=inventory_();
            if(!actual||!SameDemandInventory(expected,*actual)||!std::all_of(expected.begin(),expected.end(),[&](auto n){return DemandWindowExcluded(pid_,n,monitor_,true);}))return false;
            expected_=std::move(expected);return transition_.Resume(next,now);
        }catch(...){return false;}
    }
    void Revoke()noexcept{transition_.Revoke();if(delivery_)delivery_->Revoke();}
};
}
