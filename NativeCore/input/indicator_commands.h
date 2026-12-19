#pragma once
#include "../shell/stage_tasks.h"
#include "desktop_gate.h"
namespace touchtoys::input {
// Preserve a stable order across foreground changes, rather than repeatedly
// switching between the first two windows in the current Z order.
class AdjacentOrder {
    std::vector<shell::Tile> order_;
public:
    HWND Select(const std::vector<shell::Task>& available,HWND foreground,int direction) {
        const auto same=[](const shell::Tile& a,const shell::Tile& b){
            return a.hwnd==b.hwnd && a.pid==b.pid;
        };
        const auto contains=[&](const shell::Tile& tile){
            return std::any_of(available.begin(),available.end(),[&](const auto& t){
                return !t.empty() && same(tile,t.front());
            });
        };
        std::erase_if(order_,[&](const auto& tile){return !contains(tile);});
        for(const auto& task:available) if(!task.empty() &&
            std::none_of(order_.begin(),order_.end(),[&](const auto& tile){return same(tile,task.front());}))
            order_.push_back(task.front());
        if(order_.size()<2 || (direction!=1 && direction!=-1)) return nullptr;
        auto it=std::find_if(order_.begin(),order_.end(),[&](const auto& tile){return tile.hwnd==foreground;});
        const auto index=it==order_.end()?0:it-order_.begin();
        const auto n=static_cast<std::ptrdiff_t>(order_.size());
        return order_[(index+direction+n)%n].hwnd;
    }
    bool Switch(int direction) {
        auto h=Select(shell::ReadTasks(false),GetForegroundWindow(),direction);
        if(!h || !IsWindow(h)) return false;
        if(IsIconic(h)) ShowWindowAsync(h,SW_RESTORE);
        return SetForegroundWindow(h)!=FALSE;
    }
};
inline bool ShowDesktop() {
    INPUT keys[4]{};
    for(auto& k:keys) k.type=INPUT_KEYBOARD;
    keys[0].ki.wVk=keys[3].ki.wVk=VK_LWIN;
    keys[1].ki.wVk=keys[2].ki.wVk='D';
    keys[2].ki.dwFlags=keys[3].ki.dwFlags=KEYEVENTF_KEYUP;
    return SendInput(4,keys,sizeof(INPUT))==4;
}
}
