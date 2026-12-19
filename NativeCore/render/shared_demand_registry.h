#pragma once
#include "shared_backdrop_demand.h"
#include "shared_backdrop_fanout.h"
#include <map>

namespace touchtoys::render {
// Render-thread registry. A PID remains reserved after revocation until its
// retained delivery reports actual exit; a stale exit cannot erase another PID.
class SharedDemandRegistry {
public:
    struct Record {
        std::unique_ptr<SharedBackdropDemand> demand;
        bool active{};
    };
private:
    std::map<DWORD,Record> entries_;
    bool privacyBlocked_{};
public:
    bool Empty()const noexcept{return entries_.empty();}
    bool CheckPrivacy()noexcept{
        if(privacyBlocked_)return false;
        for(const auto& [pid,r]:entries_){const auto& d=*r.demand;
            if(!d.ExitedWithNoWindows()&&(!d.KnownWindowsSafe()||(r.active&&!d.Paused()&&!d.InventoryValid(false)))){privacyBlocked_=true;return false;}
        }
        return true;
    }
    size_t Count()const noexcept{return entries_.size();}
    const auto& Entries()const noexcept{return entries_;}
    Record* Find(DWORD pid)noexcept{auto i=entries_.find(pid);return i==entries_.end()?nullptr:&i->second;}
    const Record* Find(DWORD pid)const noexcept{auto i=entries_.find(pid);return i==entries_.end()?nullptr:&i->second;}
    bool Add(std::unique_ptr<SharedBackdropDemand> demand)noexcept{
        if(privacyBlocked_||!demand||!demand->OwnerPid()||!demand->Generation()||!demand->Delivery()||
            demand->Delivery()->OwnerPid()!=demand->OwnerPid()||!demand->Delivery()->Live(demand->Generation())||
            entries_.size()>=SharedBackdropFanout::MaxChannels||Find(demand->OwnerPid()))return false;
        for(const auto& [pid,r]:entries_)if(r.demand->Generation()==demand->Generation())return false;
        const auto pid=demand->OwnerPid();
        try{return entries_.try_emplace(pid,Record{std::move(demand),true}).second;}catch(...){return false;}
    }
    bool UsesMonitor(HMONITOR monitor)const noexcept{
        for(const auto& [pid,r]:entries_)if(r.active&&r.demand->Monitor()==monitor)return true;
        return false;
    }
    bool AnyActive()const noexcept{
        for(const auto& [pid,r]:entries_)if(r.active)return true;
        return false;
    }
    // Callers must revoke transport and independently confirm exact exit first.
    bool EraseExited(DWORD pid,uint32_t generation)noexcept{
        auto it=entries_.find(pid);
        if(it==entries_.end()||it->second.active||it->second.demand->Generation()!=generation)return false;
        const auto& delivery=it->second.demand->Delivery();
        if(!delivery||delivery->Held())return false;
        entries_.erase(it);if(entries_.empty())privacyBlocked_=false;return true;
    }
};
}
