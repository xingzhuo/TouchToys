#pragma once
#include "gamepad_shared_admission.h"
#include "presentation_lease.h"

namespace touchtoys::app {
struct PresentationPrivacyPeer {DWORD pid{};bool admitted{};PresentationRole role{};};
using PresentationPrivacyPeers=std::array<PresentationPrivacyPeer,PresentationRoleCount>;
inline bool PeerWindowSafe(bool admitted,bool visible,bool excluded,bool exactShield)noexcept{
    return !visible||(admitted&&(excluded||exactShield));
}
struct PeerHitBounds {PresentationRole role{};RECT rect{};bool controller{};};
inline bool PeerHitCompatible(const PeerHitBounds& a,const PeerHitBounds& b)noexcept{
    if(!ValidPresentationRole(a.role)||!ValidPresentationRole(b.role)||
        a.rect.left>=a.rect.right||a.rect.top>=a.rect.bottom||b.rect.left>=b.rect.right||b.rect.top>=b.rect.bottom)return false;
    if(a.role==b.role||(a.controller&&b.controller))return true;
    // Conservative screen-space bounding boxes: no pixel/region assumptions.
    // Touching edges are fine; positive overlap of another role is not.
    return a.rect.right<=b.rect.left||b.rect.right<=a.rect.left||
        a.rect.bottom<=b.rect.top||b.rect.bottom<=a.rect.top;
}
inline bool ExactPeerController(HWND hwnd,PresentationRole role)noexcept{
    wchar_t title[128]{};
    if(!GetWindowTextW(hwnd,title,128))return false;
    const auto name=std::wstring_view(title);
    switch(role){
    case PresentationRole::Ball:return name==L"TouchToys Native TEST - Leased ball presentation";
    case PresentationRole::Dial:return name==L"TouchToys Native TEST - Leased Dial presentation";
    case PresentationRole::Pad:return name==L"TouchToys Native TEST - Leased Pad presentation";
    case PresentationRole::Ark:return name==L"TouchToys Native TEST - Leased Ark presentation";
    case PresentationRole::Gamepad:return name==L"TouchToys Native TEST - Leased Gamepad presentation";
    default:return false;
    }
}
// One enumeration per existing render check, no additional polling or thread.
// Staging peers must not show ANY top-level window before the broker offer.
// Admitted peers must exclude every visible window (including close controller).
// The existing Gamepad alpha-one shield is separately verified, sole-role only.
inline bool PresentationPeerWindowsSafe(const PresentationPrivacyPeers& peers)noexcept{
    if(std::none_of(peers.begin(),peers.end(),[](const auto& p){return p.pid!=0;}))return true;
    const bool parallel=std::count_if(peers.begin(),peers.end(),[](const auto& p){return p.pid!=0;})>1;
    struct Context {const PresentationPrivacyPeers& peers;bool parallel{},safe{true};size_t count{};std::array<PeerHitBounds,160> bounds{};};
    Context c{peers,parallel};
    const auto ok=EnumWindows([](HWND hwnd,LPARAM param)->BOOL{
        auto& ctx=*reinterpret_cast<Context*>(param);
        DWORD pid{};const auto thread=GetWindowThreadProcessId(hwnd,&pid);
        const auto peer=std::find_if(ctx.peers.begin(),ctx.peers.end(),[&](const auto& p){return p.pid&&p.pid==pid;});
        if(peer==ctx.peers.end()||!IsWindowVisible(hwnd))return TRUE;
        DWORD affinity{};
        const bool excluded=thread&&GetAncestor(hwnd,GA_ROOT)==hwnd&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE;
        const bool shield=peer->admitted&&peer->role==PresentationRole::Gamepad&&GamepadSharedShield(hwnd,pid,thread);
        if(!PeerWindowSafe(peer->admitted,true,excluded,shield)){ctx.safe=false;return FALSE;}
        if(ctx.parallel){
            RECT rect{};
            if(ctx.count==ctx.bounds.size()||!GetWindowRect(hwnd,&rect)||rect.left>=rect.right||rect.top>=rect.bottom){
                ctx.safe=false;return FALSE;
            }
            const PeerHitBounds candidate{peer->role,rect,ExactPeerController(hwnd,peer->role)};
            for(size_t i=0;i<ctx.count;++i)if(!PeerHitCompatible(candidate,ctx.bounds[i])){
                ctx.safe=false;return FALSE;
            }
            ctx.bounds[ctx.count++]=candidate;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&c));
    return ok&&c.safe;
}
}
