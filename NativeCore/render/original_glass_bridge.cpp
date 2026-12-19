#include "render_host.h"
#include "external_capture_permit.h"
#include "../app/presentation_lease.h"
#include "../app/gamepad_window_registration.h"
#include "../app/ball_shared_admission.h"
#include "../app/ark_shared_admission.h"
#include "../app/gamepad_shared_admission.h"
#include <memory>
#include <type_traits>

using namespace touchtoys::render;
namespace {
static_assert(sizeof(GlassStyle)==14*sizeof(float)&&std::is_standard_layout_v<GlassStyle>);
static_assert(sizeof(OriginalGlassShape)==6*sizeof(float)&&std::is_standard_layout_v<OriginalGlassShape>);
static_assert(sizeof(OriginalWheelShape)==5*sizeof(float)&&std::is_standard_layout_v<OriginalWheelShape>);
struct Session {
    DWORD thread=GetCurrentThreadId();
    HWND hwnd{};
    winrt::handle permit,backend,revoked,frame,sharedRevoked;
    RenderHost host;
    bool stopping{},dial{},pad{},shared{};
    touchtoys::app::SingleSharedRole sharedRole=touchtoys::app::SingleSharedRole::Ball;
    uint32_t backdropGeneration{};
    uint32_t generation{};
    Session(HWND h,winrt::handle p,winrt::handle b,winrt::handle r,winrt::handle sr={},bool sharedOnly=false)
        :hwnd(h),permit(std::move(p)),backend(std::move(b)),revoked(std::move(r)),
         frame(CreateEventW(nullptr,FALSE,FALSE,nullptr)),sharedRevoked(std::move(sr)),
         host(frame.get(),sharedOnly?BackdropMode::SharedOnly:BackdropMode::LocalCapture),shared(sharedOnly){}
    bool OnThread()const noexcept{return thread==GetCurrentThreadId();}
    bool Live()const noexcept{
        if(stopping||!OnThread()||!IsWindow(hwnd))return false;
        if(!shared)return ExternalCapturePermit::Live(permit.get(),backend.get(),revoked.get());
        DWORD affinity{};
        return backend&&revoked&&sharedRevoked&&WaitForSingleObject(backend.get(),0)==WAIT_TIMEOUT&&
            WaitForSingleObject(revoked.get(),0)==WAIT_TIMEOUT&&WaitForSingleObject(sharedRevoked.get(),0)==WAIT_TIMEOUT&&
            GetPropW(hwnd,touchtoys::app::SharedPreparedMarker(sharedRole))==reinterpret_cast<HANDLE>(UINT_PTR(1))&&
            GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE;
    }
};
// Exactly one session per isolated presentation process. All callers must
// be on the HWND-owning UI thread. A faulted drain retains the context and
// frame handle until process exit; no DLL unload/retry on uncertain release.
Session* active{};
struct ArkSession {
    DWORD thread=GetCurrentThreadId();
    ArkGlassNodes nodes;
    GlassStyle style;
    winrt::handle permit,backend,revoked,frame,sharedRevoked;
    RenderHost host;
    bool stopping{},gamepad{},shared{};
    uint32_t generation{},backdropGeneration{},layoutGeneration{};
    bool layoutSuspended{};
    SharedDemandMonitor sharedScope{};
    std::vector<touchtoys::app::GamepadHostNode> gamepadFull;
    ArkSession(ArkGlassNodes inventory,GlassStyle material,winrt::handle p,winrt::handle b,winrt::handle r,winrt::handle sr={},bool sharedOnly=false)
        :nodes(inventory),style(material),permit(std::move(p)),backend(std::move(b)),revoked(std::move(r)),
        frame(CreateEventW(nullptr,FALSE,FALSE,nullptr)),sharedRevoked(std::move(sr)),host(frame.get(),sharedOnly?BackdropMode::SharedOnly:BackdropMode::LocalCapture),shared(sharedOnly){}
    bool OnThread()const noexcept{return thread==GetCurrentThreadId();}
    bool Live()const noexcept{
        if(stopping||!OnThread())return false;
        if(!shared)return ExternalCapturePermit::Live(permit.get(),backend.get(),revoked.get());
        if(!backend||!revoked||!sharedRevoked||WaitForSingleObject(backend.get(),0)!=WAIT_TIMEOUT||WaitForSingleObject(revoked.get(),0)!=WAIT_TIMEOUT||WaitForSingleObject(sharedRevoked.get(),0)!=WAIT_TIMEOUT)return false;
        return true;
    }
    bool NodeLive(unsigned index)const noexcept{
        if(!shared)return true;
        const auto h=nodes.Window(index);DWORD affinity{},pid{};
        return h&&GetWindowThreadProcessId(h,&pid)==thread&&pid==GetCurrentProcessId()&&
            GetPropW(h,gamepad?touchtoys::app::GamepadSharedPrepared:touchtoys::app::ArkSharedPreparedProperty)==reinterpret_cast<HANDLE>(UINT_PTR(1))&&
            GetWindowDisplayAffinity(h,&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE;
    }
    bool InventoryLive()const noexcept{
        if(!Live()||layoutSuspended)return false;
        if(gamepad&&shared){
            try{
                auto actual=touchtoys::app::EnumerateGamepadHostNodes(GetCurrentProcessId());
                if(!actual||!touchtoys::app::SameGamepadSharedInventory(gamepadFull,*actual)||
                    !touchtoys::app::BuildGamepadSharedInventory(GetCurrentProcessId(),*actual,sharedScope,false))return false;
            }catch(...){return false;}
        }
        if(shared)for(unsigned i=0;i<nodes.Count();++i)if(!NodeLive(i))return false;
        return true;
    }
};
ArkSession* arkActive{};
const wchar_t* SharedNodeMarker(const ArkSession& s)noexcept{return s.gamepad?touchtoys::app::GamepadSharedPresented:touchtoys::app::ArkSharedPresentedProperty;}
uint32_t nextGeneration{};
constexpr wchar_t PresentedProperty[]=L"TouchToys.Atrium.Ball.FirstPresent.v1";
constexpr wchar_t SharedPresentedProperty[]=L"TouchToys.Atrium.Ball.SharedPresent.v1";
const wchar_t* SharedPresentMarker(const Session& s)noexcept{return s.pad?L"TouchToys.Atrium.Pad.SharedPresent.v1":s.dial?L"TouchToys.Atrium.Dial.SharedPresent.v1":SharedPresentedProperty;}
constexpr wchar_t WheelProperty[]=L"TouchToys.Atrium.Ball.WheelPresent.v1";
constexpr wchar_t DialPresentedProperty[]=L"TouchToys.Atrium.Dial.FirstPresent.v1";
constexpr wchar_t PadPresentedProperty[]=L"TouchToys.Atrium.Pad.FirstPresent.v1";
const wchar_t* PresentMarker(const Session& s)noexcept{return s.pad?PadPresentedProperty:s.dial?DialPresentedProperty:PresentedProperty;}
SRWLOCK apiLock=SRWLOCK_INIT;
struct ApiLock{bool held=TryAcquireSRWLockExclusive(&apiLock)!=FALSE;~ApiLock(){if(held)ReleaseSRWLockExclusive(&apiLock);}};
bool ValidStyle(const GlassStyle& s)noexcept{
    return std::isfinite(s.blurLod)&&std::isfinite(s.blurMix)&&std::isfinite(s.refractionDip)&&
        std::isfinite(s.dispersion)&&std::isfinite(s.transparency)&&std::isfinite(s.tintR)&&
        std::isfinite(s.tintG)&&std::isfinite(s.tintB)&&std::isfinite(s.highlight)&&std::isfinite(s.shadow)&&
        std::isfinite(s.radiusDip)&&std::isfinite(s.rimDip)&&std::isfinite(s.insetDip)&&std::isfinite(s.opacity);
}
std::optional<touchtoys::app::SingleSharedRole> HiddenOriginalSingle(HWND hwnd,uint32_t* detail=nullptr)noexcept{
    // Non-sensitive reason code for local preparation; never relax admission.
    const auto deny=[&](uint32_t reason){if(detail)*detail=reason;return std::optional<touchtoys::app::SingleSharedRole>{};};
    DWORD pid{};wchar_t cls[256]{},title[256]{};
    if(!hwnd||GetWindowThreadProcessId(hwnd,&pid)!=GetCurrentThreadId()||pid!=GetCurrentProcessId())return deny(1);
    if(IsWindowVisible(hwnd)||GetAncestor(hwnd,GA_ROOT)!=hwnd)return deny(2);
    if(!GetClassNameW(hwnd,cls,256)||!GetWindowTextW(hwnd,title,256))return deny(3);
    std::optional<touchtoys::app::SingleSharedRole> role;
    for(auto r:{touchtoys::app::SingleSharedRole::Ball,touchtoys::app::SingleSharedRole::Dial,touchtoys::app::SingleSharedRole::Pad})if(touchtoys::app::ExactSingleSharedNames(cls,title,r))role=r;
    if(!role)return deny(4);
    SetLastError(ERROR_SUCCESS);const auto ex=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if((!ex&&GetLastError()!=ERROR_SUCCESS)||(ex&WS_EX_LAYERED))return deny(5);
    auto region=CreateRectRgn(0,0,0,0);if(!region)return deny(6);
    const auto kind=GetWindowRgn(hwnd,region);DeleteObject(region);
    if(kind==ERROR||kind==NULLREGION)return deny(7);
    return role;
}
void Fail(Session& s)noexcept{
    s.stopping=true;
    if(IsWindow(s.hwnd)){RemovePropW(s.hwnd,PresentMarker(s));if(!s.dial&&!s.pad)RemovePropW(s.hwnd,WheelProperty);if(s.shared)RemovePropW(s.hwnd,SharedPresentMarker(s));}
    // The owner must terminate or explicitly restore its layered path only
    // after TT_BallGlassCloseV1 confirms terminal release.
    if(IsWindow(s.hwnd))ShowWindow(s.hwnd,SW_HIDE);
}
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassAttachV1(
    HWND hwnd,const GUID* token,DWORD backendPid,const GlassStyle* style,
    const OriginalGlassShape* shape,int width,int height,const uint8_t* pixels,size_t bytes,HANDLE* callerWake)noexcept{
    ApiLock lock;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    if(!hwnd||!token||!backendPid||backendPid==GetCurrentProcessId()||!style||!shape||
        !ValidStyle(*style)||!shape->Valid(width,height)||!OverlayBitmap::ValidFrame(width,height,pixels,bytes))return 0;
    try{
        DWORD pid{},ours{},theirs{};
        if(GetWindowThreadProcessId(hwnd,&pid)!=GetCurrentThreadId()||pid!=GetCurrentProcessId()||
            !ProcessIdToSessionId(pid,&ours)||!ProcessIdToSessionId(backendPid,&theirs)||ours!=theirs)return 0;
        wchar_t cls[128]{},title[128]{};
        if(!GetClassNameW(hwnd,cls,128)||!GetWindowTextW(hwnd,title,128))return 0;
        const bool dial=std::wstring_view(cls).starts_with(L"TouchToys.VirtualDial.")&&std::wstring_view(title)==L"TouchToys Native TEST - Dial presentation";
        const bool ball=std::wstring_view(cls).starts_with(L"TouchToys.Ball.Presentation.")&&std::wstring_view(title)==L"TouchToys Native TEST - Ball presentation";
        const bool pad=std::wstring_view(cls).starts_with(L"TouchToys.Touchpad.")&&std::wstring_view(title)==L"TouchToys Native TEST - Touchpad presentation";
        if(!dial&&!ball&&!pad)return 0;
        auto permit=ExternalCapturePermit::Open(*token,backendPid,pid,pad?GlassPermitKind::Pad:dial?GlassPermitKind::Dial:GlassPermitKind::Ball);
        winrt::handle backend{OpenProcess(SYNCHRONIZE,FALSE,backendPid)};
        winrt::handle revoked{OpenEventW(SYNCHRONIZE,FALSE,touchtoys::app::PresentationLease::EventName(*token).c_str())};
        if(!ExternalCapturePermit::Live(permit.get(),backend.get(),revoked.get()))return 0;
        OverlayBitmap bitmap;
        if(!bitmap.Assign(width,height,pixels,bytes))return 0;
        auto s=std::make_unique<Session>(hwnd,std::move(permit),std::move(backend),std::move(revoked));
        s->dial=dial;s->pad=pad;
        HANDLE duplicate{};
        if(!DuplicateHandle(GetCurrentProcess(),s->frame.get(),GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle wake{duplicate};
        if(!s->Live())return 0;
        if(!s->host.AttachOriginalBitmap(hwnd,*style,std::move(bitmap),*shape)){
            if(s->host.Quiescent())return 0;
            active=s.release();Fail(*active);return -1;
        }
        // From here every release must go through the bounded terminal path.
        active=s.release();active->generation=++nextGeneration;
        if(!active->Live()){Fail(*active);return -1;}
        *callerWake=wake.detach();
        return 1;
    }catch(...){return -1;}
}
// Prepare capture exclusion before the backend independently enumerates the
// hidden HWND. Only this UI thread may change the window. A clean refusal
// has no marker and the original affinity is restored.
namespace { thread_local uint32_t sharedPreparationStage{},sharedPreparationError{}; }
extern "C" __declspec(dllexport) uint64_t WINAPI TT_BallGlassPrepareSharedDetailV1()noexcept{
    return uint64_t(sharedPreparationStage)|(uint64_t(sharedPreparationError)<<32);
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassPrepareSharedV1(HWND hwnd)noexcept{
    sharedPreparationStage=1;sharedPreparationError=0;
    ApiLock lock;
    if(!lock.held||active||arkActive)return -1;
    sharedPreparationStage=2;
    auto role=HiddenOriginalSingle(hwnd,&sharedPreparationError);if(!role)return 0;
    if(GetPropW(hwnd,touchtoys::app::SharedPreparedMarker(*role))){sharedPreparationError=8;return 0;}
    DWORD affinity{};
    sharedPreparationStage=3;
    if(!GetWindowDisplayAffinity(hwnd,&affinity)){sharedPreparationError=GetLastError();return 0;}
    if(affinity!=WDA_NONE){sharedPreparationError=affinity;return 0;}
    sharedPreparationStage=4;
    if(!SetWindowDisplayAffinity(hwnd,WDA_EXCLUDEFROMCAPTURE))sharedPreparationError=GetLastError();
    else{
        sharedPreparationStage=5;
        if(!GetWindowDisplayAffinity(hwnd,&affinity))sharedPreparationError=GetLastError();
        else if(affinity!=WDA_EXCLUDEFROMCAPTURE)sharedPreparationError=affinity;
        else{
            sharedPreparationStage=6;
            if(SetPropW(hwnd,touchtoys::app::SharedPreparedMarker(*role),reinterpret_cast<HANDLE>(UINT_PTR(1)))){
                sharedPreparationStage=7;return 1;
            }
            sharedPreparationError=GetLastError();
        }
    }
    RemovePropW(hwnd,touchtoys::app::SharedPreparedMarker(*role));
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?0:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassUnprepareSharedV1(HWND hwnd)noexcept{
    ApiLock lock;
    auto role=HiddenOriginalSingle(hwnd);if(!lock.held||active||arkActive||!role)return -1;
    if(GetPropW(hwnd,touchtoys::app::SharedPreparedMarker(*role))!=reinterpret_cast<HANDLE>(UINT_PTR(1)))return -1;
    RemovePropW(hwnd,touchtoys::app::SharedPreparedMarker(*role));
    DWORD affinity{};
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?1:-1;
}
// The caller owns all offered handles. The GPU resource is opened before
// returning, and the revoke event is duplicated for native lifetime checks.
// The existing local wake is returned for UI invalidations; the caller also
// consumes the broker's independent frame and revoke events.
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassAttachSharedV1(
    HWND hwnd,const GUID* token,DWORD backendPid,const SharedBackdropDescriptor* descriptor,const RECT* monitorBounds,
    HANDLE texture,HANDLE sharedRevoke,const GlassStyle* style,const OriginalGlassShape* shape,
    int width,int height,const uint8_t* pixels,size_t bytes,HANDLE* callerWake)noexcept{
    ApiLock lock;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    auto role=HiddenOriginalSingle(hwnd);
    if(!role||!token||InlineIsEqualGUID(*token,GUID{})||!backendPid||backendPid==GetCurrentProcessId()||
        !descriptor||!descriptor->Valid()||!monitorBounds||!texture||!sharedRevoke||texture==sharedRevoke||
        !style||!shape||!ValidStyle(*style)||!shape->Valid(width,height)||!OverlayBitmap::ValidFrame(width,height,pixels,bytes))return 0;
    try{
        DWORD affinity{};
        if(GetPropW(hwnd,touchtoys::app::SharedPreparedMarker(*role))!=reinterpret_cast<HANDLE>(UINT_PTR(1))||
            !GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_EXCLUDEFROMCAPTURE)return 0;
        const auto monitor=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONULL);
        SharedDemandMonitor scope{monitor,*monitorBounds};
        if(!scope.Current()||int64_t(scope.rect.right)-scope.rect.left!=descriptor->width||
            int64_t(scope.rect.bottom)-scope.rect.top!=descriptor->height)return 0;
        winrt::handle backend{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,backendPid)};
        if(!touchtoys::app::VerifiedHybridBackdropProcess(backend.get(),L"TouchToysNativeManual.exe"))return 0;
        winrt::handle leaseRevoke{OpenEventW(SYNCHRONIZE,FALSE,touchtoys::app::PresentationLease::EventName(*token).c_str())};
        HANDLE duplicate{};
        if(!DuplicateHandle(GetCurrentProcess(),sharedRevoke,GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle sharedRevoked{duplicate};
        auto s=std::make_unique<Session>(hwnd,winrt::handle{},std::move(backend),std::move(leaseRevoke),std::move(sharedRevoked),true);
        s->sharedRole=*role;s->dial=*role==touchtoys::app::SingleSharedRole::Dial;s->pad=*role==touchtoys::app::SingleSharedRole::Pad;
        if(!s->Live()||!s->frame)return 0;
        OverlayBitmap bitmap;
        if(!bitmap.Assign(width,height,pixels,bytes))return 0;
        if(!s->host.InstallSharedBackdrop(monitor,*descriptor,texture,descriptor->generation))return 0;
        // Once any shared input is installed, cleanup is terminal, even if
        // attachment subsequently fails. No local capture fallback.
        active=s.release();active->generation=++nextGeneration;active->backdropGeneration=descriptor->generation;
        if(!active->host.AttachOriginalBitmap(hwnd,*style,std::move(bitmap),*shape)||!active->Live()){
            Fail(*active);return -1;
        }
        HANDLE wake{};
        if(!DuplicateHandle(GetCurrentProcess(),active->frame.get(),GetCurrentProcess(),&wake,SYNCHRONIZE,FALSE,0)){
            Fail(*active);return -1;
        }
        *callerWake=wake;return 1;
    }catch(...){if(active&&active->OnThread())Fail(*active);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassUpdateV1(
    const OriginalGlassShape* shape,int width,int height,const uint8_t* pixels,size_t bytes)noexcept{
    ApiLock lock;
    if(!lock.held)return -1;
    if(!active||!active->OnThread())return 0;
    try{
        if(!active->Live()||!shape||!active->host.UpdateOriginalBitmap(active->hwnd,width,height,pixels,bytes,*shape)){
            Fail(*active);return -1;
        }
        if(active->dial||active->pad)RemovePropW(active->hwnd,PresentMarker(*active));else RemovePropW(active->hwnd,WheelProperty);
        if(active->shared)RemovePropW(active->hwnd,SharedPresentMarker(*active));
        if(!SetEvent(active->frame.get())){Fail(*active);return -1;}
        return 1;
    }catch(...){Fail(*active);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassUpdateWheelV1(
    const OriginalGlassShape* shape,const OriginalWheelShape* wheel,int width,int height,const uint8_t* pixels,size_t bytes)noexcept{
    ApiLock lock;
    if(!lock.held||!active||!active->OnThread())return -1;
    try{
        if(!active->Live()||active->dial||active->pad||!shape||!wheel||!active->host.UpdateOriginalBitmap(active->hwnd,width,height,pixels,bytes,*shape,*wheel)){Fail(*active);return -1;}
        if(active->dial||active->pad)RemovePropW(active->hwnd,PresentMarker(*active));else RemovePropW(active->hwnd,WheelProperty);
        if(active->shared)RemovePropW(active->hwnd,SharedPresentMarker(*active));
        if(!SetEvent(active->frame.get())){Fail(*active);return -1;}
        return 1;
    }catch(...){Fail(*active);return -1;}
}
// Call on the UI thread on initial visibility/invalidation and the frame
// event. 0 means no active frame yet, 1 a successfully presented frame,
// -1 means close; this is not a polling API.
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassRenderV1()noexcept{
    ApiLock lock;
    if(!lock.held||!active||!active->OnThread())return -1;
    try{
        if(!active->Live()||!active->host.Render().empty()||!active->Live()){Fail(*active);return -1;}
        if(!active->host.OriginalPresented(active->hwnd)){
            if(active->shared)RemovePropW(active->hwnd,SharedPresentMarker(*active));
            return 0;
        }
        if(active->shared&&GetPropW(active->hwnd,SharedPresentMarker(*active))!=reinterpret_cast<HANDLE>(UINT_PTR(active->backdropGeneration))&&
            !SetPropW(active->hwnd,SharedPresentMarker(*active),reinterpret_cast<HANDLE>(UINT_PTR(active->backdropGeneration)))){Fail(*active);return -1;}
        const auto generation=reinterpret_cast<HANDLE>(UINT_PTR(active->generation));
        if(GetPropW(active->hwnd,PresentMarker(*active))!=generation&&
            !SetPropW(active->hwnd,PresentMarker(*active),generation)){
            Fail(*active);return -1;
        }
        if(!active->dial&&!active->pad){
            const auto phase=reinterpret_cast<HANDLE>(UINT_PTR(active->host.OriginalWheelPresented(active->hwnd)));
            if(!phase||!SetPropW(active->hwnd,WheelProperty,phase)){Fail(*active);return -1;}
        }
        return 1;
    }catch(...){Fail(*active);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_BallGlassCloseV1()noexcept{
    ApiLock lock;
    if(!lock.held)return -1;
    if(!active)return 1;
    if(!active->OnThread())return -1;
    auto& s=*active;Fail(s);
    try{
        auto& drain=s.host.BeginTerminalCapture(250);
        if(drain.Status()==touchtoys::app::DrainStatus::Pending){
            if(WaitForSingleObject(drain.Event(),drain.RemainingMs())!=WAIT_OBJECT_0)return -1;
        }
        if(drain.Status()!=touchtoys::app::DrainStatus::Drained||!s.host.TerminalQuiescent()||!drain.ReleaseEvent())return -1;
        delete active;active=nullptr;return 1;
    }catch(...){return -1;}
}

namespace {
constexpr wchar_t ArkPresentedProperty[]=L"TouchToys.Atrium.Ark.FirstPresent.v1";
constexpr wchar_t ArkAttachedProperty[]=L"TouchToys.Atrium.Ark.Attached.v1";
constexpr wchar_t GamepadAttachedProperty[]=L"TouchToys.Atrium.Gamepad.Attached.v1";
constexpr wchar_t GamepadPresentedProperty[]=L"TouchToys.Atrium.Gamepad.FirstPresent.v1";
const wchar_t* NodeAttached(const ArkSession& s){return s.gamepad?GamepadAttachedProperty:ArkAttachedProperty;}
const wchar_t* NodePresented(const ArkSession& s){return s.gamepad?GamepadPresentedProperty:ArkPresentedProperty;}
bool SameArkNode(HWND hwnd,unsigned index,DWORD thread,bool gamepad=false)noexcept{
    DWORD pid{};
    if(!hwnd||GetWindowThreadProcessId(hwnd,&pid)!=thread||pid!=GetCurrentProcessId())return false;
    wchar_t cls[128]{},title[128]{};
    if(!GetClassNameW(hwnd,cls,128)||!GetWindowTextW(hwnd,title,128))return false;
    if(gamepad)return std::wstring_view(cls).starts_with(L"TouchToys.Gamepad.")&&(std::wstring_view(title)==L"TouchToys Native TEST - Gamepad overlay"||std::wstring_view(title)==L"TouchToys Native TEST - Gamepad selector");
    return std::wstring_view(cls).starts_with(L"TouchToys.Ark.Presentation.")&&ArkGlassNodeIndex(title)==index;
}
void FailArk(ArkSession& s)noexcept{
    s.stopping=true;
    for(unsigned i=0;i<s.nodes.Count();++i){
        const auto hwnd=s.nodes.Window(i);
        if(SameArkNode(hwnd,i,s.thread,s.gamepad)){RemovePropW(hwnd,NodePresented(s));if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));if(s.gamepad&&s.shared){RemovePropW(hwnd,touchtoys::app::GamepadSharedBound);RemovePropW(hwnd,touchtoys::app::GamepadSharedInputReady);}ShowWindow(hwnd,SW_HIDE);}
    }
}
bool WakeArk(ArkSession& s)noexcept{
    if(SetEvent(s.frame.get()))return true;
    FailArk(s);return false;
}
}
// Park all nodes as hidden 1x1 windows before requesting a shared offer.
// No texture or renderer is allocated by preparation.
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassPrepareSharedV1(HWND hwnd)noexcept{
    ApiLock lock;
    if(!lock.held||active||arkActive)return -1;
    DWORD pid{};wchar_t cls[256]{},title[256]{};
    RECT r{};
    if(!hwnd||GetWindowThreadProcessId(hwnd,&pid)!=GetCurrentThreadId()||pid!=GetCurrentProcessId()||
        IsWindowVisible(hwnd)||GetAncestor(hwnd,GA_ROOT)!=hwnd||!GetClassNameW(hwnd,cls,256)||!GetWindowTextW(hwnd,title,256)||
        !touchtoys::app::ExactArkSharedSlot(cls,title)||!GetClientRect(hwnd,&r)||r.right!=1||r.bottom!=1||
        GetPropW(hwnd,touchtoys::app::ArkSharedPreparedProperty))return 0;
    SetLastError(ERROR_SUCCESS);auto ex=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if((!ex&&GetLastError()!=ERROR_SUCCESS)||(ex&WS_EX_LAYERED))return 0;
    auto region=CreateRectRgn(0,0,0,0);if(!region)return 0;
    const auto kind=GetWindowRgn(hwnd,region);RECT bounds{};const auto box=GetRgnBox(region,&bounds);DeleteObject(region);
    if(kind!=SIMPLEREGION||box!=SIMPLEREGION||bounds.left||bounds.top||bounds.right!=1||bounds.bottom!=1)return 0;
    DWORD affinity{};
    if(!GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_NONE)return 0;
    if(SetWindowDisplayAffinity(hwnd,WDA_EXCLUDEFROMCAPTURE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&
        affinity==WDA_EXCLUDEFROMCAPTURE&&SetPropW(hwnd,touchtoys::app::ArkSharedPreparedProperty,reinterpret_cast<HANDLE>(UINT_PTR(1))))return 1;
    RemovePropW(hwnd,touchtoys::app::ArkSharedPreparedProperty);
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?0:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassUnprepareSharedV1(HWND hwnd)noexcept{
    ApiLock lock;DWORD pid{};wchar_t cls[256]{},title[256]{};
    if(!lock.held||active||arkActive||!hwnd||GetWindowThreadProcessId(hwnd,&pid)!=GetCurrentThreadId()||pid!=GetCurrentProcessId()||
        IsWindowVisible(hwnd)||!GetClassNameW(hwnd,cls,256)||!GetWindowTextW(hwnd,title,256)||!touchtoys::app::ExactArkSharedSlot(cls,title)||
        GetPropW(hwnd,touchtoys::app::ArkSharedPreparedProperty)!=reinterpret_cast<HANDLE>(UINT_PTR(1)))return -1;
    RemovePropW(hwnd,touchtoys::app::ArkSharedPreparedProperty);
    DWORD affinity{};
    return SetWindowDisplayAffinity(hwnd,WDA_NONE)&&GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_NONE?1:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassBeginSharedV1(
    const GUID* token,DWORD backendPid,unsigned bubbleCount,const SharedBackdropDescriptor* descriptor,const RECT* monitorBounds,
    HANDLE texture,HANDLE sharedRevoke,const GlassStyle* style,HANDLE* callerWake)noexcept{
    ApiLock lock;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    if(!token||InlineIsEqualGUID(*token,GUID{})||!backendPid||backendPid==GetCurrentProcessId()||bubbleCount>128||
        !descriptor||!descriptor->Valid()||!monitorBounds||!texture||!sharedRevoke||texture==sharedRevoke||!style||!ValidStyle(*style))return 0;
    try{
        auto actual=touchtoys::app::EnumerateArkSharedNodes(GetCurrentProcessId(),bubbleCount);
        if(!actual)return 0;
        ArkGlassNodes nodes(bubbleCount);
        for(unsigned i=0;i<actual->size();++i){
            if((*actual)[i].thread!=GetCurrentThreadId()||!nodes.Add(i,(*actual)[i].hwnd))return 0;
        }
        RECT parked{};if(!nodes.Complete()||!GetWindowRect(nodes.Window(0),&parked))return 0;
        const auto monitor=MonitorFromWindow(nodes.Window(0),MONITOR_DEFAULTTONULL);
        SharedDemandMonitor scope{monitor,*monitorBounds};
        if(!scope.Current()||int64_t(scope.rect.right)-scope.rect.left!=descriptor->width||
            int64_t(scope.rect.bottom)-scope.rect.top!=descriptor->height||
            !touchtoys::app::ArkSharedInitialInventory(GetCurrentProcessId(),*actual,POINT{parked.left,parked.top},scope))return 0;
        winrt::handle backend{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,backendPid)};
        if(!touchtoys::app::VerifiedHybridBackdropProcess(backend.get(),L"TouchToysNativeManual.exe"))return 0;
        winrt::handle leaseRevoke{OpenEventW(SYNCHRONIZE,FALSE,touchtoys::app::PresentationLease::EventName(*token).c_str())};
        HANDLE duplicate{};
        if(!DuplicateHandle(GetCurrentProcess(),sharedRevoke,GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle sharedRevoked{duplicate};
        auto session=std::make_unique<ArkSession>(nodes,*style,winrt::handle{},std::move(backend),std::move(leaseRevoke),std::move(sharedRevoked),true);
        if(!session->InventoryLive()||!session->frame||!session->host.InstallSharedBackdrop(monitor,*descriptor,texture,descriptor->generation))return 0;
        arkActive=session.release();arkActive->generation=++nextGeneration;arkActive->backdropGeneration=descriptor->generation;
        HANDLE wake{};
        if(!DuplicateHandle(GetCurrentProcess(),arkActive->frame.get(),GetCurrentProcess(),&wake,SYNCHRONIZE,FALSE,0)){FailArk(*arkActive);return -1;}
        *callerWake=wake;return 1;
    }catch(...){if(arkActive&&arkActive->OnThread())FailArk(*arkActive);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassBeginV1(
    const GUID* token,DWORD backendPid,unsigned bubbleCount,const GlassStyle* style,HANDLE* callerWake)noexcept{
    ApiLock lock;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    if(!token||!backendPid||backendPid==GetCurrentProcessId()||bubbleCount>128||!style||!ValidStyle(*style))return 0;
    try{
        DWORD ours{},theirs{},pid=GetCurrentProcessId();
        if(!ProcessIdToSessionId(pid,&ours)||!ProcessIdToSessionId(backendPid,&theirs)||ours!=theirs)return 0;
        auto permit=ExternalCapturePermit::Open(*token,backendPid,pid,GlassPermitKind::Ark,bubbleCount);
        winrt::handle backend{OpenProcess(SYNCHRONIZE,FALSE,backendPid)};
        winrt::handle revoked{OpenEventW(SYNCHRONIZE,FALSE,touchtoys::app::PresentationLease::EventName(*token).c_str())};
        if(!ExternalCapturePermit::Live(permit.get(),backend.get(),revoked.get()))return 0;
        auto nodes=EnumerateArkGlassNodes(bubbleCount,pid,GetCurrentThreadId());
        if(!nodes)return 0;
        auto session=std::make_unique<ArkSession>(*nodes,*style,std::move(permit),std::move(backend),std::move(revoked));
        HANDLE duplicate{};
        if(!session->Live()||!DuplicateHandle(GetCurrentProcess(),session->frame.get(),GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle wake{duplicate};
        arkActive=session.release();arkActive->generation=++nextGeneration;
        *callerWake=wake.detach();return 1;
    }catch(...){return -1;}
}
#include "gamepad_shared_bridge.inl"
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassBeginV1(
    const GUID* token,DWORD backendPid,uint32_t layoutGeneration,const GlassStyle* style,HANDLE* callerWake)noexcept{
    ApiLock lock;
    if(!callerWake)return -1;
    *callerWake=nullptr;
    if(!lock.held||active||arkActive||nextGeneration==UINT32_MAX)return -1;
    if(!token||!backendPid||backendPid==GetCurrentProcessId()||!layoutGeneration||!style||!ValidStyle(*style))return 0;
    try{
        DWORD ours{},theirs{},pid=GetCurrentProcessId();
        if(!ProcessIdToSessionId(pid,&ours)||!ProcessIdToSessionId(backendPid,&theirs)||ours!=theirs)return 0;
        auto actual=touchtoys::app::EnumerateGamepadHostNodes(pid);
        if(!actual)return 0;
        auto identity=touchtoys::app::GamepadGlassInventory(*actual);
        if(!identity)return 0;
        auto permit=ExternalCapturePermit::Open(*token,backendPid,pid,GlassPermitKind::Gamepad,identity->count,layoutGeneration,identity->fingerprint);
        winrt::handle backend{OpenProcess(SYNCHRONIZE,FALSE,backendPid)};
        winrt::handle revoked{OpenEventW(SYNCHRONIZE,FALSE,touchtoys::app::PresentationLease::EventName(*token).c_str())};
        if(!ExternalCapturePermit::Live(permit.get(),backend.get(),revoked.get()))return 0;
        ArkGlassNodes nodes(identity->count-1);
        unsigned index=0;
        for(const auto& n:*actual){
            if(GetWindowThreadProcessId(n.hwnd,nullptr)!=GetCurrentThreadId())return 0;
            if(n.role==touchtoys::app::GamepadNodeRole::Shield)continue;
            if(!SameArkNode(n.hwnd,index,GetCurrentThreadId(),true)||!nodes.Add(index++,n.hwnd))return 0;
        }
        if(!nodes.Complete())return 0;
        auto session=std::make_unique<ArkSession>(nodes,*style,std::move(permit),std::move(backend),std::move(revoked));
        session->gamepad=true;
        HANDLE duplicate{};
        if(!session->Live()||!DuplicateHandle(GetCurrentProcess(),session->frame.get(),GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))return 0;
        winrt::handle wake{duplicate};
        arkActive=session.release();arkActive->generation=++nextGeneration;
        *callerWake=wake.detach();return 1;
    }catch(...){return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_GamepadGlassNodeV1(
    HWND hwnd,const OriginalGamepadShape* shape,int width,int height,const uint8_t* pixels,size_t bytes)noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        unsigned index=0;
        while(index<s.nodes.Count()&&s.nodes.Window(index)!=hwnd)++index;
        if(!s.gamepad||!s.Live()||s.layoutSuspended||index==s.nodes.Count()||!s.NodeLive(index)||!SameArkNode(hwnd,index,s.thread,true)||
            !shape||!shape->Valid(width,height)){FailArk(s);return -1;}
        if(!s.nodes.Attached(index)){
            if(IsWindowVisible(hwnd)){FailArk(s);return -1;}
            OverlayBitmap bitmap;
            if(!bitmap.Assign(width,height,pixels,bytes)||!s.host.AttachOriginalBitmap(hwnd,s.style,std::move(bitmap),shape->body,*shape)||
                !s.nodes.MarkAttached(index,hwnd)||!SetPropW(hwnd,NodeAttached(s),reinterpret_cast<HANDLE>(UINT_PTR(s.generation)))){FailArk(s);return -1;}
        }else if(!s.host.UpdateOriginalBitmap(hwnd,width,height,pixels,bytes,shape->body,{},*shape)){FailArk(s);return -1;}
        RemovePropW(hwnd,NodePresented(s));
        if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));
        return WakeArk(s)?1:-1;
    }catch(...){FailArk(s);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassAttachNodeV1(
    unsigned index,HWND hwnd,const OriginalGlassShape* shape,int width,int height,const uint8_t* pixels,size_t bytes)noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        if(s.gamepad||!s.Live()||!s.NodeLive(index)||s.nodes.Window(index)!=hwnd||s.nodes.Attached(index)||!SameArkNode(hwnd,index,s.thread)||IsWindowVisible(hwnd)||
            !shape||!shape->Valid(width,height)){FailArk(s);return -1;}
        OverlayBitmap bitmap;
        if(!bitmap.Assign(width,height,pixels,bytes)||!s.host.AttachOriginalBitmap(hwnd,s.style,std::move(bitmap),*shape)||
            !s.nodes.MarkAttached(index,hwnd)||!SetPropW(hwnd,ArkAttachedProperty,reinterpret_cast<HANDLE>(UINT_PTR(s.generation)))){FailArk(s);return -1;}
        return WakeArk(s)?1:-1;
    }catch(...){FailArk(s);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassUpdateNodeV1(
    unsigned index,HWND hwnd,const OriginalGlassShape* shape,int width,int height,const uint8_t* pixels,size_t bytes)noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        if(s.gamepad||!s.Live()||!s.NodeLive(index)||s.nodes.Window(index)!=hwnd||!s.nodes.Attached(index)||!SameArkNode(hwnd,index,s.thread)||
            !shape||!s.host.UpdateOriginalBitmap(hwnd,width,height,pixels,bytes,*shape)){FailArk(s);return -1;}
        RemovePropW(hwnd,NodePresented(s));
        if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));
        return WakeArk(s)?1:-1;
    }catch(...){FailArk(s);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassDetachNodeV1(unsigned index,HWND hwnd)noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        if(s.gamepad||!s.Live()||!s.NodeLive(index)||s.nodes.Window(index)!=hwnd||!s.nodes.Attached(index)||!SameArkNode(hwnd,index,s.thread)||IsWindowVisible(hwnd)){FailArk(s);return -1;}
        RemovePropW(hwnd,NodePresented(s));
        if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));
        s.host.Detach(hwnd);
        if(!s.host.Healthy()||s.host.HasSurface(hwnd)||!s.nodes.MarkDetached(index,hwnd)){FailArk(s);return -1;}
        if(RemovePropW(hwnd,ArkAttachedProperty)!=reinterpret_cast<HANDLE>(UINT_PTR(s.generation))){FailArk(s);return -1;}
        return WakeArk(s)?1:-1;
    }catch(...){FailArk(s);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassWakeV1()noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    if(!arkActive->Live()){FailArk(*arkActive);return -1;}
    return WakeArk(*arkActive)?1:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassRenderV1()noexcept{
    ApiLock lock;
    if(!lock.held||!arkActive||!arkActive->OnThread())return -1;
    auto& s=*arkActive;
    try{
        if(!s.Live()){FailArk(s);return -1;}
        if(s.layoutSuspended)return 0;
        if(s.shared&&s.gamepad&&!s.InventoryLive()){FailArk(s);return -1;}
        for(unsigned i=0;i<s.nodes.Count();++i){
            const auto hwnd=s.nodes.Window(i);
            if(!SameArkNode(hwnd,i,s.thread,s.gamepad)||!s.NodeLive(i)||s.nodes.Attached(i)!=s.host.HasSurface(hwnd)||
                (IsWindowVisible(hwnd)&&!s.nodes.Attached(i))||
                GetPropW(hwnd,NodeAttached(s))!=(s.nodes.Attached(i)?reinterpret_cast<HANDLE>(UINT_PTR(s.generation)):nullptr)){FailArk(s);return -1;}
        }
        if(!s.host.Render().empty()||!s.host.Healthy()||!s.InventoryLive()){FailArk(s);return -1;}
        bool visible=false,complete=true;
        for(unsigned i=0;i<s.nodes.Count();++i){
            const auto hwnd=s.nodes.Window(i);
            if(!IsWindowVisible(hwnd)){RemovePropW(hwnd,NodePresented(s));if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));continue;}
            visible=true;
            if(!s.host.OriginalPresented(hwnd)){RemovePropW(hwnd,NodePresented(s));if(s.shared)RemovePropW(hwnd,SharedNodeMarker(s));complete=false;continue;}
            const auto marker=reinterpret_cast<HANDLE>(UINT_PTR(s.generation));
            if(GetPropW(hwnd,NodePresented(s))!=marker&&!SetPropW(hwnd,NodePresented(s),marker)){FailArk(s);return -1;}
            if(s.shared){const auto channel=reinterpret_cast<HANDLE>(UINT_PTR(s.backdropGeneration));
                if(GetPropW(hwnd,SharedNodeMarker(s))!=channel&&!SetPropW(hwnd,SharedNodeMarker(s),channel)){FailArk(s);return -1;}
            }
        }
        if(s.shared&&s.gamepad&&visible&&complete){
            // Latch first complete layout present, not transient animation
            // markers. It is removed on suspend/fault/terminal close.
            if(std::any_of(s.gamepadFull.begin(),s.gamepadFull.end(),[](auto n){return !IsWindowVisible(n.hwnd);}))return 0;
            const auto channel=reinterpret_cast<HANDLE>(UINT_PTR(s.backdropGeneration));
            for(unsigned i=0;i<s.nodes.Count();++i){auto h=s.nodes.Window(i);
                if(GetPropW(h,touchtoys::app::GamepadSharedInputReady)!=channel&&!SetPropW(h,touchtoys::app::GamepadSharedInputReady,channel)){FailArk(s);return -1;}
            }
        }
        return visible&&complete?1:0;
    }catch(...){FailArk(s);return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ArkGlassCloseV1()noexcept{
    ApiLock lock;
    if(!lock.held)return -1;
    if(!arkActive)return 1;
    auto& s=*arkActive;
    if(!s.OnThread())return -1;
    FailArk(s);
    try{
        for(unsigned i=0;i<s.nodes.Count();++i)
            if(s.nodes.Attached(i)&&!SameArkNode(s.nodes.Window(i),i,s.thread,s.gamepad))return -1;
        auto& drain=s.host.BeginTerminalCapture(250);
        if(drain.Status()==touchtoys::app::DrainStatus::Pending&&
            WaitForSingleObject(drain.Event(),drain.RemainingMs())!=WAIT_OBJECT_0)return -1;
        if(drain.Status()!=touchtoys::app::DrainStatus::Drained||!s.host.TerminalQuiescent()||!drain.ReleaseEvent())return -1;
        for(unsigned i=0;i<s.nodes.Count();++i)if(s.nodes.Attached(i))RemovePropW(s.nodes.Window(i),NodeAttached(s));
        delete arkActive;arkActive=nullptr;return 1;
    }catch(...){return -1;}
}
