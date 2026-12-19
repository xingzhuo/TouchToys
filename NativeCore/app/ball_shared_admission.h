#pragma once
#include "hybrid_activation.h"
#include "../render/shared_backdrop_demand.h"

namespace touchtoys::app {
inline constexpr wchar_t BallSharedPreparedProperty[]=L"TouchToys.Atrium.Ball.SharedPrepared.v1";
inline constexpr std::wstring_view BallSharedClassPrefix=L"TouchToys.Ball.Presentation.";
inline constexpr std::wstring_view BallSharedTitle=L"TouchToys Native TEST - Ball presentation";
enum class SingleSharedRole:uint8_t{Ball=1,Dial=2,Pad=3};
inline constexpr wchar_t DialSharedPreparedProperty[]=L"TouchToys.Atrium.Dial.SharedPrepared.v1";
inline constexpr wchar_t PadSharedPreparedProperty[]=L"TouchToys.Atrium.Pad.SharedPrepared.v1";
inline const wchar_t* SharedPreparedMarker(SingleSharedRole role)noexcept{
    return role==SingleSharedRole::Dial?DialSharedPreparedProperty:role==SingleSharedRole::Pad?PadSharedPreparedProperty:BallSharedPreparedProperty;
}
inline std::wstring_view SharedClassPrefix(SingleSharedRole role)noexcept{
    return role==SingleSharedRole::Dial?L"TouchToys.VirtualDial.":role==SingleSharedRole::Pad?L"TouchToys.Touchpad.":BallSharedClassPrefix;
}
inline std::wstring_view SharedTitle(SingleSharedRole role)noexcept{
    return role==SingleSharedRole::Dial?L"TouchToys Native TEST - Dial presentation":role==SingleSharedRole::Pad?L"TouchToys Native TEST - Touchpad presentation":BallSharedTitle;
}
inline bool ExactSingleSharedClass(std::wstring_view cls,SingleSharedRole role)noexcept{
    const auto prefix=SharedClassPrefix(role);
    if(!cls.starts_with(prefix)||cls.size()!=prefix.size()+32)return false;
    return std::all_of(cls.begin()+prefix.size(),cls.end(),[](wchar_t c){
        return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');
    });
}
inline bool ExactSingleSharedNames(std::wstring_view cls,std::wstring_view title,SingleSharedRole role)noexcept{
    return ExactSingleSharedClass(cls,role)&&title==SharedTitle(role);
}
inline bool ExactBallSharedClass(std::wstring_view cls)noexcept{
    return ExactSingleSharedClass(cls,SingleSharedRole::Ball);
}
inline bool ExactBallSharedNames(std::wstring_view cls,std::wstring_view title)noexcept{
    return ExactBallSharedClass(cls)&&title==BallSharedTitle;
}
inline bool VerifiedHybridBackdropProcess(HANDLE process,const wchar_t* filename=L"TouchToys.exe")noexcept{
    if(!process||WaitForSingleObject(process,0)!=WAIT_TIMEOUT||!HybridCompanionInstalled())return false;
    try{
        wchar_t ours[PACKAGE_FULL_NAME_MAX_LENGTH+1]{},theirs[PACKAGE_FULL_NAME_MAX_LENGTH+1]{};
        UINT32 a=UINT32(std::size(ours)),b=UINT32(std::size(theirs));
        if(GetCurrentPackageFullName(&a,ours)!=ERROR_SUCCESS||GetPackageFullName(process,&b,theirs)!=ERROR_SUCCESS||
            std::wstring_view(ours)!=std::wstring_view(theirs))return false;
        wchar_t root[32768]{},image[32768]{};
        a=UINT32(std::size(root));DWORD n=DWORD(std::size(image));
        if(GetCurrentPackagePath(&a,root)!=ERROR_SUCCESS||!QueryFullProcessImageNameW(process,0,image,&n))return false;
        const auto expected=(std::filesystem::path(root)/filename).wstring();
        return CompareStringOrdinal(expected.c_str(),int(expected.size()),image,int(n),TRUE)==CSTR_EQUAL&&
            WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }catch(...){return false;}
}
// Enumerate only exact visual Ball nodes. Reject ambiguous titles, malformed
// class suffixes and any other presentation overlay owned by this process.
inline std::optional<std::vector<render::SharedDemandNode>> EnumerateSingleSharedNodes(DWORD pid,SingleSharedRole role){
    if(!pid)return {};
    struct Context{DWORD pid;SingleSharedRole role;bool failed{};std::vector<render::SharedDemandNode> nodes;};
    Context c{pid,role};c.nodes.reserve(1);
    const BOOL ok=EnumWindows([](HWND h,LPARAM param)->BOOL{
        auto& ctx=*reinterpret_cast<Context*>(param);DWORD owner{};auto thread=GetWindowThreadProcessId(h,&owner);
        if(owner!=ctx.pid)return TRUE;
        wchar_t cls[256]{},title[256]{};
        if(!GetClassNameW(h,cls,256)){ctx.failed=true;return FALSE;}
        GetWindowTextW(h,title,256);
        const std::wstring_view name(cls),caption(title);
        for(auto other:{SingleSharedRole::Ball,SingleSharedRole::Dial,SingleSharedRole::Pad}){
            if(other!=ctx.role&&(name.starts_with(SharedClassPrefix(other))||caption==SharedTitle(other))){ctx.failed=true;return FALSE;}
        }
        if(name.starts_with(L"TouchToys.Ark.Presentation.")||name.starts_with(L"TouchToys.Gamepad.")||
            name.starts_with(L"TouchToys.GamepadShield.Presentation.")){ctx.failed=true;return FALSE;}
        if(!name.starts_with(SharedClassPrefix(ctx.role))&&caption!=SharedTitle(ctx.role))return TRUE;
        if(!ExactSingleSharedNames(name,caption,ctx.role)||!thread||!ctx.nodes.empty()||
            GetPropW(h,SharedPreparedMarker(ctx.role))!=reinterpret_cast<HANDLE>(UINT_PTR(1))){ctx.failed=true;return FALSE;}
        ctx.nodes.push_back({h,thread});return TRUE;
    },reinterpret_cast<LPARAM>(&c));
    if(!ok||c.failed||c.nodes.size()!=1)return {};
    return std::move(c.nodes);
}
inline std::optional<std::vector<render::SharedDemandNode>> EnumerateBallSharedNodes(DWORD pid){return EnumerateSingleSharedNodes(pid,SingleSharedRole::Ball);}
inline bool SingleSharedInitialGeometry(HWND h,POINT anchor,const render::SharedDemandMonitor& monitor,SingleSharedRole role)noexcept{
    RECT rect{},client{};
    if(!monitor.Current()||!GetWindowRect(h,&rect)||!GetClientRect(h,&client)||(role==SingleSharedRole::Pad?(rect.left!=anchor.x||rect.top!=anchor.y):!PtInRect(&rect,anchor))||
        rect.left<monitor.rect.left||rect.top<monitor.rect.top||rect.right>monitor.rect.right||rect.bottom>monitor.rect.bottom||
        client.right<=0||client.bottom<=0||(role!=SingleSharedRole::Pad&&client.right!=client.bottom)||client.right>2048||client.bottom>2048||
        int64_t(rect.right)-rect.left!=client.right||int64_t(rect.bottom)-rect.top!=client.bottom)return false;
    auto region=CreateRectRgn(0,0,0,0);if(!region)return false;
    const auto result=GetWindowRgn(h,region);DeleteObject(region);
    return result!=ERROR&&result!=NULLREGION;
}
inline bool BallSharedInitialGeometry(HWND h,POINT anchor,const render::SharedDemandMonitor& monitor)noexcept{return SingleSharedInitialGeometry(h,anchor,monitor,SingleSharedRole::Ball);}
}
