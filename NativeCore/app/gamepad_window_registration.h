#pragma once
#include "gamepad_presentation_layout.h"
#include <algorithm>
#include <string_view>

namespace touchtoys::app {
struct GamepadHostNode{
    HWND hwnd{};
    GamepadNodeRole role{};
    RECT rect{};
    bool visible{};
};
struct GamepadExpectedNode{GamepadNodeRole role{};RECT rect{};};
inline bool GamepadHostNodesMatch(const std::vector<GamepadHostNode>& observed,const std::vector<GamepadExpectedNode>& expected){
    if(expected.empty()||expected.size()>128||observed.size()!=expected.size())return false;
    std::array<bool,128> used{};
    for(size_t i=0;i<observed.size();++i){
        const auto& n=observed[i];
        if(!n.hwnd||n.visible||n.rect.right<=n.rect.left||n.rect.bottom<=n.rect.top)return false;
        for(size_t j=0;j<i;++j)if(observed[j].hwnd==n.hwnd)return false;
        bool found=false;
        for(size_t j=0;j<expected.size();++j)if(!used[j]&&n.role==expected[j].role&&EqualRect(&n.rect,&expected[j].rect)){
            used[j]=true;found=true;break;
        }
        if(!found)return false;
    }
    return true;
}
inline std::optional<std::vector<GamepadHostNode>> EnumerateGamepadHostNodes(DWORD pid){
    if(!pid)return {};
    struct Context{DWORD pid;bool failed{};std::vector<GamepadHostNode> nodes;};
    Context c{pid};c.nodes.reserve(128);
    const BOOL ok=EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
        auto& ctx=*reinterpret_cast<Context*>(data);DWORD owner{};
        GetWindowThreadProcessId(hwnd,&owner);if(owner!=ctx.pid)return TRUE;
        wchar_t cls[128]{},title[128]{};
        if(!GetClassNameW(hwnd,cls,128)){ctx.failed=true;return FALSE;}
        const std::wstring_view name(cls);
        const bool control=name.starts_with(L"TouchToys.Gamepad."),shield=name.starts_with(L"TouchToys.GamepadShield.Presentation.");
        GetWindowTextW(hwnd,title,128);
        const std::wstring_view text(title);
        if(!control&&!shield){
            // The isolated Gamepad host must not contain another cooperating
            // overlay role which would otherwise escape this inventory.
            if(name.starts_with(L"TouchToys.Ball.")||name.starts_with(L"TouchToys.VirtualDial.")||name.starts_with(L"TouchToys.Touchpad.")||name.starts_with(L"TouchToys.Ark.Presentation.")||
                text.starts_with(L"TouchToys Native TEST - Gamepad ")||text.starts_with(L"TouchToys Native TEST - Ark ")||text==L"TouchToys Native TEST - Dial presentation"||text==L"TouchToys Native TEST - Touchpad presentation"||text==L"TouchToys Native TEST - Ball presentation"){
                ctx.failed=true;return FALSE;
            }
            return TRUE;
        }
        GamepadNodeRole role;
        if(control&&text==L"TouchToys Native TEST - Gamepad overlay")role=GamepadNodeRole::Control;
        else if(control&&text==L"TouchToys Native TEST - Gamepad selector")role=GamepadNodeRole::Selector;
        else if(shield&&text==L"TouchToys Native TEST - Gamepad shield")role=GamepadNodeRole::Shield;
        else {ctx.failed=true;return FALSE;}
        RECT rect{};
        if(ctx.nodes.size()>=128||!GetWindowRect(hwnd,&rect)){ctx.failed=true;return FALSE;}
        ctx.nodes.push_back({hwnd,role,rect,IsWindowVisible(hwnd)!=FALSE});
        return TRUE;
    },reinterpret_cast<LPARAM>(&c));
    if(!ok||c.failed)return {};
    return std::move(c.nodes);
}
// Stable cooperative capability identity, independent of EnumWindows order.
// Include shields in the inventory identity, but never render them.
struct GamepadGlassIdentity{unsigned count{};uint64_t fingerprint{};};
inline std::optional<GamepadGlassIdentity> GamepadGlassInventory(const std::vector<GamepadHostNode>& nodes){
    if(nodes.empty()||nodes.size()>128)return {};
    std::vector<std::pair<UINT_PTR,uint8_t>> keys;keys.reserve(nodes.size());
    unsigned controls=0,selectors=0;
    for(const auto& n:nodes){
        if(!n.hwnd||n.visible)return {};
        if(n.role==GamepadNodeRole::Control)++controls;
        else if(n.role==GamepadNodeRole::Selector)++selectors;
        else if(n.role!=GamepadNodeRole::Shield)return {};
        keys.emplace_back(reinterpret_cast<UINT_PTR>(n.hwnd),uint8_t(n.role));
    }
    if(!controls||selectors>1||controls+selectors>8)return {};
    std::sort(keys.begin(),keys.end());
    uint64_t hash=14695981039346656037ull;
    for(size_t i=0;i<keys.size();++i){
        if(i&&keys[i].first==keys[i-1].first)return {};
        const uint64_t handle=keys[i].first;
        for(unsigned b=0;b<8;++b){hash^=(handle>>(b*8))&255;hash*=1099511628211ull;}
        hash^=keys[i].second;hash*=1099511628211ull;
    }
    if(!hash)return {};
    return GamepadGlassIdentity{controls+selectors,hash};
}
// Maintains only independently enumerated handles, never client-supplied HWNDs.
class GamepadWindowRegistration{
    DWORD pid_{};
    uint32_t generation_{};
    std::vector<GamepadHostNode> nodes_;
public:
    void Clear()noexcept{pid_=generation_=0;nodes_.clear();}
    bool Registered(DWORD pid,uint32_t generation)const noexcept{return pid_==pid&&generation_==generation&&!nodes_.empty();}
    template<class Enumerate>
    bool Register(DWORD pid,uint32_t generation,const std::vector<GamepadExpectedNode>& expected,Enumerate enumerate){
        if(!pid||!generation||!nodes_.empty())return false;
        auto actual=enumerate(pid);
        if(!actual||!GamepadHostNodesMatch(*actual,expected))return false;
        pid_=pid;generation_=generation;nodes_=std::move(*actual);return true;
    }
    // Exact full registered inventory, including shields. Hidden admission
    // requires the original native geometry; later observations may move.
    template<class Enumerate>
    std::optional<std::vector<GamepadHostNode>> SharedNodes(DWORD pid,uint32_t generation,bool hidden,Enumerate enumerate)const{
        if(!Registered(pid,generation))return {};
        auto actual=enumerate(pid);
        if(!actual||actual->size()!=nodes_.size())return {};
        std::array<bool,128> seen{};
        for(const auto& n:*actual){
            if(!n.hwnd||(hidden&&n.visible)||n.rect.right<=n.rect.left||n.rect.bottom<=n.rect.top)return {};
            auto found=std::find_if(nodes_.begin(),nodes_.end(),[&](const auto& prior){return n.hwnd==prior.hwnd&&n.role==prior.role&&(!hidden||EqualRect(&n.rect,&prior.rect));});
            if(found==nodes_.end())return {};
            const auto i=size_t(found-nodes_.begin());if(seen[i])return {};seen[i]=true;
        }
        return actual;
    }
    template<class Enumerate>
    std::optional<GamepadGlassIdentity> GlassIdentity(DWORD pid,uint32_t generation,Enumerate enumerate)const{
        auto actual=SharedNodes(pid,generation,true,enumerate);
        return actual?GamepadGlassInventory(*actual):std::nullopt;
    }
    template<class Enumerate>
    std::optional<std::vector<GamepadHostNode>> Observe(DWORD pid,uint32_t generation,Enumerate enumerate)const{
        if(!Registered(pid,generation))return {};
        auto actual=enumerate(pid);
        if(!actual||actual->size()!=nodes_.size())return {};
        std::array<bool,128> seen{};
        for(const auto& n:*actual){
            if(!n.visible||n.rect.right<=n.rect.left||n.rect.bottom<=n.rect.top)return {};
            auto found=std::find_if(nodes_.begin(),nodes_.end(),[&](const auto& prior){return n.hwnd==prior.hwnd&&n.role==prior.role;});
            if(found==nodes_.end())return {};
            size_t i=size_t(found-nodes_.begin());if(seen[i])return {};seen[i]=true;
        }
        return actual;
    }
    template<class Enumerate,class Exists>
    bool ConfirmReleased(DWORD pid,uint32_t generation,Enumerate enumerate,Exists exists){
        if(!Registered(pid,generation))return false;
        for(const auto& n:nodes_)if(exists(n.hwnd))return false;
        auto actual=enumerate(pid);
        if(!actual||!actual->empty())return false;
        Clear();return true;
    }
};
}
