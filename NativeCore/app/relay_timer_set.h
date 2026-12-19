#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
namespace touchtoys::app {
// Owner-thread only. Logical slots keep existing handlers; each newly armed
// timer gets a distinct Win32 ID so stale queued ticks cannot reach a new slot.
template<UINT_PTR First,UINT_PTR Last,UINT_PTR Base>
class WindowTimerSet{
    struct Slot{HWND owner{};UINT_PTR id{};};
    std::array<Slot,Last-First+1> slots_{};
    UINT_PTR next_{Base};
    bool fault_{};
public:
    bool Arm(HWND hwnd,UINT_PTR logical,UINT delay)noexcept{
        if(!hwnd||logical<First||logical>Last||fault_)return false;
        auto& slot=slots_[logical-First];
        if(slot.id&&slot.owner!=hwnd){fault_=true;return false;}
        if(!slot.id&&next_==UINT_PTR(-1)){fault_=true;return false;}
        const auto id=slot.id?slot.id:++next_;
        if(!SetTimer(hwnd,id,delay,nullptr)){fault_=true;return false;}
        slot={hwnd,id};return true;
    }
    bool Stop(UINT_PTR logical)noexcept{
        if(logical<First||logical>Last)return false;
        auto& slot=slots_[logical-First];
        if(slot.id){
            if(!KillTimer(slot.owner,slot.id)){fault_=true;return false;}
            slot={};
        }
        return !fault_;
    }
    UINT_PTR Resolve(HWND hwnd,UINT_PTR actual)const noexcept{
        for(size_t i=0;i<slots_.size();++i)
            if(slots_[i].id&&slots_[i].owner==hwnd&&slots_[i].id==actual)return First+i;
        return 0;
    }
    UINT_PTR Id(UINT_PTR logical)const noexcept{return logical>=First&&logical<=Last?slots_[logical-First].id:0;}
    bool WasOurId(UINT_PTR actual)const noexcept{return actual>Base&&actual<=next_;}
    bool StopAll()noexcept{for(UINT_PTR id=First;id<=Last;++id)Stop(id);return Confirmed();}
    bool Confirmed()const noexcept{
        if(fault_)return false;
        for(auto& slot:slots_)if(slot.id||slot.owner)return false;
        return true;
    }
};
using RelayTimerSet=WindowTimerSet<402,408,0x550000>;
using CenterControlTimerSet=WindowTimerSet<409,409,0x590000>;
using TaskbarRestoreTimerSet=WindowTimerSet<401,401,0x5a0000>;
}
