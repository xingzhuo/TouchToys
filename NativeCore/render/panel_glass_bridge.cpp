#include "render_host.h"
#include "../app/material_config.h"
#include <array>
#include <memory>
using namespace touchtoys::render;
namespace {
struct PanelSession {
    DWORD thread=GetCurrentThreadId();
    winrt::handle frame{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    RenderHost host{frame.get()};
    std::array<HWND,2> panels{};
    bool retiring{};
    bool Empty()const noexcept{return !panels[0]&&!panels[1];}
    bool Owns(HWND hwnd)const noexcept{return hwnd&&(panels[0]==hwnd||panels[1]==hwnd);}
};
SRWLOCK gate=SRWLOCK_INIT;
struct Guard{bool held=TryAcquireSRWLockExclusive(&gate)!=FALSE;~Guard(){if(held)ReleaseSRWLockExclusive(&gate);}};
PanelSession* session{};
bool terminalFault{};
bool SameThread()noexcept{return session&&session->thread==GetCurrentThreadId();}
bool Finish()noexcept{
    if(!SameThread()||!session->Empty())return false;
    session->retiring=true;
    try{
        auto& drain=session->host.BeginTerminalCapture(250);
        if(drain.Status()==touchtoys::app::DrainStatus::Pending)
            WaitForSingleObject(drain.Event(),drain.RemainingMs());
        if(drain.Status()!=touchtoys::app::DrainStatus::Drained||!session->host.TerminalQuiescent()||!drain.ReleaseEvent()){
            terminalFault=true;return false;
        }
        delete session;session=nullptr;return true;
    }catch(...){terminalFault=true;return false;}
}
bool ValidWindow(HWND hwnd)noexcept{
    DWORD pid{};
    return hwnd&&GetWindowThreadProcessId(hwnd,&pid)==GetCurrentThreadId()&&pid==GetCurrentProcessId()&&
        GetAncestor(hwnd,GA_ROOT)==hwnd&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);
}
}
// 0 clean refusal, 1 admitted, -1 fault. All APIs on the original UI thread.
// The caller selects a material explicitly; no hidden or inherited capture.
extern "C" __declspec(dllexport) int WINAPI TT_PanelGlassAttachV1(HWND hwnd,unsigned role,unsigned material,IUnknown* compositor,const GlassStyle* custom,float radius,HANDLE* wake)noexcept{
    if(wake)*wake=nullptr;
    Guard guard;
    if(!guard.held||terminalFault)return -1;
    if(!wake||!compositor||role>1||!ValidWindow(hwnd)||!std::isfinite(radius)||radius<0||radius>256)return 0;
    const auto kind=touchtoys::app::MigrateMaterial(material);
    if(material!=7&&material!=8&&material!=9)return 0;
    if(session&&(!SameThread()||session->retiring||session->panels[role]||session->Owns(hwnd)))return 0;
    try{
        winrt::com_ptr<IUnknown> identity;identity.copy_from(compositor);
        auto owner=identity.as<winrt::Windows::UI::Composition::Compositor>();
        auto style=touchtoys::app::ResolveMaterial(kind,custom?*custom:GlassStyle{});
        if(!style)return 0;
        style->radiusDip=radius;style->insetDip=0;style->opacity=1;
        if(!session)session=new PanelSession;
        if(!session->host.AttachPanel(hwnd,role==0?L"ControlCenter":L"Stage",*style,owner)){
            if(!session->host.Healthy()){terminalFault=true;return -1;}if(session->Empty()&&!Finish())return -1;
            return 0;
        }
        session->panels[role]=hwnd;
        if(!DuplicateHandle(GetCurrentProcess(),session->frame.get(),GetCurrentProcess(),wake,SYNCHRONIZE,FALSE,0)){
            session->host.Detach(hwnd);session->panels[role]=nullptr;
            if(!session->host.Healthy()||(session->Empty()&&!Finish())){terminalFault=true;return -1;}
            return 0;
        }
        return 1;
    }catch(...){
        if(session&&session->Empty()&&!Finish())return -1;
        return 0;
    }
}
extern "C" __declspec(dllexport) int WINAPI TT_PanelGlassRenderV1()noexcept{
    Guard guard;if(!guard.held||terminalFault||!SameThread()||session->retiring)return -1;
    try{return session->host.Render().empty()&&session->host.Healthy()?1:-1;}catch(...){return -1;}
}
// Returned COM reference is owned by caller; surface itself remains host-owned.
extern "C" __declspec(dllexport) int WINAPI TT_PanelGlassStatusV1(HWND hwnd)noexcept{
    Guard guard;if(!guard.held||terminalFault||!SameThread()||!session->Owns(hwnd))return -1;
    return session->host.PanelBrushStatus(hwnd);
}
extern "C" __declspec(dllexport) int WINAPI TT_PanelGlassBrushV1(HWND hwnd,IUnknown** brush)noexcept{
    if(brush)*brush=nullptr;
    Guard guard;if(!guard.held||terminalFault||!SameThread()||!brush||!session->Owns(hwnd))return -1;
    try{
        auto value=session->host.PresentedPanelBrush(hwnd);
        if(!value)return 0;
        *brush=reinterpret_cast<IUnknown*>(winrt::detach_abi(value));return 1;
    }catch(...){return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_PanelGlassDetachV1(HWND hwnd)noexcept{
    Guard guard;if(!guard.held||!SameThread()||!session->Owns(hwnd))return -1;
    session->host.Detach(hwnd);
    for(auto& panel:session->panels)if(panel==hwnd)panel=nullptr;
    if(!session->host.Healthy()){terminalFault=true;return -1;}
    return !session->Empty()||Finish()?1:-1;
}