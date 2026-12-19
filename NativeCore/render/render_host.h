#pragma once
#include "capture_pool.h"
#include "glass_material.h"
#include "surface_lifecycle.h"
#include "overlay_bitmap.h"
#include "ark_glass_nodes.h"
#include "shared_backdrop_inputs.h"
#include "shared_demand_registry.h"
#include "panel_composition_surface.h"
#include "../input/desktop_gate.h"
#include <set>
#include <string_view>

namespace touchtoys::render {
enum class BackdropMode { LocalCapture, SharedOnly };
// Single render thread. The application owns HWNDs and the frame event.
// Attach before showing; detach before destroying or repurposing a window.
class RenderHost {
    struct Surface {
        HMONITOR monitor{};
        std::shared_ptr<atrium::Gpu> gpu;
        std::unique_ptr<atrium::GlassRenderer> renderer;
        GlassStyle style;
        DWORD previousAffinity{};
        bool dirty = true;
        std::function<void(ID2D1DeviceContext2*)> overlay;
        std::shared_ptr<OverlayBitmap> originalBitmap;
        std::shared_ptr<OriginalGlassShape> originalShape;
        std::shared_ptr<OriginalWheelShape> originalWheel;
        std::optional<OriginalGamepadShape> originalGamepad;
        std::optional<BackdropGeometry> copiedGeometry;
        std::unique_ptr<PanelCompositionOutput> panelOutput;
        std::wstring panelGroup;
    };
    bool releaseFault_{},terminal_{};
    touchtoys::input::DesktopGate panelDesktop_;
    ExternalCaptureReservation externalCapture_;
    GpuPool gpus_;
    CapturePool captures_;
    SharedBackdropInputs shared_;
    const BackdropMode mode_;
    SharedDemandRegistry demands_;
    std::function<bool()> peerPrivacy_;
    static std::optional<BackdropGeometry> ClientGeometry(HWND hwnd)noexcept{
        RECT r{};POINT p{};
        if(!GetClientRect(hwnd,&r)||!ClientToScreen(hwnd,&p)||r.right<=0||r.bottom<=0)return {};
        return BackdropGeometry{p.x,p.y,r.right,r.bottom};
    }
    std::map<HWND, Surface> surfaces_;
    static bool Visible(HWND hwnd)noexcept{return IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    bool PanelSafe(HWND hwnd)noexcept{
        DWORD pid{};
        return GetWindowThreadProcessId(hwnd,&pid)==GetCurrentThreadId()&&pid==GetCurrentProcessId()&&
            GetAncestor(hwnd,GA_ROOT)==hwnd&&!GetSystemMetrics(SM_REMOTESESSION)&&!atrium::RemoteVisible()&&panelDesktop_.CanInteract();
    }
    bool Allocate(HWND hwnd,Surface& s)noexcept{
        try{
            RECT r{};if(!GetClientRect(hwnd,&r)||r.right<=0||r.bottom<=0)return false;
            auto gpu=mode_==BackdropMode::SharedOnly?shared_.Device(s.monitor):gpus_.Acquire(s.monitor);
            if(!gpu)return false;
            auto renderer=std::make_unique<atrium::GlassRenderer>(*gpu,s.panelOutput?nullptr:hwnd,r.right,r.bottom,true,bool(s.overlay),false,
                atrium::GlassResourceMode::Direct,&releaseFault_,s.panelOutput?atrium::GlassOutput::ExternalComposition:atrium::GlassOutput::OwnedHwnd);
            if(s.panelOutput){
                try{if(!s.panelOutput->Create(*renderer))throw std::runtime_error("Panel composition binding failed");}
                catch(...){if(!s.panelOutput->Close())releaseFault_=true;throw;}
            }
            s.gpu=std::move(gpu);s.renderer=std::move(renderer);s.dirty=true;
            return true;
        }catch(...){return false;}
    }
    void ReleaseResources(Surface& s)noexcept{
        if(s.panelOutput&&!s.panelOutput->Close())releaseFault_=true;
        if(s.originalBitmap)s.originalBitmap->ClearGpu();
        s.renderer.reset();s.gpu.reset();s.copiedGeometry.reset();s.dirty=true;
    }
    void RestoreWindowAffinity(HWND hwnd,DWORD previous)noexcept{
        if(!IsWindow(hwnd))return; // destroyed HWND no longer owns affinity
        if(!RestoreAffinity(previous,[hwnd](DWORD value){return SetWindowDisplayAffinity(hwnd,value)!=FALSE;},
            [hwnd](DWORD& value){return GetWindowDisplayAffinity(hwnd,&value)!=FALSE;}))releaseFault_=true;
    }
    void StopUnused(HMONITOR monitor) {
        if(demands_.UsesMonitor(monitor))return;
        for (auto& [hwnd, s] : surfaces_)
            if (s.monitor == monitor && Visible(hwnd)) return;
        captures_.Stop(monitor);
    }
    // A transport-only fault is isolated; uncertain exclusion stops capture.
    bool ValidateSharedDemands()noexcept{
        if((peerPrivacy_&&!peerPrivacy_())||!demands_.CheckPrivacy()){RevokeAllSharedDemands();captures_.Clear();return false;}
        for(const auto& [pid,r]:demands_.Entries())if(r.active){
            const auto& d=*r.demand;
            if(!d.ScopeValid(GetTickCount64())||!captures_.SharedBackdropHealthy(d.Monitor(),d.Generation()))RevokeSharedDemand(pid);
        }
        return true;
    }
public:
    explicit RenderHost(HANDLE frameEvent,BackdropMode mode=BackdropMode::LocalCapture) : captures_(gpus_, frameEvent),shared_(gpus_),mode_(mode) {}
    void SetPeerPrivacyCheck(std::function<bool()> check){peerPrivacy_=std::move(check);}
    // A paused consumer may discard at most one pending frame after all old
    // surfaces are detached. No capture, render or blocking wait is started.
    bool DrainSharedLayout(HMONITOR monitor)noexcept{
        if(mode_!=BackdropMode::SharedOnly||terminal_||releaseFault_||!surfaces_.empty()||!shared_.Healthy(monitor))return false;
        return shared_.Dispatch(monitor,[](auto*){return true;})!=BackdropTransfer::Fault;
    }
    // Internal entry points only; caller must have a broker-authorized offer.
    // SharedOnly is immutable for this host: no local capture fallback.
    bool InstallSharedBackdrop(HMONITOR monitor,const SharedBackdropDescriptor& descriptor,HANDLE handle,uint32_t generation)noexcept{
        return mode_==BackdropMode::SharedOnly&&!terminal_&&!releaseFault_&&shared_.Install(monitor,descriptor,handle,generation);
    }
    bool EndSharedBackdrop(HMONITOR monitor,uint32_t generation)noexcept{
        if(mode_!=BackdropMode::SharedOnly)return false;
        for(const auto& [hwnd,s]:surfaces_)if(s.monitor==monitor)return false;
        return shared_.End(monitor,generation);
    }
    // Broker-owned demand. Do not accept caller-supplied HWND inventories.
    // The demand's verifier must derive them from the live presentation lease.
    enum class SharedBeginStage:uint8_t { None,HostState,DemandScope,DemandInventory,PeerPrivacy,NativeWindow,Registry,Capture,Export,Revalidation,Ready };
    std::optional<SharedBackdropDeliveryOffer> BeginSharedDemand(std::unique_ptr<SharedBackdropDemand> demand,SharedBeginStage* stage=nullptr){
        auto mark=[&](SharedBeginStage value){if(stage)*stage=value;};
        mark(SharedBeginStage::HostState);
        if(mode_!=BackdropMode::LocalCapture||terminal_||releaseFault_||externalCapture_.Held()||!demand)return {};
        mark(SharedBeginStage::DemandScope);
        if(!demand->ScopeValid(GetTickCount64())||demand->Paused())return {};
        mark(SharedBeginStage::DemandInventory);
        if(!demand->InventoryValid(true))return {};
        mark(SharedBeginStage::PeerPrivacy);
        if(!ValidateSharedDemands())return {};
        mark(SharedBeginStage::NativeWindow);
        for(auto& [hwnd,s]:surfaces_)if(Visible(hwnd)){
            DWORD affinity{};
            if(!GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_EXCLUDEFROMCAPTURE||
                MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)!=s.monitor)return {};
        }
        const auto monitor=demand->Monitor();const auto generation=demand->Generation();const auto pid=demand->OwnerPid();
        mark(SharedBeginStage::Registry);
        if(!demands_.Add(std::move(demand)))return {};
        auto& record=*demands_.Find(pid);
        mark(SharedBeginStage::Capture);
        if(!captures_.Ensure(monitor,true)){RevokeSharedDemand(pid);return {};}
        mark(SharedBeginStage::Export);
        auto offer=captures_.ExportSharedBackdrop(monitor,generation,record.demand->Delivery());
        if(!offer){RevokeSharedDemand(pid);return {};}
        mark(SharedBeginStage::Revalidation);
        if(!record.demand->Valid(true)){RevokeSharedDemand(pid);return {};}
        mark(SharedBeginStage::Ready);
        return offer;
    }
    void RevokeSharedDemand(DWORD pid)noexcept{
        auto* r=demands_.Find(pid);if(!r)return;
        auto& d=*r->demand;d.Revoke();
        if(!r->active)return;
        r->active=false;
        captures_.EndSharedBackdrop(d.Monitor(),d.Generation());
        StopUnused(d.Monitor());
    }
    void RevokeAllSharedDemands()noexcept{
        for(const auto& [pid,r]:demands_.Entries())RevokeSharedDemand(pid);
    }
    uint32_t SharedLayoutOwner(DWORD pid)const noexcept{
        auto r=demands_.Find(pid);return r?r->demand->Layout():0;
    }
    bool SharedLayoutRunning(DWORD pid,uint32_t layout)const noexcept{
        auto r=demands_.Find(pid);if(!r||!r->active||!layout)return false;
        const auto& d=*r->demand;
        return d.Layout()==layout&&!d.Paused()&&d.ScopeValid(GetTickCount64())&&captures_.SharedBackdropHealthy(d.Monitor(),d.Generation());
    }
    bool PauseSharedLayout(DWORD pid,SharedLayoutTicket ticket,uint64_t now)noexcept{
        auto r=demands_.Find(pid);if(!r||!r->active||!r->demand->Layout())return false;
        auto& d=*r->demand;const bool already=d.Paused();
        if(!d.PauseLayout(ticket,now)||(!already&&!captures_.PauseSharedBackdrop(d.Monitor(),d.Generation()))){RevokeSharedDemand(pid);return false;}
        return true;
    }
    bool ConfirmSharedLayoutReleased(DWORD pid,SharedLayoutTicket ticket,uint64_t now)noexcept{
        auto r=demands_.Find(pid);if(!r||!r->active)return false;
        if(!r->demand->ConfirmLayoutReleased(ticket,now)){RevokeSharedDemand(pid);return false;}
        return true;
    }
    bool ResumeSharedLayout(DWORD pid,uint32_t next,uint64_t now,std::vector<SharedDemandNode> expected)noexcept{
        auto r=demands_.Find(pid);if(!r||!r->active)return false;
        auto& d=*r->demand;
        if(!d.ResumeLayout(next,now,std::move(expected))||!captures_.ResumeSharedBackdrop(d.Monitor(),d.Generation())){RevokeSharedDemand(pid);return false;}
        return true;
    }
    bool ObserveSharedDemandExit(DWORD pid)noexcept{
        auto r=demands_.Find(pid);if(!r)return true;
        // A stale or premature exit notification must not revoke a live host.
        if(!r->demand->Delivery()->Exited())return false;
        RevokeSharedDemand(pid);
        const auto monitor=r->demand->Monitor();const auto generation=r->demand->Generation();
        if(captures_.HasSharedDelivery(monitor,generation)){
            if(!captures_.ObserveSharedDeliveryExit(monitor,generation))return false;
        }else if(!r->demand->Delivery()->ObserveExit())return false;
        if(!demands_.EraseExited(pid,generation))return false;
        StopUnused(monitor);return true;
    }
    struct SharedDemandObservation{DWORD owner{};uint32_t generation{};bool live{},published{},localCapture{};};
    SharedDemandObservation ObserveSharedDemand(DWORD pid)const noexcept{
        auto r=demands_.Find(pid);if(!r)return {};
        const auto& d=*r->demand;const auto generation=d.Generation();
        const bool local=mode_==BackdropMode::LocalCapture&&captures_.SharedBackdropHealthy(d.Monitor(),generation);
        const bool live=r->active&&local&&d.Valid(false);
        return {d.OwnerPid(),generation,live,d.Delivery()->Published(),local};
    }
    CapturePool::Inventory ObserveCaptureInventory()const noexcept{return captures_.ObserveInventory();}
    uint32_t ObserveDemandCount()const noexcept{return static_cast<uint32_t>(demands_.Count());}
    uint64_t ObserveDemandSource(DWORD pid)const noexcept{
        auto r=demands_.Find(pid);
        return r&&r->active?captures_.SourceSerial(r->demand->Monitor()):0;
    }
    bool SharedOnly()const noexcept{return mode_==BackdropMode::SharedOnly;}
    ~RenderHost() {
        RevokeAllSharedDemands();
        captures_.Clear();
        while (!surfaces_.empty()) Detach(surfaces_.begin()->first);
        shared_.Terminal();
    }
    // Logical ownership only: not a claim that driver/DWM allocations vanished.
    bool Healthy()const noexcept{return !releaseFault_&&!captures_.TerminalFault();}
    bool Quiescent()noexcept{gpus_.PruneExpired();return demands_.Empty()&&surfaces_.empty()&&shared_.Empty()&&captures_.ReleaseConfirmed()&&gpus_.Empty()&&!releaseFault_;} bool TerminalQuiescent()noexcept{return TerminalGraphicsQuiescent(terminal_,Quiescent(),externalCapture_);}
    bool ReserveExternalCapture(DWORD pid,bool otherGlassConfigured)noexcept{
        if(mode_==BackdropMode::SharedOnly||terminal_||externalCapture_.Held()||otherGlassConfigured||!Quiescent())return false;
        auto probe=CaptureOwnership::TryAcquire();
        return externalCapture_.Begin(pid,true,bool(probe),otherGlassConfigured);
    }
    bool ReleaseExternalCapture(DWORD pid,bool actualExit)noexcept{return externalCapture_.End(pid,actualExit);}
    DWORD ExternalCaptureOwner()const noexcept{return externalCapture_.Owner();}
    touchtoys::app::AsyncDrain& BeginTerminalCapture(DWORD budget)noexcept{
        terminal_=true;
        RevokeAllSharedDemands();
        auto& drain=captures_.BeginTerminal(budget);
        while(!surfaces_.empty())Detach(surfaces_.begin()->first);
        shared_.Terminal();gpus_.PruneExpired();return drain;
    }
    bool Attach(HWND hwnd, GlassStyle style,std::function<void(ID2D1DeviceContext2*)> overlay = {}) {
        return AttachCore(hwnd,style,std::move(overlay),{},L"");
    }
    // Only the two explicit original panel choices enter the external
    // output path. Never change an unrelated HWND or start hidden capture.
    bool AttachPanel(HWND hwnd,std::wstring group,GlassStyle style,
            const winrt::Windows::UI::Composition::Compositor& compositor){
        if(mode_!=BackdropMode::LocalCapture||!compositor||(group!=L"ControlCenter"&&group!=L"Stage")||
            !Visible(hwnd)||!PanelSafe(hwnd))return false;
        for(auto& [h,s]:surfaces_)if(s.panelGroup==group)return false;
        return AttachCore(hwnd,style,{},std::make_unique<PanelCompositionOutput>(compositor),std::move(group));
    }
    // -1 invalid/fault, 0 first frame pending, 1 exact frame, 2 retain the
    // last presented surface while new same-monitor/same-size geometry settles.
    int PanelBrushStatus(HWND hwnd)noexcept{
        auto it=surfaces_.find(hwnd);
        if(it==surfaces_.end())return -1;
        auto& s=it->second;
        if(!s.panelOutput||!s.renderer||!Visible(hwnd)||!PanelSafe(hwnd)||!Healthy())return -1;
        auto geometry=ClientGeometry(hwnd);DWORD affinity{};
        if(!geometry||MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)!=s.monitor||
            !GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_EXCLUDEFROMCAPTURE)return -1;
        if(!s.renderer->HasPresented())return 0;
        if(s.renderer->Width()!=geometry->width||s.renderer->Height()!=geometry->height)return 0;
        return !s.dirty&&CurrentBackdrop(s.copiedGeometry,*geometry)?1:2;
    }
    winrt::Windows::UI::Composition::CompositionSurfaceBrush PresentedPanelBrush(HWND hwnd)noexcept{
        auto it=surfaces_.find(hwnd);
        if(it==surfaces_.end())return nullptr;
        auto& s=it->second;
        if(!s.panelOutput||!s.renderer||!Visible(hwnd)||!PanelSafe(hwnd)||!Healthy()||!s.renderer->HasPresented()||s.dirty)return nullptr;
        auto geometry=ClientGeometry(hwnd);
        DWORD affinity{};
        if(!geometry||!CurrentBackdrop(s.copiedGeometry,*geometry)||!GetWindowDisplayAffinity(hwnd,&affinity)||affinity!=WDA_EXCLUDEFROMCAPTURE)return nullptr;
        return s.panelOutput->Brush();
    }
private:
    bool AttachCore(HWND hwnd,GlassStyle style,std::function<void(ID2D1DeviceContext2*)> overlay,
        std::unique_ptr<PanelCompositionOutput> output,std::wstring group){
        if (terminal_||releaseFault_||externalCapture_.Held()||!IsWindow(hwnd) || surfaces_.contains(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd)
            return false;
        RECT r{};
        DWORD previous{}, current{};
        auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if(mode_==BackdropMode::SharedOnly){
            DWORD pid{};auto thread=GetWindowThreadProcessId(hwnd,&pid);
            if(pid!=GetCurrentProcessId()||thread!=GetCurrentThreadId()||Visible(hwnd)||!shared_.Healthy(monitor))return false;
        }
        if (!GetClientRect(hwnd, &r) || r.right <= 0 || r.bottom <= 0 ||
            !GetWindowDisplayAffinity(hwnd, &previous)) return false;
        if (!SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)) return false;
        try {
            if (!GetWindowDisplayAffinity(hwnd, &current) || current != WDA_EXCLUDEFROMCAPTURE)
                throw std::runtime_error("Capture exclusion unavailable");
            Surface s{monitor,{},{},style,previous,true,std::move(overlay),{},{},{},{},{},std::move(output),std::move(group)};
            // Hidden attachments retain their logical registration and capture exclusion,
            // but do not instantiate a device or swap chain until actually shown.
            if(Visible(hwnd)&&!Allocate(hwnd,s))throw std::runtime_error("Glass allocation failed");
            surfaces_.emplace(hwnd,std::move(s));
            return true;
        } catch (...) {
            RestoreWindowAffinity(hwnd,previous);
            return false;
        }
    }
public:
    // Only an explicitly converted, same-thread original layered HWND can
    // use this route. Never create a second target over a WinUI/DWM surface.
    // Caller must already have stopped UpdateLayeredWindow and installed an
    // explicit matching hit region. This API does not perform that handoff.
    bool AttachOriginalBitmap(HWND hwnd,GlassStyle style,OverlayBitmap frame,OriginalGlassShape shape,std::optional<OriginalGamepadShape> gamepad={}){
        if(frame.Empty()||!shape.Valid(frame.Width(),frame.Height())||(gamepad&&!gamepad->Valid(frame.Width(),frame.Height())))return false;
        if(gamepad)shape=gamepad->body;
        auto bitmap=std::make_shared<OverlayBitmap>(std::move(frame));
        auto originalShape=std::make_shared<OriginalGlassShape>(shape);
        auto wheel=std::make_shared<OriginalWheelShape>();
        DWORD pid{};const auto thread=GetWindowThreadProcessId(hwnd,&pid);
        SetLastError(ERROR_SUCCESS);const auto exStyle=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        if((!exStyle&&GetLastError()!=ERROR_SUCCESS)||pid!=GetCurrentProcessId()||thread!=GetCurrentThreadId()||
            (exStyle&WS_EX_LAYERED))return false;
        // Only the hidden initial handoff of an isolated original visual
        // window is admissible; this does not authorize live conversion.
        wchar_t cls[128]{},title[128]{};
        if(IsWindowVisible(hwnd)||!GetClassNameW(hwnd,cls,128)||!GetWindowTextW(hwnd,title,128))return false;
        const std::wstring_view name(cls),caption(title);
        const bool gamepadNode=name.starts_with(L"TouchToys.Gamepad.")&&(caption==L"TouchToys Native TEST - Gamepad overlay"||caption==L"TouchToys Native TEST - Gamepad selector");
        if(gamepad.has_value()!=gamepadNode)return false;
        if(!((name.starts_with(L"TouchToys.Ball.Presentation.")&&caption==L"TouchToys Native TEST - Ball presentation")||
            (name.starts_with(L"TouchToys.Ark.Presentation.")&&ArkGlassNodeIndex(caption).has_value())||
            (name.starts_with(L"TouchToys.VirtualDial.")&&caption==L"TouchToys Native TEST - Dial presentation")||
            (name.starts_with(L"TouchToys.Touchpad.")&&caption==L"TouchToys Native TEST - Touchpad presentation")||gamepadNode))return false;
        auto region=CreateRectRgn(0,0,0,0);if(!region)return false;
        const auto kind=GetWindowRgn(hwnd,region);DeleteObject(region);
        RECT rect{};
        if(kind==ERROR||kind==NULLREGION||!GetClientRect(hwnd,&rect)||rect.right!=bitmap->Width()||rect.bottom!=bitmap->Height())return false;
        if(!Attach(hwnd,style,[hwnd,bitmap,originalShape,wheel](ID2D1DeviceContext2* dc){
            RECT r{};if(!GetClientRect(hwnd,&r))throw std::runtime_error("Original overlay HWND invalid");
            bitmap->Draw(dc,r.right,r.bottom,wheel->progress>0?wheel->visibility:originalShape->opacity);
        }))return false;
        auto& surface=surfaces_.at(hwnd);surface.originalBitmap=std::move(bitmap);surface.originalShape=std::move(originalShape);surface.originalWheel=std::move(wheel);surface.originalGamepad=gamepad;return true;
    }
    bool UpdateOriginalBitmap(HWND hwnd,int width,int height,const uint8_t* data,size_t bytes,OriginalGlassShape shape,std::optional<OriginalWheelShape> wheel={},std::optional<OriginalGamepadShape> gamepad={}){
        if(!shape.Valid(width,height)||(wheel&&!wheel->Valid(width,height))||(gamepad&&(!gamepad->Valid(width,height)||wheel)))return false;
        if(gamepad)shape=gamepad->body;
        auto it=surfaces_.find(hwnd);
        RECT rect{};
        if(it==surfaces_.end()||gamepad.has_value()!=it->second.originalGamepad.has_value()||
            (gamepad&&gamepad->kind!=it->second.originalGamepad->kind)||!it->second.originalBitmap||!it->second.originalShape||!it->second.originalWheel||GetWindowThreadProcessId(hwnd,nullptr)!=GetCurrentThreadId()||
            !GetClientRect(hwnd,&rect)||rect.right!=width||rect.bottom!=height||
            !it->second.originalBitmap->Assign(width,height,data,bytes))return false;
        *it->second.originalShape=shape;*it->second.originalWheel=wheel.value_or(OriginalWheelShape{});it->second.originalGamepad=gamepad;it->second.dirty=true;return true;
    }
    bool HasSurface(HWND hwnd)const noexcept{return surfaces_.contains(hwnd);}
    bool OriginalPresented(HWND hwnd)const noexcept{
        auto it=surfaces_.find(hwnd);
        return it!=surfaces_.end()&&it->second.originalBitmap&&it->second.renderer&&Visible(hwnd)&&
            it->second.renderer->HasBackdrop()&&it->second.renderer->HasPresented()&&!it->second.dirty&&
            (mode_!=BackdropMode::SharedOnly||shared_.Healthy(it->second.monitor))&&
            [&]{auto g=ClientGeometry(hwnd);return g&&CurrentBackdrop(it->second.copiedGeometry,*g);}();
    }
    // 0: no validated current frame; 1: collapsed; 2: animating; 3: fully open.
    unsigned OriginalWheelPresented(HWND hwnd)const noexcept{
        auto it=surfaces_.find(hwnd);
        if(!OriginalPresented(hwnd)||it==surfaces_.end()||!it->second.originalWheel)return 0;
        const auto progress=it->second.originalWheel->progress;
        return progress==0?1:progress==1?3:2;
    }
    void Detach(HWND hwnd) noexcept {
        auto it = surfaces_.find(hwnd);
        if (it == surfaces_.end()) return;
        auto monitor = it->second.monitor;
        const DWORD previous = it->second.previousAffinity;
        ReleaseResources(it->second);
        surfaces_.erase(it);
        StopUnused(monitor);
        gpus_.PruneExpired();
        RestoreWindowAffinity(hwnd,previous);
    }
    void SetStyle(HWND hwnd, GlassStyle style) {
        if (auto it = surfaces_.find(hwnd); it != surfaces_.end()) {
            it->second.style = style;
            it->second.dirty = true;
        }
    }
    void Invalidate(HWND hwnd) {
        if (auto it = surfaces_.find(hwnd); it != surfaces_.end()) it->second.dirty = true;
    }
    // Called on frame events and UI invalidation. Returns windows requiring
    // caller-provided fallback/recreation; does not change their visibility.
    std::vector<HWND> Render() {
        std::vector<HWND> failed;
        if(terminal_)return failed;
        if(!ValidateSharedDemands()){for(auto& [hwnd,s]:surfaces_)if(Visible(hwnd))failed.push_back(hwnd);return failed;}
        if(surfaces_.empty()&&!demands_.AnyActive())return failed;
        if(externalCapture_.Held()){for(auto& [hwnd,s]:surfaces_)failed.push_back(hwnd);return failed;}
        if(releaseFault_){for(auto& [hwnd,s]:surfaces_)failed.push_back(hwnd);RevokeAllSharedDemands();captures_.Clear();return failed;}
        std::set<HMONITOR> active;
        for(auto& [hwnd,s]:surfaces_)if(Visible(hwnd))active.insert(s.monitor);
        for(const auto& [pid,r]:demands_.Entries())if(r.active)active.insert(r.demand->Monitor());
        // Release full-monitor capture buffers before dropping the last surface device.
        for(auto& [hwnd,s]:surfaces_)if(!active.contains(s.monitor))captures_.Stop(s.monitor);
        active.clear();
        for (auto& [hwnd, s] : surfaces_) {
            const bool visible=Visible(hwnd);
            DWORD affinity{};
            const bool valid=visible&&(!s.panelOutput||PanelSafe(hwnd))&&MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)==s.monitor&&
                GetWindowDisplayAffinity(hwnd,&affinity)&&affinity==WDA_EXCLUDEFROMCAPTURE&&
                (mode_!=BackdropMode::SharedOnly||shared_.Healthy(s.monitor))&&
                (!s.gpu||SUCCEEDED(s.gpu->device->GetDeviceRemovedReason()));
            const auto transition=SurfaceLifecycle(visible,bool(s.renderer),valid);
            if(transition==SurfaceTransition::Idle)continue;
            if(transition==SurfaceTransition::Release){ReleaseResources(s);continue;}
            if(transition==SurfaceTransition::Fail||(transition==SurfaceTransition::Create&&!Allocate(hwnd,s))){
                failed.push_back(hwnd);continue;
            }
            // For original bitmap surfaces, resize before attempting a capture.
            // A resize invalidates the old backdrop; wait for a new frame
            // rather than presenting old-size pixels or treating this as a fault.
            if(s.originalBitmap){
                RECT r{};
                if(!GetClientRect(hwnd,&r)||r.right!=s.originalBitmap->Width()||r.bottom!=s.originalBitmap->Height()){
                    failed.push_back(hwnd);continue;
                }
                if(s.renderer->Width()!=r.right||s.renderer->Height()!=r.bottom){
                    s.renderer->Resize(r.right,r.bottom);s.copiedGeometry.reset();s.dirty=true;
                }
            }
            auto geometry=ClientGeometry(hwnd);
            if(!geometry){failed.push_back(hwnd);continue;}
            if(!CurrentBackdrop(s.copiedGeometry,*geometry)){s.copiedGeometry.reset();s.dirty=true;}
            active.insert(s.monitor);
        }
        gpus_.PruneExpired();
        if(releaseFault_){for(auto& [hwnd,s]:surfaces_)if(Visible(hwnd))failed.push_back(hwnd);}
        if (!failed.empty()||releaseFault_) { RevokeAllSharedDemands();captures_.Clear();gpus_.PruneExpired();return failed; }
        for(const auto& [pid,r]:demands_.Entries())if(r.active)active.insert(r.demand->Monitor());
        for (auto monitor : active) {
            if(!ValidateSharedDemands()){for(auto& [hwnd,s]:surfaces_)if(Visible(hwnd))failed.push_back(hwnd);return failed;}
            const bool sharedMonitor=demands_.UsesMonitor(monitor);
            const bool localVisible=std::any_of(surfaces_.begin(),surfaces_.end(),[&](const auto& e){return e.second.monitor==monitor&&Visible(e.first);});
            if(!sharedMonitor&&!localVisible)continue;
            if (mode_==BackdropMode::LocalCapture&&!sharedMonitor&&!captures_.Ensure(monitor, true)) {
                for (auto& [hwnd, s] : surfaces_)
                    if (s.monitor == monitor && Visible(hwnd)) failed.push_back(hwnd);
                continue;
            }
            auto copy=[&](ID3D11Texture2D* frame)->bool{
                MONITORINFO mi{sizeof(MONITORINFO)};
                if (!GetMonitorInfoW(monitor, &mi)) return false;
                for (auto& [hwnd, s] : surfaces_) {
                    if (s.monitor != monitor || !Visible(hwnd)||!s.renderer) continue;
                    auto g=ClientGeometry(hwnd);
                    if(!g)return false;
                    if(s.renderer->Width()!=g->width||s.renderer->Height()!=g->height)
                        s.renderer->Resize(g->width,g->height);
                    s.renderer->UpdateBackdrop(frame,g->x-mi.rcMonitor.left,g->y-mi.rcMonitor.top);
                    if(!s.renderer->HasBackdrop())return false;
                    s.copiedGeometry=*g;s.dirty=true;
                }
                return true;
            };
            bool copied=true;
            if(mode_==BackdropMode::SharedOnly){
                if(shared_.Dispatch(monitor,copy)==BackdropTransfer::Fault)copied=false;
            }else captures_.Dispatch(monitor,[&](ID3D11Texture2D* frame){copied=copy(frame);});
            for(const auto& [pid,r]:demands_.Entries())if(r.active&&r.demand->Monitor()==monitor&&
                !captures_.SharedBackdropHealthy(monitor,r.demand->Generation()))RevokeSharedDemand(pid);
            if(!copied){
                for(auto& [hwnd,s]:surfaces_)if(s.monitor==monitor&&Visible(hwnd)){s.copiedGeometry.reset();failed.push_back(hwnd);}
                continue;
            }
            for (auto& [hwnd, s] : surfaces_) {
                if (s.monitor != monitor || !Visible(hwnd) || !s.renderer ||
                    !s.dirty || !s.renderer->HasBackdrop() || !s.renderer->Ready()) continue;
                auto g=ClientGeometry(hwnd);
                if(!g||!CurrentBackdrop(s.copiedGeometry,*g))continue;
                if(s.originalShape&&(!s.originalBitmap||s.originalBitmap->Width()!=s.renderer->Width()||s.originalBitmap->Height()!=s.renderer->Height()||
                    !s.originalShape->Valid(s.renderer->Width(),s.renderer->Height())||(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_LAYERED))){failed.push_back(hwnd);continue;}
                if(s.originalGamepad&&!s.originalGamepad->Valid(s.renderer->Width(),s.renderer->Height())){failed.push_back(hwnd);continue;}
                const auto params=s.originalGamepad?s.originalGamepad->Params(s.style,s.renderer->Width(),s.renderer->Height(),float(GetDpiForWindow(hwnd))):s.originalShape?s.originalShape->Params(s.style,s.renderer->Width(),s.renderer->Height(),float(GetDpiForWindow(hwnd))):MakeGlassParams(s.style, s.renderer->Width(),
                    s.renderer->Height(), float(GetDpiForWindow(hwnd)));
                bool presented=false;
                if(s.originalWheel&&s.originalWheel->progress>0){
                    if(!s.originalWheel->Valid(s.renderer->Width(),s.renderer->Height())){failed.push_back(hwnd);continue;}
                    presented=s.renderer->Present(std::vector<atrium::GlassParams>{s.originalWheel->Params(s.style,s.renderer->Width(),s.renderer->Height(),float(GetDpiForWindow(hwnd))),params},s.overlay,true);
                }else presented=s.renderer->Present(params,s.overlay,true);
                if(presented)s.dirty=false;else failed.push_back(hwnd);
            }
        }
        return failed;
    }
};
} // namespace touchtoys::render
