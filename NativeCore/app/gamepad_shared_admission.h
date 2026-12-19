#pragma once
#include "gamepad_window_registration.h"
#include "ball_shared_admission.h"
#include "../render/ark_glass_nodes.h"

namespace touchtoys::app {
inline constexpr wchar_t GamepadSharedPrepared[]=L"TouchToys.Atrium.Gamepad.SharedPrepared.v1";
inline constexpr wchar_t GamepadSharedPresented[]=L"TouchToys.Atrium.Gamepad.SharedPresent.v1";
inline constexpr wchar_t GamepadSharedBound[]=L"TouchToys.Atrium.Gamepad.SharedBound.v1";
inline constexpr wchar_t GamepadSharedInputReady[]=L"TouchToys.Atrium.Gamepad.SharedInputReady.v1";
inline bool ExactGamepadSharedNames(std::wstring_view cls,std::wstring_view title,GamepadNodeRole role)noexcept{
    const std::wstring_view prefix=role==GamepadNodeRole::Shield?L"TouchToys.GamepadShield.Presentation.":L"TouchToys.Gamepad.";
    if(!cls.starts_with(prefix)||cls.size()!=prefix.size()+32)return false;
    if(!std::all_of(cls.begin()+prefix.size(),cls.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');}))return false;
    return role==GamepadNodeRole::Control?title==L"TouchToys Native TEST - Gamepad overlay":
        role==GamepadNodeRole::Selector?title==L"TouchToys Native TEST - Gamepad selector":
        role==GamepadNodeRole::Shield&&title==L"TouchToys Native TEST - Gamepad shield";
}
inline bool GamepadSharedIdentity(HWND hwnd,DWORD pid,DWORD thread,GamepadNodeRole role)noexcept{
    DWORD owner{};wchar_t cls[128]{},title[128]{};
    return hwnd&&thread&&pid&&GetWindowThreadProcessId(hwnd,&owner)==thread&&owner==pid&&GetAncestor(hwnd,GA_ROOT)==hwnd&&
        GetClassNameW(hwnd,cls,128)&&GetWindowTextW(hwnd,title,128)&&ExactGamepadSharedNames(cls,title,role);
}
inline bool GamepadSharedShield(HWND hwnd,DWORD pid,DWORD thread)noexcept{
    BYTE alpha{};DWORD flags{};
    return GamepadSharedIdentity(hwnd,pid,thread,GamepadNodeRole::Shield)&&
        (GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_LAYERED)&&GetLayeredWindowAttributes(hwnd,nullptr,&alpha,&flags)&&
        flags==LWA_ALPHA&&alpha==1&&!GetPropW(hwnd,GamepadSharedPrepared)&&!GetPropW(hwnd,GamepadSharedPresented)&&!GetPropW(hwnd,GamepadSharedBound)&&!GetPropW(hwnd,GamepadSharedInputReady);
}
inline bool GamepadSharedVisual(HWND hwnd,DWORD pid,DWORD thread,GamepadNodeRole role,const render::SharedDemandMonitor& scope,bool hidden)noexcept{
    if(role==GamepadNodeRole::Shield||!GamepadSharedIdentity(hwnd,pid,thread,role)||
        !render::DemandWindowExcluded(pid,{hwnd,thread},scope,hidden)||
        GetPropW(hwnd,GamepadSharedPrepared)!=reinterpret_cast<HANDLE>(UINT_PTR(1)))return false;
    RECT client{};if(!GetClientRect(hwnd,&client)||client.right<=0||client.bottom<=0||client.right>2048||client.bottom>2048)return false;
    auto region=CreateRectRgn(0,0,0,0);if(!region)return false;
    const auto kind=GetWindowRgn(hwnd,region);DeleteObject(region);
    return kind!=ERROR&&kind!=NULLREGION;
}
// No shield enters the visual registry. Complete full inventory is retained
// separately, and a shield must stay an alpha-one input-only layered HWND.
struct GamepadSharedInventory{
    render::ArkGlassNodes visual;
    std::vector<GamepadHostNode> full;
    std::vector<render::SharedDemandNode> demand;
};
inline std::optional<GamepadSharedInventory> BuildGamepadSharedInventory(DWORD pid,const std::vector<GamepadHostNode>& full,
    const render::SharedDemandMonitor& scope,bool hidden){
    if(full.empty()||full.size()>128||!scope.Current())return {};
    unsigned count=0,controls=0,selectors=0;DWORD thread{};
    for(const auto& n:full){
        if(!n.hwnd||(hidden&&n.visible)||std::count_if(full.begin(),full.end(),[&](auto a){return a.hwnd==n.hwnd;})!=1)return {};
        DWORD owner{};auto t=GetWindowThreadProcessId(n.hwnd,&owner);
        if(owner!=pid||!t||(thread&&thread!=t))return {};
        thread=t;
        if(n.role==GamepadNodeRole::Shield){
            RECT rect{};
            if(!GamepadSharedShield(n.hwnd,pid,t)||!GetWindowRect(n.hwnd,&rect)||rect.right<=rect.left||rect.bottom<=rect.top||
                rect.left<scope.rect.left||rect.top<scope.rect.top||rect.right>scope.rect.right||rect.bottom>scope.rect.bottom)return {};
        }
        else{
            if(!GamepadSharedVisual(n.hwnd,pid,t,n.role,scope,hidden))return {};
            ++count;if(n.role==GamepadNodeRole::Control)++controls;else if(n.role==GamepadNodeRole::Selector)++selectors;else return {};
        }
    }
    if(!controls||selectors>1||count>8)return {};
    GamepadSharedInventory result{render::ArkGlassNodes(count-1),full,{}};
    unsigned index=0;
    for(const auto& n:full)if(n.role!=GamepadNodeRole::Shield){
        if(!result.visual.Add(index++,n.hwnd))return {};
        result.demand.push_back({n.hwnd,thread});
    }
    return result.visual.Complete()?std::optional{std::move(result)}:std::nullopt;
}
inline bool GamepadSharedRebound(const GamepadSharedInventory& inventory,uint32_t layout)noexcept{
    if(!layout||!inventory.visual.Complete())return false;
    const auto marker=reinterpret_cast<HANDLE>(UINT_PTR(layout));
    HANDLE composition{};
    for(unsigned i=0;i<inventory.visual.Count();++i){
        const auto h=inventory.visual.Window(i);
        const auto attached=GetPropW(h,L"TouchToys.Atrium.Gamepad.Attached.v1");
        if(GetPropW(h,GamepadSharedBound)!=marker||!attached||(composition&&attached!=composition)||
            GetPropW(h,GamepadSharedPresented)||GetPropW(h,GamepadSharedInputReady)||GetPropW(h,L"TouchToys.Atrium.Gamepad.FirstPresent.v1"))return false;
        composition=attached;
    }
    return true;
}
// Cooperative marker proof for the first physical input of a layout.
// Later animation updates may legitimately invalidate the current frame,
// so this is latched per layout, never used to discard a valid up event.
inline bool GamepadSharedFirstFrame(const std::vector<GamepadHostNode>& full,uint32_t layout,uint32_t channel)noexcept{
    if(!layout||!channel||full.empty()||full.size()>128)return false;
    HANDLE composition{};unsigned controls=0,visuals=0;
    for(const auto& n:full){
        if(!n.visible||!IsWindowVisible(n.hwnd))return false;
        if(n.role==GamepadNodeRole::Shield)continue;
        if(n.role==GamepadNodeRole::Control)++controls;
        else if(n.role!=GamepadNodeRole::Selector)return false;
        ++visuals;
        const auto attached=GetPropW(n.hwnd,L"TouchToys.Atrium.Gamepad.Attached.v1");
        if(!attached||(composition&&attached!=composition)||
            GetPropW(n.hwnd,GamepadSharedInputReady)!=reinterpret_cast<HANDLE>(UINT_PTR(channel))||
            GetPropW(n.hwnd,GamepadSharedBound)!=reinterpret_cast<HANDLE>(UINT_PTR(layout)))return false;
        composition=attached;
    }
    return controls&&visuals<=8;
}
inline bool SameGamepadSharedInventory(const std::vector<GamepadHostNode>& expected,const std::vector<GamepadHostNode>& actual)noexcept{
    if(expected.empty()||expected.size()!=actual.size()||expected.size()>128)return false;
    for(const auto& n:expected)if(std::count_if(actual.begin(),actual.end(),[&](auto a){return a.hwnd==n.hwnd&&a.role==n.role;})!=1)return false;
    return true;
}
}
