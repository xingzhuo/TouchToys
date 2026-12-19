#pragma once
#include "ball_shared_admission.h"
#include "../render/ark_glass_nodes.h"

namespace touchtoys::app {
inline constexpr std::wstring_view ArkSharedClassPrefix=L"TouchToys.Ark.Presentation.";
inline constexpr wchar_t ArkSharedPreparedProperty[]=L"TouchToys.Atrium.Ark.SharedPrepared.v1";
inline constexpr wchar_t ArkSharedPresentedProperty[]=L"TouchToys.Atrium.Ark.SharedPresent.v1";
inline bool ExactArkSharedClass(std::wstring_view cls)noexcept{
    if(!cls.starts_with(ArkSharedClassPrefix)||cls.size()!=ArkSharedClassPrefix.size()+32)return false;
    return std::all_of(cls.begin()+ArkSharedClassPrefix.size(),cls.end(),[](wchar_t c){
        return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');
    });
}
inline std::optional<unsigned> ExactArkSharedSlot(std::wstring_view cls,std::wstring_view title)noexcept{
    return ExactArkSharedClass(cls)?render::ArkGlassNodeIndex(title):std::nullopt;
}
// The complete inventory is independent of the currently visible subset.
// Hidden nodes are prepared but have no renderer until shown.
inline std::optional<std::vector<render::SharedDemandNode>> EnumerateArkSharedNodes(DWORD pid,unsigned bubbles){
    if(!pid||bubbles>128)return {};
    struct Context{
        DWORD pid,thread{};bool failed{};
        render::ArkGlassNodes nodes;
        std::array<wchar_t,256> className{};
    };
    Context c{pid,0,false,render::ArkGlassNodes(bubbles),{}};
    const BOOL ok=EnumWindows([](HWND h,LPARAM param)->BOOL{
        auto& ctx=*reinterpret_cast<Context*>(param);
        DWORD owner{};auto thread=GetWindowThreadProcessId(h,&owner);
        if(owner!=ctx.pid)return TRUE;
        wchar_t cls[256]{},title[256]{};
        if(!GetClassNameW(h,cls,256)){ctx.failed=true;return FALSE;}
        GetWindowTextW(h,title,256);
        const std::wstring_view name(cls),caption(title);
        for(auto other:{SingleSharedRole::Ball,SingleSharedRole::Dial,SingleSharedRole::Pad})
            if(name.starts_with(SharedClassPrefix(other))||caption==SharedTitle(other)){ctx.failed=true;return FALSE;}
        if(name.starts_with(L"TouchToys.Gamepad.")||name.starts_with(L"TouchToys.GamepadShield.Presentation.")){ctx.failed=true;return FALSE;}
        if(!name.starts_with(ArkSharedClassPrefix)&&!caption.starts_with(L"TouchToys Native TEST - Ark "))return TRUE;
        auto slot=ExactArkSharedSlot(name,caption);
        if(!slot||!thread||(ctx.thread&&ctx.thread!=thread)||(ctx.thread&&std::wstring_view(ctx.className.data())!=name)||
            GetPropW(h,ArkSharedPreparedProperty)!=reinterpret_cast<HANDLE>(UINT_PTR(1))||!ctx.nodes.Add(*slot,h)){
            ctx.failed=true;return FALSE;
        }
        if(!ctx.thread){ctx.thread=thread;std::copy_n(cls,name.size()+1,ctx.className.begin());}
        return TRUE;
    },reinterpret_cast<LPARAM>(&c));
    if(!ok||c.failed||!c.nodes.Complete())return {};
    std::vector<render::SharedDemandNode> result;result.reserve(c.nodes.Count());
    for(unsigned i=0;i<c.nodes.Count();++i)result.push_back({c.nodes.Window(i),c.thread});
    return result;
}
// Hidden parking uses a real 1x1 nonlayered region inside the authorized
// monitor. Real geometry is installed before a node is attached or shown.
inline bool ArkSharedInitialInventory(DWORD pid,const std::vector<render::SharedDemandNode>& nodes,
    POINT anchor,const render::SharedDemandMonitor& monitor)noexcept{
    if(nodes.empty()||nodes.size()>129||!monitor.Current())return false;
    for(const auto& n:nodes){
        RECT rect{},client{};
        if(!render::DemandWindowExcluded(pid,n,monitor,true)||!GetWindowRect(n.hwnd,&rect)||!GetClientRect(n.hwnd,&client)||
            rect.left!=anchor.x||rect.top!=anchor.y||client.right!=1||client.bottom!=1||
            int64_t(rect.right)-rect.left!=1||int64_t(rect.bottom)-rect.top!=1)return false;
        auto rgn=CreateRectRgn(0,0,0,0);if(!rgn)return false;
        const auto kind=GetWindowRgn(n.hwnd,rgn);RECT bounds{};
        const auto box=GetRgnBox(rgn,&bounds);DeleteObject(rgn);
        if(kind!=SIMPLEREGION||box!=SIMPLEREGION||bounds.left||bounds.top||bounds.right!=1||bounds.bottom!=1)return false;
    }
    return true;
}
}
