#include "render_loop.h"
#include "config_reader.h"
#include "startup_options.h"
#include "native_url.h"
#include "compatibility_edges.h"
#include "default_activation.h"
#include "packaged_activation.h"
#include "hybrid_activation.h"
#include "ball_shared_admission.h"
#include "ark_shared_admission.h"
#include "gamepad_shared_admission.h"
#include "core_control_client.h"
#include "manual_test_guard.h"
#include "supervisor_pending_exit.h"
#include "supervisor_lifecycle.h"
#include "supervisor_trust.h"
#include "supervised_feature_host.h"
#include "shutdown_evidence.h"
#include "panel_shutdown_gate.h"
#include "checked_subscription.h"
#include "tablet_job_thread.h"
#include "modal_lifecycle_wake.h"
#include "modal_cancellation.h"
#include "device_posture.h"
#include "release_storage.h"
#include "../input/foreground_monitor.h"
#include "../log.h"
#include <shlobj.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <commctrl.h>
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#include <mmdeviceapi.h>
#include "audio_watch.h"
#include "center_audio.h"
#include "settings_signal.h"
#include "../ipc/settings_v2.h"
#include "text.h"
#include "power_menu.h"
#include "media_source.h"
#include "center_controls.h"
#include "center_transition.h"
#include "relay_timer_set.h"
#include "center_system.h"
#include "ui_system_async.h"
#include "ui_center_events.h"
#include "presentation_lease.h"
#include "presentation_admission_policy.h"
#include "presentation_peer_privacy.h"
#include "ball_presentation_input.h"
#include "dial_presentation_input.h"
#include "pad_presentation_input.h"
#include "ark_presentation_input.h"
#include "gamepad_presentation_input.h"
#include "gamepad_edit_session.h"
#include "settings_recording_session.h"
#include "settings_tablet_scan.h"
#include "gamepad_window_registration.h"
#include "../render/external_capture_permit.h"
#include "center_layout.h"
#include "center_tools.h"
#include "media_artwork.h"
#include "launcher_grid.h"
#include "launcher_drag.h"
#include "launcher_shortcut.h"
#include "../ui/launcher_editor.h"
#include "../ui/native_settings_dialog.h"
#include "settings_editor.h"
#include "../ui/installed_apps_dialog.h"
#include "../win32_path.h"
#include "../input/stage_edge_session.h"
#include "../input/center_reveal.h"
#include "../input/relay_thread.h"
#include "../input/action_worker.h"
#include "../ui/ball_window.h"
#include "../ui/ark_window.h"
#include "../ui/touchpad_window.h"
#include "../ui/mouse_stick_window.h"
#include "../ui/dial_window.h"
#include "../ui/gamepad_window.h"
#include "../input/xbox_poller.h"
#include "../input/gameinput_source.h"
#include "../input/pen_tail.h"
#include "../input/tablet_hid.h"
#include "../input/tablet_volume_client.h"
#include "../ui/tablet_device_dialog.h"
#include "../ui/tablet_verify_dialog.h"
#include <tuple>
#include "../input/indicator_commands.h"
#include "../input/overview_dispatch.h"
#include "../input/taskbar_reveal.h"
#include "../ui/stage_window.h"
#include "../ui/overview_window.h"
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Devices.Radios.h>

namespace {
using namespace touchtoys::app;
constexpr wchar_t WindowClass[] = L"TouchToys.Native.ControlCenter";

constexpr UINT OpenPanelMessage = WM_APP + 2;

// The owner holds the mutex through window destruction. A concurrent launcher
// can take over if the owner exits or fails before publishing its window.
class ResidentInstance {
    winrt::handle mutex_{CreateMutexW(nullptr, FALSE, L"Local\\TouchToys.Native.Resident.v1")};
    bool owner_{};
public:
    ~ResidentInstance() {
        if (owner_) ReleaseMutex(mutex_.get());
    }

    bool TryAcquireExclusive(){
        if(!mutex_)return false;
        const auto wait=WaitForSingleObject(mutex_.get(),0);
        if(wait==WAIT_OBJECT_0){owner_=true;return true;}
        if(wait==WAIT_ABANDONED)ReleaseMutex(mutex_.get());
        return false;
    }
    bool AcquireOrOpen() {
        if (!mutex_) winrt::throw_last_error();
        const auto deadline = GetTickCount64() + 10000;
        DWORD waitMs = 0;
        while (GetTickCount64() < deadline) {
            DWORD wait = WaitForSingleObject(mutex_.get(), waitMs);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
                owner_ = true;
                return true;
            }
            if (wait != WAIT_TIMEOUT) winrt::throw_last_error();
            HWND panel = FindWindowW(WindowClass, nullptr);
            if (panel) {
                DWORD_PTR opened{};
                if (SendMessageTimeoutW(panel, OpenPanelMessage, 0, 0,
                    SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 500, &opened) && opened == 1) {
                    SetForegroundWindow(panel);
                    return false;
                }
            }
            waitMs = 50;
        }
        throw std::runtime_error("Resident activation timed out");
    }
};

std::filesystem::path LocalDirectory(){
    PWSTR local{};winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local));
    std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
    return std::filesystem::path(local);
}
std::filesystem::path SettingsPath(bool manualTest=false){
    const auto local=LocalDirectory();
    return manualTest?ManualTestSettingsPath(local):local/L"TouchAssistant"/L"settings.json";
}
std::optional<MaterialConfig> LoadSettings(bool manualTest=false) {
    try {
        return ReadMaterialConfig(SettingsPath(manualTest));
    } catch (...) {
        atrium::Log(L"Control center: settings unavailable; keeping last applied appearance.");
        return {};
    }
}

struct Panel {
    RenderLoop loop;
    static constexpr UINT SettingsChangedMessage=WM_APP+77;
    bool writerRequested{},standaloneNative{},manualTest{},productionDefault{},hybridUi{};
    HybridUiActivation hybridActivation;
    PendingHybridNavigation pendingHybridNavigation;
    NativeUrlMailbox urlMailbox;
    DevicePostureState devicePosture;
    ShutdownEvidence shutdownEvidence;
    PanelShutdownGate shutdownGate;
    ModalLifecycleWake modalLifecycleWake;
    uint64_t terminalStarted{};
    AsyncDrain centerDrain;
    AsyncCoverage asyncCoverage;
    touchtoys::ipc::UiRuntimeMailbox uiRuntime;
    UiCenterEvents uiCenterEvents;
    PresentationLeaseRegistry presentationLeases;
    BallPresentationInput ballPresentationInput;
    DialPresentationInput dialPresentationInput;
    static constexpr UINT_PTR PresentationTimerFirst=421,PresentationRestoreFirst=426,PresentationRestoreLast=430;
    WindowTimerSet<PresentationTimerFirst,PresentationRestoreLast,0x5c0000> presentationTimers;
    static constexpr UINT_PTR PresentationTimer(PresentationRole role) noexcept {
        return PresentationTimerFirst+static_cast<UINT_PTR>(role);
    }
    std::array<PresentationRestore,PresentationRoleCount> presentationRestore{};
    bool presentationSettingsPending{},presentationPrivacyFault{};
    PresentationRestore& Restore(PresentationRole role)noexcept{return presentationRestore[static_cast<size_t>(role)];}
    bool AnyPresentationRestoreBlocked()const noexcept{
        return std::any_of(presentationRestore.begin(),presentationRestore.end(),[](const auto& r){return r.Blocked();});
    }
    bool PresentationSuppressed(PresentationRole role)const noexcept{
        return PresentationHeld(role)||presentationRestore[static_cast<size_t>(role)].Blocked();
    }
    PresentationLease& Lease(PresentationRole role) noexcept {
        return *presentationLeases.Find(role);
    }
    bool PresentationHeld(PresentationRole role) const noexcept {
        const auto* lease=presentationLeases.Find(role);return lease&&lease->Held();
    }
    bool AnyPresentationHeld() const noexcept {
        for(size_t i=0;i<PresentationRoleCount;++i)
            if(PresentationHeld(static_cast<PresentationRole>(i)))return true;
        return false;
    }
    bool CheckPresentationPeerPrivacy()noexcept{
        PresentationPrivacyPeers peers{};
        bool any=false;
        for(size_t i=0;i<PresentationRoleCount;++i){
            const auto role=static_cast<PresentationRole>(i);
            const auto& lease=Lease(role);const auto identity=SharedIdentity(role);
            if(lease.SharedOnly()){peers[i]={lease.HeldOwnerPid(),identity.admitted,role};any=true;}
        }
        if(!any){
            if(!AnyPresentationRestoreBlocked())presentationPrivacyFault=false;
            return !presentationPrivacyFault;
        }
        if(presentationPrivacyFault)return false;
        if(PresentationPeerWindowsSafe(peers))return true;
        presentationPrivacyFault=true;
        RevokeAllPresentations();
        return false;
    }
    bool SharedInputScopeSafe(PresentationRole role)noexcept{
        if(!Lease(role).SharedOnly())return true;
        if(!SharedIdentity(role).admitted||!CheckPresentationPeerPrivacy())return false;
        const auto observed=loop.Host().ObserveSharedDemand(SharedIdentity(role).pid);
        return observed.live&&observed.published&&observed.generation==SharedIdentity(role).generation;
    }
    bool CanAcquirePresentation(PresentationRole role,DWORD pid,std::string_view body){
        if(settingsTabletScan.Active()||tabletScanFromSettings||tabletVerifyFromSettings||settingsRecording.Active()||gamepadEdit.Active()||!ValidPresentationRole(role)||!pid||presentationSettingsPending||AnyPresentationRestoreBlocked()||!Lease(role).Confirmed()||uiCenterEvents.Active())return false;
        if(body.empty())return presentationLeases.Confirmed()&&
            !std::any_of(roleShared.begin(),roleShared.end(),[](const auto& r){return r.pid!=0;})&&PresentationLease::GuardAdmission(role);
        const auto proof=touchtoys::ipc::DecodeSharedAcquire(body);
        if(!proof||!manualTest||!hybridUi||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()||
            loop.Host().ExternalCaptureOwner()||!presentationLeases.AllHeldShared()||SharedIdentity(role).pid)return false;
        PresentationPeers peers{};
        for(size_t i=0;i<PresentationRoleCount;++i){
            const auto r=static_cast<PresentationRole>(i);
            const auto& lease=Lease(r);const auto identity=SharedIdentity(r);
            const auto observation=loop.Host().ObserveSharedDemand(identity.pid);
            peers[i]={lease.Confirmed(),lease.SharedOnly(),observation.live&&PresentationInputActive(r),observation.published,
                lease.HeldOwnerPid(),lease.LiveOwnerPid(),identity.pid,observation.owner,identity.generation,observation.generation};
        }
        if(presentationPrivacyFault||!CanJoinSharedPresentation(role,pid,peers))return false;
        PresentationPrivacyPeers joining{};joining[static_cast<size_t>(role)]={pid,false,role};
        if(!PresentationPeerWindowsSafe(joining))return false;
        winrt::handle peer{OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid)};
        return peer&&VerifiedHybridBackdropProcess(peer.get())&&PresentationLease::VerifySharedGuard(peer.get(),pid,role,
            {proof->legacy,proof->mode,proof->role});
    }
    std::optional<GUID> AcquirePresentation(HWND owner,DWORD pid,PresentationRole role,std::string_view body) {
        if(!CanAcquirePresentation(role,pid,body))return {};
        if(body.empty())return presentationLeases.AcquireExclusive(role,owner,pid);
        const auto proof=touchtoys::ipc::DecodeSharedAcquire(body);
        if(!proof)return {};
        winrt::handle peer{OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid)};
        if(!peer||!VerifiedHybridBackdropProcess(peer.get()))return {};
        auto token=presentationLeases.AcquireVerifiedShared(role,owner,pid,peer.get(),{proof->legacy,proof->mode,proof->role});
        if(token){
            if(!CheckPresentationPeerPrivacy()){RevokePresentation(role);return {};}
        }
        return token;
    }
    PadPresentationInput padPresentationInput;
    ArkPresentationInput arkPresentationInput;
    GamepadPresentationInput gamepadPresentationInput;
    GamepadEditSession gamepadEdit;
    SettingsRecordingSession settingsRecording;
    SettingsTabletScan settingsTabletScan;
    bool tabletScanFromSettings{},tabletVerifyFromSettings{};
    GamepadWindowRegistration gamepadWindowRegistration;
    std::vector<GamepadExpectedNode> gamepadExpectedWindows;
    touchtoys::render::ExternalCapturePermit ballGlassPermit;
    uint32_t gamepadGlassGeneration{},sharedBackdropGeneration{},gamepadSharedInputGeneration{};
    touchtoys::ipc::SharedAttempts sharedAttempts{};
    struct RoleSharedIdentity {DWORD pid{};uint32_t generation{};bool admitted{};};
    std::array<RoleSharedIdentity,PresentationRoleCount> roleShared{};
    RoleSharedIdentity& SharedIdentity(PresentationRole role)noexcept{return roleShared[static_cast<size_t>(role)];}
    bool ReleaseRoleShared(PresentationRole role,DWORD pid)noexcept{
        auto& identity=SharedIdentity(role);
        if(identity.pid&&identity.pid!=pid)return false;
        if(!loop.Host().ObserveSharedDemandExit(pid))return false;
        identity={};return true;
    }
    // Called only after the exact retained presentation process has exited.
    // Both ordinary exit notification and terminal shutdown retire the same
    // shared demand / exclusive capture reservation and permit.
    bool ReleaseExitedPresentationGraphics(PresentationRole role,DWORD pid)noexcept{
        if(!pid)return false;
        const bool sharedReleased=ReleaseRoleShared(role,pid);
        const auto externalOwner=loop.Host().ExternalCaptureOwner();
        const bool exclusiveReleased=externalOwner!=pid||loop.Host().ReleaseExternalCapture(pid,true);
        const bool permitReleased=externalOwner!=pid||ballGlassPermit.Revoke();
        return sharedReleased&&exclusiveReleased&&permitReleased;
    }
    std::optional<touchtoys::ipc::UiRuntimeReply> ObserveRoleShared(PresentationRole role,DWORD expectedPid=0){
        const auto identity=SharedIdentity(role);
        const auto held=Lease(role).HeldOwnerPid();
        if(expectedPid&&((held&&held!=expectedPid)||(identity.pid&&identity.pid!=expectedPid)))return {};
        if(identity.pid&&held&&held!=identity.pid)return {};
        const auto observed=loop.Host().ObserveSharedDemand(identity.pid);
        if(observed.owner&&(observed.owner!=identity.pid||observed.generation!=identity.generation))return {};
        // Never claim empty while the exact role reservation is still held
        // after a failed begin/exit. The observer must see quarantine.
        if(identity.pid&&!observed.owner)
            return touchtoys::ipc::SharedBackdropObservationReply(identity.pid,identity.generation,false,false,false);
        const bool live=observed.live&&observed.owner==Lease(role).LiveOwnerPid()&&PresentationInputActive(role)&&
            (role!=PresentationRole::Gamepad||(!gamepadPresentationInput.ReleaseTicket()&&
            loop.Host().SharedLayoutOwner(observed.owner)==gamepadPresentationInput.Generation()))&&!loop.Host().ExternalCaptureOwner();
        return touchtoys::ipc::SharedBackdropObservationReply(observed.owner,observed.generation,live,observed.published,observed.localCapture);
    }
    void RevokePresentation(PresentationRole role){
        auto& lease=Lease(role);
        const auto pid=lease.HeldOwnerPid();
        if(pid)loop.Host().RevokeSharedDemand(pid);
        if(pid&&loop.Host().ExternalCaptureOwner()==pid&&!ballGlassPermit.Revoke())
            shutdownEvidence.Record(ShutdownPart::Graphics,false);
        switch(role){
        case PresentationRole::Ball:ballPresentationInput.Stop();break;
        case PresentationRole::Dial:dialPresentationInput.Stop();break;
        case PresentationRole::Pad:padPresentationInput.Stop();break;
        case PresentationRole::Ark:arkPresentationInput.Stop();break;
        case PresentationRole::Gamepad:
            gamepadPresentationInput.Stop();gamepadWindowRegistration.Clear();gamepadExpectedWindows.clear();
            gamepadGlassGeneration=0;gamepadSharedInputGeneration=0;break;
        default:return;
        }
        if(!presentationTimers.Stop(PresentationTimer(role)))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(!lease.Revoke())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    }
    void RevokeAllPresentations(){
        for(size_t i=0;i<PresentationRoleCount;++i)RevokePresentation(static_cast<PresentationRole>(i));
        if(!ballGlassPermit.Revoke())shutdownEvidence.Record(ShutdownPart::Graphics,false);
    }
    void FinishPresentationRestore(HWND hwnd,PresentationRole role){
        const auto timer=PresentationRestoreFirst+static_cast<UINT_PTR>(role);
        auto& restore=Restore(role);
        if(!presentationTimers.Stop(timer)){restore.Fail();shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;}
        if(!restore.Waiting())return;
        const bool leaseClear=Lease(role).Confirmed()&&!SharedIdentity(role).pid;
        const bool otherSafe=shutdownGate.Open()&&(restore.shared?presentationLeases.AllHeldShared():presentationLeases.Confirmed());
        const bool guardAbsent=!(restore.shared?PresentationLease::RoleRestartBlocked(role):PresentationLease::AnyRestartBlocked());
        const auto now=GetTickCount64();
        if(!restore.Ready(leaseClear,otherSafe,guardAbsent,now)){
            if(!restore.Waiting()||!presentationTimers.Arm(hwnd,timer,static_cast<UINT>(std::min<uint64_t>(100,restore.deadline-now)))){
                restore.Fail();shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            }
            return;
        }
        if(role==PresentationRole::Gamepad&&nativeGamepad&&nativeGamepad->PresentationSuspended()){
            const bool safe=OverlayDisplayAllowed()&&!IsWindowVisible(hwnd)&&!stage.IsOpen()&&!overview.IsOpen();
            nativeGamepad->ResumePresentation(true,safe);
        }
        if(!AnyPresentationHeld()&&!AnyPresentationRestoreBlocked())presentationPrivacyFault=false;
        // A fresh, explicit navigation request may continue only after every
        // role and capture lease has been confirmed released. No new timer.
        if(auto target=pendingHybridNavigation.Take(GetTickCount64(),
            !AnyPresentationHeld()&&!AnyPresentationRestoreBlocked()&&presentationLeases.Confirmed()&&!loop.Host().ExternalCaptureOwner(),
            shutdownGate.Open()&&hybridUi&&OverlayLayoutOnly()&&!presentationSettingsPending)){
            OpenHybridUi(hwnd,*target);
        }
        SyncBall(hwnd);
        if(presentationSettingsPending&&!AnyPresentationHeld()&&!AnyPresentationRestoreBlocked()){
            if(!PostMessageW(hwnd,SettingsChangedMessage,0,0))reloadBlocked=true;
        }
    }
    bool PresentationInputActive(PresentationRole role)const noexcept {
        switch(role){
        case PresentationRole::Ball:return ballPresentationInput.Active();
        case PresentationRole::Dial:return dialPresentationInput.Active();
        case PresentationRole::Pad:return padPresentationInput.Active();
        case PresentationRole::Ark:return arkPresentationInput.Active();
        case PresentationRole::Gamepad:return gamepadPresentationInput.Active();
        default:return false;
        }
    }
    void SchedulePresentation(HWND hwnd,PresentationRole role){
        const auto timer=PresentationTimer(role);
        if(!presentationTimers.Stop(timer)){RevokePresentation(role);return;}
        if(auto deadline=role==PresentationRole::Gamepad?gamepadPresentationInput.Deadline():role==PresentationRole::Ark?arkPresentationInput.Deadline():role==PresentationRole::Pad?padPresentationInput.Deadline():role==PresentationRole::Dial?dialPresentationInput.Deadline(GetTickCount64()):ballPresentationInput.Deadline()){
            auto now=GetTickCount64();
            if(!presentationTimers.Arm(hwnd,timer,UINT(std::clamp<uint64_t>(*deadline>now?*deadline-now:1,1,3000))))
                RevokePresentation(role);
        }
    }
    void TickPresentation(HWND hwnd,PresentationRole role){
        auto& lease=Lease(role);
        if(!OverlayLayoutOnly()||!lease.Held()||lease.Revoked()||(lease.SharedOnly()&&!CheckPresentationPeerPrivacy())){RevokePresentation(role);return;}
        const auto now=GetTickCount64();
        switch(role){
        case PresentationRole::Gamepad:gamepadPresentationInput.Tick(now);break;
        case PresentationRole::Ark:arkPresentationInput.Tick(now);break;
        case PresentationRole::Pad:padPresentationInput.Tick(now);break;
        case PresentationRole::Dial:dialPresentationInput.Tick(now);break;
        case PresentationRole::Ball:ballPresentationInput.Tick(now);break;
        default:return;
        }
        SchedulePresentation(hwnd,role);
        if(!PresentationInputActive(role)||!lease.SignalChanged())RevokePresentation(role);
    }
    WaitableJobThread uiBrightnessWorker;
    std::shared_ptr<touchtoys::app::UiSystemRequest> uiMediaQuery;
    std::shared_ptr<UiMediaLease> uiMediaLease=std::make_shared<UiMediaLease>();
    WindowTimerSet<420,420,0x5b0000> uiMediaTimer;
    uint64_t ClearUiMedia(){
        auto generation=uiMediaLease->Clear();
        if(!uiMediaTimer.Stop(420))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        return generation;
    }
    std::unique_ptr<touchtoys::ipc::SettingsServer> settingsWriter;
    std::optional<uint8_t> HandleUiRuntime(HWND hwnd,touchtoys::ipc::UiRuntimeOp op){
        using touchtoys::ipc::UiRuntimeOp;
        PanelShutdownGate::Operation operation(shutdownGate);
        // Manual acceptance only. Never enable a preview via IPC when an
        // input relay exists, or turn a settings HWND into an input target.
        const auto unavailable=touchtoys::ipc::IsAudioOp(op)?uint8_t(255):uint8_t(0);
        if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||
           nativeSettingsOpen||launcherMenuOpen)return unavailable;
        if(IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen())return unavailable;
        if(touchtoys::ipc::IsAudioOp(op)){
            using namespace touchtoys::app;
            auto action=CenterAudioAction::Read;int value=0;
            if(op==UiRuntimeOp::Mute||op==UiRuntimeOp::Unmute){action=CenterAudioAction::SetMute;value=op==UiRuntimeOp::Mute;}
            else if(uint32_t(op)>=100){action=CenterAudioAction::SetLevel;value=int(uint32_t(op)-100);}
            auto state=CenterAudio(action,value,[&]{return operation&&OverlayLayoutOnly()&&!IsWindowVisible(hwnd)&&!stage.IsOpen()&&!overview.IsOpen();});
            if(!state)return uint8_t(255);
            return uint8_t(state->level|(state->muted?128:0));
        }
        if(op==UiRuntimeOp::QuerySystemSwitches){
            return uint8_t(unsigned(ReadEnergySaver())|(unsigned(ReadRotation())<<4));
        }
        if(touchtoys::ipc::IsOverlayWriteOp(uint32_t(op))){
            if(AnyPresentationHeld()){RevokeAllPresentations();return uint8_t(0);}
            switch(touchtoys::ipc::OverlayComponent(op)){
            case 0:return uint8_t(nativeBall?1:0);
            case 1:return uint8_t(nativeArk&&nativeArk->GlobalProfile()?1:0);
            case 2:return uint8_t(nativePad?1:0);
            case 3:return uint8_t(nativeGamepad?1:0);
            default:return {};
            }
        }
        if(op==UiRuntimeOp::QueryOverlays){
            uint8_t state=0;
            auto add=[&](const auto& overlay,unsigned bit){
                if(overlay){state|=uint8_t(1u<<bit);if(overlay->RequestedVisible())state|=uint8_t(1u<<(bit+4));}
            };
            add(nativeBall,0);if(nativeArk&&nativeArk->GlobalProfile())add(nativeArk,1);add(nativePad,2);add(nativeGamepad,3);
            return state;
        }
        if(!nativeDial)return uint8_t(0);
        if(op!=UiRuntimeOp::QueryDial){
            if(AnyPresentationHeld()){RevokeAllPresentations();return uint8_t(0);}
            const bool desired=op==UiRuntimeOp::ShowDial;
            POINT point{};if(!GetCursorPos(&point))return {};
            if(nativeDial->RequestedVisible()!=desired)nativeDial->Toggle(point);
            if(nativeDial->RequestedVisible()!=desired)return {};
        }
        return uint8_t(1|(nativeDial->Displayed()?2:0));
    }
    bool StopSettingsRecording(){
        if(settingsRecording.Stop())return true;
        shutdownEvidence.Record(ShutdownPart::AsyncWork,false);reloadBlocked=true;return false;
    }
    bool GamepadEditSafe(HWND hwnd){
        return manualTest&&hybridUi&&settingsWriter&&OverlayLayoutOnly()&&
            !nativeSettingsOpen&&!launcherMenuOpen&&!IsWindowVisible(hwnd)&&!stage.IsOpen()&&!overview.IsOpen()&&
            !AnyPresentationHeld()&&!AnyPresentationRestoreBlocked()&&uiCenterEvents.Confirmed()&&
            !loop.Host().ExternalCaptureOwner()&&settingsWriter->Epoch()==overlayEpoch;
    }
    bool CancelGamepadEditor(bool suppress=false){
        const bool watcherReleased=gamepadEdit.Cancel();
        const bool windowReleased=!nativeGamepad||
            ((!nativeGamepad->ScopedEditing()||nativeGamepad->EndScopedEdit(false,suppress))&&nativeGamepad->EditReleaseHealthy());
        if(!watcherReleased||!windowReleased){shutdownEvidence.Record(ShutdownPart::AsyncWork,false);reloadBlocked=true;}
        return watcherReleased&&windowReleased;
    }
    bool StopSettingsTabletScan(){
        if(tabletScanFromSettings&&tabletScan)tabletScan->cancel=true;
        if(tabletVerifyFromSettings&&tabletVerify)tabletVerify->Cancel(touchtoys::input::TabletVerifyFailure::Unsafe);
        if(settingsTabletScan.Stop())return true;
        shutdownEvidence.Record(ShutdownPart::AsyncWork,false);reloadBlocked=true;return false;
    }
    bool SettingsTabletScanSafe(HWND hwnd,bool verifying=false){
        return GamepadEditSafe(hwnd)&&!gamepadEdit.Active()&&!settingsRecording.Active()&&!tabletObserver&&
            !tabletLease&&!stageEdges&&!reloadBlocked&&!reloadPrompt&&(!tabletVerify||(verifying&&tabletVerifyFromSettings))&&!tabletVerifyPrompt&&!tabletScanPrompt;
    }
    void DispatchUiRuntime(HWND hwnd,const std::shared_ptr<touchtoys::app::UiSystemRequest>& request){
        using namespace touchtoys::ipc;
        if(request->op==UiRuntimeOp::SetTabletVolumeMode){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!request->Live()||!SettingsTabletScanSafe(hwnd)||settingsTabletScan.Active()||
                tabletScan||tabletScanFromSettings||tabletVerifyFromSettings||request->body.size()!=1||
                uint8_t(request->body[0])>=3){request->Finish({});return;}
            const auto pid=request->clientPid;
            winrt::handle peer{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
            if(!peer||!pid||pid==GetCurrentProcessId()||GetProcessId(peer.get())!=pid||
                !VerifiedHybridBackdropProcess(peer.get())){request->Finish({});return;}
            auto edit=std::make_shared<TabletModeCommit>();
            edit->revision=request->token;edit->epoch=overlayEpoch;edit->mode=uint8_t(request->body[0]);
            edit->process=std::move(peer);edit->window=ExactSettingsWindow(pid);edit->pid=pid;
            if(!edit->Live()||!request->Live()){request->Finish({});return;}
            UiRuntimeReply reply(1);reply.tabletMode=std::move(edit);request->FinishDetailed(std::move(reply));return;
        }
        if(request->op==UiRuntimeOp::BeginTabletVerification||request->op==UiRuntimeOp::ReadTabletVerification||request->op==UiRuntimeOp::EndTabletVerification){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!request->Live()){request->Finish({});return;}
            const auto pid=request->clientPid;
            if(request->op==UiRuntimeOp::EndTabletVerification){
                const bool ended=(!settingsTabletScan.Active()||settingsTabletScan.Verification())&&settingsTabletScan.CanEnd(pid,request->token)&&StopSettingsTabletScan();
                request->Finish(ended?std::optional<uint8_t>(uint8_t(1)):std::nullopt);return;
            }
            if(!SettingsTabletScanSafe(hwnd,true)||tabletScan||tabletScanFromSettings){request->Finish({});return;}
            if(request->op==UiRuntimeOp::BeginTabletVerification){
                if(tabletVerify||settingsTabletScan.Active()||tabletVerifyFromSettings){request->Finish({});return;}
                auto config=LoadSettings(manualTest);
                if(!config||config->tabletButtons.path.empty()){request->Finish({});return;}
                auto reply=settingsTabletScan.Begin(hwnd,pid,request->token,overlayEpoch,true);
                if(!reply||!relayTimers.Arm(hwnd,TabletScanTimer,100)){StopSettingsTabletScan();request->Finish({});return;}
                auto job=std::make_shared<touchtoys::ui::TabletVerifyJob>();
                tabletVerify=job;tabletVerifyFromSettings=true;asyncCoverage.Attempt(AsyncProducer::TabletJob);
                if(!tabletJobThread.Start([job,path=std::move(config->tabletButtons.path)]() mutable noexcept{job->Run(std::move(path));})){
                    tabletVerify.reset();tabletVerifyFromSettings=false;
                    if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
                    StopSettingsTabletScan();request->Finish({});return;
                }
                if(!settingsTabletScan.PublishVerification(job->session->Progress(),0,overlayEpoch)||!request->Live()){
                    StopSettingsTabletScan();request->Finish({});return;
                }
                request->FinishDetailed(std::move(reply));return;
            }
            request->FinishDetailed(settingsTabletScan.ReadVerification(pid,request->token,overlayEpoch));return;
        }
        if(request->op==UiRuntimeOp::BeginTabletScan||request->op==UiRuntimeOp::ReadTabletScan||request->op==UiRuntimeOp::EndTabletScan||request->op==UiRuntimeOp::CommitTabletSelection){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!request->Live()){request->Finish({});return;}
            const auto pid=request->clientPid;
            if(request->op==UiRuntimeOp::EndTabletScan){
                const bool ended=!settingsTabletScan.Verification()&&settingsTabletScan.CanEnd(pid,request->token)&&StopSettingsTabletScan();
                request->Finish(ended?std::optional<uint8_t>(uint8_t(1)):std::nullopt);return;
            }
            if(!SettingsTabletScanSafe(hwnd)){request->Finish({});return;}
            if(request->op==UiRuntimeOp::BeginTabletScan){
                if(tabletScan||settingsTabletScan.Active()){request->Finish({});return;}
                auto reply=settingsTabletScan.Begin(hwnd,pid,request->token,overlayEpoch);
                if(!reply||!relayTimers.Arm(hwnd,TabletScanTimer,100)){StopSettingsTabletScan();request->Finish({});return;}
                auto job=std::make_shared<touchtoys::input::TabletScanJob>();
                tabletScan=job;tabletScanFromSettings=true;tabletScanStarted=GetTickCount64();
                asyncCoverage.Attempt(AsyncProducer::TabletJob);
                if(!tabletJobThread.Start([job]()noexcept{job->Run();})){
                    tabletScan.reset();tabletScanFromSettings=false;
                    if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
                    StopSettingsTabletScan();request->Finish({});return;
                }
                if(!request->Live()){StopSettingsTabletScan();request->Finish({});return;}
                request->FinishDetailed(std::move(reply));return;
            }
            if(request->op==UiRuntimeOp::CommitTabletSelection){
                if(tabletScan||request->body.size()!=8){request->Finish({});return;}
                uint32_t readerIndex{},volumeIndex{};std::memcpy(&readerIndex,request->body.data(),4);std::memcpy(&volumeIndex,request->body.data()+4,4);
                auto selected=settingsTabletScan.TakeSelection(pid,request->token,overlayEpoch,readerIndex,volumeIndex);
                if(!selected||!request->Live()){if(!settingsTabletScan.Active()&&!settingsTabletScan.Confirmed())StopSettingsTabletScan();request->Finish({});return;}
                UiRuntimeReply reply(1);reply.tabletSelection=std::move(selected);request->FinishDetailed(std::move(reply));return;
            }
            request->FinishDetailed(settingsTabletScan.Read(pid,request->token,overlayEpoch));return;
        }
        if(request->op==UiRuntimeOp::BeginPhysicalRecording||request->op==UiRuntimeOp::TakePhysicalRecording||request->op==UiRuntimeOp::EndPhysicalRecording){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!request->Live()){request->Finish({});return;}
            const auto pid=request->clientPid;
            if(request->op==UiRuntimeOp::EndPhysicalRecording){
                const bool ended=settingsRecording.End(pid,request->token);
                if(!settingsRecording.Active()&&!settingsRecording.Confirmed())StopSettingsRecording();
                request->Finish(ended?std::optional<uint8_t>(uint8_t(1)):std::nullopt);return;
            }
            if(settingsTabletScan.Active()||tabletScanFromSettings||tabletVerifyFromSettings||!GamepadEditSafe(hwnd)||gamepadEdit.Active()||gameInput.Active()){
                if(settingsRecording.Active())StopSettingsRecording();
                request->Finish({});return;
            }
            if(request->op==UiRuntimeOp::BeginPhysicalRecording){
                if(request->body.size()!=1){request->Finish({});return;}
                auto reply=settingsRecording.Start(hwnd,pid,static_cast<touchtoys::input::RecordingKind>(uint8_t(request->body[0])));
                if(!request->Live()){StopSettingsRecording();request->Finish({});return;}
                request->FinishDetailed(std::move(reply));return;
            }
            auto reply=settingsRecording.Take(pid,request->token);
            if(!settingsRecording.Active()&&!settingsRecording.Confirmed())StopSettingsRecording();
            request->FinishDetailed(std::move(reply));return;
        }
        if(request->op==UiRuntimeOp::BeginGamepadEdit||request->op==UiRuntimeOp::CommitGamepadEdit||request->op==UiRuntimeOp::CancelGamepadEdit){
            PanelShutdownGate::Operation operation(shutdownGate);
            const auto pid=request->clientPid;
            if(!operation||!request->Live()){request->Finish({});return;}
            if(request->op==UiRuntimeOp::CancelGamepadEdit){
                const bool matched=InlineIsEqualGUID(request->token,GUID{})?gamepadEdit.MatchesOwner(pid):gamepadEdit.Matches(pid,request->token);
                request->Finish(matched&&CancelGamepadEditor()?std::optional<uint8_t>(uint8_t(1)):std::nullopt);return;
            }
            if(settingsTabletScan.Active()||tabletScanFromSettings||tabletVerifyFromSettings||settingsRecording.Active()||!GamepadEditSafe(hwnd)||!nativeGamepad){request->Finish({});return;}
            if(request->op==UiRuntimeOp::BeginGamepadEdit){
                if(gamepadEdit.Active()||request->body.size()!=4||!nativeGamepad->PresentationIdle()){request->Finish({});return;}
                uint32_t layout{};std::memcpy(&layout,request->body.data(),4);
                auto token=gamepadEdit.Begin(pid,request->token,overlayEpoch,layout);
                if(!token||!gamepadEdit.ArmExit(hwnd)){CancelGamepadEditor();request->Finish({});return;}
                const auto stageGeometry=[this](size_t layout,std::wstring_view target,const wchar_t* kind,size_t slot,POINT pos,double w,double h,RECT work){
                    using namespace winrt::Windows::Data::Json;
                    auto e=OverlayEdit(L"GamepadGeometry");SetNumber(e,L"Layout",double(layout));EditTarget(e,target);
                    e.SetNamedValue(L"Kind",JsonValue::CreateStringValue(kind));SetNumber(e,L"Index",double(slot));EditPosition(e,pos);
                    SetNumber(e,L"Width",w);SetNumber(e,L"Height",h);SetNumber(e,L"WorkLeft",work.left);SetNumber(e,L"WorkTop",work.top);
                    SetNumber(e,L"WorkWidth",double(work.right)-work.left);SetNumber(e,L"WorkHeight",double(work.bottom)-work.top);
                    return gamepadEdit.Stage(winrt::to_string(e.Stringify()),overlayEpoch);
                };
                if(!nativeGamepad->BeginScopedEdit(layout,stageGeometry,[this,hwnd]{return GamepadEditSafe(hwnd)&&gamepadEdit.Current(overlayEpoch);})||!request->Live()){
                    CancelGamepadEditor();request->Finish({});return;
                }
                UiRuntimeReply reply(1);reply.token=*token;request->FinishDetailed(std::move(reply));return;
            }
            if(!gamepadEdit.Matches(pid,request->token)||!nativeGamepad->ScopedEditing()||
                !gamepadEdit.Current(overlayEpoch)||!nativeGamepad->EndScopedEdit(true)){
                if(gamepadEdit.Active()&&!nativeGamepad->ScopedEditing())CancelGamepadEditor();
                request->Finish({});return;
            }
            auto draft=gamepadEdit.Take(pid,request->token,overlayEpoch,true);
            if(!draft||!request->Live()){CancelGamepadEditor();request->Finish({});return;}
            UiRuntimeReply reply(1);reply.gamepadEdit=std::make_shared<const GamepadEditCommit>(std::move(*draft));
            request->FinishDetailed(std::move(reply));return;
        }
        if(request->op==UiRuntimeOp::QueryTabletRuntime){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!settingsWriter||!request->Live()){
                request->Finish({});return;
            }
            using Reader=touchtoys::ipc::TabletReaderRuntime;
            using Lease=touchtoys::ipc::TabletLeaseRuntime;
            using State=touchtoys::input::TabletClientState;
            const uint32_t error=tabletObserver?tabletObserver->Error():0;
            const bool requested=tabletRequested||bool(tabletObserver);
            const auto reader=tabletObserver?(error?Reader::Error:tabletObserver->Connected()?Reader::Connected:Reader::Disconnected):
                requested?Reader::NotStarted:Reader::NotRequested;
            Lease lease=Lease::Idle;
            if(tabletLease){
                switch(tabletLease->State()){
                    case State::Idle:break;
                    case State::Starting:lease=Lease::Starting;break;
                    case State::Ready:lease=Lease::Ready;break;
                    case State::Blocked:lease=Lease::Blocked;break;
                    case State::Stopping:lease=Lease::Stopping;break;
                    case State::Restored:lease=Lease::Restored;break;
                    case State::Failed:lease=Lease::Failed;break;
                    case State::RestoreUnknown:lease=Lease::RestoreUnknown;break;
                }
            }
            if(tabletLeaseNotice)lease=Lease::RestoreUnknown;
            const uint8_t flags=uint8_t((requested?1:0)|
                ((tabletScan||tabletScanPrompt||tabletVerify||tabletVerifyPrompt)?2:0)|
                ((tabletObserver&&tabletObserver->AudioFailed())?4:0)|
                ((relayThread&&relayThread->Status()==touchtoys::input::RelayThreadStatus::Running&&!relayActionsCancelled)?8:0)|
                (reloadBlocked?16:0));
            request->FinishDetailed(touchtoys::ipc::TabletRuntimeReply(reader,lease,flags,error));return;
        }
        if(request->op==UiRuntimeOp::QuerySettingsRuntime){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!settingsWriter||!request->Live()){
                request->Finish({});return;
            }
            // Report effective native operating mode, not the UI process token
            // or a saved permission preference. This query never admits input.
            const bool display=OverlayDisplayAllowed();
            const auto mode=OverlayLayoutOnly()?uint8_t(1):
                display&&relayThread&&relayThread->Status()==touchtoys::input::RelayThreadStatus::Running?uint8_t(2):uint8_t(3);
            request->Finish(mode);return;
        }
        if(request->op==UiRuntimeOp::AcquireSharedBackdrop){
            PanelShutdownGate::Operation operation(shutdownGate);
            const auto token=request->token;const DWORD pid=request->clientPid;
            const auto matched=presentationLeases.MatchRole(token,pid);if(!matched){request->Finish(uint8_t(0));return;}
            const auto component=*matched;
            using Stage=touchtoys::ipc::SharedAttemptStage;
            auto& attempt=sharedAttempts[static_cast<size_t>(component)];
            attempt={pid,Stage::Entered};
            auto mark=[&](Stage stage){attempt.stage=stage;};
            if(SharedIdentity(component).pid){request->Finish(uint8_t(0));return;}
            const auto role=component==PresentationRole::Dial?SingleSharedRole::Dial:component==PresentationRole::Pad?SingleSharedRole::Pad:SingleSharedRole::Ball;
            const bool ark=component==PresentationRole::Ark;
            const bool gamepad=component==PresentationRole::Gamepad;
            auto live=[this,hwnd,token,pid,role,ark,gamepad,component]{
                return manualTest&&hybridUi&&settingsWriter&&OverlayLayoutOnly()&&relayDesktop.CanInteract()&&
                    !nativeSettingsOpen&&!launcherMenuOpen&&!IsWindowVisible(hwnd)&&!stage.IsOpen()&&!overview.IsOpen()&&
                    ((gamepad&&component==PresentationRole::Gamepad&&nativeGamepad&&nativeGamepad->PresentationValid()&&!nativeGamepad->PresentationDisplayed()&&gamepadPresentationInput.Active()&&gamepadPreviewGlass)||
                     (ark&&component==PresentationRole::Ark&&nativeArk&&nativeArk->GlobalProfile()&&nativeArk->PresentationHidden()&&arkPresentationInput.Active()&&arkPreviewGlass)||
                     (!ark&&!gamepad&&role==SingleSharedRole::Ball&&component==PresentationRole::Ball&&nativeBall&&!nativeBall->Visible()&&ballPresentationInput.Active()&&ballPreviewGlass)||
                     (role==SingleSharedRole::Dial&&component==PresentationRole::Dial&&nativeDial&&!nativeDial->Displayed()&&dialPresentationInput.Active()&&dialPreviewGlass)||
                     (role==SingleSharedRole::Pad&&component==PresentationRole::Pad&&nativePad&&!nativePad->Displayed()&&padPresentationInput.Active()&&padPreviewGlass))&&Lease(component).Matches(token,pid)&&
                    !loop.Host().ExternalCaptureOwner();
            };
            mark(Stage::LeaseOrMaterial);
            if(!operation||!request->Live()||!live()||sharedBackdropGeneration==UINT32_MAX||(gamepad&&gamepadPresentationInput.ReleaseTicket())){request->Finish(uint8_t(0));return;}
            try{
                mark(Stage::Package);
                auto process=Lease(component).BackdropProcess(token,pid);
                if(!VerifiedHybridBackdropProcess(process.get())){request->Finish(uint8_t(0));return;}
                mark(Stage::NodeCount);
                const auto count=ark?nativeArk->PresentationConfig().bubbles.size():0;
                if(count>128){request->Finish(uint8_t(0));return;}
                const auto bubbles=unsigned(count);
                using touchtoys::render::SharedDemandNode;
                std::optional<std::vector<SharedDemandNode>> nodes;
                POINT anchor{};HMONITOR monitor{};
                const auto layout=gamepad?gamepadPresentationInput.Generation():0;
                std::optional<std::vector<GamepadHostNode>> full;
                mark(Stage::NodeInventory);
                if(gamepad){
                    full=gamepadWindowRegistration.SharedNodes(pid,layout,true,EnumerateGamepadHostNodes);
                    if(!full){request->Finish(uint8_t(0));return;}
                    const auto first=std::find_if(full->begin(),full->end(),[](auto n){return n.role!=GamepadNodeRole::Shield;});
                    if(first==full->end()){request->Finish(uint8_t(0));return;}
                    monitor=MonitorFromWindow(first->hwnd,MONITOR_DEFAULTTONULL);
                }else{
                    nodes=ark?EnumerateArkSharedNodes(pid,bubbles):EnumerateSingleSharedNodes(pid,role);
                    anchor=ark?nativeArk->PresentationPosition():role==SingleSharedRole::Dial?nativeDial->PresentationCenter():role==SingleSharedRole::Pad?nativePad->PresentationPosition():nativeBall->PresentationCenter();
                    monitor=MonitorFromPoint(anchor,MONITOR_DEFAULTTONULL);
                }
                mark(Stage::Monitor);
                MONITORINFO mi{sizeof(mi)};
                if(!monitor||!GetMonitorInfoW(monitor,&mi)){request->Finish(uint8_t(0));return;}
                touchtoys::render::SharedDemandMonitor scope{monitor,mi.rcMonitor};
                if(gamepad){
                    auto inventory=BuildGamepadSharedInventory(pid,*full,scope,true);
                    if(!inventory){request->Finish(uint8_t(0));return;}
                    nodes=std::move(inventory->demand);
                }else{
                    mark(Stage::NodeInventory);
                    if(!nodes||nodes->empty()){request->Finish(uint8_t(0));return;}
                    mark(Stage::Geometry);
                    if(ark?!ArkSharedInitialInventory(pid,*nodes,anchor,scope):!SingleSharedInitialGeometry(nodes->front().hwnd,anchor,scope,role)){
                        request->Finish(uint8_t(0));return;
                    }
                    mark(Stage::Exclusion);
                    if(!ark&&!touchtoys::render::DemandWindowExcluded(pid,nodes->front(),scope,true)){request->Finish(uint8_t(0));return;}
                }
                mark(Stage::Delivery);
                const auto generation=++sharedBackdropGeneration;
                auto delivery=std::make_shared<touchtoys::render::SharedBackdropDelivery>();
                if(!delivery->Begin(process.get(),pid,generation)){request->Finish(uint8_t(0));return;}
                auto demand=std::make_unique<touchtoys::render::SharedBackdropDemand>(pid,generation,scope,std::move(*nodes),
                    [this,pid,role,ark,bubbles,gamepad,scope]()->std::optional<std::vector<SharedDemandNode>>{
                        if(!gamepad)return ark?EnumerateArkSharedNodes(pid,bubbles):EnumerateSingleSharedNodes(pid,role);
                        auto full=gamepadWindowRegistration.SharedNodes(pid,gamepadPresentationInput.Generation(),false,EnumerateGamepadHostNodes);
                        auto inventory=full?BuildGamepadSharedInventory(pid,*full,scope,false):std::nullopt;
                        if(!inventory)return {};
                        return std::move(inventory->demand);
                    },live,delivery,layout);
                SharedIdentity(component)={pid,generation};
                touchtoys::render::RenderHost::SharedBeginStage detail{};
                auto offer=loop.Host().BeginSharedDemand(std::move(demand),&detail);
                static_assert(uint8_t(Stage::OfferReady)-uint8_t(Stage::HostState)==uint8_t(touchtoys::render::RenderHost::SharedBeginStage::Ready)-1);
                if(detail!=touchtoys::render::RenderHost::SharedBeginStage::None)mark(Stage(uint8_t(Stage::HostState)+uint8_t(detail)-1));
                if(!offer){RevokePresentation(component);request->Finish(uint8_t(0));return;}
                const auto& desc=offer->descriptor;const auto& s=gamepad?*gamepadPreviewGlass:ark?*arkPreviewGlass:role==SingleSharedRole::Dial?*dialPreviewGlass:role==SingleSharedRole::Pad?*padPreviewGlass:*ballPreviewGlass;
                SharedBackdropWire wire{desc.generation,desc.width,desc.height,desc.adapter.LowPart,desc.adapter.HighPart,
                    scope.rect.left,scope.rect.top,scope.rect.right,scope.rect.bottom,offer->texture,offer->frame,offer->revoked,
                    {s.blurLod,s.blurMix,s.refractionDip,s.dispersion,s.transparency,s.tintR,s.tintG,s.tintB,s.highlight,s.shadow,s.radiusDip,s.rimDip,s.insetDip,s.opacity}};
                mark(Stage::Wire);
                if(!request->Live()||!live()||!wire.Valid()){RevokePresentation(component);request->Finish(uint8_t(0));return;}
                mark(Stage::Offered);
                SharedIdentity(component).admitted=true;
                request->FinishDetailed(SharedBackdropReply(wire));loop.Wake();return;
            }catch(...){mark(Stage::Exception);RevokePresentation(component);request->Finish(uint8_t(0));return;}
        }
        if(request->op==UiRuntimeOp::ResumeGamepadShared){
            PanelShutdownGate::Operation operation(shutdownGate);
            const auto pid=request->clientPid;uint32_t next{};
            if(!operation||!manualTest||!hybridUi||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()||
                !nativeGamepad||!nativeGamepad->PresentationValid()||
                !gamepadPresentationInput.Active()||gamepadPresentationInput.ReleaseTicket()||!Lease(PresentationRole::Gamepad).Matches(request->token,pid)||
                !request->Live()||request->body.size()!=sizeof(next)){request->Finish({});return;}
            try{
                std::memcpy(&next,request->body.data(),sizeof(next));
                const auto prior=loop.Host().SharedLayoutOwner(pid);
                auto full=gamepadWindowRegistration.SharedNodes(pid,next,true,EnumerateGamepadHostNodes);
                if(!prior||prior==UINT32_MAX||next!=prior+1||next!=gamepadPresentationInput.Generation()||!full){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                const auto first=std::find_if(full->begin(),full->end(),[](auto n){return n.role!=GamepadNodeRole::Shield;});
                if(first==full->end()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                const auto monitor=MonitorFromWindow(first->hwnd,MONITOR_DEFAULTTONULL);
                MONITORINFO mi{sizeof(mi)};
                if(!monitor||!GetMonitorInfoW(monitor,&mi)){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                auto inventory=BuildGamepadSharedInventory(pid,*full,{monitor,mi.rcMonitor},true);
                if(!inventory||!GamepadSharedRebound(*inventory,next)||!request->Live()||
                    !loop.Host().ResumeSharedLayout(pid,next,GetTickCount64(),std::move(inventory->demand))){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                request->Finish(uint8_t(1));loop.Wake();return;
            }catch(...){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
        }
        if(request->op==UiRuntimeOp::ObserveSharedAttempt){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!OverlayLayoutOnly()||!request->Live()){request->Finish({});return;}
            request->FinishDetailed(touchtoys::ipc::SharedAttemptReply(sharedAttempts));return;
        }
        if(request->op==UiRuntimeOp::ObserveCaptureInventory){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!OverlayLayoutOnly()||!request->Live()){request->Finish({});return;}
            const auto& host=loop.Host();const auto inventory=host.ObserveCaptureInventory();
            CaptureInventoryWire wire{inventory.sources,inventory.channels,inventory.active,host.ObserveDemandCount(),host.ExternalCaptureOwner(),inventory.reservedBytes,{}};
            for(size_t i=0;i<PresentationRoleCount;++i){
                const auto role=static_cast<PresentationRole>(i);
                const auto identity=SharedIdentity(role);
                if(identity.pid&&host.ObserveSharedDemand(identity.pid).live)
                    wire.roleSources[i]=host.ObserveDemandSource(identity.pid);
            }
            if(!wire.Valid()){request->Finish({});return;}
            request->FinishDetailed(CaptureInventoryReply(wire));return;
        }
        if(request->op==UiRuntimeOp::ObserveSharedBackdrop||request->op==UiRuntimeOp::ObserveRoleSharedBackdrop){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!OverlayLayoutOnly()||!request->Live()){request->Finish({});return;}
            if(request->op==UiRuntimeOp::ObserveRoleSharedBackdrop){
                auto query=DecodeRoleSharedObservationQuery(request->body);
                if(!query){request->Finish({});return;}
                auto observation=ObserveRoleShared(static_cast<PresentationRole>(query->role),query->expectedPid);
                if(!observation){request->Finish({});return;}
                request->FinishDetailed(std::move(*observation));return;
            }
            std::optional<PresentationRole> component;
            for(size_t i=0;i<PresentationRoleCount;++i){
                auto role=static_cast<PresentationRole>(i);
                if(PresentationHeld(role)||SharedIdentity(role).pid){
                    if(component){request->Finish({});return;}
                    component=role;
                }
            }
            auto observation=component?ObserveRoleShared(*component):std::optional<UiRuntimeReply>{SharedBackdropObservationReply(0,0,false,false,false)};
            if(!observation){request->Finish({});return;}
            request->FinishDetailed(std::move(*observation));return;
        }
        if(request->op==UiRuntimeOp::ObserveBallGlass||request->op==UiRuntimeOp::ObserveDialGlass||request->op==UiRuntimeOp::ObserveArkGlass||request->op==UiRuntimeOp::ObservePadGlass||request->op==UiRuntimeOp::ObserveGamepadGlass){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!OverlayLayoutOnly()||!request->Live()){request->Finish({});return;}
            auto& host=loop.Host();
            const DWORD pid=host.ExternalCaptureOwner();
            const bool idle=host.Quiescent();
            const bool dial=request->op==UiRuntimeOp::ObserveDialGlass;
            const auto component=request->op==UiRuntimeOp::ObserveGamepadGlass?PresentationRole::Gamepad:
                request->op==UiRuntimeOp::ObservePadGlass?PresentationRole::Pad:request->op==UiRuntimeOp::ObserveArkGlass?PresentationRole::Ark:
                dial?PresentationRole::Dial:PresentationRole::Ball;
            const bool matching=request->op==UiRuntimeOp::ObserveGamepadGlass?(component==PresentationRole::Gamepad&&gamepadPresentationInput.Active()&&!gamepadPresentationInput.ReleaseTicket()&&gamepadGlassGeneration!=0&&gamepadGlassGeneration==gamepadPresentationInput.Generation()&&gamepadWindowRegistration.Registered(pid,gamepadGlassGeneration)):request->op==UiRuntimeOp::ObservePadGlass?(component==PresentationRole::Pad&&padPresentationInput.Active()):request->op==UiRuntimeOp::ObserveArkGlass?(component==PresentationRole::Ark&&arkPresentationInput.Active()):dial?(component==PresentationRole::Dial&&dialPresentationInput.Active()):(component==PresentationRole::Ball&&ballPresentationInput.Active());
            const bool live=pid&&pid==Lease(component).LiveOwnerPid()&&matching;
            if(live&&!idle){request->Finish({});return;}
            request->FinishDetailed(BallGlassObservationReply(pid,live,idle));return;
        }
        if(request->op==UiRuntimeOp::ReserveBallGlass){
            const auto matched=presentationLeases.MatchRole(request->token,request->clientPid);
            if(!matched||Lease(*matched).SharedOnly()||presentationLeases.SoleHeldRole()!=matched){request->Finish(uint8_t(0));return;}
            const auto component=*matched;
            const bool dial= component==PresentationRole::Dial;
            const bool ball= component==PresentationRole::Ball;
            const bool ark= component==PresentationRole::Ark;
            const bool pad= component==PresentationRole::Pad;
            const bool gamepad= component==PresentationRole::Gamepad;
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()||
                nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||
                !(ball&&nativeBall&&!nativeBall->Visible()&&ballPresentationInput.Active()&&ballPreviewGlass||
                  dial&&nativeDial&&!nativeDial->Displayed()&&dialPresentationInput.Active()&&dialPreviewGlass||
                  ark&&nativeArk&&!nativeArk->Displayed()&&arkPresentationInput.Active()&&arkPreviewGlass||
                  pad&&nativePad&&!nativePad->Displayed()&&padPresentationInput.Active()&&padPreviewGlass||
                  gamepad&&nativeGamepad&&nativeGamepad->PresentationValid()&&!nativeGamepad->PresentationDisplayed()&&gamepadPresentationInput.Active()&&!gamepadPresentationInput.ReleaseTicket()&&gamepadPreviewGlass)||
                !Lease(component).Matches(request->token,request->clientPid)||!request->Live()){
                request->Finish(uint8_t(0));return;
            }
            // Other configured glass surfaces may become visible on a foreground
            // event; do not make them fall back merely to grant this preview.
            const bool otherGlass=(!ark&&bool(arkPreviewGlass))||(!ball&&bool(ballPreviewGlass))||(!dial&&bool(dialPreviewGlass))||(!pad&&bool(padPreviewGlass))||(!gamepad&&bool(gamepadPreviewGlass));
            const auto existing=loop.Host().ExternalCaptureOwner();
            if(gamepad){
                const auto generation=gamepadPresentationInput.Generation();
                const auto identity=gamepadWindowRegistration.GlassIdentity(request->clientPid,generation,EnumerateGamepadHostNodes);
                if(otherGlass||gamepadGlassGeneration||!identity||(existing&&existing!=request->clientPid)||
                    !ballGlassPermit.Prepare(request->token,GetCurrentProcessId(),request->clientPid,touchtoys::render::GlassPermitKind::Gamepad,identity->count,generation,identity->fingerprint)){
                    request->Finish(uint8_t(0));return;
                }
                if(!existing&&!loop.Host().ReserveExternalCapture(request->clientPid,false)){ballGlassPermit.Revoke();request->Finish(uint8_t(0));return;}
                if(!request->Live()||!ballGlassPermit.Publish()){RevokePresentation(component);request->Finish(uint8_t(0));return;}
                gamepadGlassGeneration=generation;
                const auto& s=*gamepadPreviewGlass;
                request->FinishDetailed(BallGlassStyleReply({s.blurLod,s.blurMix,s.refractionDip,s.dispersion,s.transparency,s.tintR,s.tintG,s.tintB,s.highlight,s.shadow,s.radiusDip,s.rimDip,s.insetDip,s.opacity}));return;
            }
            if(otherGlass||existing||
                !ballGlassPermit.Prepare(request->token,GetCurrentProcessId(),request->clientPid,pad?touchtoys::render::GlassPermitKind::Pad:ark?touchtoys::render::GlassPermitKind::Ark:dial?touchtoys::render::GlassPermitKind::Dial:touchtoys::render::GlassPermitKind::Ball,ark?unsigned(nativeArk->PresentationConfig().bubbles.size()):0)){request->Finish(uint8_t(0));return;}
            const bool reserved=loop.Host().ReserveExternalCapture(request->clientPid,otherGlass);
            if(!reserved){ballGlassPermit.Revoke();request->Finish(uint8_t(0));return;}
            if(!request->Live()||!ballGlassPermit.Publish()){RevokePresentation(component);request->Finish(uint8_t(0));return;}
            const auto& s=pad?*padPreviewGlass:ark?*arkPreviewGlass:dial?*dialPreviewGlass:*ballPreviewGlass;
            request->FinishDetailed(BallGlassStyleReply({s.blurLod,s.blurMix,s.refractionDip,s.dispersion,s.transparency,s.tintR,s.tintG,s.tintB,s.highlight,s.shadow,s.radiusDip,s.rimDip,s.insetDip,s.opacity}));return;
        }
        if(request->op==UiRuntimeOp::QueryCenterDialHandoff){
            if(!manualTest||!hybridUi||!request->Live()){request->Finish({});return;}
            request->Finish(uint8_t(hybridActivation.DialStatus()));return;
        }
        if(request->op==UiRuntimeOp::QueueCenterDialShow||request->op==UiRuntimeOp::QueueCenterDialHide){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!hybridUi||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()||
                nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||
                !uiCenterEvents.Confirmed()||AnyPresentationHeld()||!nativeDial||!request->Live()){
                hybridActivation.RejectDial(CenterDialStatus::Unsafe);request->Finish(uint8_t(0));return;
            }
            request->Finish(uint8_t(hybridActivation.QueueDial(hwnd,request->clientPid,request->op==UiRuntimeOp::QueueCenterDialShow)));return;
        }
        if(request->op==UiRuntimeOp::QueryGamepadPresentation||request->op==UiRuntimeOp::QueryGamepadNodes||request->op==UiRuntimeOp::AcquireGamepadPresentation||request->op==UiRuntimeOp::RegisterGamepadWindows||request->op==UiRuntimeOp::QueryGamepadTransition||request->op==UiRuntimeOp::AcknowledgeGamepadRelease||request->op==UiRuntimeOp::ObserveGamepadWindows||IsGamepadVisualOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!nativeGamepad||
                nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
                request->Finish({});return;
            }
            const auto& layout=nativeGamepad->PresentationLayout();const auto index=nativeGamepad->PresentationLayoutIndex();
            const auto count=layout.controls.size();
            if(!layout.target.empty()||index>65535||!count||count>128){request->Finish({});return;}
            if(request->op==UiRuntimeOp::ObserveGamepadWindows){
                if(!gamepadPresentationInput.Active()||
                    gamepadPresentationInput.ReleaseTicket()||!nativeGamepad->PresentationValid()){request->Finish({});return;}
                const auto pid=Lease(PresentationRole::Gamepad).LiveOwnerPid();const auto generation=gamepadPresentationInput.Generation();
                const auto nodes=gamepadWindowRegistration.Observe(pid,generation,EnumerateGamepadHostNodes);
                if(!nodes||!request->Live()||pid!=Lease(PresentationRole::Gamepad).LiveOwnerPid()){request->Finish({});return;}
                auto r=GamepadObservationReply(generation,uint16_t(gamepadPresentationInput.CurrentLayout(index)),pid,uint16_t(nodes->size()));
                for(const auto& n:*nodes)AppendGamepadObservedWindow(r,uint64_t(UINT_PTR(n.hwnd)),uint8_t(n.role),n.rect);
                request->FinishDetailed(std::move(r));return;
            }
            if(request->op==UiRuntimeOp::QueryGamepadNodes){
                const auto inventory=nativeGamepad->PresentationNodeInventory();
                const bool leased=PresentationHeld(PresentationRole::Gamepad);
                if(!inventory||!nativeGamepad->RequestedVisible()||
                    (leased?!nativeGamepad->PresentationValid():!nativeGamepad->PresentationDisplayed())){request->Finish({});return;}
                auto r=GamepadNodesReply(index,inventory->size(),true,!leased,leased);
                for(const auto& n:*inventory){
                    if(n.key.configIndex>65535||n.key.nativeIndex>65535){request->Finish({});return;}
                    AppendGamepadNode(r,uint8_t(n.key.role),uint16_t(n.key.configIndex),uint16_t(n.key.nativeIndex),n.rect,n.scale);
                }
                request->FinishDetailed(std::move(r));return;
            }
            if(request->op==UiRuntimeOp::QueryGamepadPresentation){
                request->FinishDetailed(GamepadPresentationReply(index,count,nativeGamepad->RequestedVisible(),nativeGamepad->PresentationDisplayed(),
                    PresentationHeld(PresentationRole::Gamepad)));return;
            }
            if(request->op==UiRuntimeOp::AcquireGamepadPresentation){
                if(!CanAcquirePresentation(PresentationRole::Gamepad,request->clientPid,request->body)||
                    !nativeGamepad->PresentationIdle()||!nativeGamepad->PresentationDisplayed()){
                    request->Finish({});return;
                }
                auto initialInventory=nativeGamepad->PresentationNodeInventory();
                if(!initialInventory){request->Finish({});return;}
                std::vector<GamepadPresentationInput::Geometry> geometry,shields;
                std::optional<GamepadPresentationInput::Geometry> selector;
                for(const auto& g:*initialInventory){
                    GamepadPresentationInput::Geometry item{g.rect,g.work,g.scale};
                    if(g.key.role==GamepadNodeRole::Control)geometry.push_back(item);
                    else if(g.key.role==GamepadNodeRole::Selector)selector=item;
                    else if(g.key.role==GamepadNodeRole::Shield)shields.push_back(item);
                }
                if(!gamepadPresentationInput.StartLayout(nativeGamepad->PresentationConfig(),index,geometry,selector,
                    [](POINT point){
                        MONITORINFO info{sizeof(info)};UINT x=96,y=96;
                        auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
                        if(!GetMonitorInfoW(monitor,&info)||FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)))return std::pair{RECT{},0.};
                        return std::pair{info.rcWork,x/96.};
                    },shields)){request->Finish({});return;}
                auto rollback=[&]{gamepadPresentationInput.Stop();if(nativeGamepad->PresentationSuspended()&&!PresentationHeld(PresentationRole::Gamepad))nativeGamepad->ResumePresentation(true,OverlayDisplayAllowed());};
                if(!nativeGamepad->SuspendPresentation()||!request->Live()||!operation||!OverlayLayoutOnly()){
                    rollback();request->Finish({});return;
                }
                auto token=AcquirePresentation(hwnd,request->clientPid,PresentationRole::Gamepad,request->body);
                if(!token){rollback();request->Finish({});return;}
                gamepadExpectedWindows.clear();gamepadExpectedWindows.reserve(initialInventory->size());
                for(const auto& n:*initialInventory)gamepadExpectedWindows.push_back({n.key.role,n.rect});
                if(!request->Live()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                auto r=GamepadPresentationReply(index,count,true,false,true);r.token=*token;
                request->FinishDetailed(std::move(r));return;
            }
            if(!Lease(PresentationRole::Gamepad).Matches(request->token,request->clientPid)){request->Finish({});return;}
            if(!gamepadPresentationInput.Active()||!nativeGamepad->PresentationValid()){
                RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
            }
            if(request->op==UiRuntimeOp::RegisterGamepadWindows){
                uint32_t generation{};
                if(request->body.size()!=sizeof(generation)){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                std::memcpy(&generation,request->body.data(),sizeof(generation));
                if(generation!=gamepadPresentationInput.Generation()||gamepadPresentationInput.ReleaseTicket()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                if(!gamepadWindowRegistration.Register(request->clientPid,generation,gamepadExpectedWindows,EnumerateGamepadHostNodes)||!request->Live()){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                request->Finish(uint8_t(1));return;
            }
            if(request->op==UiRuntimeOp::QueryGamepadTransition){
                auto ticket=gamepadPresentationInput.ReleaseTicket();
                std::optional<GamepadReleaseWire> wire;
                if(ticket){
                    if(loop.Host().SharedLayoutOwner(request->clientPid)&&
                        (ticket->generation==UINT32_MAX||!loop.Host().PauseSharedLayout(request->clientPid,{ticket->generation,ticket->generation+1,ticket->deadline},GetTickCount64()))){
                        RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                    }
                    wire=GamepadReleaseWire{ticket->generation,uint16_t(ticket->next),ticket->deadline};
                }
                request->FinishDetailed(GamepadTransitionReply(gamepadPresentationInput.Generation(),gamepadPresentationInput.SelectorPressed(),wire));return;
            }
            if(request->op==UiRuntimeOp::AcknowledgeGamepadRelease){
                auto ticket=gamepadPresentationInput.ReleaseTicket();
                const auto wire=DecodeGamepadRelease(request->body);
                const auto now=GetTickCount64();
                if(!ticket||!wire||wire->generation!=ticket->generation||wire->next!=ticket->next||wire->deadline!=ticket->deadline||
                    now>=ticket->deadline||!gamepadWindowRegistration.ConfirmReleased(request->clientPid,ticket->generation,EnumerateGamepadHostNodes,[](HWND h){return IsWindow(h)!=FALSE;})){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                if(loop.Host().SharedLayoutOwner(request->clientPid)&&
                    (ticket->generation==UINT32_MAX||!loop.Host().ConfirmSharedLayoutReleased(request->clientPid,{ticket->generation,ticket->generation+1,ticket->deadline},GetTickCount64()))){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                // A generation permit cannot survive its old HWND inventory.
                // The cooperating capture guard must be absent after terminal drain;
                // keep the backend reservation until actual host exit.
                if(gamepadGlassGeneration){
                    if(gamepadGlassGeneration!=ticket->generation||!ballGlassPermit.Revoke()||!touchtoys::render::CaptureOwnership::TryAcquire()){
                        RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                    }
                    gamepadGlassGeneration=0;
                }
                POINT anchor{};GetCursorPos(&anchor);
                const auto plan=GamepadPresentationNodes(nativeGamepad->PresentationConfig(),ticket->next);
                const auto prepared=nativeGamepad->PreparePresentationGeometry(ticket->next,anchor);
                if(!plan||!prepared||plan->size()!=prepared->size()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                std::vector<GamepadPresentationInput::Geometry> controls,shields;
                std::optional<GamepadPresentationInput::Geometry> selector;
                std::vector<GamepadExpectedNode> expected;expected.reserve(plan->size());
                auto result=GamepadNodesReply(ticket->next,plan->size(),true,false,true);
                for(size_t i=0;i<plan->size();++i){
                    const auto& key=(*plan)[i];const auto& g=(*prepared)[i];
                    if(key.configIndex>65535||key.nativeIndex>65535){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                    GamepadPresentationInput::Geometry geometry{g.rect,g.work,g.scale};
                    if(key.role==GamepadNodeRole::Control)controls.push_back(geometry);
                    else if(key.role==GamepadNodeRole::Selector)selector=geometry;
                    else if(key.role==GamepadNodeRole::Shield)shields.push_back(geometry);
                    expected.push_back({key.role,g.rect});
                    AppendGamepadNode(result,uint8_t(key.role),uint16_t(key.configIndex),uint16_t(key.nativeIndex),g.rect,g.scale);
                }
                if(!ValidGamepadNodesReply(result)||!request->Live()||
                    !gamepadPresentationInput.AcknowledgeLayout(*ticket,GetTickCount64(),true,controls,selector,shields)){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                gamepadExpectedWindows=std::move(expected);SchedulePresentation(hwnd,PresentationRole::Gamepad);
                if(!gamepadPresentationInput.Active()||!Lease(PresentationRole::Gamepad).SignalChanged()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                request->FinishDetailed(std::move(result));return;
            }
            if(request->op==UiRuntimeOp::GamepadPointer){
                if(!SharedInputScopeSafe(PresentationRole::Gamepad)){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                if(!gamepadWindowRegistration.Registered(request->clientPid,gamepadPresentationInput.Generation())){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                if(loop.Host().SharedLayoutOwner(request->clientPid)){
                    const auto generation=gamepadPresentationInput.Generation();
                    if(!loop.Host().SharedLayoutRunning(request->clientPid,generation)){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
                    if(gamepadSharedInputGeneration!=generation){
                        const auto observed=loop.Host().ObserveSharedDemand(request->clientPid);
                        const auto full=gamepadWindowRegistration.SharedNodes(request->clientPid,generation,false,EnumerateGamepadHostNodes);
                        if(!observed.live||!observed.published||!full||!GamepadSharedFirstFrame(*full,generation,observed.generation)){
                            RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                        }
                        gamepadSharedInputGeneration=generation;
                    }
                }
                if(!ApplyGamepadBatch(request->body,[&](const auto& sample){
                    return request->Live()&&gamepadPresentationInput.ApplyGeneration(sample,GetTickCount64())&&gamepadPresentationInput.Active();
                })){
                    RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;
                }
                SchedulePresentation(hwnd,PresentationRole::Gamepad);
                if(!gamepadPresentationInput.Active()||!Lease(PresentationRole::Gamepad).SignalChanged()){RevokePresentation(PresentationRole::Gamepad);request->Finish({});return;}
            }
            request->FinishDetailed(gamepadPresentationInput.Reply(gamepadPresentationInput.CurrentLayout(index)));return;
        }
        if(request->op==UiRuntimeOp::QueryArkPresentation||request->op==UiRuntimeOp::AcquireArkPresentation||IsArkVisualOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!nativeArk||!nativeArk->GlobalProfile()||
                nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
                request->Finish({});return;
            }
            const auto& config=nativeArk->PresentationConfig();const auto p=nativeArk->PresentationPosition();
            if(config.bubbles.size()>128){request->Finish({});return;}
            if(request->op==UiRuntimeOp::QueryArkPresentation){
                request->FinishDetailed(ArkPresentationReply(p,config.bubbles.size(),nativeArk->RequestedVisible(),nativeArk->Displayed(),
                    PresentationHeld(PresentationRole::Ark)));return;
            }
            if(request->op==UiRuntimeOp::AcquireArkPresentation){
                if(!CanAcquirePresentation(PresentationRole::Ark,request->clientPid,request->body)||
                    !nativeArk->RequestedVisible()||!nativeArk->Displayed()||!nativeArk->PresentationIdle()){
                    request->Finish({});return;
                }
                if(!nativeArk->SuspendPresentation()){request->Finish({});return;}
                if(!request->Live()||!operation||!OverlayLayoutOnly()){SyncBall(hwnd);request->Finish({});return;}
                auto token=AcquirePresentation(hwnd,request->clientPid,PresentationRole::Ark,request->body);
                if(!token){SyncBall(hwnd);request->Finish({});return;}
                if(!request->Live()||!arkPresentationInput.Start(config,p,nativeArk->PresentationArea(),nativeArk->PresentationScale(),
                    [](POINT point){
                        MONITORINFO info{sizeof(info)};UINT x=96,y=96;
                        auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
                        if(!GetMonitorInfoW(monitor,&info)||FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)))return std::pair{RECT{},0.};
                        return std::pair{info.rcMonitor,x/96.};
                    })){RevokePresentation(PresentationRole::Ark);request->Finish({});return;}
                auto r=ArkPresentationReply(p,config.bubbles.size(),true,false,true);r.token=*token;
                request->FinishDetailed(std::move(r));return;
            }
            if(!Lease(PresentationRole::Ark).Matches(request->token,request->clientPid)||
                !arkPresentationInput.Active()||!nativeArk->PresentationHidden()){request->Finish({});return;}
            if(request->op==UiRuntimeOp::ArkPointer){
                if(!SharedInputScopeSafe(PresentationRole::Ark)){RevokePresentation(PresentationRole::Ark);request->Finish({});return;}
                auto sample=DecodeArkPointer(request->body);
                if(!sample||!arkPresentationInput.Apply(sample->slot,sample->pointer,GetTickCount64(),GetDoubleClickTime())||!arkPresentationInput.Active()){
                    RevokePresentation(PresentationRole::Ark);request->Finish({});return;
                }
                SchedulePresentation(hwnd,PresentationRole::Ark);
                if(!arkPresentationInput.Active()||!Lease(PresentationRole::Ark).SignalChanged()){RevokePresentation(PresentationRole::Ark);request->Finish({});return;}
            }
            request->FinishDetailed(arkPresentationInput.Reply());return;
        }
        if(request->op==UiRuntimeOp::QueryPadPresentation||request->op==UiRuntimeOp::AcquirePadPresentation||IsPadVisualOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!nativePad||nativeSettingsOpen||
                launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
                request->Finish({});return;
            }
            const auto& config=nativePad->PresentationConfig();
            if(request->op==UiRuntimeOp::QueryPadPresentation){
                request->FinishDetailed(PadPresentationReply(nativePad->PresentationPosition(),config.width,config.height,
                    nativePad->RequestedVisible(),nativePad->Displayed(),PresentationHeld(PresentationRole::Pad)));return;
            }
            if(request->op==UiRuntimeOp::AcquirePadPresentation){
                if(!CanAcquirePresentation(PresentationRole::Pad,request->clientPid,request->body)||
                    !nativePad->RequestedVisible()||!nativePad->Displayed()||!nativePad->PresentationIdle()){
                    request->Finish({});return;
                }
                const auto p=nativePad->PresentationPosition();
                if(!nativePad->SuspendPresentation()){request->Finish({});return;}
                if(!request->Live()||!operation||!OverlayLayoutOnly()){SyncBall(hwnd);request->Finish({});return;}
                auto token=AcquirePresentation(hwnd,request->clientPid,PresentationRole::Pad,request->body);
                if(!token){SyncBall(hwnd);request->Finish({});return;}
                if(!request->Live()||!padPresentationInput.Start(config,p,nativePad->PresentationArea(),nativePad->PresentationScale(),
                    [](POINT point){
                        MONITORINFO info{sizeof(info)};UINT x=96,y=96;
                        auto monitor=MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
                        if(!GetMonitorInfoW(monitor,&info)||FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)))return std::pair{RECT{},0.};
                        return std::pair{info.rcWork,x/96.};
                    })){
                    RevokePresentation(PresentationRole::Pad);request->Finish({});return;
                }
                auto r=PadPresentationReply(p,config.width,config.height,true,false,true);r.token=*token;
                request->FinishDetailed(std::move(r));return;
            }
            if(!Lease(PresentationRole::Pad).Matches(request->token,request->clientPid)||
                !padPresentationInput.Active()||nativePad->Displayed()){request->Finish({});return;}
            if(request->op==UiRuntimeOp::PadPointer){
                if(!SharedInputScopeSafe(PresentationRole::Pad)){RevokePresentation(PresentationRole::Pad);request->Finish({});return;}
                if(!touchtoys::input::ApplyRawPresentationBatch(request->body,[&](const auto& sample){
                    return request->Live()&&padPresentationInput.Apply(sample,GetTickCount64())&&padPresentationInput.Active();
                })){
                    RevokePresentation(PresentationRole::Pad);request->Finish({});return;
                }
                SchedulePresentation(hwnd,PresentationRole::Pad);
                if(!padPresentationInput.Active()||!Lease(PresentationRole::Pad).SignalChanged()){RevokePresentation(PresentationRole::Pad);request->Finish({});return;}
            }
            request->FinishDetailed(padPresentationInput.Reply());return;
        }
        if(request->op==UiRuntimeOp::AcquireDialPresentation){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!nativeDial||
                !nativeDial->GlobalProfile()||nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||
                stage.IsOpen()||overview.IsOpen()||!request->Live()||!CanAcquirePresentation(PresentationRole::Dial,request->clientPid,request->body)||!nativeDial->RequestedVisible()||
                !nativeDial->Displayed()||nativeDial->PresentationMenu()){
                request->Finish({});return;
            }
            const auto center=nativeDial->PresentationCenter();
            const auto tool=nativeDial->PresentationTool();
            if(!nativeDial->SuspendPresentation()){request->Finish({});return;}
            if(!request->Live()||!operation||!OverlayLayoutOnly()){SyncBall(hwnd);request->Finish({});return;}
            auto token=AcquirePresentation(hwnd,request->clientPid,PresentationRole::Dial,request->body);
            if(!token){SyncBall(hwnd);request->Finish({});return;}
            if(!request->Live()){RevokePresentation(PresentationRole::Dial);request->Finish({});return;}
            dialPresentationInput.Start(nativeDial->PresentationConfig(),center,nativeDial->PresentationArea(),nativeDial->PresentationScale(),tool,
                [](POINT p){
                    MONITORINFO info{sizeof(info)};UINT x=96,y=96;
                    auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
                    if(!GetMonitorInfoW(monitor,&info)||FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)))return std::pair{RECT{},0.};
                    return std::pair{info.rcMonitor,x/96.};
                });
            auto reply=DialPresentationReply(center,true,false,false,tool);
            reply.state=9;reply.token=*token;request->FinishDetailed(std::move(reply));return;
        }
        if(request->op==UiRuntimeOp::AcquireBallPresentation){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!nativeBall||nativeSettingsOpen||
                launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()||
                !CanAcquirePresentation(PresentationRole::Ball,request->clientPid,request->body)||
                !nativeBall->RequestedVisible()||!nativeBall->Visible()||nativeBall->WheelOpen()){
                request->Finish({});return;
            }
            const auto center=nativeBall->PresentationCenter();
            if(!nativeBall->SuspendPresentation()){
                request->Finish({});return; // uncertain hide: never grant or force show
            }
            if(!request->Live()||!operation||!OverlayLayoutOnly()){
                SyncBall(hwnd);request->Finish({});return;
            }
            auto token=AcquirePresentation(hwnd,request->clientPid,PresentationRole::Ball,request->body);
            if(!token){SyncBall(hwnd);request->Finish({});return;}
            if(!request->Live()){RevokePresentation(PresentationRole::Ball);request->Finish({});return;}
            ballPresentationInput.Start(nativeBall->PresentationConfig(),center,nativeBall->PresentationArea(),nativeBall->PresentationScale(),
                [size=nativeBall->PresentationConfig().size](POINT p){
                    auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
                    MONITORINFO info{sizeof(info)};UINT x=96,y=96;
                    if(!GetMonitorInfoW(monitor,&info))return std::pair{RECT{},0.};
                    if(FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y)))return std::pair{RECT{},0.};
                    return std::pair{info.rcMonitor,x/96.*size/58.};
                });
            auto reply=BallPresentationReply(center,true,false,false,true);
            reply.token=*token;request->FinishDetailed(std::move(reply));
            return;
        }
        if(IsDialVisualOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!OverlayLayoutOnly()||!request->Live()||!nativeDial||
                !nativeDial->GlobalProfile()||!Lease(PresentationRole::Dial).Matches(request->token,request->clientPid)||
                !dialPresentationInput.Active()||IsWindowVisible(hwnd)||nativeSettingsOpen||launcherMenuOpen||stage.IsOpen()||overview.IsOpen()){
                request->Finish({});return;
            }
            if(request->op==UiRuntimeOp::DialPointer){
                if(!SharedInputScopeSafe(PresentationRole::Dial)){RevokePresentation(PresentationRole::Dial);request->Finish({});return;}
                auto sample=DecodeBallPointer(request->body);
                if(!sample||!dialPresentationInput.Apply(*sample,GetTickCount64(),GetDoubleClickTime())){
                    RevokePresentation(PresentationRole::Dial);request->Finish({});return;
                }
                SchedulePresentation(hwnd,PresentationRole::Dial);
                if(!dialPresentationInput.Active()||!Lease(PresentationRole::Dial).SignalChanged()){
                    RevokePresentation(PresentationRole::Dial);request->Finish({});return;
                }
            }
            request->FinishDetailed(dialPresentationInput.Reply());return;
        }
        if(IsBallVisualOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!OverlayLayoutOnly()||!request->Live()||!nativeBall||
                !Lease(PresentationRole::Ball).Matches(request->token,request->clientPid)||!ballPresentationInput.Active()||
                IsWindowVisible(hwnd)||nativeSettingsOpen||launcherMenuOpen||stage.IsOpen()||overview.IsOpen()){
                request->Finish({});return;
            }
            if(request->op==UiRuntimeOp::BallPointer){
                if(!SharedInputScopeSafe(PresentationRole::Ball)){RevokePresentation(PresentationRole::Ball);request->Finish({});return;}
                auto sample=DecodeBallPointer(request->body);
                if(!sample||!ballPresentationInput.Apply(*sample,GetTickCount64(),GetDoubleClickTime())){
                    RevokePresentation(PresentationRole::Ball);request->Finish({});return;
                }
            }
            if(request->op==UiRuntimeOp::BallPointer)SchedulePresentation(hwnd,PresentationRole::Ball);
            if(!ballPresentationInput.Active()){request->Finish({});return;}
            if(request->op==UiRuntimeOp::BallPointer&&!Lease(PresentationRole::Ball).SignalChanged()){
                RevokePresentation(PresentationRole::Ball);request->Finish({});return;
            }
            request->FinishDetailed(ballPresentationInput.Snapshot());return;
        }
        if(request->op==UiRuntimeOp::QueryDialPresentation){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!OverlayLayoutOnly()||!nativeDial||!nativeDial->GlobalProfile()||
                nativeSettingsOpen||launcherMenuOpen||IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||
                !request->Live()){
                request->Finish({});return;
            }
            request->FinishDetailed(DialPresentationReply(nativeDial->PresentationCenter(),nativeDial->RequestedVisible(),
                nativeDial->Displayed(),nativeDial->Displayed()&&nativeDial->PresentationMenu(),nativeDial->PresentationTool(),
                PresentationHeld(PresentationRole::Dial)));
            return;
        }
        if(request->op==UiRuntimeOp::QueryBallPresentation){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(!operation||!manualTest||!OverlayLayoutOnly()||!nativeBall||nativeSettingsOpen||launcherMenuOpen||
                IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
                request->Finish({});return;
            }
            request->FinishDetailed(BallPresentationReply(nativeBall->PresentationCenter(),nativeBall->RequestedVisible(),
                nativeBall->Visible(),nativeBall->WheelOpen(),PresentationHeld(PresentationRole::Ball)));
            return;
        }
        if(IsCenterEventOp(request->op)){
            PanelShutdownGate::Operation operation(shutdownGate);
            if(request->op==UiRuntimeOp::UnsubscribeCenter){
                const bool matched=uiCenterEvents.Matches(request->token,request->clientPid);
                if(matched){uiCenterEvents.Stop();ClearUiMedia();}
                request->Finish(uint8_t(matched&&uiCenterEvents.Confirmed()));return;
            }
            if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||nativeSettingsOpen||launcherMenuOpen||
                IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
                request->Finish({});return;
            }
            if(request->op==UiRuntimeOp::SubscribeCenter){
                if(gamepadEdit.Active()||settingsRecording.Active()||settingsTabletScan.Active()||tabletScanFromSettings||tabletVerifyFromSettings){request->Finish({});return;}
                if(AnyPresentationHeld()){RevokeAllPresentations();request->Finish({});return;}
                request->FinishDetailed(uiCenterEvents.Start(hwnd,request->clientPid,centerDrain,*request));return;
            }
            if(!uiCenterEvents.Matches(request->token,request->clientPid)){request->Finish({});return;}
            request->Finish(uiCenterEvents.Take(request->token,request->clientPid));return;
        }
        if(!IsDeferredUiOp(request->op)){
            if(!request->Live()){request->Finish({});return;}
            request->Finish(HandleUiRuntime(hwnd,request->op));return;
        }
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!manualTest||!settingsWriter||!OverlayLayoutOnly()||nativeSettingsOpen||launcherMenuOpen||
            IsWindowVisible(hwnd)||stage.IsOpen()||overview.IsOpen()||!request->Live()){
            request->Finish(IsBrightnessOp(request->op)?uint8_t(255):uint8_t(0));return;
        }
        if(IsBrightnessOp(request->op)){
            if(!uiBrightnessWorker.Reap()){request->Finish({});return;}
            touchtoys::app::LaunchUiBrightness(uiBrightnessWorker,centerDrain,request);
        }else{
            if(uiMediaQuery&&!uiMediaQuery->finished.load()){request->Finish({});return;}
            auto ticket=centerDrain.Admit();
            if(!ticket){request->Finish({});return;}
            uiMediaQuery=request;
            if(request->op==UiRuntimeOp::MediaSnapshot){
                const auto generation=ClearUiMedia();
                if(!uiMediaTimer.Arm(hwnd,420,UiMediaLeaseMs)){ticket.Complete();request->Finish({});return;}
                SnapshotUiMedia(request,CenterFrameLifetime(std::move(ticket)),uiMediaLease,generation,GetTickCount64()+UiMediaLeaseMs);
            }else if(MediaNeedsToken(uint32_t(request->op))){
                auto entry=uiMediaLease->Take(request->token);
                if(!entry){ticket.Complete();request->Finish(uint8_t(0));return;}
                ClearUiMedia();
                if(request->op==UiRuntimeOp::MediaRelease){ticket.Complete();request->Finish(uint8_t(1));return;}
                const auto command=request->op==UiRuntimeOp::MediaPrevious?MediaCommand::Previous:
                    request->op==UiRuntimeOp::MediaNext?MediaCommand::Next:MediaCommand::Toggle;
                ExecuteUiMedia(request,CenterFrameLifetime(std::move(ticket)),std::move(entry),command);
            }else touchtoys::app::QueryUiMedia(request,CenterFrameLifetime(std::move(ticket)));
        }
    }
    std::function<void()> settingsChanged,resumeRelay;
    bool reloadEligible{},reloadBlocked{},reloadSessionNotifications{},reloadPrompt{};
    bool compatibilityHotkey{};
    static constexpr int CompatibilityStopHotkey=0x5454;
    std::function<void()> startCompatibility;
    uint64_t overlayEpoch{};
    static constexpr UINT SettingsErrorMessage=WM_APP+78;
    touchtoys::ui::StageWindow stage;
    touchtoys::ui::OverviewWindow overview;
    touchtoys::input::OverviewDispatch overviewDispatch;
    touchtoys::input::AdjacentOrder adjacentOrder;
    touchtoys::input::DesktopGate overviewDesktop;
    std::unique_ptr<touchtoys::input::TaskbarReveal> taskbarReveal;
    static constexpr UINT_PTR TaskbarRestoreTimer=401;
    TaskbarRestoreTimerSet taskbarTimer;
    bool taskbarRestorePending{};
    std::unique_ptr<touchtoys::input::StageEdgeSession> stageEdges;
    touchtoys::input::SupervisorAdmission supervisorAdmission;
    std::unique_ptr<touchtoys::input::RelayThread> relayThread;
    std::unique_ptr<touchtoys::input::ActionWorker> relayActions;
    std::unique_ptr<touchtoys::ui::BallWindow> nativeBall;
    std::unique_ptr<touchtoys::ui::ArkWindow> nativeArk;
    std::unique_ptr<touchtoys::ui::TouchpadWindow> nativePad;
    std::unique_ptr<touchtoys::ui::DialWindow> nativeDial;
    std::unique_ptr<touchtoys::ui::GamepadWindow> nativeGamepad;
    std::optional<touchtoys::input::GamepadConfig> gamepadPreviewConfig;
    std::optional<touchtoys::render::GlassStyle> gamepadPreviewGlass;
    RelayTimerSet relayTimers;
    static constexpr UINT_PTR GamepadTimer=404;
    static constexpr UINT GamepadWakeMessage=WM_APP+86;
    bool gamepadWakeQueued{};
    static constexpr UINT_PTR XboxTimer=405;
    bool xboxRequested{},physicalRequested{},tabletRequested{},tabletAttempted{},tabletVolumeRequested{};
    static constexpr UINT_PTR TabletVolumeTimer=407,TabletScanTimer=408;
    TabletJobThread tabletJobThread;
    WaitableJobThread brightnessWorker,launcherIconWorker,installedAppsWorker;
    std::shared_ptr<touchtoys::input::TabletScanJob> tabletScan;
    std::shared_ptr<touchtoys::ui::TabletVerifyJob> tabletVerify;
    bool tabletVerifyPrompt{};
    GUID tabletScanRevision{};
    uint64_t tabletScanStarted{};
    bool tabletScanPrompt{},tabletScanNeedsVolume{};
    std::unique_ptr<touchtoys::input::TabletVolumeClient> tabletLease;
    touchtoys::input::TabletButtonConfig tabletLeaseConfig;
    uint64_t tabletLeaseStarted{},tabletLeaseStopAt{},tabletRelayStartAt{};
    bool tabletLeaseNotice{},tabletLeaseReadyNotice{};
    touchtoys::input::TabletButtonConfig tabletConfig;
    std::unique_ptr<touchtoys::input::TabletHidObserver> tabletObserver;
    std::vector<touchtoys::input::PhysicalBinding> physicalBindings;
    std::vector<touchtoys::input::PenBinding> penBindings;
    std::unique_ptr<touchtoys::input::PenTailObserver> penObserver;
    touchtoys::input::PenDedup penDedup;
    std::deque<std::pair<touchtoys::input::PenGesture,ULONGLONG>> penPending;
    bool penAttempted{};
    static constexpr UINT_PTR PenTimer=406;
    bool relayFastRepeat=true;
    std::vector<touchtoys::input::XboxBinding> xboxBindings,xboxWheelBindings;
    touchtoys::input::WheelPadSamples xboxSamples;
    int xboxContext=-1;
    touchtoys::input::XboxPoller xboxPoller;
    touchtoys::input::GameInputSource gameInput;
    touchtoys::input::EventPanelGamepad panelGamepad;
    HWND navigationOwner{};
    uint64_t navigationSince{};
    bool gameInputRequested{};
    HWND gameInputOwner{};
    static constexpr UINT XboxContextMessage=WM_APP+85;
    std::array<std::shared_ptr<std::atomic_bool>,XUSER_MAX_COUNT> xboxPermits;
    struct XboxWheelHold {size_t pad;uint32_t mask;uint64_t session;};
    std::optional<XboxWheelHold> xboxWheelHold;
    std::optional<touchtoys::input::DialConfig> dialPreviewConfig;
    std::vector<touchtoys::input::DialProfile> dialPreviewProfiles;
    std::optional<touchtoys::render::GlassStyle> dialPreviewGlass;
    static constexpr UINT_PTR DialProfileTimer=403;
    std::array<std::unique_ptr<touchtoys::ui::MouseStickWindow>,2> nativeSticks;
    std::optional<std::array<touchtoys::input::MouseStickConfig,2>> stickPreviewConfig;
    std::optional<touchtoys::input::PadConfig> padPreviewConfig;
    std::optional<touchtoys::render::GlassStyle> padPreviewGlass;
    static constexpr UINT PadBuiltinMessage=WM_APP+75;
    std::deque<std::tuple<touchtoys::input::IndicatorCommand,POINT,std::shared_ptr<const std::atomic_bool>,bool,HWND,DWORD>> padBuiltins;
    std::vector<touchtoys::input::ArkProfile> arkPreviewConfig;
    static constexpr UINT_PTR ArkProfileTimer=402;
    std::optional<touchtoys::render::GlassStyle> arkPreviewGlass;
    std::optional<touchtoys::input::BallConfig> ballPreviewConfig;
    std::optional<touchtoys::render::GlassStyle> ballPreviewGlass;
    std::vector<touchtoys::input::BallProfile> ballPreviewProfiles;
    std::shared_ptr<touchtoys::input::OutsideWatch> ballOutside;
    std::shared_ptr<const std::atomic_bool> profileAvailability{std::make_shared<const std::atomic_bool>(true)};
    bool relayStarting{};
    touchtoys::input::EdgeRouter relayRouter;
    touchtoys::input::EdgeBindings relayBindings;
    touchtoys::input::DesktopGate relayDesktop;
    HWND status{},clockLabel{},dateLabel{};std::array<HWND,16> directTools{};
    HWND volume{};
    HWND mute{};
    HWND network{};
    HWND mediaLabel{},artworkControl{},launchersButton{},centerToolsButton{};
    ArtworkPixels artwork;
    std::shared_ptr<ArtworkRequest> artworkRequest;
    uint64_t artworkRevision{};
    bool artworkWanted{},launcherMenuOpen{};
    CenterLaunchers launchers;
    uint64_t launcherRevision{};
    size_t launcherPage{};
    LauncherFocus launcherFocus;
    std::array<HWND,LauncherPageSize> launcherTiles{};
    HWND launcherPrevious{},launcherNext{};
    LauncherLedger launcherResources=std::make_shared<LauncherResourceLedger>();
    std::array<LauncherIcon,LauncherPageSize> launcherIcons;
    std::shared_ptr<LauncherIconRequest> launcherIconRequest;
    bool launcherIconsWanted{};
    bool launcherEditing{};
    bool nativeSettingsOpen{};
    uint64_t nativeSettingsGeneration{};
    LauncherDrag launcherDrag;
    HWND dragTile{};
    UINT32 dragPointer{};
    std::optional<size_t> dragTarget;
    GUID dragRevision{};
    uint64_t dragGeneration{},dragListRevision{};
    LauncherDragTimer launcherHoldTimer;
    uint64_t dragEpoch{};
    bool dragCancelling{};
    bool CanEditLaunchers()const noexcept{
        return CenterInteractive()&&settingsWriter&&!launcherMenuOpen&&!launchers.incomplete&&!dragCancelling;
    }
    void PaintLauncherDrag(){
        for(auto tile:launcherTiles)if(tile)InvalidateRect(tile,nullptr,TRUE);
        if(launchersButton){
            std::wstring label=launcherEditing?touchtoys::app::Tr(L"\u7f16\u8f91\uff0f\u5b8c\u6210"):Tr(L"\u5feb\u6377\u5e94\u7528");
            label+=L" "+std::to_wstring(launcherPage+1)+L"/"+std::to_wstring(LauncherPageCount(launchers.entries.size()));
            SetWindowTextW(launchersButton,label.c_str());
        }
    }
    void CancelLauncherDrag(){
        if(dragCancelling)return;
        dragCancelling=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{dragCancelling};
        ++dragEpoch;
        auto tile=std::exchange(dragTile,nullptr);
        dragPointer=0;launcherDrag={};dragTarget.reset();
        if(!launcherHoldTimer.Stop())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(tile&&GetCapture()==tile){
            if(!ReleaseCapture()||GetCapture()==tile)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        PaintLauncherDrag();
    }
    void SetLauncherEditing(bool edit){
        CancelLauncherDrag();launcherEditing=edit&&CanEditLaunchers();RefreshLauncherGrid();
    }
    bool ReadDragRevision(){
        if(!CanEditLaunchers()||!relayDesktop.CanInteract())return false;
        const auto generation=centerGeneration,list=launcherRevision,epoch=dragEpoch;
        auto [frame,raw]=settingsWriter->ReadForEdit();
        if(frame.code!=uint32_t(touchtoys::ipc::SettingsStatus::Ok))return false;
        try{
            if(raw.starts_with("\xEF\xBB\xBF"))raw.erase(0,3);
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(raw));
            if(ReadCenterLaunchers(root)!=launchers)return false;
        }catch(...){return false;}
        if(!CanEditLaunchers()||!CenterActionLive(generation)||list!=launcherRevision||epoch!=dragEpoch)return false;
        dragRevision=frame.revision;return true;
    }
    std::optional<size_t> LauncherAt(POINT point)const{
        for(size_t i=0;i<launcherTiles.size();++i){
            RECT rect{};
            if(IsWindowVisible(launcherTiles[i])&&GetWindowRect(launcherTiles[i],&rect)&&PtInRect(&rect,point))
                return LauncherSlot(launcherPage,i,launchers.entries.size());
        }
        return {};
    }
    bool DragCurrent(){
        return !dragCancelling&&launcherDrag.active&&!launcherMenuOpen&&CenterActionLive(dragGeneration)&&dragListRevision==launcherRevision;
    }
    void BeginLauncherDrag(HWND tile,POINT point,UINT32 pointer=0){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        const auto generation=centerGeneration,list=launcherRevision,epoch=dragEpoch;
        if(!operation||!CenterActionLive(generation)||launcherMenuOpen||launcherDrag.active||dragCancelling||!launcherHoldTimer.Confirmed())return;
        auto index=LauncherAt(point);if(!index)return;
        if(launcherEditing&&!ReadDragRevision())return;
        if(!operation||!CenterActionLive(generation)||list!=launcherRevision||epoch!=dragEpoch||launcherDrag.active)return;
        launcherDrag.Begin(*index,point,GetTickCount64(),launcherEditing);
        dragGeneration=centerGeneration;dragListRevision=launcherRevision;dragTile=tile;dragTarget=index;dragPointer=pointer;
        if(!pointer)SetCapture(tile);
        if(!DragCurrent()||dragTile!=tile||epoch!=dragEpoch||(!pointer&&GetCapture()!=tile)||!launcherHoldTimer.Start(tile)){CancelLauncherDrag();return;}
        PaintLauncherDrag();
    }
    void HoldLauncherDrag(){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!DragCurrent()){CancelLauncherDrag();return;}
        if(launcherDrag.Hold(GetTickCount64(),CanEditLaunchers())){
            if(!ReadDragRevision()||!DragCurrent()){CancelLauncherDrag();return;}
            launcherEditing=true;PaintLauncherDrag();
        }
    }
    void MoveLauncherDrag(POINT point){
        if(!DragCurrent()){CancelLauncherDrag();return;}
        launcherDrag.Move(point,(std::max)(4,MulDiv(8,GetDpiForWindow(dragTile),96)));
        if(launcherDrag.editing){
            auto next=LauncherAt(point);
            if(next!=dragTarget){dragTarget=next;PaintLauncherDrag();}
        }
    }
    void EndLauncherDrag(HWND tile,POINT point){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||dragTile!=tile||!launcherDrag.active)return;
        HoldLauncherDrag();if(!launcherDrag.active)return;
        MoveLauncherDrag(point);if(!launcherDrag.active)return;
        const auto index=launcherDrag.source;
        const auto destination=LauncherAt(point);
        const bool valid=DragCurrent()&&(dragPointer||GetCapture()==tile);
        const auto revision=dragRevision;
        const auto generation=dragGeneration,list=dragListRevision,epoch=dragEpoch;
        auto result=launcherDrag.Release(destination,valid);
        CancelLauncherDrag();
        if(!operation||!CenterActionLive(generation)||list!=launcherRevision||dragEpoch!=epoch+1||!launcherHoldTimer.Confirmed())return;
        if(result==LauncherRelease::Click){
            if(index<launchers.entries.size())InvokeLauncher(GetParent(tile),launchers.entries[index].action);
        }else if(result==LauncherRelease::Move&&destination&&CanEditLaunchers()&&relayDesktop.CanInteract()){
            const touchtoys::app::LauncherEdit edit{LauncherEditKind::Move,uint32_t(index),{},{},uint32_t(*destination)};
            if(settingsWriter->CommitLauncherEdit(revision,edit)==touchtoys::ipc::SettingsStatus::Ok){
                if(auto config=LoadSettings(manualTest);config&&operation&&CenterActionLive(generation))UpdateLaunchers(config->launchers);
            }else atrium::Log(L"Launcher drag edit rejected or stale");
        }
    }
    static LRESULT CALLBACK LauncherTileProc(HWND tile,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data){
        auto* panel=reinterpret_cast<Panel*>(data);
        if(!panel->shutdownGate.Open()&&msg!=WM_NCDESTROY){
            if(msg==WM_PAINT){PAINTSTRUCT paint{};BeginPaint(tile,&paint);EndPaint(tile,&paint);}
            return 0;
        }
        auto point=[&]{POINT p{LONG(short(LOWORD(lp))),LONG(short(HIWORD(lp)))};ClientToScreen(tile,&p);return p;};
        switch(msg){
        case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP:{
            const auto pointer=GET_POINTERID_WPARAM(wp);
            POINTER_INPUT_TYPE kind{};
            if(!GetPointerType(pointer,&kind)||kind!=PT_TOUCH)break;
            POINTER_INFO info{};
            if(!GetPointerInfo(pointer,&info)||(info.pointerFlags&POINTER_FLAG_CANCELED)){
                if(panel->dragPointer==pointer)panel->CancelLauncherDrag();
                return 0;
            }
            if(msg==WM_POINTERDOWN){
                if(panel->launcherDrag.active)panel->CancelLauncherDrag();
                else if(info.pointerFlags&POINTER_FLAG_PRIMARY)panel->BeginLauncherDrag(tile,info.ptPixelLocation,pointer);
            }else if(panel->dragPointer==pointer&&panel->dragTile==tile){
                if(msg==WM_POINTERUP)panel->EndLauncherDrag(tile,info.ptPixelLocation);
                else panel->MoveLauncherDrag(info.ptPixelLocation);
            }
            return 0;
        }
        case WM_POINTERCAPTURECHANGED:
            if(panel->dragTile==tile&&panel->dragPointer==GET_POINTERID_WPARAM(wp))panel->CancelLauncherDrag();
            return 0;
        case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
            // A handled touch pointer must not be promoted into a second click.
            if((ULONG_PTR(GetMessageExtraInfo())&0xffffff80u)==0xff515780u)return 0;
            SetFocus(tile);panel->BeginLauncherDrag(tile,point());return 0;
        case WM_MOUSEMOVE:
            if(panel->dragTile==tile&&!panel->dragPointer){panel->MoveLauncherDrag(point());return 0;}break;
        case WM_LBUTTONUP:
            if(panel->dragTile==tile&&!panel->dragPointer)panel->EndLauncherDrag(tile,point());return 0;
        case WM_TIMER:
            if(panel->launcherHoldTimer.Matches(tile,wp)){if(panel->dragTile==tile)panel->HoldLauncherDrag();return 0;}break;
        case WM_CAPTURECHANGED:case WM_CANCELMODE:
            if(panel->dragTile==tile)panel->CancelLauncherDrag();break;
        case WM_NCDESTROY:
            if(panel->dragTile==tile)panel->CancelLauncherDrag();RemoveWindowSubclass(tile,LauncherTileProc,id);break;
        }
        return DefSubclassProc(tile,msg,wp,lp);
    }
    void ResetLauncherIcons(bool wanted){
        if(launcherIconRequest)launcherIconRequest->cancelled=true;
        for(auto& loadedIcon:launcherIcons)loadedIcon.Reset();
        launcherIconsWanted=wanted;WakeCenter();
        for(auto tile:launcherTiles)if(tile)InvalidateRect(tile,nullptr,TRUE);
    }
    void RefreshLauncherGrid(){
        launcherPage=LauncherClampPage(launcherPage,launchers.entries.size());
        for(size_t i=0;i<launcherTiles.size();++i){
            HWND tile=launcherTiles[i];if(!tile)continue;
            SendMessageW(tile,WM_CANCELMODE,0,0);
            auto index=LauncherSlot(launcherPage,i,launchers.entries.size());
            if(index){
                const auto& entry=launchers.entries[*index];
                SetWindowTextW(tile,entry.name.c_str());
                EnableWindow(tile,CanEditLaunchers()||CanInvokeLauncher(entry.action));
            }else{SetWindowTextW(tile,L"");EnableWindow(tile,FALSE);}
            ShowWindow(tile,index?SW_SHOW:SW_HIDE);
            InvalidateRect(tile,nullptr,TRUE);
        }
        EnableWindow(launcherPrevious,launcherPage>0);
        EnableWindow(launcherNext,launcherPage+1<LauncherPageCount(launchers.entries.size()));
        if(launchersButton){
            std::wstring label=launcherEditing?touchtoys::app::Tr(L"\u7f16\u8f91\uff0f\u5b8c\u6210"):Tr(L"\u5feb\u6377\u5e94\u7528");
            label+=L" "+std::to_wstring(launcherPage+1)+L"/"+std::to_wstring(LauncherPageCount(launchers.entries.size()));
            SetWindowTextW(launchersButton,label.c_str());
        }
    }
    void ChangeLauncherPage(int delta){
        if(!centerVisible||launcherMenuOpen||!relayDesktop.CanInteract())return;
        auto next=launcherPage;
        if(delta<0&&next>0)--next;
        if(delta>0&&next+1<LauncherPageCount(launchers.entries.size()))++next;
        if(next==launcherPage)return;
        CancelLauncherDrag();launcherPage=next;ResetLauncherIcons(true);RefreshLauncherGrid();
    }
    void PollLauncherIcons(){
        if(launcherIconRequest&&launcherIconRequest->Done()&&launcherIconWorker.Reap()){
            if(LauncherIconsCurrent(*launcherIconRequest,centerGeneration,launcherRevision,launcherPage,centerVisible)&&launcherIconRequest->success){
                launcherIcons=std::move(launcherIconRequest->icons);
                for(auto tile:launcherTiles)if(tile)InvalidateRect(tile,nullptr,TRUE);
            }
            launcherIconRequest.reset();
        }
        if(!launcherIconsWanted||launcherIconRequest||!centerVisible)return;
        launcherIconsWanted=false;
        std::vector<CenterLauncher> entries;
        for(size_t i=0;i<LauncherPageSize;++i)if(auto index=LauncherSlot(launcherPage,i,launchers.entries.size()))entries.push_back(launchers.entries[*index]);
        if(entries.empty())return;
        launcherIconRequest=std::make_shared<LauncherIconRequest>(centerGeneration,launcherRevision,launcherPage);if(!TrackCenter(launcherIconRequest))return;
        FetchLauncherIcons(launcherIconWorker,launcherIconRequest,std::move(entries),launcherResources);
    }
    MaterialKind centerMaterial=MaterialKind::Mica;
    int centerColorMode{};
    bool centerUseSystemAccent=true,centerDark{},centerMediaPlaying{},centerMuted{};
    COLORREF centerCustomAccent=RGB(30,144,255),centerAccent=RGB(30,144,255);
    COLORREF CenterBackground()const noexcept{return centerDark?RGB(32,32,32):RGB(243,243,243);}
    COLORREF CenterCard()const noexcept{return centerDark?RGB(65,65,65):RGB(255,255,255);}
    COLORREF CenterText()const noexcept{return centerDark?RGB(255,255,255):RGB(30,36,44);}
    bool CenterActive(HWND h)const noexcept{
        if(h==wifiButton)return radioValues[0]==RadioValue::On;
        if(h==bluetoothButton)return radioValues[1]==RadioValue::On;
        if(h==energyButton)return energyState==CenterSwitch::On;
        if(h==hotspotButton)return hotspotState==CenterSwitch::On;
        if(h==rotationButton)return rotationState==CenterSwitch::On;
        if(h==mute)return centerMuted;
        return false;
    }
    static void PaintColor(HDC dc,const RECT& r,COLORREF color)noexcept{
        const auto b=GetStockObject(DC_BRUSH);auto old=SetDCBrushColor(dc,color);FillRect(dc,&r,static_cast<HBRUSH>(b));SetDCBrushColor(dc,old);
    }
    void RefreshCenterPalette(HWND hwnd){
        const bool glass=ResolveMaterial(centerMaterial).has_value();
        DWORD light=1,bytes=sizeof(light);
        const auto key=centerMaterial==MaterialKind::Mica||centerMaterial==MaterialKind::Solid?L"AppsUseLightTheme":L"SystemUsesLightTheme";
        RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",key,RRF_RT_REG_DWORD,nullptr,&light,&bytes);
        centerDark=centerColorMode==1||(centerColorMode!=2&&(glass||light==0));
        centerAccent=centerCustomAccent;
        if(centerMaterial==MaterialKind::Mica||centerUseSystemAccent){
            DWORD argb{};BOOL opaque{};if(SUCCEEDED(DwmGetColorizationColor(&argb,&opaque)))centerAccent=RGB((argb>>16)&255,(argb>>8)&255,argb&255);
        }
        BOOL dark=centerDark;DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
        DWM_WINDOW_CORNER_PREFERENCE corner=DWMWCP_ROUND;DwmSetWindowAttribute(hwnd,DWMWA_WINDOW_CORNER_PREFERENCE,&corner,sizeof(corner));
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    }
    const wchar_t* CenterGlyph(HWND h)const noexcept{
        static constexpr const wchar_t* glyphs[]{L"\uE8C6",L"\uEBC6",L"\uE8EF",L"\uE722",L"\uE720",L"\uE9D9",L"\uE1E3",L"\uEFA5",L"\uE765",L"\uE90C",L"\uE90D",L"\uECA5",L"\uEA3A",L"\uE958",L"\uECE9",L"\uE9E9"};
        for(size_t i=0;i<directTools.size();++i)if(h==directTools[i])return glyphs[i];
        if(h==wifiButton)return L"\uE701";if(h==bluetoothButton)return L"\uE702";if(h==energyButton)return L"\uE8BE";if(h==flightButton)return L"\uE709";
        if(h==hotspotButton)return L"\uE88A";if(h==powerButton)return L"\uE7E8";if(h==rotationButton)return L"\uE755";if(h==mute)return L"\uE74F";
        if(h==previousButton)return L"\uE892";if(h==nextButton)return L"\uE893";if(h==playbackButton)return centerMediaPlaying?L"\uE769":L"\uE768";
        return nullptr;
    }
    bool DrawCenterButton(const DRAWITEMSTRUCT& item){
        auto glyph=CenterGlyph(item.hwndItem);if(!glyph)return false;
        RECT r=item.rcItem;const int w=r.right-r.left,h=r.bottom-r.top;if(w<=0||h<=0)return true;
        const bool selected=(item.itemState&ODS_SELECTED)!=0,disabled=(item.itemState&ODS_DISABLED)!=0;
        const bool active=CenterActive(item.hwndItem);
        const bool hot=(item.itemState&ODS_HOTLIGHT)!=0;
        COLORREF base=active?centerAccent:CenterCard();
        if(selected||hot){auto blend=[&](int n){return centerDark?(std::min)(255,n+24):(std::max)(0,n-20);};base=RGB(blend(GetRValue(base)),blend(GetGValue(base)),blend(GetBValue(base)));}
        PaintColor(item.hDC,r,base);
        SetBkMode(item.hDC,TRANSPARENT);SetTextColor(item.hDC,disabled?(centerDark?RGB(130,130,130):RGB(145,145,145)):(active?RGB(255,255,255):CenterText()));
        LauncherFont font(CreateFontW(-(std::max)(1,MulDiv((std::min)(w,h),20,50)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe MDL2 Assets"),launcherResources);
        bool drawn=false;if(font.value){auto old=SelectObject(item.hDC,font.value);if(old&&old!=HGDI_ERROR){WORD index{};if(GetGlyphIndicesW(item.hDC,glyph,1,&index,GGI_MARK_NONEXISTING_GLYPHS)!=GDI_ERROR&&index!=0xffff){DrawTextW(item.hDC,glyph,1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);drawn=true;}if(SelectObject(item.hDC,old)!=font.value)launcherResources->fault.store(true);}}
        if(!drawn){wchar_t label[128]{};GetWindowTextW(item.hwndItem,label,128);DrawTextW(item.hDC,label,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);}
        if(item.itemState&ODS_FOCUS){InflateRect(&r,-3,-3);DrawFocusRect(item.hDC,&r);}return true;
    }
    bool DrawLauncherTile(const DRAWITEMSTRUCT& item){
        auto it=std::find(launcherTiles.begin(),launcherTiles.end(),item.hwndItem);
        if(it==launcherTiles.end())return false;
        size_t slot=size_t(it-launcherTiles.begin());
        const auto index=LauncherSlot(launcherPage,slot,launchers.entries.size());
        auto rect=item.rcItem;
        PaintColor(item.hDC,rect,item.itemState&ODS_SELECTED?centerAccent:CenterBackground());
        if(!index)return true;
        const auto& entry=launchers.entries[*index];
        const int width=rect.right-rect.left,height=rect.bottom-rect.top;
        if(width<=0||height<=0)return true;
        const int size=(std::max)(1,MulDiv((std::min)(width,height),30,68));
        auto tileIcon=launcherIcons[slot].value;
        SetBkMode(item.hDC,TRANSPARENT);
        SetTextColor(item.hDC,item.itemState&ODS_SELECTED?RGB(255,255,255):CenterText());
        if(!tileIcon){
            const auto glyph=LauncherFallbackGlyph(entry);
            LauncherFont font(CreateFontW(-size,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe MDL2 Assets"),launcherResources);
            bool drawn=false;
            if(font.value){
                auto old=SelectObject(item.hDC,font.value);
                if(old&&old!=HGDI_ERROR){
                    std::array<WORD,8> indices{};
                    if(!glyph.empty()&&glyph.size()<=indices.size()&&GetGlyphIndicesW(item.hDC,glyph.c_str(),int(glyph.size()),indices.data(),GGI_MARK_NONEXISTING_GLYPHS)!=GDI_ERROR&&
                       std::none_of(indices.begin(),indices.begin()+glyph.size(),[](WORD value){return value==0xffff;})){
                        RECT gr{rect.left,rect.top+3,rect.right,rect.top+3+size};
                        DrawTextW(item.hDC,glyph.c_str(),int(glyph.size()),&gr,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
                        drawn=true;
                    }
                    if(SelectObject(item.hDC,old)!=font.value)launcherResources->fault.store(true);
                }
            }
            if(!drawn)tileIcon=LoadIconW(nullptr,IDI_APPLICATION);
        }
        if(tileIcon)DrawIconEx(item.hDC,rect.left+(width-size)/2,rect.top+3,tileIcon,size,size,0,nullptr,DI_NORMAL);
        RECT text{rect.left+2,rect.top+size+5,rect.right-2,rect.bottom-2};
        LauncherFont caption(CreateFontW(-(std::max)(1,MulDiv(height,10,68)),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,L"Segoe UI"),launcherResources);
        auto oldCaption=caption.value?SelectObject(item.hDC,caption.value):nullptr;
        DrawTextW(item.hDC,entry.name.c_str(),-1,&text,DT_CENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        if(oldCaption&&oldCaption!=HGDI_ERROR&&SelectObject(item.hDC,oldCaption)!=caption.value)launcherResources->fault.store(true);
        if(launcherEditing){RECT outline=rect;InflateRect(&outline,-1,-1);FrameRect(item.hDC,&outline,GetSysColorBrush(COLOR_HIGHLIGHT));}
        if(launcherDrag.active&&launcherDrag.editing&&(*index==launcherDrag.source||(dragTarget&&*index==*dragTarget))){
            RECT outline=rect;InflateRect(&outline,-3,-3);FrameRect(item.hDC,&outline,GetSysColorBrush(COLOR_HIGHLIGHT));InflateRect(&outline,-1,-1);FrameRect(item.hDC,&outline,GetSysColorBrush(COLOR_HIGHLIGHT));
        }
        if(item.itemState&ODS_FOCUS){InflateRect(&rect,-2,-2);DrawFocusRect(item.hDC,&rect);}
        return true;
    }
    bool CanInvokeLauncher(const touchtoys::input::CustomAction& action)const noexcept{
        return action.kind==touchtoys::input::CustomKind::Launch||
            (launcherFocus.Valid()&&KeyboardLauncherSupported(action));
    }
    void InvokeLauncher(HWND hwnd,touchtoys::input::CustomAction action){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        const auto generation=centerGeneration;
        if(!CenterActionLive(generation)||launcherMenuOpen||launcherEditing||!CanInvokeLauncher(action))return;
        auto latest=LoadSettings(manualTest);
        if(!operation||!CenterActionLive(generation))return;
        if(!latest||latest->launchers!=launchers){if(latest)UpdateLaunchers(latest->launchers);return;}
        if(action.kind==touchtoys::input::CustomKind::Launch){
            Hide(hwnd);
            if(operation&&CenterHiddenActionLive(generation,hwnd)&&!touchtoys::input::ExecuteCustom(action))atrium::Log(L"Native launcher activation failed");
            return;
        }
        const auto target=launcherFocus;
        auto current=GetForegroundWindow();
        if((current!=hwnd&&current!=target.window)||!LauncherFocusMatches(target,ReadLauncherFocus(target.window),relayDesktop.CanInteract())){
            atrium::Log(L"Native launcher shortcut refused: target no longer valid");return;
        }
        if(!operation||!CenterActionLive(generation))return;
        if(current==hwnd)SetForegroundWindow(target.window);
        if(!CenterActionLive(generation)&&!CenterHiddenActionLive(generation,hwnd))return;
        Hide(hwnd);
        bool cleanup=true;
        if(operation&&CenterHiddenActionLive(generation,hwnd)&&!SendLauncherShortcut(target,action,[&]{return bool(operation)&&CenterHiddenActionLive(generation,hwnd);},cleanup))atrium::Log(L"Native launcher shortcut refused or delivery incomplete");
        if(!cleanup)shutdownEvidence.Record(ShutdownPart::Actions,false);
    }
    bool InvokeLauncherTile(HWND hwnd,HWND tile){
        auto it=std::find(launcherTiles.begin(),launcherTiles.end(),tile);
        if(it==launcherTiles.end()||!tile)return false;
        if(!centerVisible||launcherMenuOpen||!relayDesktop.CanInteract())return true;
        auto index=LauncherSlot(launcherPage,size_t(it-launcherTiles.begin()),launchers.entries.size());
        if(!index)return true;
        InvokeLauncher(hwnd,launchers.entries[*index].action);
        return true;
    }
    void UpdateLaunchers(const CenterLaunchers& value){
        if(launchers!=value){CancelLauncherDrag();launchers=value;++launcherRevision;ResetLauncherIcons(centerVisible);if(launchers.incomplete)launcherEditing=false;}
        RefreshLauncherGrid();
    }
    void EditLauncher(HWND hwnd,const CenterLaunchers& shown,uint32_t command){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        using namespace touchtoys::ipc;
        const auto generation=centerGeneration;
        if(!settingsWriter||launcherMenuOpen||!CenterActionLive(generation))return;
        const auto [frame,raw]=settingsWriter->ReadForEdit();
        if(frame.code!=uint32_t(SettingsStatus::Ok))return;
        CenterLaunchers current;
        try{
            auto bytes=raw;if(bytes.starts_with("\xEF\xBB\xBF"))bytes.erase(0,3);
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(bytes));
            if(!root.Size())return;
            current=ReadCenterLaunchers(root);
        }catch(...){return;}
        if(!operation||!CenterActionLive(generation))return;
        if(current.incomplete||current!=shown){
            LifecycleMessageBox(hwnd,touchtoys::app::Tr(L"\u5feb\u6377\u9879\u5217\u8868\u5df2\u66f4\u6539\u6216\u542b\u4e0d\u652f\u6301\u7684\u9879\u76ee\u3002\u8bf7\u91cd\u65b0\u6253\u5f00\u83dc\u5355\u6216\u4f7f\u7528\u8bbe\u7f6e\u7f16\u8f91\u3002"),L"TouchToys",MB_OK|MB_ICONWARNING);return;
        }
        launcherMenuOpen=true;
        auto edit=command==4?touchtoys::ui::PickLauncherFile(hwnd):command==5?touchtoys::ui::PickInstalledApp(hwnd,current,installedAppsWorker):command==7?touchtoys::ui::PickLauncherProperties(hwnd):touchtoys::ui::PickLauncherOperation(hwnd,current,command-1000);
        launcherMenuOpen=false;
        if(!operation||!edit||!IsWindow(hwnd)||!CenterActionLive(generation)||!settingsWriter)return;
        const auto result=settingsWriter->CommitLauncherEdit(frame.revision,*edit);
        if(!operation||!CenterActionLive(generation))return;
        if(result!=SettingsStatus::Ok){
            LifecycleMessageBox(hwnd,result==SettingsStatus::Stale?touchtoys::app::Tr(L"\u7f16\u8f91\u671f\u95f4\u8bbe\u7f6e\u5df2\u66f4\u6539\u3002\u8bf7\u91cd\u65b0\u6253\u5f00\u5feb\u6377\u9879\u83dc\u5355\u3002"):touchtoys::app::Tr(L"\u5feb\u6377\u9879\u7f16\u8f91\u5931\u8d25\uff08\u91cd\u590d\u3001\u4e0d\u652f\u6301\u7684\u9879\u76ee\u6216\u5199\u5165\u9519\u8bef\uff09\u3002"),L"TouchToys",MB_OK|MB_ICONWARNING);
        }else if(auto config=LoadSettings(manualTest))UpdateLaunchers(config->launchers);
    }
    bool ToolAllowed(CenterTool tool)noexcept{
        return shutdownGate.Open()&&CenterToolAllowed(tool,launcherFocus.Valid(),OverlayDisplayAllowed(),
            bool(nativePad),bool(nativeBall),bool(nativeArk),bool(nativeDial),bool(nativeGamepad));
    }
    static constexpr std::array<CenterTool,16> DirectTools{CenterTool::Screenshot,CenterTool::Cast,CenterTool::Calculator,CenterTool::Camera,CenterTool::Recorder,CenterTool::TaskManager,CenterTool::SingleClick,CenterTool::Touchpad,CenterTool::TouchKeyboard,CenterTool::Stage,CenterTool::Overview,CenterTool::Ark,CenterTool::Ball,CenterTool::Dial,CenterTool::Gamepad,CenterTool::AppSettings};
    static constexpr const wchar_t* DirectNames[]{L"\u622a\u56fe",L"\u6295\u5c4f",L"\u8ba1\u7b97\u5668",L"\u76f8\u673a",L"\u5f55\u97f3",L"\u4efb\u52a1\u7ba1\u7406\u5668",L"\u5355\u51fb\u6253\u5f00\u9879\u76ee",L"TT \u89e6\u63a7\u677f",L"\u7cfb\u7edf\u89e6\u6478\u952e\u76d8",L"\u53f0\u524d\u8c03\u5ea6",L"\u7a97\u53e3\u603b\u89c8",L"\u5feb\u6377\u65b9\u821f",L"\u60ac\u6d6e\u5706\u7403",L"\u865a\u62df Dial",L"\u6447\u6746\u548c\u6309\u94ae",L"\u5e94\u7528\u8bbe\u7f6e"};
    void OpenCenterTools(HWND hwnd,UINT direct=0,HWND source=nullptr){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        const auto generation=centerGeneration;
        if(launcherMenuOpen||launcherEditing||!CenterActionLive(generation))return;
        CancelLauncherDrag();
        const auto single=ReadSingleClick();
        if(!operation||!CenterActionLive(generation))return;
        UINT selected=direct;RECT bounds{};GetWindowRect(source?source:centerToolsButton,&bounds);
        if(!direct){
        auto menu=CreatePopupMenu();if(!menu)return;
        auto add=[&](CenterTool tool,const wchar_t* label,UINT flags=0){
            AppendMenuW(menu,MF_STRING|flags|(ToolAllowed(tool)?MF_ENABLED:MF_GRAYED),UINT_PTR(tool),Tr(label));
        };
        add(CenterTool::Screenshot,L"\u622a\u56fe");add(CenterTool::Cast,L"\u6295\u5c4f");
        add(CenterTool::Calculator,L"\u8ba1\u7b97\u5668");add(CenterTool::Camera,L"\u76f8\u673a");
        add(CenterTool::Recorder,L"\u5f55\u97f3");add(CenterTool::TaskManager,L"\u4efb\u52a1\u7ba1\u7406\u5668");
        add(CenterTool::SystemSettings,L"\u7cfb\u7edf\u8bbe\u7f6e");
        add(CenterTool::SingleClick,L"\u5355\u51fb\u6253\u5f00\u9879\u76ee",single?MF_CHECKED:MF_UNCHECKED);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        add(CenterTool::TouchKeyboard,L"\u7cfb\u7edf\u89e6\u6478\u952e\u76d8");
        add(CenterTool::Touchpad,L"TT \u89e6\u63a7\u677f");
        add(CenterTool::Ball,L"\u60ac\u6d6e\u5706\u7403");add(CenterTool::Ark,L"\u5feb\u6377\u65b9\u821f");
        add(CenterTool::Dial,L"\u865a\u62df Dial");add(CenterTool::Gamepad,L"\u6447\u6746\u548c\u6309\u94ae");
        add(CenterTool::Stage,L"\u53f0\u524d\u8c03\u5ea6");add(CenterTool::Overview,L"\u7a97\u53e3\u603b\u89c8");
        add(CenterTool::AppSettings,L"\u5e94\u7528\u8bbe\u7f6e");
        launcherMenuOpen=true;
        selected=operation&&CenterActionLive(generation)?TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_BOTTOMALIGN,bounds.left,bounds.top,0,hwnd,nullptr):0;
        launcherMenuOpen=false;if(!DestroyMenu(menu))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        auto tool=CenterTool(selected);
        if(!operation||!selected||!IsWindow(hwnd)||!CenterActionLive(generation)||!ToolAllowed(tool))return;
        if(auto chord=CenterToolChord(tool);chord.Valid()){
            const auto target=launcherFocus;const auto foreground=GetForegroundWindow();
            if((foreground!=hwnd&&foreground!=target.window)||!LauncherFocusMatches(target,ReadLauncherFocus(target.window),relayDesktop.CanInteract()))return;
            if(!operation||!CenterActionLive(generation))return;
            if(foreground==hwnd)SetForegroundWindow(target.window);
            if(!CenterActionLive(generation)&&!CenterHiddenActionLive(generation,hwnd))return;
            Hide(hwnd);
            bool cleanup=true;
            if(operation&&CenterHiddenActionLive(generation,hwnd)&&!SendLauncherShortcut(target,chord,[&]{return bool(operation)&&CenterHiddenActionLive(generation,hwnd);},cleanup))atrium::Log(L"Native control center tool shortcut refused or incomplete");
            if(!cleanup)shutdownEvidence.Record(ShutdownPart::Actions,false);
            return;
        }
        if(tool==CenterTool::SingleClick){
            if(!ToggleSingleClick(single,[&]{return bool(operation)&&CenterActionLive(generation);})&&CenterActionLive(generation))SetWindowTextW(status,touchtoys::app::Tr(L"\u672a\u80fd\u66f4\u6539\u8d44\u6e90\u7ba1\u7406\u5668\u5355\u51fb\u8bbe\u7f6e"));
            return;
        }
        POINT origin{bounds.left,bounds.top};
        Hide(hwnd);
        if(!operation||!CenterHiddenActionLive(generation,hwnd))return;
        if(auto uri=CenterToolUri(tool)){
            if(!touchtoys::input::ExecuteCustom({touchtoys::input::CustomKind::Launch,uri,{}}))atrium::Log(L"Native control center tool launch failed");
            return;
        }
        using touchtoys::input::IndicatorCommand;
        switch(tool){
        case CenterTool::TaskManager:{
            auto target=CenterTaskManagerPath();
            if(!target.empty()&&operation&&CenterHiddenActionLive(generation,hwnd)&&!touchtoys::input::ExecuteCustom({touchtoys::input::CustomKind::Launch,target,{}}))atrium::Log(L"Task Manager launch failed");
            break;
        }
        case CenterTool::AppSettings:OpenSettings(hwnd);break;
        case CenterTool::TouchKeyboard:
            if(!touchtoys::input::ToggleTouchKeyboard([&]{return bool(operation)&&CenterHiddenActionLive(generation,hwnd);}))atrium::Log(L"Touch keyboard unavailable");
            break;
        case CenterTool::Touchpad:if(ToolAllowed(tool))DispatchBuiltin(hwnd,IndicatorCommand::Touchpad,origin);break;
        case CenterTool::Ball:if(ToolAllowed(tool))DispatchBuiltin(hwnd,IndicatorCommand::BallToggle,origin);break;
        case CenterTool::Ark:if(ToolAllowed(tool))DispatchBuiltin(hwnd,IndicatorCommand::ArkToggle,origin);break;
        case CenterTool::Dial:if(ToolAllowed(tool))DispatchBuiltin(hwnd,IndicatorCommand::VirtualDial,origin);break;
        case CenterTool::Gamepad:if(ToolAllowed(tool))DispatchBuiltin(hwnd,IndicatorCommand::Gamepad,origin);break;
        case CenterTool::Stage:DispatchBuiltin(hwnd,IndicatorCommand::Stage,origin);break;
        case CenterTool::Overview:DispatchBuiltin(hwnd,IndicatorCommand::Overview,origin);break;
        default:break;
        }
    }
    void OpenLauncherMenu(HWND hwnd){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        const auto generation=centerGeneration;
        if(launcherMenuOpen||!CenterActionLive(generation))return;
        if(launcherEditing){SetLauncherEditing(false);return;}
        CancelLauncherDrag();
        auto snapshot=launchers;auto revision=launcherRevision;
        HMENU menu=CreatePopupMenu();if(!menu)return;
        if(snapshot.entries.empty())AppendMenuW(menu,MF_STRING|MF_GRAYED,1,Tr(L"\u6682\u65e0\u5e94\u7528"));
        for(size_t i=0;i<snapshot.entries.size();++i){
            const auto& item=snapshot.entries[i];
            auto label=LauncherMenuLabel(item.name);
            if(item.action.kind!=touchtoys::input::CustomKind::Launch)label+=std::wstring(L" [")+Tr(L"\u5feb\u6377\u952e")+L"]";
            AppendMenuW(menu,MF_STRING|(CanInvokeLauncher(item.action)?MF_ENABLED:MF_GRAYED),UINT_PTR(100+i),label.c_str());
        }
        if(snapshot.incomplete)AppendMenuW(menu,MF_STRING|MF_GRAYED,2,touchtoys::app::Tr(L"\u90e8\u5206\u9879\u76ee\u4e0d\u53ef\u7528"));
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(settingsWriter&&!snapshot.incomplete?MF_ENABLED:MF_GRAYED),5,touchtoys::app::Tr(L"\u6dfb\u52a0\u5df2\u5b89\u88c5\u5e94\u7528\u2026"));
        AppendMenuW(menu,MF_STRING|(settingsWriter&&!snapshot.incomplete?MF_ENABLED:MF_GRAYED),4,touchtoys::app::Tr(L"\u6dfb\u52a0\u5e94\u7528\u6587\u4ef6\u2026"));
        AppendMenuW(menu,MF_STRING|(settingsWriter&&!snapshot.incomplete?MF_ENABLED:MF_GRAYED),7,touchtoys::app::Tr(L"\u6dfb\u52a0\u952e\u76d8\u5feb\u6377\u952e\u2026"));
        if(settingsWriter&&!snapshot.incomplete&&!snapshot.entries.empty()){
            HMENU edit=CreatePopupMenu();
            if(edit){
                for(size_t i=0;i<snapshot.entries.size();++i){
                    auto label=LauncherMenuLabel(snapshot.entries[i].name);
                    AppendMenuW(edit,MF_STRING,UINT_PTR(1000+i),label.c_str());
                }
                if(!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(edit),touchtoys::app::Tr(L"\u7f16\u8f91\u5feb\u6377\u9879\u2026")))DestroyMenu(edit);
            }
        }
        AppendMenuW(menu,MF_STRING|(CanEditLaunchers()?MF_ENABLED:MF_GRAYED),6,touchtoys::app::Tr(L"\u6392\u5217\u5feb\u6377\u9879\u2026"));
        AppendMenuW(menu,MF_STRING,3,Tr(L"\u8bbe\u7f6e"));
        RECT rect{};GetWindowRect(launchersButton,&rect);
        launcherMenuOpen=true;
        auto selected=operation&&CenterActionLive(generation)?TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_BOTTOMALIGN,rect.left,rect.top,0,hwnd,nullptr):0;
        launcherMenuOpen=false;if(!DestroyMenu(menu))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(!operation||!IsWindow(hwnd)||!CenterActionLive(generation)||revision!=launcherRevision)return;
        if(selected==3){Hide(hwnd);if(operation&&CenterHiddenActionLive(generation,hwnd))OpenSettings(hwnd);return;}
        if(selected==6){SetLauncherEditing(true);return;}
        if(selected==4||selected==5||selected==7||(selected>=1000&&size_t(selected-1000)<snapshot.entries.size())){EditLauncher(hwnd,snapshot,selected);return;}
        if(selected<100||size_t(selected-100)>=snapshot.entries.size())return;
        InvokeLauncher(hwnd,snapshot.entries[selected-100].action);
    }
    void InvalidateArtwork(bool wanted){
        ++artworkRevision;
        if(artworkRequest)artworkRequest->cancelled=true;
        artwork={};artworkWanted=wanted;WakeCenter();
        if(artworkControl)InvalidateRect(artworkControl,nullptr,TRUE);
    }
    void PollArtwork(){
        if(artworkRequest&&artworkRequest->Done()){
            if(ArtworkCurrent(*artworkRequest,centerGeneration,artworkRevision,centerVisible)){
                artwork=artworkRequest->success?std::move(artworkRequest->pixels):ArtworkPixels{};
                InvalidateRect(artworkControl,nullptr,TRUE);
            }
            artworkRequest.reset();
        }
        if(artworkWanted&&!artworkRequest&&centerVisible&&media.selected){
            artworkWanted=false;
            artworkRequest=std::make_shared<ArtworkRequest>(centerGeneration,artworkRevision);if(!TrackCenter(artworkRequest))return;
            LaunchCenterCoroutine(centerDrain,FetchArtwork,artworkRequest,media.selected);
        }
    }
    bool DrawArtwork(const DRAWITEMSTRUCT& item){
        if(item.hwndItem!=artworkControl)return false;
        auto rect=item.rcItem;
        PaintColor(item.hDC,rect,CenterCard());
        if(!artwork.Valid())return true;
        const int width=rect.right-rect.left,height=rect.bottom-rect.top;
        if(width<=0||height<=0)return true;
        const double artScale=(std::max)(double(width)/artwork.w,double(height)/artwork.h);
        const int w=(std::max)(1,int(artwork.w*artScale)),h=(std::max)(1,int(artwork.h*artScale));
        BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth=LONG(artwork.w);bitmap.bmiHeader.biHeight=-LONG(artwork.h);
        bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
        SetStretchBltMode(item.hDC,HALFTONE);
        StretchDIBits(item.hDC,rect.left+(width-w)/2,rect.top+(height-h)/2,w,h,0,0,int(artwork.w),int(artwork.h),
            artwork.bgra.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
        return true;
    }
    HWND wifiButton{}, bluetoothButton{}, playbackButton{}, previousButton{}, nextButton{};
    HWND brightness{},brightnessLabel{},hotspotButton{},energyButton{},flightButton{},rotationButton{};
    std::shared_ptr<BrightnessRequest> brightnessRequest;
    std::shared_ptr<HotspotRequest> hotspotRead;
    std::shared_ptr<CenterRequest> hotspotAction;
    std::optional<int> brightnessLevel,brightnessQueued;
    uint64_t brightnessDue{},nextBrightnessRead{},nextSwitchRead{};
    bool brightnessWrite{};
    CenterSwitch hotspotState{CenterSwitch::Unknown},energyState{CenterSwitch::Unknown},rotationState{CenterSwitch::Unknown};
    static constexpr UINT_PTR CenterControlsTimer=409;
    CenterControlTimerSet centerTimer;
    uint64_t centerGeneration{},nextRadioRead{};
    std::shared_ptr<CenterWake> centerWake=std::make_shared<CenterWake>();
    template<class Request> bool TrackCenter(std::shared_ptr<Request>& request){
        if(!CenterInteractive()){request.reset();return false;}
        request->shutdownTicket=centerDrain.Admit();
        if(!request->shutdownTicket){request.reset();return false;}
        request->wake=centerWake;return true;
    }
    HWND centerOwner{};
    uint64_t centerTimerDue{};
    bool centerPolling_{},radioDirty_{};
    CenterTransition centerTransition;
    using CenterRadio=winrt::Windows::Devices::Radios::Radio;
    std::array<CenterRadio,2> watchedRadios{nullptr,nullptr};
    using RadioInterface=winrt::Windows::Devices::Radios::IRadio;
    using PowerInterface=winrt::Windows::System::Power::IPowerManagerStatics;
    using NetworkInterface=winrt::Windows::Networking::Connectivity::INetworkInformationStatics;
    std::array<CheckedSubscription<RadioInterface,&winrt::impl::abi_t<RadioInterface>::remove_StateChanged>,2> radioEvents;
    CheckedSubscription<PowerInterface,&winrt::impl::abi_t<PowerInterface>::remove_EnergySaverStatusChanged> energyEvents;
    void RevokeRadioEvents()noexcept{for(auto& event:radioEvents)event.Reset();for(auto& radio:watchedRadios)radio=nullptr;}
    bool WatchRadios(const RadioReadRequest& request){
        const auto generation=centerGeneration;
        auto wake=centerWake;
        auto current=[&]{return CenterInteractive()&&generation==centerGeneration;};
        if(!current())return false;
        RevokeRadioEvents();
        if(!current())return false;
        bool complete=true;
        for(size_t i=0;i<request.radios.size();++i){
            if(!current())return false;
            if(!request.radios[i]){complete=false;continue;}
            try{
                auto radio=request.radios[i];
                auto iface=radio.as<RadioInterface>();
                if(!current())return false;
                watchedRadios[i]=radio;
                const bool subscribed=radioEvents[i].Subscribe(std::move(iface),[wake,this](const auto& source){
                    return source.StateChanged(TrackedCallback(centerDrain,[wake](auto const&,auto const&){wake->Signal(CenterRadioChanged);}));
                });
                if(!subscribed)complete=false;
                // Read again after registration, closing enumeration-to-subscription race.
                if(!current())return false;
                const auto value=RadioValueFor(radio.State());
                if(!current())return false;
                radioValues[i]=value;
            }catch(...){complete=false;}
        }
        return complete;
    }
    void WakeCenter()noexcept{if(centerVisible&&centerWake)centerWake->Signal(CenterWorkChanged);}
    void ArmCenter(HWND hwnd,uint64_t now){
        if(!CenterInteractive())return;
        auto due=now+CenterSafetyMs;
        if(!radioRead&&!radioAction)CenterEarlier(due,nextRadioRead);
        if(!brightnessRequest)CenterEarlier(due,brightnessQueued?brightnessDue:nextBrightnessRead);
        CenterEarlier(due,nextSwitchRead);
        if(centerTimerDue&&centerTimerDue<=due)return;
        const UINT delay=UINT(std::clamp<uint64_t>(due>now?due-now:1,1,CenterSafetyMs));
        // Re-arm with a fresh ID: an already queued tick cannot execute a new deadline.
        if(centerTimer.Stop(CenterControlsTimer)&&centerTimer.Arm(hwnd,CenterControlsTimer,delay)){centerTimerDue=due;return;}
        shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        Hide(hwnd);atrium::Log(L"Native center scheduler failed");
    }
    bool centerVisible{},centerControlsTimerActive{};
    std::shared_ptr<RadioReadRequest> radioRead;
    std::shared_ptr<CenterRequest> radioAction,mediaAction;
    RadioCommand radioCommand{};
    MediaSource::Session mediaActionSession{nullptr};
    std::array<RadioValue,2> radioValues{RadioValue::Unknown,RadioValue::Unknown};

    void RefreshSystemButtons(){
        auto label=[&](HWND control,const wchar_t* name,CenterSwitch state,bool settings){
            std::wstring value=Tr(name);
            if(state==CenterSwitch::On||state==CenterSwitch::Off){value+=L" ";value+=Tr(state==CenterSwitch::On?L"\u5f00\u542f":L"\u5173\u95ed");}
            else if(state==CenterSwitch::Unavailable)value+=L" \u2014";
            if(settings)value+=L" \u2026";
            SetWindowTextW(control,value.c_str());InvalidateRect(control,nullptr,FALSE);
        };
        label(hotspotButton,L"\u79fb\u52a8\u70ed\u70b9",hotspotState,false);
        label(energyButton,L"\u8282\u80fd\u6a21\u5f0f",energyState,true);
        label(rotationButton,L"\u65cb\u8f6c\u9501\u5b9a",rotationState,true);
        label(flightButton,L"\u98de\u884c\u6a21\u5f0f",CenterSwitch::Unknown,true);
        EnableWindow(hotspotButton,centerVisible&&centerControlsTimerActive&&!hotspotAction&&hotspotState!=CenterSwitch::Busy);
        for(auto button:{energyButton,rotationButton,flightButton})EnableWindow(button,centerVisible&&centerControlsTimerActive);
        EnableWindow(brightness,centerVisible&&centerControlsTimerActive&&brightnessLevel.has_value());
        std::wstring text=Tr(L"\u4eae\u5ea6");
        if(brightnessQueued){text+=L" ";text+=std::to_wstring(*brightnessQueued)+L"%";}
        else if(brightnessLevel){text+=L" ";text+=std::to_wstring(*brightnessLevel)+L"%";}
        else text+=L" \u2014";
        SetWindowTextW(brightnessLabel,text.c_str());
    }
    void QueueBrightness(int level){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!CenterInteractive()||!brightnessLevel||!relayDesktop.CanInteract())return;
        brightnessQueued=CenterBrightnessValue(level);brightnessDue=GetTickCount64()+120;
        if(brightnessRequest&&!brightnessWrite)brightnessRequest->cancelled=true;
        RefreshSystemButtons();if(centerOwner)ArmCenter(centerOwner,GetTickCount64());
    }
    void PollCenterSystem(HWND hwnd,uint64_t now){
        const auto generation=centerGeneration;
        auto live=[&]{return CenterInteractive()&&generation==centerGeneration;};
        if(!live())return;
        if(brightnessRequest&&brightnessRequest->Done()&&brightnessWorker.Reap()){
            const bool current=CenterResultCurrent(*brightnessRequest,centerGeneration,true);
            if(current){
                brightnessLevel=brightnessRequest->level;
                if(!brightnessQueued&&brightnessLevel)SendMessageW(brightness,TBM_SETPOS,TRUE,100-*brightnessLevel);
                if(brightnessWrite&&!brightnessRequest->success)atrium::Log(L"Native brightness operation unavailable");
            }
            brightnessRequest.reset();brightnessWrite=false;nextBrightnessRead=current?now+(brightnessLevel?3000:15000):0;
            RefreshSystemButtons();
        }
        if(!live())return;
        if(!brightnessRequest&&relayDesktop.CanInteract()){
            if(brightnessQueued&&now>=brightnessDue){
                const auto target=brightnessQueued;brightnessQueued.reset();brightnessWrite=true;
                brightnessRequest=std::make_shared<BrightnessRequest>(centerGeneration);if(!TrackCenter(brightnessRequest))return;RunCenterBrightness(brightnessWorker,brightnessRequest,target);
            }else if(!brightnessQueued&&now>=nextBrightnessRead){
                brightnessWrite=false;brightnessRequest=std::make_shared<BrightnessRequest>(centerGeneration);if(!TrackCenter(brightnessRequest))return;RunCenterBrightness(brightnessWorker,brightnessRequest,{});
            }
        }
        if(!live())return;
        if(hotspotRead&&hotspotRead->Done()){
            if(CenterResultCurrent(*hotspotRead,centerGeneration,true))hotspotState=hotspotRead->success?hotspotRead->value:CenterSwitch::Unknown;
            hotspotRead.reset();RefreshSystemButtons();
        }
        if(hotspotAction&&hotspotAction->Done()){
            const bool fallback=CenterResultCurrent(*hotspotAction,centerGeneration,true)&&!hotspotAction->success&&relayDesktop.CanInteract();
            hotspotAction.reset();nextSwitchRead=0;RefreshSystemButtons();
            if(fallback&&live())ShellExecuteW(hwnd,L"open",L"ms-settings:network-mobilehotspot",nullptr,nullptr,SW_SHOWNORMAL);
        }
        if(!live())return;
        if(now>=nextSwitchRead){
            nextSwitchRead=now+3000;auto energy=ReadEnergySaver();if(!live())return;
            auto rotation=ReadRotation();if(!live())return;energyState=energy;rotationState=rotation;
            if(!hotspotRead&&!hotspotAction){hotspotRead=std::make_shared<HotspotRequest>(centerGeneration);if(!TrackCenter(hotspotRead))return;LaunchCenterCoroutine(centerDrain,ReadCenterHotspot,hotspotRead);}
            RefreshSystemButtons();
        }
    }
    void StartHotspot(){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!CenterInteractive()||hotspotAction||hotspotState==CenterSwitch::Busy||!relayDesktop.CanInteract())return;
        if(hotspotRead)hotspotRead->cancelled=true;
        hotspotAction=std::make_shared<CenterRequest>(centerGeneration);if(!TrackCenter(hotspotAction))return;
        auto request=hotspotAction;RefreshSystemButtons();
        if(!operation||!CenterInteractive()||!request->Live()){request->Finish(false);return;}
        LaunchCenterCoroutine(centerDrain,ToggleCenterHotspot,request);
    }
    void OpenSystemSwitch(HWND hwnd,const wchar_t* uri){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(operation&&CenterInteractive()&&relayDesktop.CanInteract())ShellExecuteW(hwnd,L"open",uri,nullptr,nullptr,SW_SHOWNORMAL);
    }
    void RefreshRadioButtons(){
        HWND buttons[]{wifiButton,bluetoothButton};
        const wchar_t* names[]{L"Wi-Fi",Tr(L"\u84dd\u7259")};
        for(unsigned i=0;i<2;++i){
            auto value=radioValues[i];std::wstring label=names[i];
                        if(value==RadioValue::On||value==RadioValue::Off){label+=L" ";label+=Tr(value==RadioValue::On?L"\u5f00\u542f":L"\u5173\u95ed");}
            else if(value==RadioValue::Unavailable||value==RadioValue::Disabled){label+=L" \u2014";}
            SetWindowTextW(buttons[i],label.c_str());InvalidateRect(buttons[i],nullptr,FALSE);
            EnableWindow(buttons[i],centerVisible&&centerControlsTimerActive&&!radioAction);
        }
    }
    void RefreshMediaButtons(){
        CenterTransition::Scope transition(centerTransition);
        const auto generation=centerGeneration;
        auto session=media.selected;
        auto caps=CenterMediaCapabilities(session);
        if(!CenterInteractive()||generation!=centerGeneration)return;
        EnableWindow(previousButton,centerVisible&&centerControlsTimerActive&&!mediaAction&&caps.previous);
        EnableWindow(nextButton,centerVisible&&centerControlsTimerActive&&!mediaAction&&caps.next);
        EnableWindow(playbackButton,centerVisible&&centerControlsTimerActive&&!mediaAction&&caps.toggle);
        if(centerMediaPlaying!=caps.playing){centerMediaPlaying=caps.playing;InvalidateRect(playbackButton,nullptr,FALSE);}
        SetWindowTextW(playbackButton,Tr(caps.playing?L"\u6682\u505c":L"\u64ad\u653e"));
    }
    void ReadRadios(){
        if(!centerVisible||radioRead||radioAction)return;
        radioRead=std::make_shared<RadioReadRequest>(centerGeneration);if(!TrackCenter(radioRead))return;
        LaunchCenterCoroutine(centerDrain,ReadCenterRadios,radioRead);
    }
    bool CenterInteractive()const noexcept{return shutdownGate.Open()&&!ModalCancellationSession::Cancelled()&&centerVisible&&centerControlsTimerActive;}
    bool CenterActionLive(uint64_t generation)noexcept{
        return CenterActionCurrent(generation,centerGeneration,CenterInteractive(),relayDesktop.CanInteract());
    }
    bool CenterHiddenActionLive(uint64_t generation,HWND hwnd)noexcept{
        return CenterActionAfterHide(generation,centerGeneration,IsWindowVisible(hwnd)!=FALSE,
            shutdownGate.Open()&&!ModalCancellationSession::Cancelled()&&IsWindow(hwnd)&&relayDesktop.CanInteract());
    }
    void RefreshMedia(HWND,bool propertiesChanged=false){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!CenterInteractive())return;
        const auto generation=centerGeneration;
        auto old=media.selected;
        media.Refresh(mediaLabel);
        if(!operation||!CenterInteractive()||generation!=centerGeneration)return;
        if(old!=media.selected&&mediaAction)mediaAction->cancelled=true;
        if(old!=media.selected||propertiesChanged)InvalidateArtwork(bool(media.selected));
        RefreshMediaButtons();
    }
    void PollCenterControls(HWND hwnd){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        if(!centerVisible||!centerControlsTimerActive||centerPolling_)return;
        if(!relayDesktop.CanInteract()){Hide(hwnd);return;}
        UpdateClock();for(size_t i=0;i<directTools.size();++i)if(directTools[i])EnableWindow(directTools[i],ToolAllowed(DirectTools[i]));
        centerPolling_=true;struct Reset{bool& flag;~Reset(){flag=false;}} reset{centerPolling_};
        const auto generation=centerGeneration;
        auto current=[&]{return operation&&CenterInteractive()&&generation==centerGeneration;};
        const auto flags=centerWake->Take();
        if(flags&(CenterMediaChanged|CenterArtworkChanged)){RefreshMedia(hwnd,(flags&CenterArtworkChanged)!=0);if(!current())return;}
        if(flags&CenterOutputChanged){audioWatch.BindOutput();if(!current())return;}
        if(flags&(CenterOutputChanged|CenterVolumeChanged)){Audio();if(!current())return;}
        if(flags&CenterNetworkChanged){ReadNetwork();if(!current())return;nextSwitchRead=0;nextRadioRead=0;if(radioRead)radioDirty_=true;}
        if(flags&CenterRadioChanged){if(radioRead)radioDirty_=true;nextRadioRead=0;}
        if(flags&CenterPowerChanged)nextSwitchRead=0;
        auto now=GetTickCount64();
        if(radioRead&&radioRead->Done()){
            const bool radioCurrent=CenterResultCurrent(*radioRead,centerGeneration,true);
            bool watched=false;
            if(radioCurrent){
                radioValues=radioRead->success?radioRead->values:std::array{RadioValue::Unknown,RadioValue::Unknown};
                auto result=radioRead;
                if(result->success)watched=WatchRadios(*result);else RevokeRadioEvents();
            }
            if(!operation||!CenterInteractive()||generation!=centerGeneration)return;
            radioRead.reset();RefreshRadioButtons();nextRadioRead=(!radioCurrent||radioDirty_)?now:now+(watched?15000:2000);radioDirty_=false;
        }
        if(radioAction&&radioAction->Done()){
            bool fallback=CenterResultCurrent(*radioAction,centerGeneration,true)&&!radioAction->success;
            radioAction.reset();nextRadioRead=0;RefreshRadioButtons();
            if(fallback&&current())ShellExecuteW(hwnd,L"open",radioCommand==RadioCommand::Wifi?L"ms-settings:network-wifi":L"ms-settings:bluetooth",nullptr,nullptr,SW_SHOWNORMAL);
            if(!current())return;
            ReadNetwork();
            if(!current())return;
        }
        if(mediaAction&&mediaAction->Done()){
            const bool failed=CenterResultCurrent(*mediaAction,centerGeneration,true)&&media.selected==mediaActionSession&&!mediaAction->success;
            mediaAction.reset();mediaActionSession=nullptr;RefreshMedia(hwnd);
            if(!current())return;
            if(failed)SetWindowTextW(mediaLabel,Tr(L"\u64ad\u653e\u63a7\u5236\u4e0d\u53ef\u7528"));
        }
        if(!current())return;
        if(now>=nextRadioRead)ReadRadios();
        if(!current())return;
        PollCenterSystem(hwnd,now);
        if(!current())return;
        PollArtwork();
        if(!current())return;
        PollLauncherIcons();ArmCenter(hwnd,GetTickCount64());
    }
    void StartRadio(RadioCommand command){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!CenterInteractive()||radioAction)return;
        if(radioRead)radioRead->cancelled=true;
        radioAction=std::make_shared<CenterRequest>(centerGeneration);if(!TrackCenter(radioAction))return;radioCommand=command;
        auto request=radioAction;RefreshRadioButtons();
        if(!operation||!CenterInteractive()||!request->Live()){request->Finish(false);return;}
        LaunchCenterCoroutine(centerDrain,ToggleCenterRadio,request,command);
    }
    void StartMedia(MediaCommand command){
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!CenterInteractive()||mediaAction)return;
        const auto generation=centerGeneration;
        auto session=media.selected;
        const auto caps=CenterMediaCapabilities(session);
        if(!operation||!CenterInteractive()||generation!=centerGeneration||mediaAction||session!=media.selected||!MediaCanExecute(caps,command))return;
        mediaAction=std::make_shared<CenterRequest>(generation);if(!TrackCenter(mediaAction))return;mediaActionSession=session;
        auto request=mediaAction;
        RefreshMediaButtons();
        if(!operation||!CenterInteractive()||generation!=centerGeneration||!request->Live()){request->Finish(false);return;}
        LaunchCenterCoroutine(centerDrain,ExecuteCenterMedia,request,std::move(session),command);
    }
    MediaSource media;
    HWND powerButton{};
    AudioWatch audioWatch;
    CheckedSubscription<NetworkInterface,&winrt::impl::abi_t<NetworkInterface>::remove_NetworkStatusChanged> networkEvents;

    void ReadNetwork() {
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        const auto generation=centerGeneration;
        auto current=[&]{return operation&&CenterInteractive()&&generation==centerGeneration;};
        if(!current())return;
        using namespace winrt::Windows::Networking::Connectivity;
        try {
            auto profile = NetworkInformation::GetInternetConnectionProfile();
            if(!current())return;
            if (!profile) { SetWindowTextW(network, Tr(L"网络离线")); return; }
            std::wstring label = profile.IsWlanConnectionProfile() ? L"Wi-Fi" : Tr(L"网络");
            if(!current())return;
            label += L": ";
            auto name=std::wstring(label)+profile.ProfileName().c_str();
            if(current())SetWindowTextW(network,name.c_str());
        } catch (const winrt::hresult_error&) { if(current())SetWindowTextW(network, touchtoys::app::Tr(L"网络不可用")); }
    }

    void CancelCenterWork()noexcept{
        CancelCenterRequests(radioRead,radioAction,mediaAction,brightnessRequest,hotspotRead,hotspotAction,artworkRequest,launcherIconRequest);
        brightnessQueued.reset();artworkWanted=false;launcherIconsWanted=false;
    }
    void StopCenterTimer(HWND)noexcept{
        if(!centerTimer.Stop(CenterControlsTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        centerControlsTimerActive=false;centerTimerDue=0;
    }
    void WatchStatus(HWND hwnd,bool visible){
        if(visible){uiRuntime.Cancel();uiCenterEvents.Stop();ClearUiMedia();RevokeAllPresentations();}
        if(visible&&!shutdownGate.Open())return;
        centerTransition.Request(hwnd,visible);
        if(!centerWake->Close())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        centerVisible=false;centerOwner=nullptr;++centerGeneration;
        StopCenterTimer(hwnd);
        CancelCenterWork();
        ApplyCenterTransition(hwnd);
    }
    void ApplyCenterTransition(HWND hwnd){
        auto requested=centerTransition.Take();
        if(!requested)return;
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        const auto generation=centerGeneration;
        radioDirty_=false;RevokeRadioEvents();energyEvents.Reset();
        InvalidateArtwork(false);ResetLauncherIcons(false);
        media.Stop();networkEvents.Reset();audioWatch.Stop();
        if(generation!=centerGeneration)return;
        if(!*requested||!operation){launcherFocus={};CancelLauncherDrag();launcherEditing=false;return;}
        asyncCoverage.Attempt(AsyncProducer::Center);
        centerWake=std::make_shared<CenterWake>();centerWake->Attach(hwnd);
        centerVisible=true;centerOwner=hwnd;
        auto current=[&]{return operation&&CenterInteractive()&&generation==centerGeneration;};
        ResetLauncherIcons(true);
        if(!operation||!centerVisible||generation!=centerGeneration)return;
        radioValues={RadioValue::Unknown,RadioValue::Unknown};nextRadioRead=0;
        brightnessLevel.reset();nextBrightnessRead=nextSwitchRead=0;
        hotspotState=energyState=rotationState=CenterSwitch::Unknown;
        centerControlsTimerActive=true;
        RefreshRadioButtons();RefreshMediaButtons();RefreshSystemButtons();RefreshLauncherGrid();
        PollCenterControls(hwnd);
        if(!current())return;
        try {
            auto iface=winrt::get_activation_factory<winrt::Windows::System::Power::PowerManager,PowerInterface>();
            if(!current())return;
            energyEvents.Subscribe(std::move(iface),[wake=centerWake,this](const auto& source){
                return source.EnergySaverStatusChanged(TrackedCallback(centerDrain,[wake](auto const&,auto const&){wake->Signal(CenterPowerChanged);}));
            });
        }catch(...){}
        if(!current())return;
        try{audioWatch.Start(centerWake,centerDrain);}catch(...){}
        if(!current())return;
        try {
            using winrt::Windows::Networking::Connectivity::NetworkInformation;
            auto iface=winrt::get_activation_factory<NetworkInformation,NetworkInterface>();
            if(!current())return;
            networkEvents.Subscribe(std::move(iface),[wake=centerWake,this](const auto& source){
                return source.NetworkStatusChanged(TrackedCallback(centerDrain,[wake](auto const&){wake->Signal(CenterNetworkChanged);}));
            });
        } catch (...) {}
        if(!current())return;
        Audio();
        if(!current())return;
        ReadNetwork();
        if(!current())return;
        EnableWindow(playbackButton, FALSE);
        SetWindowTextW(mediaLabel, touchtoys::app::Tr(L"媒体"));
        if(!current())return;
        try { media.Start(centerWake,centerDrain); }
        catch (...) { if(current())SetWindowTextW(mediaLabel, touchtoys::app::Tr(L"媒体暂不可用")); }
    }

    enum class AudioAction { Read, SetLevel, ToggleMute };

    void Audio(AudioAction action = AudioAction::Read) {
        CenterTransition::Scope transition(centerTransition);
        PanelShutdownGate::Operation operation(shutdownGate);
        const auto generation=centerGeneration;
        auto current=[&]{return operation&&CenterInteractive()&&generation==centerGeneration;};
        if(!current())return;
        using touchtoys::app::CenterAudioAction;
        auto state=touchtoys::app::CenterAudio(action==AudioAction::SetLevel?CenterAudioAction::SetLevel:
            action==AudioAction::ToggleMute?CenterAudioAction::ToggleMute:CenterAudioAction::Read,
            action==AudioAction::SetLevel?int(100-SendMessageW(volume,TBM_GETPOS,0,0)):0,current);
        if(!current())return;
        const HRESULT hr=state?S_OK:E_FAIL;
        const bool muted=state&&state->muted;
        const float level=state?float(state->level)/100.f:0.f;
        if(centerMuted!=bool(muted)){centerMuted=bool(muted);InvalidateRect(mute,nullptr,FALSE);}
        EnableWindow(volume, SUCCEEDED(hr));
        EnableWindow(mute, SUCCEEDED(hr));
        SetWindowTextW(mute, FAILED(hr) ? touchtoys::app::Tr(L"无音频输出") : muted ? touchtoys::app::Tr(L"取消静音") : touchtoys::app::Tr(L"静音"));
        SendMessageW(volume, TBM_SETPOS, TRUE, SUCCEEDED(hr) && !muted ? 100-std::lround(level * 100) : 100);
    }
    bool bottomTracking{};
    RECT bottomTarget{};
    int bottomStart{};
    double bottomProgress{};
    int centerEdge=2;
    int centerToken{};
    bool multiCenterOwned{};

    bool BeginBottom(HWND hwnd, POINT origin,int edge=2) {
        if (hybridUi||IsWindowVisible(hwnd) || !trayReady) return false;
        launcherFocus=CaptureLauncherFocus();
        MONITORINFO monitor{sizeof(monitor)};
        const auto targetMonitor=MonitorFromPoint(origin, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoW(targetMonitor, &monitor))
            return false;
        RECT bounds{};
        if (!GetWindowRect(hwnd, &bounds)) return false;
        // Move while hidden first so WM_DPICHANGED applies the destination DPI.
        SetWindowPos(hwnd, nullptr, monitor.rcWork.left, monitor.rcWork.top, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if(!FitCenter(hwnd,targetMonitor,{monitor.rcWork.left,monitor.rcWork.top})||!GetWindowRect(hwnd,&bounds))return false;
        auto work = monitor.rcWork;
        int gap = MulDiv(12, GetDpiForWindow(hwnd), 96);
        int width = bounds.right - bounds.left;
        int x = (edge==0 || (edge!=3 && origin.x < work.left + (work.right-work.left)/2)) ? work.left + gap :
            (std::max)(work.left, work.right-width-gap);
        bottomTarget = ClampCenterRect(work,width,bounds.bottom-bounds.top,{x,work.top+gap},gap);
        centerEdge=edge;
        const bool horizontal=touchtoys::input::CenterHorizontal(edge);
        bottomStart = edge==0?monitor.rcMonitor.left-width:edge==3?monitor.rcMonitor.right:
            edge==2?monitor.rcMonitor.bottom:monitor.rcMonitor.top-(bounds.bottom-bounds.top);
        bottomProgress = 0;
        bottomTracking = true;
        const bool shown=SetWindowPos(hwnd, HWND_TOP, horizontal?bottomStart:bottomTarget.left,horizontal?bottomTarget.top:bottomStart,
            0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)!=FALSE;
        if(!shown||!bottomTracking||!IsWindowVisible(hwnd)){
            bottomTracking=false;launcherFocus={};Hide(hwnd);return false;
        }
        SyncBall(hwnd);return true;
    }

    void PositionBottom(HWND hwnd, double progress) {
        const bool horizontal=touchtoys::input::CenterHorizontal(centerEdge);
        const int value=touchtoys::input::CenterInterpolate(bottomStart,horizontal?bottomTarget.left:bottomTarget.top,progress);
        SetWindowPos(hwnd, nullptr,horizontal?value:bottomTarget.left,horizontal?bottomTarget.top:value,
            0,0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        loop.Host().Invalidate(hwnd);
    }
    bool UpdateBottom(HWND hwnd, int phase, double distance) {
        if (!bottomTracking || phase < 0 || phase > 2 || !std::isfinite(distance)) return false;
        if (phase != 2) {
            bottomProgress = touchtoys::input::CenterProgress(centerEdge,distance,GetDpiForWindow(hwnd)/96.,
                (std::max)(1L,touchtoys::input::CenterHorizontal(centerEdge)?
                    bottomTarget.right-bottomTarget.left:bottomTarget.bottom-bottomTarget.top));
        }
        if (phase == 0) PositionBottom(hwnd, bottomProgress);
        else if (phase == 1 && touchtoys::input::CenterCommit(centerEdge,distance,bottomProgress,false,centerEdge==1 && !multiCenterOwned)) Open(hwnd);
        else Hide(hwnd);
        return true;
    }
    bool EnsureTaskbarJournal() {
        if(taskbarReveal) return true;
        PWSTR local{};
        if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local))) return false;
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> path(local,CoTaskMemFree);
        taskbarReveal=std::make_unique<touchtoys::input::TaskbarReveal>(
            std::filesystem::path(local)/L"TouchAssistant"/L"taskbar-reveal-restore.txt");
        return true;
    }
    // Invoked by the session while holding the exclusive input lease.
    bool StopTaskbarTimer()noexcept{
        taskbarRestorePending=false;
        const bool clean=taskbarTimer.Stop(TaskbarRestoreTimer);
        if(!clean)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        return clean;
    }
    bool RecoverTaskbarOwned(HWND) {
        const bool timerStopped=StopTaskbarTimer();
        // Attempt restoration even if timer removal failed.
        const bool restored=EnsureTaskbarJournal()&&taskbarReveal->Restore();
        return timerStopped&&restored;
    }
    void RestoreTaskbar(HWND) {
        if(!taskbarRestorePending) return;
        if(!stageEdges || !stageEdges->OwnsInput()) {
            StopTaskbarTimer();return;
        }
        if(taskbarReveal && taskbarReveal->Restore()) {
            StopTaskbarTimer();
        }
    }
    void RevealTaskbar(HWND hwnd) {
        if(relayThread && relayThread->Status()==touchtoys::input::RelayThreadStatus::Running) {
            relayThread->RequestTaskbarReveal();return;
        }
        if(!stageEdges || !stageEdges->OwnsInput() || !EnsureTaskbarJournal()) return;
        if(!StopTaskbarTimer()||!taskbarTimer.Arm(hwnd,TaskbarRestoreTimer,4000)){
            shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            // If a previous reveal is still outstanding, recover it while we own the lease.
            if(!taskbarReveal->Restore())shutdownEvidence.Record(ShutdownPart::Taskbar,false);
            return;
        }
        taskbarRestorePending=true;
        taskbarReveal->Reveal();
    }
    bool GestureOverview(HWND hwnd,const touchtoys::input::GesturePacket& p) {
        auto preview=[&](int token,int phase,POINT origin,double progress) {
            if(phase==0) Hide(hwnd);
            return overview.Gesture(token,phase,origin,progress);
        };
        if(p.phase!=3 && !overviewDesktop.CanInteract()) { overviewDispatch.Cancel(preview); return false; }
        if(p.phase==0) {
            if(overview.IsOpen()) return false;
            const auto monitor=MonitorFromPoint({p.x,p.y},MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{sizeof(mi)};
            UINT dpi=96,y=96;
            if(!GetMonitorInfoW(monitor,&mi) || FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dpi,&y))) return false;
            return overviewDispatch.Begin(p,mi.rcMonitor,dpi/96.,GetTickCount64(),preview);
        }
        return overviewDispatch.Sample(p,GetTickCount64(),preview,
            [&]{if(stageEdges) stageEdges->RevealIndicator();else if(relayThread) relayThread->RequestIndicator();},
            [&]{RevealTaskbar(hwnd);},[&]{
                if(!overviewDesktop.CanInteract()) return;
                INPUT keys[2]{};
                keys[0].type=keys[1].type=INPUT_KEYBOARD;
                keys[0].ki.wVk=keys[1].ki.wVk=VK_LWIN;
                keys[1].ki.dwFlags=KEYEVENTF_KEYUP;
                SendInput(2,keys,sizeof(INPUT));
            });
    }
    bool GestureBottom(HWND hwnd, const touchtoys::input::GesturePacket& p) {
        if(p.edge!=1 && p.edge!=2 && p.edge!=4) return false;
        if(p.phase==0) {
            if(!BeginBottom(hwnd,{p.x,p.y},p.edge)) return false;
            centerToken=p.token; return true;
        }
        if(p.token!=centerToken || p.edge!=centerEdge || !bottomTracking) return false;
        if(p.phase>=2) centerToken=0;
        return p.phase>=1 && p.phase<=3 && UpdateBottom(hwnd,p.phase-1,p.distance);
    }
    bool EnsureRelayActions() {
        using namespace touchtoys::input;
        if(!shutdownGate.Open() || !supervisorAdmission.Open() || relayActionsCancelled || !relayThread || relayThread->Status()!=RelayThreadStatus::Running ||
            !relayDesktop.CanInteract()) return false;
        if(!relayActions) {
            shutdownEvidence.Begin(ShutdownPart::Actions);
            auto worker=std::make_unique<ActionWorker>();
            if(!worker->Start(relayThread->ActionPermit(),profileAvailability,relayFastRepeat,supervisorAdmission)){
                shutdownEvidence.Record(ShutdownPart::Actions,false);return false;
            }
            relayActions=std::move(worker);
        }
        return !relayActions->Failed();
    }
    bool QueueRelayCustom(touchtoys::input::CustomAction action,bool appSpecific=false) {
        return EnsureRelayActions() && relayActions->Execute(std::move(action),appSpecific);
    }
    touchtoys::input::ForegroundMonitor foregroundMonitor;
    bool OverlayDisplayAllowed() {
        if(!shutdownGate.Open()||!supervisorAdmission.Open()||relayActionsCancelled||!relayDesktop.CanInteract())return false;
        if(standaloneNative)return reloadSessionNotifications&&!reloadBlocked;
        return relayThread&&relayThread->Status()==touchtoys::input::RelayThreadStatus::Running;
    }
    // A local preview may consume its own gestures without ever requesting OS input.
    bool OverlayLayoutOnly(){return !relayThread&&standaloneNative&&OverlayDisplayAllowed();}
    void RefreshForeground(){
        if(settingsRecording.Active()&&!settingsRecording.Live())StopSettingsRecording();
        if(!OverlayDisplayAllowed())return;
        auto shared=std::make_shared<const touchtoys::input::ForegroundSnapshot>(foregroundMonitor.Read());
        if(foregroundMonitor.Active()&&relayThread)relayThread->PublishForeground(shared);
        const auto& snapshot=*shared;
        if(nativeBall)nativeBall->ForegroundChanged(snapshot);
        if(nativeArk){nativeArk->ApplyForeground(snapshot);if(PresentationHeld(PresentationRole::Ark)&&!nativeArk->GlobalProfile())RevokePresentation(PresentationRole::Ark);}
        if(nativeDial){nativeDial->ApplyForeground(snapshot);if(PresentationHeld(PresentationRole::Dial)&&!nativeDial->GlobalProfile())RevokePresentation(PresentationRole::Dial);}
        if(nativeGamepad){nativeGamepad->ApplyForeground(snapshot);if(PresentationHeld(PresentationRole::Gamepad)&&!nativeGamepad->PresentationValid())RevokePresentation(PresentationRole::Gamepad);}
        if(gameInput.Active()&&gameInputOwner)PostMessageW(gameInputOwner,XboxContextMessage,0,0);
    }
    bool relayActionsCancelled{};
    static constexpr UINT OverlaySyncMessage=WM_APP+74;
    void SyncBall(HWND hwnd) {
        if(!nativeBall && !nativeArk && !nativePad && !nativeDial && !nativeGamepad && !nativeSticks[0] && !nativeSticks[1]) return;
        const bool allowed=OverlayDisplayAllowed();
        const bool suppress=touchtoys::input::BallSuppressed(allowed,IsWindowVisible(hwnd)!=FALSE,stage.IsOpen(),overview.IsOpen());
        if(suppress&&settingsTabletScan.Active())StopSettingsTabletScan();
        if(suppress&&settingsRecording.Active())StopSettingsRecording();
        if(suppress&&gamepadEdit.Active())CancelGamepadEditor(true);
        if(suppress&&AnyPresentationHeld())RevokeAllPresentations();
        if(nativeBall) nativeBall->Suppress(suppress||PresentationSuppressed(PresentationRole::Ball));
        if(nativeArk) nativeArk->Suppress(suppress||PresentationSuppressed(PresentationRole::Ark));
        if(nativePad) nativePad->Suppress(suppress||PresentationSuppressed(PresentationRole::Pad));
        if(nativeDial) nativeDial->Suppress(suppress||PresentationSuppressed(PresentationRole::Dial));
        if(nativeGamepad) nativeGamepad->Suppress(suppress||(!PresentationHeld(PresentationRole::Gamepad)&&Restore(PresentationRole::Gamepad).state==PresentationRestore::State::Fault));
        for(auto& stick:nativeSticks) if(stick) stick->Suppress(suppress);
    }
    void StopRelayTimers()noexcept{
        for(auto id:{PenTimer,XboxTimer,GamepadTimer,DialProfileTimer,ArkProfileTimer})
            if(!relayTimers.Stop(id))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        gamepadWakeQueued=false;
    }
    bool StopTabletObserver(DWORD budget=0,bool requireCompletion=false)noexcept{
        if(!tabletObserver)return true;
        if(!tabletObserver->StopWithin(budget)){
            if(requireCompletion)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            return false;
        }
        const bool clean=tabletObserver->StopConfirmed();
        if(!clean)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        tabletObserver.reset();return clean;
    }
    void CancelRelayActions() {pendingHybridNavigation.Cancel();StopSettingsRecording();CancelGamepadEditor(true);hybridActivation.CancelPending();uiRuntime.Cancel();uiCenterEvents.Stop();ClearUiMedia();RevokeAllPresentations();relayActionsCancelled=true;StopRelayTimers();foregroundMonitor.Stop();if(!foregroundMonitor.StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);StopGameInput();ResetXbox();CancelTabletScan();CancelTabletVerification();StopTabletLease();StopTabletObserver();if(penObserver&&!penObserver->StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);penObserver.reset();penPending.clear();if(relayActions) relayActions->Cancel();if(nativeBall) nativeBall->Suppress(true);if(nativeArk) nativeArk->Suppress(true);if(nativePad) nativePad->Suppress(true);if(nativeDial) nativeDial->Suppress(true);if(nativeGamepad)nativeGamepad->Suppress(true);for(auto& stick:nativeSticks) if(stick) stick->Suppress(true);padBuiltins.clear();}
    void SaveOverlayPatch(std::string patch){
        if(!settingsWriter||!OverlayDisplayAllowed())return;
        if(!settingsWriter->QueueLocalPatch(std::move(patch),overlayEpoch))atrium::Log(L"Native overlay settings queue rejected");
    }
    void PollSettingsErrors(){
        if(settingsWriter&&settingsWriter->TakeLocalFailures())atrium::Log(L"Native overlay settings write failed or superseded");
    }
    void SaveOverlayFlag(const char* operation,bool enabled){
        SaveOverlayPatch(std::string("{\"Version\":2,\"Operation\":\"")+operation+"\",\"Enabled\":"+(enabled?"true":"false")+"}");
    }
    static winrt::Windows::Data::Json::JsonObject OverlayEdit(const wchar_t* op){
        using namespace winrt::Windows::Data::Json;
        JsonObject e;SetNumber(e,L"Version",2);e.SetNamedValue(L"Operation",JsonValue::CreateStringValue(op));return e;
    }
    static void EditTarget(winrt::Windows::Data::Json::JsonObject const& e,std::wstring_view target){
        e.SetNamedValue(L"Target",winrt::Windows::Data::Json::JsonValue::CreateStringValue(winrt::hstring(target)));
    }
    void SaveOverlayEdit(winrt::Windows::Data::Json::JsonObject const& e){SaveOverlayPatch(winrt::to_string(e.Stringify()));}
    static void EditPosition(winrt::Windows::Data::Json::JsonObject const& e,POINT p){SetNumber(e,L"X",p.x);SetNumber(e,L"Y",p.y);}
    void StartBallPreview(HWND hwnd) {
        using namespace touchtoys::input;
        if(!OverlayDisplayAllowed() || nativeBall || !ballPreviewConfig) return;
        auto ball=std::make_unique<touchtoys::ui::BallWindow>();
        ball->ConfigureRender(loop.Host(),ballPreviewGlass,[this]{loop.Wake();});
        ball->SharedGamepadPolling(xboxRequested||gameInputRequested);
        if(gameInputRequested)ball->ConfigureWheelChanged([hwnd]{PostMessageW(hwnd,XboxContextMessage,0,0);});
        if(settingsWriter)ball->ConfigurePersistence([this](POINT p){
            SaveOverlayPatch("{\"Version\":2,\"Operation\":\"BallPosition\",\"X\":"+std::to_string(p.x)+",\"Y\":"+std::to_string(p.y)+"}");
        },[this](bool enabled){SaveOverlayFlag("BallEnabled",enabled);});
        ball->ConfigureInput(ballOutside,std::move(ballPreviewProfiles),profileAvailability,hwnd);
        ball->SetForegroundEventDriven(foregroundMonitor.Active());
        if(ball->Create(GetModuleHandleW(nullptr),std::move(*ballPreviewConfig),[this,hwnd](const BallBinding& binding,POINT origin,bool appSpecific) {
            if(!shutdownGate.Open()||!supervisorAdmission.Open()||relayActionsCancelled||!relayThread || relayThread->Status()!=RelayThreadStatus::Running || !relayDesktop.CanInteract()) return;

            const auto builtin=DecodeIndicator(true,1,binding.command);
            if(builtin!=IndicatorCommand::None) DispatchBuiltin(hwnd,builtin,origin);
            else if(binding.custom.Valid()) QueueRelayCustom(binding.custom,appSpecific);
        },PresentationSuppressed(PresentationRole::Ball))) nativeBall=std::move(ball);
        ballPreviewConfig.reset();SyncBall(hwnd);
    }
    void StartArkPreview(HWND hwnd) {
        using namespace touchtoys::input;
        if(!OverlayDisplayAllowed() || nativeArk || arkPreviewConfig.empty()) return;
        auto ark=std::make_unique<touchtoys::ui::ArkWindow>();
        ark->ConfigureRender(loop.Host(),arkPreviewGlass,[this]{loop.Wake();});
        if(settingsWriter)ark->ConfigurePersistence([this](const ArkProfile& p,POINT pos,int slot){
            using namespace winrt::Windows::Data::Json;
            auto e=OverlayEdit(slot==-1?L"ArkPosition":slot==-2?L"ArkEnabled":slot==-3?L"ArkPinned":L"ArkBubble");EditTarget(e,p.target);
            if(slot==-1)EditPosition(e,pos);
            else if(slot==-2)SetBool(e,L"Enabled",p.enabled);
            else if(slot==-3)SetBool(e,L"Pinned",p.allPinned);
            else if(slot>=0&&size_t(slot)<p.bubbles.size()){
                auto& b=p.bubbles[size_t(slot)];SetNumber(e,L"Index",slot);SetBool(e,L"Pinned",b.pinned);
                SetNumber(e,L"OffsetX",b.x);SetNumber(e,L"OffsetY",b.y);
                e.SetNamedValue(L"FixedX",b.fixed?JsonValue::CreateNumberValue(b.fixed->x):JsonValue::CreateNullValue());
                e.SetNamedValue(L"FixedY",b.fixed?JsonValue::CreateNumberValue(b.fixed->y):JsonValue::CreateNullValue());
            }else return;
            SaveOverlayEdit(e);
        });
        if(ark->Create(GetModuleHandleW(nullptr),std::move(arkPreviewConfig),profileAvailability,[this,hwnd](const ArkEvent& event,const BallBinding* binding,POINT origin,bool appSpecific,HWND target,DWORD pid) {
            constexpr uint64_t owner=0x41524b0000000001ull;
            if(event.kind==ArkEventKind::Release) return !relayActions || relayActions->Release(owner);
            if(OverlayLayoutOnly())return true; // local gesture acknowledgement, no input dispatch
            if(!binding || !binding->enabled || !EnsureRelayActions()) return false;
            if(event.kind==ArkEventKind::Acquire) return relayActions->Acquire(owner,binding->custom.keys,appSpecific,target,pid);
            if(event.kind==ArkEventKind::Invoke) {
                if(!ActionTargetMatches(target,pid)) return false;
                const auto builtin=DecodeIndicator(true,1,binding->command);
                if(builtin!=IndicatorCommand::None) {DispatchBuiltin(hwnd,builtin,origin);return true;}
                if(binding->custom.Valid()) return relayActions->Execute(binding->custom,appSpecific,target,pid);
            }
            return false;
        })) {
            if(foregroundMonitor.Active()||relayTimers.Arm(hwnd,ArkProfileTimer,250)) nativeArk=std::move(ark);
        }
        arkPreviewConfig.clear();SyncBall(hwnd);
    }
    auto PadOutput(HWND hwnd) {
        using namespace touchtoys::input;
        return [this,hwnd](const PadEvent& e,const BallBinding* a,uint64_t owner,std::shared_ptr<const std::atomic_bool> source) {
            if(e.kind==PadEventKind::Up) return !relayActions || relayActions->Release(owner);
            if(OverlayLayoutOnly())return true; // no OS input, do not persist a false output failure
            if(!EnsureRelayActions() || !ActionSourceAllowed(source)) return false;
            if(e.kind==PadEventKind::Move || e.kind==PadEventKind::Wheel) return relayActions->Relative(e.kind==PadEventKind::Wheel,LONG(e.x),LONG(e.y),std::move(source));
            if(e.kind==PadEventKind::Down) return relayActions->Acquire(owner,{e.key},false,nullptr,0,std::move(source));
            if(e.kind==PadEventKind::Click) return relayActions->Execute(CustomAction{CustomKind::Shortcut,{}, {e.key}},false,nullptr,0,std::move(source));
            if(!a || !a->enabled) return true;
            const auto builtin=DecodeIndicator(true,1,a->command);
            if(builtin!=IndicatorCommand::None) {
                if(padBuiltins.size()>=32) return false;
                POINT origin{};GetCursorPos(&origin);padBuiltins.emplace_back(builtin,origin,std::move(source),false,nullptr,0);
                if(!PostMessageW(hwnd,PadBuiltinMessage,0,0)) {padBuiltins.pop_back();return false;}return true;
            }
            return !a->custom.Valid() || relayActions->Execute(a->custom,false,nullptr,0,std::move(source));
        };
    }
    void StartPadPreview(HWND hwnd) {
        using namespace touchtoys::input;
        if(!OverlayDisplayAllowed()) return;
        if(padPreviewConfig && !nativePad) {
            auto pad=std::make_unique<touchtoys::ui::TouchpadWindow>();
            pad->ConfigureRender(loop.Host(),padPreviewGlass,[this]{loop.Wake();});
            if(settingsWriter)pad->ConfigurePersistence([this](POINT p,double w,double h){
                SaveOverlayPatch("{\"Version\":2,\"Operation\":\"PadGeometry\",\"X\":"+std::to_string(p.x)+",\"Y\":"+std::to_string(p.y)+
                    ",\"Width\":"+std::to_string(w)+",\"Height\":"+std::to_string(h)+"}");
            },[this](bool enabled){SaveOverlayFlag("PadEnabled",enabled);});
            if(pad->Create(GetModuleHandleW(nullptr),std::move(*padPreviewConfig),PadOutput(hwnd))) nativePad=std::move(pad);
        }
        if(stickPreviewConfig) for(size_t i=0;i<2;++i) if(!nativeSticks[i]) {
            auto stick=std::make_unique<touchtoys::ui::MouseStickWindow>(i!=0);
            stick->ConfigureRender(loop.Host(),padPreviewGlass,[this]{loop.Wake();});
            if(settingsWriter)stick->ConfigurePersistence([this,i](POINT p){auto e=OverlayEdit(L"StickPosition");SetBool(e,L"Right",i!=0);EditPosition(e,p);SaveOverlayEdit(e);},
                [this,i](bool v){auto e=OverlayEdit(L"StickEnabled");SetBool(e,L"Right",i!=0);SetBool(e,L"Enabled",v);SaveOverlayEdit(e);});
            if(stick->Create(GetModuleHandleW(nullptr),std::move((*stickPreviewConfig)[i]),PadOutput(hwnd))) nativeSticks[i]=std::move(stick);
        }
        padPreviewConfig.reset();stickPreviewConfig.reset();SyncBall(hwnd);
    }
    void StartDialPreview(HWND hwnd) {
        using namespace touchtoys::input;
        if(!OverlayDisplayAllowed() || nativeDial || !dialPreviewConfig) return;
        auto dial=std::make_unique<touchtoys::ui::DialWindow>();
        dial->ConfigureRender(loop.Host(),dialPreviewGlass,[this]{loop.Wake();});
        if(settingsWriter)dial->ConfigurePersistence([this](std::wstring_view target,POINT p){auto e=OverlayEdit(L"DialPosition");EditTarget(e,target);EditPosition(e,p);SaveOverlayEdit(e);});
        if(dial->Create(GetModuleHandleW(nullptr),std::move(*dialPreviewConfig),std::move(dialPreviewProfiles),profileAvailability,
            [this,hwnd](const DialEvent& event,const DialTool& tool,POINT origin,bool appSpecific,HWND target,DWORD pid,std::shared_ptr<const std::atomic_bool> source){
                if(OverlayLayoutOnly())return true; // visual rotation only until input is authorized
                if(!EnsureRelayActions() || !ActionSourceAllowed(source) || !ActionTargetMatches(target,pid)) return false;
                if(event.kind==DialEventKind::Scroll) return relayActions->Relative(true,0,event.wheel,source,appSpecific,target,pid);
                auto binding=event.kind==DialEventKind::Tap?tool.tap:event.direction>0?tool.cw:tool.ccw;
                if(!binding.enabled)return true;
                if(event.kind==DialEventKind::Rotate && tool.preset!=DialPreset::Custom){
                    if(tool.preset==DialPreset::Volume)binding=DialKeys({WORD(event.direction>0?VK_VOLUME_UP:VK_VOLUME_DOWN)});
                    else if(tool.preset==DialPreset::Zoom)binding=DialKeys({VK_CONTROL,WORD(event.direction>0?VK_OEM_PLUS:VK_OEM_MINUS)});
                    else if(tool.preset==DialPreset::Undo)binding=DialKeys({VK_CONTROL,WORD(event.direction>0?'Y':'Z')});
                }
                const int count=event.kind==DialEventKind::Tap?1:std::clamp(event.steps,0,8);
                const auto builtin=DecodeIndicator(true,1,binding.command);
                for(int i=0;i<count;++i){
                    if(builtin!=IndicatorCommand::None){if(padBuiltins.size()>=32)return false;padBuiltins.emplace_back(builtin,origin,source,appSpecific,target,pid);if(!PostMessageW(hwnd,PadBuiltinMessage,0,0)){padBuiltins.pop_back();return false;}}
                    else if(binding.custom.Valid() && !relayActions->Execute(binding.custom,appSpecific,target,pid,source))return false;
                }
                return true;
            })) {if(foregroundMonitor.Active()||relayTimers.Arm(hwnd,DialProfileTimer,250))nativeDial=std::move(dial);}
        dialPreviewConfig.reset();SyncBall(hwnd);
    }
    int XboxContext(HWND hwnd) const {
        if(stage.IsOpen()||overview.IsOpen()||(IsWindowVisible(hwnd)&&GetForegroundWindow()==hwnd))return 2;
        return nativeBall&&nativeBall->WheelOpen()?1:0;
    }
    void RevokeXbox(size_t pad) {
        if(auto& permit=xboxPermits[pad];permit){permit->store(false);permit.reset();}
    }
    void CloseXboxWheel() {
        if(xboxWheelHold&&nativeBall)nativeBall->CloseExternalWheel(xboxWheelHold->session);
        xboxWheelHold.reset();
    }
    void ResetXbox() {
        CloseXboxWheel();
        xboxSamples={};xboxContext=-1;panelGamepad.Reset();navigationOwner=nullptr;navigationSince=0;
        xboxPoller.Reset([](size_t,auto){},[this](size_t p){RevokeXbox(p);});
    }
    void XboxAction(HWND hwnd,size_t pad,touchtoys::input::XboxEvent e,int context) {
        using namespace touchtoys::input;
        if(e.kind!=XboxEventKind::Invoke||e.binding>=xboxBindings.size()||XboxContext(hwnd)!=context||context==2||!EnsureRelayActions())return;
        const auto& binding=xboxBindings[e.binding];
        const auto& a=binding.action;
        if(context==1&&a.command!=L"Wheel")return;
        POINT origin{};if(!GetCursorPos(&origin))return;
        if(!a.command.empty()){
            const auto cmd=DecodeIndicator(true,1,a.command);
            if(cmd==IndicatorCommand::Wheel&&nativeBall){
                SyncBall(hwnd);
                nativeBall->ToggleExternalWheel(origin,binding.confirmWithA);
                if(nativeBall->WheelOpen())nativeBall->PreferWheelGamepad(pad);
                else xboxWheelHold.reset();
                if(nativeBall->WheelOpen()&&binding.trigger==XboxTrigger::LongPress&&binding.cancelOnRelease)
                    xboxWheelHold=XboxWheelHold{pad,binding.mask,nativeBall->WheelSession()};
                return;
            } else if(cmd!=IndicatorCommand::None){DispatchBuiltin(hwnd,cmd,origin);return;}
        }
        if(!a.custom.Valid())return;
        if(!xboxPermits[pad])xboxPermits[pad]=std::make_shared<std::atomic_bool>(true);
        relayActions->Execute(a.custom,false,nullptr,0,xboxPermits[pad]);
    }
    void StopGameInput(){
        if(!relayTimers.Stop(XboxTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        gameInputOwner=nullptr;gameInput.Stop();
        if(!gameInput.ShutdownConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    }
    void FailGameInput(){
        StopGameInput();ResetXbox();xboxRequested=false;
        atrium::Log(L"GameInput event source unavailable or lost input; XInput polling disabled");
    }
    bool XboxAllowed(){
        return xboxRequested&&!relayActionsCancelled&&relayThread&&relayThread->Status()==touchtoys::input::RelayThreadStatus::Running&&relayDesktop.CanInteract();
    }
    HWND NavigationOwner()const noexcept{
        if(auto window=overview.NavigationWindow())return window;
        return stage.NavigationWindow();
    }
    void SyncPanelNavigation(){
        auto owner=NavigationOwner();
        if(owner==navigationOwner)return;
        panelGamepad.Reset();navigationOwner=owner;navigationSince=GetTickCount64();
        if(owner)for(size_t p=0;p<xboxSamples.size();++p)
            (void)panelGamepad.Feed(p,xboxSamples[p],navigationSince);
    }
    void NavigateGameInput(size_t p,uint64_t now){
        using namespace touchtoys::input;
        if(!navigationOwner||NavigationOwner()!=navigationOwner||!XboxAllowed())return;
        if(now<navigationSince){
            // A queued reading from before this window obtained focus must not activate it.
            (void)panelGamepad.Feed(p,std::nullopt,now);
            (void)panelGamepad.Feed(p,xboxSamples[p],now);
            return;
        }
        const auto action=panelGamepad.Feed(p,xboxSamples[p],now);
        if(action==Nav::None||NavigationOwner()!=navigationOwner)return;
        if(overview.NavigationWindow()==navigationOwner)overview.Navigate(action);
        else if(stage.NavigationWindow()==navigationOwner)stage.Navigate(action);
        SyncPanelNavigation();
    }
    void SyncXboxContext(HWND hwnd){
        using namespace touchtoys::input;
        SyncPanelNavigation();
        const int context=XboxContext(hwnd);
        if(context==xboxContext)return;
        xboxPoller.Reset([](size_t,auto){},[this](size_t p){RevokeXbox(p);});
        xboxContext=context;
        // Re-arm only from the last observed neutral state, not an assumed release.
        if(context!=2)for(size_t p=0;p<xboxSamples.size();++p)if(xboxSamples[p]){
            xboxPoller.Feed(p,XboxSample::From(*xboxSamples[p]),context==1?xboxWheelBindings:xboxBindings,
                XboxAllowed(),false,GetTickCount64(),[](size_t,auto){},[this](size_t n){RevokeXbox(n);});
        }
    }
    void EventXboxSample(HWND hwnd,size_t p,touchtoys::input::XboxSample s,uint64_t now){
        using namespace touchtoys::input;
        if(p>=xboxSamples.size()||!XboxAllowed())return;
        SyncXboxContext(hwnd);const int context=xboxContext;
        const auto session=context==1?nativeBall->WheelSession():0;
        if(s.connected)xboxSamples[p]=s.raw;else xboxSamples[p].reset();
        if(xboxWheelHold&&xboxWheelHold->pad==p&&(!s.connected||!XboxMatches(xboxWheelHold->mask,s.buttons)))CloseXboxWheel();
        if(xboxWheelHold&&(!nativeBall||!nativeBall->WheelOpen()||nativeBall->WheelSession()!=xboxWheelHold->session))xboxWheelHold.reset();
        if(context==2){NavigateGameInput(p,now);return;}
        xboxPoller.Feed(p,s,context==1?xboxWheelBindings:xboxBindings,XboxAllowed(),context==2||XboxContext(hwnd)!=context,now,
            [&](size_t n,XboxEvent e){XboxAction(hwnd,n,e,context);},[this](size_t n){RevokeXbox(n);});
        if(context==1&&XboxContext(hwnd)==1&&nativeBall->WheelSession()==session&&relayDesktop.CanInteract()){
            WheelReserved reserved{};
            for(size_t n=0;n<xboxSamples.size();++n)if(xboxSamples[n]){
                const auto& g=*xboxSamples[n];const auto down=XboxButtons(g.wButtons,g.bLeftTrigger,g.bRightTrigger);
                for(const auto& binding:xboxWheelBindings)if(GamepadBound(binding.action))reserved[n]|=binding.mask&down;
            }
            nativeBall->ReadWheelGamepad(xboxSamples,reserved);
        }
    }
    void ArmXboxDeadline(HWND hwnd){
        if(!relayTimers.Stop(XboxTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(!gameInput.Active()||!XboxAllowed())return;
        SyncXboxContext(hwnd);
        auto due=xboxContext==2?panelGamepad.NextDeadline():xboxPoller.NextDeadline(xboxContext==1?xboxWheelBindings:xboxBindings);
        if(due){
            auto now=GetTickCount64();auto delay=UINT(std::clamp<uint64_t>(*due>now?*due-now:1,1,5000));
            if(!relayTimers.Arm(hwnd,XboxTimer,delay))FailGameInput();
        }
    }
    void DrainGameInput(HWND hwnd,bool deadline=false){
        if(!gameInput.Active())return;
        if(gameInput.Failed()){FailGameInput();return;}
        if(!XboxAllowed()){
            if(relayThread&&relayThread->Status()==touchtoys::input::RelayThreadStatus::Starting)return;
            FailGameInput();return;
        }
        SyncXboxContext(hwnd);
        for(size_t i=0;i<256;++i){
            auto e=gameInput.Pop();if(!e)break;
            auto now=GetTickCount64();
            if(e->time>now||now-e->time>250){FailGameInput();return;}
            EventXboxSample(hwnd,e->pad,e->sample,e->time);
            if(!XboxAllowed()||!gameInput.Active())return;
            if(i==255&&!gameInput.ContinueDrain()){FailGameInput();return;}
        }
        if(deadline){
            if(!relayTimers.Stop(XboxTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            auto now=GetTickCount64();
            for(size_t p=0;p<xboxSamples.size();++p)if(xboxSamples[p]){
                EventXboxSample(hwnd,p,touchtoys::input::XboxSample::From(*xboxSamples[p]),now);
                if(!XboxAllowed()||!gameInput.Active())return;
            }
        }
        if(gameInput.Failed()){FailGameInput();return;}
        ArmXboxDeadline(hwnd);
    }
    void PollXbox(HWND hwnd) {
        using namespace touchtoys::input;
        if(!xboxRequested||relayActionsCancelled||!relayThread||relayThread->Status()!=RelayThreadStatus::Running||
            !relayDesktop.CanInteract()){ResetXbox();return;}
        const int context=XboxContext(hwnd);
        if(context!=xboxContext){
            xboxPoller.Reset([](size_t,auto){},[this](size_t p){RevokeXbox(p);});
            xboxContext=context;
        }
        const auto session=context==1?nativeBall->WheelSession():0;
        xboxPoller.Poll(context==1?xboxWheelBindings:xboxBindings,GetTickCount64(),
            [&]{return !relayActionsCancelled&&relayDesktop.CanInteract();},
            [&]{return context==2||XboxContext(hwnd)!=context;},
            [&](size_t p,XboxSample s){
                if(s.connected)xboxSamples[p]=s.raw;else xboxSamples[p].reset();
                if(xboxWheelHold&&xboxWheelHold->pad==p&&(!s.connected||!XboxMatches(xboxWheelHold->mask,s.buttons)))CloseXboxWheel();
                if(xboxWheelHold&&(!nativeBall||!nativeBall->WheelOpen()||nativeBall->WheelSession()!=xboxWheelHold->session))xboxWheelHold.reset();
            },
            [&](size_t p,XboxEvent e){XboxAction(hwnd,p,e,context);},[&](size_t p){RevokeXbox(p);});
        if(context==1&&XboxContext(hwnd)==1&&nativeBall->WheelSession()==session&&relayDesktop.CanInteract()){
            WheelReserved reserved{};
            for(size_t p=0;p<xboxSamples.size();++p)if(xboxSamples[p]){
                const auto& g=*xboxSamples[p];const auto down=XboxButtons(g.wButtons,g.bLeftTrigger,g.bRightTrigger);
                for(const auto& binding:xboxWheelBindings)if(GamepadBound(binding.action))reserved[p]|=binding.mask&down;
            }
            nativeBall->ReadWheelGamepad(xboxSamples,reserved);
        }
    }
    void PhysicalAction(HWND hwnd,const touchtoys::input::BallBinding& a,std::optional<bool> confirm={}){
        using namespace touchtoys::input;
        if(!PhysicalActionBound(a)||relayActionsCancelled||!relayThread||relayThread->Status()!=RelayThreadStatus::Running||!relayDesktop.CanInteract()||!EnsureRelayActions())return;
        POINT origin{};if(!GetCursorPos(&origin))return;
        const auto cmd=DecodeIndicator(true,1,a.command);
        if(cmd==IndicatorCommand::Wheel&&nativeBall){SyncBall(hwnd);nativeBall->ToggleExternalWheel(origin,confirm);}
        else if(cmd!=IndicatorCommand::None)DispatchBuiltin(hwnd,cmd,origin);
        else if(a.custom.Valid())QueueRelayCustom(a.custom,false);
    }
    void PruneTabletVerification()noexcept{
        if(tabletVerify&&!tabletVerifyFromSettings&&!tabletVerifyPrompt&&tabletVerify->done.load(std::memory_order_acquire)&&tabletJobThread.Reap()){
            if(!tabletVerify->cleanupConfirmed.load(std::memory_order_acquire))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            tabletVerify.reset();
        }
    }
    void CancelTabletVerification()noexcept{
        if(tabletVerify)tabletVerify->Cancel(touchtoys::input::TabletVerifyFailure::Unsafe);
    }
    bool CanVerifyTablet()noexcept{
        PruneTabletVerification();
        return !settingsTabletScan.Active()&&shutdownGate.Open()&&tabletRequested&&settingsWriter&&!relayThread&&!tabletLease&&!stageEdges&&!reloadBlocked&&!reloadPrompt&&!tabletScan&&!tabletScanPrompt&&!tabletVerify&&!tabletVerifyPrompt&&relayDesktop.CanInteract();
    }
    void StartTabletVerification(HWND hwnd){
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        if(!CanVerifyTablet())return;
        auto config=LoadSettings(manualTest);
        if(!config||config->tabletButtons.path.empty()){
            LifecycleMessageBox(hwnd,L"First scan and explicitly select the chassis button reader.",L"TouchToys",MB_OK|MB_ICONINFORMATION);return;
        }
        const auto verifyEpoch=settingsWriter->Epoch();
        tabletVerifyPrompt=true;
        const bool approved=LifecycleMessageBox(hwnd,L"Read-only verification uses real power and volume buttons. Windows may change volume or suspend when Power is pressed. "
            L"Use a safe test environment, save open work, and never hold Power longer than instructed. No action bindings will run. Begin?",
            L"TouchToys - tablet verification",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
        if(!operation||!approved||!IsWindow(hwnd)||reloadBlocked||!relayDesktop.CanInteract()||!settingsWriter||settingsWriter->Epoch()!=verifyEpoch){tabletVerifyPrompt=false;return;}
        auto job=std::make_shared<touchtoys::ui::TabletVerifyJob>();
        asyncCoverage.Attempt(AsyncProducer::TabletJob);
        tabletVerify=job;
        if(!tabletJobThread.Start([job,path=std::move(config->tabletButtons.path)]() mutable noexcept{job->Run(std::move(path));})){
            tabletVerify.reset();tabletVerifyPrompt=false;return;
        }
        touchtoys::ui::ShowTabletVerification(hwnd,*job);
        tabletVerifyPrompt=false;
        const auto result=job->session->Progress();
        atrium::Log((L"Native tablet verification completed "+std::to_wstring(result.step)+L"/15, state="+std::to_wstring(unsigned(result.state))+L", reason="+std::to_wstring(unsigned(result.failure))).c_str());
        PruneTabletVerification();
    }
    bool CanScanTablet()noexcept{
        PruneTabletVerification();
        return !settingsTabletScan.Active()&&shutdownGate.Open()&&tabletRequested&&settingsWriter&&!relayThread&&!tabletLease&&!stageEdges&&!reloadBlocked&&!reloadPrompt&&!tabletScan&&!tabletScanPrompt&&!tabletVerify&&!tabletVerifyPrompt&&relayDesktop.CanInteract();
    }
    void CancelTabletScan()noexcept{if(tabletScan)tabletScan->cancel=true;StopSettingsTabletScan();}
    void StartTabletScan(HWND hwnd){
        if(!CanScanTablet())return;
        auto [frame,raw]=settingsWriter->ReadForEdit();
        if(frame.code!=uint32_t(touchtoys::ipc::SettingsStatus::Ok))return;
        try{
            if(raw.starts_with("\xEF\xBB\xBF"))raw.erase(0,3);
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(raw));
            if(!root.Size()){LifecycleMessageBox(hwnd,L"Open Settings once to initialize the default configuration.",L"TouchToys",MB_OK|MB_ICONINFORMATION);return;}
            auto config=ParseMaterialConfig(root);
            tabletScanNeedsVolume=touchtoys::input::PrivilegedTabletVolume(config.tabletButtons.mode);
        }catch(...){return;}
        auto job=std::make_shared<touchtoys::input::TabletScanJob>();
        if(!relayTimers.Arm(hwnd,TabletScanTimer,100))return;
        asyncCoverage.Attempt(AsyncProducer::TabletJob);
        tabletScan=job;tabletScanRevision=frame.revision;tabletScanStarted=GetTickCount64();
        if(!tabletJobThread.Start([job]() noexcept{job->Run();})){
            tabletScan.reset();if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;
        }
    }
    void PollTabletScan(HWND hwnd){
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        using namespace touchtoys::input;
        if(tabletVerifyFromSettings){
            auto job=tabletVerify;
            if(!job){tabletVerifyFromSettings=false;StopSettingsTabletScan();if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;}
            if(!SettingsTabletScanSafe(hwnd,true)||!settingsTabletScan.Current(overlayEpoch)||!settingsTabletScan.Foreground()||!relayDesktop.CanInteract())
                job->Cancel(TabletVerifyFailure::Unsafe);
            auto progress=job->session->Progress();
            const auto now=GetTickCount64();
            if(progress.state==TabletVerifyState::Testing&&(!job->uiTesting||progress.step!=job->uiStep)){
                job->uiTesting=true;job->uiStep=progress.step;job->uiStepAt=now;
            }
            if((progress.state==TabletVerifyState::Waiting&&now-job->started>30000)||
                (progress.state==TabletVerifyState::Testing&&now-job->uiStepAt>31000)||now-job->started>360000)
                job->Cancel(TabletVerifyFailure::Timeout);
            if(job->done.load(std::memory_order_acquire)&&tabletJobThread.Reap()){
                const bool timerStopped=relayTimers.Stop(TabletScanTimer);
                const bool clean=timerStopped&&job->cleanupConfirmed.load(std::memory_order_acquire);
                if(!clean){shutdownEvidence.Record(ShutdownPart::AsyncWork,false);reloadBlocked=true;}
                tabletVerify.reset();tabletVerifyFromSettings=false;
                if(!settingsTabletScan.PublishVerification(job->session->Progress(),clean?1:2,overlayEpoch))StopSettingsTabletScan();
                return;
            }
            if(!settingsTabletScan.PublishVerification(job->session->Progress(),0,overlayEpoch))StopSettingsTabletScan();
            return;
        }
        if(!tabletScan){if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;}
        auto job=tabletScan;
        if(!relayDesktop.CanInteract()||relayThread||tabletLease||reloadBlocked||GetTickCount64()-tabletScanStarted>15000)job->cancel=true;
        if(tabletScanFromSettings){
            if(!SettingsTabletScanSafe(hwnd)||!settingsTabletScan.Current(overlayEpoch))job->cancel=true;
            if(!job->done.load(std::memory_order_acquire)||!tabletJobThread.Reap())return;
            const bool timerStopped=relayTimers.Stop(TabletScanTimer);
            if(!timerStopped)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            tabletScan.reset();tabletScanFromSettings=false;
            if(!settingsTabletScan.Complete(job->result,timerStopped&&!job->cancel,overlayEpoch))StopSettingsTabletScan();
            return;
        }
        if(!job->done.load(std::memory_order_acquire)||!tabletJobThread.Reap())return;
        if(!relayTimers.Stop(TabletScanTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);tabletScan.reset();
        if(job->cancel||!settingsWriter||!CanScanTablet())return;
        if(job->result.incomplete||job->result.readers.empty()||
            (tabletScanNeedsVolume&&std::none_of(job->result.readers.begin(),job->result.readers.end(),[](auto const& r){return !r.volumes.empty();}))){
            LifecycleMessageBox(hwnd,L"No fully validated candidate for the current mode, or the scan was incomplete. No settings changed. Use the legacy device adaptation or check the device topology.",L"TouchToys - tablet device adaptation",MB_OK|MB_ICONINFORMATION);return;
        }
        tabletScanPrompt=true;
        auto choice=touchtoys::ui::ChooseTabletDevices(hwnd,job->result,tabletScanNeedsVolume);
        tabletScanPrompt=false;
        if(!operation||!choice||!IsWindow(hwnd)||!CanScanTablet()||reloadBlocked)return;
        // The scan is observational; revalidate the chosen device before
        // saving. The elevated helper independently repeats validation.
        bool valid=false;
        try{
            auto node=TabletReaderNode(choice->reader);
            auto identity=node?ReadTabletDeviceIdentity(*node):std::nullopt;
            valid=identity&&TabletScanReaderAllowed(*identity,TabletReaderDescriptor(choice->reader))&&
                (choice->target.empty()||ValidateTabletVolumeTarget(choice->reader,choice->target).has_value());
        }catch(...){}
        if(!valid){LifecycleMessageBox(hwnd,L"The selected device changed or disappeared. Scan again.",L"TouchToys",MB_OK|MB_ICONWARNING);return;}
        if(!CanScanTablet()||reloadBlocked)return;
        const auto result=settingsWriter->CommitTabletSelection(tabletScanRevision,choice->reader,choice->target);
        const wchar_t* text=result==touchtoys::ipc::SettingsStatus::Ok?L"Device selection saved. No device was disabled. Use the separate resume / permission action to start the native input service.":
            result==touchtoys::ipc::SettingsStatus::Stale?L"Settings changed during the scan. Nothing was saved. Scan again.":L"Device selection could not be saved. Nothing was changed.";
        LifecycleMessageBox(hwnd,text,L"TouchToys - tablet device adaptation",MB_OK|(result==touchtoys::ipc::SettingsStatus::Ok?MB_ICONINFORMATION:MB_ICONWARNING));
    }
    bool TabletLeaseReady()const noexcept{
        using State=touchtoys::input::TabletClientState;
        if(!tabletLease||tabletLease->StopRequested())return false;
        const auto s=tabletLease->State();return s==State::Ready||s==State::Blocked;
    }
    bool PreparedTabletLeaseReady()const noexcept{
        return tabletLease&&!tabletLease->StopRequested()&&tabletLease->State()==touchtoys::input::TabletClientState::Ready;
    }
    std::wstring TabletLeaseMenuStatus(){
        using State=touchtoys::input::TabletClientState;
        if(!tabletLease)return {};
        const auto state=tabletLease->State();
        if(state==State::RestoreUnknown||tabletLeaseNotice)return L"Tablet volume: restoration unconfirmed";
        if(tabletLease->StopRequested()||state==State::Stopping)return L"Tablet volume: restoring device";
        if(state==State::Failed)return L"Tablet volume: helper failed";
        if(state==State::Starting)return L"Tablet volume: waiting for helper";
        if(state==State::Blocked)return L"Tablet volume: blocked";
        if(!relayThread)return L"Tablet volume: helper ready; resume touch";
        auto sample=tabletObserver?tabletObserver->BlockSample(GetTickCount64()):std::optional<touchtoys::input::TabletBlockSample>{};
        if(!sample||!sample->known)return L"Tablet volume: waiting for HID reports";
        return L"Tablet volume: monitoring buttons";
    }
    void StopTabletLease()noexcept{
        if(!tabletLease)return;
        if(!tabletLeaseStopAt)tabletLeaseStopAt=GetTickCount64();
        tabletLease->RequestStop();
    }
    void PollTabletLease(HWND){
        using namespace touchtoys::input;
        using State=TabletClientState;
        if(!tabletLease){if(!relayTimers.Stop(TabletVolumeTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;}
        const auto now=GetTickCount64();
        auto state=tabletLease->State();
        if(tabletLease->StopRequested()||state==State::Failed||state==State::RestoreUnknown||state==State::Restored||state==State::Stopping){
            StopTabletLease();StopTabletObserver();
            if(tabletLease->Exited()){
                if(tabletLease->CloseRestored()){
                    atrium::Log(L"Native tablet helper exited with restoration acknowledgment");
                    tabletLease.reset();tabletLeaseConfig={};tabletLeaseStopAt=tabletRelayStartAt=0;
                    if(!relayThread&&!reloadBlocked)reloadEligible=true;
                }else if(!tabletLeaseNotice){
                    reloadBlocked=true;reloadEligible=false;shutdownEvidence.Record(ShutdownPart::TabletLease,false);
                    tabletLeaseNotice=true;atrium::Log(L"Native tablet helper restoration unknown; new lease blocked");
                }
                if(!relayTimers.Stop(TabletVolumeTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            }else if(now-tabletLeaseStopAt>15000&&!tabletLeaseNotice){
                tabletLeaseNotice=true;atrium::Log(L"Native tablet helper restoration still unconfirmed; new lease blocked");
            }
            return;
        }
        if(reloadBlocked||!relayDesktop.CanInteract()){
            StopTabletLease();StopTabletObserver();return;
        }
        if(!relayThread){
            if(state==State::Blocked||now-tabletLeaseStarted>60000){StopTabletLease();return;}
            const bool ready=tabletLease->Tick(false,true,false);
            if(ready&&!tabletLeaseReadyNotice){
                tabletLeaseReadyNotice=true;reloadEligible=true;
                atrium::Log(L"Native tablet helper ready; use tray Resume native touch to confirm release");
            }
            return;
        }
        const bool running=relayThread->Status()==RelayThreadStatus::Running&&!relayActionsCancelled;
        auto sample=tabletObserver?tabletObserver->BlockSample(now):std::optional<TabletBlockSample>{};
        const bool grace=tabletRelayStartAt&&now>=tabletRelayStartAt&&now-tabletRelayStartAt<=3000;
        if(!running||!tabletObserver||!tabletObserver->Connected()||!sample){
            if(grace&&!relayActionsCancelled&&(relayThread->Status()==RelayThreadStatus::Starting||running)){
                tabletLease->Tick(false,true,false);return;
            }
            StopTabletLease();StopTabletObserver();return;
        }
        if(!tabletLease->Tick(sample->block,true,sample->known)){
            StopTabletLease();StopTabletObserver();
        }
    }
    void StartTabletPreview(HWND hwnd){
        using namespace touchtoys::input;
        if(!tabletRequested||tabletObserver||tabletAttempted||relayActionsCancelled||!relayThread||relayThread->Status()!=RelayThreadStatus::Running)return;
        tabletAttempted=true;
        if(!tabletConfig.HasActions()&&tabletConfig.mode==TabletVolumeMode::None)return;
        if(PrivilegedTabletVolume(tabletConfig.mode)&&(!tabletVolumeRequested||!TabletLeaseReady()||!SameTabletVolumeTarget(tabletConfig,tabletLeaseConfig))){
            atrium::Log(L"Native tablet preview: no separately approved ready volume lease; reader not started");return;
        }
        auto observer=std::make_unique<TabletHidObserver>();
        if(observer->Start(hwnd,tabletConfig.path,relayThread->ActionPermit(),tabletConfig.mode,supervisorAdmission))tabletObserver=std::move(observer);
        else {if(!observer->StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);atrium::Log(L"Native tablet HID reader startup failed");if(PrivilegedTabletVolume(tabletConfig.mode))StopTabletLease();}
    }
    void TabletStatus(HWND hwnd){
        if(!tabletObserver)return;
        auto error=tabletObserver->Error();
        if(error)atrium::Log((L"Native tablet HID status: "+std::to_wstring(error)).c_str());
        else if(tabletObserver->Connected())atrium::Log(L"Native tablet HID connected");
        if(tabletObserver->AudioFailed())atrium::Log(L"Native tablet audio snapshot or restore unavailable");
        if(tabletLease)PollTabletLease(hwnd);
    }
    void DrainTablet(HWND hwnd){
        using namespace touchtoys::input;
        if(!tabletObserver||relayActionsCancelled||!relayThread||relayThread->Status()!=RelayThreadStatus::Running)return;
        if(PrivilegedTabletVolume(tabletConfig.mode)&&!TabletLeaseReady()){StopTabletLease();StopTabletObserver();return;}
        while(auto event=tabletObserver->Pop()){
            if(event->index>=tabletConfig.actions.size()||!ActionSourceAllowed(event->permit)||!relayDesktop.CanInteract())continue;
            const auto& action=tabletConfig.actions[event->index];
            if(!PhysicalActionBound(action))continue;
            if(action.custom.Valid()){
                if(EnsureRelayActions())relayActions->Execute(action.custom,false,nullptr,0,event->permit);
            }else PhysicalAction(hwnd,action);
        }
    }
    void StartPhysicalPreview(HWND hwnd){
        if(!physicalRequested||relayActionsCancelled||!relayThread||relayThread->Status()!=touchtoys::input::RelayThreadStatus::Running||penAttempted)return;
        penAttempted=true;
        if(!physicalBindings.empty()&&!relayThread->PhysicalReady())atrium::Log(L"Native physical key hook unavailable");
        if(penBindings.empty())return;
        auto pen=std::make_unique<touchtoys::input::PenTailObserver>();
        if(pen->Start(hwnd,penBindings,centerDrain))penObserver=std::move(pen);
        else {if(!pen->StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);atrium::Log(L"Native pen button events unavailable");}
    }
    void PenEvent(HWND hwnd,touchtoys::input::PenGesture g,bool hotkey){
        if(relayActionsCancelled||!relayDesktop.CanInteract()||!penDedup.Accept(g,hotkey,GetTickCount64()))return;
        for(const auto& b:penBindings)if(b.gesture==g)PhysicalAction(hwnd,b.action,b.confirmWithA);
    }
    bool PenHotkey(HWND hwnd,WPARAM id){
        if(!penObserver)return false;
        auto g=penObserver->Hotkey(id);if(!g)return false;
        if(penPending.size()<16){penPending.emplace_back(*g,GetTickCount64()+200);if(!relayTimers.Arm(hwnd,PenTimer,10))penPending.clear();}
        return true;
    }
    void PollPen(HWND hwnd){
        if(!penObserver||relayActionsCancelled||!relayDesktop.CanInteract()){penPending.clear();if(!relayTimers.Stop(PenTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);return;}
        const auto now=GetTickCount64();
        const bool winDown=((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)!=0;
        while(!penPending.empty()){
            auto [g,deadline]=penPending.front();
            if(winDown&&now<deadline)break;
            penPending.pop_front();if(!winDown)PenEvent(hwnd,g,true);
        }
        if(penPending.empty())if(!relayTimers.Stop(PenTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    }
    void DrainPen(HWND hwnd){if(penObserver)while(auto g=penObserver->Pop())PenEvent(hwnd,*g,false);}
    bool WakeGamepad(HWND hwnd){
        if(relayActionsCancelled)return false;
        if(gamepadWakeQueued)return true;
        gamepadWakeQueued=PostMessageW(hwnd,GamepadWakeMessage,0,0)!=FALSE;
        if(gamepadWakeQueued)return true;
        return relayTimers.Arm(hwnd,GamepadTimer,1);
    }
    void TickGamepad(HWND hwnd){
        if(!relayTimers.Stop(GamepadTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(!nativeGamepad||relayActionsCancelled)return;
        if(gamepadEdit.Active()&&(!GamepadEditSafe(hwnd)||!gamepadEdit.Current(overlayEpoch)||!nativeGamepad->ScopedEditHealthy())){
            CancelGamepadEditor(!OverlayDisplayAllowed());return;
        }
        if(nativeGamepad->PresentationSuspended()){
            if(PresentationHeld(PresentationRole::Gamepad)&&!nativeGamepad->PresentationValid())RevokePresentation(PresentationRole::Gamepad);
            return;
        }
        if(!relayDesktop.CanInteract()){nativeGamepad->Suppress(true);return;}
        const auto now=GetTickCount64();
        nativeGamepad->Poll(now);
        if(gamepadEdit.Active()&&!nativeGamepad->ScopedEditing()){CancelGamepadEditor();return;}
        if(auto due=nativeGamepad->NextWake(now)){
            const auto delay=UINT(std::clamp<uint64_t>(*due>now?*due-now:1,1,60000));
            if(!relayTimers.Arm(hwnd,GamepadTimer,delay)){
                nativeGamepad->Suppress(true);atrium::Log(L"Native gamepad scheduling failed");
            }
        }
    }
    void StartGamepadPreview(HWND hwnd) {
        using namespace touchtoys::input;
        if(!OverlayDisplayAllowed()||nativeGamepad||!gamepadPreviewConfig)return;
        auto gamepad=std::make_unique<touchtoys::ui::GamepadWindow>();
        gamepad->ConfigureRender(loop.Host(),gamepadPreviewGlass,[this]{loop.Wake();});
        if(settingsWriter)gamepad->ConfigurePersistence([this](bool enabled){SaveOverlayFlag("GamepadEnabled",enabled);},
            [this](size_t layout,std::wstring_view target){auto e=OverlayEdit(L"GamepadLayout");SetNumber(e,L"Layout",double(layout));EditTarget(e,target);SaveOverlayEdit(e);},
            [this](size_t layout,std::wstring_view target,const wchar_t* kind,size_t slot,POINT pos,double w,double h,RECT work){
                using namespace winrt::Windows::Data::Json;
                auto e=OverlayEdit(L"GamepadGeometry");SetNumber(e,L"Layout",double(layout));EditTarget(e,target);
                e.SetNamedValue(L"Kind",JsonValue::CreateStringValue(kind));SetNumber(e,L"Index",double(slot));EditPosition(e,pos);
                SetNumber(e,L"Width",w);SetNumber(e,L"Height",h);SetNumber(e,L"WorkLeft",work.left);SetNumber(e,L"WorkTop",work.top);
                SetNumber(e,L"WorkWidth",double(work.right)-work.left);SetNumber(e,L"WorkHeight",double(work.bottom)-work.top);SaveOverlayEdit(e);
            });
        if(gamepad->Create(GetModuleHandleW(nullptr),std::move(*gamepadPreviewConfig),profileAvailability,
            [this,hwnd](const GamepadEvent& e,const BallBinding* a,POINT origin,bool appSpecific,HWND target,DWORD pid,std::shared_ptr<const std::atomic_bool> source){
                const uint64_t owner=0x4750414400000000ull|uint64_t(e.slot+1);
                if(e.kind==GamepadEventKind::Release)return !relayActions||relayActions->Release(owner);
                if(OverlayLayoutOnly())return true;
                if(!a||!EnsureRelayActions()||!ActionSourceAllowed(source)||!ActionTargetMatches(target,pid))return false;
                if(e.kind==GamepadEventKind::Activate&&a->command.empty()&&a->custom.kind==CustomKind::Shortcut&&
                    std::all_of(a->custom.keys.begin(),a->custom.keys.end(),[](WORD k){return SupportedInput(k);}))
                    return relayActions->Acquire(owner,a->custom.keys,appSpecific,target,pid,source);
                const auto builtin=DecodeIndicator(true,1,a->command);
                if(builtin!=IndicatorCommand::None){if(padBuiltins.size()>=32)return false;padBuiltins.emplace_back(builtin,origin,source,appSpecific,target,pid);
                    if(!PostMessageW(hwnd,PadBuiltinMessage,0,0)){padBuiltins.pop_back();return false;}return true;}
                return !a->custom.Valid()||relayActions->Execute(a->custom,appSpecific,target,pid,source);
            },[this](HWND target,DWORD pid,std::shared_ptr<const std::atomic_bool> source){
                return OverlayLayoutOnly()||(EnsureRelayActions()&&relayActions->English(target,pid,std::move(source)));
            })) {
                gamepad->SetForegroundEventDriven(foregroundMonitor.Active());
                gamepad->ConfigureWake([this,hwnd]{return WakeGamepad(hwnd);});
                nativeGamepad=std::move(gamepad);TickGamepad(hwnd);
            }
        gamepadPreviewConfig.reset();SyncBall(hwnd);
    }
    void StartOverlayWindows(HWND hwnd){
        StartBallPreview(hwnd);StartArkPreview(hwnd);StartPadPreview(hwnd);
        StartDialPreview(hwnd);StartGamepadPreview(hwnd);RefreshForeground();
    }
    // Called only with no live relay/action worker. Destroy local contacts and
    // render surfaces before replacing the generation or starting capture.
    bool ResetIndependentOverlays(){
        if(relayThread||relayActions||AnyPresentationRestoreBlocked())return false;
        if(!StopSettingsTabletScan()||!StopSettingsRecording()||!CancelGamepadEditor(true))return false;
        if(AnyPresentationHeld()){RevokeAllPresentations();return false;}
        for(auto id:{GamepadTimer,DialProfileTimer,ArkProfileTimer})
            if(!relayTimers.Stop(id))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        gamepadWakeQueued=false;
        nativeGamepad.reset();nativeDial.reset();nativeArk.reset();nativePad.reset();
        for(auto& stick:nativeSticks)stick.reset();
        nativeBall.reset();
        if(ballOutside){ballOutside->Seal();
            if(!ballOutside->StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);ballOutside.reset();}
        if(!touchtoys::ui::OverlayHost::AllStopped())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        return !(shutdownEvidence.failed&static_cast<uint32_t>(ShutdownPart::AsyncWork));
    }
    void DrainPadBuiltin(HWND hwnd) {
        if(padBuiltins.empty()) return;
        auto [action,origin,source,appSpecific,target,pid]=std::move(padBuiltins.front());padBuiltins.pop_front();
        if(!relayActionsCancelled && relayDesktop.CanInteract() && relayThread && relayThread->Status()==touchtoys::input::RelayThreadStatus::Running && touchtoys::input::ActionSourceAllowed(source) && touchtoys::input::ActionTargetMatches(target,pid) && (!appSpecific || (profileAvailability->load()))) DispatchBuiltin(hwnd,action,origin);
    }
    bool DispatchRelayEdge(HWND hwnd,touchtoys::input::EdgeAction action,touchtoys::input::GesturePacket p) {
        using namespace touchtoys::input;
        if(action==EdgeAction::Stage) return stage.Gesture(p);
        if(action==EdgeAction::ControlCenter) return GestureBottom(hwnd,p);
        if(action==EdgeAction::Overview) return GestureOverview(hwnd,p);
        if(action==EdgeAction::VirtualDial || action==EdgeAction::Gamepad) {
            if((action==EdgeAction::VirtualDial?!nativeDial:!nativeGamepad) || relayActionsCancelled)return false;
            if(p.phase==2 && DiscreteCommit(p.edge,p.distance) && relayDesktop.CanInteract())DispatchBuiltin(hwnd,action==EdgeAction::VirtualDial?IndicatorCommand::VirtualDial:IndicatorCommand::Gamepad,{p.x,p.y});
            return true;
        }
        if(action==EdgeAction::Wheel || action==EdgeAction::BallToggle) {
            if(!nativeBall || relayActionsCancelled) return false;
            if(p.phase==2 && DiscreteCommit(p.edge,p.distance) && relayDesktop.CanInteract())
                DispatchBuiltin(hwnd,action==EdgeAction::Wheel?IndicatorCommand::Wheel:IndicatorCommand::BallToggle,{p.x,p.y});
            return true;
        }
        if(action==EdgeAction::Discrete && p.edge>=0 && p.edge<5 && relayBindings.custom[p.edge].Valid()) {
            if(p.phase==2 && DiscreteCommit(p.edge,p.distance) && relayDesktop.CanInteract())
                return QueueRelayCustom(relayBindings.custom[p.edge]);
            return true;
        }
        return false;
    }
    void CancelMultiCenter(HWND hwnd) {
        if(multiCenterOwned) {multiCenterOwned=false;if(bottomTracking) Hide(hwnd);}
    }
    void MultiCenter(HWND hwnd,const touchtoys::input::MultiAction& action,touchtoys::input::MultiMatch m,POINT origin) {
        using namespace touchtoys::input;
        if(action.builtin!=IndicatorCommand::ControlCenter || m.phase<0 || m.phase>3) return;
        const bool profilesAvailable=profileAvailability->load();
        if(m.phase==3 || !AllowedMultiAction(action,profilesAvailable)) {CancelMultiCenter(hwnd);return;}
        if(m.phase==0) {
            CancelMultiCenter(hwnd);
            if(IsWindowVisible(hwnd)) return;
            const int edge=MultiPanelEdge(m.gesture);
            if(edge<0) return;
            overview.Close();
            multiCenterOwned=BeginBottom(hwnd,origin,edge);
            return;
        }
        if(!multiCenterOwned || !bottomTracking) return;
        if(!std::isfinite(m.distance)) {CancelMultiCenter(hwnd);return;}
        UpdateBottom(hwnd,m.phase-1,m.distance);
        if(m.phase==2) multiCenterOwned=false;
    }
    void CancelRelayEdge(HWND hwnd) {
        CancelRelayActions();
        CancelMultiCenter(hwnd);
        relayRouter.Cancel([&](auto action,auto p){return DispatchRelayEdge(hwnd,action,p);});
    }
    bool UrlActionAllowed(touchtoys::input::IndicatorCommand action){
        using namespace touchtoys::input;
        if(!standaloneNative||manualTest||!settingsWriter||!shutdownGate.Open()||!supervisorAdmission.Open()||
            !reloadSessionNotifications||reloadBlocked||nativeSettingsOpen||launcherMenuOpen||!relayDesktop.CanInteract())return false;
        if(action==IndicatorCommand::ControlCenter||action==IndicatorCommand::AppSettings||
            action==IndicatorCommand::Overview||action==IndicatorCommand::Stage)return true;
        if(relayActionsCancelled||!relayThread||relayThread->Status()!=RelayThreadStatus::Running)return false;
        switch(action){
        case IndicatorCommand::Wheel:case IndicatorCommand::BallToggle:return bool(nativeBall);
        case IndicatorCommand::ArkToggle:return bool(nativeArk);
        case IndicatorCommand::Touchpad:return bool(nativePad);
        case IndicatorCommand::VirtualDial:return bool(nativeDial);
        case IndicatorCommand::Gamepad:return bool(nativeGamepad);
        default:return false;
        }
    }
    bool QueueUrl(HWND hwnd,const COPYDATASTRUCT* data){
        auto action=DecodeNativeUrlCopy(data);
        return action&&UrlActionAllowed(*action)&&urlMailbox.Queue(*action,[&]{return PostMessageW(hwnd,NativeUrlWakeMessage,0,0)!=FALSE;});
    }
    void DrainUrl(HWND hwnd){
        auto action=urlMailbox.Take();if(!action)return;
        struct Finish{NativeUrlMailbox& box;~Finish(){box.Complete();}} finish{urlMailbox};
        PanelShutdownGate::Operation operation(shutdownGate);
        POINT point{};
        if(operation&&UrlActionAllowed(*action)&&GetCursorPos(&point))DispatchBuiltin(hwnd,*action,point);
    }
    void DispatchBuiltin(HWND hwnd,touchtoys::input::IndicatorCommand action,POINT origin) {
        if(!shutdownGate.Open())return;
        using namespace touchtoys::input;
        if(action==IndicatorCommand::Overview) { Hide(hwnd); overview.Open(origin); }
        else if(action==IndicatorCommand::ControlCenter) Open(hwnd);
        else if(action==IndicatorCommand::Stage) stage.Open(&origin);
        else if(action==IndicatorCommand::AppSettings) OpenSettings(hwnd);
        else if(action==IndicatorCommand::Desktop) ShowDesktop();
        else if(action==IndicatorCommand::PreviousApp || action==IndicatorCommand::NextApp)
            adjacentOrder.Switch(action==IndicatorCommand::PreviousApp?-1:1);
        else if(action==IndicatorCommand::StartMenu) QueueRelayCustom(DecodeCustom(true,1,L"StartMenu",{}));
        else if(action==IndicatorCommand::Wheel && nativeBall) {SyncBall(hwnd);nativeBall->ToggleExternalWheel(origin);}
        else if(action==IndicatorCommand::BallToggle && nativeBall) nativeBall->ToggleBall();
        else if(action==IndicatorCommand::Touchpad && nativePad) nativePad->Toggle();
        else if(action==IndicatorCommand::VirtualDial && nativeDial) nativeDial->Toggle(origin);
        else if(action==IndicatorCommand::Gamepad && nativeGamepad) nativeGamepad->Toggle();
        else if(nativeArk) {
            if(action==IndicatorCommand::ArkOn) nativeArk->Enable(true);
            else if(action==IndicatorCommand::ArkOff) nativeArk->Enable(false);
            else if(action==IndicatorCommand::ArkToggle) nativeArk->Toggle();
            else if(action==IndicatorCommand::ArkMenu) nativeArk->ToggleMenu();
            else if(action==IndicatorCommand::ArkMove) nativeArk->EnterMove();
        }
    }
    void DrainOldRelayMessages(HWND hwnd){
        MSG message{};
        for(auto id:{touchtoys::input::RelayThread::ActionMessage,touchtoys::input::RelayThread::StateMessage,PadBuiltinMessage,touchtoys::input::PenTailObserver::Message,touchtoys::input::TabletHidObserver::Message,touchtoys::input::TabletHidObserver::StatusMessage,GamepadWakeMessage,XboxContextMessage,touchtoys::input::GameInputSource::Message,touchtoys::input::ForegroundMonitor::Message,touchtoys::input::OutsideWatch::Message})
            while(PeekMessageW(&message,hwnd,id,id,PM_REMOVE)){}
        gamepadWakeQueued=false;
        // This panel owns only pen fallback hotkeys; never carry a previous-generation press into the new observer.
        while(PeekMessageW(&message,hwnd,WM_HOTKEY,WM_HOTKEY,PM_REMOVE)){}
    }
    // Stop, release and destroy the old generation before loading a new one.
    bool QuiesceRelay(HWND hwnd){
        using namespace touchtoys::input;
        if(!relayThread)return false;
        const bool running=relayThread->Status()==RelayThreadStatus::Running&&!relayActionsCancelled;
        relayThread->RequestStop();if(relayActions)relayActions->RequestStop();
        if(ballOutside){ballOutside->Seal();}
        const auto deadline=GetTickCount64()+2000;
        CancelRelayEdge(hwnd);
        auto remaining=[&]()->DWORD{const auto now=GetTickCount64();return now<deadline?static_cast<DWORD>(deadline-now):0;};
        const bool relayJoined=relayThread->StopWithin(remaining());
        const bool actionsJoined=!relayActions||relayActions->StopWithin(remaining());
        const bool tabletJoined=StopTabletObserver(remaining(),true);
        if(!relayJoined||!actionsJoined||!tabletJoined){
            shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            if(!relayJoined)shutdownEvidence.Record(ShutdownPart::Relay,false);
            if(!actionsJoined)shutdownEvidence.Record(ShutdownPart::Actions,false);
            reloadBlocked=true;reloadEligible=false;DrainOldRelayMessages(hwnd);
            return false; // retain every object until actual thread exit
        }

        const bool observerClean=!(shutdownEvidence.failed&static_cast<uint32_t>(ShutdownPart::AsyncWork));
        const bool clean=RecoveryMayRegister(relayThread->ContactsReleased()&&relayThread->PendingContacts()==0,observerClean,
            relayDesktop.CanInteract()&&touchtoys::input::DesktopGate::ProcessReleaseConfirmed()&&touchtoys::input::PadCursorReleaseConfirmed(),relayThread->StopConfirmed()&&(!relayActions||relayActions->StopConfirmed()),running);
        if(!relayTimers.Stop(PenTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);if(!relayTimers.Stop(XboxTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);if(!relayTimers.Stop(GamepadTimer))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        StopRelayTimers();
        nativeGamepad.reset();nativeDial.reset();nativeArk.reset();nativePad.reset();
        for(auto& stick:nativeSticks)stick.reset();
        shutdownEvidence.Record(ShutdownPart::Relay,clean);
        if(relayActions)shutdownEvidence.Record(ShutdownPart::Actions,relayActions->StopConfirmed());
        nativeBall.reset();relayActions.reset();relayThread.reset();
        if(ballOutside){ballOutside->Seal();if(!ballOutside->StopConfirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);ballOutside.reset();}
        if(!touchtoys::ui::OverlayHost::AllStopped())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        gamepadPreviewConfig.reset();dialPreviewConfig.reset();ReleaseStorage(dialPreviewProfiles);
        padPreviewConfig.reset();stickPreviewConfig.reset();ReleaseStorage(arkPreviewConfig);
        ballPreviewConfig.reset();ReleaseStorage(ballPreviewProfiles);ReleaseStorage(physicalBindings);ReleaseStorage(penBindings);penAttempted=false;tabletConfig={};tabletAttempted=false;
        ReleaseStorage(xboxBindings);ReleaseStorage(xboxWheelBindings);penDedup={};
        DrainOldRelayMessages(hwnd);
        return clean&&touchtoys::input::DesktopGate::ProcessReleaseConfirmed()&&touchtoys::input::PadCursorReleaseConfirmed()&&!(shutdownEvidence.failed&static_cast<uint32_t>(ShutdownPart::AsyncWork));
    }
    // Experimental entry: require recent explicit user acknowledgement of release.
    bool StartRelay(HWND hwnd,HINSTANCE instance,const MaterialConfig& config,bool requested,touchtoys::input::ReleasePermit permit,bool wide) {
        using namespace touchtoys::input;
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!DesktopGate::ProcessReleaseConfirmed()||!PadCursorReleaseConfirmed()||hybridUi||!operation||relayStarting||relayActionsCancelled||!requested || !permit.Fresh(GetTickCount64()) || stageEdges || relayThread || !relayDesktop.CanInteract()) return false;
        if(AnyPresentationHeld()){RevokeAllPresentations();return false;}
        uiRuntime.Cancel();uiCenterEvents.Stop();ClearUiMedia();relayStarting=true;struct StartScope{bool& active;~StartScope(){active=false;}} startScope{relayStarting};
        auto current=[&]{return operation&&!ModalCancellationSession::Cancelled()&&!relayActionsCancelled&&permit.Fresh(GetTickCount64())&&!stageEdges&&!relayThread&&relayDesktop.CanInteract();};
        if(!EnsureTaskbarJournal()||!current()) return false;
        asyncCoverage.Attempt(AsyncProducer::Relay);
        shutdownEvidence.Begin(ShutdownPart::Relay);
        relayBindings=config.transparentEdgeMode?EdgeBindings{}:config.edgeBindings;
        for(int i=0;i<5;++i) {
            if(!ballPreviewConfig && (relayBindings.For(i)==EdgeAction::Wheel || relayBindings.For(i)==EdgeAction::BallToggle)) relayBindings.actions[i]=EdgeAction::None;
            if(!dialPreviewConfig && relayBindings.For(i)==EdgeAction::VirtualDial)relayBindings.actions[i]=EdgeAction::None;
            if(!gamepadPreviewConfig && relayBindings.For(i)==EdgeAction::Gamepad)relayBindings.actions[i]=EdgeAction::None;
            if(relayBindings.For(i)==EdgeAction::Discrete && !relayBindings.custom[i].Valid())
                relayBindings.actions[i]=EdgeAction::None;
        }
        relayRouter.Configure(relayBindings,[&](auto a,auto p){return DispatchRelayEdge(hwnd,a,p);});
        auto thread=std::make_unique<RelayThread>();
        if(!current()){shutdownEvidence.Record(ShutdownPart::Relay,false);return false;}
        if(physicalRequested){physicalBindings=config.physicalBindings;penBindings=config.penBindings;}
        if(tabletRequested)tabletConfig=config.tabletButtons;
        foregroundMonitor.Start(hwnd);
        if(!current()){foregroundMonitor.Stop();shutdownEvidence.Record(ShutdownPart::Relay,false);return false;}
        if(!thread->Start(instance,hwnd,config.multiTouch,requested,permit,relayBindings,wide,taskbarReveal->Journal(),
            config.gestureApps,profileAvailability,config.indicatorBindings,config.showBottomIndicator,ballOutside,physicalBindings,foregroundMonitor.Active(),supervisorAdmission)){foregroundMonitor.Stop();shutdownEvidence.Record(ShutdownPart::Relay,false);return false;}
        relayFastRepeat=config.gamepad.fastRepeat;relayThread=std::move(thread);
        if(foregroundMonitor.Active())RefreshForeground();
        if(!operation||ModalCancellationSession::Cancelled()||relayActionsCancelled){relayThread->RequestStop();shutdownEvidence.Record(ShutdownPart::Relay,false);return false;}
        if(xboxRequested){
            xboxBindings=config.xboxBindings;xboxWheelBindings=xboxBindings;
            for(auto& binding:xboxWheelBindings)if(binding.action.command!=L"Wheel")binding.action.enabled=false;
            if(!gameInputRequested)xboxRequested=false;
        }
        return true;
    }
    void DrainRelay(HWND hwnd) {
        using namespace touchtoys::input;
        if(relayActionsCancelled || !relayThread || stageEdges || relayThread->Status()!=RelayThreadStatus::Running || !relayDesktop.CanInteract()) {
            CancelRelayEdge(hwnd);return;
        }
        while(auto queued=relayThread->Pop()) {
            if(!relayDesktop.CanInteract() || relayThread->Status()!=RelayThreadStatus::Running) {CancelRelayEdge(hwnd);break;}
            if(queued->physical){
                if(*queued->physical<physicalBindings.size())PhysicalAction(hwnd,physicalBindings[*queued->physical].action);
            } else if(queued->edge) {
                relayRouter.Route(*queued->edge,[&](auto a,auto p){return DispatchRelayEdge(hwnd,a,p);});
            } else {
                const auto& m=queued->match;
                if(!std::isfinite(m.x)||!std::isfinite(m.y)||m.x<LONG_MIN||m.x>LONG_MAX||m.y<LONG_MIN||m.y>LONG_MAX) continue;
                POINT origin{static_cast<LONG>(std::lround(m.x)),static_cast<LONG>(std::lround(m.y))};
                if(m.phase>=0) {MultiCenter(hwnd,queued->action,m,origin);continue;}
                if(!AllowedMultiAction(queued->action,profileAvailability->load())) continue;
                if(queued->action.custom.Valid()) QueueRelayCustom(queued->action.custom,queued->action.requiresProfileAccess);
                else DispatchBuiltin(hwnd,queued->action.builtin,origin);
            }
        }
    }
    void Hide(HWND hwnd) {
        launcherFocus={};
        ShowWindow(hwnd, SW_HIDE);
        PostMessageW(hwnd,OverlaySyncMessage,0,0);
        if (bottomTracking) {
            bottomTracking = false;
            PositionBottom(hwnd, 1);
        }
    }

    double scale = 1.0;
    CenterLayoutKind centerLayoutKind{CenterLayoutKind::Portrait};
    bool centerSizing{};
    HFONT statusFont{},clockFont{};
    int statusFontPixels{};
    ~Panel() {
        // A timed-out worker still owns its state; retain it until actual exit.
        if(relayActions)relayActions->RequestStop();
        if(relayThread)relayThread->RequestStop();
        if(tabletObserver)tabletObserver->RequestStop();
        if(relayThread)relayThread->Stop();
        if(tabletObserver)tabletObserver->Stop();
        if(relayActions)relayActions->Stop();
        if (statusFont) DeleteObject(statusFont);if(clockFont)DeleteObject(clockFont);
    }

    void UpdateClock(){
        SYSTEMTIME now{};GetLocalTime(&now);wchar_t time[16]{},date[128]{},old[16]{};
        swprintf_s(time,L"%02u:%02u",unsigned(now.wHour),unsigned(now.wMinute));GetWindowTextW(clockLabel,old,16);
        if(wcscmp(time,old)!=0){SetWindowTextW(clockLabel,time);if(GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,DATE_LONGDATE,&now,nullptr,date,128,nullptr))SetWindowTextW(dateLabel,date);}
    }
    void UpdateFont(double factor) {
        const int fontPixels=(std::max)(1,int(std::lround(16*factor)));
        if(statusFont&&statusFontPixels==fontPixels)return;
        HFONT replacement = CreateFontW(-fontPixels, 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (!replacement) return;
        SendMessageW(status, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(powerButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(wifiButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(bluetoothButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(previousButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(nextButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        for(auto control:{brightness,brightnessLabel,hotspotButton,energyButton,flightButton,rotationButton})SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        SendMessageW(playbackButton, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(mediaLabel, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(launchersButton,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        SendMessageW(centerToolsButton,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        SendMessageW(launcherPrevious,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        SendMessageW(launcherNext,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        for(auto tile:launcherTiles)SendMessageW(tile,WM_SETFONT,reinterpret_cast<WPARAM>(replacement),TRUE);
        SendMessageW(network, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        SendMessageW(mute, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), TRUE);
        if (statusFont) DeleteObject(statusFont);
        statusFont = replacement;
        statusFontPixels=fontPixels;
        if(clockFont)DeleteObject(clockFont);
        clockFont=CreateFontW(-(std::max)(1,int(std::lround(58*factor))),0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI Variable Display");
        SendMessageW(clockLabel,WM_SETFONT,reinterpret_cast<WPARAM>(clockFont),TRUE);SendMessageW(dateLabel,WM_SETFONT,reinterpret_cast<WPARAM>(statusFont),TRUE);
    }
    void LayoutCenter(HWND hwnd){
        RECT client{};if(!GetClientRect(hwnd,&client)||client.right<=0||client.bottom<=0)return;
        const auto layout=ArrangeCenter(centerLayoutKind,client.right,client.bottom);
        UpdateFont(layout.factor);
        std::array<HWND,size_t(CenterControl::Count)> controls{
            status,volume,mute,network,powerButton,artworkControl,mediaLabel,previousButton,playbackButton,nextButton,
            wifiButton,bluetoothButton,brightness,brightnessLabel,hotspotButton,energyButton,flightButton,rotationButton,
            launcherPrevious,launchersButton,launcherNext};
        for(size_t i=0;i<launcherTiles.size();++i)controls[size_t(CenterControl::Tile0)+i]=launcherTiles[i];
        for(size_t i=0;i<directTools.size();++i)controls[size_t(CenterControl::Tool0)+i]=directTools[i];
        controls[size_t(CenterControl::Tools)]=centerToolsButton;controls[size_t(CenterControl::Clock)]=clockLabel;controls[size_t(CenterControl::Date)]=dateLabel;
        for(size_t i=0;i<controls.size();++i)if(controls[i]){
            const auto& r=layout.controls[i];
            MoveWindow(controls[i],r.left,r.top,(std::max)(0L,r.right-r.left),(std::max)(0L,r.bottom-r.top),TRUE);
            const int radius=controls[i]==artworkControl?14:std::find(launcherTiles.begin(),launcherTiles.end(),controls[i])!=launcherTiles.end()?13:CenterGlyph(controls[i])?12:0;
            if(radius){auto region=CreateRoundRectRgn(0,0,r.right-r.left,r.bottom-r.top,(std::max)(1,int(2*radius*layout.factor)),(std::max)(1,int(2*radius*layout.factor)));if(region&&!SetWindowRgn(controls[i],region,TRUE))DeleteObject(region);}
        }
    }
    bool FitCenter(HWND hwnd,HMONITOR monitor,POINT preferred,UINT dpi=0){
        if(centerSizing)return false;
        MONITORINFO info{sizeof(info)};
        if(!monitor||!GetMonitorInfoW(monitor,&info))return false;
        if(!dpi)dpi=GetDpiForWindow(hwnd);
        if(!dpi)dpi=96;
        RECT frame{};
        const auto style=DWORD(GetWindowLongPtrW(hwnd,GWL_STYLE)),exStyle=DWORD(GetWindowLongPtrW(hwnd,GWL_EXSTYLE));
        if(!AdjustWindowRectExForDpi(&frame,style,FALSE,exStyle,dpi))return false;
        const int fw=frame.right-frame.left,fh=frame.bottom-frame.top;
        const int workWidth=info.rcWork.right-info.rcWork.left,workHeight=info.rcWork.bottom-info.rcWork.top;
        if(workWidth<=0||workHeight<=0)return false;
        const int gap=(std::max)(0,(std::min)({MulDiv(12,dpi,96),(workWidth-1)/2,(workHeight-1)/2}));
        const auto fit=FitCenterLayout(workWidth,workHeight,fw,fh,gap,scale,dpi);
        const auto bounds=ClampCenterRect(info.rcWork,fit.width+fw,fit.height+fh,preferred,gap);
        CancelLauncherDrag();
        centerLayoutKind=fit.kind;
        centerSizing=true;
        const bool resized=SetWindowPos(hwnd,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_NOZORDER)!=FALSE;
        centerSizing=false;
        if(resized)LayoutCenter(hwnd);
        return resized;
    }
    void FitCurrentCenter(HWND hwnd){
        RECT current{};if(!GetWindowRect(hwnd,&current))return;
        FitCenter(hwnd,MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),{current.left,current.top});
    }
    void RefitCenter(HWND hwnd){
        if(bottomTracking){bottomTracking=false;centerToken=0;Hide(hwnd);}
        FitCurrentCenter(hwnd);
    }
    NOTIFYICONDATAW icon{sizeof(NOTIFYICONDATAW)};
    UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    bool trayReady{};

    void RegisterTray(HWND hwnd) {
        icon.hWnd = hwnd;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = WM_APP + 1;
        icon.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(icon.szTip,manualTest?L"TouchToys Native TEST":L"TouchToys");
        trayReady = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    }

    void OpenHybridUi(HWND hwnd,bool settings){
        if(!shutdownGate.Open()||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()){
            atrium::Log(L"Hybrid UI request denied: settings=%d shutdown=%d manual=%d writer=%d layout=%d desktop=%d",
                int(settings),int(shutdownGate.Open()),int(manualTest),int(bool(settingsWriter)),int(OverlayLayoutOnly()),int(relayDesktop.CanInteract()));return;
        }
        if(IsWindowVisible(hwnd))Hide(hwnd);
        pendingHybridNavigation.Cancel();
        if(AnyPresentationHeld()||AnyPresentationRestoreBlocked()){
            if(!presentationSettingsPending)pendingHybridNavigation.Request(settings,GetTickCount64());
            atrium::Log(L"Hybrid UI request deferred until confirmed presentation release");
            if(AnyPresentationHeld())RevokeAllPresentations();
            return;
        }
        if(!settings&&settingsTabletScan.Active()&&!StopSettingsTabletScan()){atrium::Log(L"Hybrid center denied: tablet scan cleanup");return;}
        if(!settings&&settingsRecording.Active()&&!StopSettingsRecording()){atrium::Log(L"Hybrid center denied: recording cleanup");return;}
        if(!settings&&gamepadEdit.Active()&&!CancelGamepadEditor()){atrium::Log(L"Hybrid center denied: Gamepad edit cleanup");return;}
        if(!hybridActivation.Open(hwnd,settings))atrium::Log(L"Hybrid WinUI activation failed; native diagnostic center remains hidden");
    }
    void OpenHybridStage(HWND hwnd){
        if(!shutdownGate.Open()||!manualTest||!settingsWriter||!OverlayLayoutOnly()||!relayDesktop.CanInteract()||
           AnyPresentationHeld()||AnyPresentationRestoreBlocked()||!presentationLeases.Confirmed()||
           loop.Host().ExternalCaptureOwner()||!uiCenterEvents.Confirmed()||presentationSettingsPending||
           settingsTabletScan.Active()||settingsRecording.Active()||gamepadEdit.Active()||
           tabletScanFromSettings||tabletVerifyFromSettings){
            atrium::Log(L"Hybrid Stage refused: owner or layout cleanup not confirmed");return;
        }
        if(IsWindowVisible(hwnd))Hide(hwnd);
        pendingHybridNavigation.Cancel();
        if(!hybridActivation.Open(hwnd,false,true))atrium::Log(L"Hybrid original Stage activation unavailable");
    }
    void Open(HWND hwnd,std::optional<LauncherFocus> captured={}){
        if(hybridUi){OpenHybridUi(hwnd,false);return;}
        if(!shutdownGate.Open())return;
        if(captured)launcherFocus=*captured;
        else if(!IsWindowVisible(hwnd))launcherFocus=CaptureLauncherFocus();
        if (bottomTracking) {
            bottomTracking = false;
            PositionBottom(hwnd, 1);
            FitCurrentCenter(hwnd);
        }else if(!IsWindowVisible(hwnd)){
            POINT point{};GetCursorPos(&point);
            const auto monitor=launcherFocus.Valid()?MonitorFromWindow(launcherFocus.window,MONITOR_DEFAULTTONEAREST):MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST);
            MONITORINFO work{sizeof(work)};
            RECT bounds{};
            if(GetMonitorInfoW(monitor,&work)&&GetWindowRect(hwnd,&bounds)){
                if(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)!=monitor){
                    SetWindowPos(hwnd,nullptr,work.rcWork.left,work.rcWork.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
                    GetWindowRect(hwnd,&bounds);
                }
                FitCenter(hwnd,monitor,{bounds.left,bounds.top});
            }
        }else FitCurrentCenter(hwnd);
        UpdatePower();
        ShowWindow(hwnd, SW_RESTORE);
        RefreshLauncherGrid();
        SyncBall(hwnd);
        SetForegroundWindow(hwnd);
        loop.Host().Invalidate(hwnd);
        loop.Wake();
    }

    void OpenSettings(HWND hwnd) {
        if(hybridUi){OpenHybridUi(hwnd,true);return;}
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        if(nativeSettingsOpen||launcherMenuOpen||!relayDesktop.CanInteract())return;
        if(!settingsWriter){
            if(standaloneNative){LifecycleMessageBox(hwnd,Tr(L"\u539f\u751f\u8bbe\u7f6e\u5199\u5165\u670d\u52a1\u4e0d\u53ef\u7528"),L"TouchToys",MB_OK|MB_ICONWARNING);return;}
            OpenManagedSettings(hwnd);return;
        }
        const auto generation=nativeSettingsGeneration;
        uiRuntime.Cancel();uiCenterEvents.Stop();ClearUiMedia();RevokeAllPresentations();nativeSettingsOpen=true;
        struct Guard{bool& open;~Guard(){open=false;}} guard{nativeSettingsOpen};
        auto safe=[&]{return bool(operation)&&IsWindow(hwnd)&&generation==nativeSettingsGeneration&&relayDesktop.CanInteract()&&settingsWriter;};
        EditSettings(hwnd,*settingsWriter,safe,[&]{if(IsWindowVisible(hwnd))Hide(hwnd);},[&]{if(!standaloneNative)OpenManagedSettings(hwnd);},!standaloneNative,true);
    }

    void ImportLegacyForManualTest(HWND hwnd){
        using touchtoys::ipc::SettingsStatus;
        PanelShutdownGate::Operation operation(shutdownGate);
        if(!operation||!manualTest||!settingsWriter||nativeSettingsOpen||!relayDesktop.CanInteract())return;
        const auto generation=nativeSettingsGeneration;
        uiRuntime.Cancel();uiCenterEvents.Stop();ClearUiMedia();RevokeAllPresentations();nativeSettingsOpen=true;
        struct Guard{bool& open;~Guard(){open=false;}} guard{nativeSettingsOpen};
        auto safe=[&]{return bool(operation)&&IsWindow(hwnd)&&generation==nativeSettingsGeneration&&settingsWriter&&relayDesktop.CanInteract();};
        const auto source=SettingsPath(false);
        auto importing=touchtoys::ui::ReadSettingsImport(source);
        if(!importing){
            LifecycleMessageBox(hwnd,L"Cannot read a complete Schema 11 TouchAssistant settings.json. The original and test configuration are unchanged.",L"TouchToys Native TEST",MB_OK|MB_ICONWARNING);return;
        }
        auto [frame,raw]=settingsWriter->ReadForEdit();
        if(!safe()||frame.code!=uint32_t(SettingsStatus::Ok))return;
        if(LifecycleMessageBox(hwnd,L"Import the entire original TouchAssistant settings.json into this isolated native test? The existing test settings will be backed up. The original file will not be changed. Global input still requires explicit authorization.",L"TouchToys Native TEST",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES||!safe())return;
        auto result=settingsWriter->CommitNativeReplacement(frame.revision,std::string_view(*importing),false,true);
        if(safe())LifecycleMessageBox(hwnd,result==SettingsStatus::Ok?L"Original settings imported. Review the floating controls; restart input only with explicit consent.":L"Import failed or the configuration changed. No unconfirmed replacement was made.",L"TouchToys Native TEST",MB_OK|(result==SettingsStatus::Ok?MB_ICONINFORMATION:MB_ICONWARNING));
    }

    void OpenManagedSettings(HWND hwnd) {
        if(!shutdownGate.Open())return;
        if(standaloneNative)return;
        auto directory = std::filesystem::path(atrium::ModulePath()).parent_path();
        auto exe = directory / L"TouchToys.exe";
#ifdef _DEBUG
        // CMake and .NET use separate output trees in a development checkout.
        auto arch = directory.parent_path();
        auto cmake = arch.parent_path();
        if (!std::filesystem::is_regular_file(exe) && directory.filename() == L"Debug" &&
            cmake.filename() == L"native-cmake" && cmake.parent_path().filename() == L"artifacts") {
            auto rid = arch.filename() == L"ARM64" ? L"win-arm64" : L"win-x64";
            exe = cmake.parent_path().parent_path() / L"bin" / arch.filename() / L"Debug" /
                L"net8.0-windows10.0.22621.0" / rid / L"TouchToys.exe";
        }
#endif
        if(writerRequested&&!settingsWriter){
            Open(hwnd);SetWindowTextW(status,Tr(L"\u539f\u751f\u8bbe\u7f6e\u5199\u5165\u670d\u52a1\u4e0d\u53ef\u7528"));return;
        }
        std::wstring command=L"\""+exe.wstring()+L"\" --native-settings";
        if(settingsWriter)command+=L" --native-settings-v2";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           exe.parent_path().c_str(), &startup, &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        } else {
            Open(hwnd);
            SetWindowTextW(status, touchtoys::app::Tr(L"找不到设置程序"));
        }
    }

    void Menu(HWND hwnd) {
        PanelShutdownGate::Operation operation(shutdownGate);if(!operation)return;
        if(!shutdownGate.Open())return;
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, 1, touchtoys::app::Tr(L"控制中心"));
        AppendMenuW(menu, MF_STRING, 4, touchtoys::app::Tr(L"台前调度"));
        if(!hybridUi)AppendMenuW(menu, MF_STRING, 6, touchtoys::app::Tr(L"后台任务列表"));
        AppendMenuW(menu, MF_STRING, 5, touchtoys::app::Tr(L"恢复停放的窗口"));
        AppendMenuW(menu, MF_STRING, 3, touchtoys::app::Tr(L"设置"));
        if(standaloneNative){
            devicePosture.Update(ReadDevicePosture());
            const auto posture=devicePosture.Current();
            AppendMenuW(menu,MF_STRING|MF_GRAYED,13,posture==DevicePosture::Slate?L"Windows posture: tablet":
                posture==DevicePosture::Laptop?L"Windows posture: laptop":L"Windows posture: unavailable");
        }
        if(manualTest&&settingsWriter)AppendMenuW(menu,MF_STRING,16,L"Import original TouchAssistant settings...");
        if(standaloneNative&&!relayThread)AppendMenuW(menu,MF_STRING|MF_GRAYED,15,L"Floating controls: layout only (input inactive)");
        if(!hybridUi&&standaloneNative&&startCompatibility&&!stageEdges&&!relayThread&&!reloadBlocked)AppendMenuW(menu,MF_STRING,14,L"Start transparent edges only");
        if(!hybridUi&&reloadEligible&&!reloadBlocked&&!stageEdges)AppendMenuW(menu,MF_STRING,7,PreparedTabletLeaseReady()?L"Resume native touch (tablet helper ready)":standaloneNative?L"Start / resume native input":L"Resume native touch after settings change");
        if(auto label=TabletLeaseMenuStatus();!label.empty())AppendMenuW(menu,MF_STRING|MF_GRAYED,9,label.c_str());
        if(tabletLease&&!tabletLease->StopRequested())AppendMenuW(menu,MF_STRING,8,L"Stop tablet volume suppression");
        if(tabletRequested){
            if(tabletScan)AppendMenuW(menu,MF_STRING,11,L"Cancel tablet device scan");
            else AppendMenuW(menu,MF_STRING|(CanScanTablet()?MF_ENABLED:MF_GRAYED),10,L"Scan and select tablet HID devices");
            AppendMenuW(menu,MF_STRING|(CanVerifyTablet()?MF_ENABLED:MF_GRAYED),12,L"Automatically verify tablet buttons");
        }
        AppendMenuW(menu, MF_STRING, 2, touchtoys::app::Tr(L"退出 TouchToys"));
        POINT p{};
        GetCursorPos(&p);
        const auto beforeMenu=IsWindowVisible(hwnd)?launcherFocus:CaptureLauncherFocus();
        SetForegroundWindow(hwnd);
        int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
            p.x, p.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        if(!operation||!IsWindow(hwnd))return;
        if (choice == 1) Open(hwnd,beforeMenu);
        if (choice == 5 && !touchtoys::shell::RestoreParkedWindows()) {
            Open(hwnd);
            SetWindowTextW(status,touchtoys::app::Tr(L"部分停放窗口未恢复"));
        }
        if (choice == 6) overview.Open(p);
        if (choice == 4) {if(hybridUi)OpenHybridStage(hwnd);else stage.Open();}
        if (choice == 3) OpenSettings(hwnd);
        if(choice==16&&manualTest)ImportLegacyForManualTest(hwnd);
        if (choice == 7 && resumeRelay && reloadEligible && !reloadBlocked&&!stageEdges) resumeRelay();
        if(choice==14&&startCompatibility&&!stageEdges&&!relayThread&&!reloadBlocked)startCompatibility();
        if(choice==8){StopTabletLease();StopTabletObserver();}
        if(choice==10)StartTabletScan(hwnd);
        if(choice==11)CancelTabletScan();
        if(choice==12)StartTabletVerification(hwnd);
        if (choice == 2){
            if(standaloneNative){BeginTerminalShutdown(PanelShutdownBudgetMs);shutdownGate.QuitWhenDrained();}
            else DestroyWindow(hwnd);
        }
    }
    void BeginTerminalShutdown(DWORD budget=0){
        if(!shutdownGate.Begin())return;
        pendingHybridNavigation.Cancel();
        terminalStarted=GetTickCount64();
        hybridActivation.Seal();
        urlMailbox.Seal();uiRuntime.Seal();if(ballOutside)ballOutside->Seal();
        // Signal settings workers before any other producer can consume
        // the shared terminal deadline.
        if(settingsWriter)settingsWriter->BeginShutdown();
        uiCenterEvents.Stop();ClearUiMedia();RevokeAllPresentations();
        if(standaloneNative&&stageEdges)stageEdges->Revoke();
        ++nativeSettingsGeneration;++centerGeneration;
        if(!centerWake->Close())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        centerTransition.Seal();
        StopCenterTimer(centerOwner);
        centerVisible=false;centerOwner=nullptr;
        CancelCenterWork();CancelLauncherDrag();
        reloadBlocked=true;reloadEligible=false;relayActionsCancelled=true; if(relayThread)relayThread->RequestStop();if(relayActions)relayActions->RequestStop();
        if(tabletObserver)tabletObserver->RequestStop();
        centerDrain.Close(RemainingPanelShutdownBudget(terminalStarted,GetTickCount64(),budget));
    }
    void HandleModalLifecycleWake(HWND hwnd){
        if(!modalLifecycleWake.Signaled())return;
        BeginTerminalShutdown(PanelShutdownBudgetMs);
        CancelTabletScan();CancelTabletVerification();StopTabletLease();
        if(relayActions)relayActions->Cancel();
        if(relayThread)relayThread->RequestStop();
        if(!ModalCancellationSession::CancelCurrent())RequestOwnedModalClose(hwnd);
    }
    void ReleaseTerminalResources(HWND hwnd,HANDLE owner=nullptr,DWORD budget=0){
        BeginTerminalShutdown(budget);
        if(!shutdownGate.EnterDestroy())return;
        modalLifecycleWake.Stop();
        if(!modalLifecycleWake.Confirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(!this->shutdownGate.OperationsDrained())this->shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        this->CancelLauncherDrag();
        this->reloadBlocked=true;this->reloadEligible=false;
        if(reloadSessionNotifications&&!WTSUnRegisterSessionNotification(hwnd))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        reloadSessionNotifications=false;
        if(relayThread)relayThread->RequestStop();if(relayActions)relayActions->RequestStop();
        if(ballOutside){ballOutside->Seal();}
        this->CancelRelayActions();
        for(size_t i=0;i<PresentationRoleCount;++i){
            if(presentationRestore[i].Waiting())presentationRestore[i].Fail();
            if(!presentationTimers.Stop(PresentationRestoreFirst+i))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        const bool manualCleanup=manualTest||productionDefault||compatibilityHotkey;
        auto remainingBudget=[&]()noexcept->DWORD{
            return owner||manualCleanup?RemainingPanelShutdownBudget(terminalStarted,GetTickCount64(),budget):0;
        };
        for(size_t i=0;i<PresentationRoleCount;++i){
            auto* lease=presentationLeases.Find(static_cast<PresentationRole>(i));
            const auto exitingPid=lease->HeldOwnerPid();
            if(!lease->ObserveExit(remainingBudget()))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            else if(exitingPid&&!ReleaseExitedPresentationGraphics(static_cast<PresentationRole>(i),exitingPid))shutdownEvidence.Record(ShutdownPart::Graphics,false);
        }
        if(!presentationLeases.Confirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(loop.Host().ExternalCaptureOwner())shutdownEvidence.Record(ShutdownPart::Graphics,false);
        // Signal independent producers before any bounded join consumes the shared deadline.
        stage.BeginStopSnapshots(remainingBudget());
        this->WatchStatus(hwnd,false);
        const bool volumeTimerStopped=relayTimers.Stop(TabletVolumeTimer);
        const bool scanTimerStopped=relayTimers.Stop(TabletScanTimer);
        if(!volumeTimerStopped||!scanTimerStopped)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        this->CancelTabletScan();
        // Retain job state and the OS thread handle until terminal evidence.
        // Stop was requested above; overlap restoration with local cleanup.
        // The helper's actual process exit is checked later against the same budget.
        this->CancelRelayEdge(hwnd);
        if(this->relayThread) {
            const bool joined=relayThread->StopWithin(remainingBudget());
            shutdownEvidence.Record(ShutdownPart::Relay,joined&&relayThread->StopConfirmed());
            if(joined)relayThread.reset();else shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        StopRelayTimers();this->nativeGamepad.reset();this->nativeDial.reset();for(auto& stick:this->nativeSticks) stick.reset();this->nativePad.reset();this->nativeArk.reset();this->nativeBall.reset();
        if(this->relayActions){
            const bool joined=relayActions->StopWithin(remainingBudget());
            shutdownEvidence.Record(ShutdownPart::Actions,joined&&relayActions->StopConfirmed());
            if(joined)relayActions.reset();else shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        if(!relayTimers.Confirmed())shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        this->overview.visibilityChanged={};this->stage.visibilityChanged={};
        this->overview.navigationFocusChanged={};this->stage.navigationFocusChanged={};
        this->RestoreTaskbar(hwnd);
        StopTaskbarTimer();
        const bool stageEdgesStopped=!stageEdges||stageEdges->Stop();
        const bool compatibilityHotkeyStopped=!compatibilityHotkey||UnregisterHotKey(hwnd,CompatibilityStopHotkey)!=FALSE;
        compatibilityHotkey=false;
        this->stageEdges.reset();
        const bool stageWindowStopped=stage.StopWindow();
        const bool overviewWindowStopped=overview.StopWindow();
        if(stage.SnapshotsAttempted())asyncCoverage.Attempt(AsyncProducer::StageSnapshot);
        const auto stageBudget=remainingBudget();
        StageStopEvidence stageProof;
        stageProof.Record(StageStopPart::Edges,stageEdgesStopped&&compatibilityHotkeyStopped);
        stageProof.Record(StageStopPart::Windows,stageWindowStopped&&overviewWindowStopped);
        stageProof.Record(StageStopPart::Thumbnails,stage.ThumbnailsStopped()&&overview.ThumbnailsStopped());
        stageProof.Record(StageStopPart::Snapshots,stage.StopSnapshots(stageBudget,owner));
        stageProof.Record(StageStopPart::Callbacks,!stage.visibilityChanged&&!overview.visibilityChanged&&!stage.navigationFocusChanged&&!overview.navigationFocusChanged);
        if(!stageProof.Clean()){
            shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            shutdownEvidence.Record(ShutdownPart::Graphics,false);
            atrium::Log((L"Native Stage stop unconfirmed: failed="+std::to_wstring(stageProof.failed)+L", unknown="+std::to_wstring(stageProof.Unknown())).c_str());
        }
        if(this->EnsureTaskbarJournal())
            this->shutdownEvidence.Record(ShutdownPart::Taskbar,touchtoys::input::TaskbarReveal::JournalAbsent(this->taskbarReveal->Journal()));
        const bool parkedRestored=touchtoys::shell::RestoreParkedWindows();
        this->shutdownEvidence.Record(ShutdownPart::ParkedWindows,parkedRestored);
        if(!parkedRestored)atrium::Log(L"Parked window recovery deferred");

        if(owner||(manualCleanup&&budget)){
            // Only outside the normal message loop, after closure of task
            // admissions, input producers, overlays and center subscriptions.
            ShowWindow(hwnd,SW_HIDE);
            if(!shutdownGate.OperationsDrained()||
               (owner?WaitForSupervisedDrain(centerDrain,owner,remainingBudget()):WaitForManualDrain(centerDrain,remainingBudget()))!=SupervisedDrainResult::Drained)
                shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        }
        const bool tabletObserverStopped=StopTabletObserver(remainingBudget(),true);
        const bool leaseStopped=!tabletLease||tabletLease->CloseRestored(remainingBudget());
        shutdownEvidence.Record(ShutdownPart::TabletLease,leaseStopped);
        if(leaseStopped)tabletLease.reset();else atrium::Log(L"Native tablet helper restoration/exit unconfirmed within shared budget");
        const bool brightnessStopped=brightnessWorker.Reap(remainingBudget());
        const bool uiBrightnessStopped=uiBrightnessWorker.Reap(remainingBudget());
        const bool iconsStopped=launcherIconWorker.Reap(remainingBudget());
        const bool installedAppsStopped=installedAppsWorker.Reap(remainingBudget());
        if(!uiBrightnessStopped||!brightnessStopped||!iconsStopped||!installedAppsStopped)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        const bool tabletJobsStopped=tabletJobThread.Reap(remainingBudget())&&
            (!tabletScan||tabletScan->done.load(std::memory_order_acquire))&&
            (!tabletVerify||(tabletVerify->done.load(std::memory_order_acquire)&&tabletVerify->cleanupConfirmed.load(std::memory_order_acquire)));
        if(!tabletJobsStopped)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        if(tabletJobsStopped){tabletScan.reset();tabletVerify.reset();tabletScanFromSettings=false;}
        // After workers and coroutine-owned references have drained, discard
        // the UI-owned completed results and remaining COM session reference.
        const bool requestsReleased=brightnessStopped&&iconsStopped&&centerDrain.Status()==DrainStatus::Drained&&
            ReleaseCompletedCenterRequests(radioRead,radioAction,mediaAction,brightnessRequest,hotspotRead,hotspotAction,artworkRequest,launcherIconRequest);
        mediaActionSession=nullptr;
        if(centerDrain.Status()==DrainStatus::Drained)uiMediaQuery.reset();
        CenterStopEvidence centerProof;
        centerProof.Record(CenterStopPart::Transition,centerTransition.TerminalSettled()&&!centerVisible&&!centerOwner&&!centerPolling_);
        centerProof.Record(CenterStopPart::Mailbox,centerWake->Closed());
        centerProof.Record(CenterStopPart::Timers,!centerControlsTimerActive&&!centerTimerDue&&centerTimer.Confirmed()&&launcherHoldTimer.Confirmed()&&uiMediaTimer.Confirmed()&&presentationTimers.Confirmed());
        centerProof.Record(CenterStopPart::Interaction,shutdownGate.OperationsDrained()&&!launcherMenuOpen&&!dragTile&&!dragPointer&&!dragTarget&&!launcherDrag.active&&!dragCancelling);
        centerProof.Record(CenterStopPart::Workers,uiBrightnessStopped&&brightnessStopped&&iconsStopped&&installedAppsStopped);
        centerProof.Record(CenterStopPart::Requests,requestsReleased&&!mediaActionSession&&!brightnessQueued&&!artworkWanted&&!launcherIconsWanted);
        centerProof.Record(CenterStopPart::Callbacks,centerDrain.Status()==DrainStatus::Drained);
        centerProof.Record(CenterStopPart::Subscriptions,energyEvents.Confirmed()&&networkEvents.Confirmed()&&
            std::all_of(watchedRadios.begin(),watchedRadios.end(),[](const auto& radio){return !radio;})&&
            std::all_of(radioEvents.begin(),radioEvents.end(),[](const auto& event){return event.Confirmed();}));
        centerProof.Record(CenterStopPart::MediaAudio,media.StopConfirmed()&&audioWatch.StopConfirmed()&&uiMediaLease->Empty()&&uiCenterEvents.Confirmed());
        centerProof.Record(CenterStopPart::Cache,launcherResources->Confirmed()&&artwork.bgra.empty()&&
            std::all_of(launcherIcons.begin(),launcherIcons.end(),[](const auto& loaded){return !loaded.value;}));
        if(!centerProof.Clean()){
            shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            atrium::Log((L"Native Center stop unconfirmed: failed="+std::to_wstring(centerProof.failed)+
                L", unknown="+std::to_wstring(centerProof.Unknown())).c_str());
        }

        // Only after delegates/query completion are proved, release the owner.
        const bool outsideStopped=[&]{if(!ballOutside)return true;ballOutside->Seal();const bool clean=ballOutside->StopConfirmed();ballOutside.reset();return clean;}();
        DrainOldRelayMessages(hwnd);
        // These producer lifetimes have already been sealed and drained. Drop
        // their queued owner messages without dispatching a stale continuation.
        MSG queued{};
        for(auto id:{CenterWake::Message,CenterTransition::Message,NativeUrlWakeMessage,touchtoys::ipc::UiRuntimeWake,UiCenterEvents::Message,UiCenterEvents::ExitMessage,HybridUiActivation::ExitMessage,OverlaySyncMessage,
                touchtoys::input::StageEdgeSession::MouseActivityMessage,touchtoys::input::StageEdgeSession::ForegroundMessage,ModalLifecycleWake::Message})
            while(PeekMessageW(&queued,hwnd,id,id,PM_REMOVE)){}
        RelayStopEvidence relayProof;
        auto proven=[&](ShutdownPart part){return (shutdownEvidence.confirmed&static_cast<uint32_t>(part))!=0;};
        relayProof.Record(RelayStopPart::Transport,proven(ShutdownPart::Relay)&&!relayThread&&!relayStarting);
        relayProof.Record(RelayStopPart::Actions,proven(ShutdownPart::Actions)&&!relayActions&&relayActionsCancelled);
        relayProof.Record(RelayStopPart::Timers,relayTimers.Confirmed()&&taskbarTimer.Confirmed());
        relayProof.Record(RelayStopPart::Observers,foregroundMonitor.StopConfirmed()&&gameInput.ShutdownConfirmed()&&!gameInputOwner&&!penObserver&&tabletObserverStopped&&!tabletObserver);
        relayProof.Record(RelayStopPart::ProfileAccess,true);
        relayProof.Record(RelayStopPart::Overlays,outsideStopped&&touchtoys::ui::OverlayHost::AllStopped()&&!nativeBall&&!nativeArk&&!nativePad&&!nativeDial&&!nativeGamepad&&!ballOutside&&
            std::none_of(nativeSticks.begin(),nativeSticks.end(),[](const auto& stick){return bool(stick);}));
        relayProof.Record(RelayStopPart::Queues,hybridActivation.Confirmed()&&pendingHybridNavigation.Empty()&&urlMailbox.Confirmed()&&penPending.empty()&&padBuiltins.empty()&&!gamepadWakeQueued&&!multiCenterOwned&&relayRouter.Idle());
        relayProof.Record(RelayStopPart::Callbacks,centerDrain.Status()==DrainStatus::Drained&&shutdownGate.OperationsDrained());
        if(!relayProof.Clean()){
            shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            atrium::Log((L"Native Relay stop unconfirmed: failed="+std::to_wstring(relayProof.failed)+L", unknown="+std::to_wstring(relayProof.Unknown())).c_str());
        }
        const bool centerEventReleased=centerDrain.Status()==DrainStatus::Drained&&centerDrain.ReleaseEvent();
        if(!centerEventReleased)shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
        // Gather runtime terminal results without conflating them with
        // complete, audited lifetime coverage. Preserve the release gate.
        asyncCoverage.Record(AsyncProducer::Center,centerProof.Clean()&&centerEventReleased);
        asyncCoverage.Record(AsyncProducer::Relay,relayProof.Clean()&&centerEventReleased);
        asyncCoverage.Record(AsyncProducer::TabletJob,tabletJobsStopped);
        asyncCoverage.Record(AsyncProducer::StageSnapshot,stageProof.Clean());
        asyncCoverage.Record(AsyncProducer::StageEdges,stageProof.Clean());
        if(standaloneNative&&asyncCoverage.Clean()&&tabletJobsStopped&&centerEventReleased&&centerProof.Clean()&&relayProof.Clean()&&stageProof.Clean()&&
           foregroundMonitor.StopConfirmed()&&!tabletVerify)
            shutdownEvidence.Record(ShutdownPart::AsyncWork,true);
        if(standaloneNative)atrium::Log(L"Native producer evidence: attempted=0x%02X confirmed=0x%02X failed=0x%02X unknown=0x%02X unaudited=0x%02X",
            asyncCoverage.attempted,asyncCoverage.confirmed,asyncCoverage.failed,asyncCoverage.Unknown(),asyncCoverage.Unaudited());
        if(this->trayReady){
            if(!Shell_NotifyIconW(NIM_DELETE,&this->icon))shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            else this->trayReady=false;
        }
        this->loop.Host().Detach(hwnd);
        auto& graphicsDrain=this->loop.Host().BeginTerminalCapture(remainingBudget());
        const bool graphicsDrained=owner?WaitForSupervisedDrain(graphicsDrain,owner,remainingBudget())==SupervisedDrainResult::Drained:
            (manualCleanup&&budget?WaitForManualDrain(graphicsDrain,remainingBudget())==SupervisedDrainResult::Drained:graphicsDrain.Status()==DrainStatus::Drained);
        this->shutdownEvidence.Record(ShutdownPart::Graphics,graphicsDrained&&this->loop.ReleaseTerminalWake(graphicsDrain));
        if(manualTest)atrium::Log(L"Manual test local evidence: center=%u/%u/%u relay=%u/%u/%u stage=%u/%u/%u attempted=%u (confirmed/failed/unknown)",
            centerProof.confirmed,centerProof.failed,centerProof.Unknown(),relayProof.confirmed,relayProof.failed,relayProof.Unknown(),stageProof.confirmed,stageProof.failed,stageProof.Unknown(),asyncCoverage.attempted);
        this->shutdownGate.Finish();
    }
    void UpdatePower() const {
        SYSTEM_POWER_STATUS power{};
        wchar_t label[100]{};
        wcscpy_s(label,Tr(L"无法读取电源状态"));
        if (GetSystemPowerStatus(&power)) {
            const wchar_t* supply = power.ACLineStatus == 1 ? touchtoys::app::Tr(L"交流电源") :
                power.ACLineStatus == 0 ? touchtoys::app::Tr(L"电池供电") : touchtoys::app::Tr(L"电源来源未知");
            if (power.BatteryLifePercent <= 100)
                swprintf_s(label, L"%s   %u%%", supply, unsigned(power.BatteryLifePercent));
            else wcscpy_s(label, supply);
        }
        SetWindowTextW(status, label);
    }
};

LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        panel = static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(panel));
    }
    if (!panel) return DefWindowProcW(hwnd, msg, wp, lp);
    if(msg==ModalLifecycleWake::Message){panel->HandleModalLifecycleWake(hwnd);return 0;}
    if(msg!=WM_NCCREATE&&msg!=WM_CREATE&&panel->shutdownGate.Open()&&!panel->supervisorAdmission.Open())
        panel->BeginTerminalShutdown(PanelShutdownBudgetMs);
    if(!panel->shutdownGate.Allows(msg)){
        if(msg==WM_PAINT){PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);EndPaint(hwnd,&paint);}
        if(msg==WM_QUERYENDSESSION)return TRUE;
        return 0;
    }
    if(msg==WM_NCDESTROY&&!panel->shutdownGate.Open()){
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    if (panel->taskbarCreated && msg == panel->taskbarCreated) {
        panel->RegisterTray(hwnd);
        if (!panel->trayReady && !IsWindowVisible(hwnd)) panel->Open(hwnd);
        return 0;
    }
    switch (msg) {
    case touchtoys::ipc::UiRuntimeWake:panel->uiRuntime.Dispatch([&](const auto& request){panel->DispatchUiRuntime(hwnd,request);});return 0;
    case Panel::SettingsChangedMessage:if(panel->settingsChanged)panel->settingsChanged();return 0;
    case Panel::SettingsErrorMessage:panel->PollSettingsErrors();return 0;
    case Panel::PadBuiltinMessage:panel->DrainPadBuiltin(hwnd);return 0;
    case NativeUrlWakeMessage:panel->DrainUrl(hwnd);return 0;
    case Panel::OverlaySyncMessage:panel->SyncBall(hwnd);return 0;
    case touchtoys::input::PhysicalRecordingSource::Message:
        if(!panel->settingsRecording.OnWake())panel->StopSettingsRecording();
        return 0;
    case SettingsTabletScan::ExitMessage:
        if(panel->settingsTabletScan.Active()&&!panel->settingsTabletScan.Live())panel->StopSettingsTabletScan();
        return 0;
    case SettingsRecordingSession::ExitMessage:
        if(panel->settingsRecording.Active()&&!panel->settingsRecording.Live())panel->StopSettingsRecording();
        return 0;
    case touchtoys::input::GameInputSource::Message:
        if(panel->settingsRecording.Active()){panel->settingsRecording.OnGameInput();return 0;}
    case Panel::XboxContextMessage:panel->DrainGameInput(hwnd);return 0;
    case Panel::GamepadWakeMessage:panel->gamepadWakeQueued=false;panel->TickGamepad(hwnd);return 0;
    case HybridUiActivation::ExitMessage:
        if(panel->hybridUi&&panel->OverlayLayoutOnly()&&panel->relayDesktop.CanInteract())panel->hybridActivation.ObserveExit(hwnd,TP_WAIT_RESULT(wp),uintptr_t(lp),[&](bool desired,uint64_t deadline){
            using namespace touchtoys::ipc;
            if(!CenterDialExitAllowed(true,GetTickCount64(),deadline,panel->uiCenterEvents.Confirmed(),
                panel->shutdownGate.Open()&&!panel->AnyPresentationHeld()&&panel->relayDesktop.CanInteract()))return false;
            const auto result=panel->HandleUiRuntime(hwnd,desired?UiRuntimeOp::ShowDial:UiRuntimeOp::HideDial);
            return result&&*result==(desired?3:1);
        });
        else panel->hybridActivation.CancelPending();
        return 0;
    case GamepadEditSession::ExitMessage:
        if(panel->gamepadEdit.Active()&&!panel->gamepadEdit.Live())panel->CancelGamepadEditor(!panel->OverlayDisplayAllowed());
        return 0;
    case UiCenterEvents::Message:panel->uiCenterEvents.OnWake();return 0;
    case PresentationLease::ExitMessage:{
        if(wp>=PresentationRoleCount)return 0;
        const auto role=static_cast<PresentationRole>(wp);
        auto& lease=panel->Lease(role);
        const auto exitedPid=lease.HeldOwnerPid();
        const bool exitedShared=lease.SharedOnly();
        if(panel->presentationLeases.ObserveExitNotice(wp,lp)){
            const bool graphicsReleased=panel->ReleaseExitedPresentationGraphics(role,exitedPid);
            if(!graphicsReleased)panel->shutdownEvidence.Record(ShutdownPart::Graphics,false);
            panel->RevokePresentation(role);
            panel->Restore(role).Begin(graphicsReleased,exitedShared,GetTickCount64());
            panel->FinishPresentationRestore(hwnd,role);
            panel->SyncBall(hwnd);
        }
        return 0;
    }
    case UiCenterEvents::ExitMessage:if(panel->uiCenterEvents.OnExit()){panel->uiRuntime.Cancel();panel->ClearUiMedia();}return 0;
    case CenterWake::Message:panel->PollCenterControls(hwnd);return 0;
    case CenterTransition::Message:panel->ApplyCenterTransition(hwnd);return 0;
    case touchtoys::input::OutsideWatch::Message:
        if(panel->nativeBall&&!panel->relayActionsCancelled&&panel->relayDesktop.CanInteract())panel->nativeBall->ConsumeOutside();
        return 0;
    case touchtoys::input::ForegroundMonitor::Message:

    case touchtoys::input::PenTailObserver::Message:panel->DrainPen(hwnd);return 0;
    case touchtoys::input::TabletHidObserver::Message:panel->DrainTablet(hwnd);return 0;
    case touchtoys::input::TabletHidObserver::StatusMessage:panel->TabletStatus(hwnd);return 0;
    case WM_HOTKEY:
        if(wp==Panel::CompatibilityStopHotkey&&panel->compatibilityHotkey){panel->BeginTerminalShutdown(PanelShutdownBudgetMs);ModalCancellationSession::CancelCurrent();RequestOwnedModalClose(hwnd);panel->shutdownGate.QuitWhenDrained();return 0;}
        if(panel->PenHotkey(hwnd,wp))return 0;break;
    case WM_TIMER:
        if(panel->relayTimers.WasOurId(wp)){
            const auto logical=panel->relayTimers.Resolve(hwnd,wp);
            if(!logical)return 0;
            wp=logical;
        }else if(wp>=Panel::ArkProfileTimer&&wp<=Panel::TabletScanTimer)return 0;
        if(panel->presentationTimers.WasOurId(wp)){
            const auto timer=panel->presentationTimers.Resolve(hwnd,wp);
            if(timer>=Panel::PresentationRestoreFirst&&timer<=Panel::PresentationRestoreLast)
                panel->FinishPresentationRestore(hwnd,static_cast<PresentationRole>(timer-Panel::PresentationRestoreFirst));
            else if(timer>=Panel::PresentationTimerFirst&&timer<Panel::PresentationRestoreFirst)
                panel->TickPresentation(hwnd,static_cast<PresentationRole>(timer-Panel::PresentationTimerFirst));
            return 0;
        }
        if(panel->uiMediaTimer.WasOurId(wp)){
            if(panel->uiMediaTimer.Resolve(hwnd,wp)==420)panel->ClearUiMedia();
            return 0;
        }
        if(panel->centerTimer.WasOurId(wp)){
            if(panel->centerTimer.Resolve(hwnd,wp)==Panel::CenterControlsTimer){
                const bool stopped=panel->centerTimer.Stop(Panel::CenterControlsTimer);
                panel->centerTimerDue=0;
                if(stopped&&panel->CenterInteractive())panel->PollCenterControls(hwnd);
                else if(!stopped){panel->shutdownEvidence.Record(ShutdownPart::AsyncWork,false);panel->Hide(hwnd);}
            }
            return 0;
        }
        if(wp==Panel::CenterControlsTimer)return 0;
        if(panel->taskbarTimer.WasOurId(wp)){
            if(panel->taskbarTimer.Resolve(hwnd,wp)==Panel::TaskbarRestoreTimer)panel->RestoreTaskbar(hwnd);
            return 0;
        }

        if(wp==Panel::TabletVolumeTimer){panel->PollTabletLease(hwnd);return 0;}
        if(wp==Panel::TabletScanTimer){panel->PollTabletScan(hwnd);return 0;}
        if(wp==Panel::PenTimer){panel->PollPen(hwnd);return 0;}
        if(wp==Panel::XboxTimer) {if(panel->gameInputRequested)panel->DrainGameInput(hwnd,true);return 0;}
        if(wp==Panel::GamepadTimer) {panel->TickGamepad(hwnd);return 0;}
        if(wp==Panel::DialProfileTimer) {if(panel->nativeDial && !panel->relayActionsCancelled) panel->nativeDial->PollForeground();return 0;}
        if(wp==Panel::ArkProfileTimer) {if(panel->nativeArk && !panel->relayActionsCancelled) panel->nativeArk->PollForeground();return 0;}
        if(wp==Panel::TaskbarRestoreTimer)return 0;
        if(panel->stageEdges && panel->stageEdges->Timer(wp)) return 0;
        break;
    case touchtoys::input::StageEdgeSession::MouseActivityMessage:
        if(panel->stageEdges) panel->stageEdges->MouseActivity();
        return 0;
    case touchtoys::input::StageEdgeSession::ForegroundMessage:
        if(panel->stageEdges) panel->stageEdges->ForegroundChanged();
        return 0;
    case touchtoys::input::RelayThread::ActionMessage:
        if(panel->relayThread&&panel->relayThread->Status()==touchtoys::input::RelayThreadStatus::Running)panel->DrainRelay(hwnd);return 0;
    case touchtoys::input::RelayThread::StateMessage:
        if(!panel->relayThread)return 0;
        if(panel->relayThread->Status()==touchtoys::input::RelayThreadStatus::Starting)return 0;
        if(panel->relayThread->Status()!=touchtoys::input::RelayThreadStatus::Running){
            panel->shutdownEvidence.Record(ShutdownPart::Relay,false);
            panel->reloadBlocked=true;panel->reloadEligible=false;panel->CancelRelayEdge(hwnd);
        }else {panel->StartOverlayWindows(hwnd);panel->StartPhysicalPreview(hwnd);panel->StartTabletPreview(hwnd);if(panel->gameInputRequested&&panel->xboxRequested&&!panel->gameInput.Active()){
            panel->gameInputOwner=hwnd;if(!panel->gameInput.Start(hwnd)){
                atrium::Log(L"GameInput startup failed: stage=%u HRESULT=0x%08X",panel->gameInput.StartStage(),static_cast<unsigned>(panel->gameInput.StartError()));
                panel->FailGameInput();
            }
        }panel->DrainGameInput(hwnd);}
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (panel->stageEdges) panel->stageEdges->Session(wp);
        if(wp==WTS_SESSION_LOCK || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT ||
            wp==WTS_SESSION_LOGOFF) {
            panel->urlMailbox.Cancel();
            ++panel->nativeSettingsGeneration;
            if(IsWindowVisible(hwnd))panel->Hide(hwnd);else panel->WatchStatus(hwnd,false);
            panel->reloadBlocked=true;panel->reloadEligible=false;
            panel->CancelRelayActions();
            panel->overview.Close();
            panel->RestoreTaskbar(hwnd);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if(panel->stageEdges){
            if(panel->standaloneNative){panel->stageEdges->Revoke();panel->reloadBlocked=true;panel->reloadEligible=false;}
            else panel->stageEdges->Rebuild();
        }
        panel->RefitCenter(hwnd);panel->uiCenterEvents.PowerChanged();if(panel->centerVisible)panel->centerWake->Signal(CenterPowerChanged);
        break;
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:panel->RefreshCenterPalette(hwnd);break;
    case WM_SETTINGCHANGE:
        panel->RefreshCenterPalette(hwnd);
        if(panel->standaloneNative&&lp&&IsPostureNotification(reinterpret_cast<const wchar_t*>(lp))){
            if(panel->devicePosture.Update(ReadDevicePosture()))
                atrium::Log(L"Windows convertible posture changed (diagnostic only)");
        }
        if(wp==SPI_SETWORKAREA)panel->RefitCenter(hwnd);panel->uiCenterEvents.PowerChanged();if(panel->centerVisible)panel->centerWake->Signal(CenterPowerChanged);
        break;
    case WM_EXITSIZEMOVE:
        panel->FitCurrentCenter(hwnd);
        break;
    case WM_COPYDATA: {
        auto data = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if(data&&data->dwData==NativeUrlCopyId)return panel->QueueUrl(hwnd,data)?TRUE:FALSE;
        namespace input = touchtoys::input;
        input::GesturePacket packet{};
        if (input::DecodeGesture(data, packet)) {
            if (data->dwData == input::OverviewId)
                return panel->overview.Gesture(packet.token,packet.phase,{packet.x,packet.y},packet.distance);
            return panel->stage.Gesture(packet);
        }
        POINT origin{};
        if (!input::DecodeBottom(data, origin)) return FALSE;
        return panel->BeginBottom(hwnd, origin);
    }
    case WM_APP + 3:
        if (wp > 2) return FALSE;
        return panel->UpdateBottom(hwnd,static_cast<int>(wp),static_cast<double>(lp)/100.0);
    case OpenPanelMessage:
        panel->Open(hwnd);
        return 1;
    case WM_APP + 1:
        if (lp == WM_LBUTTONUP) { if(panel->hybridUi)panel->OpenSettings(hwnd);else panel->Open(hwnd); }
        if (lp == WM_RBUTTONUP) panel->Menu(hwnd);
        return 0;
    case WM_CLOSE:
        if (panel->trayReady) panel->Hide(hwnd);
        else if(panel->standaloneNative){panel->BeginTerminalShutdown(PanelShutdownBudgetMs);panel->shutdownGate.QuitWhenDrained();}
        else DestroyWindow(hwnd);
        return 0;
    case WM_CREATE:
        panel->clockLabel=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_CENTER|SS_CENTERIMAGE,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->dateLabel=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_CENTER|SS_CENTERIMAGE,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        if(!panel->clockLabel||!panel->dateLabel)return -1;panel->UpdateClock();
        panel->status = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER |
            SS_CENTERIMAGE, 0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->volume = CreateWindowW(TRACKBAR_CLASSW, touchtoys::app::Tr(L"输出音量"), WS_CHILD | WS_VISIBLE |
            WS_TABSTOP | TBS_NOTICKS | TBS_VERT, 0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->mute = CreateWindowW(L"BUTTON", touchtoys::app::Tr(L"静音"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->network = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER |
            SS_ENDELLIPSIS, 0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->powerButton = CreateWindowW(L"BUTTON", touchtoys::app::Tr(L"电源"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->mediaLabel = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER |
            SS_ENDELLIPSIS, 0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->artworkControl=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->launchersButton=CreateWindowW(L"BUTTON",Tr(L"\u5feb\u6377\u5e94\u7528"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->centerToolsButton=CreateWindowW(L"BUTTON",Tr(L"\u5de5\u5177"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        if(!panel->artworkControl||!panel->launchersButton||!panel->centerToolsButton)return -1;
        for(size_t i=0;i<panel->directTools.size();++i){panel->directTools[i]=CreateWindowW(L"BUTTON",Tr(Panel::DirectNames[i]),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,hwnd,nullptr,nullptr,nullptr);if(!panel->directTools[i])return -1;}
        panel->launcherPrevious=CreateWindowW(L"BUTTON",L"<",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->launcherNext=CreateWindowW(L"BUTTON",L">",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        if(!panel->launcherPrevious||!panel->launcherNext)return -1;
        for(auto& tile:panel->launcherTiles){
            tile=CreateWindowW(L"BUTTON",L"",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
            if(!tile||!SetWindowSubclass(tile,Panel::LauncherTileProc,1,reinterpret_cast<DWORD_PTR>(panel)))return -1;
        }
        panel->RefreshLauncherGrid();
        panel->wifiButton = CreateWindowW(L"BUTTON", L"Wi-Fi", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->playbackButton = CreateWindowW(L"BUTTON", touchtoys::app::Tr(L"播放/暂停"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 1, 1, hwnd, nullptr, nullptr, nullptr);
        panel->bluetoothButton=CreateWindowW(L"BUTTON",Tr(L"\u84dd\u7259"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->previousButton=CreateWindowW(L"BUTTON",Tr(L"\u4e0a\u4e00\u9996"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->nextButton=CreateWindowW(L"BUTTON",Tr(L"\u4e0b\u4e00\u9996"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->brightness=CreateWindowW(TRACKBAR_CLASSW,Tr(L"\u4eae\u5ea6"),WS_CHILD|WS_VISIBLE|WS_TABSTOP|TBS_NOTICKS|TBS_VERT,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->brightnessLabel=CreateWindowW(L"STATIC",Tr(L"\u4eae\u5ea6"),WS_CHILD|WS_VISIBLE|SS_CENTER|SS_CENTERIMAGE,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->hotspotButton=CreateWindowW(L"BUTTON",Tr(L"\u79fb\u52a8\u70ed\u70b9"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->energyButton=CreateWindowW(L"BUTTON",Tr(L"\u8282\u80fd\u6a21\u5f0f"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->flightButton=CreateWindowW(L"BUTTON",Tr(L"\u98de\u884c\u6a21\u5f0f"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        panel->rotationButton=CreateWindowW(L"BUTTON",Tr(L"\u65cb\u8f6c\u9501\u5b9a"),WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,1,1,hwnd,nullptr,nullptr,nullptr);
        if(!panel->brightness||!panel->brightnessLabel||!panel->hotspotButton||!panel->energyButton||!panel->flightButton||!panel->rotationButton)return -1;
        SendMessageW(panel->brightness,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));
        EnableWindow(panel->brightness,FALSE);
        if (!panel->wifiButton || !panel->bluetoothButton || !panel->previousButton || !panel->nextButton || !panel->playbackButton || !panel->mediaLabel || !panel->status || !panel->volume || !panel->mute || !panel->network || !panel->powerButton) return -1;
        SendMessageW(panel->volume, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        for(auto button:{panel->wifiButton,panel->bluetoothButton,panel->energyButton,panel->flightButton,panel->hotspotButton,panel->powerButton,panel->rotationButton,panel->mute,panel->previousButton,panel->playbackButton,panel->nextButton})SendMessageW(button,BM_SETSTYLE,BS_OWNERDRAW,TRUE);
        panel->UpdatePower();
        return 0;
    case WM_SHOWWINDOW:
        panel->WatchStatus(hwnd, wp != 0);
        PostMessageW(hwnd,Panel::OverlaySyncMessage,0,0);
        break;
    case WM_APP + 12:
        {
            PanelShutdownGate::Operation operation(panel->shutdownGate);
            const auto generation=panel->centerGeneration;
            if(operation&&panel->CenterInteractive()){
                panel->ReadNetwork();
                if(operation&&panel->CenterInteractive()&&generation==panel->centerGeneration){panel->nextSwitchRead=0;panel->centerWake->Signal(CenterRadioChanged|CenterPowerChanged);}
            }
        }
        break;
    case WM_DEVICECHANGE:
        if(panel->CenterInteractive())panel->centerWake->Signal(CenterVolumeChanged);
        break;
    case WM_COMMAND:
        if(HIWORD(wp)==BN_CLICKED){
            auto button=reinterpret_cast<HWND>(lp);
            for(size_t i=0;i<panel->directTools.size();++i)if(button==panel->directTools[i]){panel->OpenCenterTools(hwnd,UINT(Panel::DirectTools[i]),button);return 0;}
            if(button==panel->wifiButton){panel->StartRadio(RadioCommand::Wifi);return 0;}
            if(button==panel->bluetoothButton){panel->StartRadio(RadioCommand::Bluetooth);return 0;}
            if(button==panel->previousButton){panel->StartMedia(MediaCommand::Previous);return 0;}
            if(button==panel->playbackButton){panel->StartMedia(MediaCommand::Toggle);return 0;}
            if(button==panel->nextButton){panel->StartMedia(MediaCommand::Next);return 0;}
            if(button==panel->launchersButton){panel->OpenLauncherMenu(hwnd);return 0;}
            if(button==panel->centerToolsButton){panel->OpenCenterTools(hwnd);return 0;}
            if(button==panel->launcherPrevious){panel->ChangeLauncherPage(-1);return 0;}
            if(button==panel->launcherNext){panel->ChangeLauncherPage(1);return 0;}
            if(panel->InvokeLauncherTile(hwnd,button))return 0;
            if(button==panel->hotspotButton){panel->StartHotspot();return 0;}
            if(button==panel->energyButton){panel->OpenSystemSwitch(hwnd,L"ms-settings:batterysaver");return 0;}
            if(button==panel->flightButton){panel->OpenSystemSwitch(hwnd,L"ms-settings:network-airplanemode");return 0;}
            if(button==panel->rotationButton){panel->OpenSystemSwitch(hwnd,L"ms-settings:display");return 0;}
        }
        if (reinterpret_cast<HWND>(lp) == panel->powerButton && HIWORD(wp) == BN_CLICKED) {
            CenterTransition::Scope transition(panel->centerTransition);
            PanelShutdownGate::Operation operation(panel->shutdownGate);
            const auto generation=panel->centerGeneration;
            auto current=[&]{return bool(operation)&&panel->CenterActionLive(generation);};
            if(!current()||panel->launcherMenuOpen)return 0;
            panel->launcherMenuOpen=true;
            bool menuReleased=true;
            DWORD action = SelectPowerAction(hwnd,panel->powerButton,current,menuReleased);
            panel->launcherMenuOpen=false;
            if(!menuReleased)panel->shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            if(!current())return 0;
            bool restored=true;
            const bool executed=action&&ExecutePowerAction(action,current,restored);
            if(!restored)panel->shutdownEvidence.Record(ShutdownPart::Actions,false);
            if(!current())return 0;
            if (executed) {
                if (panel->trayReady) panel->Hide(hwnd);
            } else if (action) SetWindowTextW(panel->status, touchtoys::app::Tr(L"电源操作失败"));
            return 0;
        }
        if (reinterpret_cast<HWND>(lp) == panel->mute && HIWORD(wp) == BN_CLICKED)
            panel->Audio(Panel::AudioAction::ToggleMute);
        break;
    case WM_HSCROLL:
    case WM_VSCROLL:
        if(reinterpret_cast<HWND>(lp)==panel->brightness){panel->QueueBrightness(100-int(SendMessageW(panel->brightness,TBM_GETPOS,0,0)));return 0;}
        if (reinterpret_cast<HWND>(lp) == panel->volume &&
            LOWORD(wp) != TB_THUMBTRACK && LOWORD(wp) != TB_ENDTRACK)
            panel->Audio(Panel::AudioAction::SetLevel);
        break;
    case WM_DPICHANGED: {
        if(panel->centerSizing)return 0;
        if(panel->bottomTracking){panel->bottomTracking=false;panel->centerToken=0;panel->Hide(hwnd);}
        auto bounds=reinterpret_cast<const RECT*>(lp);
        if(bounds)panel->FitCenter(hwnd,MonitorFromRect(bounds,MONITOR_DEFAULTTONEAREST),{bounds->left,bounds->top},HIWORD(wp));
        return 0;
    }
    case WM_CTLCOLORSTATIC:{
        auto dc=reinterpret_cast<HDC>(wp);auto control=reinterpret_cast<HWND>(lp);
        SetTextColor(dc,panel->CenterText());SetBkMode(dc,OPAQUE);
        auto bg=control==panel->mediaLabel?panel->CenterCard():panel->CenterBackground();
        SetBkColor(dc,bg);SetDCBrushColor(dc,bg);return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_ERASEBKGND:
        if(panel->centerMaterial==MaterialKind::Solid){RECT r{};GetClientRect(hwnd,&r);Panel::PaintColor(reinterpret_cast<HDC>(wp),r,panel->CenterBackground());return 1;}
        break;
    case WM_DRAWITEM:
        if(lp&&(panel->DrawArtwork(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp))||panel->DrawCenterButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp))||panel->DrawLauncherTile(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp))))return TRUE;
        break;
    case WM_SIZE:
        panel->CancelLauncherDrag();
        if(wp!=SIZE_MINIMIZED)panel->LayoutCenter(hwnd);
        panel->loop.Host().Invalidate(hwnd);
        return 0;
    case WM_POWERBROADCAST:
        if(wp==PBT_APMSUSPEND){if(panel->standaloneNative&&panel->stageEdges)panel->stageEdges->Revoke();panel->urlMailbox.Cancel();++panel->nativeSettingsGeneration;if(IsWindowVisible(hwnd))panel->Hide(hwnd);else panel->WatchStatus(hwnd,false);panel->reloadBlocked=true;panel->reloadEligible=false;panel->CancelRelayActions();}
        panel->UpdatePower();panel->uiCenterEvents.PowerChanged();
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && IsWindowVisible(hwnd) && panel->trayReady&&!panel->launcherMenuOpen)
            panel->Hide(hwnd);
        break;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { if(panel->launcherEditing){panel->SetLauncherEditing(false);return 0;} SendMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
        break;
    case WM_DESTROY:
        panel->ReleaseTerminalResources(hwnd);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int RunPanel(HINSTANCE instance,StartupOptions options,const LifecycleHandles* lifecycle=nullptr,ShutdownEvidence* completed=nullptr,SupervisorPendingExit* normalJournal=nullptr,bool* modeChange=nullptr) {
    if(options.conflict){atrium::Log(L"Standalone mode conflicts with direct edge preview or privileged tablet volume flags");return 2;}
    ManualTestGuard manualGuard;
    if(options.productionDefault){
        if(lifecycle||options.manualTest||!SupervisorReleaseApproved||!SupervisorUIAccess(GetCurrentProcess())||!manualGuard.Acquire())return 4;
        auto file=SettingsPath(),lock=file;lock+=L".writer.lock";
        if(!ManualPlainPath(file.parent_path(),true)||!ManualPlainPath(file,false)||!ManualPlainPath(lock,false))return 4;
        const auto local=LocalDirectory();
        SupervisorPendingExit pending(local/L"TouchToys.supervisor-pending-exit.v1");
        touchtoys::input::InputOwner probe;
        if(!pending.ClearForStart()||ReadDefaultRoute(SettingsPath(),SupervisorReleaseApproved,true)!=DefaultRoute::Resident||!probe.Acquire())return 4;
        probe.Release();if(!probe.Released())return 4;
    }
    if(options.manualTest){
        if(lifecycle||!manualGuard.Acquire()){MessageBoxW(nullptr,L"Close all TouchToys instances and Core before running the native test.",L"TouchToys Native TEST",MB_OK|MB_ICONWARNING);return 4;}
        const auto local=LocalDirectory();
        SupervisorPendingExit pending(local/L"TouchToys.supervisor-pending-exit.v1");
        touchtoys::input::InputOwner probe;
        if(!pending.ClearForStart()||!ManualSettingsPreflight(local)||!probe.Acquire()){
            MessageBoxW(nullptr,L"Existing input owner, unresolved supervisor recovery, or unsafe test settings path. Test not started.",L"TouchToys Native TEST",MB_OK|MB_ICONWARNING);return 4;
        }
        probe.Release();if(!probe.Released())return 4;
    }
    ResidentInstance resident;
    if(lifecycle||options.manualTest||options.productionDefault){
        if(!resident.TryAcquireExclusive())return 4;
        if(lifecycle&&WaitForSingleObject(lifecycle->owner,0)!=WAIT_TIMEOUT)return 9;
        if(lifecycle&&WaitForSingleObject(lifecycle->stop,0)!=WAIT_TIMEOUT)return 4;
    }else if (!resident.AcquireOrOpen()) return 0;
    if(PresentationLease::AnyRestartBlocked()){atrium::Log(L"Prior presentation host has not exited; native owner startup refused");return 4;}
    if(options.productionDefault&&(!normalJournal||!normalJournal->Begin()))return 4;
    if (!touchtoys::shell::RestoreParkedWindows()) atrium::Log(L"Some parked windows still require recovery");
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 1;
    // On an unconfirmed settings stop, a callback-free writer can outlive
    // Panel safely, but must be joined before the resident guard is released.
    std::unique_ptr<touchtoys::ipc::SettingsServer> retiringWriter;
    Panel panel;
    if(options.manualTest&&options.hybridUi)panel.loop.Host().SetPeerPrivacyCheck([&panel]{return panel.CheckPresentationPeerPrivacy();});
    if(lifecycle)panel.supervisorAdmission={lifecycle->owner,lifecycle->stop};
    panel.standaloneNative=options.standalone;panel.writerRequested=options.writer;panel.manualTest=options.manualTest;panel.productionDefault=options.productionDefault;panel.hybridUi=options.hybridUi;
    // Standalone excludes legacy direct edges. No relay or action worker
    // has been attempted yet; this evidence says nothing about real fingers.
    if(options.standalone){
        panel.shutdownEvidence.Record(ShutdownPart::Relay,true);
        panel.shutdownEvidence.Record(ShutdownPart::Actions,true);
    }
    panel.xboxRequested=options.xbox;panel.gameInputRequested=options.xbox||options.gameInput;panel.physicalRequested=options.physical;
    panel.stage.UseEventGamepad(options.gameInput);panel.overview.UseEventGamepad(options.gameInput);
    panel.tabletRequested=options.tablet;panel.tabletVolumeRequested=options.tabletVolume;
    std::unique_ptr<SettingsSignal> signal;
    try { if(!options.standalone)signal = std::make_unique<SettingsSignal>(); }
    catch (const winrt::hresult_error&) { atrium::Log(L"Settings notification pipe unavailable"); }
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = PanelProc;
    wc.lpszClassName = WindowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    if (!RegisterClassW(&wc)) return 1;
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST, WindowClass, L"TouchToys Control Center",
        WS_POPUP | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 450, 850,
        nullptr, nullptr, instance, &panel);
    if (!hwnd) return 1;
    ModalCancellationSession modalSession(hwnd,lifecycle?lifecycle->owner:nullptr,lifecycle?lifecycle->stop:nullptr);
    if(panel.standaloneNative)panel.devicePosture.Update(ReadDevicePosture());
    const bool globalPreview=options.global,ballPreview=options.ball,arkPreview=options.ark,
        padPreview=options.pad,dialPreview=options.dial,gamepadPreview=options.gamepad;
    {
        const bool stagePreview=options.stage,centerPreview=options.center,indicatorPreview=options.indicator,
            overviewPreview=options.overview,topPreview=options.top,customPreview=options.custom;
        if(stagePreview || centerPreview || indicatorPreview || overviewPreview || topPreview || customPreview)
            panel.stageEdges=std::make_unique<touchtoys::input::StageEdgeSession>(hwnd,instance,
                stagePreview,centerPreview,indicatorPreview,overviewPreview,topPreview,customPreview,[&](touchtoys::input::EdgeAction action,touchtoys::input::GesturePacket p){
                    using touchtoys::input::EdgeAction;
                    if(action==EdgeAction::Stage) return panel.stage.Gesture(p);
                    if(action==EdgeAction::ControlCenter) return panel.GestureBottom(hwnd,p);
                    if(action==EdgeAction::Overview) return panel.GestureOverview(hwnd,p);
                    return false;
                },[&](touchtoys::input::IndicatorCommand action,POINT origin){
                    using touchtoys::input::IndicatorCommand;
                    if(action==IndicatorCommand::Overview) { panel.Hide(hwnd); panel.overview.Open(origin); }
                    else if(action==IndicatorCommand::ControlCenter) panel.Open(hwnd);
                    else if(action==IndicatorCommand::Stage) panel.stage.Open(&origin);
                    else if(action==IndicatorCommand::AppSettings) panel.OpenSettings(hwnd);
                    else if(action==IndicatorCommand::Desktop) touchtoys::input::ShowDesktop();
                    else if(action==IndicatorCommand::PreviousApp || action==IndicatorCommand::NextApp)
                        panel.adjacentOrder.Switch(action==IndicatorCommand::PreviousApp?-1:1);
                    else if(action==IndicatorCommand::StartMenu) {
                        INPUT keys[2]{};
                        keys[0].type=keys[1].type=INPUT_KEYBOARD;
                        keys[0].ki.wVk=keys[1].ki.wVk=VK_LWIN;
                        keys[1].ki.dwFlags=KEYEVENTF_KEYUP;
                        SendInput(2,keys,sizeof(INPUT));
                    }
                },[&]{return panel.RecoverTaskbarOwned(hwnd);});
    }
    panel.stage.navigationFocusChanged=panel.overview.navigationFocusChanged=[&]{if(panel.gameInput.Active())PostMessageW(hwnd,Panel::XboxContextMessage,0,0);};
    panel.stage.visibilityChanged=[&](bool visible){if(panel.gameInput.Active())PostMessageW(hwnd,Panel::XboxContextMessage,0,0);if(visible) panel.SyncBall(hwnd);else PostMessageW(hwnd,Panel::OverlaySyncMessage,0,0);};
    panel.overview.visibilityChanged=[&](bool visible) {
        if(panel.gameInput.Active())PostMessageW(hwnd,Panel::XboxContextMessage,0,0);
        if(panel.stageEdges) panel.stageEdges->Suppress(visible);
        if(panel.relayThread) panel.relayThread->SuppressIndicator(visible);
        if(visible) panel.SyncBall(hwnd);else PostMessageW(hwnd,Panel::OverlaySyncMessage,0,0);
    };
    std::optional<MaterialKind> appliedKind;
    std::optional<touchtoys::render::GlassStyle> appliedGlass;
    HMONITOR appliedMonitor{};
    auto apply = [&](bool updateEdges=true) {
        auto read = LoadSettings(options.manualTest);
        if (!read && appliedKind) return;
        auto material = read?std::move(*read):MaterialConfig{};
        if (Catalog().Language(material.language) || !appliedKind) {
            panel.stage.RefreshLanguage();
            SetWindowTextW(hwnd,Tr(L"控制中心"));
            SetWindowTextW(panel.volume,Tr(L"输出音量"));
            SetWindowTextW(panel.powerButton,Tr(L"电源"));
            SetWindowTextW(panel.playbackButton,Tr(L"播放/暂停"));
            panel.UpdatePower();
            SetWindowTextW(panel.previousButton,Tr(L"\u4e0a\u4e00\u9996"));
            SetWindowTextW(panel.nextButton,Tr(L"\u4e0b\u4e00\u9996"));
            panel.RefreshRadioButtons();
            panel.RefreshSystemButtons();
            SetWindowTextW(panel.centerToolsButton,Tr(L"\u5de5\u5177"));
            if (IsWindowVisible(hwnd)) { panel.Audio(); panel.ReadNetwork(); panel.RefreshMedia(hwnd); }
        }
        panel.UpdateLaunchers(material.launchers);
        // In the hybrid path the original WinUI panels own the material.
        // Never create a competing native replica glass surface.
        const auto panelMaterial=[&](const std::wstring& group){
            auto kind=material.For(group);
            if(IsAtrium(kind)&&(options.hybridUi||(!options.manualTest&&!material.AtriumFor(group))))
                return MaterialKind::Acrylic;
            return kind;
        };
        panel.stage.Configure(panel.loop.Host(), panelMaterial(L"Stage"), material.custom);
        if(updateEdges&&panel.stageEdges&&!options.standalone) panel.stageEdges->Configure(material.edgeBindings,material.indicatorBindings,material.showBottomIndicator,material.topEdges);
        auto kind = panelMaterial(L"ControlCenter");
        if(!appliedKind||panel.centerMaterial!=kind||panel.centerColorMode!=material.appearanceColorMode||panel.centerUseSystemAccent!=material.useSystemAccent||panel.centerCustomAccent!=material.accentColor){
            panel.centerMaterial=kind;panel.centerColorMode=material.appearanceColorMode;panel.centerUseSystemAccent=material.useSystemAccent;panel.centerCustomAccent=material.accentColor;panel.RefreshCenterPalette(hwnd);
        }
        auto glass = ResolveMaterial(kind, material.custom);
        if (!appliedKind || panel.scale != material.controlCenterScale) {
            panel.scale = material.controlCenterScale;
            panel.RefitCenter(hwnd);
        }
        if (appliedKind == kind && appliedGlass == glass) return;
        appliedKind = kind;
        appliedGlass = glass;
        panel.loop.Host().Detach(hwnd);
        DWM_SYSTEMBACKDROP_TYPE type = DWMSBT_NONE;
        if (kind == MaterialKind::Mica) type = DWMSBT_MAINWINDOW;
        if (kind == MaterialKind::Acrylic) type = DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type));
        appliedMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (glass) panel.loop.Host().Attach(hwnd, *glass);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
        panel.loop.Wake();
    };
    if(panel.writerRequested){
        try{
            panel.settingsWriter=std::make_unique<touchtoys::ipc::SettingsServer>(SettingsPath(options.manualTest),[hwnd]{
                PostMessageW(hwnd,Panel::SettingsChangedMessage,0,0);
            },options.manualTest?L".ManualNativeTest":L"",[hwnd]{PostMessageW(hwnd,Panel::SettingsErrorMessage,0,0);},true,[&panel,hwnd](auto op,HANDLE stop,GUID token,DWORD clientPid,std::string_view body)->std::optional<touchtoys::ipc::UiRuntimeReply>{
                if(!panel.manualTest)return {};
                return panel.uiRuntime.CallDetailed(op,hwnd,stop,token,clientPid,body);
            });
        }catch(...){atrium::Log(L"Native settings writer unavailable; refusing direct-writer fallback");}
    }
    if(globalPreview||panel.tabletRequested)panel.reloadSessionNotifications=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    // Session notifications are essential while the relay is stopped and its
    // own guard window no longer exists.
    if(!panel.reloadSessionNotifications)panel.reloadBlocked=true;
    const bool xboxOptIn=panel.xboxRequested;
    auto configureOverlays=[&](const MaterialConfig& config){
        panel.xboxRequested=xboxOptIn;
        panel.relayActionsCancelled=false;
        if(gamepadPreview){panel.gamepadPreviewConfig=config.gamepad;panel.gamepadPreviewGlass=ResolveDiagnosticOverlayMaterial(options.manualTest&&!options.hybridUi,config.For(L"Gamepad"),config.custom);}
        if(dialPreview) {panel.dialPreviewConfig=config.dial;panel.dialPreviewProfiles=config.dialApps;panel.dialPreviewGlass=ResolveDiagnosticOverlayMaterial(options.manualTest&&!options.hybridUi,config.For(L"Dial"),config.custom);}
        if(padPreview) {panel.padPreviewConfig=config.touchpad;panel.stickPreviewConfig=config.mouseSticks;panel.padPreviewGlass=ResolveDiagnosticOverlayMaterial(options.manualTest&&!options.hybridUi,config.For(L"Touchpad"),config.custom);}
        if(arkPreview && !config.arkProfiles.empty()) {panel.arkPreviewConfig=config.arkProfiles;panel.arkPreviewGlass=ResolveDiagnosticOverlayMaterial(options.manualTest&&!options.hybridUi,config.For(L"Ark"),config.custom);}
        if(ballPreview) {panel.ballPreviewConfig=config.ball;panel.ballPreviewGlass=ResolveDiagnosticOverlayMaterial(options.manualTest&&!options.hybridUi,config.For(L"Touch"),config.custom);panel.ballPreviewProfiles=config.ballApps;panel.ballOutside=std::make_shared<touchtoys::input::OutsideWatch>();}
    };
    auto refreshIndependentOverlays=[&]{
        PanelShutdownGate::Operation operation(panel.shutdownGate);
        if(!operation||!options.standalone||!panel.settingsWriter||panel.relayThread||panel.reloadBlocked||
            !panel.reloadSessionNotifications||!panel.relayDesktop.CanInteract())return;
        auto config=LoadSettings(options.manualTest);if(!config)return;
        if(!panel.ResetIndependentOverlays()){panel.reloadBlocked=true;return;}

        panel.overlayEpoch=panel.settingsWriter->Epoch();
        configureOverlays(*config);
        if(!operation||!panel.OverlayDisplayAllowed())return;
        panel.foregroundMonitor.Start(hwnd);
        panel.StartOverlayWindows(hwnd);
    };
    auto confirmRelease=[&]{
        return LifecycleMessageBox(hwnd,L"Experimental global touch relay. Remove all fingers from the screen and use the keyboard or mouse to confirm. "
            L"Touch input can be interrupted if the relay fails. Ctrl+Alt+F10 stops the relay. Continue only if you have a physical keyboard available.",
            L"TouchToys - Global touch test",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
    };
    auto initialized=[&]{
        if(!panel.writerRequested)return true;
        if(!panel.settingsWriter)return false;
        try{
            auto raw=touchtoys::app::SettingsWriteStore(SettingsPath(options.manualTest)).Snapshot();
            if(raw.starts_with("\xEF\xBB\xBF"))raw.erase(0,3);
            return winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(raw)).Size()!=0;
        }catch(...){return false;}
    };
    auto readAndStart=[&](bool recovery){
        using namespace touchtoys::input;
        PanelShutdownGate::Operation operation(panel.shutdownGate);if(!operation)return;
        panel.PruneTabletVerification();
        if(panel.settingsTabletScan.Active()||panel.reloadPrompt||panel.relayThread||panel.tabletObserver||panel.tabletScan||panel.tabletScanPrompt||panel.tabletVerify||panel.tabletVerifyPrompt)return;
        auto config=LoadSettings(options.manualTest);
        if(options.standalone&&recovery&&config&&!config->multiTouch.enabled){
            LifecycleMessageBox(hwnd,L"Enable global touch in native settings before starting input.",L"TouchToys",MB_OK|MB_ICONINFORMATION);return;
        }
        if(!initialized()||panel.reloadBlocked||panel.stageEdges||!config||!config->multiTouch.enabled||!HasRelayAccess()||!panel.relayDesktop.CanInteract()||
            (recovery&&(!panel.reloadEligible||!panel.reloadSessionNotifications)))return;
        const auto epochBefore=panel.settingsWriter?panel.settingsWriter->Epoch():0;
        const bool privileged=panel.tabletRequested&&panel.tabletVolumeRequested&&PrivilegedTabletVolume(config->tabletButtons.mode);
        if(panel.tabletLease&&(!privileged||!SameTabletVolumeTarget(config->tabletButtons,panel.tabletLeaseConfig))){
            panel.StopTabletLease();panel.reloadEligible=true;return;
        }
        if(panel.tabletLease&&panel.tabletLease->StopRequested())return;
        if(privileged&&!panel.tabletLease){
            if(!ParseTabletSignerPin(TabletConfiguredSignerPin)){panel.reloadEligible=true;atrium::Log(L"Native tablet volume helper unavailable: authorized signer not configured");return;}
            panel.reloadEligible=true;
            const auto& tablet=config->tabletButtons;
            if(tablet.path.empty()||tablet.volumeDevice.empty()){
                atrium::Log(L"Native tablet volume: explicitly select both chassis HID and volume device first");return;
            }
            panel.reloadPrompt=true;
            const auto approved=LifecycleMessageBox(hwnd,L"Experimental tablet volume suppression requires an elevated helper for the selected HID consumer device. "
                L"Keep a physical keyboard available. The helper will not block volume until the reader proves all buttons released. "
                L"Continue with the separate administrator permission request?",L"TouchToys - tablet volume helper",
                MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
            if(!operation||!panel.supervisorAdmission.Open()||!approved||!IsWindow(hwnd)||panel.reloadBlocked||!panel.relayDesktop.CanInteract()){
                panel.reloadPrompt=false;return;
            }
            auto lease=std::make_unique<TabletVolumeClient>();
            bool launched=false;
            try{launched=lease->Launch(hwnd,tablet.path,tablet.volumeDevice,true);}catch(...){}
            panel.reloadPrompt=false;
            auto current=LoadSettings(options.manualTest);
            if(!operation||!panel.supervisorAdmission.Open()||!launched||!IsWindow(hwnd)||panel.reloadBlocked||!panel.relayDesktop.CanInteract()||!current||
                !SameTabletVolumeTarget(current->tabletButtons,tablet)||(panel.settingsWriter&&epochBefore!=panel.settingsWriter->Epoch())){
                lease->RequestStop();
                if(lease->HasProcess()){
                    panel.tabletLease=std::move(lease);panel.tabletLeaseConfig=tablet;panel.tabletLeaseStopAt=GetTickCount64();panel.tabletLeaseNotice=false;
                    if(!operation||!panel.supervisorAdmission.Open()){panel.shutdownEvidence.Record(ShutdownPart::TabletLease,false);panel.reloadBlocked=true;panel.reloadEligible=false;}
                    else if(!IsWindow(hwnd)||!panel.relayTimers.Arm(hwnd,Panel::TabletVolumeTimer,40)){panel.shutdownEvidence.Record(ShutdownPart::TabletLease,false);panel.reloadBlocked=true;panel.reloadEligible=false;}
                }
                atrium::Log(L"Native tablet helper launch rejected or superseded");return;
            }
            panel.tabletLease=std::move(lease);panel.tabletLeaseConfig=tablet;panel.tabletLeaseStarted=GetTickCount64();
            panel.tabletLeaseStopAt=panel.tabletRelayStartAt=0;panel.tabletLeaseNotice=panel.tabletLeaseReadyNotice=false;
            panel.reloadEligible=false;
            if(!panel.relayTimers.Arm(hwnd,Panel::TabletVolumeTimer,40)){panel.StopTabletLease();panel.reloadEligible=true;return;}
            panel.tabletLease->Tick(false,true,false);
            return;
        }
        if(privileged&&!panel.PreparedTabletLeaseReady())return;
        panel.reloadPrompt=true;
        const bool confirmed=confirmRelease();
        panel.reloadPrompt=false;
        if(!operation||!confirmed||!IsWindow(hwnd)||panel.reloadBlocked||!panel.relayDesktop.CanInteract()||(recovery&&!panel.reloadEligible)){
            if(privileged)panel.StopTabletLease();return;
        }
        const auto epoch=panel.settingsWriter?panel.settingsWriter->Epoch():0;
        if(panel.settingsWriter){auto [frame,raw]=panel.settingsWriter->ReadForEdit();if(frame.code!=uint32_t(touchtoys::ipc::SettingsStatus::Ok)){if(privileged)panel.StopTabletLease();return;}}
        config=LoadSettings(options.manualTest);
        if(!operation||!initialized()||!config||!config->multiTouch.enabled||(panel.settingsWriter&&(epoch!=epochBefore||epoch!=panel.settingsWriter->Epoch()))||
            (privileged&&(!panel.PreparedTabletLeaseReady()||!SameTabletVolumeTarget(config->tabletButtons,panel.tabletLeaseConfig)))){
            if(privileged)panel.StopTabletLease();return;
        }
        if(panel.tabletRequested&&panel.tabletVolumeRequested&&PrivilegedTabletVolume(config->tabletButtons.mode)!=privileged){panel.StopTabletLease();return;}
        const ReleasePermit permit{GetTickCount64(),true};
        panel.reloadEligible=false;panel.overlayEpoch=epoch;
        if(options.standalone&&!panel.ResetIndependentOverlays()){panel.reloadBlocked=true;return;}

        panel.DrainOldRelayMessages(hwnd);configureOverlays(*config);
        if(privileged)panel.tabletRelayStartAt=GetTickCount64();
        if(!panel.StartRelay(hwnd,instance,*config,true,permit,config->globalEdgeWide)){
            panel.StopTabletLease();panel.relayActionsCancelled=true;panel.reloadBlocked=true;
            atrium::Log(L"Native global touch startup rejected");
        }
    };
    panel.resumeRelay=[&]{readAndStart(true);};
    // Compatibility-only ownership is independent of MultiTouch.Enabled, but
    // mutually exclusive with global relay; no implicit mode downgrade.
    if(options.standalone&&!options.hybridUi)panel.startCompatibility=[&]{
        using namespace touchtoys::input;
        PanelShutdownGate::Operation operation(panel.shutdownGate);if(!operation)return;
        auto allowed=[&]{return operation&&panel.supervisorAdmission.Open()&&initialized()&&panel.reloadSessionNotifications&&
            !panel.reloadBlocked&&!panel.reloadPrompt&&!panel.stageEdges&&!panel.relayThread&&!panel.tabletLease&&!panel.tabletObserver&&!panel.tabletScan&&!panel.tabletVerify&&panel.relayDesktop.CanInteract();};
        if(!allowed())return;
        auto config=LoadSettings(options.manualTest);
        if(!config||!CompatibilityRequested(config->transparentEdgeMode,HasRelayAccess())){
            LifecycleMessageBox(hwnd,L"Enable transparent edge compatibility in native settings first.",L"TouchToys",MB_OK|MB_ICONINFORMATION);return;
        }
        auto edges=CompatibilityEdges(config->edgeBindings);auto indicators=CompatibilityIndicators(config->indicatorBindings);
        if(!CompatibilityHasTargets(edges,indicators,config->showBottomIndicator)){LifecycleMessageBox(hwnd,L"No supported transparent edge or indicator actions are configured.",L"TouchToys",MB_OK|MB_ICONINFORMATION);return;}
        const auto epoch=panel.settingsWriter->Epoch();panel.reloadPrompt=true;
        const bool confirmed=LifecycleMessageBox(hwnd,L"Start transparent edge windows only, without global touch or device-key interception. Floating controls remain layout-only. Remove fingers from the screen and confirm using a mouse or keyboard. Ctrl+Alt+F10 exits this resident. Keep a physical keyboard available.",L"TouchToys - transparent edges",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
        panel.reloadPrompt=false;
        if(!confirmed||!allowed()||epoch!=panel.settingsWriter->Epoch())return;
        auto current=LoadSettings(options.manualTest);
        if(!current||!CompatibilityRequested(current->transparentEdgeMode,HasRelayAccess())||
            CompatibilityEdges(current->edgeBindings)!=edges||CompatibilityIndicators(current->indicatorBindings)!=indicators||
            current->topEdges!=config->topEdges||current->showBottomIndicator!=config->showBottomIndicator)return;
        if(!RegisterHotKey(hwnd,Panel::CompatibilityStopHotkey,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,VK_F10)){
            LifecycleMessageBox(hwnd,L"Emergency stop hotkey unavailable; transparent edges not started.",L"TouchToys",MB_OK|MB_ICONWARNING);return;
        }
        panel.compatibilityHotkey=true;panel.reloadEligible=false;
        panel.asyncCoverage.Attempt(AsyncProducer::StageEdges);
        // Retain the session through terminal destruction even if startup fails.
        panel.stageEdges=std::make_unique<StageEdgeSession>(hwnd,instance,true,true,true,true,true,true,
            [&](EdgeAction action,GesturePacket p){
                if(p.phase!=3&&(!panel.shutdownGate.Open()||!panel.supervisorAdmission.Open()||panel.reloadBlocked||!panel.relayDesktop.CanInteract()))return false;
                if(action==EdgeAction::Stage)return panel.stage.Gesture(p);
                if(action==EdgeAction::ControlCenter)return panel.GestureBottom(hwnd,p);
                if(action==EdgeAction::Overview)return panel.GestureOverview(hwnd,p);
                return false;
            },[&](IndicatorCommand action,POINT origin){
                if(!panel.shutdownGate.Open()||!panel.supervisorAdmission.Open()||panel.reloadBlocked||!panel.relayDesktop.CanInteract())return;
                if(action==IndicatorCommand::StartMenu){INPUT keys[2]{};keys[0].type=keys[1].type=INPUT_KEYBOARD;keys[0].ki.wVk=keys[1].ki.wVk=VK_LWIN;keys[1].ki.dwFlags=KEYEVENTF_KEYUP;if(SendInput(2,keys,sizeof(INPUT))==1)SendInput(1,keys+1,sizeof(INPUT));}
                else panel.DispatchBuiltin(hwnd,action,origin);
            },[&]{return panel.RecoverTaskbarOwned(hwnd);},true,[&]{return panel.shutdownGate.Open()&&panel.supervisorAdmission.Open()&&!panel.reloadBlocked&&panel.relayDesktop.CanInteract();});
        if(!panel.stageEdges->Configure(edges,indicators,current->showBottomIndicator,current->topEdges)){
            panel.stageEdges->Revoke();panel.reloadBlocked=true;panel.shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
            atrium::Log(L"Transparent edge startup rejected; exit normally before retrying");
        }
    };
    uint64_t appliedEpoch=panel.settingsWriter?panel.settingsWriter->Epoch():0;
    const bool firstRunPending=globalPreview&&panel.settingsWriter&&!initialized();
    panel.settingsChanged=[&]{
        if(!panel.shutdownGate.Open())return;
        if(options.productionDefault){
            const auto route=ReadDefaultRoute(SettingsPath(),SupervisorReleaseApproved,true);
            if(route!=DefaultRoute::Resident){
                if(modeChange)*modeChange=route==DefaultRoute::TabletCore;
                panel.BeginTerminalShutdown(PanelShutdownBudgetMs);RequestOwnedModalClose(hwnd);panel.shutdownGate.QuitWhenDrained();return;
            }
        }
        const auto nextEpoch=panel.settingsWriter?panel.settingsWriter->Epoch():0;
        const bool updateEdges=!panel.settingsWriter||nextEpoch!=appliedEpoch;
        if(updateEdges&&(panel.AnyPresentationHeld()||panel.AnyPresentationRestoreBlocked())){
            panel.presentationSettingsPending=true;
            panel.RevokeAllPresentations();
            return; // re-read the latest epoch only after all role releases
        }
        panel.presentationSettingsPending=false;
        if(updateEdges)panel.CancelTabletVerification();
        if(updateEdges&&options.standalone&&panel.stageEdges){panel.stageEdges->Revoke();panel.reloadBlocked=true;panel.reloadEligible=false;atrium::Log(L"Transparent edge settings changed; restart resident and confirm again");}
        if(updateEdges&&panel.tabletLease&&!panel.relayThread){panel.StopTabletLease();if(!panel.reloadBlocked)panel.reloadEligible=true;}
        if(panel.relayThread&&(!panel.settingsWriter||panel.overlayEpoch!=nextEpoch)){
            const bool clean=panel.QuiesceRelay(hwnd);
            panel.reloadEligible=clean&&panel.reloadSessionNotifications&&!panel.reloadBlocked;
            if(!clean)panel.reloadBlocked=true;
            atrium::Log(panel.reloadEligible?L"Native input reconfiguration pending explicit release confirmation":L"Native input stopped; reload recovery blocked");
        }else if(updateEdges&&(firstRunPending||options.standalone)&&!panel.reloadBlocked&&!panel.relayThread&&initialized()&&panel.reloadSessionNotifications){
            // Allow only manual startup after settings become available or change.
            panel.reloadEligible=true;
        }
        apply(updateEdges);appliedEpoch=nextEpoch;
        if(updateEdges&&options.standalone&&!panel.relayThread)refreshIndependentOverlays();
    };
    apply();
    if(options.standalone){
        if(initialized())refreshIndependentOverlays();
        // Never prompt for or start input capture at independent startup.
        panel.reloadEligible=OfferManualInputStart(options,initialized(),panel.reloadSessionNotifications,panel.reloadBlocked,bool(panel.relayThread));
    }else if(globalPreview)readAndStart(false);
    panel.RegisterTray(hwnd);
    if(options.manualTest){
        SetWindowTextW(hwnd,L"TouchToys Native TEST");
        if(!panel.settingsWriter||!panel.reloadSessionNotifications||!panel.trayReady){
            panel.ReleaseTerminalResources(hwnd);DestroyWindow(hwnd);return 4;
        }
        atrium::Log(L"Manual native test: isolated settings and IPC; input requires existing explicit consent and UIAccess");
    }
    if(options.productionDefault&&(!panel.settingsWriter||!panel.reloadSessionNotifications||!panel.trayReady)){
        panel.ReleaseTerminalResources(hwnd,nullptr,PanelShutdownBudgetMs);DestroyWindow(hwnd);return 4;
    }
    bool requestedStop=false;
    bool ready=true;
    LifecycleWait lifecycleWait{};
    if(lifecycle){
        lifecycleWait={lifecycle->owner,lifecycle->stop,[&](LifecycleWake wake){
            requestedStop=wake==LifecycleWake::StopRequested;return requestedStop?0:9;
        }};
        // No automatic input activation: same explicit manual release as
        // standalone. Do not show or foreground the control center at startup.
        ready=panel.settingsWriter&&panel.reloadSessionNotifications&&panel.trayReady&&
            WaitForSingleObject(lifecycle->owner,0)==WAIT_TIMEOUT&&
            WaitForSingleObject(lifecycle->stop,0)==WAIT_TIMEOUT&&
            panel.modalLifecycleWake.Start(hwnd,lifecycle->owner,lifecycle->stop);
        if(ready)ready=WaitForSingleObject(lifecycle->owner,0)==WAIT_TIMEOUT&&
            WaitForSingleObject(lifecycle->stop,0)==WAIT_TIMEOUT&&SetEvent(lifecycle->ready)!=FALSE;
    }else if(options.hybridUi){
        // Queue only after writer, tray and resident setup have succeeded.
        if(!PostMessageW(hwnd,OpenPanelMessage,0,0))atrium::Log(L"Hybrid startup activation could not be queued");
    }else if(!options.backgroundStart)ShowWindow(hwnd, SW_SHOWNORMAL);
    panel.loop.Wake();
    int result = ready?panel.loop.Run([&](HWND failed) {
        if (panel.nativeBall && panel.nativeBall->HandleRenderFailure(failed)) return;
        if (panel.nativeArk && panel.nativeArk->HandleRenderFailure(failed)) return;
        if (panel.nativePad && panel.nativePad->HandleRenderFailure(failed)) return;
        for(auto& stick:panel.nativeSticks)if(stick&&stick->HandleRenderFailure(failed))return;
        if (panel.nativeDial && panel.nativeDial->HandleRenderFailure(failed)) return;
        if (panel.nativeGamepad && panel.nativeGamepad->HandleRenderFailure(failed)) return;
        if (panel.stage.HandleRenderFailure(failed)) return;
        auto monitor = MonitorFromWindow(failed, MONITOR_DEFAULTTONEAREST);
        if (appliedGlass && monitor != appliedMonitor) {
            appliedMonitor = monitor;
            if (panel.loop.Host().Attach(failed, *appliedGlass)) { panel.loop.Wake(); return; }
        }
        RedrawWindow(failed, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
    }, signal ? signal->Event() : nullptr, [&] {
        signal->Rearm();
        if(!panel.settingsWriter&&panel.settingsChanged)panel.settingsChanged();
    },lifecycleWait):4;
    if((lifecycle||options.manualTest||options.productionDefault||panel.compatibilityHotkey)&&IsWindow(hwnd))
        panel.ReleaseTerminalResources(hwnd,lifecycle?lifecycle->owner:nullptr,PanelShutdownBudgetMs);
    panel.BeginTerminalShutdown();
    panel.settingsChanged={};panel.resumeRelay={};panel.startCompatibility={};
    if(panel.settingsWriter){
        // Reuse the terminal budget; never start an extra two-second wait.
        const bool drained=panel.settingsWriter->StopAndDrain(
            RemainingPanelShutdownBudget(panel.terminalStarted,GetTickCount64()));
        panel.shutdownEvidence.Record(ShutdownPart::Settings,drained);
        panel.PollSettingsErrors();
        if(!drained&&panel.settingsWriter->ReleaseOwnerCallbacks()){
            // No callback may ever reach Panel again. Keep the writer and
            // exclusive lock alive across HWND/Panel retirement; the final
            // owner scope still joins both actual workers before returning.
            retiringWriter=std::move(panel.settingsWriter);
            atrium::Log(L"Native settings stop unconfirmed; callback-free writer retained until actual exit");
        }else{
            // If a callback is still admitted, keep its owner alive until
            // the safety join completes. Never detach or terminate it.
            if(!drained)atrium::Log(L"Native settings callback still active; retaining owner until actual exit");
            panel.settingsWriter.reset();
        }
    }
    if(!DestroyTerminalWindow(hwnd)||!panel.shutdownGate.Finished())panel.shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    // The writer's actual IPC thread exit and all deferred request releases
    // must precede mailbox retirement proof; a cancelled reply is not proof.
    if(retiringWriter||!panel.uiRuntime.Confirmed()||!panel.urlMailbox.Confirmed())
        panel.shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    if(!modalSession.Confirmed())panel.shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    if(!touchtoys::input::DesktopGate::ProcessReleaseConfirmed())panel.shutdownEvidence.Record(ShutdownPart::AsyncWork,false);
    if(!touchtoys::input::PadCursorReleaseConfirmed())panel.shutdownEvidence.Record(ShutdownPart::Actions,false);
    // Observational only. Incomplete evidence is never a clean ACK.
    if(panel.standaloneNative)atrium::Log(L"Native shutdown evidence: confirmed=0x%02X failed=0x%02X unknown=0x%02X",
        panel.shutdownEvidence.confirmed,panel.shutdownEvidence.failed,panel.shutdownEvidence.Unknown());
    if(completed)*completed=panel.shutdownEvidence;
    if(lifecycle){
        if(WaitForSingleObject(lifecycle->owner,0)!=WAIT_TIMEOUT)return 9;
        return requestedStop&&result==0&&panel.shutdownEvidence.Clean()?0:4;
    }
    return result;
}
int RunTrustedPanel(const LifecycleHandles& handles){
    if(!SupervisorUIAccess(GetCurrentProcess())||!SupervisorUIAccess(handles.owner))return 2;
    if(!handles.Valid()||WaitForSingleObject(handles.ready,0)!=WAIT_TIMEOUT||
       WaitForSingleObject(handles.clean,0)!=WAIT_TIMEOUT)return 2;
    if(WaitForSingleObject(handles.owner,0)!=WAIT_TIMEOUT)return 9;
    if(WaitForSingleObject(handles.stop,0)!=WAIT_TIMEOUT)return 4;
    const std::array<std::wstring_view,1> flags{L"--standalone-native"};
    ShutdownEvidence evidence;
    const int result=RunPanel(GetModuleHandleW(nullptr),ParseStartupOptions(flags),&handles,&evidence);
    // Panel, writer, resident mutex and native resources have left scope.
    if(!touchtoys::input::DesktopGate::ProcessReleaseConfirmed())evidence.Record(ShutdownPart::AsyncWork,false);
    if(!touchtoys::input::PadCursorReleaseConfirmed())evidence.Record(ShutdownPart::Actions,false);
    return result==0?ConfirmSupervisedExit(handles,evidence):result;
}
// Explicit URI activation only forwards to an existing matching native image.
// It never creates a resident or changes the window message filter.
int ForwardNativeUrl(touchtoys::input::IndicatorCommand command){
    const auto window=FindWindowW(WindowClass,nullptr);if(!window)return 4;
    DWORD pid{};GetWindowThreadProcessId(window,&pid);if(!pid)return 4;
    touchtoys::input::TabletTrustHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
    if(!process||WaitForSingleObject(process.h,0)!=WAIT_TIMEOUT||
       !SupervisorSameTokenContext(process.h)||
       !touchtoys::input::TabletPathEqual(SupervisorImagePath(process.h),SupervisorImagePath(GetCurrentProcess())))return 4;
    DWORD actual{};GetWindowThreadProcessId(window,&actual);if(actual!=pid)return 4;
    uint32_t value=static_cast<uint32_t>(command);
    COPYDATASTRUCT packet{NativeUrlCopyId,sizeof(value),&value};DWORD_PTR accepted{};
    return SendMessageTimeoutW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&packet),SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,500,&accepted)&&accepted==TRUE?0:4;
}
// Release-only bootstrap. No elevation, fallback executable, or raw URL
// arguments forwarded. Protected signed handles stay open across launch.
// A temporary settings host, never a Panel, RenderHost, tray, relay, or input observer.
// Only the normal SettingsServer owns the production config while the dialog exists.
struct SettingsManagementHost {
    bool revoked{};
    HANDLE stop{};
    HWND hwnd{};
    bool registered{};
    touchtoys::input::DesktopGate desktop;
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<SettingsManagementHost*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){self=static_cast<SettingsManagementHost*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self&&(RevokesPostureSession(msg,wp)||msg==WM_CLOSE||msg==WM_QUERYENDSESSION||(msg==WM_ENDSESSION&&wp))){
            self->revoked=true;if(self->stop)SetEvent(self->stop);
            if(!ModalCancellationSession::CancelCurrent())RequestOwnedModalClose(hwnd);
            return msg==WM_QUERYENDSESSION||msg==WM_POWERBROADCAST?TRUE:0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    bool Start(HINSTANCE instance){
        stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!stop)return false;
        WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=Proc;wc.lpszClassName=L"TouchToys.Native.SettingsManagement";
        if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"TouchToys Settings",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,this);
        if(hwnd)registered=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE;
        return registered&&Safe();
    }
    bool Safe(){
        if(!registered||revoked||!hwnd||!IsWindow(hwnd)||WaitForSingleObject(stop,0)!=WAIT_TIMEOUT||!desktop.CanInteract())return false;
        LPWSTR buffer{};DWORD size{};
        if(!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,&buffer,&size))return false;
        struct Free{LPWSTR p;~Free(){WTSFreeMemory(p);}} free{buffer};
        if(size<sizeof(WTSINFOEXW))return false;
        const auto* info=reinterpret_cast<const WTSINFOEXW*>(buffer);
        return info->Level==1&&info->Data.WTSInfoExLevel1.SessionState==WTSActive&&info->Data.WTSInfoExLevel1.SessionFlags==WTS_SESSIONSTATE_UNLOCK;
    }
    bool Close(){
        bool ok=true;if(registered){ok=WTSUnRegisterSessionNotification(hwnd)!=FALSE;registered=false;}
        if(hwnd){if(!DestroyWindow(hwnd))ok=false;hwnd=nullptr;}
        if(stop){if(!CloseHandle(stop))ok=false;stop=nullptr;}
        return ok;
    }
    ~SettingsManagementHost(){Close();}
};
bool RunSettingsManagement(HINSTANCE instance){
    // The same guards and writer lease prevent any feature generation while
    // management is open. No legacy compatibility launch.
    ManualTestGuard guards;if(!guards.Acquire())return false;
    ResidentInstance resident;if(!resident.TryAcquireExclusive())return false;
    auto path=SettingsPath(),lock=path;lock+=L".writer.lock";
    if(!ManualPlainPath(path.parent_path(),true)||!ManualPlainPath(path,false)||!ManualPlainPath(lock,false))return false;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_BAR_CLASSES};
    if(!InitCommonControlsEx(&controls))return false;
    SettingsManagementHost host;if(!host.Start(instance))return false;
    bool safe=false,drained=false;
    {
        // Stop-only local modal cancellation; never used as supervisor ACK.
        ModalCancellationSession modal(host.hwnd,GetCurrentProcess(),host.stop);
        touchtoys::ipc::SettingsServer writer(path,{},L"",{},true);
        auto [frame,raw]=writer.ReadForEdit();
        if(frame.code==uint32_t(touchtoys::ipc::SettingsStatus::Ok)){
            if(auto fields=ReadNativeSettings(raw);fields&&fields->language>=0&&size_t(fields->language)<SettingsLanguages.size())
                Catalog().Language(std::wstring(SettingsLanguages[fields->language]));
            safe=EditSettings(host.hwnd,writer,[&]{return host.Safe();},[]{},[]{},false,false);
        }
        drained=writer.StopAndDrain();
        safe=safe&&host.Safe()&&modal.Confirmed();
    }
    return host.Close()&&safe&&drained&&touchtoys::input::DesktopGate::ProcessReleaseConfirmed();
}

int RunDefaultActivation(HINSTANCE instance,DefaultActivation activation){
    // If optional Core/Supervisor trust cannot be established, hand shell
    // activation to the ordinary WinUI host. It will either run the established
    // compatibility resident (when no owner exists) or show the UI-only
    // recovery shell (when a live/uncertain owner exists).
    auto launchManagedFallback=[&]()->int{
        const auto self=SupervisorImagePath(GetCurrentProcess());
        const auto slash=self.find_last_of(L'\\');if(slash==self.npos)return 4;
        const auto host=self.substr(0,slash)+L"\\TouchToys.exe";
        std::wstring command=L"\""+host+L"\" --startup";
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(host.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return 4;
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
        return 0;
    };
    if(!SupervisorReleaseApproved||!SupervisorUIAccess(GetCurrentProcess()))return launchManagedFallback();
    const auto pin=LoadSupervisorSignerPin();
    if(!pin)return launchManagedFallback();
    const auto self=SupervisorImagePath(GetCurrentProcess());
    const auto slash=self.find_last_of(L'\\');if(slash==self.npos)return launchManagedFallback();
    const auto core=self.substr(0,slash)+L"\\"+std::wstring(CoreImageName);
    if(!SupervisorPairPaths(core,self))return launchManagedFallback();
    touchtoys::input::TabletTrustedImage own(self),controller(core);
    if(!own.Verify(self,GetCurrentProcess(),pin)||!controller.Verify(core,GetCurrentProcess(),pin))return launchManagedFallback();
    touchtoys::input::DesktopGate desktop;
    if(!desktop.CanInteract())return launchManagedFallback();
    bool managed=false;
    if(activation==DefaultActivation::Interactive){
        const auto window=FindWindowW(CoreControlClass,nullptr);
        DWORD pid{};if(window)GetWindowThreadProcessId(window,&pid);
        touchtoys::input::TabletTrustHandle oldCore(pid?OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid):nullptr);
        const auto status=oldCore?RequestCoreControl(core,CoreControlCommand::Status,SupervisorRole::Host,SupervisorRole::Core,window):CoreControlStatus::Unavailable;
        if(status!=CoreControlStatus::Unavailable){
            if(status==CoreControlStatus::Active&&ForwardNativeUrl(touchtoys::input::IndicatorCommand::AppSettings)==0)return 0;
            const wchar_t* text=status==CoreControlStatus::Dormant?L"Tablet-only Core is waiting for tablet posture. No feature resident is running.":
                status==CoreControlStatus::Starting?L"Tablet feature process is starting.":
                status==CoreControlStatus::Blocked?L"Previous feature shutdown is unconfirmed. Do not start a replacement.":
                status==CoreControlStatus::Active?L"Tablet feature process is active, but settings activation was not accepted.":
                L"Tablet feature shutdown is in progress.";
            if(status==CoreControlStatus::Blocked||status==CoreControlStatus::Stopping||status==CoreControlStatus::ExitRequested){
                return launchManagedFallback();
            }
            if(status!=CoreControlStatus::Dormant){
                return launchManagedFallback();
            }
            // A real retained process handle and clean exit are required before opening
            // settings management. Feature journals are restored at feature admission.
            DWORD actual{},code{};
            if(!GetWindowThreadProcessId(window,&actual)||actual!=pid||
                !touchtoys::input::TabletPathEqual(SupervisorImagePath(oldCore.h),core)||
                RequestCoreControl(core,CoreControlCommand::Stop,SupervisorRole::Host,SupervisorRole::Core,window)!=CoreControlStatus::ExitRequested||
                WaitForSingleObject(oldCore.h,7000)!=WAIT_OBJECT_0||!GetExitCodeProcess(oldCore.h,&code)||code!=0)return launchManagedFallback();
            if(!RunSettingsManagement(instance))return launchManagedFallback();
            managed=true;
        }
    }
    auto route=ReadDefaultRoute(SettingsPath(),SupervisorReleaseApproved,true);
    if(route==DefaultRoute::Reject)return launchManagedFallback();
    if(!managed&&activation==DefaultActivation::Interactive&&route==DefaultRoute::TabletCore&&ReadDevicePosture()!=DevicePosture::Slate){
        if(!RunSettingsManagement(instance))return launchManagedFallback();
        managed=true;route=ReadDefaultRoute(SettingsPath(),SupervisorReleaseApproved,true);
        if(route==DefaultRoute::Reject)return launchManagedFallback();
    }
    auto startCore=[&]()->int{
        if(!desktop.CanInteract()||!touchtoys::input::DesktopGate::ProcessReleaseConfirmed()||!touchtoys::input::PadCursorReleaseConfirmed()||ReadDefaultRoute(SettingsPath(),SupervisorReleaseApproved,true)!=DefaultRoute::TabletCore)return 4;
        // Core is input-free. A historical feature-exit journal is handled
        // by the feature host at feature admission and must not prevent Core
        // or its tray/recovery controls from starting.
        // The Core obtains its own exclusive session guard and validates
        // posture, settings and signed pair again. Successful CreateProcess
        // is a launch request only, not a ready or input-authorization proof.
        std::wstring command=L"\""+core+L"\" "+std::wstring(TabletSupervisorFlag);
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(core.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return 4;
        touchtoys::input::TabletTrustHandle process(pi.hProcess),thread(pi.hThread);
        return 0;
    }
    ;
    if(route==DefaultRoute::TabletCore){const auto started=startCore();return started==0?0:launchManagedFallback();}
    if(!managed&&activation==DefaultActivation::Interactive&&ForwardNativeUrl(touchtoys::input::IndicatorCommand::AppSettings)==0)return 0;
    constexpr std::wstring_view flags[]{L"--standalone-native"};
    auto options=ParseStartupOptions(flags);
    options.productionDefault=true;options.backgroundStart=managed||activation==DefaultActivation::Startup;
    SupervisorPendingExit journal(LocalDirectory()/L"TouchToys.supervisor-pending-exit.v1");
    ShutdownEvidence evidence;bool modeChange=false;
    const auto result=RunPanel(instance,options,nullptr,&evidence,&journal,&modeChange);
    // The resident's HWND, callbacks, writer and guards have left scope.
    // No marker removal on unknown evidence or nonzero return.
    if(!CanCompleteModeHandoff(result,evidence.Clean()&&touchtoys::input::DesktopGate::ProcessReleaseConfirmed()&&touchtoys::input::PadCursorReleaseConfirmed())||!journal.CompleteAcceptedExit())return launchManagedFallback();
    if(modeChange){const auto started=startCore();return started==0?0:launchManagedFallback();}
    return result==0?0:launchManagedFallback();
}
int Run(HINSTANCE instance) {
    StartupOptions options;
    int argc{};
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 2;
    {
        std::vector<std::wstring_view> args;
        for(int i=1;i<argc;++i)args.emplace_back(argv[i]);
#ifdef TOUCHTOYS_MANUAL_UIACCESS_ONLY
        // The isolated acceptance image also supports direct Start-menu launch.
        // Normalize only an empty argument list; all other flags remain rejected.
        const auto entry=SelectManualEntry(args,HybridCompanionInstalled());
        if(entry==ManualEntry::Reject){LocalFree(argv);return 2;}
        args={L"--native-manual-test"};
        const auto path=SupervisorImagePath(GetCurrentProcess());
        touchtoys::input::TabletTrustHandle image(CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!touchtoys::input::HasRelayAccess()||!image||!GetFileInformationByHandle(image.h,&info)||
            (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
            !touchtoys::input::TabletProtectedPath(image.h,GetCurrentProcess())||
            !touchtoys::input::TabletPathEqual(touchtoys::input::TabletFinalPath(image.h),L"\\\\?\\"+path)){
            LocalFree(argv);MessageBoxW(nullptr,L"UIAccess test requires a signed, protected installation and an actual UIAccess token.",L"TouchToys Native TEST",MB_OK|MB_ICONWARNING);return 4;
        }
        options=ParseStartupOptions(args);options.hybridUi=entry==ManualEntry::Hybrid;LocalFree(argv);
        return RunPanel(instance,options);
#else
        const bool trustedPanel=std::find(args.begin(),args.end(),TrustedSupervisorPanelFlag)!=args.end();
        const bool trustedProbe=std::find(args.begin(),args.end(),TrustedSupervisorProbeFlag)!=args.end();
        if(trustedPanel||trustedProbe||std::find(args.begin(),args.end(),SupervisorProbeFlag)!=args.end()){
            // Reserved non-activating protocol paths, before any Panel or
            // settings ownership. Mixed options never reach normal startup.
            const auto flag=trustedPanel?TrustedSupervisorPanelFlag:trustedProbe?TrustedSupervisorProbeFlag:SupervisorProbeFlag;
            const auto handles=args.size()==5&&args.front()==flag?
                ParseLifecycle(std::span<const std::wstring_view>(args).subspan(1)):LifecycleHandles{};
            LocalFree(argv);
            if(trustedPanel)return SupervisorReleaseApproved?RunTrustedLifecycleProbe(handles,RunTrustedPanel):2;
            return trustedProbe?RunTrustedLifecycleProbe(handles,RunNonActivatingFeatureProbe):RunLifecycleProbe(handles);
        }
        // Real packaged activation is consulted for shell entry. Explicit
        // internal lifecycle arguments were handled above; direct handoff
        // flags remain strict and never acquire privileges from URI content.
        if(SupervisorReleaseApproved&&(args.empty()||ParseNativeUrlArgs(args).requested)){
            const auto system=ReadSystemActivation();
            if(system.kind==SystemActivationKind::Invalid){LocalFree(argv);return 2;}
            if(system.kind==SystemActivationKind::Startup){
                const bool empty=args.empty();LocalFree(argv);return empty?RunDefaultActivation(instance,DefaultActivation::Startup):2;
            }
            if(system.kind==SystemActivationKind::Protocol){
                const auto raw=ParseNativeUrlArgs(args);
                const bool valid=args.empty()||(raw.requested&&raw.command==system.command);
                LocalFree(argv);return valid&&system.command?ForwardNativeUrl(*system.command):2;
            }
        }
        const auto activation=ParseDefaultActivation(args,SupervisorReleaseApproved);
        if(activation!=DefaultActivation::None){LocalFree(argv);return activation==DefaultActivation::Invalid?2:RunDefaultActivation(instance,activation);}
        const auto url=ParseNativeUrlArgs(args);
        if(url.requested){LocalFree(argv);return url.command?ForwardNativeUrl(*url.command):2;}
        if(SupervisorReleaseApproved){LocalFree(argv);return 2;}
        options=ParseStartupOptions(args);LocalFree(argv);
#endif
    }
#ifdef TOUCHTOYS_MANUAL_UIACCESS_ONLY
    return 2;
#else
    return RunPanel(instance,options);
#endif
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        int result = Run(instance);
        winrt::uninit_apartment();
        return result;
    } catch (...) {
        return 1;
    }
}