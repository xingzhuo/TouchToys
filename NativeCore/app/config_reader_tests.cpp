#include "../input/taskbar_reveal.h"
#include "config_reader.h"
#include "startup_options.h"
#include "panel_shutdown_gate.h"
#include "hybrid_activation.h"
#include "native_url.h"
#include "compatibility_edges.h"
#include "manual_test_guard.h"
#include "device_posture.h"
#include "release_storage.h"
#include "../input/relay_heartbeat_clock.h"
#include "../ui/overlay_tick_registry.h"
#include "../input/outside_watch.h"
#include "../ui/overlay_wake.h"
#include "../ui/raster_icon.h"
#include "../input/gameinput_source.h"
#include "../input/physical_observer.h"
#include "../input/panel_gamepad.h"
#include "../input/foreground_monitor.h"
#include "../render/surface_lifecycle.h"
#include "../render/overlay_bitmap.h"
#include "../render/ark_glass_nodes.h"
#include "../render/capture_ownership.h"
#include "../render/external_capture_permit.h"
#include "center_controls.h"
#include "presentation_lease.h"
#include "presentation_admission_policy.h"
#include "presentation_peer_privacy.h"
#include "ball_presentation_input.h"
#include "dial_presentation_input.h"
#include "pad_presentation_input.h"
#include "ark_presentation_input.h"
#include "gamepad_presentation_input.h"
#include "gamepad_presentation_layout.h"
#include "gamepad_edit_geometry.h"
#include "gamepad_edit_session.h"
#include "settings_tablet_scan.h"
#include "../input/physical_recording.h"
#include "gamepad_window_registration.h"
#include "../ui/presentation_window_set.h"
#include "center_transition.h"
#include "relay_timer_set.h"
#include "checked_subscription.h"
#include "owner_operation_gate.h"
#include "audio_watch.h"
#include "media_source.h"
#include "checked_user_security.h"
#include "center_system.h"
#include "center_layout.h"
#include "center_tools.h"
#include "text.h"
#include "media_artwork.h"
#include "launcher_grid.h"
#include "launcher_drag.h"
#include "launcher_shortcut.h"
#include "installed_apps.h"
#include "settings_write_store.h"
#include "../ipc/settings_v2.h"
#include "../ui/settings_file_dialog.h"
#include <cstdio>
using namespace touchtoys;
int wmain(int argc,wchar_t** argv) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if(argc==11&&std::wstring_view(argv[1])==L"--shared-guard-pair"){
        // Isolated two real managed fixture peers. Never use production names.
        const std::wstring_view suffix=argv[2];
        if(!suffix.starts_with(L".test-")||suffix.size()!=38||
            suffix.substr(6).find_first_not_of(L"0123456789abcdef")!=std::wstring_view::npos)return 2;
        const auto pidA=DWORD(_wcstoui64(argv[3],nullptr,10)),pidB=DWORD(_wcstoui64(argv[7],nullptr,10));
        using namespace app;
        auto proof=[&](int i){return PresentationLease::SharedGuardProof{
            _wcstoui64(argv[i],nullptr,10),_wcstoui64(argv[i+1],nullptr,10),_wcstoui64(argv[i+2],nullptr,10)};};
        const auto a=proof(4),b=proof(8);
        winrt::handle pa{OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pidA)},
            pb{OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pidB)};
        auto owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!owner||!pa||!pb||pidA==pidB)return 3;
        using R=PresentationRole;
        bool ok=PresentationLease::VerifySharedGuard(pa.get(),pidA,R::Ball,a,suffix)&&
            PresentationLease::VerifySharedGuard(pb.get(),pidB,R::Dial,b,suffix)&&
            !PresentationLease::VerifySharedGuard(pa.get(),pidB,R::Ball,a,suffix)&&
            !PresentationLease::VerifySharedGuard(pa.get(),pidA,R::Dial,a,suffix)&&
            !PresentationLease::VerifySharedGuard(pb.get(),pidB,R::Ball,b,suffix)&&
            !PresentationLease::VerifySharedGuard(pa.get(),pidA,R::Ball,{a.legacy,a.mode,a.mode},suffix)&&
            !PresentationLease::VerifySharedGuard(pa.get(),pidA,R::Ball,{a.legacy,a.role,a.mode},suffix);
        PresentationLeaseRegistry leases;
        auto ta=leases.AcquireVerifiedShared(R::Ball,owner,pidA,pa.get(),a,suffix);
        auto tb=leases.AcquireVerifiedShared(R::Dial,owner,pidB,pb.get(),b,suffix);
        ok=ok&&ta&&tb&&leases.AllHeldShared()&&leases.Find(R::Ball)->SharedOnly()&&leases.Find(R::Dial)->SharedOnly()&&
            !leases.AcquireVerifiedShared(R::Ball,owner,pidB,pb.get(),b,suffix)&&
            !leases.AcquireExclusive(R::Pad,owner,GetCurrentProcessId())&&
            leases.Revoke(R::Ball)&&leases.Find(R::Ball)->Held()&&!leases.ObserveExitNotice(WPARAM(R::Ball),pidA)&&
            leases.Match(R::Dial,*tb,pidB);
        std::printf("%s shared guard exact remote objects and two isolated shared leases\n",ok?"PASS":"FAIL");
        leases.RevokeAll();DestroyWindow(owner);return ok?0:4;
    }
    if(argc==3&&std::wstring_view(argv[1])==L"--presentation-child"){
        winrt::handle exit{OpenEventW(SYNCHRONIZE,FALSE,argv[2])};
        if(!exit)return 2;
        return WaitForSingleObject(exit.get(),6000)==WAIT_OBJECT_0?0:3;
    }
    if(argc==4&&(std::wstring_view(argv[1])==L"--managed-ipc"||std::wstring_view(argv[1])==L"--managed-first-run"||std::wstring_view(argv[1])==L"--native-first-run")){
        // Test-only mode, using an explicit temporary directory provided by the test runner.
        try{
            const auto folder=std::filesystem::path(argv[2]);
            auto file=folder/L"settings.json";
            const bool nativeFirst=std::wstring_view(argv[1])==L"--native-first-run";
            const bool first=nativeFirst||std::wstring_view(argv[1])==L"--managed-first-run";
            if(!first&&!std::filesystem::is_regular_file(file))return 2;
            app::SettingsWriteStore store(file);
            if(!first)(void)store.Snapshot();
            std::atomic_bool dial=false;std::atomic_uint transitions=0;uint8_t audio=42,brightness=55;GUID mediaToken{};unsigned mediaActions=0;GUID ballToken{};app::BallPresentationInput ballVisual;GUID dialToken{};app::DialPresentationInput dialVisual;GUID padToken{};app::PadPresentationInput padVisual;DWORD padPid{};GUID arkToken{};app::ArkPresentationInput arkVisual;DWORD arkPid{};GUID gamepadToken{};app::GamepadPresentationInput gamepadVisual;DWORD gamepadPid{};uint32_t gamepadRegistered{};GUID eventToken{};winrt::handle eventSignal;DWORD eventPid=0;uint8_t eventFlags=0;
            // Fixture only: simulate a native owner staging one geometry patch.
            // Production package/window admission is never replaced by this fixture.
            app::GamepadEditDraft editDraft;GUID editToken{};DWORD editPid{};uint64_t editEpochForFixture{};
            GUID recordingToken{};DWORD recordingPid{};uint8_t recordingKind{};winrt::handle recordingSignal;bool recordingPending{};
            GUID scanToken{};DWORD scanPid{};winrt::handle scanSignal;bool scanVerifying{};unsigned verifyReads{};
            ipc::SettingsServer server(file,{},argv[3],{},nativeFirst,
                [&](ipc::UiRuntimeOp op,HANDLE stop,GUID token,DWORD clientPid,std::string_view body)->std::optional<ipc::UiRuntimeReply>{
                    if(first||WaitForSingleObject(stop,0)!=WAIT_TIMEOUT)return {};
                    // Fixture-only deterministic event payload; never install input hooks.
                    // Fixture only: no actual hardware scan or device mutation.
                    if(op==ipc::UiRuntimeOp::SetTabletVolumeMode){
                        if(!clientPid||body.size()!=1||uint8_t(body[0])>=3)return {};
                        // No packaged foreground window: even a valid preference
                        // must be refused by the real commit worker.
                        auto detached=std::make_shared<app::TabletModeCommit>();
                        detached->revision=token;detached->epoch=server.Epoch();detached->mode=uint8_t(body[0]);
                        ipc::UiRuntimeReply reply(1);reply.tabletMode=std::move(detached);return reply;
                    }
                    if(op==ipc::UiRuntimeOp::BeginTabletVerification){
                        if(!clientPid||scanSignal||!body.empty()||FAILED(CoCreateGuid(&scanToken)))return {};
                        wchar_t id[40]{};StringFromGUID2(scanToken,id,40);
                        auto name=std::wstring(L"Local\\TouchToys.Settings.TabletScan.")+id;
                        scanSignal.attach(CreateEventW(nullptr,FALSE,TRUE,name.c_str()));
                        if(!scanSignal)return {};
                        scanPid=clientPid;scanVerifying=true;verifyReads=0;
                        ipc::UiRuntimeReply reply(1);reply.token=scanToken;return reply;
                    }
                    if(op==ipc::UiRuntimeOp::ReadTabletVerification||op==ipc::UiRuntimeOp::EndTabletVerification){
                        if(!scanSignal){if(op==ipc::UiRuntimeOp::EndTabletVerification)return ipc::UiRuntimeReply(1);return {};}
                        if(!scanVerifying||scanPid!=clientPid||(!InlineIsEqualGUID(token,scanToken)&&
                            !(op==ipc::UiRuntimeOp::EndTabletVerification&&InlineIsEqualGUID(token,GUID{}))))return {};
                        if(op==ipc::UiRuntimeOp::EndTabletVerification){
                            SetEvent(scanSignal.get());scanSignal.close();scanToken={};scanPid=0;scanVerifying=false;return ipc::UiRuntimeReply(1);
                        }
                        ipc::UiRuntimeReply reply(1);reply.title.resize(12);
                        if(verifyReads++==0){
                            reply.title[0]=1;reply.title[2]=3;reply.title[4]=7;reply.title[5]=1;reply.title[6]=15;
                            SetEvent(scanSignal.get());
                        }else{
                            reply.title[0]=2;reply.title[2]=15;reply.title[4]=7;reply.title[5]=1;reply.title[6]=14;reply.title[7]=1;
                        }
                        uint32_t reports=42;std::memcpy(reply.title.data()+8,&reports,4);return reply;
                    }
                    if(op==ipc::UiRuntimeOp::BeginTabletScan){
                        if(!clientPid||scanSignal||!body.empty()||FAILED(CoCreateGuid(&scanToken)))return {};
                        wchar_t id[40]{};StringFromGUID2(scanToken,id,40);
                        auto name=std::wstring(L"Local\\TouchToys.Settings.TabletScan.")+id;
                        scanSignal.attach(CreateEventW(nullptr,FALSE,TRUE,name.c_str()));
                        if(!scanSignal)return {};
                        scanPid=clientPid;ipc::UiRuntimeReply reply(1);reply.token=scanToken;return reply;
                    }
                    if(op==ipc::UiRuntimeOp::CommitTabletSelection){
                        if(!scanSignal||scanVerifying||scanPid!=clientPid||!InlineIsEqualGUID(token,scanToken)||body.size()!=8)return {};
                        uint32_t readerIndex{},volumeIndex{};
                        std::memcpy(&readerIndex,body.data(),4);std::memcpy(&volumeIndex,body.data()+4,4);
                        if(readerIndex!=0||(volumeIndex!=0&&volumeIndex!=UINT32_MAX))return {};
                        // Fixture intentionally lacks a verified Settings process.
                        // The production worker must reject even a valid index pair.
                        auto detached=std::make_shared<app::TabletSelectionCommit>();
                        detached->pair.path=L"fixture-reader";detached->pair.target=L"fixture-volume";
                        SetEvent(scanSignal.get());scanSignal.close();scanToken={};scanPid=0;
                        ipc::UiRuntimeReply reply(1);reply.tabletSelection=std::move(detached);return reply;
                    }
                    if(op==ipc::UiRuntimeOp::ReadTabletScan||op==ipc::UiRuntimeOp::EndTabletScan){
                        if(!scanSignal){if(op==ipc::UiRuntimeOp::EndTabletScan)return ipc::UiRuntimeReply(1);return {};}
                        if(scanVerifying||scanPid!=clientPid||(!InlineIsEqualGUID(token,scanToken)&&!(op==ipc::UiRuntimeOp::EndTabletScan&&InlineIsEqualGUID(token,GUID{}))))return {};
                        if(op==ipc::UiRuntimeOp::EndTabletScan){
                            SetEvent(scanSignal.get());scanSignal.close();scanToken={};scanPid=0;return ipc::UiRuntimeReply(1);
                        }
                        input::TabletScanResult scan;input::TabletScanReader reader;reader.path=L"fixture-reader";reader.name=L"Fixture reader";
                        input::TabletDeviceIdentity volume;volume.instance=L"fixture-volume";reader.volumes.push_back(volume);scan.readers.push_back(reader);
                        auto bytes=app::EncodeSettingsTabletScan(scan);
                        if(!bytes)return {};
                        ipc::UiRuntimeReply reply(2);reply.title=std::move(*bytes);return reply;
                    }
                    if(op==ipc::UiRuntimeOp::BeginPhysicalRecording){
                        if(!clientPid||recordingSignal||body.size()!=1||(body[0]!=1&&body[0]!=2))return {};
                        if(FAILED(CoCreateGuid(&recordingToken)))return {};
                        wchar_t id[40]{};StringFromGUID2(recordingToken,id,40);
                        auto name=std::wstring(L"Local\\TouchToys.Settings.Recording.")+id;
                        recordingSignal.attach(CreateEventW(nullptr,FALSE,TRUE,name.c_str()));
                        if(!recordingSignal)return {};
                        recordingPid=clientPid;recordingKind=uint8_t(body[0]);recordingPending=true;
                        ipc::UiRuntimeReply reply(1);reply.token=recordingToken;return reply;
                    }
                    if(op==ipc::UiRuntimeOp::TakePhysicalRecording||op==ipc::UiRuntimeOp::EndPhysicalRecording){
                        if(!recordingSignal||recordingPid!=clientPid||
                            (!InlineIsEqualGUID(token,recordingToken)&&!(op==ipc::UiRuntimeOp::EndPhysicalRecording&&InlineIsEqualGUID(token,GUID{}))))return {};
                        if(op==ipc::UiRuntimeOp::EndPhysicalRecording){
                            SetEvent(recordingSignal.get());recordingSignal.close();recordingToken={};recordingPid=0;recordingPending=false;
                            return ipc::UiRuntimeReply(1);
                        }
                        ipc::UiRuntimeReply reply{recordingKind};
                        if(recordingPending){
                            const uint32_t values[]={recordingKind==1?uint32_t('A'):0x1000u,recordingKind==1?0x202u:0x11000u};
                            reply.title.assign(reinterpret_cast<const char*>(values),sizeof(values));recordingPending=false;
                        }
                        return reply;
                    }
                    if(op==ipc::UiRuntimeOp::BeginGamepadEdit){
                        if(!clientPid||editDraft.Active()||body.size()!=4)return {};
                        uint32_t layout{};std::memcpy(&layout,body.data(),4);
                        if(layout!=0)return {};
                        editEpochForFixture=server.Epoch();
                        if(!editDraft.Begin(token,editEpochForFixture,layout))return {};
                        if(!editDraft.Stage(R"({"Version":2,"Operation":"GamepadGeometry","Layout":0,"Target":"","Index":0,"Kind":"Control","X":321,"Y":432,"Width":181,"Height":181,"WorkLeft":0,"WorkTop":0,"WorkWidth":1920,"WorkHeight":1080})",server.Epoch())){
                            editDraft.Cancel();return {};
                        }
                        if(FAILED(CoCreateGuid(&editToken))){editDraft.Cancel();return {};}
                        editPid=clientPid;ipc::UiRuntimeReply reply(1);reply.token=editToken;return reply;
                    }
                    if(op==ipc::UiRuntimeOp::CommitGamepadEdit||op==ipc::UiRuntimeOp::CancelGamepadEdit){
                        if(!editDraft.Active()||clientPid!=editPid||
                            (!InlineIsEqualGUID(token,editToken)&&!(op==ipc::UiRuntimeOp::CancelGamepadEdit&&InlineIsEqualGUID(token,GUID{}))))return {};
                        if(op==ipc::UiRuntimeOp::CancelGamepadEdit){
                            editDraft.Cancel();editToken={};editPid=0;return ipc::UiRuntimeReply(1);
                        }
                        // Deliberately freeze the original epoch to exercise the worker's
                        // independent stale-epoch/revision guard on actual pipe commit.
                        auto batch=editDraft.Take(editEpochForFixture,true);
                        if(!batch)return {};
                        editToken={};editPid=0;
                        ipc::UiRuntimeReply reply(1);reply.gamepadEdit=std::make_shared<const app::GamepadEditCommit>(std::move(*batch));return reply;
                    }
                    if(ipc::IsPresentationAcquireOp(uint32_t(op))&&!body.empty())return {}; // unpackaged fixture cannot grant SharedOnly
                    if(op==ipc::UiRuntimeOp::QueueCenterDialShow||op==ipc::UiRuntimeOp::QueueCenterDialHide)return ipc::UiRuntimeReply(0);
                    if(op==ipc::UiRuntimeOp::QueryCenterDialHandoff)return ipc::UiRuntimeReply(uint8_t(app::CenterDialStatus::WrongOwner));
                    if(op==ipc::UiRuntimeOp::QueryGamepadNodes){
                        bool leased=!InlineIsEqualGUID(gamepadToken,GUID{});
                        auto r=ipc::GamepadNodesReply(0,5,true,!leased,leased);
                        ipc::AppendGamepadNode(r,0,0,0,{100,100,280,280},1);
                        ipc::AppendGamepadNode(r,0,1,1,{500,100,572,172},1);
                        ipc::AppendGamepadNode(r,0,2,2,{650,100,722,172},1);
                        ipc::AppendGamepadNode(r,1,0,3,{300,20,460,68},1);
                        ipc::AppendGamepadNode(r,2,1,5,{0,300,300,600},1);
                        return r;
                    }
                    if(op==ipc::UiRuntimeOp::QueryGamepadPresentation){
                        bool leased=!InlineIsEqualGUID(gamepadToken,GUID{});
                        return ipc::GamepadPresentationReply(0,3,true,!leased,leased);
                    }
                    if(op==ipc::UiRuntimeOp::AcquireGamepadPresentation){
                        if(!clientPid||!InlineIsEqualGUID(gamepadToken,GUID{}))return {};
                        input::GamepadConfig config;RECT work{0,0,1600,1000};
                        std::vector<app::GamepadPresentationInput::Geometry> geometry{
                            {{100,100,280,280},work,1},{{500,100,572,172},work,1},{{650,100,722,172},work,1}};
                        config.showSelector=true;config.layouts[0].shields={{false},{true}};config.layouts.push_back(config.layouts[0]);config.layouts[1].controls.resize(1);config.layouts[1].shields.clear();
                        if(!gamepadVisual.StartLayout(config,0,geometry,app::GamepadPresentationInput::Geometry{{300,20,460,68},work,1},{},{{{0,300,300,600},work,1}}))return {};
                        auto r=ipc::GamepadPresentationReply(0,3,true,false,true);
                        winrt::check_hresult(CoCreateGuid(&r.token));gamepadToken=r.token;gamepadPid=clientPid;return r;
                    }
                    if(op==ipc::UiRuntimeOp::ObserveGamepadWindows){
                        if(!gamepadVisual.Active()||gamepadRegistered!=gamepadVisual.Generation()||gamepadVisual.ReleaseTicket())return {};
                        auto r=ipc::GamepadObservationReply(gamepadRegistered,uint16_t(gamepadVisual.CurrentLayout(0)),gamepadPid,2);
                        ipc::AppendGamepadObservedWindow(r,100,0,{100,100,280,280});
                        ipc::AppendGamepadObservedWindow(r,101,1,{300,20,460,68});return r;
                    }
                    if(op==ipc::UiRuntimeOp::ResumeGamepadShared){
                        uint32_t generation{};if(body.size()!=4||clientPid!=gamepadPid||InlineIsEqualGUID(gamepadToken,GUID{})||!InlineIsEqualGUID(gamepadToken,token))return {};
                        std::memcpy(&generation,body.data(),4);
                        if(generation!=2||generation!=gamepadRegistered||generation!=gamepadVisual.Generation())return {};
                        return ipc::UiRuntimeReply(1);
                    }
                    if(op==ipc::UiRuntimeOp::RegisterGamepadWindows){
                        uint32_t generation{};if(body.size()!=4||clientPid!=gamepadPid||InlineIsEqualGUID(gamepadToken,GUID{})||!InlineIsEqualGUID(gamepadToken,token))return {};
                        std::memcpy(&generation,body.data(),4);
                        // Fixture deliberately does not create real windows.
                        if(generation!=gamepadVisual.Generation()||gamepadRegistered||!gamepadVisual.Active()||gamepadVisual.ReleaseTicket())return {};
                        gamepadRegistered=generation;return ipc::UiRuntimeReply(1);
                    }
                    if(op==ipc::UiRuntimeOp::QueryGamepadTransition||op==ipc::UiRuntimeOp::AcknowledgeGamepadRelease){
                        if(clientPid!=gamepadPid||InlineIsEqualGUID(gamepadToken,GUID{})||!InlineIsEqualGUID(gamepadToken,token))return {};
                        if(!gamepadVisual.Active())return {};
                        auto ticket=gamepadVisual.ReleaseTicket();
                        if(op==ipc::UiRuntimeOp::QueryGamepadTransition){
                            std::optional<ipc::GamepadReleaseWire> wire;
                            if(ticket)wire=ipc::GamepadReleaseWire{ticket->generation,uint16_t(ticket->next),ticket->deadline};
                            return ipc::GamepadTransitionReply(gamepadVisual.Generation(),gamepadVisual.SelectorPressed(),wire);
                        }
                        auto wire=ipc::DecodeGamepadRelease(body);
                        if(!ticket||!wire||wire->generation!=ticket->generation||wire->next!=ticket->next||wire->deadline!=ticket->deadline||gamepadRegistered!=ticket->generation)return {};
                        // Fixture release proof only; production requires actual enumerated HWND destruction.
                        RECT work{0,0,1600,1000};
                        std::vector<app::GamepadPresentationInput::Geometry> next{{{100,100,280,280},work,1}};
                        if(!gamepadVisual.AcknowledgeLayout(*ticket,ticket->deadline-1,true,next,app::GamepadPresentationInput::Geometry{{300,20,460,68},work,1}))return {};
                        gamepadRegistered=0;
                        auto r=ipc::GamepadNodesReply(ticket->next,2,true,false,true);
                        ipc::AppendGamepadNode(r,0,0,0,{100,100,280,280},1);
                        ipc::AppendGamepadNode(r,1,0,1,{300,20,460,68},1);
                        return r;
                    }
                    if(ipc::IsGamepadVisualOp(op)){
                        if(!gamepadVisual.Active()||clientPid!=gamepadPid||InlineIsEqualGUID(gamepadToken,GUID{})||!InlineIsEqualGUID(gamepadToken,token))return {};
                        if(op==ipc::UiRuntimeOp::GamepadPointer){
                            if(gamepadRegistered!=gamepadVisual.Generation())return {};
                            if(!ipc::ApplyGamepadBatch(body,[&](const auto& sample){
                                return gamepadVisual.ApplyGeneration(sample,1000+sample.pointer.sequence)&&gamepadVisual.Active();
                            })){gamepadVisual.Stop();return {};}
                        }
                        return gamepadVisual.Reply(gamepadVisual.CurrentLayout(0));
                    }
                    if(op==ipc::UiRuntimeOp::QueryArkPresentation){
                        bool leased=!InlineIsEqualGUID(arkToken,GUID{});
                        return ipc::ArkPresentationReply(POINT{-500,100},6,true,!leased,leased);
                    }
                    if(op==ipc::UiRuntimeOp::AcquireArkPresentation){
                        if(!clientPid||!InlineIsEqualGUID(arkToken,GUID{}))return {};
                        input::ArkProfile profile;profile.enabled=true;
                        if(!arkVisual.Start(profile,POINT{-500,100},RECT{-1920,0,0,1080},1))return {};
                        auto r=ipc::ArkPresentationReply(POINT{-500,100},profile.bubbles.size(),true,false,true);
                        winrt::check_hresult(CoCreateGuid(&r.token));arkToken=r.token;arkPid=clientPid;return r;
                    }
                    if(ipc::IsArkVisualOp(op)){
                        if(!arkVisual.Active()||clientPid!=arkPid||InlineIsEqualGUID(arkToken,GUID{})||!InlineIsEqualGUID(arkToken,token))return {};
                        if(op==ipc::UiRuntimeOp::ArkPointer){
                            auto sample=ipc::DecodeArkPointer(body);
                            if(!sample||!arkVisual.Apply(sample->slot,sample->pointer,1000+sample->pointer.sequence,400)||!arkVisual.Active()){arkVisual.Stop();return {};}
                        }
                        return arkVisual.Reply();
                    }
                    if(op==ipc::UiRuntimeOp::QueryPadPresentation){
                        bool leased=!InlineIsEqualGUID(padToken,GUID{});
                        return ipc::PadPresentationReply(POINT{-500,100},360,260,true,!leased,leased);
                    }
                    if(op==ipc::UiRuntimeOp::AcquirePadPresentation){
                        if(!clientPid||!InlineIsEqualGUID(padToken,GUID{}))return {};
                        auto r=ipc::PadPresentationReply(POINT{-500,100},360,260,true,false,true);
                        winrt::check_hresult(CoCreateGuid(&r.token));padToken=r.token;padPid=clientPid;
                        if(!padVisual.Start(input::PadConfig{},POINT{-500,100},RECT{-1920,0,0,1080},1))return {};
                        return r;
                    }
                    if(ipc::IsPadVisualOp(op)){
                        if(!padVisual.Active()||clientPid!=padPid||InlineIsEqualGUID(padToken,GUID{})||!InlineIsEqualGUID(padToken,token))return {};
                        if(op==ipc::UiRuntimeOp::PadPointer){
                            if(!input::ApplyRawPresentationBatch(body,[&](const auto& sample){
                                return padVisual.Apply(sample,1000+sample.sequence)&&padVisual.Active();
                            })){padVisual.Stop();return {};}
                        }
                        return padVisual.Reply();
                    }
                    if(op==ipc::UiRuntimeOp::AcquireBallPresentation){
                        auto reply=ipc::BallPresentationReply(POINT{-800,345},true,false,false,true);
                        winrt::check_hresult(CoCreateGuid(&reply.token));ballToken=reply.token;ballVisual.Start(input::BallConfig{},POINT{-800,345},RECT{-1920,0,0,1080},1);return reply;
                    }
                    if(op==ipc::UiRuntimeOp::ObserveBallGlass)return ipc::BallGlassObservationReply(10,true,true);
                    if(op==ipc::UiRuntimeOp::ObserveDialGlass)return ipc::BallGlassObservationReply(11,true,true);
                    if(op==ipc::UiRuntimeOp::ObserveArkGlass)return ipc::BallGlassObservationReply(12,true,true);
                    if(op==ipc::UiRuntimeOp::ObservePadGlass)return ipc::BallGlassObservationReply(13,true,true);
                    if(op==ipc::UiRuntimeOp::ObserveGamepadGlass)return ipc::BallGlassObservationReply(14,true,true);
                    if(op==ipc::UiRuntimeOp::QueryTabletRuntime)return ipc::TabletRuntimeReply(ipc::TabletReaderRuntime::Error,ipc::TabletLeaseRuntime::RestoreUnknown,0x15,5);
                    if(op==ipc::UiRuntimeOp::QuerySettingsRuntime)return ipc::UiRuntimeReply(1);if(op==ipc::UiRuntimeOp::ObserveSharedAttempt){ipc::SharedAttempts a{};a[0]={15,ipc::SharedAttemptStage::Exclusion};a[1]={16,ipc::SharedAttemptStage::Offered};return ipc::SharedAttemptReply(a);}
                    if(op==ipc::UiRuntimeOp::ObserveCaptureInventory)return ipc::CaptureInventoryReply({1,2,2,2,0,16588800,{3,3,0,0,0}});
                    if(op==ipc::UiRuntimeOp::ObserveSharedBackdrop)return ipc::SharedBackdropObservationReply(15,7,true,true,true);
                    if(op==ipc::UiRuntimeOp::ObserveRoleSharedBackdrop){
                        const auto q=ipc::DecodeRoleSharedObservationQuery(body);if(!q)return {};
                        if(q->role==2)return ipc::SharedBackdropObservationReply(0,0,false,false,false);
                        const uint32_t pid=15+q->role;
                        if(q->expectedPid&&q->expectedPid!=pid)return {};
                        return ipc::SharedBackdropObservationReply(pid,7+q->role,q->role!=4,true,q->role!=4);
                    }
                    if(op==ipc::UiRuntimeOp::AcquireSharedBackdrop){
                        if(InlineIsEqualGUID(ballToken,GUID{})||!InlineIsEqualGUID(ballToken,token))return ipc::UiRuntimeReply(0);
                        // Synthetic numbers only; never open these as handles.
                        return ipc::SharedBackdropReply({7,1920,1080,123,-2,-1920,0,0,1080,100,104,108,{3,.35f,18,.1f,.9f,1,1,1,.35f,.2f,18,16,10,1}});
                    }
                    if(op==ipc::UiRuntimeOp::ReserveBallGlass){
                        if(!InlineIsEqualGUID(gamepadToken,GUID{})&&InlineIsEqualGUID(gamepadToken,token)){
                            if(clientPid!=gamepadPid||!gamepadVisual.Active()||gamepadRegistered!=gamepadVisual.Generation()||gamepadVisual.ReleaseTicket())return ipc::UiRuntimeReply(0);
                            return ipc::BallGlassStyleReply({3,.35f,18,.1f,.9f,1,1,1,.35f,.2f,18,16,10,1});
                        }
                        if(InlineIsEqualGUID(token,GUID{})||(!InlineIsEqualGUID(ballToken,token)&&!InlineIsEqualGUID(dialToken,token)&&!InlineIsEqualGUID(arkToken,token)&&!InlineIsEqualGUID(padToken,token)))return ipc::UiRuntimeReply(0);
                        return ipc::BallGlassStyleReply({3,.35f,18,.1f,.9f,1,1,1,.35f,.2f,18,16,10,1}); // transport fixture only
                    }
                    if(ipc::IsBallVisualOp(op)){
                        if(InlineIsEqualGUID(ballToken,GUID{})||!InlineIsEqualGUID(ballToken,token))return {};
                        if(op==ipc::UiRuntimeOp::BallPointer){
                            auto sample=ipc::DecodeBallPointer(body);
                            if(!sample||!ballVisual.Apply(*sample,1000+sample->sequence,400))return {};
                        }
                        return ballVisual.Snapshot();
                    }
                    if(op==ipc::UiRuntimeOp::AcquireDialPresentation){
                        auto r=ipc::DialPresentationReply(POINT{-600,420},true,false,false,2);
                        r.state=9;winrt::check_hresult(CoCreateGuid(&r.token));dialToken=r.token;dialVisual.Start(input::DialConfig{},POINT{-600,420},RECT{-1920,0,0,1080},1,2);return r;
                    }
                    if(ipc::IsDialVisualOp(op)){
                        if(InlineIsEqualGUID(dialToken,GUID{})||!InlineIsEqualGUID(dialToken,token))return {};
                        if(op==ipc::UiRuntimeOp::DialPointer){
                            auto sample=ipc::DecodeBallPointer(body);
                            if(!sample||!dialVisual.Apply(*sample,1000+sample->sequence,400))return {};
                        }
                        return dialVisual.Reply();
                    }
                    if(op==ipc::UiRuntimeOp::QueryDialPresentation){
                        const bool leased=!InlineIsEqualGUID(dialToken,GUID{});
                        return ipc::DialPresentationReply(POINT{-600,420},true,!leased,!leased,2,leased);
                    }
                    if(op==ipc::UiRuntimeOp::QueryBallPresentation)return ipc::BallPresentationReply(POINT{-800,345},true,true,false,false);
                    if(op==ipc::UiRuntimeOp::SubscribeCenter){
                        if(eventSignal||!clientPid)return {};
                        winrt::check_hresult(CoCreateGuid(&eventToken));wchar_t id[40]{};StringFromGUID2(eventToken,id,40);
                        auto name=std::wstring(L"Local\\TouchToys.Center.Events.")+id;
                        eventSignal.attach(CreateEventW(nullptr,FALSE,FALSE,name.c_str()));
                        if(!eventSignal)return {};
                        eventPid=clientPid;eventFlags=7;SetEvent(eventSignal.get());
                        ipc::UiRuntimeReply reply(1);reply.token=eventToken;return reply;
                    }
                    if(ipc::CenterEventNeedsToken(uint32_t(op))){
                        if(!eventSignal||clientPid!=eventPid||!InlineIsEqualGUID(eventToken,token))return {};
                        if(op==ipc::UiRuntimeOp::UnsubscribeCenter){eventSignal.close();eventToken={};return uint8_t(1);}
                        return std::exchange(eventFlags,uint8_t(0));
                    }
                    if(op==ipc::UiRuntimeOp::MediaSnapshot){
                        ipc::UiRuntimeReply reply(31);winrt::check_hresult(CoCreateGuid(&mediaToken));reply.token=mediaToken;reply.title="Fixture player window";return reply;
                    }
                    if(ipc::MediaNeedsToken(uint32_t(op))){
                        if(!InlineIsEqualGUID(token,mediaToken)||InlineIsEqualGUID(mediaToken,GUID{}))return uint8_t(0);
                        mediaToken={};if(op!=ipc::UiRuntimeOp::MediaRelease)++mediaActions;
                        return uint8_t(1);
                    }
                    if(ipc::IsBrightnessOp(op)){
                        if(uint32_t(op)>=300)brightness=uint8_t(uint32_t(op)-300);
                        return brightness;
                    }
                    if(op==ipc::UiRuntimeOp::QueryMedia)return uint8_t(31);
                    if(ipc::IsAudioOp(op)){
                        if(op==ipc::UiRuntimeOp::Mute)audio|=128;
                        else if(op==ipc::UiRuntimeOp::Unmute)audio&=127;
                        else if(uint32_t(op)>=100){audio=uint8_t(uint32_t(op)-100);if(!audio)audio=128;}
                        if(eventSignal&&op!=ipc::UiRuntimeOp::QueryAudio){eventFlags|=1;SetEvent(eventSignal.get());}
                        return audio;
                    }
                    if(op==ipc::UiRuntimeOp::QuerySystemSwitches)return uint8_t(0x32);
                    if(ipc::IsOverlayWriteOp(uint32_t(op)))return uint8_t(1);
                    if(op==ipc::UiRuntimeOp::QueryOverlays)return uint8_t(0x5f);
                    if(op!=ipc::UiRuntimeOp::QueryDial){
                        bool desired=op==ipc::UiRuntimeOp::ShowDial;
                        if(dial!=desired){dial=desired;++transitions;}
                    }
                    return uint8_t(dial?3:1);
                });
            std::puts("READY");std::fflush(stdout);
            char command[32]{};
            if(!std::fgets(command,sizeof(command),stdin))return 3;
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(store.Snapshot()));
            if(first){
                auto config=app::ReadMaterialConfig(file);
                return root.GetNamedNumber(L"SchemaVersion",0)>=11&&root.HasKey(L"Gamepad")&&root.HasKey(L"ArkProfiles")&&
                    root.HasKey(L"MultiTouch")&&root.GetNamedNumber(L"BallSize",0)==74&&config.ball.size==74?0:8;
            }
            if(root.GetNamedNumber(L"InteropMarker",0)!=42||dial||transitions!=2)return 4;
            int backups=0;for(const auto& entry:std::filesystem::directory_iterator(folder)){
                if(entry.path().filename().wstring().starts_with(L"settings.before-import-")){
                    ++backups;app::SettingsWriteStore copy(entry.path());
                    auto saved=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(copy.Snapshot()));
                    if(saved.GetNamedNumber(L"InteropMarker",0)!=41)return 5;
                }
            }
            return backups==1?0:6;
        }catch(...){return 7;}
    }
    if(argc!=2) return 2;
    int failures=0;
    auto check=[&](bool ok,const char* name){if(!ok){++failures;std::printf("FAIL: %s\n",name);}};
    try {
        {
            using namespace app;
            PresentationLease lease;
            auto owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
            using G=PresentationLease::GuardState;
            std::array<G,PresentationRoleCount> guards{};
            check(PresentationLease::GuardAdmission(PresentationRole::Ball,G::Present,guards)&&
                !PresentationLease::GuardAdmission(PresentationRole::Ball,G::Missing,guards)&&
                !PresentationLease::GuardAdmission(PresentationRole::Ball,G::Unknown,guards),"legacy guard compatibility requires positive existence");
            for(size_t i=0;i<guards.size();++i){
                guards.fill(G::Missing);guards[i]=G::Present;
                const auto role=static_cast<PresentationRole>(i);
                check(PresentationLease::GuardAdmission(role,G::Present,guards)&&
                    !PresentationLease::GuardAdmission(static_cast<PresentationRole>((i+1)%guards.size()),G::Present,guards),
                    "role guard exact role admission");
                guards[(i+1)%guards.size()]=G::Unknown;
                check(!PresentationLease::GuardAdmission(role,G::Present,guards),"unknown guard rejects admission");
                guards[(i+1)%guards.size()]=G::Present;
                check(!PresentationLease::GuardAdmission(role,G::Present,guards),"multiple role guards reject exclusive admission");
            }
            GUID guardId{};CoCreateGuid(&guardId);wchar_t guardText[40]{};StringFromGUID2(guardId,guardText,40);
            const auto isolated=std::wstring(L"Local\\TouchToys.GuardFixture.")+guardText;
            check(PresentationLease::ReadGuard(isolated.c_str())==G::Missing,"isolated guard absent");
            {winrt::handle g{CreateEventW(nullptr,TRUE,FALSE,isolated.c_str())};
                check(g&&PresentationLease::ReadGuard(isolated.c_str())==G::Present,"isolated event guard present");}
            check(PresentationLease::ReadGuard(isolated.c_str())==G::Missing,"isolated event guard released");
            {winrt::handle g{CreateMutexW(nullptr,FALSE,isolated.c_str())};
                check(g&&PresentationLease::ReadGuard(isolated.c_str())==G::Unknown,"wrong named object fails closed");}
            {
                using namespace app;using R=PresentationRole;
                check(PeerWindowSafe(false,false,false,false)&&!PeerWindowSafe(false,true,true,false)&&
                    !PeerWindowSafe(false,true,false,true),"staging peer never exposes visible window");
                check(PeerWindowSafe(true,true,true,false)&&PeerWindowSafe(true,true,false,true)&&
                    !PeerWindowSafe(true,true,false,false),"admitted peer requires exclusion or exact shield");
                PeerHitBounds ballHit{R::Ball,{-100,-100,0,0},false},dialHit{R::Dial,{0,-100,100,0},false};
                check(PeerHitCompatible(ballHit,dialHit)&&PeerHitCompatible(dialHit,ballHit),"cross role touching edges allowed across negative monitor coordinates");
                dialHit.rect.left=-1;
                check(!PeerHitCompatible(ballHit,dialHit)&&!PeerHitCompatible(dialHit,ballHit),"cross role positive overlap refused");
                dialHit.controller=true;check(!PeerHitCompatible(ballHit,dialHit),"controller cannot cover another overlay");
                ballHit.controller=true;check(PeerHitCompatible(ballHit,dialHit),"acceptance controller stacking allowed");
                ballHit.controller=false;dialHit.role=R::Ball;check(PeerHitCompatible(ballHit,dialHit),"same role internal overlap allowed");
                dialHit.rect.right=dialHit.rect.left;check(!PeerHitCompatible(ballHit,dialHit),"invalid hit bounds fail closed");
                PeerHitBounds shield{R::Gamepad,{-200,-200,200,200},false};
                check(!PeerHitCompatible(ballHit,shield),"gamepad shield overlap refused by geometry policy");
                PresentationPrivacyPeers privacy{};
                check(PresentationPeerWindowsSafe(privacy),"empty peer privacy inventory");
                // All fixture HWNDs remain hidden; do not show or capture desktop.
                auto hidden=CreateWindowExW(0,L"STATIC",L"Hidden peer fixture",WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
                check(hidden&&!IsWindowVisible(hidden),"hidden staging fixture HWND");
                if(hidden)DestroyWindow(hidden);
                PresentationPeers peers{};for(auto& p:peers)p.confirmed=true;
                check(CanJoinSharedPresentation(R::Ball,101,peers)&&CanJoinSharedPresentation(R::Gamepad,101,peers)&&
                    !CanJoinSharedPresentation(R::Count,101,peers)&&!CanJoinSharedPresentation(R::Ball,0,peers),"shared policy first role and invalid identity");
                peers[0]={false,true,true,true,101,101,101,101,5,5};
                check(CanJoinSharedPresentation(R::Dial,102,peers)&&CanJoinSharedPresentation(R::Pad,103,peers)&&CanJoinSharedPresentation(R::Ark,104,peers)&&
                    !CanJoinSharedPresentation(R::Ball,102,peers)&&!CanJoinSharedPresentation(R::Dial,101,peers)&&
                    !CanJoinSharedPresentation(R::Gamepad,105,peers),"shared policy live peer and exclusive Gamepad");
                const auto good=peers[0];
                for(unsigned fault=0;fault<9;++fault){
                    auto& p=peers[0];p=good;
                    switch(fault){
                    case 0:p.shared=false;break;case 1:p.live=0;break;case 2:p.reserved=0;break;
                    case 3:p.observed=777;break;case 4:p.observedGeneration=6;break;case 5:p.active=false;break;
                    case 6:p.published=false;break;case 7:p.confirmed=true;break;case 8:p.generation=0;break;}
                    check(!CanJoinSharedPresentation(R::Dial,102,peers),"shared policy rejects stale or incomplete peer");
                }
                peers[0]=good;peers[2].reserved=303;peers[2].generation=9;
                check(!CanJoinSharedPresentation(R::Dial,102,peers),"shared policy rejects orphan reservation");
                peers[2]={};peers[2].confirmed=false;
                check(!CanJoinSharedPresentation(R::Dial,102,peers),"shared policy rejects faulted empty slot");
                peers[2].confirmed=true;peers[4]=good;
                check(!CanJoinSharedPresentation(R::Dial,102,peers),"shared policy rejects existing Gamepad");
                peers[4]={};peers[4].confirmed=true;
                peers[1]={false,true,true,true,102,102,102,102,6,6};
                check(CanJoinSharedPresentation(R::Pad,103,peers),"shared policy third independent role");
                PresentationRestore ball,dial;
                ball.Begin(true,true,100);dial.Begin(true,false,100);
                check(ball.Blocked()&&dial.Blocked()&&!ball.Ready(true,true,false,101)&&ball.Waiting(),"restore waits for guard absence");
                check(ball.Ready(true,true,true,102)&&!ball.Blocked()&&dial.Blocked(),"restore exact role isolation");
                check(!dial.Ready(true,true,false,1100)&&dial.Blocked()&&!dial.Waiting(),"restore timeout permanently hidden");
                dial.Begin(true,false,1200);check(!dial.Ready(true,true,true,1201),"restore cannot clear fault with new begin");
                PresentationRestore failure;failure.Begin(false,true,100);check(failure.Blocked()&&!failure.Ready(true,true,true,101),"failed GPU release prevents restore");
                PresentationRestore stale;stale.Begin(true,true,100);check(!stale.Ready(false,true,true,101)&&stale.Blocked()&&!stale.Waiting(),"held lease prevents restore");
                PresentationRestore unsafe;unsafe.Begin(true,true,100);check(!unsafe.Ready(true,false,true,101)&&unsafe.Blocked()&&!unsafe.Waiting(),"unsafe peers prevent restore");
            }
            check(owner&&lease.Confirmed(),"presentation starts unowned");
            if(owner){
                check(!lease.Acquire(owner,0),"presentation rejects invalid pid");
                auto token=lease.Acquire(owner,GetCurrentProcessId());
                check(token&&lease.Held()&&!lease.Confirmed(),"presentation acquires exact process handle");
                if(token){
                    winrt::handle signal{OpenEventW(SYNCHRONIZE,FALSE,PresentationLease::EventName(*token).c_str())};
                    check(signal&&WaitForSingleObject(signal.get(),0)==WAIT_TIMEOUT,"presentation revocation initially unsignalled");
                    check(lease.Matches(*token,GetCurrentProcessId())&&!lease.Matches(GUID{},GetCurrentProcessId()),"presentation token bound to pid");
                    check(!lease.Acquire(owner,GetCurrentProcessId()),"presentation rejects duplicate owner");
                    winrt::handle changed{OpenEventW(SYNCHRONIZE,FALSE,PresentationLease::ChangedName(*token).c_str())};
                    check(changed&&lease.SignalChanged()&&WaitForSingleObject(changed.get(),0)==WAIT_OBJECT_0&&WaitForSingleObject(changed.get(),0)==WAIT_TIMEOUT,"ball visual auto reset event");
                    check(lease.Revoke()&&signal&&WaitForSingleObject(signal.get(),0)==WAIT_OBJECT_0,"presentation revocation signals client");
                    check(!lease.Matches(*token,GetCurrentProcessId())&&lease.Held(),"revoked token cannot act but retains ownership");
                    check(!lease.ObserveExit()&&!lease.Confirmed(),"live client does not prove release");
                    check(!lease.Acquire(owner,GetCurrentProcessId()),"revoked live owner prevents reacquire");
                }
                DestroyWindow(owner);
            }
        }
        {
            using namespace app;
            PresentationLease lease;
            auto owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
            GUID id{};CoCreateGuid(&id);wchar_t str[40]{};StringFromGUID2(id,str,40);
            auto name=std::wstring(L"Local\\TouchToys.Presentation.Fixture.")+str;
            winrt::handle signal{CreateEventW(nullptr,TRUE,FALSE,name.c_str())};
            wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);
            std::wstring cmd=L"\""+std::wstring(exe)+L"\" --presentation-child "+name;
            STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
            if(owner&&signal&&CreateProcessW(exe,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){
                winrt::handle child{pi.hProcess},thread{pi.hThread};
                auto token=lease.Acquire(owner,pi.dwProcessId);
                check(bool(token)&&lease.Held(),"distinct child presentation acquired");
                check(lease.Revoke()&&!lease.ObserveExit(),"distinct live child blocks restoration");
                SetEvent(signal.get());
                check(WaitForSingleObject(child.get(),7000)==WAIT_OBJECT_0,"presentation child exits normally");
                DWORD exitCode=99;GetExitCodeProcess(child.get(),&exitCode);
                check(exitCode==0&&lease.ObserveExit()&&lease.Confirmed(),"exact child exit confirms presentation release");
                auto next=lease.Acquire(owner,GetCurrentProcessId());
                check(bool(next)&&(!token||!InlineIsEqualGUID(*next,*token)),"released lease permits new generation");
                lease.Revoke();
            }else check(false,"presentation child fixture started");
            if(owner)DestroyWindow(owner);
        }
        {
            using namespace ipc;
            UiRuntimeMailbox box;
            winrt::handle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            auto owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
            check(owner&&bool(stop),"runtime mailbox fixture handles");
            if(owner&&stop){
                std::optional<uint8_t> response;unsigned calls=0;
                auto action=[&](UiRuntimeOp op)->std::optional<uint8_t>{++calls;return uint8_t(op==UiRuntimeOp::ShowDial?3:1);};
                std::thread worker([&]{response=box.Call(UiRuntimeOp::ShowDial,owner,stop.get());});
                const auto deadline=GetTickCount64()+1500;
                MSG msg{};
                while(GetTickCount64()<deadline&&!PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE))Sleep(1);
                if(msg.message==UiRuntimeWake)box.Drain(action);
                worker.join();
                check(response==3&&calls==1,"runtime owner dispatch returns actual result");
                std::thread late([&]{response=box.Call(UiRuntimeOp::HideDial,owner,stop.get());});
                late.join();box.Drain(action);
                check(!response&&calls==1,"runtime timeout discards pending command");
                while(PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE)){}
                std::shared_ptr<UiRuntimeMailbox::Request> deferred;
                std::thread deferredClient([&]{response=box.Call(UiRuntimeOp::QueryBrightness,owner,stop.get());});
                const auto deferredDeadline=GetTickCount64()+1500;
                while(GetTickCount64()<deferredDeadline&&!PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE))Sleep(1);
                box.Dispatch([&](auto req){deferred=req;});
                check(deferred&&deferred->Live(),"deferred runtime admitted on owner");
                if(deferred)deferred->Finish(uint8_t(55));
                deferredClient.join();
                check(response==55,"deferred completion delivered");
                std::thread cancelled([&]{response=box.Call(UiRuntimeOp::QueryBrightness,owner,stop.get());});
                const auto cancelDeadline=GetTickCount64()+1500;
                while(GetTickCount64()<cancelDeadline&&!PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE))Sleep(1);
                deferred.reset();box.Dispatch([&](auto req){deferred=req;});
                box.Cancel();cancelled.join();
                check(deferred&&!deferred->Live()&&!response,"claimed deferred request cancelled");
                if(deferred)deferred->Finish(uint8_t(99));
                std::thread stopped([&]{response=box.Call(UiRuntimeOp::HideDial,owner,stop.get());});
                SetEvent(stop.get());stopped.join();box.Drain(action);
                check(!response&&calls==1,"runtime stop discards pending command");
                ResetEvent(stop.get());
                while(PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE)){}
                // Cancel remains reusable; terminal Seal closes admission and
                // observes the actual late reference, even after the caller left.
                deferred.reset();
                std::thread terminal([&]{response=box.Call(UiRuntimeOp::QueryBrightness,owner,stop.get());});
                const auto terminalDeadline=GetTickCount64()+1500;
                while(GetTickCount64()<terminalDeadline&&!PeekMessageW(&msg,owner,UiRuntimeWake,UiRuntimeWake,PM_REMOVE))Sleep(1);
                box.Dispatch([&](auto req){deferred=req;});
                box.Seal();terminal.join();
                check(deferred&&!deferred->Live()&&!response&&!box.Confirmed(),"sealed runtime waits for retained deferred request");
                check(!box.Call(UiRuntimeOp::ShowDial,owner,stop.get()),"sealed runtime rejects late caller");
                box.Drain(action);
                if(deferred)deferred->Finish(uint8_t(99));
                check(!box.Confirmed()&&calls==1,"result completion alone cannot retire request");
                deferred.reset();
                check(box.Confirmed(),"last request reference confirms terminal retirement");
                DestroyWindow(owner);
            }
        }
        {
            using namespace app;
            constexpr int integrated=NID_INTEGRATED_TOUCH|NID_READY;
            check(ClassifyPosture(integrated,0)==DevicePosture::Slate&&ClassifyPosture(integrated,1)==DevicePosture::Laptop,"posture classification");
            check(ClassifyPosture(NID_EXTERNAL_TOUCH|NID_READY,0)==DevicePosture::Unknown&&ClassifyPosture(NID_INTEGRATED_TOUCH,0)==DevicePosture::Unknown,"no ready integrated touch posture unavailable");
            check(IsPostureNotification(L"ConvertibleSlateMode")&&!IsPostureNotification(L"SystemDockMode")&&!IsPostureNotification(L""),"exact system posture notification");
            DevicePostureState posture;
            check(posture.Update(DevicePosture::Laptop)&&!posture.Update(DevicePosture::Laptop)&&posture.Update(DevicePosture::Slate)&&posture.Current()==DevicePosture::Slate,"duplicate posture events coalesce by state");
            std::vector<int> storage(1024,7);ReleaseStorage(storage);
            check(storage.empty()&&storage.capacity()==0,"quiescence releases vector allocation");
            for(auto [name,command]:NativeUrlCommands){
                std::wstring uri=L"touchtoys://builtin/";uri+=name;
                check(ParseNativeUrl(uri)==command,"native URL legacy command whitelist");
                uint32_t v=static_cast<uint32_t>(command);COPYDATASTRUCT copy{NativeUrlCopyId,sizeof(v),&v};
                check(DecodeNativeUrlCopy(&copy)==command,"fixed native URL packet");
            }
            check(ParseNativeUrl(L"TOUCHTOYS://COMMAND/%43ontrolCenter/")==input::IndicatorCommand::ControlCenter&&ParseNativeUrl(L"touchtoys://native-settings")==input::IndicatorCommand::AppSettings,"URL alias, case and escaped ASCII");
            for(auto invalid:{L"touchtoys://builtin/StartMenu",L"touchtoys://builtin/ControlCenter?x=1",L"touchtoys://builtin/%00",L"touchtoys://builtin/%2fStage",L"touchtoys://evil/Stage",L"touchtoys://builtin/Stage/Overview",L"touchtoys://builtin/%4",L"https://builtin/Stage"})
                check(!ParseNativeUrl(invalid),"invalid or non-whitelisted URL rejected");
            constexpr std::wstring_view uriArgs[]{L"--uri",L"touchtoys://builtin/Stage"};
            constexpr std::wstring_view mixedUri[]{L"--standalone-native",L"touchtoys://builtin/Stage"};
            check(ParseNativeUrlArgs(uriArgs).command==input::IndicatorCommand::Stage&&ParseNativeUrlArgs(mixedUri).requested&&!ParseNativeUrlArgs(mixedUri).command,"strict URI activation cannot mix startup modes");
            NativeUrlMailbox url;
            auto good=[](){return true;};auto bad=[](){return false;};
            check(!url.Queue(input::IndicatorCommand::Stage,bad)&&!url.Take(),"post failure drops command");
            check(url.Queue(input::IndicatorCommand::Stage,good)&&!url.Queue(input::IndicatorCommand::Overview,good)&&url.Take()==input::IndicatorCommand::Stage&&!url.Queue(input::IndicatorCommand::Overview,good),"bounded mailbox and modal reentrancy");
            url.Complete();check(url.Queue(input::IndicatorCommand::Overview,good),"mailbox available after action");url.Cancel();check(!url.Take(),"session revoke clears pending URL");
            check(url.Queue(input::IndicatorCommand::Stage,good)&&url.Take()==input::IndicatorCommand::Stage,"URL action admitted before seal");
            url.Seal();check(!url.Queue(input::IndicatorCommand::Stage,good)&&!url.Confirmed(),"terminal mailbox sealed while action active");
            url.Complete();check(url.Confirmed(),"terminal URL action returned");
            NativeUrlMailbox queuedUrl;
            check(queuedUrl.Queue(input::IndicatorCommand::Stage,good),"URL queued before seal");
            queuedUrl.Seal();check(!queuedUrl.Take()&&queuedUrl.Confirmed(),"terminal URL discards not admitted action");
            {
                input::EdgeBindings edges;edges.actions={input::EdgeAction::Stage,input::EdgeAction::ControlCenter,input::EdgeAction::Overview,input::EdgeAction::Wheel,input::EdgeAction::Gamepad};
                auto supported=CompatibilityEdges(edges);
                check(supported.For(0)==input::EdgeAction::Stage&&supported.For(1)==input::EdgeAction::ControlCenter&&supported.For(2)==input::EdgeAction::None&&supported.For(3)==input::EdgeAction::None&&supported.For(4)==input::EdgeAction::None,"compatibility only captures supported edge targets; no physical bottom");
                input::IndicatorBindings indicators;indicators.actions={input::IndicatorCommand::Overview,input::IndicatorCommand::StartMenu,input::IndicatorCommand::Touchpad,input::IndicatorCommand::Gamepad,input::IndicatorCommand::AppSettings,input::IndicatorCommand::VirtualDial};
                auto visible=CompatibilityIndicators(indicators);
                check(visible.actions[0]==input::IndicatorCommand::Overview&&visible.actions[1]==input::IndicatorCommand::StartMenu&&visible.actions[2]==input::IndicatorCommand::None&&visible.actions[3]==input::IndicatorCommand::None&&visible.actions[4]==input::IndicatorCommand::AppSettings&&visible.actions[5]==input::IndicatorCommand::None,"compatibility indicator excludes relay-only actions");
                check(CompatibilityRequested(true,true)&&CompatibilityRequested(false,false)&&!CompatibilityRequested(false,true)&&CompatibilityHasTargets(supported,{},false)&&CompatibilityHasTargets({},visible,true)&&!CompatibilityHasTargets({},visible,false),"independent transparent eligibility and target presence");
            }
            auto options=app::ParseStartupOptions({});
            check(!options.standalone&&!options.writer&&!options.global&&!options.DirectEdges(),"legacy startup unchanged");
            constexpr std::wstring_view standaloneArgs[]={L"--standalone-native"};
            auto standalone=app::ParseStartupOptions(standaloneArgs);
            check(standalone.standalone&&standalone.writer&&standalone.global&&standalone.ball&&standalone.ark&&standalone.pad&&standalone.dial&&standalone.gamepad&&standalone.xbox&&standalone.physical&&standalone.tablet&&!standalone.tabletVolume&&!standalone.DirectEdges()&&!standalone.conflict,"standalone unprivileged native module profile");
            check(app::OfferManualInputStart(standalone,true,true,false,false)&&!app::OfferManualInputStart(standalone,false,true,false,false)&&!app::OfferManualInputStart(standalone,true,false,false,false)&&!app::OfferManualInputStart(standalone,true,true,true,false)&&!app::OfferManualInputStart(standalone,true,true,false,true)&&!app::OfferManualInputStart(options,true,true,false,false),"manual start requires ready writer, session and no active or blocked relay");
            constexpr std::wstring_view edgeArgs[]={L"--standalone-native",L"--native-overview-edges"};
            constexpr std::wstring_view volumeArgs[]={L"--native-tablet-volume",L"--standalone-native"};
            constexpr std::wstring_view oldArgs[]={L"--native-overview-edges",L"--native-settings-writer",L"--native-tablet-volume"};
            check(app::ParseStartupOptions(edgeArgs).conflict&&app::ParseStartupOptions(volumeArgs).conflict,"standalone refuses conflicting direct edge or privileged volume flags");
            constexpr std::wstring_view manualArgs[]={L"--native-manual-test"};
            constexpr std::wstring_view mixedManual[]={L"--native-manual-test",L"--native-tablet-volume"};
            auto manual=app::ParseStartupOptions(manualArgs);
            check(manual.manualTest&&manual.standalone&&manual.writer&&!manual.tabletVolume&&!manual.conflict,"manual test exact entry");
            check(app::ParseStartupOptions(mixedManual).conflict,"manual test rejects mixed flags");
            constexpr std::wstring_view hybridArgs[]={L"--native-hybrid-test"};
            check(app::SelectManualEntry({},true)==app::ManualEntry::Hybrid,"hybrid package default original UI");
            check(app::SelectManualEntry({},false)==app::ManualEntry::NativeDiagnostic,"native-only package keeps diagnostic");
            check(app::SelectManualEntry(manualArgs,true)==app::ManualEntry::NativeDiagnostic,"explicit native diagnostic retained");
            check(app::SelectManualEntry(hybridArgs,true)==app::ManualEntry::Hybrid,"hybrid exact entry");
            check(app::SelectManualEntry(hybridArgs,false)==app::ManualEntry::Reject,"hybrid rejects absent companion");
            check(app::SelectManualEntry(mixedManual,true)==app::ManualEntry::Reject,"hybrid rejects mixed flags");
            for(const auto [ordinal,expected]:std::array<std::pair<unsigned,app::MaterialKind>,10>{{{0,app::MaterialKind::Acrylic},{1,app::MaterialKind::Mica},{2,app::MaterialKind::FrostedGlass},{3,app::MaterialKind::FrostedGlass},{4,app::MaterialKind::FrostedGlass},{5,app::MaterialKind::Solid},{6,app::MaterialKind::LiquidGlass},{7,app::MaterialKind::LiquidGlass},{8,app::MaterialKind::FrostedGlass},{9,app::MaterialKind::CustomGlass}}}){
                check(app::MigrateMaterial(ordinal)==expected,"stable legacy/native material ordinal");
                const auto style=app::ResolveMaterial(expected);
                const bool glass=ordinal==2||ordinal==3||ordinal==4||ordinal>=6;
                check(bool(style)==glass,"only Atrium style resolves for glass ordinal");
            }
            app::MaterialConfig scoped;
            scoped.global=app::MaterialKind::LiquidGlass;
            check(!scoped.AtriumFor(L"ControlCenter")&&!scoped.AtriumFor(L"Stage"),"global glass is not explicit Atrium opt-in");
            scoped.panels[L"ControlCenter"]=app::MaterialKind::LiquidGlass;
            scoped.panels[L"Stage"]=app::MaterialKind::Mica;
            scoped.panels[L"Touch"]=app::MaterialKind::CustomGlass;
            check(scoped.AtriumFor(L"ControlCenter")==app::MaterialKind::LiquidGlass&&!scoped.AtriumFor(L"Stage")&&!scoped.AtriumFor(L"Touch"),"Atrium explicit and limited to two panels");
            scoped.panels[L"Stage"]=app::MaterialKind::FrostedGlass;
            check(scoped.AtriumFor(L"Stage")==app::MaterialKind::FrostedGlass,"legacy explicit panel preset retained");
            check(!app::ResolveDiagnosticOverlayMaterial(false,app::MaterialKind::CustomGlass)&&app::ResolveDiagnosticOverlayMaterial(true,app::MaterialKind::CustomGlass).has_value(),"overlay glass only in native-only diagnostic");
            const auto local=std::filesystem::path(L"C:\\fixture");
            check(app::ManualTestSettingsPath(local)==local/L"TouchToysNativeDev"/L"ManualTest"/L"settings.json","manual test settings path separate");
            const auto name=L"Local\\TouchToys.ManualGuard.Test."+std::to_wstring(GetCurrentProcessId());
            const wchar_t* names[]{name.c_str()};
            {app::ManualTestGuard first,second;check(first.Acquire(names)&&!second.Acquire(names),"manual guard refuses existing instance");}
            {app::ManualTestGuard third;check(third.Acquire(names),"manual guard released on scope exit");}
            auto old=app::ParseStartupOptions(oldArgs);
            check(old.overview&&old.indicator&&old.writer&&old.tabletVolume&&!old.conflict&&!old.standalone&&!old.global,"explicit legacy flags preserved");
        }
        {
            using render::SurfaceLifecycle;using render::SurfaceTransition;
            {
                using render::ArkGlassNodeIndex;
                check(ArkGlassNodeIndex(L"TouchToys Native TEST - Ark main")==0u&&ArkGlassNodeIndex(L"TouchToys Native TEST - Ark bubble 127")==128u,"Ark glass exact canonical role titles");
                check(!ArkGlassNodeIndex(L"TouchToys Native TEST - Ark bubble 128")&&!ArkGlassNodeIndex(L"TouchToys Native TEST - Ark bubble 01")&&!ArkGlassNodeIndex(L"TouchToys Native TEST - Ark overlay"),"Ark glass rejects noncanonical or out of bounds role");
                render::ArkGlassNodes nodes(1);
                auto a=reinterpret_cast<HWND>(UINT_PTR(1)),b=reinterpret_cast<HWND>(UINT_PTR(2));
                check(nodes.Add(0,a)&&!nodes.Add(1,a)&&!nodes.Complete()&&!nodes.MarkAttached(0,a),"Ark glass incomplete and duplicate inventory rejected");
                check(nodes.Add(1,b)&&nodes.Complete()&&nodes.MarkAttached(0,a)&&!nodes.MarkAttached(0,a)&&!nodes.MarkAttached(1,a),"Ark glass exact attachment identity");
                check(nodes.MarkDetached(0,a)&&!nodes.MarkDetached(0,a)&&nodes.MarkAttached(0,a)&&!render::ArkGlassNodes(129).Complete(),"Ark glass exact node detach and reattach");
            }
            {
                render::ExternalCaptureReservation scope;
                check(!scope.Begin(10,false,true,false)&&!scope.Begin(10,true,false,false)&&!scope.Begin(10,true,true,true),"external glass refuses nonquiescent capture or other configured glass");
                check(!scope.Begin(0,true,true,false)&&scope.Begin(10,true,true,false)&&scope.Owner()==10,"external glass exact owner reservation");
                check(!scope.Begin(11,true,true,false)&&scope.Held(),"external glass exclusive reservation");
                check(!scope.End(10,false)&&!scope.End(11,true)&&scope.Held(),"external glass revocation or wrong exit cannot release");
            check(!render::TerminalGraphicsQuiescent(true,true,scope),"locally idle terminal graphics still require external capture exit");
            check(scope.End(10,true)&&render::TerminalGraphicsQuiescent(true,true,scope)&&
                !render::TerminalGraphicsQuiescent(false,true,scope)&&!render::TerminalGraphicsQuiescent(true,false,scope),"terminal graphics requires sealed local pools and retired external owner");
            check(scope.Begin(10,true,true,false),"new exact reservation for remaining external capture checks");
                check(scope.End(10,true)&&!scope.Held()&&scope.Begin(11,true,true,false),"external glass exact process exit permits replacement");
                render::ExternalCapturePermit permit,duplicate;
                GUID token{};winrt::check_hresult(CoCreateGuid(&token));
                const DWORD backend=GetCurrentProcessId(),client=backend+1;
                winrt::handle backendAlive{CreateEventW(nullptr,TRUE,FALSE,nullptr)},revoked{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                check(permit.Prepare(token,backend,client)&&!duplicate.Prepare(token,backend,client),"external glass unique exact permit identity");
                auto opened=render::ExternalCapturePermit::Open(token,backend,client);
                check(bool(opened)&&!render::ExternalCapturePermit::Open(token,backend,client+1)&&!render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"external glass permit initially closed and wrong host denied");
                check(permit.Publish()&&render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"external glass permit published only on reservation");
                SetEvent(revoked.get());check(!render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"external glass live checks revoke signal");ResetEvent(revoked.get());
                SetEvent(backendAlive.get());check(!render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"external glass live checks backend exit");ResetEvent(backendAlive.get());
                check(permit.Revoke()&&!render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"external glass retained permit invalidated on revoke");
                render::ExternalCapturePermit dialPermit;
                check(dialPermit.Prepare(token,backend,client,render::GlassPermitKind::Dial)&&dialPermit.Publish(),"Dial scoped glass permit published");
                auto dialOpened=render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Dial);
                check(bool(dialOpened)&&render::ExternalCapturePermit::Live(dialOpened.get(),backendAlive.get(),revoked.get())&&!render::ExternalCapturePermit::Live(opened.get(),backendAlive.get(),revoked.get()),"Dial permit cannot publish Ball capability");
                render::ExternalCapturePermit arkPermit;
                check(arkPermit.Prepare(token,backend,client,render::GlassPermitKind::Ark,2)&&arkPermit.Publish(),"Ark glass count bound permit");
                check(bool(render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Ark,2))&&!render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Ark,1)&&!render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Ark,129),"Ark glass permit rejects wrong node count");
                render::ExternalCapturePermit gamepadPermit;
                check(gamepadPermit.Prepare(token,backend,client,render::GlassPermitKind::Gamepad,2,1,123)&&gamepadPermit.Publish(),"gamepad generation inventory permit");
                check(bool(render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Gamepad,2,1,123))&&!render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Gamepad,2,2,123)&&!render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Gamepad,2,1,124),"gamepad permit rejects stale generation or changed identity");
                check(render::BallGlassPermitName(token,backend,client,render::GlassPermitKind::Gamepad,9,1,123).empty()&&render::BallGlassPermitName(token,backend,client,render::GlassPermitKind::Gamepad,2,0,123).empty(),"gamepad permit enforces visual budget and nonzero generation");
                auto old=render::ExternalCapturePermit::Open(token,backend,client,render::GlassPermitKind::Gamepad,2,1,123);
                check(gamepadPermit.Revoke()&&WaitForSingleObject(old.get(),0)==WAIT_TIMEOUT&&gamepadPermit.Prepare(token,backend,client,render::GlassPermitKind::Gamepad,2,2,124)&&gamepadPermit.Publish(),"gamepad old permit revoked before new generation");
            }
            {
                const auto name=std::wstring(L"Local\\TouchToys.Atrium.CaptureOwner.Test.")+std::to_wstring(GetCurrentProcessId());
                auto owner=render::CaptureOwnership::TryAcquire(name.c_str());
                check(bool(owner)&&!render::CaptureOwnership::TryAcquire(name.c_str()),"capture ownership rejects duplicate pool");
                auto retained=owner;owner.reset();
                check(!render::CaptureOwnership::TryAcquire(name.c_str()),"capture callback retains exclusive claim");
                retained.reset();
                auto replacement=render::CaptureOwnership::TryAcquire(name.c_str());
                check(bool(replacement),"capture ownership can transfer after last reference releases");
                replacement.reset();
                const auto blockedName=name+L".different-type";
                winrt::handle mutex{CreateMutexW(nullptr,FALSE,blockedName.c_str())};
                check(bool(mutex)&&!render::CaptureOwnership::TryAcquire(blockedName.c_str()),"capture ownership fails closed on incompatible object");
                mutex.close();
                check(!render::CaptureOwnership::TryAcquire(nullptr)&&!render::CaptureOwnership::TryAcquire(L""),"capture ownership rejects empty name");
                app::AsyncDrain drain;
                check(drain.IdleConfirmed(),"capture drain starts idle");
                auto guarded=render::CaptureOwnership::TryAcquire(name.c_str());
                {
                    auto callback=app::TrackedCallback(drain,[guarded](){});
                    guarded.reset();
                    auto retainedCallback=callback;
                    check(!drain.IdleConfirmed()&&!render::CaptureOwnership::TryAcquire(name.c_str()),"capture retained delegate blocks release proof and ownership transfer");
                    retainedCallback();
                }
                check(drain.IdleConfirmed()&&bool(render::CaptureOwnership::TryAcquire(name.c_str())),"capture delegate destruction confirms idle ownership transfer");
                drain.Close(100);
                check(drain.Status()==app::DrainStatus::Drained&&drain.ReleaseEvent()&&drain.IdleConfirmed(),"capture terminal event release preserves idle proof");
            }
            render::OverlayBitmap overlay;
            const std::array<uint8_t,8> pixels{0,0,0,0,32,64,128,128};
            check(overlay.Empty()&&overlay.Assign(2,1,pixels.data(),pixels.size())&&overlay.Width()==2&&overlay.Height()==1&&overlay.Bytes()==8,"original overlay premultiplied bitmap accepted");
            auto invalid=pixels;invalid[0]=1;
            check(!overlay.Assign(2,1,invalid.data(),invalid.size())&&overlay.Bytes()==8,"original overlay rejects nonpremultiplied pixels without replacing frame");
            check(!overlay.Assign(2,1,pixels.data(),7)&&!overlay.Assign(2,1,nullptr,8),"original overlay rejects truncated or null buffer");
            check(!render::OverlayBitmap::ValidSize(4096,4096,67108864)&&!render::OverlayBitmap::ValidSize(-1,1,4)&&render::OverlayBitmap::ValidSize(2048,2048,16777216),"original overlay bounded snapshot memory");
            check(overlay.Assign(80,80,nullptr,0)&&overlay.Transparent()&&!overlay.Empty()&&overlay.Width()==80&&overlay.Bytes()==0,"original transparent frame needs no pixel buffer");
            check(!overlay.Assign(80,80,nullptr,1)&&!overlay.Assign(4096,4096,nullptr,0)&&overlay.Width()==80,"transparent frame bounds and null contract");
            std::array<uint8_t,8> transparent{};
            check(overlay.Assign(2,1,transparent.data(),transparent.size())&&overlay.Transparent()&&overlay.Bytes()==0,"all transparent bitmap canonicalized");
            check(overlay.Assign(2,1,pixels.data(),pixels.size())&&!overlay.Transparent()&&overlay.Bytes()==8,"foreground restored after transparent frame");
            check(overlay.Assign(2,1,pixels.data(),pixels.size())&&overlay.Bytes()==8,"identical foreground accepted without replacement");
            overlay.Clear();check(overlay.Empty()&&overlay.Width()==0&&overlay.Bytes()==0,"original overlay snapshot release");
            render::OriginalGlassShape shape{16,20,76,80,30,.5f};
            check(shape.Valid(100,100),"original glass explicit body geometry");
            auto p=shape.Params(render::ResolveGlassStyle(render::GlassMaterial::Liquid),100,100,144);
            check(p.shapeL==16&&p.shapeT==20&&p.shapeR==76&&p.shapeB==80&&p.radius==30&&p.inset==0&&p.fade==.5f,"original glass uses physical body and opacity independent of canvas");
            using render::OriginalGamepadKind;
            render::OriginalGamepadShape rounded{{2,2,158,46,8,.6f},OriginalGamepadKind::Rounded,2};
            auto roundedParams=rounded.Params(render::ResolveGlassStyle(render::GlassMaterial::Liquid),160,48,96);
            check(rounded.Valid(160,48)&&roundedParams.pad1==2&&roundedParams.radius==8&&std::abs(roundedParams.fade-.4f)<.0001f&&roundedParams.shadow==0,"original gamepad rounded selector geometry");
            check(rounded.Contains(80,24)&&!rounded.Contains(2,2)&&rounded.Contains(10,2),"original gamepad rounded tip membership");
            render::OriginalGamepadShape ellipse{{2,2,98,58,0,1},OriginalGamepadKind::Ellipse,2};
            check(ellipse.Valid(100,60)&&ellipse.Params(render::GlassStyle{},100,60,96).pad1==3&&ellipse.Contains(98,30)&&!ellipse.Contains(98,58),"original gamepad ellipse not a rounded square");
            render::OriginalGamepadShape cross{{2,2,118,118,12,1},OriginalGamepadKind::DPad,2};
            auto cp=cross.Params(render::GlassStyle{},120,120,96);
            check(cross.Valid(120,120)&&cp.pad1==4&&cp.parts[0][0]==20&&cp.parts[0][1]==20&&cp.parts[0][2]==12&&cp.parts[0][3]==12,"original gamepad cross geometry and quadratic tip cuts");
            check(cross.Contains(60,2)&&cross.Contains(118,60)&&cross.Contains(60,60)&&!cross.Contains(118,118)&&!cross.Contains(81,81),"original gamepad cross four transparent corners");
            check(cross.Contains(80,80)&&cross.Contains(80,81)&&!cross.Contains(81,81),"original gamepad sharp concave junction");
            check(!cross.Contains(80,2)&&cross.Contains(77,5)&&cross.Contains(68,2),"original gamepad quadratic rounded tip membership");
            auto badCross=cross;badCross.body.bottom=100;check(!badCross.Valid(120,120),"original gamepad refuses non-square D-pad");
            check(sizeof(render::OriginalGamepadShape)==32,"original gamepad native geometry ABI");
            cross.body.radius=58;auto cuts=cross.CrossGeometry();
            check(cross.Valid(120,120)&&std::abs(cuts.verticalCut-17.1f)<.01f,"original gamepad cross cut clamped to edge length");
            cross.inset=std::numeric_limits<float>::quiet_NaN();check(!cross.Valid(120,120),"original gamepad nonfinite inset refused");
            cross.inset=2;cross.kind=static_cast<OriginalGamepadKind>(99);check(!cross.Valid(120,120),"original gamepad invalid kind refused");
            render::OriginalWheelShape wheelShape{120,120,1,1,.8f};
            check(wheelShape.Valid(240,240),"original wheel full canvas geometry");
            auto wp=wheelShape.Params(render::ResolveGlassStyle(render::GlassMaterial::Liquid),240,240,96);
            check(wp.pad1==1&&wp.parts[0][2]==50&&wp.parts[0][3]==108&&wp.shapeL==12&&wp.shapeR==228&&wp.shadow==0,"original wheel radii and gutter shader");
            wheelShape.progress=.5f;wp=wheelShape.Params(render::ResolveGlassStyle(render::GlassMaterial::Liquid),240,240,96);
            check(std::abs(wp.parts[0][3]-87.48f)<.01f&&wp.fade>.5f,"original wheel expansion and fade");
            check(!wheelShape.Valid(150,150),"original wheel refuses clipped canvas");
            wheelShape.progress=1.1f;check(!wheelShape.Valid(240,240),"original wheel refuses invalid progress");
            auto badShape=shape;badShape.right=101;
            check(!badShape.Valid(100,100),"original glass rejects canvas overflow");
            badShape=shape;badShape.radius=31;
            check(!badShape.Valid(100,100),"original glass rejects invalid radius");
            badShape=shape;badShape.opacity=std::numeric_limits<float>::quiet_NaN();
            check(!badShape.Valid(100,100),"original glass rejects nonfinite opacity");
            unsigned long restored{};
            auto write=[&](unsigned long value){restored=value;return true;};
            auto read=[&](unsigned long& value){value=restored;return true;};
            check(render::RestoreAffinity(1,write,read),"affinity restored and read back");
            check(!render::RestoreAffinity(1,[](auto){return false;},read),"affinity write failure rejected");
            check(!render::RestoreAffinity(1,write,[](auto&){return false;}),"affinity read failure rejected");
            check(!render::RestoreAffinity(1,write,[](auto& value){value=0;return true;}),"affinity readback mismatch rejected");
            check(SurfaceLifecycle(false,false,false)==SurfaceTransition::Idle&&SurfaceLifecycle(false,true,true)==SurfaceTransition::Release,"hidden or minimized surface releases resources");
            check(SurfaceLifecycle(true,false,true)==SurfaceTransition::Create&&SurfaceLifecycle(true,true,true)==SurfaceTransition::Render,"visible surface allocates lazily and reuses while shown");
            check(SurfaceLifecycle(true,false,false)==SurfaceTransition::Fail&&SurfaceLifecycle(true,true,false)==SurfaceTransition::Fail,"visible invalid monitor or affinity fails closed");
        }
        {
            input::ForegroundSnapshot own{reinterpret_cast<HWND>(1),GetCurrentProcessId(),{}};
            input::ForegroundSnapshot missing{};
            check(!own.External()&&!missing.External(),"foreground snapshot rejects own or missing target");
            check(input::SameForeground(reinterpret_cast<HWND>(1),3,reinterpret_cast<HWND>(1),3)&&!input::SameForeground(reinterpret_cast<HWND>(1),3,reinterpret_cast<HWND>(1),4),"foreground identity includes PID");
            input::ForegroundMailbox mailbox;
            auto first=std::make_shared<const input::ForegroundSnapshot>(input::ForegroundSnapshot{reinterpret_cast<HWND>(2),42,{L"first.exe"}});
            auto second=std::make_shared<const input::ForegroundSnapshot>(input::ForegroundSnapshot{reinterpret_cast<HWND>(3),43,{L"second.exe"}});
            check(!mailbox.Take(),"foreground mailbox initially empty");
            mailbox.Publish(first);mailbox.Publish(second);
            check(mailbox.Take()==second&&!mailbox.Take()&&first->identities.front()==L"first.exe","foreground latest-only immutable handoff");
            mailbox.Publish(first);check(mailbox.Take()==first,"foreground mailbox can publish after drain");
        }
        {
            using namespace input;
            GameInputSource unusedSource;unusedSource.Stop();unusedSource.Stop();
            check(unusedSource.ShutdownConfirmed(),"unused GameInput source stops idempotently without loading runtime");
            PhysicalObserver unusedPhysical;
            check(unusedPhysical.StopConfirmed()&&unusedPhysical.StopConfirmed(),"unused physical hook stops idempotently without registration");
            GameInputGamepadState g{};g.buttons=GameInputGamepadA|GameInputGamepadMenu|GameInputGamepadLeftShoulder|GameInputGamepadDPadDown;
            g.leftTrigger=1;g.rightTrigger=.5f;g.leftThumbstickX=-1;g.rightThumbstickY=1;
            auto translated=TranslateGameInput(g);
            check(translated.wButtons==(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_DPAD_DOWN)&&translated.bLeftTrigger==255&&translated.bRightTrigger==128&&translated.sThumbLX==-32767&&translated.sThumbRY==32767,"GameInput explicit bit and axis mapping");
            // Compare actual queue admission on an identical synthetic stream.
            XINPUT_GAMEPAD jitter{};std::optional<XINPUT_GAMEPAD> fullLast,recordLast;
            unsigned fullEvents=0,recordEvents=0;
            for(int i=0;i<1000;++i){
                jitter.sThumbLX=SHORT(i);jitter.bLeftTrigger=BYTE(i%20);
                if(GameInputSampleChanged(fullLast,jitter,GameInputDelivery::Full)){++fullEvents;fullLast=jitter;}
                if(GameInputSampleChanged(recordLast,jitter,GameInputDelivery::Recording)){++recordEvents;recordLast=jitter;}
            }
            check(fullEvents==1000&&recordEvents==1,"GameInput recording filters 999 irrelevant analog samples");
            auto recordPress=jitter;recordPress.wButtons=XINPUT_GAMEPAD_A;
            check(GameInputSampleChanged(recordLast,recordPress,GameInputDelivery::Recording),"GameInput recording preserves physical press");
            check(GameInputSampleChanged(recordPress,jitter,GameInputDelivery::Recording),"GameInput recording preserves release");
            auto trigger=jitter;trigger.bLeftTrigger=255;
            check(GameInputSampleChanged(jitter,trigger,GameInputDelivery::Recording),"GameInput recording preserves trigger threshold");
            auto nonneutral=jitter;nonneutral.sThumbLX=20000;
            check(GameInputSampleChanged(jitter,nonneutral,GameInputDelivery::Recording)&&GameInputSampleChanged(nonneutral,jitter,GameInputDelivery::Recording),"GameInput recording preserves neutral transitions");
            check(!GameInputSampleChanged(jitter,jitter,GameInputDelivery::Full)&&GameInputSampleChanged(std::nullopt,jitter,GameInputDelivery::Recording),"GameInput first sample and full duplicate behavior");
            ControllerWakeDelivery controllerWake;
            unsigned wakeAttempts=0;
            auto notifyController=[&]{++wakeAttempts;return true;};
            check(controllerWake.Signal(notifyController)&&controllerWake.Signal(notifyController)&&wakeAttempts==1&&!controllerWake.Confirmed(),"GameInput pending wake coalesces");
            controllerWake.Clear();
            check(controllerWake.Confirmed()&&controllerWake.Signal(notifyController)&&wakeAttempts==2,"GameInput drained wake can continue");
            controllerWake.Clear();
            check(!controllerWake.Signal([&]{++wakeAttempts;return false;}),"GameInput continuation post failure reported");
            controllerWake.Clear();
            check(!controllerWake.Confirmed()&&!controllerWake.Signal(notifyController)&&wakeAttempts==3,"GameInput wake failure remains sticky after retirement");
            ControllerEventQueue events;
            check(events.Push({0,XboxSample::From(translated),10})&&events.Push({0,{},11}),"GameInput preserves press and disconnect order");
            auto e=events.Pop();auto disconnect=events.Pop();
            check(e&&e->sample.connected&&e->time==10&&disconnect&&!disconnect->sample.connected&&!events.Pop(),"GameInput event delivery");
            for(size_t i=0;i<256;++i)events.Push({0,{},i});
            check(!events.Push({0,{},257})&&events.Failed()&&!events.Pop(),"GameInput overflow fails closed");
            constexpr std::wstring_view standaloneArgs[]={L"--standalone-native"};
            constexpr std::wstring_view compatArgs[]={L"--standalone-native",L"--native-xinput"};
            constexpr std::wstring_view conflictArgs[]={L"--native-gameinput",L"--native-xinput"};
            auto normal=app::ParseStartupOptions(standaloneArgs);auto compat=app::ParseStartupOptions(compatArgs);
            check(normal.gameInput&&!normal.xinputCompatibility&&compat.xinputCompatibility&&!compat.gameInput&&app::ParseStartupOptions(conflictArgs).conflict,"GameInput standalone default and explicit XInput compatibility");
            XboxBinding hold{};hold.mask=XINPUT_GAMEPAD_A;hold.trigger=XboxTrigger::LongPress;hold.holdMs=600;hold.action.enabled=true;hold.action.command=L"Desktop";
            std::vector<XboxBinding> bindings{hold};XboxPoller poller;
            unsigned fired=0;auto emit=[&](size_t,XboxEvent event){if(event.kind==XboxEventKind::Invoke)++fired;};
            auto revoke=[](size_t){};
            XINPUT_GAMEPAD neutral{},pressed{};pressed.wButtons=XINPUT_GAMEPAD_A;
            poller.Feed(0,XboxSample::From(neutral),bindings,true,false,100,emit,revoke);
            check(!poller.NextDeadline(bindings),"no controller deadline when neutral");
            poller.Feed(0,XboxSample::From(pressed),bindings,true,false,200,emit,revoke);
            check(poller.NextDeadline(bindings)==800&&fired==0,"long press exact deadline");
            poller.Feed(0,XboxSample::From(pressed),bindings,true,false,800,emit,revoke);
            check(fired==1&&!poller.NextDeadline(bindings),"long press fires once and timer stops");
            poller.Feed(0,{},bindings,true,false,900,emit,revoke);
            check(!poller.NextDeadline(bindings),"disconnect clears deadlines");
        }
        {
            using namespace input;
            EventPanelGamepad navigation;
            XINPUT_GAMEPAD neutral{},up{},a{},b{},right{};
            up.wButtons=XINPUT_GAMEPAD_DPAD_UP;a.wButtons=XINPUT_GAMEPAD_A;b.wButtons=XINPUT_GAMEPAD_B;right.sThumbLX=18000;
            check(navigation.Feed(0,a,1)==Nav::None&&!navigation.NextDeadline(),"event panel requires neutral after focus");
            check(navigation.Feed(0,neutral,10)==Nav::None&&navigation.Feed(0,up,20)==Nav::Up&&navigation.NextDeadline()==470,"event panel immediate direction then 450ms deadline");
            check(navigation.Feed(0,up,469)==Nav::None&&navigation.Feed(0,up,470)==Nav::Up&&navigation.NextDeadline()==595,"event panel repeat deadline");
            check(navigation.Feed(0,neutral,480)==Nav::None&&!navigation.NextDeadline(),"event panel release cancels timer");
            check(navigation.Feed(0,a,490)==Nav::Choose&&navigation.Feed(0,a,491)==Nav::None,"event panel choose rising edge");
            check(navigation.Feed(0,b,500)==Nav::Close,"event panel close rising edge");
            check(navigation.Feed(0,right,600)==Nav::Right&&navigation.NextDeadline()==1050,"event panel thumbstick direction");
            check(navigation.Feed(0,std::nullopt,601)==Nav::None&&!navigation.NextDeadline(),"event panel disconnect cancels timer");
            navigation.Feed(1,neutral,700);navigation.Feed(1,up,701);navigation.Reset();
            check(!navigation.NextDeadline()&&navigation.Feed(1,up,800)==Nav::None,"event panel reset blocks held input after context change");
        }
        {
            using input::RelayHeartbeatInterval;
            input::RelayHeartbeatClock clock;
            check(!clock.Handle()&&!clock.Interval(),"relay timer initially inactive");
            check(clock.Start(250)&&clock.Handle()&&clock.Interval()==250,"relay kernel timer idle start");
            check(clock.SetInterval(25)&&clock.Interval()==25&&clock.SetInterval(25),"relay kernel timer active cadence");
            check(WaitForSingleObject(clock.Handle(),1000)==WAIT_OBJECT_0,"relay kernel timer signals owner");
            check(clock.SetInterval(250)&&clock.Interval()==250,"relay kernel timer returns idle");
            clock.Stop();check(!clock.Handle()&&!clock.Interval(),"relay timer stops without worker");
            check(RelayHeartbeatInterval(0,0,false,false,false)==250,"relay idle heartbeat reduced to safety watchdog");
            check(RelayHeartbeatInterval(1,0,false,false,false)==25&&RelayHeartbeatInterval(0,1,false,false,false)==25,"active physical or injected contacts retain cadence");
            check(RelayHeartbeatInterval(0,0,true,false,false)==25&&RelayHeartbeatInterval(0,0,false,true,false)==25&&RelayHeartbeatInterval(0,0,false,false,true)==25,"pending gestures indicator and shell restore retain cadence");
            input::MultiTapSequence taps;
            check(!taps.Pending()&&!taps.Feed({2,input::MultiGesture::Tap,0,0},100,2)&&taps.Pending(),"deferred tap keeps heartbeat alive");
            check(!taps.Flush(499)&&taps.Pending()&&taps.Flush(500).has_value()&&!taps.Pending(),"completed tap permits idle cadence");
        }
        {
            ui::OverlayTickRegistry<int,2> registry;int a=1,b=2,c=3;
            check(registry.Count()==0&&!registry.Add(nullptr),"empty overlay registry");
            check(registry.Add(&a)&&registry.Add(&a)&&registry.Count()==1,"overlay register idempotent");
            check(registry.Add(&b)&&!registry.Add(&c)&&registry.Count()==2,"overlay registry capacity");
            const auto snapshot=registry.Read();
            registry.Remove(&a);check(registry.Add(&a)&&!registry.Current(0,snapshot[0])&&registry.Current(1,snapshot[1]),"overlay re-registration invalidates stale callbacks");
            registry.Remove(&b);registry.Remove(&b);registry.Remove(&a);
            check(!registry.Count(),"last overlay unregister clears shared clock demand");
        }
        {
            using namespace ui;
            check(OverlayTickDue(100,0,false)==0&&OverlayWakeDue(350,0,0)==350,"idle overlay retains only 250ms security watchdog");
            check(OverlayTickDue(100,0,true)==125&&OverlayWakeDue(350,125,0)==125,"moving overlay demands 25ms tick");
            check(OverlayTickDue(110,125,true)==125&&OverlayTickDue(110,125,false)==0,"input cannot postpone tick, idle clears deadline");
            check(OverlayWakeDue(350,0,130)==130&&OverlayWakeDue(350,125,130)==125,"mouse restoration independently schedules earlier wake");
            check(OverlayWakeDue(350,90,0)==90,"overdue tick delivered without delay");
            check(OverlayExactTickDue(120,150)==120&&OverlayExactTickDue(0,150)==150&&!OverlayExactTickDue(120,std::nullopt),"exact deadlines preserve earlier wake and clear idle");
            check(OverlayOpacityDeadline(1000,900,2000,false,.75,.75,.4)==2900,"pad opacity sleeps until fade threshold");
            check(OverlayOpacityDeadline(2900,900,2000,false,.75,.75,.4)==2925,"pad fades only when needed");
            check(!OverlayOpacityDeadline(3500,900,2000,false,.4,.75,.4)&&!OverlayOpacityDeadline(3500,900,2000,true,.75,.75,.4),"settled pad opacity no animation deadline");
        }
        // Private isolated copy only: never read or modify the user's actual settings.
        wchar_t tempPath[MAX_PATH+1]{},tempName[MAX_PATH+1]{};
        if(!GetTempPathW(MAX_PATH,tempPath)||!GetTempFileNameW(tempPath,L"TTW",0,tempName))throw std::runtime_error("test temp file");
        struct TempCleanup{const wchar_t* name;~TempCleanup(){DeleteFileW(name);}} cleanup{tempName};
        std::filesystem::copy_file(argv[1],tempName,std::filesystem::copy_options::overwrite_existing);
        app::SettingsWriteStore writer(tempName);using WriteResult=app::SettingsWriteStore::Result;
        auto original=writer.Snapshot();
        check(writer.Apply(original,R"({"Version":2,"Operation":"BallPosition","X":-555,"Y":321})")==WriteResult::Applied,"atomic typed patch");
        auto edited=writer.Snapshot();auto editedConfig=app::ReadMaterialConfig(tempName);
        check(editedConfig.ball.position&&editedConfig.ball.position->x==-555&&editedConfig.ball.position->y==321,"persisted ball geometry roundtrip");
        auto oldRoot=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(original));
        auto newRoot=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(edited));
        oldRoot.Remove(L"BallX");oldRoot.Remove(L"BallY");newRoot.Remove(L"BallX");newRoot.Remove(L"BallY");
        check(oldRoot.Stringify()==newRoot.Stringify(),"unrelated settings preserved");
        check(writer.Apply(original,R"({"Version":2,"Operation":"BallEnabled","Enabled":false})")==WriteResult::Stale,"stale snapshot rejected");
        check(writer.Apply(edited,R"({"Version":2,"Operation":"BallPosition","X":1.2,"Y":2})")==WriteResult::Invalid,"invalid position rejected");
        check(writer.Apply(edited,R"({"Version":1,"Operation":"BallEnabled","Enabled":false})")==WriteResult::Invalid,"unknown version rejected");
        check(writer.Apply(edited,R"({"Version":2,"Operation":"ArbitraryField","Path":"x"})")==WriteResult::Invalid,"unsupported operation rejected");
        check(writer.Snapshot()==edited,"invalid/stale requests leave file unchanged");
        check(writer.Apply(edited,R"({"Version":2,"Operation":"BallEnabled","Enabled":false})")==WriteResult::Applied&&!app::ReadMaterialConfig(tempName).ball.enabled,"enabled patch roundtrip");
        {
            using namespace ipc;
            auto lockPath=std::filesystem::path(tempName);lockPath+=L".writer.lock";
            struct LockCleanup {std::filesystem::path path;~LockCleanup(){DeleteFileW(path.c_str());}} lockCleanup{lockPath};
            unsigned notices=0;
            std::atomic_uint notifications{};
            SettingsServer server(tempName,[&]{++notifications;},L".test."+std::to_wstring(GetCurrentProcessId()));
            auto exchange=[&](SettingsFrame request,std::string body){
                winrt::handle pipe;
                for(int i=0;i<100&&!pipe;++i){
                    auto h=CreateFileW(server.Name().c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
                    if(h!=INVALID_HANDLE_VALUE)pipe.attach(h);else Sleep(10);
                }
                if(!pipe)throw std::runtime_error("test pipe unavailable");
                auto transfer=[&](void* buffer,DWORD remaining,bool write){
                    auto* data=static_cast<BYTE*>(buffer);
                    while(remaining){DWORD n{};BOOL ok=write?WriteFile(pipe.get(),data,remaining,&n,nullptr):ReadFile(pipe.get(),data,remaining,&n,nullptr);
                        if(!ok||!n)throw std::runtime_error("test pipe I/O");data+=n;remaining-=n;}
                };
                request.length=uint32_t(body.size());
                transfer(&request,10,true);transfer(reinterpret_cast<BYTE*>(&request)+10,sizeof(request)-10,true);
                if(!body.empty())transfer(body.data(),request.length,true);
                SettingsFrame reply{};transfer(&reply,sizeof(reply),false);
                if(reply.magic!=SettingsMagic||reply.length>SettingsMax)throw std::runtime_error("test invalid reply");
                std::string bytes(reply.length,'\0');if(!bytes.empty())transfer(bytes.data(),reply.length,false);
                BYTE ack=1;transfer(&ack,1,true);
                return std::pair{reply,bytes};
            };
            SettingsFrame read{};read.code=uint32_t(SettingsOp::Read);
            auto [first,document]=exchange(read,{});
            check(first.code==uint32_t(SettingsStatus::Ok)&&!document.empty(),"V2 pipe read snapshot");
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(document));
            root.SetNamedValue(L"BallEnabled",winrt::Windows::Data::Json::JsonValue::CreateBooleanValue(true));
            SettingsFrame write{};write.code=uint32_t(SettingsOp::Write);write.revision=first.revision;
            auto [saved,empty]=exchange(write,winrt::to_string(root.Stringify()));
            check(saved.code==uint32_t(SettingsStatus::Ok)&&!SameRevision(saved.revision,first.revision)&&empty.empty()&&app::ReadMaterialConfig(tempName).ball.enabled,"V2 pipe write and revision");
            auto [stale,ignored]=exchange(write,winrt::to_string(root.Stringify()));
            check(stale.code==uint32_t(SettingsStatus::Stale)&&SameRevision(stale.revision,saved.revision),"V2 pipe stale write");
            write.revision=saved.revision;
            check(exchange(write,"[]").first.code==uint32_t(SettingsStatus::Invalid),"V2 invalid document");
            check(server.LocalPatch(R"({"Version":2,"Operation":"BallPosition","X":12,"Y":34})"),"V2 local patch single writer");
            check(exchange(write,winrt::to_string(root.Stringify())).first.code==uint32_t(SettingsStatus::Stale),"V2 local mutation invalidates client revision");
            check(server.LocalPatch(R"({"Version":2,"Operation":"PadGeometry","X":-15,"Y":30,"Width":400,"Height":300})")&&
                server.LocalPatch(R"({"Version":2,"Operation":"PadEnabled","Enabled":false})")&&
                server.LocalPatch(R"({"Version":2,"Operation":"GamepadEnabled","Enabled":false})"),"overlay typed patches");
            auto overlay=app::ReadMaterialConfig(tempName);
            check(overlay.touchpad.position&&overlay.touchpad.position->x==-15&&overlay.touchpad.position->y==30&&
                overlay.touchpad.width==400&&overlay.touchpad.height==300&&!overlay.touchpad.enabled&&!overlay.gamepad.enabled,"overlay typed patch roundtrip");
            check(!server.LocalPatch(R"({"Version":2,"Operation":"PadGeometry","X":0,"Y":0,"Width":1,"Height":300})"),"overlay invalid bounds rejected");
            check(server.LocalPatch(R"({"Version":2,"Operation":"ArkPosition","Target":"","X":-120,"Y":70})")&&
                  server.LocalPatch(R"({"Version":2,"Operation":"ArkEnabled","Target":"C:\\Apps\\Editor.exe","Enabled":true})")&&
                  server.LocalPatch(R"({"Version":2,"Operation":"ArkPinned","Target":"","Pinned":true})")&&
                  server.LocalPatch(R"({"Version":2,"Operation":"ArkBubble","Target":"","Index":0,"Pinned":false,"OffsetX":-45,"OffsetY":20,"FixedX":31,"FixedY":40})"),"Ark profile scoped patches");
            auto ark=app::ReadMaterialConfig(tempName);
            check(ark.arkProfiles[0].position&&ark.arkProfiles[0].position->x==-120&&ark.arkProfiles[0].allPinned&&
                !ark.arkProfiles[0].bubbles[0].pinned&&ark.arkProfiles[0].bubbles[0].fixed&&ark.arkProfiles[0].bubbles[0].fixed->x==31&&ark.arkProfiles[1].enabled,"Ark patches roundtrip");
            check(!server.LocalPatch(R"({"Version":2,"Operation":"ArkPosition","Target":"Unknown","X":1,"Y":2})"),"Ark unknown target rejected");
            check(server.LocalPatch(R"({"Version":2,"Operation":"DialPosition","Target":"C:\\Apps\\Editor.exe","X":-320,"Y":180})"),"Dial scoped patch");
            auto dial=app::ReadMaterialConfig(tempName);
            check(dial.dialApps[0].options.position&&dial.dialApps[0].options.position->x==-320,"Dial app geometry roundtrip");
            check(server.LocalPatch(R"({"Version":2,"Operation":"StickPosition","Right":false,"X":25,"Y":35})")&&
                server.LocalPatch(R"({"Version":2,"Operation":"StickEnabled","Right":true,"Enabled":true})"),"stick legacy migration and geometry patch");
            auto sticks=app::ReadMaterialConfig(tempName);
            check(sticks.mouseSticks[0].position&&sticks.mouseSticks[0].position->x==25&&sticks.mouseSticks[1].enabled,"stick patch roundtrip");
            check(server.LocalPatch(R"({"Version":2,"Operation":"GamepadGeometry","Layout":1,"Target":"C:\\Apps\\Editor.exe","Index":0,"Kind":"Control","X":20,"Y":30,"Width":110,"Height":110,"WorkLeft":0,"WorkTop":0,"WorkWidth":1920,"WorkHeight":1080})"),"active control geometry patch");
            check(server.LocalPatch(R"({"Version":2,"Operation":"GamepadLayout","Layout":0,"Target":""})"),"layout selection mirrors active Controls");
            check(server.LocalPatch(R"({"Version":2,"Operation":"GamepadGeometry","Layout":0,"Target":"","Index":0,"Kind":"Shield","X":44,"Y":55,"Width":500,"Height":300,"WorkLeft":0,"WorkTop":0,"WorkWidth":0,"WorkHeight":0})"),"legacy shield geometry patch");
            auto gp=app::ReadMaterialConfig(tempName).gamepad;
            check(gp.active==0&&gp.layouts[0].controls[0].width==180&&gp.layouts[1].controls[0].width==110&&gp.layouts[1].controls[0].position->x==20&&gp.layouts[0].shields[0].position->x==44,"layout and geometry compatibility");
            check(!server.LocalPatch(R"({"Version":2,"Operation":"GamepadLayout","Layout":1,"Target":"Wrong"})"),"layout mismatched target rejected");
            {
                auto [batchRevision,batchDoc]=exchange(read,{});
                const std::string control=R"({"Version":2,"Operation":"GamepadGeometry","Layout":0,"Target":"","Index":0,"Kind":"Control","X":30,"Y":40,"Width":180,"Height":180,"WorkLeft":0,"WorkTop":0,"WorkWidth":1920,"WorkHeight":1080})";
                const std::string shield=R"({"Version":2,"Operation":"GamepadGeometry","Layout":0,"Target":"","Index":0,"Kind":"Shield","X":50,"Y":60,"Width":500,"Height":300,"WorkLeft":0,"WorkTop":0,"WorkWidth":0,"WorkHeight":0})";
                app::GamepadEditDraft session;
                check(!session.Begin(GUID{},1,0)&&!session.Begin(batchRevision.revision,0,0)&&
                    !session.Begin(batchRevision.revision,1,128),"gamepad draft rejects invalid identity");
                check(session.Begin(batchRevision.revision,1,0)&&!session.Begin(batchRevision.revision,1,0),"gamepad draft single owner scope");
                check(session.Stage(control,1)&&session.Stage(shield,1),"gamepad draft stages distinct nodes");
                auto updatedControl=control;updatedControl.replace(updatedControl.find("\"X\":30"),6,"\"X\":31");
                check(session.Stage(updatedControl,1),"gamepad draft coalesces repeated node");
                check(!session.Take(1,false)&&session.Active(),"gamepad draft refuses unconfirmed release");
                auto frozen=session.Take(1,true);
                check(frozen&&frozen->patches.size()==2&&frozen->epoch==1&&SameRevision(frozen->revision,batchRevision.revision)&&
                    std::find(frozen->patches.begin(),frozen->patches.end(),updatedControl)!=frozen->patches.end()&&!session.Active(),
                    "gamepad draft freezes latest geometry once");
                check(!session.Take(1,true)&&!session.Stage(control,1),"gamepad draft cannot replay after commit");
                check(session.Begin(batchRevision.revision,2,0)&&!session.Stage(control,3)&&!session.Take(2,true),"gamepad draft faults on stale epoch");
                session.Cancel();
                check(session.Begin(batchRevision.revision,2,0)&&!session.Stage("{}",2)&&!session.Take(2,true),"gamepad draft faults on malformed node");
                session.Cancel();
                check(session.Begin(batchRevision.revision,2,0)&&session.Stage(control,2),"gamepad draft restart");
                session.Cancel();
                check(!session.Active()&&!session.Take(2,true),"gamepad draft cancellation discards edits");
                app::GamepadEditSession ownerScope;
                check(!ownerScope.Begin(0,batchRevision.revision,1,0)&&
                    !ownerScope.Begin(GetCurrentProcessId(),batchRevision.revision,1,0)&&
                    !ownerScope.Matches(GetCurrentProcessId(),batchRevision.revision)&&!ownerScope.Live(),
                    "gamepad editor rejects absent or self peer");
                auto draft=app::ApplyGamepadEditBatch(batchDoc,{control,shield});
                check(draft.has_value()&&*draft!=batchDoc,"gamepad draft stages two geometry changes");
                check(!app::ApplyGamepadEditBatch(batchDoc,{control,control}),"gamepad draft duplicate node refused");
                check(!app::ApplyGamepadEditBatch(batchDoc,{control,"{}"}),"gamepad draft invalid second patch refuses whole batch");
                check(app::ApplyGamepadEditBatch(batchDoc,{})==batchDoc,"gamepad empty draft unchanged");
                check(exchange(read,{}).second==batchDoc,"gamepad draft never writes live document");
                const auto draftEpoch=server.Epoch();const auto draftNotices=notifications.load();
                check(server.CommitGamepadGeometry(batchRevision.revision,{control,"{}"})==SettingsStatus::Invalid&&
                    server.Epoch()==draftEpoch&&exchange(read,{}).second==batchDoc,"invalid gamepad batch leaves disk and epoch untouched");
                check(server.CommitGamepadGeometry(batchRevision.revision,{})==SettingsStatus::Ok&&server.Epoch()==draftEpoch,"empty gamepad commit no epoch change");
                check(server.CommitGamepadGeometry(batchRevision.revision,{control,shield})==SettingsStatus::Ok&&
                    server.Epoch()!=draftEpoch,"gamepad geometry atomic commit advances epoch");
                auto [committed,committedDoc]=exchange(read,{});
                check(draft&&committedDoc==*draft&&!SameRevision(committed.revision,batchRevision.revision),"gamepad committed draft and revision readback");
                check(server.CommitGamepadGeometry(batchRevision.revision,{control})==SettingsStatus::Stale&&
                    exchange(read,{}).second==committedDoc,"stale gamepad edit refuses overwrite");
                check(notifications.load()==draftNotices+1,"gamepad only committed changed draft notifies");
            }
            const auto epoch=server.Epoch();
            check(server.QueueLocalPatch(R"({"Version":2,"Operation":"BallPosition","X":123,"Y":456})",epoch),"async local edit queued");
            auto [ordered,orderedBody]=exchange(read,{});
            auto orderedRoot=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(orderedBody));
            check(orderedRoot.GetNamedNumber(L"BallX")==123&&orderedRoot.GetNamedNumber(L"BallY")==456,"IPC read drains earlier local edits");
            write.revision=ordered.revision;
            orderedRoot.SetNamedValue(L"BallEnabled",winrt::Windows::Data::Json::JsonValue::CreateBooleanValue(false));
            auto [remote,remoteBody]=exchange(write,winrt::to_string(orderedRoot.Stringify()));
            check(remote.code==uint32_t(SettingsStatus::Ok)&&server.Epoch()!=epoch,"remote commit advances overlay epoch");
            check(!server.QueueLocalPatch(R"({"Version":2,"Operation":"BallEnabled","Enabled":true})",epoch),"old overlay generation rejected");
            check(server.QueueLocalPatch(R"({"Version":2,"Operation":"BallEnabled","Enabled":true})",server.Epoch()),"new overlay generation accepted");
            server.FlushLocal();
            check(app::ReadMaterialConfig(tempName).ball.enabled&&server.TakeLocalFailures()==0,"new generation write committed");
            const auto appearanceEpoch=server.Epoch();
            auto [appearance,appearanceBody]=exchange(read,{});
            auto appearanceRoot=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(appearanceBody));
            appearanceRoot.SetNamedValue(L"ControlCenterScale",winrt::Windows::Data::Json::JsonValue::CreateNumberValue(1.25));
            write.revision=appearance.revision;
            auto appearanceResult=exchange(write,winrt::to_string(appearanceRoot.Stringify())).first;
            check(appearanceResult.code==uint32_t(SettingsStatus::Ok)&&!SameRevision(appearanceResult.revision,appearance.revision)&&server.Epoch()==appearanceEpoch,
                "panel-only update keeps overlay generation");
            check(server.QueueLocalPatch(R"({"Version":2,"Operation":"BallPosition","X":87,"Y":65})",appearanceEpoch),"old overlay remains valid after panel-only edit");
            server.FlushLocal();
            check(app::ReadMaterialConfig(tempName).ball.position->x==87&&app::ReadMaterialConfig(tempName).controlCenterScale==1.25,"panel and overlay updates coexist");
            check(notifications.load()==4,"V2 notify only remote committed write");
            auto [scanFrame,scanSnapshot]=server.ReadForEdit();
            const auto scanEpoch=server.Epoch();
            check(server.CommitTabletSelection(scanFrame.revision,L"reader-path",L"volume-id")==ipc::SettingsStatus::Ok&&server.Epoch()==scanEpoch+1,"explicit tablet selection advances input generation");
            auto selected=app::ReadMaterialConfig(tempName);
            check(selected.tabletButtons.path==L"reader-path"&&selected.tabletButtons.volumeDevice==L"volume-id"&&selected.ball.position->x==87,"tablet device selection preserves unrelated settings");
            check(server.CommitTabletSelection(scanFrame.revision,L"other",L"other")==ipc::SettingsStatus::Stale,"device selection stale revision rejected");
            check(app::ReadMaterialConfig(tempName).tabletButtons.path==L"reader-path","stale selection did not replace devices");
            auto [nextScan,nextSnapshot]=server.ReadForEdit();
            check(server.CommitTabletSelection(nextScan.revision,L"",L"")==ipc::SettingsStatus::Invalid,"missing reader rejected");
            check(notifications.load()==5,"only committed tablet selection notifies");
            auto [launcherFrame,launcherSnapshot]=server.ReadForEdit();
            const auto launcherEpoch=server.Epoch();
            const app::LauncherEdit add{app::LauncherEditKind::Add,0,L"Test application",L"C:\\test\\app.exe"};
            check(server.CommitLauncherEdit(launcherFrame.revision,add)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch,"launcher edit does not revoke input generation");
            auto launcherConfig=app::ReadMaterialConfig(tempName);
            check(launcherConfig.launchers.entries.back().name==L"Test application"&&launcherConfig.tabletButtons.path==L"reader-path","launcher commit preserves unrelated devices");
            check(server.CommitLauncherEdit(launcherFrame.revision,add)==ipc::SettingsStatus::Stale,"stale launcher edit rejected");
            auto [launcherNext,launcherRaw]=server.ReadForEdit();
            check(server.CommitLauncherEdit(launcherNext.revision,add)==ipc::SettingsStatus::Invalid,"duplicate launcher rejected");
            check(notifications.load()==6,"only successful launcher edit notifies");
            const app::LauncherEdit addSecond{app::LauncherEditKind::Add,0,L"Second test application",L"C:\\test\\other.exe"};
            check(server.CommitLauncherEdit(launcherNext.revision,addSecond)==ipc::SettingsStatus::Ok,"second launcher appended");
            auto [moveFrame,moveSnapshot]=server.ReadForEdit();
            auto beforeMove=app::ReadMaterialConfig(tempName);
            if(beforeMove.launchers.entries.size()>=2){
                const auto last=uint32_t(beforeMove.launchers.entries.size()-1);
                const app::LauncherEdit dragEdit{app::LauncherEditKind::Move,last,{},{},last-1};
                check(server.CommitLauncherEdit(moveFrame.revision,dragEdit)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch,"actual V2 drag move panel only");
                auto afterMove=app::ReadMaterialConfig(tempName);
                check(afterMove.launchers.entries[last-1].name==L"Second test application"&&afterMove.launchers.entries[last].name==L"Test application","actual persisted drag ordering");
                check(server.CommitLauncherEdit(moveFrame.revision,dragEdit)==ipc::SettingsStatus::Stale,"drag rejects stale revision");
            }else check(false,"two launcher test entries");
            check(notifications.load()==8,"drag notifies only committed edits");
            auto [nativeFrame,nativeSnapshot]=server.ReadForEdit();
            app::NativeSettingsEdit nativeEdit;nativeEdit.language=3;nativeEdit.scalePercent=175;nativeEdit.material=4;
            check(server.CommitNativeSettings(nativeFrame.revision,nativeEdit)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch,"native settings transaction does not revoke input epoch");
            auto nativeConfig=app::ReadMaterialConfig(tempName);
            check(nativeConfig.language==L"en"&&nativeConfig.controlCenterScale==1.75&&nativeConfig.For(L"ControlCenter")==app::MaterialKind::LiquidGlass&&nativeConfig.tabletButtons.path==L"reader-path","native settings persist and preserve unrelated configuration");
            check(server.CommitNativeSettings(nativeFrame.revision,nativeEdit)==ipc::SettingsStatus::Stale,"native settings stale revision rejected");
            auto [nativeNext,nativeRaw]=server.ReadForEdit();
            check(server.CommitNativeSettings(nativeNext.revision,nativeEdit)==ipc::SettingsStatus::Ok&&notifications.load()==9,"native settings no-op not notified");
            nativeEdit.scalePercent=301;
            check(server.CommitNativeSettings(nativeNext.revision,nativeEdit)==ipc::SettingsStatus::Invalid&&notifications.load()==9,"invalid native settings refused");
            app::NativeSettingsEdit sharedEdit;sharedEdit.radius=12;sharedEdit.glass[2]=24;sharedEdit.tint=L"#123456";
            check(server.CommitNativeSettings(nativeNext.revision,sharedEdit)==ipc::SettingsStatus::Invalid&&server.Epoch()==launcherEpoch,"shared appearance requires explicit authorization");
            check(server.CommitNativeSettings(nativeNext.revision,sharedEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+1&&notifications.load()==10,"shared appearance commit advances input epoch");
            auto sharedConfig=app::ReadMaterialConfig(tempName);
            check(sharedConfig.custom.radiusDip==12&&sharedConfig.custom.refractionDip==24&&sharedConfig.controlCenterScale==1.75,"shared glass fields persisted");
            check(server.CommitNativeSettings(nativeNext.revision,sharedEdit,true)==ipc::SettingsStatus::Stale,"shared appearance stale revision rejected");
            auto [sharedFrame,sharedRaw]=server.ReadForEdit();
            check(server.CommitNativeSettings(sharedFrame.revision,sharedEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+1&&notifications.load()==10,"shared appearance no-op leaves epoch unchanged");
            app::NativeSettingsEdit stageEdit;stageEdit.stageMaterial=5;
            check(server.CommitNativeSettings(sharedFrame.revision,stageEdit)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+1&&notifications.load()==11,"Stage material panel-only write");
            check(app::ReadMaterialConfig(tempName).For(L"Stage")==app::MaterialKind::FrostedGlass,"native Stage override read by renderer");
            auto [overlayFrame,overlayRaw]=server.ReadForEdit();
            app::NativeSettingsEdit overlayEdit;overlayEdit.overlays[0]=72;overlayEdit.overlays[1]=85;
            check(server.CommitNativeSettings(overlayFrame.revision,overlayEdit)==ipc::SettingsStatus::Invalid,"overlay edit requires explicit authorization");
            check(server.CommitNativeSettings(overlayFrame.revision,overlayEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+2&&notifications.load()==12,"overlay settings advance input epoch");
            auto overlayConfig=app::ReadMaterialConfig(tempName);
            check(overlayConfig.ball.size==72&&std::abs(overlayConfig.ball.opacity-.85)<.001&&overlayConfig.For(L"Stage")==app::MaterialKind::FrostedGlass,"overlay settings consumed by native config");
            check(server.CommitNativeSettings(overlayFrame.revision,overlayEdit,true)==ipc::SettingsStatus::Stale,"overlay stale write rejected");
            auto [gestureFrame,gestureRaw]=server.ReadForEdit();
            app::NativeSettingsEdit gestureEdit;gestureEdit.overlays[21]=42;gestureEdit.overlays[22]=25;
            check(server.CommitNativeSettings(gestureFrame.revision,gestureEdit)==ipc::SettingsStatus::Invalid,"edge settings require explicit authorization");
            check(server.CommitNativeSettings(gestureFrame.revision,gestureEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+3&&notifications.load()==13,"edge settings advance input epoch");
            auto gestureConfig=app::ReadMaterialConfig(tempName);
            check(gestureConfig.topEdges.left==42&&gestureConfig.topEdges.right==25,"edge width reaches native parser");
            check(server.CommitNativeSettings(gestureFrame.revision,gestureEdit,true)==ipc::SettingsStatus::Stale,"edge settings stale revision rejected");
            auto [bindingFrame,bindingSnapshot]=server.ReadForEdit();
            app::NativeSettingsEdit bindingEdit;bindingEdit.bindings[37]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'C'}};
            check(server.CommitNativeSettings(bindingFrame.revision,bindingEdit)==ipc::SettingsStatus::Invalid,"binding requires authorization");
            check(server.CommitNativeSettings(bindingFrame.revision,bindingEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+4&&notifications.load()==14,"authorized binding persisted and input epoch advanced");
            auto savedBindingConfig=app::ReadMaterialConfig(tempName);
            check(savedBindingConfig.multiTouch.Find(5,input::MultiGesture::Right)!=nullptr,"new binding parsed from isolated settings store");
            check(server.CommitNativeSettings(bindingFrame.revision,bindingEdit,true)==ipc::SettingsStatus::Stale,"stale binding rejected");
            auto [bindingNext,bindingRaw]=server.ReadForEdit();
            check(server.CommitNativeSettings(bindingNext.revision,bindingEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+4&&notifications.load()==14,"unchanged binding not notified");
            app::NativeSettingsEdit indicatorEdit;indicatorEdit.bindings[39]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'V'}};
            indicatorEdit.regionOpacity={20,70,40,60,30};
            check(server.CommitNativeSettings(bindingNext.revision,indicatorEdit)==ipc::SettingsStatus::Invalid,"indicator and opacity require authorization");
            check(server.CommitNativeSettings(bindingNext.revision,indicatorEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+5&&notifications.load()==15,"indicator and opacity isolated commit advances epoch");
            auto iconConfig=app::ReadMaterialConfig(tempName);
            check(iconConfig.topEdges.height==3&&iconConfig.indicatorBindings.actions[1]==input::IndicatorCommand::Custom&&iconConfig.indicatorBindings.custom[1].keys==std::vector<WORD>{VK_CONTROL,'V'}&&std::abs(iconConfig.topEdges.opacity[4]-.3)<.001&&std::abs(iconConfig.topEdges.opacity[1]-.7)<.001&&std::abs(iconConfig.topEdges.opacity[0]-.2)<.001&&std::abs(iconConfig.topEdges.opacity[2]-.4)<.001&&std::abs(iconConfig.topEdges.opacity[3]-.6)<.001,"indicator and correct top opacity indexes read from persisted configuration");
            check(server.CommitNativeSettings(bindingNext.revision,indicatorEdit,true)==ipc::SettingsStatus::Stale,"stale indicator and opacity refused");
            auto [indicatorNext,indicatorRaw]=server.ReadForEdit();
            check(server.CommitNativeSettings(indicatorNext.revision,indicatorEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+5&&notifications.load()==15,"same indicator and opacity no-op");
            app::NativeSettingsEdit profileEdit;
            app::GestureProfileEdit selectedProfile{0,L"C:\\Apps\\Editor.exe"};
            selectedProfile.enabled=true;selectedProfile.bindings[6]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'A'}};
            profileEdit.gestureProfiles.push_back(selectedProfile);
            check(server.CommitNativeSettings(indicatorNext.revision,profileEdit)==ipc::SettingsStatus::Invalid,"app-specific edits require authorization");
            check(server.CommitNativeSettings(indicatorNext.revision,profileEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+6&&notifications.load()==16,"app-specific edit isolated persistence and epoch");
            auto profileConfig=app::ReadMaterialConfig(tempName);
            check(profileConfig.gestureApps.size()==1&&profileConfig.gestureApps[0].options.enabled&&profileConfig.gestureApps[0].options.Find(2,input::MultiGesture::Tap)!=nullptr,"profile settings consumed by native parser");
            check(server.CommitNativeSettings(indicatorNext.revision,profileEdit,true)==ipc::SettingsStatus::Stale,"profile stale edit rejected");
            auto [profileNext,profileRaw]=server.ReadForEdit();
            check(server.CommitNativeSettings(profileNext.revision,profileEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+6&&notifications.load()==16,"profile no-op unchanged epoch");
            app::NativeSettingsEdit management;
            app::GestureProfileEdit rename{0,L"C:\\Apps\\Editor.exe"};rename.name=L"Renamed";rename.options[1]=750;
            management.gestureProfiles.push_back(rename);management.gestureAdds.push_back({L"New",L"C:\\Apps\\New.exe"});
            check(server.CommitNativeSettings(profileNext.revision,management)==ipc::SettingsStatus::Invalid,"profile management requires authorization");
            check(server.CommitNativeSettings(profileNext.revision,management,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+7&&notifications.load()==17,"profile management isolated commit");
            auto [manageFrame,manageRaw]=server.ReadForEdit();
            auto managedProfiles=app::ReadNativeSettings(manageRaw);
            check(managedProfiles&&managedProfiles->gestureProfiles.size()==2&&managedProfiles->gestureProfiles[0].name==L"Renamed"&&managedProfiles->gestureProfiles[0].options[1]==750,"profile rename and advanced options persisted");
            app::NativeSettingsEdit removal;app::GestureProfileEdit removed{1,L"C:\\Apps\\New.exe"};removed.remove=true;removal.gestureProfiles.push_back(removed);
            check(server.CommitNativeSettings(manageFrame.revision,removal,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+8&&notifications.load()==18&&app::ReadMaterialConfig(tempName).gestureApps.size()==1,"profile removal isolated commit");
            check(server.CommitNativeSettings(manageFrame.revision,removal,true)==ipc::SettingsStatus::Stale,"stale profile removal rejected");
            auto [overlayProfileFrame,overlayProfileRaw]=server.ReadForEdit();
            app::NativeSettingsEdit scopedOverlay;
            app::OverlayProfileEdit ballProfile{app::OverlayProfileKind::Ball,0,L"C:\\Apps\\Editor.exe"};ballProfile.actions[0]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'Z'}};
            app::OverlayProfileEdit arkProfile{app::OverlayProfileKind::Ark,1,L"C:\\Apps\\Editor.exe"};arkProfile.options[0]=1;arkProfile.options[3]=92;
            app::OverlayProfileEdit dialProfile{app::OverlayProfileKind::Dial,0,L"C:\\Apps\\Editor.exe"};dialProfile.options[0]=180;dialProfile.options[1]=175;
            scopedOverlay.overlayProfiles={ballProfile,arkProfile,dialProfile};
            check(server.CommitNativeSettings(overlayProfileFrame.revision,scopedOverlay)==ipc::SettingsStatus::Invalid,"overlay profiles require authorization");
            check(server.CommitNativeSettings(overlayProfileFrame.revision,scopedOverlay,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+9&&notifications.load()==19,"overlay profiles authorized isolated commit");
            auto scopedConfig=app::ReadMaterialConfig(tempName);
            check(scopedConfig.ballApps.size()==1&&scopedConfig.ballApps[0].actions[0].custom.keys==std::vector<WORD>{VK_CONTROL,'Z'}&&scopedConfig.arkProfiles.size()==2&&scopedConfig.arkProfiles[1].size==92&&scopedConfig.arkProfiles[1].enabled&&scopedConfig.dialApps.size()==1,"native parser reads scoped overlay changes");
            check(server.CommitNativeSettings(overlayProfileFrame.revision,scopedOverlay,true)==ipc::SettingsStatus::Stale,"overlay profile stale write");
            auto [overlayManageFrame,overlayManageRaw]=server.ReadForEdit();
            app::NativeSettingsEdit overlayManage;
            app::OverlayProfileEdit renOverlay{app::OverlayProfileKind::Dial,0,L"C:\\Apps\\Editor.exe"};renOverlay.name=L"Renamed Dial";
            overlayManage.overlayProfiles.push_back(renOverlay);
            overlayManage.overlayAdds={{app::OverlayProfileKind::Ball,L"New Ball",L"C:\\Apps\\New.exe"},{app::OverlayProfileKind::Dial,L"New Dial",L"C:\\Apps\\New.exe"}};
            check(server.CommitNativeSettings(overlayManageFrame.revision,overlayManage)==ipc::SettingsStatus::Invalid,"overlay lifecycle requires authorization");
            check(server.CommitNativeSettings(overlayManageFrame.revision,overlayManage,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+10&&notifications.load()==20,"overlay lifecycle authorized isolated commit");
            auto [overlayRemoveFrame,overlayRemoveRaw]=server.ReadForEdit();
            auto lifecycleFields=app::ReadNativeSettings(overlayRemoveRaw);
            check(lifecycleFields&&lifecycleFields->overlayProfiles.size()==5&&lifecycleFields->overlayProfiles[3].name==L"Renamed Dial","overlay added and renamed profiles persisted");
            app::NativeSettingsEdit overlayRemove;
            app::OverlayProfileEdit removeOverlay{app::OverlayProfileKind::Ball,0,L"C:\\Apps\\Editor.exe"};removeOverlay.remove=true;
            overlayRemove.overlayProfiles.push_back(removeOverlay);
            check(server.CommitNativeSettings(overlayRemoveFrame.revision,overlayRemove,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+11&&notifications.load()==21&&app::ReadMaterialConfig(tempName).ballApps.size()==1,"overlay removal isolated commit");
            check(server.CommitNativeSettings(overlayRemoveFrame.revision,overlayRemove,true)==ipc::SettingsStatus::Stale,"stale overlay removal rejected");
            auto [itemFrame,itemRaw]=server.ReadForEdit();
            app::NativeSettingsEdit itemEdit;
            app::OverlayItemEdit arkItem{{app::OverlayProfileKind::Ark,0,L""},0};
            arkItem.name=L"Paste";arkItem.pinned=false;arkItem.actions[0]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'V'}};
            app::OverlayItemEdit dialItem{{app::OverlayProfileKind::Dial,0,L""},0};
            dialItem.name=L"Scroll adjusted";dialItem.rotation[0]=false;
            itemEdit.overlayItems={arkItem,dialItem};
            check(server.CommitNativeSettings(itemFrame.revision,itemEdit)==ipc::SettingsStatus::Invalid,"overlay item edits require authorization");
            check(server.CommitNativeSettings(itemFrame.revision,itemEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+12&&notifications.load()==22,"overlay item isolated authorized commit");
            auto itemsConfig=app::ReadMaterialConfig(tempName);
            check(!itemsConfig.arkProfiles[0].bubbles[0].pinned&&itemsConfig.arkProfiles[0].bubbles[0].action.custom.keys==std::vector<WORD>{VK_CONTROL,'V'}&&itemsConfig.dial.tools[0].name==L"Scroll adjusted"&&!itemsConfig.dial.tools[0].cw.enabled,"item edits read by actual parser");
            check(server.CommitNativeSettings(itemFrame.revision,itemEdit,true)==ipc::SettingsStatus::Stale,"stale item edit rejected");
            auto [listFrame,listRaw]=server.ReadForEdit();
            app::NativeSettingsEdit listEdit;
            app::OverlayItemListEdit arkList{{app::OverlayProfileKind::Ark,0,L""},1,{0},{0}};
            app::OverlayItemListEdit dialList{{app::OverlayProfileKind::Dial,0,L""},1,{0},{0,3}};
            listEdit.overlayItemLists={arkList,dialList};
            check(server.CommitNativeSettings(listFrame.revision,listEdit)==ipc::SettingsStatus::Invalid,"list edit requires authorization");
            check(server.CommitNativeSettings(listFrame.revision,listEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+13&&notifications.load()==23,"item additions isolated authorized commit");
            auto [listNext,listNextRaw]=server.ReadForEdit();
            auto addedConfig=app::ReadMaterialConfig(tempName);
            check(addedConfig.arkProfiles[0].bubbles.size()==2&&addedConfig.dial.tools.size()==3&&addedConfig.dial.tools[2].preset==input::DialPreset::Zoom&&!addedConfig.dial.tools[1].cw.enabled,"new item parser consumption");
            app::NativeSettingsEdit reorder;
            reorder.overlayItemLists={{{app::OverlayProfileKind::Ark,0,L""},2,{1},{}},{{app::OverlayProfileKind::Dial,0,L""},3,{2,0},{}}};
            check(server.CommitNativeSettings(listNext.revision,reorder,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+14&&notifications.load()==24,"remove and reorder isolated commit");
            auto reorderedConfig=app::ReadMaterialConfig(tempName);
            check(reorderedConfig.arkProfiles[0].bubbles.size()==1&&reorderedConfig.dial.tools.size()==2&&reorderedConfig.dial.tools[0].preset==input::DialPreset::Zoom&&reorderedConfig.dial.tools[1].name==L"Scroll adjusted","raw list reorder and removal parsed");
            check(server.CommitNativeSettings(listNext.revision,reorder,true)==ipc::SettingsStatus::Stale,"stale item list refused");
            {
                auto [tabletFrame,tabletRaw]=server.ReadForEdit();
                app::NativeSettingsEdit tabletEdit;
                tabletEdit.tabletBindings[12]=app::BindingValue{};
                tabletEdit.tabletBindings[14]=app::BindingValue{app::BindingMode::Keyboard,0,{VK_CONTROL,'T'}};
                check(server.CommitNativeSettings(tabletFrame.revision,tabletEdit)==ipc::SettingsStatus::Invalid,"tablet binding requires authorization");
                check(server.CommitNativeSettings(tabletFrame.revision,tabletEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+15&&notifications.load()==25,"tablet bindings isolated authorized commit");
                auto tabletConfig=app::ReadMaterialConfig(tempName);
                check(!tabletConfig.tabletButtons.actions[12].enabled&&tabletConfig.tabletButtons.actions[14].custom.keys==std::vector<WORD>{VK_CONTROL,'T'},"tablet changes consumed by parser");
                check(server.CommitNativeSettings(tabletFrame.revision,tabletEdit,true)==ipc::SettingsStatus::Stale,"tablet stale binding refused");
                auto [tabletNext,tabletNextRaw]=server.ReadForEdit();
                check(server.CommitNativeSettings(tabletNext.revision,tabletEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+15&&notifications.load()==25,"tablet unchanged binding no-op");
                app::NativeSettingsEdit physical;
                app::PhysicalBindingEdit xbox{0,app::PhysicalSource::Xbox};xbox.mask=0x20000;xbox.hold=900;xbox.cancel=0;
                app::PhysicalBindingEdit pen{1,app::PhysicalSource::Pen};pen.trigger=2;pen.confirm=-1;
                app::PhysicalBindingEdit keyboard{2,app::PhysicalSource::Keyboard};keyboard.chord=std::vector<WORD>{VK_CONTROL,'D'};keyboard.action=app::BindingValue{app::BindingMode::Builtin,2,{}};
                physical.physicalBindings={xbox,pen,keyboard};
                check(server.CommitNativeSettings(tabletNext.revision,physical)==ipc::SettingsStatus::Invalid,"physical settings require authorization");
                check(server.CommitNativeSettings(tabletNext.revision,physical,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+16&&notifications.load()==26,"physical settings authorized isolated commit");
                auto presetLegacy=app::ParseMaterialConfig(winrt::Windows::Data::Json::JsonObject::Parse(LR"({"PhysicalKeys":[{"Source":"Xbox","Name":"Xbox 环形菜单","GamepadButtons":197376,"Action":{"Kind":1,"Command":"Wheel"}}]})"));
                auto presetOptedIn=app::ParseMaterialConfig(winrt::Windows::Data::Json::JsonObject::Parse(LR"({"XboxPresetOptInMigrated":true,"PhysicalKeys":[{"Source":"Xbox","Name":"Xbox 环形菜单","GamepadButtons":197376,"Action":{"Kind":1,"Command":"Wheel"}}]})"));
                auto disabledCustom=app::ParseMaterialConfig(winrt::Windows::Data::Json::JsonObject::Parse(LR"({"PhysicalKeys":[{"Source":"Xbox","GamepadButtons":4096,"Action":{"Enabled":false,"Kind":1,"Command":"Wheel"}}]})"));
                auto noProfilePreset=app::ParseMaterialConfig(winrt::Windows::Data::Json::JsonObject::Parse(L"{}"));
                check(presetLegacy.xboxBindings.empty()&&presetOptedIn.xboxBindings.size()==1&&disabledCustom.xboxBindings.empty()&&noProfilePreset.xboxBindings.empty(),"Xbox preset defaults off and explicit enable only admits active binding");
                auto physicalConfig=app::ReadMaterialConfig(tempName);
                check(!physicalConfig.xboxBindings.empty()&&physicalConfig.xboxBindings[0].mask==0x20000&&physicalConfig.xboxBindings[0].holdMs==900&&!physicalConfig.xboxBindings[0].cancelOnRelease&&physicalConfig.penBindings.size()==1&&physicalConfig.penBindings[0].gesture==input::PenGesture::DoubleClick&&!physicalConfig.penBindings[0].confirmWithA&&physicalConfig.physicalBindings.size()==1&&physicalConfig.physicalBindings[0].keys==std::vector<WORD>{VK_CONTROL,'D'}&&physicalConfig.physicalBindings[0].action.command==L"Overview","physical parser consumes saved fields");
                check(server.CommitNativeSettings(tabletNext.revision,physical,true)==ipc::SettingsStatus::Stale,"physical stale revision rejected");
                auto [physicalNext,physicalRaw]=server.ReadForEdit();
                check(server.CommitNativeSettings(physicalNext.revision,physical,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+16&&notifications.load()==26,"physical unchanged patch no-op");
                app::NativeSettingsEdit physicalLife;
                physicalLife.physicalList=app::PhysicalListEdit{{2,0},{app::PhysicalSource::Pen,app::PhysicalSource::Keyboard,app::PhysicalSource::Xbox}};
                check(server.CommitNativeSettings(physicalNext.revision,physicalLife)==ipc::SettingsStatus::Invalid,"physical lifecycle requires authorization");
                check(server.CommitNativeSettings(physicalNext.revision,physicalLife,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+17&&notifications.load()==27,"physical lifecycle authorized commit");
                auto [lifeNext,lifeRaw]=server.ReadForEdit();
                auto lifeRoot=app::NativeSettingsRoot(lifeRaw);auto lifeList=lifeRoot.GetNamedArray(L"PhysicalKeys");
                check(lifeList.Size()==6&&lifeList.GetObjectAt(0).GetNamedString(L"Source")==L"Keyboard"&&lifeList.GetObjectAt(1).GetNamedString(L"Source")==L"Xbox"&&lifeList.GetObjectAt(2).GetNamedArray(L"Keys").GetNumberAt(0)==65536&&lifeList.GetObjectAt(3).GetNamedString(L"Source")==L"PenTail"&&!lifeList.GetObjectAt(5).GetNamedObject(L"Action").GetNamedBoolean(L"Enabled"),"physical lifecycle preserves power row and creates disabled defaults");
                check(server.CommitNativeSettings(physicalNext.revision,physicalLife,true)==ipc::SettingsStatus::Stale,"stale physical lifecycle refused");
                app::NativeSettingsEdit shapeEdit;
                app::CustomGestureEdit shape{{},512,true};
                shape.name=L"Test L";shape.fingers=2;shape.points=input::Stroke{{0,0},{0,100},{100,100}};shape.action=app::BindingValue{app::BindingMode::Builtin,2,{}};
                shapeEdit.customGestures={shape};
                check(server.CommitNativeSettings(lifeNext.revision,shapeEdit)==ipc::SettingsStatus::Invalid,"custom shape requires authorization");
                check(server.CommitNativeSettings(lifeNext.revision,shapeEdit,true)==ipc::SettingsStatus::Ok&&server.Epoch()==launcherEpoch+18&&notifications.load()==28,"custom shape authorized persistence");
                auto shapeConfig=app::ReadMaterialConfig(tempName);auto& bindings=shapeConfig.multiTouch.bindings;
                check(!bindings.empty()&&bindings.back().gesture==input::MultiGesture::Custom&&bindings.back().fingers==2&&bindings.back().shape.points.size()==3&&bindings.back().action.builtin==input::IndicatorCommand::Overview,"custom shape consumed by native parser");
                check(server.CommitNativeSettings(lifeNext.revision,shapeEdit,true)==ipc::SettingsStatus::Stale,"stale shape revision refused");
                (void)physicalRaw;(void)tabletRaw;(void)tabletNextRaw;
            }
            (void)listRaw;(void)listNextRaw;(void)itemRaw;(void)overlayManageRaw;(void)overlayProfileRaw;(void)profileRaw;(void)indicatorRaw;(void)bindingSnapshot;(void)bindingRaw;
            (void)gestureRaw;(void)overlayRaw;(void)sharedRaw;
            (void)nativeSnapshot;(void)nativeRaw;
            (void)moveSnapshot;
            (void)launcherSnapshot;(void)launcherRaw;
            (void)scanSnapshot;(void)nextSnapshot;
            auto competing=CreateFileW(lockPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
            check(competing==INVALID_HANDLE_VALUE,"exclusive cooperating writer lock");
            if(competing!=INVALID_HANDLE_VALUE)CloseHandle(competing);
            SettingsFrame oversize{};oversize.code=uint32_t(SettingsOp::Write);oversize.length=SettingsMax+1;
            check(!ValidRequest(oversize),"V2 rejects oversize");
            SettingsFrame runtime{};runtime.code=uint32_t(UiRuntimeOp::QueryDial);
            check(ValidRequest(runtime),"typed runtime query accepts empty frame");
            check(exchange(runtime,{}).first.code==uint32_t(SettingsStatus::Invalid),"runtime disabled without explicit endpoint");
            runtime.length=1;check(!ValidRequest(runtime),"runtime rejects payload");
            runtime.length=0;runtime.revision.Data1=1;check(!ValidRequest(runtime),"runtime rejects settings revision");
            runtime.revision={};runtime.code=70;check(ValidRequest(runtime),"settings runtime query tokenless");
            runtime.length=1;check(!ValidRequest(runtime),"settings runtime query rejects body");runtime.length=0;
            runtime.revision.Data1=1;check(!ValidRequest(runtime),"settings runtime query rejects token");runtime.revision={};
            check(ValidUiRuntimeState(UiRuntimeOp::QuerySettingsRuntime,1)&&ValidUiRuntimeState(UiRuntimeOp::QuerySettingsRuntime,2)&&ValidUiRuntimeState(UiRuntimeOp::QuerySettingsRuntime,3)&&!ValidUiRuntimeState(UiRuntimeOp::QuerySettingsRuntime,0)&&!ValidUiRuntimeState(UiRuntimeOp::QuerySettingsRuntime,4),"settings runtime mode bounds");
            runtime.code=71;check(!ValidRequest(runtime),"gamepad begin requires revision and layout");
            runtime.revision.Data1=1;runtime.length=4;check(ValidRequest(runtime),"gamepad begin exact revision and layout");
            runtime.length=3;check(!ValidRequest(runtime),"gamepad begin rejects truncated layout");
            runtime.length=0;runtime.code=72;check(ValidRequest(runtime),"gamepad commit exact token");
            runtime.revision={};check(!ValidRequest(runtime),"gamepad commit rejects empty token");
            runtime.code=73;check(ValidRequest(runtime),"gamepad owner cancellation tokenless");
            runtime.length=1;check(!ValidRequest(runtime),"gamepad cancel rejects body");runtime.length=0;
            runtime.code=74;check(!ValidRequest(runtime),"recording begin requires kind");
            runtime.length=1;check(ValidRequest(runtime),"recording begin tokenless kind");
            runtime.length=0;runtime.code=75;check(!ValidRequest(runtime),"recording take requires token");
            runtime.revision.Data1=1;check(ValidRequest(runtime),"recording take exact token");
            runtime.code=76;check(ValidRequest(runtime),"recording end exact token");
            runtime.revision={};check(ValidRequest(runtime),"recording owner end tokenless");
            runtime.code=77;check(ValidRequest(runtime),"tablet runtime status tokenless");
            runtime.length=1;check(!ValidRequest(runtime),"tablet status rejects body");runtime.length=0;
            runtime.revision.Data1=1;check(!ValidRequest(runtime),"tablet status rejects token");runtime.revision={};
            runtime.code=78;check(!ValidRequest(runtime),"tablet scan requires revision");
            runtime.revision.Data1=1;check(ValidRequest(runtime),"tablet scan revision accepted");
            runtime.code=79;check(ValidRequest(runtime),"tablet scan read token");
            runtime.revision={};check(!ValidRequest(runtime),"tablet scan read rejects empty token");
            runtime.code=80;check(ValidRequest(runtime),"tablet scan owner cancellation");
            runtime.length=1;check(!ValidRequest(runtime),"tablet scan cancellation rejects body");runtime.length=0;
            runtime.code=81;check(!ValidRequest(runtime),"tablet selection requires token and indices");
            runtime.length=8;runtime.revision.Data1=1;check(ValidRequest(runtime),"tablet selection index frame");
            runtime.length=7;check(!ValidRequest(runtime),"tablet selection rejects truncated frame");
            runtime.length=0;runtime.revision={};runtime.code=82;check(!ValidRequest(runtime),"tablet verify requires revision");
            runtime.revision.Data1=1;check(ValidRequest(runtime),"tablet verify begin revision");
            runtime.code=83;check(ValidRequest(runtime),"tablet verify read token");
            runtime.revision={};check(!ValidRequest(runtime),"tablet verify read denies empty token");
            runtime.code=84;check(ValidRequest(runtime),"tablet verify cancellation tokenless");
            runtime.code=85;check(!ValidRequest(runtime),"tablet mode requires revision and value");
            runtime.length=1;runtime.revision.Data1=1;check(ValidRequest(runtime),"tablet mode accepts exact revision and byte");
            runtime.length=2;check(!ValidRequest(runtime),"tablet mode rejects oversized body");
            runtime.length=0;runtime.revision={};runtime.code=86;check(!ValidRequest(runtime),"runtime rejects unknown command");
            UiRuntimeReply verifyReply(1);verifyReply.title.resize(12);
            check(ValidTabletVerificationReply(UiRuntimeOp::ReadTabletVerification,verifyReply),"tablet verify waiting reply");
            verifyReply.title[0]=2;verifyReply.title[2]=15;verifyReply.title[7]=1;
            check(ValidTabletVerificationReply(UiRuntimeOp::ReadTabletVerification,verifyReply),"tablet verify terminal clean reply");
            verifyReply.title[2]=14;check(!ValidTabletVerificationReply(UiRuntimeOp::ReadTabletVerification,verifyReply),"tablet verify premature pass rejected");
            {
                input::TabletScanResult scan;
                check(app::EncodeSettingsTabletScan(scan)==std::string("[]"),"tablet empty completed scan encoded");
                scan.incomplete=true;check(!app::EncodeSettingsTabletScan(scan),"tablet incomplete scan rejected");
                scan.incomplete=false;
                input::TabletScanReader reader;reader.path=L"fixture-reader";reader.name=L"fixture";
                input::TabletDeviceIdentity volume;volume.instance=L"fixture-volume";reader.volumes.push_back(volume);
                scan.readers.push_back(reader);
                auto selectedPair=app::SelectTabletCandidate(scan,0,0);
                check(selectedPair&&selectedPair->path==L"fixture-reader"&&selectedPair->target==L"fixture-volume","tablet selects only scanned pair");
                auto readerOnly=app::SelectTabletCandidate(scan,0,UINT32_MAX);
                check(readerOnly&&readerOnly->target.empty(),"tablet explicit reader-only selection");
                check(!app::SelectTabletCandidate(scan,1,0)&&!app::SelectTabletCandidate(scan,0,1),"tablet rejects unscanned indices");
                scan.incomplete=true;check(!app::SelectTabletCandidate(scan,0,0),"tablet rejects incomplete selection");scan.incomplete=false;
                check(selectedPair&&!app::RevalidateTabletCandidate(*selectedPair),"tablet fabricated hardware identity rejected");
                app::TabletSelectionCommit absentOwner;check(!absentOwner.Live(),"tablet commit missing owner rejected");
                auto encoded=app::EncodeSettingsTabletScan(scan);
                UiRuntimeReply scanReply(2);if(encoded)scanReply.title=*encoded;
                check(encoded&&ValidTabletScanReply(UiRuntimeOp::ReadTabletScan,scanReply),"tablet candidate scan bounded reply");
                scan.readers[0].path.clear();check(!app::EncodeSettingsTabletScan(scan),"tablet empty reader path rejected");
                scanReply.title="{}";check(!ValidTabletScanReply(UiRuntimeOp::ReadTabletScan,scanReply),"tablet scan rejects nonarray payload");
                app::SettingsTabletScan scope;
                check(!scope.Begin(nullptr,0,GUID{},1)&&scope.Confirmed(),"tablet scan rejects missing owner");
            }
            auto tabletStatus=TabletRuntimeReply(TabletReaderRuntime::Error,TabletLeaseRuntime::RestoreUnknown,0x15,5);
            check(ValidTabletRuntimeReply(tabletStatus),"tablet status valid error and unknown restoration");
            check(ValidTabletRuntimeReply(TabletRuntimeReply(TabletReaderRuntime::NotRequested,TabletLeaseRuntime::Idle,0,0)),"tablet not requested distinct from disconnected");
            check(!ValidTabletRuntimeReply(TabletRuntimeReply(TabletReaderRuntime::Connected,TabletLeaseRuntime::Idle,0,0)),"tablet inconsistent requested flag refused");
            check(!ValidTabletRuntimeReply(TabletRuntimeReply(TabletReaderRuntime::Error,TabletLeaseRuntime::Idle,1,0)),"tablet missing error refused");
            tabletStatus.title[2]=char(-128);check(!ValidTabletRuntimeReply(tabletStatus),"tablet unknown status flags refused");
            {
                input::PhysicalRecordingState recording;
                recording.SeedKeys([](WORD k){return k=='A';});
                check(!recording.Key('A',true,false)&&!recording.Key('B',true,false)&&
                    !recording.Key('A',false,false)&&!recording.Key('B',false,false),"physical recording neutral start");
                check(recording.Key(VK_LSHIFT,true,false)==uint32_t(VK_SHIFT)&&!recording.Key(VK_LSHIFT,true,false),"physical recording normalized press without repeat");
                check(!recording.Key('C',true,true)&&!recording.Key(0,false,false),"physical recording rejects injected and invalid key");
                check(!recording.Key(VK_LSHIFT,false,false)&&recording.Key(VK_RSHIFT,true,false)==uint32_t(VK_SHIFT),"physical recording release and new press");
                check(recording.Key(0x202,true,false)==0x202u,"physical recording mouse key");
                const auto sample=[](uint32_t buttons,bool neutral=true){input::XboxSample result{};result.connected=true;result.buttons=buttons;result.neutral=neutral;return result;};
                check(!recording.Gamepad(0,sample(0x1000))&&!recording.Gamepad(0,sample(0)),"controller recording held start requires neutral");
                check(recording.Gamepad(0,sample(0x1000))==0x1000u&&!recording.Gamepad(0,sample(0x1000)),"controller recording new button only");
                check(recording.Gamepad(0,sample(0x11000))==0x11000u&&!recording.Gamepad(0,sample(0x10000)),"controller recording chord and trigger");
                check(!recording.Gamepad(1,sample(0x2000))&&!recording.Gamepad(1,sample(0,false))&&
                    !recording.Gamepad(1,sample(0))&&recording.Gamepad(1,sample(0x2000))==0x2000u,"controller recording independent neutral slots");
                check(!recording.Gamepad(0,{})&&!recording.Gamepad(0,sample(0x1000)),"controller recording reconnect reseeds");
                check(!recording.Gamepad(0,sample(0x80000000))&&!recording.Gamepad(9,sample(0x1000)),"controller recording rejects invalid bits and slot");
                recording.SeedKeys([](WORD k){return k==VK_LBUTTON;});
                check(!recording.Key(0x201,false,false)&&recording.Key('D',true,false)==uint32_t('D'),"physical recording held mouse alias releases cleanly");
                input::PhysicalRecordingSource source;
                check(!source.Start(nullptr,input::RecordingKind::Keyboard,[]{return true;})&&source.Stop(),"recording source refuses absent owner without resources");
            }
            const app::GamepadEditGeometry originalEdit{{-100,200},80,120};
            check(!app::GamepadGeometryChanged(originalEdit,originalEdit),"gamepad geometry no-op not dirty");
            check(app::GamepadGeometryChanged(originalEdit,{{-99,200},80,120}),"gamepad edit movement dirty");
            check(app::GamepadGeometryChanged(originalEdit,{{-100,200},81,120}),"gamepad edit logical width dirty");
            check(app::GamepadGeometryChanged(originalEdit,{{-100,200},80,121}),"gamepad edit logical height dirty");
            runtime.code=58;check(!ValidRequest(runtime),"ball glass reservation requires presentation token");runtime.revision.Data1=1;
            check(ValidRequest(runtime),"ball glass reservation exact token-only frame");runtime.length=1;check(!ValidRequest(runtime),"ball glass reservation rejects body");runtime.length=0;runtime.revision={};
            runtime.code=59;check(ValidRequest(runtime),"ball glass observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"ball glass observation denies token");runtime.revision={};
            runtime.code=60;check(ValidRequest(runtime),"Dial glass observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"Dial glass observation denies token");runtime.revision={};
            runtime.code=61;check(ValidRequest(runtime),"Ark glass observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"Ark glass observation denies token");runtime.revision={};
            runtime.code=62;check(ValidRequest(runtime),"Pad glass observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"Pad glass observation denies token");runtime.revision={};
            runtime.code=63;check(ValidRequest(runtime),"Gamepad glass observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"Gamepad glass observation denies token");runtime.revision={};
            runtime.code=65;check(ValidRequest(runtime),"shared observation tokenless");runtime.revision.Data1=1;
            check(!ValidRequest(runtime),"shared observation rejects token");runtime.revision={};
            for(auto op:{31u,35u,39u,43u,50u}){
                SettingsFrame acquire{};acquire.code=op;
                check(ValidRequest(acquire),"legacy presentation acquire unchanged");
                acquire.length=SharedAcquireSize;check(ValidRequest(acquire),"versioned shared acquire frame");
                acquire.length=24;check(!ValidRequest(acquire),"truncated shared acquire frame refused");
                acquire.length=SharedAcquireSize;acquire.revision.Data1=1;check(!ValidRequest(acquire),"shared acquire rejects token");
            }
            std::string sharedProof(1,char(2));ArkAppend(sharedProof,uint64_t(100));ArkAppend(sharedProof,uint64_t(104));ArkAppend(sharedProof,uint64_t(108));
            auto decodedProof=DecodeSharedAcquire(sharedProof);
            check(decodedProof&&decodedProof->legacy==100&&decodedProof->mode==104&&decodedProof->role==108,"shared acquire exact proof wire");
            sharedProof[0]=1;check(!DecodeSharedAcquire(sharedProof),"unknown shared acquire version refused");
            sharedProof[0]=2;std::memcpy(sharedProof.data()+17,sharedProof.data()+9,8);check(!DecodeSharedAcquire(sharedProof),"duplicate proof handles refused");
            runtime.code=67;check(!ValidRequest(runtime),"scoped observation requires body");
            runtime.length=5;check(ValidRequest(runtime),"scoped observation fixed request length");
            runtime.revision.Data1=1;check(!ValidRequest(runtime),"scoped observation rejects token");runtime.revision={};
            runtime.length=6;check(!ValidRequest(runtime),"scoped observation rejects trailing data");runtime.length=0;
            for(uint8_t role=0;role<5;++role){
                std::string body(1,char(role));ArkAppend(body,uint32_t(12345));
                auto q=DecodeRoleSharedObservationQuery(body);check(q&&q->role==role&&q->expectedPid==12345,"scoped role/PID wire roundtrip");
                body[0]=5;check(!DecodeRoleSharedObservationQuery(body),"invalid scoped role refused");
                body.pop_back();check(!DecodeRoleSharedObservationQuery(body),"truncated scoped query refused");
            }
            runtime.code=69;check(ValidRequest(runtime),"shared attempt tokenless request");
            runtime.length=1;check(!ValidRequest(runtime),"shared attempt rejects body");runtime.length=0;
            runtime.revision.Data1=1;check(!ValidRequest(runtime),"shared attempt rejects token");runtime.revision={};
            SharedAttempts attempts{};attempts[0]={15,SharedAttemptStage::Exclusion};
            check(ValidSharedAttemptReply(SharedAttemptReply(attempts)),"shared attempt stage wire");
            attempts[1]={16,SharedAttemptStage::None};check(!ValidSharedAttemptReply(SharedAttemptReply(attempts)),"shared attempt PID requires stage");
            attempts[1]={0,SharedAttemptStage::Offered};check(!ValidSharedAttemptReply(SharedAttemptReply(attempts)),"shared attempt stage requires PID");
            attempts[1]={16,SharedAttemptStage(255)};check(!ValidSharedAttemptReply(SharedAttemptReply(attempts)),"shared attempt unknown stage refused");
            runtime.code=68;check(ValidRequest(runtime),"capture inventory tokenless request");
            runtime.length=1;check(!ValidRequest(runtime),"capture inventory rejects body");runtime.length=0;
            runtime.revision.Data1=1;check(!ValidRequest(runtime),"capture inventory rejects token");runtime.revision={};
            CaptureInventoryWire captureInventory{1,2,2,2,0,16588800,{3,3,0,0,0}};
            check(ValidCaptureInventoryReply(CaptureInventoryReply(captureInventory)),"two roles same capture source wire");
            captureInventory.roleSources[1]=4;check(!ValidCaptureInventoryReply(CaptureInventoryReply(captureInventory)),"distinct sources exceed capture count");
            captureInventory.roleSources[1]=0;captureInventory.active=1;check(ValidCaptureInventoryReply(CaptureInventoryReply(captureInventory)),"retired slot reservation remains counted");
            captureInventory.reservedBytes=0;check(!ValidCaptureInventoryReply(CaptureInventoryReply(captureInventory)),"missing reservation bytes refused");
            {auto reply=SharedBackdropObservationReply(15,7,true,true,true);
            check(ValidSharedBackdropObservationReply(reply)&&reply.title.size()==8,"shared observation typed live state");
            check(ValidSharedBackdropObservationReply(SharedBackdropObservationReply(0,0,false,false,false)),"shared observation released state");
            check(ValidSharedBackdropObservationReply(SharedBackdropObservationReply(15,7,false,true,false)),"shared observation quarantined state");
            check(!ValidSharedBackdropObservationReply(SharedBackdropObservationReply(0,7,false,false,false))&&!ValidSharedBackdropObservationReply(SharedBackdropObservationReply(15,0,false,false,false)),"shared observation invalid identity refused");
            check(!ValidSharedBackdropObservationReply(SharedBackdropObservationReply(15,7,true,true,false)),"shared observation live requires local source");
            reply.title.pop_back();check(!ValidSharedBackdropObservationReply(reply),"shared observation truncated refused");}
            runtime.code=64;check(!ValidRequest(runtime),"shared backdrop requires lease token");runtime.revision.Data1=1;
            check(ValidRequest(runtime),"shared backdrop exact token-only request");runtime.length=1;
            check(!ValidRequest(runtime),"shared backdrop rejects client monitor or HWND payload");runtime.length=0;runtime.revision={};
            {
            SharedBackdropWire offer{7,1920,1080,123,-2,-1920,0,0,1080,100,104,108,{3,.35f,18,.1f,.9f,1,1,1,.35f,.2f,18,16,10,1}};
            auto wire=SharedBackdropReply(offer);auto decoded=DecodeSharedBackdropReply(wire);
            check(ValidSharedBackdropReply(wire)&&wire.title.size()==116&&decoded&&decoded->generation==7&&decoded->left==-1920&&decoded->adapterHigh==-2&&decoded->revoked==108,"shared backdrop exact little-endian offer");
            check(ValidSharedBackdropReply(UiRuntimeReply(0)),"shared backdrop refusal payload");
            wire.title.pop_back();check(!ValidSharedBackdropReply(wire),"shared backdrop truncated offer refused");
            wire=SharedBackdropReply(offer);wire.token.Data1=1;check(!ValidSharedBackdropReply(wire),"shared backdrop unexpected response token refused");
            auto invalid=offer;invalid.frame=invalid.texture;check(!invalid.Valid(),"shared backdrop duplicate remote handle refused");
            invalid=offer;invalid.revoked=UINT64_MAX;check(!invalid.Valid(),"shared backdrop invalid remote handle refused");
            invalid=offer;invalid.right++;check(!invalid.Valid(),"shared backdrop inconsistent monitor bounds refused");
            invalid=offer;invalid.generation=0;check(!invalid.Valid(),"shared backdrop zero generation refused");
            invalid=offer;invalid.style[0]=std::numeric_limits<float>::infinity();check(!invalid.Valid(),"shared backdrop nonfinite style refused");
            }
            auto observedGlass=BallGlassObservationReply(10,true,true);
            check(ValidBallGlassObservationReply(observedGlass)&&!ValidBallGlassObservationReply(BallGlassObservationReply(0,true,true))&&!ValidBallGlassObservationReply(BallGlassObservationReply(10,true,false)),"ball glass observation owner and quiescence wire");
            auto glassStyle=BallGlassStyleReply({3,.35f,18,.1f,.9f,1,1,1,.35f,.2f,18,16,10,1});
            check(ValidBallGlassStyleReply(glassStyle)&&ValidBallGlassStyleReply(UiRuntimeReply(0)),"ball glass authoritative style and refusal wire");
            glassStyle.title.pop_back();check(!ValidBallGlassStyleReply(glassStyle),"ball glass rejects truncated style");
            SettingsFrame gamepadFrame{};gamepadFrame.code=uint32_t(UiRuntimeOp::GamepadPointer);gamepadFrame.length=28;
            check(!ValidRequest(gamepadFrame),"gamepad frame requires token");gamepadFrame.revision.Data1=1;
            check(ValidRequest(gamepadFrame),"gamepad 28 byte frame with generation");gamepadFrame.length=20;check(!ValidRequest(gamepadFrame),"gamepad missing slot rejected");
            gamepadFrame.length=224;check(ValidRequest(gamepadFrame),"gamepad eight sample batch");gamepadFrame.length=252;check(!ValidRequest(gamepadFrame),"gamepad oversized batch rejected");gamepadFrame.length=29;check(!ValidRequest(gamepadFrame),"gamepad partial batch rejected");
            GamepadPointerSample gamepadWire{-1,{4,1,0,0,0}};
            auto gamepadBytes=[&]{return std::string_view(reinterpret_cast<const char*>(&gamepadWire),sizeof(gamepadWire));};
            check(DecodeGamepadPointer(gamepadBytes()).has_value(),"gamepad global cancel decoded");
            gamepadWire.slot=0;check(!DecodeGamepadPointer(gamepadBytes()),"gamepad control-local cancel rejected");
            std::array<GamepadPointerSample,2> gamepadBatch{{{0,{1,1,11,190,130}},{1,{1,3,12,535,136}}}};
            auto gamepadBatchBytes=[&]{return std::string_view(reinterpret_cast<const char*>(gamepadBatch.data()),sizeof(gamepadBatch));};
            int gamepadDispatches=0;auto dispatchGamepad=[&](const auto&){++gamepadDispatches;return true;};
            check(!ApplyGamepadBatch(gamepadBatchBytes(),dispatchGamepad)&&gamepadDispatches==0,"gamepad validates sequence before any dispatch");
            gamepadBatch[1].pointer.sequence=2;
            check(ApplyGamepadBatch(gamepadBatchBytes(),dispatchGamepad)&&gamepadDispatches==2,"gamepad dispatches ordered batch");
            gamepadBatch[1].generation=2;gamepadDispatches=0;
            check(!ApplyGamepadBatch(gamepadBatchBytes(),dispatchGamepad)&&gamepadDispatches==0,"gamepad batch rejects mixed generations before dispatch");
            gamepadBatch[1].generation=1;
            gamepadBatch[0]={-1,{4,1,0,0,0}};gamepadDispatches=0;
            check(!ApplyGamepadBatch(gamepadBatchBytes(),dispatchGamepad)&&gamepadDispatches==0,"gamepad cancellation must end batch");
            auto inventory=GamepadNodesReply(0,3,true,true,false);
            AppendGamepadNode(inventory,0,0,0,{100,100,280,280},1);
            AppendGamepadNode(inventory,1,0,1,{300,20,460,68},1.5);
            AppendGamepadNode(inventory,2,2,4,{0,0,900,360},1);
            check(ValidGamepadNodesReply(inventory),"gamepad typed mixed inventory preserves disabled shield indices");
            auto badInventory=inventory;badInventory.title[4+25*2+3]=3;
            check(!ValidGamepadNodesReply(badInventory),"gamepad inventory rejects mismatched native index");
            badInventory=inventory;badInventory.title.pop_back();
            check(!ValidGamepadNodesReply(badInventory),"gamepad inventory rejects truncated geometry");
            badInventory=inventory;badInventory.state=11;
            check(!ValidGamepadNodesReply(badInventory),"gamepad inventory rejects simultaneous lease and visibility");
            runtime.code=53;check(ValidRequest(runtime),"gamepad read-only inventory frame");
            SettingsFrame reg{};reg.code=uint32_t(UiRuntimeOp::RegisterGamepadWindows);reg.length=4;
            check(!ValidRequest(reg),"gamepad registration requires token");reg.revision.Data1=1;
            check(ValidRequest(reg),"gamepad registration exact generation frame");reg.length=0;
            check(!ValidRequest(reg),"gamepad registration rejects missing generation");
            reg.code=uint32_t(UiRuntimeOp::ResumeGamepadShared);reg.length=4;reg.revision={};
            check(!ValidRequest(reg),"gamepad shared resume requires token");reg.revision.Data1=1;
            check(ValidRequest(reg),"gamepad shared resume exact generation frame");reg.length=0;
            check(!ValidRequest(reg),"gamepad shared resume rejects missing generation");
            check(ValidUiRuntimeState(UiRuntimeOp::ResumeGamepadShared,1)&&!ValidUiRuntimeState(UiRuntimeOp::ResumeGamepadShared,0),"gamepad shared resume success only");
            SettingsFrame obs{};obs.code=uint32_t(UiRuntimeOp::ObserveGamepadWindows);
            check(ValidRequest(obs),"gamepad observation read-only tokenless");obs.revision.Data1=1;check(!ValidRequest(obs),"gamepad observation rejects token");
            auto observation=GamepadObservationReply(2,1,10,2);
            AppendGamepadObservedWindow(observation,1,0,{0,0,180,180});AppendGamepadObservedWindow(observation,2,1,{300,20,460,68});
            check(ValidGamepadObservationReply(observation),"gamepad observation wire geometry");
            auto duplicateObservation=observation;duplicateObservation.title[37]=1;
            check(!ValidGamepadObservationReply(duplicateObservation),"gamepad observation duplicate handle rejected");
            observation.title.pop_back();check(!ValidGamepadObservationReply(observation),"gamepad observation truncated rejected");
            reg.code=uint32_t(UiRuntimeOp::QueryGamepadTransition);check(ValidRequest(reg),"gamepad transition token-only frame");
            reg.code=uint32_t(UiRuntimeOp::AcknowledgeGamepadRelease);reg.length=14;check(ValidRequest(reg),"gamepad release exact ticket frame");
            reg.length=13;check(!ValidRequest(reg),"gamepad release truncated ticket frame");
            auto transitionReply=GamepadTransitionReply(1,false);
            check(ValidGamepadTransitionReply(transitionReply),"gamepad idle transition wire");
            transitionReply=GamepadTransitionReply(1,false,GamepadReleaseWire{1,2,3000});
            auto releaseWire=DecodeGamepadRelease(transitionReply.title);
            check(ValidGamepadTransitionReply(transitionReply)&&releaseWire&&releaseWire->generation==1&&releaseWire->next==2&&releaseWire->deadline==3000,"gamepad release ticket wire");
            transitionReply.state=0;check(!ValidGamepadTransitionReply(transitionReply),"gamepad idle transition rejects ticket fields");
            runtime.code=46;check(ValidRequest(runtime)&&ValidUiRuntimeState(UiRuntimeOp::QueueCenterDialShow,1)&&!ValidUiRuntimeState(UiRuntimeOp::QueueCenterDialShow,3),"center Dial admission does not report visibility");
            check(ValidUiRuntimeState(UiRuntimeOp::QueryCenterDialHandoff,8)&&!ValidUiRuntimeState(UiRuntimeOp::QueryCenterDialHandoff,9),"center Dial diagnostic bounds");
            app::HybridUiActivation noCenter;check(!noCenter.QueueDial(nullptr,GetCurrentProcessId(),true)&&noCenter.DialStatus()==app::CenterDialStatus::WrongOwner,"center Dial rejects untracked caller");
            noCenter.Seal();
            check(noCenter.Confirmed()&&!noCenter.QueueDial(nullptr,GetCurrentProcessId(),true),"sealed hybrid activation remains inert");
            app::PendingHybridNavigation navigation;
            navigation.Request(true,100);
            check(!navigation.Take(200,false,true)&&navigation.Take(300,true,true)==true&&!navigation.Take(400,true,true),
                "original Settings navigation waits for confirmed release and consumes once");
            navigation.Request(false,100);
            check(!navigation.Take(2200,true,true),"expired original UI navigation discarded");
            navigation.Request(true,100);
            check(!navigation.Take(200,true,false)&&!navigation.Take(300,true,true),"unsafe navigation discarded");
            navigation.Request(true,100);navigation.Request(false,200);
            check(navigation.Take(300,true,true)==false,"latest explicit navigation wins");
            check(app::CenterDialExitAllowed(true,100,200,true,true),"center Dial confirmed exit before deadline");
            check(!app::CenterDialExitAllowed(false,100,200,true,true)&&!app::CenterDialExitAllowed(true,201,200,true,true),"center Dial live host or expired denied");
            check(!app::CenterDialExitAllowed(true,100,200,false,true)&&!app::CenterDialExitAllowed(true,100,200,true,false),"center Dial release and safety gate preserved");
            SettingsFrame arkPointer{};arkPointer.code=uint32_t(UiRuntimeOp::ArkPointer);arkPointer.length=20;
            check(!ValidRequest(arkPointer),"ark requires token");arkPointer.revision.Data1=1;
            check(ValidRequest(arkPointer),"ark exact frame");arkPointer.length=16;check(!ValidRequest(arkPointer),"ark rejects missing slot");
            ArkPointerSample arkWire{128,{1,1,20,30}};
            check(!DecodeArkPointer(std::string_view(reinterpret_cast<const char*>(&arkWire),sizeof(arkWire))),"ark rejects oversized slot");
            arkWire.slot=-1;check(DecodeArkPointer(std::string_view(reinterpret_cast<const char*>(&arkWire),sizeof(arkWire))).has_value(),"ark main slot decoded");
            runtime.code=uint32_t(UiRuntimeOp::QueryPadPresentation);check(ValidRequest(runtime),"pad query empty frame");
            SettingsFrame padPointer{};padPointer.code=uint32_t(UiRuntimeOp::PadPointer);padPointer.length=20;
            check(!ValidRequest(padPointer),"pad pointer requires token");padPointer.revision.Data1=1;
            check(ValidRequest(padPointer),"pad pointer exact framed request");padPointer.length=16;check(!ValidRequest(padPointer),"pad pointer rejects midpoint body");
            padPointer.length=160;check(ValidRequest(padPointer),"pad batch eight samples accepted");padPointer.length=180;check(!ValidRequest(padPointer),"pad oversized batch rejected");padPointer.length=21;check(!ValidRequest(padPointer),"pad partial batch rejected");
            auto padReply=PadPresentationReply(POINT{-500,100},360,260,true,false,true);
            check(ValidPadPresentationReply(padReply),"pad query hidden lease reply");padReply.state=11;check(!ValidPadPresentationReply(padReply),"pad rejects simultaneous native visibility and lease");
            auto padState=PadVisualReply(POINT{-500,100},360,260,2,true,true,false,false);
            check(ValidPadVisualReply(padState),"pad dual button reply");padState.title.back()=0;check(!ValidPadVisualReply(padState),"pad rejects pressed buttons without contacts");
            SettingsFrame pointer{};pointer.code=uint32_t(UiRuntimeOp::BallPointer);pointer.length=16;pointer.revision.Data1=1;
            check(ValidRequest(pointer),"ball pointer exact framed request");
            pointer.length=17;check(!ValidRequest(pointer),"ball pointer rejects oversized body");
            BallPointerSample sample{1,1,500,500};
            check(DecodeBallPointer(std::string_view(reinterpret_cast<char*>(&sample),sizeof(sample))).has_value(),"ball pointer decode");
            app::BallPresentationInput visual;input::BallConfig config;
            visual.Start(config,{500,500},{0,0,1200,1000},1);
            check(visual.Apply(sample,1000,400)&&visual.Deadline()==1200,"ball presentation down schedules native hold");
            visual.Tick(1200);check((visual.Snapshot().state&5)==5,"native hold opens presentation wheel");
            check(visual.Apply({2,2,500,420},1201,400)&&uint8_t(visual.Snapshot().title[8])==1,"native selection feedback");
            check(!visual.Apply({2,2,500,420},1202,400),"stale pointer sequence rejected");
            check(visual.Apply({3,3,500,420},1203,400)&&visual.Snapshot().state==0,"release closes wheel without dispatch");
            check(visual.Apply({1,4,500,500},1300,400)&&visual.Apply({2,5,550,500},1301,400)&&(visual.Snapshot().state&2),"native drag visual state");
            check(visual.Apply({4,6,0,0},1302,400)&&visual.Snapshot().state==0,"native pointer cancel releases");
            visual.Stop();check(!visual.Active()&&!visual.Deadline(),"presentation stop clears deadlines");
            visual.Start(config,{500,500},{0,0,1000,1000},1,[](POINT p){
                return p.x>=1000?std::pair{RECT{1000,0,2200,1200},1.5}:std::pair{RECT{0,0,1000,1000},1.};
            });
            check(visual.Apply({1,1,500,500},2000,400)&&visual.Apply({5,2,510,500},2050,400)&&!visual.Deadline(),"two contacts cancel hold deadline");
            visual.Tick(2400);check(visual.Snapshot().state==3,"two contact state no wheel");
            check(visual.Apply({6,3,1110,500},2401,400),"two contact cross monitor move");
            LONG movedX{};auto moved=visual.Snapshot();std::memcpy(&movedX,moved.title.data(),4);
            check(movedX==1165,"cross monitor constraint uses destination scale");
            check(visual.Apply({7,4,1210,500},2402,400)&&visual.Snapshot().state==0&&!visual.Deadline(),"two contact end releases");
            check(!visual.Apply({2,5,1210,500},2403,400),"remaining contact cannot resume single gesture");
            visual.Stop();
            // Reuse the same momentum implementation as BallWindow, with a
            // deterministic native clock and monitor bounds.
            auto visualX=[&](){LONG x{};auto s=visual.Snapshot();std::memcpy(&x,s.title.data(),4);return x;};
            visual.Start(config,{500,500},{0,0,1600,1000},1);
            check(visual.Apply({1,1,500,500},3000,400)&&visual.Apply({2,2,550,500},3016,400)&&visual.Apply({3,3,600,500},3032,400),"momentum drag release admitted");
            check(visual.Deadline()==3048&&visualX()==600,"momentum starts on release");
            visual.Tick(3047);check(visualX()==600&&visual.Deadline()==3048,"momentum waits until deadline");
            visual.Tick(3048);check(visualX()>600&&visual.Deadline()==3064,"momentum advances and rearms");
            for(uint64_t t=3064;t<4000&&visual.Deadline();t+=16)visual.Tick(t);
            check(!visual.Deadline()&&visualX()>600,"momentum decays and disarms");
            auto resting=visualX();visual.Tick(5000);check(visualX()==resting,"idle momentum has no residual movement");
            visual.Start(config,{500,500},{0,0,1600,1000},1);
            visual.Apply({1,1,500,500},5100,400);visual.Apply({2,2,550,500},5116,400);visual.Apply({3,3,600,500},5132,400);
            check(visual.Apply({1,4,600,500},5148,400)&&visualX()==600&&visual.Deadline()==5348,"new touch cancels inertia before queued tick");
            check(visual.Apply({4,5,0,0},5149,400)&&!visual.Deadline(),"cancel clears hold and momentum deadline");
            visual.Start(config,{500,500},{0,0,720,1000},1);
            visual.Apply({1,1,500,500},6000,400);visual.Apply({2,2,550,500},6016,400);visual.Apply({3,3,600,500},6032,400);
            visual.Tick(6048);check(visualX()==610&&!visual.Deadline(),"momentum stops at monitor boundary");
            visual.Start(config,{500,500},{0,0,1600,1000},1);
            visual.Apply({1,1,500,500},7000,400);visual.Apply({2,2,550,500},7016,400);visual.Apply({3,3,550,500},7200,400);
            check(!visual.Deadline(),"stationary hold before release has no inertia");
            visual.Start(config,{500,500},{0,0,1600,1000},1);
            visual.Apply({1,1,500,500},7300,400);visual.Apply({2,2,550,500},7316,400);visual.Apply({3,3,600,500},7332,400);
            visual.Stop();resting=visualX();visual.Tick(7348);
            check(!visual.Active()&&!visual.Deadline()&&visualX()==resting,"lease stop cancels queued inertial tick");
            auto grant=BallPresentationReply(POINT{-800,345},true,false,false,true);
            check(!ValidBallGrantReply(grant),"ball grant requires token");
            grant.token.Data1=1;check(ValidBallGrantReply(grant),"ball grant valid");
            grant.state=11;check(!ValidBallGrantReply(grant),"ball grant rejects visible native surface");
            {
                using namespace input;
                RawPresentationSample padSample{1,1,7,-450,180};
                std::string wire(reinterpret_cast<const char*>(&padSample),sizeof(padSample));
                auto decoded=DecodeRawPresentationSample(wire);
                check(decoded&&decoded->id==7&&decoded->x==-450&&decoded->sequence==1,"raw pad wire accepts signed coordinates and identity");
                check(!DecodeRawPresentationSample(wire.substr(1))&&!ValidRawPresentationSample({4,1,7,0,0})&&!ValidRawPresentationSample({1,1,65536,0,0}),"raw pad rejects malformed wire");
                app::PadPresentationInput pad;
                PadConfig padConfig;padConfig.gestures[{5,PadGesture::Right}].enabled=true;padConfig.gestures[{5,PadGesture::Right}].command=L"fixture";
                auto start=[&]{return pad.Start(padConfig,{-500,100},{-1000,0,1000,1000},1);};
                check(start()&&!pad.Deadline()&&pad.Snapshot().contacts==0,"pad presentation idle has no deadline");
                uint32_t seq=0;bool ok=true;
                for(uint32_t i=1;i<=5;++i)ok=ok&&pad.Apply({1,++seq,i,-500+int32_t(i)*30,180},1000+i);
                check(ok&&pad.Snapshot().contacts==5,"pad five independent native contacts");
                for(uint32_t i=1;i<=5;++i)ok=ok&&pad.Apply({2,++seq,i,-440+int32_t(i)*30,180},1040+i);
                for(uint32_t i=1;i<=5;++i)ok=ok&&pad.Apply({3,++seq,i,-440+int32_t(i)*30,180},1100+i);
                auto padVisual=pad.Snapshot();
                check(ok&&padVisual.contacts==0&&padVisual.feedback&&padVisual.feedback->kind==PadEventKind::Gesture&&padVisual.feedback->gesture==PadGesture::Right&&padVisual.feedback->fingers==5,"pad five-finger native swipe padVisual feedback");
                check(start()&&pad.Apply({1,1,1,-400,340},2000)&&pad.Apply({1,2,2,-220,340},2001)&&pad.Snapshot().left&&pad.Snapshot().right,"pad independent left right padVisual ownership");
                check(pad.Apply({3,3,1,-400,340},2002)&&!pad.Snapshot().left&&pad.Snapshot().right,"pad releasing left does not release right");
                check(pad.Apply({4,4,0,0,0},2003)&&!pad.Active()&&!pad.Snapshot().right&&!pad.Deadline()&&!pad.Apply({1,5,3,-400,340},2004),"pad cancel clears all feedback and prevents restart");
                check(start()&&pad.Apply({1,1,10,-450,110},3000)&&pad.Apply({2,2,10,-400,140},3001)&&pad.Snapshot().position.x==-450&&pad.Snapshot().position.y==130,"pad geometry drag native model");
                check(!pad.Apply({2,4,10,-380,140},3002)&&!pad.Active()&&!pad.Snapshot().geometry,"pad skipped sequence fails closed");
                check(start()&&!pad.Apply({2,1,22,-400,180},3100)&&!pad.Active(),"pad orphan move fails closed");
                check(start()&&pad.Apply({1,1,22,-400,180},3200)&&!pad.Apply({1,2,22,-400,180},3201)&&!pad.Active(),"pad duplicate ID fails closed");
                check(start(),"pad overflow fixture starts");
                ok=true;for(uint32_t i=1;i<=5;++i)ok=ok&&pad.Apply({1,i,i,-500+int32_t(i)*20,180},3300+i);
                check(ok&&!pad.Apply({1,6,6,-380,180},3306)&&!pad.Active()&&pad.Snapshot().contacts==0,"pad sixth surface contact revokes padVisual scope");
                check(pad.Start(padConfig,{-500,100},{-1000,0,0,1000},1,[](POINT p){
                    return p.x>=0?std::pair{RECT{0,0,2000,1200},1.5}:std::pair{RECT{-1000,0,0,1000},1.};
                }),"pad mixed DPI fixture start");
                check(pad.Apply({1,1,31,-450,110},3500)&&pad.Apply({2,2,31,200,210},3501)&&
                    pad.Snapshot().position.x==125&&pad.Snapshot().position.y==195,"pad cross monitor preserves DIP grip offset");
                check(pad.Apply({3,3,31,200,210},3502)&&!pad.Snapshot().geometry,"pad mixed DPI drag release");
                pad.Stop();
            }
            {
                using namespace input;
                app::ArkPresentationInput arkPresentation;
                ArkProfile arkVisualProfile;arkVisualProfile.enabled=true;
                auto startArk=[&]{return arkPresentation.Start(arkVisualProfile,{500,500},{0,0,1500,1000},1);};
                check(startArk()&&!arkPresentation.Deadline()&&!arkPresentation.State().Expanded(),"ark presentation idle collapsed");
                check(ValidArkVisualReply(arkPresentation.Reply()),"ark visual exact count and hidden slots");
                auto malformedArk=arkPresentation.Reply();malformedArk.title.pop_back();check(!ValidArkVisualReply(malformedArk),"ark visual rejects truncated slot");
                check(arkPresentation.Apply(-1,{1,1,525,525},1000,400)&&arkPresentation.Apply(-1,{3,2,525,525},1010,400)&&arkPresentation.State().Expanded(),"ark native main tap opens menu");
                check(arkPresentation.Apply(0,{1,3,360,450},1020,400)&&arkPresentation.Apply(0,{3,4,360,450},1030,400)&&!arkPresentation.State().Expanded(),"ark bubble tap visual collapse");
                check(startArk()&&arkPresentation.Apply(-1,{1,1,525,525},2000,400)&&arkPresentation.Deadline()==2200,"ark native hold deadline");
                arkPresentation.Tick(2200);
                check(arkPresentation.State().Profile().allPinned&&arkPresentation.State().Visible(0),"ark native hold pins all bubbles");
                check(arkPresentation.Apply(-1,{3,2,525,525},2201,400)&&arkPresentation.State().Profile().allPinned,"ark hold release keeps pin state");
                check(arkPresentation.Apply(0,{1,3,360,450},2300,400)&&arkPresentation.Apply(0,{3,4,360,450},2310,400)&&
                    arkPresentation.Apply(0,{1,5,360,450},2320,400)&&arkPresentation.Apply(0,{3,6,360,450},2330,400)&&arkPresentation.State().Held()==0,"ark visual held slot from pinned double tap");
                check(arkPresentation.Apply(0,{1,7,360,450},2340,400)&&arkPresentation.Apply(0,{3,8,360,450},2350,400)&&
                    arkPresentation.Apply(0,{1,9,360,450},2360,400)&&arkPresentation.Apply(0,{3,10,360,450},2370,400)&&arkPresentation.State().Held()==-1,"ark visual double tap releases held slot");
                check(startArk()&&arkPresentation.Apply(-1,{1,1,525,525},3000,400)&&arkPresentation.Apply(-1,{5,2,535,525},3010,400)&&
                    arkPresentation.Apply(-1,{6,3,635,575},3020,400)&&arkPresentation.State().Position().x==600&&arkPresentation.State().Position().y==550,"ark two finger main drag");
                check(arkPresentation.Apply(-1,{7,4,635,575},3030,400)&&!arkPresentation.Deadline(),"ark two finger release idle");
                check(startArk()&&arkPresentation.Apply(-1,{1,1,525,525},4000,400)&&!arkPresentation.Apply(0,{2,2,370,450},4010,400)&&!arkPresentation.Active(),"ark foreign slot revokes gesture scope");
                check(startArk()&&!arkPresentation.Apply(0,{1,1,370,450},5000,400)&&!arkPresentation.Active(),"ark hidden bubble cannot acquire input");
                check(startArk()&&arkPresentation.Apply(-1,{1,1,525,525},6000,400)&&!arkPresentation.Apply(-1,{2,3,560,525},6010,400)&&!arkPresentation.Deadline(),"ark sequence gap revokes state");
                arkPresentation.Stop();
            }
            {
                using namespace input;
                {
                    using namespace touchtoys::ui;
                    std::array<bool,4> existsNode{true,true,false,true},visibleNode{true,true,false,true};
                    std::array<bool,4> releaseNode{true,true,true,true};
                    std::array<bool,4> failShow{};int hideCalls=0,showCalls=0;
                    auto exists=[&](size_t i){return existsNode[i];};
                    auto hide=[&](size_t i){++hideCalls;visibleNode[i]=false;};
                    auto hidden=[&](size_t i){return !visibleNode[i]&&releaseNode[i];};
                    auto show=[&](size_t i){++showCalls;if(failShow[i])return false;visibleNode[i]=true;return true;};
                    auto visible=[&](size_t i){return visibleNode[i];};
                    releaseNode[1]=false;
                    check(!HidePresentationSet(4,exists,hide,hidden)&&hideCalls==3&&!visibleNode[3],"gamepad hides every node even when a release fails");
                    check(!RestorePresentationSet(4,exists,show,visible,hide,hidden)&&showCalls==0,"gamepad restore rejects uncertain release before showing anything");
                    releaseNode[1]=true;
                    check(HidePresentationSet(4,exists,hide,hidden),"gamepad all existing nodes confirmed hidden");
                    failShow[3]=true;
                    check(!RestorePresentationSet(4,exists,show,visible,hide,hidden)&&!visibleNode[0]&&!visibleNode[1]&&!visibleNode[3],"gamepad partial show rolls back whole set");
                    failShow[3]=false;
                    check(RestorePresentationSet(4,exists,show,visible,hide,hidden)&&visibleNode[0]&&visibleNode[1]&&visibleNode[3]&&!visibleNode[2],"gamepad restores exact existing node set");
                    check(!HidePresentationSet(0,exists,hide,hidden)&&!RestorePresentationSet(0,exists,show,visible,hide,hidden),"gamepad empty set is not evidence");
                }
                {
                    using namespace touchtoys::app;
                    input::GamepadConfig layoutConfig;
                    layoutConfig.showSelector=true;
                    auto other=layoutConfig.layouts[0];other.name=L"Other";
                    auto bound=other;bound.target=L"example.exe";
                    layoutConfig.layouts.push_back(bound);layoutConfig.layouts.push_back(other);
                    layoutConfig.layouts[0].shields.resize(3);layoutConfig.layouts[0].shields[1].enabled=true;
                    const auto plan=GamepadPresentationNodes(layoutConfig,0);
                    check(plan&&plan->size()==5&&(*plan)[3]==GamepadNodeKey{GamepadNodeRole::Selector,0,3}&&(*plan)[4]==GamepadNodeKey{GamepadNodeRole::Shield,1,5},"gamepad auxiliary slots retain config and native indices");
                    check(plan&&GamepadPresentationNodePresence(*plan,7,[](size_t i){return i<4||i==5;}),"gamepad node inventory permits disabled shield placeholders");
                    check(plan&&!GamepadPresentationNodePresence(*plan,7,[](size_t i){return i<4;})&&!GamepadPresentationNodePresence(*plan,7,[](size_t){return true;}),"gamepad inventory rejects missing and unexpected HWNDs");
                    check(!GamepadPresentationNodes(layoutConfig,1)&&NextGlobalGamepadLayout(layoutConfig,0)==2&&NextGlobalGamepadLayout(layoutConfig,2)==0,"gamepad layout cycle excludes bound targets");
                    auto tooMany=layoutConfig;tooMany.layouts[0].controls.resize(128);
                    check(!GamepadPresentationNodes(tooMany,0),"gamepad auxiliary slots count toward capacity");
                    auto workFor=[](POINT){return RECT{-1600,0,0,1000};};
                    auto scaleFor=[](POINT){return 1.5;};
                    const auto prepared=GamepadPrepareLayout(layoutConfig,0,POINT{-500,100},workFor,scaleFor);
                    check(prepared&&prepared->size()==5&&(*prepared)[0].rect.right-(*prepared)[0].rect.left==270&&(*prepared)[3].rect.right-(*prepared)[3].rect.left==240,"gamepad prepared controls and selector use shared native DPI placement");
                    check(prepared&&std::all_of(prepared->begin(),prepared->end(),[](const auto& g){return g.rect.left>=-1600&&g.rect.right<=0&&g.rect.top>=0&&g.rect.bottom<=1000;}),"gamepad prepared nodes stay within negative monitor work area");
                    check(!GamepadPrepareLayout(layoutConfig,1,POINT{-500,100},workFor,scaleFor),"gamepad refuses geometry for bound layout");
                    check(!GamepadPrepareLayout(layoutConfig,0,POINT{-500,100},workFor,[](POINT){return 0.;}),"gamepad invalid monitor scale rejected");
                    GamepadLayoutTransition transition;
                    check(transition.Start(layoutConfig,0)&&transition.Generation()==1&&transition.Idle(),"gamepad transition begins idle");
                    check(transition.ContactDown(1,11,false,{20,20},1)&&transition.ContactDown(1,12,true,{300,100},1)&&transition.ContactUp(layoutConfig,1,12,{301,100})&&transition.Pending()==2&&!transition.Idle(),"gamepad selector defers switch while other contact remains");
                    check(!transition.BeginRelease(1000)&&transition.Current()==0,"gamepad refuses release with old contact");
                    check(transition.ContactUp(layoutConfig,1,11,{20,20})&&transition.Idle(),"gamepad last old contact released");
                    auto ticket=transition.BeginRelease(1000);
                    check(ticket&&ticket->generation==1&&ticket->next==2&&transition.ReleaseDeadline()==3000&&!transition.BeginRelease(1001),"gamepad exact one-shot release ticket");
                    check(ticket&&transition.AcknowledgeRelease(layoutConfig,*ticket,1002,true,true)&&transition.Current()==2&&transition.Generation()==2&&!transition.Pending()&&!transition.ReleaseDeadline(),"gamepad commits validated next layout generation");
                    check(!transition.ContactDown(1,13,false,{30,30},1)&&!transition.Active(),"gamepad stale-generation input revokes scope");
                    check(transition.Start(layoutConfig,0)&&transition.ContactDown(1,14,true,{300,100},1.5)&&transition.ContactMove(1,14,{312,100})&&transition.ContactUp(layoutConfig,1,14,{300,100})&&!transition.Pending(),"gamepad selector movement cannot become a tap again");
                    check(transition.ContactDown(1,15,true,{300,100},1)&&transition.ContactUp(layoutConfig,1,15,{300,100})&&transition.Pending()==2,"gamepad fresh selector tap");
                    auto prepareRelease=[&]{
                        return transition.Start(layoutConfig,0)&&transition.ContactDown(1,20,true,{300,100},1)&&transition.ContactUp(layoutConfig,1,20,{300,100});
                    };
                    check(prepareRelease(),"gamepad release preparation");
                    ticket=transition.BeginRelease(2000);
                    check(ticket&&!transition.AcknowledgeRelease(layoutConfig,*ticket,2001,false,true)&&!transition.Active(),"gamepad rejects uncertain old window release");
                    check(prepareRelease(),"gamepad prepare geometry rejection");
                    ticket=transition.BeginRelease(2000);
                    check(ticket&&!transition.AcknowledgeRelease(layoutConfig,*ticket,2001,true,false)&&!transition.Active(),"gamepad rejects unprepared new geometry");
                    check(prepareRelease(),"gamepad prepare stale ticket rejection");
                    ticket=transition.BeginRelease(2000);
                    auto wrong=*ticket;wrong.generation=2;
                    check(!transition.AcknowledgeRelease(layoutConfig,wrong,2001,true,true)&&!transition.Active(),"gamepad rejects wrong release generation");
                    check(prepareRelease(),"gamepad prepare release timeout");
                    ticket=transition.BeginRelease(2000);
                    check(ticket&&!transition.ExpireRelease(3999)&&transition.ExpireRelease(4000)&&!transition.Active()&&!transition.ReleaseDeadline(),"gamepad release timeout revokes scope");
                    check(prepareRelease(),"gamepad prepare acknowledgement replay");
                    ticket=transition.BeginRelease(2000);
                    check(ticket&&transition.AcknowledgeRelease(layoutConfig,*ticket,2001,true,true)&&!transition.AcknowledgeRelease(layoutConfig,*ticket,2002,true,true)&&!transition.Active(),"gamepad consumed release ticket rejects replay");
                    transition.Stop();check(!transition.Active()&&!transition.Pending()&&transition.Idle(),"gamepad layout cancellation clears pending switch");
                    auto noSelector=layoutConfig;noSelector.showSelector=false;
                    check(transition.Start(noSelector,0)&&!transition.ContactDown(1,16,true,{300,100},1)&&!transition.Active(),"gamepad rejects selector on layout without selector");
                    auto single=layoutConfig;single.layouts.resize(1);
                    check(transition.Start(single,0)&&transition.ContactDown(1,17,true,{300,100},1)&&transition.ContactUp(single,1,17,{300,100})&&!transition.Pending(),"gamepad single global layout selector no-op");
                }
                app::GamepadPresentationInput gamepadVisual;
                GamepadConfig gamepadFixture;
                auto layout=gamepadFixture.layouts[0];
                layout.controls[0].centerTap.enabled=true;layout.controls[0].centerTap.command=L"fixture";
                layout.controls[0].centerDouble.enabled=true;layout.controls[0].centerDouble.command=L"fixture";
                RECT work{0,0,1600,1000};
                std::vector<app::GamepadPresentationInput::Geometry> geometry{
                    {{100,100,280,280},work,1},{{500,100,572,172},work,1},{{650,100,722,172},work,1}};
                auto startGamepad=[&]{return gamepadVisual.Start(layout,geometry,true);};
                auto sampleGamepad=[&](size_t slot,uint32_t phase,uint32_t seq,uint32_t id,int x,int y,uint64_t now){
                    return gamepadVisual.Apply(slot,{phase,seq,id,x,y},now);
                };
                check(startGamepad()&&!gamepadVisual.Deadline(),"gamepad visual idle no deadline");
                check(ValidGamepadVisualReply(gamepadVisual.Reply(0)),"gamepad complete visual reply");
                auto badGamepad=gamepadVisual.Reply(0);badGamepad.title.pop_back();check(!ValidGamepadVisualReply(badGamepad),"gamepad truncated visual rejected");
                check(sampleGamepad(0,1,1,11,190,130,1000)&&sampleGamepad(1,1,2,12,535,136,1001)&&sampleGamepad(2,1,3,13,685,136,1002)&&
                    gamepadVisual.Snapshot()[0].direction==0&&gamepadVisual.Snapshot()[1].direction==0&&gamepadVisual.Snapshot()[2].direction==0,"gamepad stick and two buttons independently pressed");
                check(sampleGamepad(0,2,4,11,260,190,1010)&&gamepadVisual.Snapshot()[0].direction==2&&
                    gamepadVisual.Snapshot()[0].dx>49&&gamepadVisual.Snapshot()[0].dx<51&&gamepadVisual.Snapshot()[1].pressed,"gamepad analog thumb clamped with independent button");
                check(sampleGamepad(1,3,5,12,535,136,1011)&&!gamepadVisual.Snapshot()[1].pressed&&gamepadVisual.Snapshot()[0].pressed&&gamepadVisual.Snapshot()[2].pressed,"gamepad independent button release");
                check(sampleGamepad(0,3,6,11,260,190,1012)&&sampleGamepad(2,3,7,13,685,136,1013)&&
                    !gamepadVisual.Snapshot()[0].pressed&&!gamepadVisual.Snapshot()[2].pressed,"gamepad release clears all");
                check(startGamepad()&&sampleGamepad(1,1,1,21,535,136,2000)&&sampleGamepad(1,2,2,21,685,136,2001)&&
                    !gamepadVisual.Snapshot()[1].pressed&&gamepadVisual.Snapshot()[2].pressed,"gamepad slide transfers button ownership");
                check(sampleGamepad(1,2,3,21,600,250,2002)&&!gamepadVisual.Snapshot()[2].pressed&&sampleGamepad(1,2,4,21,535,136,2003)&&gamepadVisual.Snapshot()[1].pressed,"gamepad slide leaves and reenters");
                check(sampleGamepad(1,3,5,21,535,136,2004)&&!gamepadVisual.Snapshot()[1].pressed,"gamepad slide release");
                check(startGamepad()&&sampleGamepad(0,1,1,31,190,190,3000)&&sampleGamepad(0,3,2,31,190,190,3010)&&
                    gamepadVisual.Deadline()==3410,"gamepad center tap deadline");
                gamepadVisual.Tick(3410);check(gamepadVisual.Feedback()&&gamepadVisual.Feedback()->kind==GamepadEventKind::CenterTap&&!gamepadVisual.Deadline(),"gamepad delayed center single tap");
                check(startGamepad()&&sampleGamepad(0,1,1,31,190,190,4000)&&sampleGamepad(0,3,2,31,190,190,4010)&&
                    sampleGamepad(0,1,3,32,190,190,4100)&&sampleGamepad(0,3,4,32,190,190,4110)&&gamepadVisual.Feedback()&&
                    gamepadVisual.Feedback()->kind==GamepadEventKind::CenterDouble&&!gamepadVisual.Deadline(),"gamepad center double tap cancels single");
                check(startGamepad()&&sampleGamepad(1,1,1,41,535,136,5000)&&sampleGamepad(0,1,2,42,170,190,5001)&&sampleGamepad(0,1,3,43,210,190,5002)&&
                    !gamepadVisual.Snapshot()[0].pressed&&!gamepadVisual.Snapshot()[1].pressed,"gamepad two touch geometry cancels output indicators");
                check(sampleGamepad(0,2,4,42,270,240,5003)&&sampleGamepad(0,2,5,43,310,240,5004)&&gamepadVisual.Snapshot()[0].geometry.rect.left==200&&
                    gamepadVisual.Snapshot()[0].geometry.rect.top==150,"gamepad two touch movement");
                check(sampleGamepad(0,3,6,42,270,240,5005)&&sampleGamepad(0,3,7,43,310,240,5006)&&sampleGamepad(1,3,8,41,535,136,5007)&&
                    sampleGamepad(2,1,9,44,685,136,5008)&&gamepadVisual.Snapshot()[2].pressed,"gamepad all contacts lift before fresh gesture");
                check(sampleGamepad(0,4,10,0,0,0,5009)&&!gamepadVisual.Active()&&!gamepadVisual.Snapshot()[2].pressed&&!gamepadVisual.Deadline(),"gamepad cancel clears all indicators");
                check(startGamepad()&&sampleGamepad(1,1,1,51,535,136,6000)&&!sampleGamepad(2,2,2,51,685,136,6001)&&!gamepadVisual.Active(),"gamepad foreign slot revokes scope");
                check(startGamepad()&&!sampleGamepad(0,1,1,61,100,100,7000)&&!gamepadVisual.Active(),"gamepad circular transparent corner rejected");
                gamepadVisual.Stop();
                {
                    using namespace touchtoys::app;
                    const auto a=reinterpret_cast<HWND>(UINT_PTR(1)),b=reinterpret_cast<HWND>(UINT_PTR(2));
                    std::vector<GamepadExpectedNode> expected{{GamepadNodeRole::Control,{0,0,180,180}},{GamepadNodeRole::Shield,{0,300,400,600}}};
                    std::vector<GamepadHostNode> found{{a,GamepadNodeRole::Control,{0,0,180,180},false},{b,GamepadNodeRole::Shield,{0,300,400,600},false}};
                    GamepadWindowRegistration registration;
                    auto enumerate=[&](DWORD pid)->std::optional<std::vector<GamepadHostNode>>{if(pid!=10)return {};return found;};
                    auto exists=[&](HWND h){return h==a||h==b;};
                    check(GamepadHostNodesMatch(found,expected),"gamepad exact hidden host node set");
                    found[0].visible=true;check(!registration.Register(10,1,expected,enumerate),"gamepad visible node registration denied");found[0].visible=false;
                    found[1].role=GamepadNodeRole::Control;check(!GamepadHostNodesMatch(found,expected),"gamepad mismatched node role denied");found[1].role=GamepadNodeRole::Shield;
                    found[1].rect.left=1;check(!GamepadHostNodesMatch(found,expected),"gamepad wrong host rectangle denied");found[1].rect.left=0;
                    check(!registration.Register(11,1,expected,enumerate)&&registration.Register(10,1,expected,enumerate)&&registration.Registered(10,1),"gamepad registration exact owner and generation");
                    check(!registration.Register(10,1,expected,enumerate)&&!registration.Registered(10,2),"gamepad registration replay and stale generation denied");
                    check(registration.SharedNodes(10,1,true,enumerate).has_value()&&!registration.SharedNodes(10,2,true,enumerate),"gamepad shared exact registered generation inventory");
                    auto originalFound=found;
                    found[0].visible=true;
                    check(!registration.SharedNodes(10,1,true,enumerate)&&registration.SharedNodes(10,1,false,enumerate).has_value(),"gamepad shared hidden admission versus live observation");
                    found=originalFound;found[0].rect.left++;
                    check(!registration.SharedNodes(10,1,true,enumerate)&&registration.SharedNodes(10,1,false,enumerate).has_value(),"gamepad shared initial geometry exact");
                    found=originalFound;found[1]=found[0];
                    check(!registration.SharedNodes(10,1,true,enumerate),"gamepad shared duplicate cannot replace shield");
                    found=originalFound;found[1].role=GamepadNodeRole::Selector;
                    check(!registration.SharedNodes(10,1,false,enumerate),"gamepad shared role replacement refused");
                    found=originalFound;
                    auto identity=registration.GlassIdentity(10,1,enumerate);
                    check(identity&&identity->count==1&&!registration.GlassIdentity(10,2,enumerate),"gamepad glass registered generation excludes shield from render count");
                    std::reverse(found.begin(),found.end());auto reordered=registration.GlassIdentity(10,1,enumerate);
                    check(reordered&&identity&&reordered->fingerprint==identity->fingerprint,"gamepad glass identity order independent");std::reverse(found.begin(),found.end());
                    found[1].hwnd=reinterpret_cast<HWND>(UINT_PTR(3));check(!registration.GlassIdentity(10,1,enumerate),"gamepad glass rejects replaced shield HWND");found[1].hwnd=b;
                    found[0].rect.left=1;check(!registration.GlassIdentity(10,1,enumerate),"gamepad glass rejects changed hidden geometry");found[0].rect.left=0;
                    found[0].visible=true;check(!registration.GlassIdentity(10,1,enumerate),"gamepad glass requires hidden nodes");found[0].visible=false;
                    auto tooMany=found;for(unsigned j=3;j<=10;++j)tooMany.push_back({reinterpret_cast<HWND>(UINT_PTR(j)),GamepadNodeRole::Control,{0,0,100,100},false});
                    check(!GamepadGlassInventory(tooMany),"gamepad glass rejects more than eight visual nodes");
                    check(!registration.Observe(10,1,enumerate),"gamepad observation requires visible registered windows");
                    found[0].visible=found[1].visible=true;
                    check(registration.Observe(10,1,enumerate).has_value()&&!registration.Observe(10,2,enumerate),"gamepad observation exact visible generation");
                    found[0].hwnd=b;check(!registration.Observe(10,1,enumerate),"gamepad observation rejects duplicate HWND");found[0].hwnd=a;
                    check(!registration.ConfirmReleased(10,1,enumerate,exists),"gamepad release requires captured HWND destruction");
                    auto none=[](HWND){return false;};
                    check(!registration.ConfirmReleased(10,1,enumerate,none),"gamepad release rejects replacement window remaining");
                    found.clear();
                    check(!registration.ConfirmReleased(11,1,enumerate,none)&&!registration.ConfirmReleased(10,2,enumerate,none)&&registration.ConfirmReleased(10,1,enumerate,none)&&!registration.Registered(10,1),"gamepad release exact owner generation and empty set");
                }
                // Selector and ordinary controls use the same raw transport.
                GamepadConfig switchConfig;switchConfig.showSelector=true;
                switchConfig.layouts.push_back(switchConfig.layouts[0]);
                switchConfig.layouts[1].controls.resize(1);
                const app::GamepadPresentationInput::Geometry selectorGeometry{{300,20,460,68},work,1};
                auto startSwitch=[&]{return gamepadVisual.StartLayout(switchConfig,0,geometry,selectorGeometry);};
                auto sendSwitch=[&](int slot,uint32_t phase,uint32_t sequence,uint32_t id,int x,int y,uint32_t generation,uint64_t now){
                    return gamepadVisual.ApplyGeneration({slot,{phase,sequence,id,x,y},generation},now);
                };
                check(startSwitch()&&gamepadVisual.Generation()==1,"gamepad integrated selector initial generation");
                check(sendSwitch(0,1,1,11,190,130,1,1000)&&sendSwitch(3,1,2,12,330,40,1,1001)&&gamepadVisual.SelectorPressed(),"gamepad selector shares control contact transport");
                check(sendSwitch(3,3,3,12,330,40,1,1002)&&!gamepadVisual.ReleaseTicket()&&gamepadVisual.Snapshot()[0].pressed,"gamepad selector waits for held stick");
                check(sendSwitch(0,3,4,11,190,130,1,1003)&&gamepadVisual.ReleaseTicket()&&gamepadVisual.Deadline()==3003&&!gamepadVisual.Snapshot()[0].pressed,"gamepad last touch releases layout with deadline");
                auto release=*gamepadVisual.ReleaseTicket();
                std::vector<app::GamepadPresentationInput::Geometry> nextGeometry{geometry[0]};
                check(gamepadVisual.AcknowledgeLayout(release,1004,true,nextGeometry,selectorGeometry)&&gamepadVisual.Generation()==2&&gamepadVisual.Snapshot().size()==1,"gamepad integrated commit recreates control model");
                check(sendSwitch(0,1,1,13,190,130,2,1005)&&gamepadVisual.Snapshot()[0].pressed,"gamepad new generation starts new sequence");
                check(!sendSwitch(0,2,2,13,190,130,1,1006)&&!gamepadVisual.Active(),"gamepad integrated stale generation revokes");
                check(startSwitch()&&sendSwitch(3,1,1,21,330,40,1,2000)&&sendSwitch(3,3,2,21,330,40,1,2001),"gamepad integrated second switch");
                release=*gamepadVisual.ReleaseTicket();
                check(!gamepadVisual.AcknowledgeLayout(release,2002,false,nextGeometry,selectorGeometry)&&!gamepadVisual.Active(),"gamepad integrated uncertain HWND release denied");
                check(startSwitch()&&sendSwitch(3,1,1,22,330,40,1,3000)&&sendSwitch(3,3,2,22,330,40,1,3001),"gamepad integrated timeout setup");
                gamepadVisual.Tick(5001);check(!gamepadVisual.Active(),"gamepad integrated release deadline revokes");
                check(startSwitch()&&sendSwitch(3,1,1,23,330,40,1,6000)&&sendSwitch(3,2,2,23,350,40,1,6001)&&sendSwitch(3,3,3,23,330,40,1,6002)&&!gamepadVisual.ReleaseTicket(),"gamepad integrated selector drag not tap");
                check(!sendSwitch(3,1,4,24,800,800,1,6003)&&!gamepadVisual.Active(),"gamepad integrated selector outside rectangle denied");
                gamepadVisual.Stop();
                switchConfig.layouts[0].shields={{false},{true},{false},{true}};
                const std::vector<app::GamepadPresentationInput::Geometry> shields{{{0,300,300,600},work,1},{{300,300,600,600},work,1}};
                auto startShields=[&]{return gamepadVisual.StartLayout(switchConfig,0,geometry,selectorGeometry,{},shields);};
                check(!gamepadVisual.StartLayout(switchConfig,0,geometry,selectorGeometry),"gamepad refuses missing shield geometry");
                check(startShields()&&sendSwitch(4,1,1,31,50,400,1,7000)&&sendSwitch(5,1,2,32,350,400,1,7001),"gamepad passive compact shield slots skip disabled config indices");
                check(!gamepadVisual.Feedback()&&!gamepadVisual.Snapshot()[0].pressed&&!gamepadVisual.Snapshot()[1].pressed,"gamepad shield never emits control action");
                check(sendSwitch(3,1,3,33,330,40,1,7002)&&sendSwitch(3,3,4,33,330,40,1,7003)&&!gamepadVisual.ReleaseTicket(),"gamepad selector waits for both shield contacts");
                check(sendSwitch(4,2,5,31,700,700,1,7004)&&sendSwitch(4,3,6,31,700,700,1,7005)&&!gamepadVisual.ReleaseTicket(),"gamepad shield capture retains original slot outside rectangle");
                check(sendSwitch(5,3,7,32,350,400,1,7006)&&gamepadVisual.ReleaseTicket()&&gamepadVisual.Deadline()==9006,"gamepad last shield lift permits release");
                release=*gamepadVisual.ReleaseTicket();
                check(gamepadVisual.AcknowledgeLayout(release,7007,true,nextGeometry,selectorGeometry)&&gamepadVisual.Generation()==2,"gamepad shield release permits exact next layout without shields");
                check(!sendSwitch(2,1,1,34,50,400,2,7008)&&!gamepadVisual.Active(),"gamepad removed shield slot rejected in new generation");
                check(startShields()&&sendSwitch(4,1,1,35,50,400,1,8000)&&!sendSwitch(5,2,2,35,350,400,1,8001)&&!gamepadVisual.Active(),"gamepad shield rejects cross-slot contact");
                check(startShields()&&!sendSwitch(4,1,1,36,350,400,1,8100)&&!gamepadVisual.Active(),"gamepad shield rejects outside initial contact");
                check(startShields()&&sendSwitch(4,1,1,37,50,400,1,8200)&&!sendSwitch(-1,4,2,0,0,0,1,8201)&&!gamepadVisual.Active(),"gamepad shield capture loss revokes scope");
                gamepadVisual.Stop();
            }
            app::DialPresentationInput dialVisual;input::DialConfig dialConfig;
            dialVisual.Start(dialConfig,{500,500},{0,0,1000,1000},1,2);
            check(dialVisual.Snapshot().tool==2&&!dialVisual.Deadline(1000),"dial starts selected tool and idle");
            check(dialVisual.Apply({1,1,500,500},1000,400)&&dialVisual.Deadline(1000)==1200,"dial inner hold deadline");
            dialVisual.Tick(1199);check(!dialVisual.Snapshot().menu,"dial no early hold");
            dialVisual.Tick(1200);check(dialVisual.Snapshot().menu,"dial native inner hold opens menu");
            check(dialVisual.Apply({3,2,500,500},1201,400)&&dialVisual.Snapshot().menu,"dial hold release preserves menu");
            check(dialVisual.Apply({1,3,560,500},1300,400)&&!dialVisual.Snapshot().inner,"dial outer ring hit");
            check(dialVisual.Apply({2,4,500,560},1320,400)&&dialVisual.Snapshot().tool!=2,"dial outer ring selects tool");
            check(dialVisual.Apply({4,5,500,560},1321,400)&&!dialVisual.Snapshot().menu&&!dialVisual.Deadline(1321),"dial cancel clears menu and deadline");
            check(!dialVisual.Apply({2,5,500,560},1322,400),"dial rejects replay");
            dialVisual.Start(dialConfig,{500,500},{0,0,1000,1000},1,0);
            check(dialVisual.Apply({1,1,500,500},2000,400)&&dialVisual.Apply({2,2,550,500},2020,400)&&dialVisual.Snapshot().center.x==550,"dial inner drag native center");
            check(dialVisual.Apply({3,3,550,500},2021,400)&&dialVisual.Deadline(2021)==2037,"dial drag momentum demand deadline");
            dialVisual.Tick(2037);check(dialVisual.Snapshot().center.x>550,"dial native momentum");
            check(dialVisual.Apply({4,4,550,500},2038,400)&&!dialVisual.Deadline(2038),"dial cancel stops momentum");
            dialVisual.Start(dialConfig,{500,500},{0,0,1000,1000},1,0);
            check(dialVisual.Apply({1,1,500,500},3000,400)&&dialVisual.Apply({5,2,510,500},3010,400)&&!dialVisual.Deadline(3010),"dial second contact cancels hold");
            check(dialVisual.Apply({6,3,610,530},3020,400)&&dialVisual.Snapshot().center.x==600&&dialVisual.Snapshot().center.y==530,"dial two contact midpoint");
            check(dialVisual.Apply({7,4,610,530},3030,400)&&!dialVisual.Snapshot().pressed&&!dialVisual.Deadline(3030),"dial two contact end no inertia");
            check(!dialVisual.Apply({6,5,620,530},3040,400),"dial orphan midpoint rejected");
            dialVisual.Start(dialConfig,{500,500},{0,0,1000,1000},1,0);
            check(dialVisual.Apply({1,1,560,500},4000,400)&&dialVisual.Apply({3,2,560,500},4010,400)&&dialVisual.Apply({1,3,560,500},4100,400)&&dialVisual.Apply({3,4,560,500},4110,400)&&dialVisual.Snapshot().menu,"dial outer double tap opens menu");
            dialVisual.Stop();check(!dialVisual.Active()&&!dialVisual.Deadline(4111)&&!dialVisual.Snapshot().menu,"dial stop clears visual state");
            auto dialState=DialPresentationReply(POINT{-600,420},true,true,true,2);
            check(ValidDialPresentationReply(dialState),"dial presentation signed coordinates and tool valid");
    check(ValidDialPresentationReply(DialPresentationReply(POINT{},true,false,false,2,true)),"dial held state is valid only while hidden and enabled");
    check(!ValidDialPresentationReply(DialPresentationReply(POINT{},true,true,false,2,true)),"dial rejects simultaneous native visibility and lease");
    check(!ValidDialPresentationReply(DialPresentationReply(POINT{},false,false,false,2,true)),"dial rejects disabled leased state");
            dialState.state=4;check(!ValidDialPresentationReply(dialState),"dial menu requires visible and enabled surface");
            dialState.state=2;check(!ValidDialPresentationReply(dialState),"dial visibility requires enabled");
            dialState=DialPresentationReply(POINT{},true,true,false,-1);
            check(!ValidDialPresentationReply(dialState),"dial rejects negative tool");
            dialState=DialPresentationReply(POINT{},true,true,false,4096);
            check(!ValidDialPresentationReply(dialState),"dial rejects oversized tool");
            dialState=DialPresentationReply(POINT{},true,true,false,0);dialState.title.pop_back();
            check(!ValidDialPresentationReply(dialState),"dial rejects truncated payload");
            auto dialGrant=DialPresentationReply(POINT{-600,420},true,false,false,2);
            dialGrant.state=9;CoCreateGuid(&dialGrant.token);
            check(ValidDialGrantReply(dialGrant),"dial grant exact payload");
            dialGrant.token={};check(!ValidDialGrantReply(dialGrant),"dial grant rejects missing token");
            auto ballState=BallPresentationReply(POINT{-800,345},true,true,false,false);
            check(ValidBallPresentationReply(ballState),"ball presentation fixed state valid");
            ballState.state=4;check(!ValidBallPresentationReply(ballState),"ball wheel requires visible surface");
            ballState.state=10;check(!ValidBallPresentationReply(ballState),"leased ball must not be visible natively");
            ballState.state=1;ballState.title.pop_back();check(!ValidBallPresentationReply(ballState),"ball state rejects truncated coordinates");
            SettingsFrame eventRequest{};eventRequest.code=uint32_t(UiRuntimeOp::TakeCenterEvents);
            check(!ValidRequest(eventRequest),"event take requires token");
            eventRequest.revision.Data1=1;check(ValidRequest(eventRequest),"event token accepted");
            ipc::UiRuntimeReply badEvent(1);check(!ValidCenterEventReply(UiRuntimeOp::SubscribeCenter,badEvent),"subscribe reply requires token");
            badEvent.token.Data1=1;check(ValidCenterEventReply(UiRuntimeOp::SubscribeCenter,badEvent),"subscribe reply valid");
            SettingsFrame mediaRequest{};mediaRequest.code=uint32_t(UiRuntimeOp::MediaToggle);
            check(!ValidRequest(mediaRequest),"media action requires token");
            mediaRequest.revision.Data1=1;check(ValidRequest(mediaRequest),"media token accepted");
            mediaRequest.code=uint32_t(UiRuntimeOp::MediaSnapshot);check(!ValidRequest(mediaRequest),"media snapshot rejects token");
            UiRuntimeReply invalidMedia(31);check(!ValidMediaReply(UiRuntimeOp::MediaSnapshot,invalidMedia),"media snapshot rejects missing token");
            invalidMedia.token.Data1=1;invalidMedia.title=std::string(2049,'x');check(!ValidMediaReply(UiRuntimeOp::MediaSnapshot,invalidMedia),"media title bounds");
            check(!IsUiRuntimeOp(299)&&IsUiRuntimeOp(300)&&IsUiRuntimeOp(400)&&!IsUiRuntimeOp(401),"brightness opcode bounds");
            check(ValidUiRuntimeState(UiRuntimeOp::QueryBrightness,100)&&!ValidUiRuntimeState(UiRuntimeOp::QueryBrightness,101)&&ValidUiRuntimeState(UiRuntimeOp::QueryBrightness,255),"brightness response bounds");
            check(!IsUiRuntimeOp(99)&&IsUiRuntimeOp(100)&&IsUiRuntimeOp(200)&&!IsUiRuntimeOp(201),"audio volume opcode bounds");
            check(ValidUiRuntimeState(UiRuntimeOp::QueryAudio,228)&&!ValidUiRuntimeState(UiRuntimeOp::QueryAudio,229),"audio state bounds");
            // Client disconnect after a partial header must not wedge the next client.
            winrt::handle abandoned;
            for(int i=0;i<100&&!abandoned;++i){
                auto h=CreateFileW(server.Name().c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
                if(h!=INVALID_HANDLE_VALUE)abandoned.attach(h);else Sleep(10);
            }
            if(abandoned){DWORD n{};WriteFile(abandoned.get(),&read,4,&n,nullptr);abandoned.close();}
            check(exchange(read,{}).first.code==uint32_t(SettingsStatus::Ok),"V2 reconnect after truncated client");
            check(server.QueueLocalPatch(R"({"Version":2,"Operation":"BallPosition","X":92,"Y":67})",server.Epoch()),"queue final isolated edit");
            auto journal=std::filesystem::path(tempName);journal+=L".shutdown-journal";
            check(input::TaskbarReveal::JournalAbsent(journal),"missing recovery journal");
            {
                auto file=CreateFileW(journal.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(file!=INVALID_HANDLE_VALUE,"isolated recovery journal fixture");
                if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);
                    check(!input::TaskbarReveal::JournalAbsent(journal),"existing journal never confirmed clean");
                    DeleteFileW(journal.c_str());}
            }
            server.BeginShutdown();
            check(!server.QueueLocalPatch(R"({"Version":2,"Operation":"BallPosition","X":999,"Y":999})",server.Epoch()),"closing writer rejects queue");
            check(!server.LocalPatch(R"({"Version":2,"Operation":"BallPosition","X":999,"Y":999})"),"closing writer rejects direct patch");
            check(server.ReadForEdit().first.code==uint32_t(SettingsStatus::IoError),"closing writer rejects editor read");
            check(server.CommitNativeSettings(GUID{},app::NativeSettingsEdit{},true)==SettingsStatus::IoError,"closing writer rejects editor commit");
            const bool drained=server.StopAndDrain();
            check(drained&&server.StopAndDrain(),"terminal writer drain is clean and idempotent");
            {auto writerPath=std::filesystem::path(tempName);writerPath+=L".writer.lock";
             winrt::handle reopened{CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
             check(reopened&&reopened.get()!=INVALID_HANDLE_VALUE,"confirmed terminal writer actually releases exclusive lock");
             if(reopened.get()==INVALID_HANDLE_VALUE)reopened.detach();}
            check(!server.QueueLocalPatch(R"({"Version":2,"Operation":"BallEnabled","Enabled":false})",server.Epoch()),"stopped writer rejects queue");
            const auto finalConfig=app::ReadMaterialConfig(tempName);
            check(finalConfig.ball.position&&finalConfig.ball.position->x==92,"accepted final edit persisted before writer stop");
            (void)notices;
        }
        {
            using app::RemainingPanelShutdownBudget;
            check(RemainingPanelShutdownBudget(100,100)==2000&&RemainingPanelShutdownBudget(100,1100)==1000,"terminal producers share one deadline");
            check(RemainingPanelShutdownBudget(100,2100)==0&&RemainingPanelShutdownBudget(100,4000)==0&&RemainingPanelShutdownBudget(100,99)==0,"terminal deadline exhaustion and reversed clock fail closed");
            check(RemainingPanelShutdownBudget(100,100,0)==0&&RemainingPanelShutdownBudget(100,110,25)==15,"terminal deadline honors explicit budget");
            // Owner references can leave scope before the actual worker join,
            // but only after admission closes. Accepted local work is retained.
            auto marker=std::make_shared<int>(1);std::weak_ptr<int> owner=marker;
            auto retiringOwnerWriter=std::make_unique<ipc::SettingsServer>(tempName,[marker]{},L".ownerretire."+std::to_wstring(GetCurrentProcessId()),[marker]{},false,
                [marker](ipc::UiRuntimeOp,HANDLE,GUID,DWORD,std::string_view)->std::optional<ipc::UiRuntimeReply>{return {};});
            marker.reset();
            check(!retiringOwnerWriter->ReleaseOwnerCallbacks()&&!owner.expired(),"open writer retains owner captures");
            check(retiringOwnerWriter->QueueLocalPatch(R"({"Version":2,"Operation":"BallPosition","X":92,"Y":67})",retiringOwnerWriter->Epoch()),"owner retirement retains accepted edit");
            retiringOwnerWriter->BeginShutdown();
            check(retiringOwnerWriter->ReleaseOwnerCallbacks()&&owner.expired(),"sealed writer releases every owner capture before join");
            check(retiringOwnerWriter->ReleaseOwnerCallbacks()&&retiringOwnerWriter->StopAndDrain(3000),"owner-disconnected writer drains accepted work");
        }
        {
            // An admitted worker notification can outlive the bounded stop.
            // Use explicit events rather than a timing-dependent disk stall.
            winrt::handle entered{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            std::atomic_uint callbacks{};
            auto writerPath=std::filesystem::path(tempName);writerPath+=L".writer.lock";
            {
                ipc::SettingsServer blocked(tempName,{},L".blocked."+std::to_wstring(GetCurrentProcessId()),[&]{
                    ++callbacks;SetEvent(entered.get());WaitForSingleObject(release.get(),5000);
                });
                check(blocked.QueueLocalPatch("invalid JSON",blocked.Epoch()),"blocked failure callback queued");
                const bool inside=WaitForSingleObject(entered.get(),3000)==WAIT_OBJECT_0;
                check(inside,"worker reached admitted callback");
                if(inside){
                    const auto start=GetTickCount64();
                    check(!blocked.StopAndDrain(25),"bounded stop refuses outstanding worker");
                    check(GetTickCount64()-start<1500,"bounded stop does not join blocked callback");
                    check(!blocked.CallbacksDisconnected()&&!blocked.ReleaseOwnerCallbacks(),"in-flight callback cannot release owner captures");
                    check(!blocked.QueueLocalPatch("invalid JSON",blocked.Epoch()),"timeout closes admissions");
                    auto lock=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                    check(lock==INVALID_HANDLE_VALUE,"timeout retains exclusive writer lock");
                    if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
                }
                SetEvent(release.get());
                check(!blocked.StopAndDrain(3000)&&blocked.CallbacksDisconnected(),"late worker exit cannot certify failed stop");
                check(callbacks.load()==1,"no additional owner callbacks after seal");
            }
            auto lock=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            check(lock!=INVALID_HANDLE_VALUE,"failed writer lock released only after actual destruction");
            if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
        }
        {
            // Independent of a disk/patch fault: an otherwise valid runtime
            // request stays in an admitted callback while the pipe worker stops.
            winrt::handle entered{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            std::atomic_uint calls{};
            auto writerPath=std::filesystem::path(tempName);writerPath+=L".writer.lock";
            {
                ipc::SettingsServer blocked(tempName,{},L".runtimeblocked."+std::to_wstring(GetCurrentProcessId()),{},false,
                    [&](ipc::UiRuntimeOp,HANDLE,GUID,DWORD,std::string_view)->std::optional<ipc::UiRuntimeReply>{
                        ++calls;SetEvent(entered.get());WaitForSingleObject(release.get(),5000);return ipc::UiRuntimeReply(42);
                    });
                winrt::handle client;
                for(int i=0;i<100&&!client;++i){
                    auto pipe=CreateFileW(blocked.Name().c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
                    if(pipe!=INVALID_HANDLE_VALUE)client.attach(pipe);else Sleep(10);
                }
                check(bool(client),"runtime timeout fixture connected");
                ipc::SettingsFrame request{};request.code=uint32_t(ipc::UiRuntimeOp::QueryAudio);
                DWORD sent{};
                const bool submitted=client&&WriteFile(client.get(),&request,sizeof(request),&sent,nullptr)&&sent==sizeof(request);
                check(submitted,"runtime timeout fixture submitted valid request");
                const bool inside=submitted&&WaitForSingleObject(entered.get(),3000)==WAIT_OBJECT_0;
                check(inside,"IPC worker reached admitted runtime callback");
                if(inside){
                    const auto start=GetTickCount64();
                    check(!blocked.StopAndDrain(25),"bounded stop refuses outstanding IPC worker");
                    check(GetTickCount64()-start<1500,"bounded stop does not join blocked IPC callback");
                    check(!blocked.CallbacksDisconnected()&&!blocked.ReleaseOwnerCallbacks(),"runtime callback remains in flight");
                    auto lock=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                    check(lock==INVALID_HANDLE_VALUE,"IPC timeout retains writer lock");
                    if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
                }
                SetEvent(release.get());
                const bool drained=blocked.StopAndDrain(3000);
                check(inside&&!drained&&blocked.CallbacksDisconnected()&&blocked.ReleaseOwnerCallbacks(),"timeout alone remains failed after actual IPC exit");
                auto retained=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                check(retained==INVALID_HANDLE_VALUE,"disconnected timed-out writer still owns exclusive lock");
                if(retained!=INVALID_HANDLE_VALUE)CloseHandle(retained);
                check(calls.load()==1,"runtime callback completed exactly once");
            }
            auto lock=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            check(lock!=INVALID_HANDLE_VALUE,"IPC timeout writer lock released after destruction");
            if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
        }
        {
            const std::string originalModeDoc=R"({"TabletButtons":{"VolumeMode":"Power","InputPath":"reader","VolumeDevice":"volume","Actions":{"0":{"Kind":1}},"Unknown":42},"Other":17})";
            auto modeEdit=app::EditTabletVolumePreference(originalModeDoc,2);
            check(modeEdit&&modeEdit->changed&&modeEdit->reader==L"reader"&&modeEdit->target==L"volume","tablet mode preserves device identity");
            if(modeEdit){
                auto modeRoot=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(modeEdit->document));
                auto modeTablet=modeRoot.GetNamedObject(L"TabletButtons");
                check(modeTablet.GetNamedString(L"VolumeMode")==L"Restore"&&modeTablet.GetNamedNumber(L"Unknown")==42&&
                    modeTablet.GetNamedObject(L"Actions").HasKey(L"0")&&modeRoot.GetNamedNumber(L"Other")==17,"tablet mode preserves unrelated fields");
                auto noModeChange=app::EditTabletVolumePreference(modeEdit->document,2);
                check(noModeChange&&!noModeChange->changed&&noModeChange->document==modeEdit->document,"tablet mode no-op preserves bytes");
            }
            check(!app::EditTabletVolumePreference(originalModeDoc,3)&&!app::EditTabletVolumePreference(R"({"TabletButtons":{"VolumeMode":"None"}})",1),"tablet mode refuses unknown value or missing block devices");
            check(app::EditTabletVolumePreference(R"({"TabletButtons":{"VolumeMode":"Block"}})",0).has_value(),"tablet mode can disable preference without hardware");
            ipc::SettingsTransactions modeTransactions(tempName);
            ipc::SettingsFrame modeRead{};modeRead.code=uint32_t(ipc::SettingsOp::Read);
            auto [modeFrame,modeRaw]=modeTransactions.Handle(modeRead,{});
            bool modeChanged=false;
            auto modeBefore=app::EditTabletVolumePreference(modeRaw,2);
            const uint8_t testMode=modeBefore&&!modeBefore->changed?0:2;
            modeBefore=app::EditTabletVolumePreference(modeRaw,testMode);
            check(modeBefore&&modeTransactions.TabletMode(modeFrame.revision,testMode,modeChanged)==ipc::SettingsStatus::Ok&&modeChanged&&modeBefore->changed,"tablet mode revision transaction");
            auto [modeAfterFrame,modeAfterRaw]=modeTransactions.Handle(modeRead,{});
            check(modeBefore&&modeAfterRaw==modeBefore->document,"tablet mode committed readback");
            if(modeChanged)check(modeTransactions.TabletMode(modeFrame.revision,0,modeChanged)==ipc::SettingsStatus::Stale,"tablet mode stale revision refused");
            check(modeTransactions.TabletMode(modeAfterFrame.revision,testMode,modeChanged)==ipc::SettingsStatus::Ok&&!modeChanged,"tablet mode transaction no-op");
            // Restore temporary fixture bytes using its normal writer.
            if(modeAfterRaw!=modeRaw){
                ipc::SettingsFrame restore{};restore.code=uint32_t(ipc::SettingsOp::Write);restore.revision=modeAfterFrame.revision;restore.length=uint32_t(modeRaw.size());
                check(modeTransactions.Handle(restore,modeRaw).first.code==uint32_t(ipc::SettingsStatus::Ok),"tablet mode test fixture restored");
            }
            auto raw=app::TabletDeviceSelection(R"({"TabletButtons":{"VolumeMode":"Restore","Actions":{"0":{"Kind":1,"Command":"Desktop"}},"Unknown":42},"Other":17})",L"reader",L"");
            check(raw.has_value(),"reader-only selection for Restore mode");
            auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*raw));
            auto tablet=root.GetNamedObject(L"TabletButtons");
            check(tablet.GetNamedNumber(L"Unknown")==42&&root.GetNamedNumber(L"Other")==17&&tablet.GetNamedObject(L"Actions").HasKey(L"0")&&tablet.GetNamedString(L"VolumeMode")==L"Restore","tablet selection preserves bindings and unknown fields");
            check(!app::TabletDeviceSelection(R"({"TabletButtons":{"VolumeMode":"Block"}})",L"reader",L"")&&!app::TabletDeviceSelection(R"({"TabletButtons":{"VolumeMode":"Power"}})",L"reader",L""),"privileged modes require explicit consumer selection");
            check(!app::TabletDeviceSelection("{}",L"reader",L"volume")&&!app::TabletDeviceSelection(R"({"TabletButtons":2})",L"reader",L"volume"),"uninitialized or malformed settings rejected");
        }
        {
            using namespace app;
            using State=winrt::Windows::Devices::Radios::RadioState;
            check(RadioValueFor(State::On)==RadioValue::On&&RadioValueFor(State::Off)==RadioValue::Off&&RadioValueFor(State::Disabled)==RadioValue::Disabled&&RadioValueFor(State::Unknown)==RadioValue::Unknown,"radio state mapping");
            check(RadioCanToggle(RadioValue::On)&&RadioCanToggle(RadioValue::Off)&&!RadioCanToggle(RadioValue::Disabled)&&!RadioCanToggle(RadioValue::Unknown)&&!RadioCanToggle(RadioValue::Unavailable),"only known on/off radio can switch");
            check(RadioTargetOn(RadioValue::Off)&&!RadioTargetOn(RadioValue::On),"radio next state");
            MediaCapabilities caps{true,false,true,false};
            check(MediaCanExecute(caps,MediaCommand::Previous)&&MediaCanExecute(caps,MediaCommand::Next)&&!MediaCanExecute(caps,MediaCommand::Toggle),"media capability gates");
            check(!MediaCanExecute({},MediaCommand::Previous)&&!MediaCanExecute({},MediaCommand::Toggle)&&!MediaCanExecute({},MediaCommand::Next),"no session cannot control media");
            using Hotspot=winrt::Windows::Networking::NetworkOperators::TetheringOperationalState;
            check(HotspotState(Hotspot::On)==CenterSwitch::On&&HotspotState(Hotspot::Off)==CenterSwitch::Off&&HotspotState(Hotspot::InTransition)==CenterSwitch::Busy&&HotspotState(Hotspot::Unknown)==CenterSwitch::Unknown,"hotspot states map without fabricated availability");
            check(SwitchToggleAllowed(CenterSwitch::On)&&SwitchToggleAllowed(CenterSwitch::Off)&&!SwitchToggleAllowed(CenterSwitch::Busy)&&!SwitchToggleAllowed(CenterSwitch::Unknown)&&!SwitchToggleAllowed(CenterSwitch::Unavailable),"hotspot direct switch requires known state");
            check(RotationState(0)==CenterSwitch::Off&&RotationState(1)==CenterSwitch::On&&RotationState(4)==CenterSwitch::Unavailable&&RotationState(0x81)==CenterSwitch::Unavailable,"rotation state and limitations");
            check(CenterBrightnessValue(-1)==0&&CenterBrightnessValue(50)==50&&CenterBrightnessValue(102)==100,"absolute brightness clamped");
            check(ArtworkSizeAllowed(1000,4096,4096)&&!ArtworkSizeAllowed(MaxArtworkBytes+1,20,20)&&!ArtworkSizeAllowed(20,4097,1)&&!ArtworkSizeAllowed(20,0,1),"artwork dimension and byte bounds");
            check(ArtworkScaledSize(512,256)==std::pair<UINT,UINT>{256,128}&&ArtworkScaledSize(100,80)==std::pair<UINT,UINT>{100,80}&&ArtworkScaledSize(1,4096)==std::pair<UINT,UINT>{1,256},"artwork scaling preserves aspect and nonzero dimensions");
            std::vector<BYTE> bmp(70,0);
            bmp[0]='B';bmp[1]='M';bmp[2]=70;bmp[10]=54;bmp[14]=40;bmp[18]=2;bmp[22]=2;bmp[26]=1;bmp[28]=24;bmp[34]=16;
            bmp[56]=255;bmp[59]=255;bmp[62]=255;bmp[65]=255;
            auto pixels=DecodeArtwork(bmp);
            check(pixels.Valid()&&pixels.w==2&&pixels.h==2&&pixels.bgra.size()==16&&pixels.bgra[3]==255,"real WIC BMP decode in memory");
            check(!DecodeArtwork({1,2,3}).Valid(),"malformed artwork rejected");
            ArtworkRequest artRequest(10,3);artRequest.Finish(true);
            check(ArtworkCurrent(artRequest,10,3,true)&&!ArtworkCurrent(artRequest,10,4,true)&&!ArtworkCurrent(artRequest,11,3,true),"artwork bound to both visible and media revisions");
            auto launcherRoot=winrt::Windows::Data::Json::JsonObject::Parse(LR"({"Launchers":[{"Name":"App & One","Target":"notepad.exe"},{"Name":"Shortcut","Target":"ignored.exe","Keys":[17,67]},{"Name":"Invalid","Target":"never.exe","Keys":[0]},{"Name":"Packaged","Target":"Example!App"}]})");
            auto launchers=ReadCenterLaunchers(launcherRoot);
            check(launchers.entries.size()==3&&launchers.incomplete&&launchers.entries[0].name==L"App & One"&&launchers.entries[1].action.kind==input::CustomKind::Shortcut&&launchers.entries[2].action.target==L"Example!App","launcher order, legacy shortcut precedence and invalid entry refusal");
            check(LauncherMenuLabel(L"A&B")==L"A&&B"&&LauncherText(L"   ",256).empty()&&LauncherText(L"A\nB",256).empty(),"safe launcher menu label and input limits");
            check(ReadCenterLaunchers(winrt::Windows::Data::Json::JsonObject::Parse(LR"({"Launchers":5})")).incomplete,"malformed launcher collection rejected");
            const std::string launcherOriginal=R"({"Other":17,"Launchers":[{"Name":"A","Target":"a.exe","Unknown":42},{"Name":"B","Target":"b.exe","IconPath":"b.ico"},{"Name":"Keys","Keys":[17,67],"Extra":true}]})";
            auto up=ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Up,1,{},{}});
            check(up.has_value(),"launcher reorder accepted");
            auto moved=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*up));
            auto rows=moved.GetNamedArray(L"Launchers");
            check(rows.GetAt(0).GetObject().GetNamedString(L"IconPath")==L"b.ico"&&rows.GetAt(1).GetObject().GetNamedNumber(L"Unknown")==42&&rows.GetAt(2).GetObject().GetNamedBoolean(L"Extra")&&moved.GetNamedNumber(L"Other")==17,"reorder retains raw entries and unknown fields");
            auto down=ApplyLauncherEdit(*up,{LauncherEditKind::Down,0,{},{}});
            check(down&&ClassifySettingsChange(launcherOriginal,*down)==SettingsChange::None,"move down restores launcherOriginal order");
            auto removed=ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Remove,1,{},{}});
            check(removed&&ReadCenterLaunchers(winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*removed))).entries.size()==2,"remove only selected shortcut");
            check(!ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Up,0,{},{}})&&!ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Down,2,{},{}})&&!ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Remove,3,{},{}}),"invalid launcher positions rejected");
            check(!ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Add,0,L"Duplicate",L"A.EXE"})&&!ApplyLauncherEdit(launcherOriginal,{LauncherEditKind::Add,0,L"",L"c.exe"}),"duplicate and empty launcher rejected");
            check(!ApplyLauncherEdit(R"({"Launchers":[{"Target":"a.exe"},2]})",{LauncherEditKind::Remove,0,{},{}}),"filtered list refuses ambiguous edit");
            check(ClassifySettingsChange(launcherOriginal,*up)==SettingsChange::PanelOnly,"launcher-only edits panel scoped");
            check(LauncherPageCount(0)==1&&LauncherPageCount(10)==1&&LauncherPageCount(11)==2&&LauncherPageCount(256)==26,"launcher grid page counts");
            check(LauncherClampPage(25,1)==0&&LauncherClampPage(99,21)==2&&LauncherClampPage(1,21)==1,"launcher page clamped after deletion");
            check(LauncherSlot(1,0,11)==10&&!LauncherSlot(1,1,11)&&!LauncherSlot(0,10,11)&&!LauncherSlot(100,0,11)&&!LauncherSlot(0,0,0),"launcher slots refuse out-of-range indexes");
            check(LocalIconPath(L"C:\\Program Files\\App\\APP.EXE",L".exe")&&LocalIconPath(L"D:\\icons\\app.ico",L".ico"),"local icon paths accepted");
            check(!LocalIconPath(L"\\\\server\\share\\app.exe",L".exe")&&!LocalIconPath(L"shell:AppsFolder\\a!b",L".exe")&&!LocalIconPath(L"C:\\a\\..\\app.exe",L".exe")&&!LocalIconPath(L"C:\\app.exe:stream.exe",L".exe")&&!LocalIconPath(L"C:\\a.\\app.exe",L".exe"),"nonlocal and ambiguous icon paths rejected");
            LauncherIconRequest iconRequest(7,9,1);iconRequest.Finish(true);
            check(LauncherIconsCurrent(iconRequest,7,9,1,true)&&!LauncherIconsCurrent(iconRequest,7,9,0,true)&&!LauncherIconsCurrent(iconRequest,7,8,1,true)&&!LauncherIconsCurrent(iconRequest,8,9,1,true)&&!LauncherIconsCurrent(iconRequest,7,9,1,false),"grid icon result bound to page/revision/generation/visibility");
            iconRequest.cancelled=true;
            check(!LauncherIconsCurrent(iconRequest,7,9,1,true),"cancelled icon completion rejected");
            auto icons=ReadCenterLaunchers(winrt::Windows::Data::Json::JsonObject::Parse(LR"({"Launchers":[{"Name":"Icon test","Target":"a.exe","IconPath":"C:\\app.ico","IconGlyph":"X"}]})"));
            check(icons.entries.size()==1&&icons.entries[0].iconPath==L"C:\\app.ico"&&icons.entries[0].iconGlyph==L"X","launcher icon metadata preserved");
            check(LauncherImagePath(L"C:\\icons\\my.PNG")&&LauncherImagePath(L"C:\\icons\\my.jpeg")&&!LauncherImagePath(L"\\\\server\\a.bmp")&&!LauncherImagePath(L"C:\\icons\\my.svg"),"custom raster icon path bounds");
            check(LauncherAppsFolderTarget(L"Package!App")==L"shell:AppsFolder\\Package!App"&&LauncherAppsFolderTarget(L"SHELL:APPSFOLDER\\Microsoft.Windows.Explorer")==L"shell:AppsFolder\\Microsoft.Windows.Explorer"&&LauncherAppsFolderTarget(L"C:\\Apps\\test.exe").empty()&&LauncherAppsFolderTarget(L"shell:AppsFolder\\bad!x!y").empty(),"cache lookup accepts only validated AppsFolder targets");
            check(LauncherFallbackGlyph(icons.entries[0])==L"X"&&LauncherFallbackGlyph({L"app",{input::CustomKind::Launch,L"a.exe",{}},{},{}})==L"\uE71D"&&LauncherFallbackGlyph({L"keys",{input::CustomKind::Shortcut,{}, {17,67}},{},{}})==L"\uE765","custom and legacy fallback glyphs");
            auto ledger=std::make_shared<LauncherResourceLedger>();
            for(unsigned cycle=0;cycle<32;++cycle){
                auto owned=IconFromPixels(DecodeArtwork(bmp,false),ledger);
                check(owned.value&&ledger->outstanding.load()==1,"temporary GDI bitmaps released, icon owned");
                LauncherIcon movedIcon(std::move(owned));
                check(!owned.value&&movedIcon.value&&ledger->outstanding.load()==1,"move preserves resource ledger count");
                movedIcon.Reset();check(ledger->Confirmed(),"icon release balances real GDI resources");
            }
            {
                auto failed=std::make_shared<LauncherResourceLedger>();
                failed->Acquired();failed->Released(false);
                failed->Acquired();failed->Released(true);
                check(!failed->Confirmed()&&failed->outstanding.load()==1,"failed release remains sticky across later generations");
            }
            auto imageIcon=IconFromPixels(DecodeArtwork(bmp,false),ledger);
            check(imageIcon.value!=nullptr,"WIC raster decoded to real HICON");
            if(imageIcon.value){
                ICONINFO info{};const bool read=GetIconInfo(imageIcon.value,&info)!=FALSE;
                BITMAP dimensions{};check(read&&info.hbmColor&&GetObjectW(info.hbmColor,sizeof(dimensions),&dimensions)&&dimensions.bmWidth==2&&dimensions.bmHeight==2,"raster HICON dimensions");
                if(info.hbmColor)DeleteObject(info.hbmColor);if(info.hbmMask)DeleteObject(info.hbmMask);
            }
            check(!IconFromPixels({}).value,"invalid raster cannot allocate icon");
            check(!ResourceIcon(L"\\\\server\\icon.dll").value&&!LinkIcon(L"\\\\server\\app.lnk").value&&!CachedAppsFolderIcon(L"shell:AppsFolder\\bad!x!y").value,"unsafe icon sources refused before Shell operations");
            {
                auto iconFolder=std::filesystem::path(tempName);iconFolder+=L".icons";
                if(!std::filesystem::create_directory(iconFolder))throw std::runtime_error("icon test folder");
                struct IconCleanup{std::filesystem::path path;~IconCleanup(){std::error_code ec;std::filesystem::remove_all(path,ec);}} iconCleanup{iconFolder};
                const auto imagePath=iconFolder/L"test.bmp";
                {std::ofstream file(imagePath,std::ios::binary);file.write(reinterpret_cast<const char*>(bmp.data()),std::streamsize(bmp.size()));if(!file)throw std::runtime_error("icon fixture");}
                check(ImageFileIcon(imagePath.wstring()).value!=nullptr,"custom image read from isolated fixture");
                {
                    auto a=ui::RasterIcon::Load(imagePath.wstring()),b=ui::RasterIcon::Load(imagePath.wstring());
                    check(a.Valid()&&b.Valid()&&a.width==2&&a.height==2&&a.pixels==b.pixels,"raster icons share immutable decoded pixels");
                    std::weak_ptr<const ui::RasterIcon::Pixels> old=a.pixels;
                    // Invalidate a still-live decode after modifying the isolated file.
                    const auto stamp=std::filesystem::last_write_time(imagePath);
                    bmp[56]=0;bmp[54]=255;
                    {std::ofstream file(imagePath,std::ios::binary|std::ios::trunc);file.write(reinterpret_cast<const char*>(bmp.data()),std::streamsize(bmp.size()));if(!file)throw std::runtime_error("icon update fixture");}
                    std::filesystem::last_write_time(imagePath,stamp+std::chrono::seconds(5));
                    auto changed=ui::RasterIcon::Load(imagePath.wstring());
                    check(changed.Valid()&&changed.pixels!=a.pixels&&*changed.pixels!=*a.pixels,"modified raster file does not reuse stale pixels");
                    a={};b={};ui::RasterIcon::Prune();
                    check(old.expired(),"cache does not retain pixels after last consumer");
                    std::weak_ptr<const ui::RasterIcon::Pixels> latest=changed.pixels;
                    changed={};ui::RasterIcon::Prune();check(latest.expired(),"updated raster pixels released");
                    check(!ui::RasterIcon::Load((iconFolder/L"missing.bmp").wstring()).Valid(),"missing icon not cached");
                }
                wchar_t windows[MAX_PATH+1]{};
                const auto length=GetWindowsDirectoryW(windows,MAX_PATH);
                if(length&&length<MAX_PATH){
                    const auto explorer=(std::filesystem::path(windows)/L"explorer.exe").wstring();
                    check(ResourceIcon(explorer).value!=nullptr,"read local EXE icon resource without activation");
                    const auto linkPath=iconFolder/L"test.lnk";
                    winrt::com_ptr<IShellLinkW> link;
                    bool saved=false;
                    if(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(link.put())))&&
                       SUCCEEDED(link->SetPath(explorer.c_str()))&&SUCCEEDED(link->SetIconLocation(explorer.c_str(),0))){
                        auto persist=link.try_as<IPersistFile>();
                        saved=persist&&SUCCEEDED(persist->Save(linkPath.c_str(),TRUE));
                    }
                    check(saved&&LinkIcon(linkPath.wstring()).value!=nullptr,"read real temporary LNK icon without resolve or activation");
                }else check(false,"Windows directory available");
            }
            HICON copy=CopyIcon(LoadIconW(nullptr,IDI_APPLICATION));
            if(copy){LauncherIcon first(copy),second(std::move(first));check(!first.value&&second.value==copy,"icon RAII moves ownership");second.Reset();check(!second.value,"icon RAII release");}else check(false,"test system icon copy");
            check(AppIdValid(L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App")&&AppIdValid(L"Microsoft.Windows.Explorer")&&!AppIdValid(L"!App")&&!AppIdValid(L"app!!id")&&!AppIdValid(L"app\\id")&&!AppIdValid(L"app:foo")&&!AppIdValid(L"app id"),"installed application IDs validated");
            check(InstalledAppTarget(L"Package!App",L"")==L"shell:AppsFolder\\Package!App"&&InstalledAppTarget(L"",L"C:\\Apps\\Example.exe")==L"C:\\Apps\\Example.exe"&&InstalledAppTarget(L"",L"\\\\server\\App.exe").empty(),"installed target construction");
            check(InstalledTargetEqual(L"shell:AppsFolder\\Package!App",L"package!app")&&!InstalledTargetEqual(L"shell:AppsFolder\\Package!App",L"Package!Other"),"installed app identity alias deduplication");
            std::vector<InstalledApp> installed{{L"Calculator",L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"},{L"Editor",L"C:\\Apps\\Edit.exe"},{L"Media",L"shell:AppsFolder\\Other!App"}};
            check(FilterInstalled(installed,L"calc")==std::vector<size_t>{0}&&FilterInstalled(installed,L"EDIT.EXE")==std::vector<size_t>{1}&&FilterInstalled(installed,L"")==std::vector<size_t>({0,1,2})&&FilterInstalled(installed,L"missing").empty(),"installed application search by name and identity");
            check(!ApplyLauncherEdit(R"({"Launchers":[{"Name":"Existing","Target":"Package!App"}]})",{LauncherEditKind::Add,0,L"Duplicate",L"shell:AppsFolder\\package!app"}),"transaction rejects legacy AUMID alias duplicate");
            LauncherFocus focus{reinterpret_cast<HWND>(uintptr_t(1)),100,200,3,12345};
            auto changedFocus=focus;changedFocus.creation++;
            check(LauncherFocusMatches(focus,focus,true)&&!LauncherFocusMatches(focus,changedFocus,true)&&!LauncherFocusMatches(focus,focus,false)&&!LauncherFocusMatches({}, {},true),"shortcut focus exact identity and desktop");
            changedFocus=focus;changedFocus.window=reinterpret_cast<HWND>(uintptr_t(2));
            check(!LauncherFocusMatches(focus,changedFocus,true),"shortcut refuses another window");
            changedFocus=focus;changedFocus.thread++;
            check(!LauncherFocusMatches(focus,changedFocus,true),"shortcut refuses recycled thread");
            changedFocus=focus;changedFocus.session++;
            check(!LauncherFocusMatches(focus,changedFocus,true),"shortcut refuses another session");
            input::CustomAction chord{input::CustomKind::Shortcut,{}, {VK_CONTROL,'C'}};
            check(KeyboardLauncherSupported(chord)&&!KeyboardLauncherSupported({input::CustomKind::Shortcut,{}, {0x201}})&&!KeyboardLauncherSupported({input::CustomKind::Shortcut,{}, {VK_LBUTTON}})&&!KeyboardLauncherSupported({input::CustomKind::Shortcut,{}, {VK_PACKET}})&&!KeyboardLauncherSupported({input::CustomKind::Launch,L"a.exe",{}}),"keyboard-only shortcut selection");
            check(LauncherKeysNeutral(chord,[](WORD){return false;})&&!LauncherKeysNeutral(chord,[](WORD k){return k==VK_RSHIFT;})&&!LauncherKeysNeutral(chord,[](WORD k){return k=='C';}),"shortcut refuses held modifiers and keys");
            auto packets=LauncherKeyboardPackets(chord,[](WORD k){return k==VK_CONTROL?0x1du:0x2eu;});
            check(packets.size()==4&&packets[0].ki.wScan==0x1d&&packets[1].ki.wScan==0x2e&&packets[2].ki.wScan==0x2e&&packets[3].ki.wScan==0x1d&&(packets[0].ki.dwFlags&KEYEVENTF_SCANCODE)&&!(packets[1].ki.dwFlags&KEYEVENTF_KEYUP)&&(packets[2].ki.dwFlags&KEYEVENTF_KEYUP)&&(packets[3].ki.dwFlags&KEYEVENTF_KEYUP),"shortcut scan-code down/reverse up sequence");
            check(LauncherKeyboardPackets({input::CustomKind::Shortcut,{}, {0x204}},[](WORD){return 0u;}).empty(),"unsupported action creates no packets");
            check(!ReadLauncherFocus(nullptr).Valid(),"empty window rejected without injection");
            LauncherDrag drag;
            drag.Begin(3,{10,10},100,false);
            check(!drag.Hold(599,true)&&drag.Release(3,true)==LauncherRelease::Click,"short launcher press clicks");
            drag.Begin(3,{10,10},100,false);
            check(drag.Hold(600,true)&&drag.Release(3,true)==LauncherRelease::Cancel,"long press enters edit without activation");
            drag.Begin(3,{10,10},100,false);drag.Move({40,10},8);
            check(!drag.Hold(700,true)&&drag.Release(4,true)==LauncherRelease::Cancel,"move before hold cancels activation");
            drag.Begin(3,{10,10},100,true);drag.Move({40,10},8);
            check(drag.Release(4,true)==LauncherRelease::Move,"edit drag moves on valid release");
            drag.Begin(3,{10,10},100,true);drag.Move({40,10},8);
            check(drag.Release({},true)==LauncherRelease::Cancel,"outside grid drop cancels");
            drag.Begin(3,{10,10},100,true);drag.Move({40,10},8);
            check(drag.Release(4,false)==LauncherRelease::Cancel,"invalid generation cancels drag");
            const std::string moveFixture=R"({"Launchers":[{"Name":"A","Target":"a.exe","Unknown":7},{"Name":"B","Target":"b.exe"},{"Name":"C","Target":"c.exe"}]})";
            auto move=ApplyLauncherEdit(moveFixture,{LauncherEditKind::Move,0,{},{},2});
            check(move.has_value(),"direct launcher move accepted");
            if(move){
                auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*move));
                auto list=root.GetNamedArray(L"Launchers");
                check(list.GetAt(0).GetObject().GetNamedString(L"Name")==L"B"&&list.GetAt(1).GetObject().GetNamedString(L"Name")==L"C"&&list.GetAt(2).GetObject().GetNamedNumber(L"Unknown")==7,"direct move preserves raw row and intermediate order");
                auto back=ApplyLauncherEdit(*move,{LauncherEditKind::Move,2,{},{},0});
                check(back&&ClassifySettingsChange(moveFixture,*back)==SettingsChange::None,"reverse move restores original array");
            }
            check(!ApplyLauncherEdit(moveFixture,{LauncherEditKind::Move,0,{},{},0})&&!ApplyLauncherEdit(moveFixture,{LauncherEditKind::Move,0,{},{},3}),"same or out-of-range destination rejected");
            auto chordParsed=ParseLauncherChord(L"Ctrl + Shift + S");
            check(chordParsed&&*chordParsed==std::vector<WORD>{VK_CONTROL,VK_SHIFT,'S'},"named launcher chord parsing");
            check(ParseLauncherChord(L"F24 + 0x25")==std::optional<std::vector<WORD>>({{VK_F24,VK_LEFT}}),"function and hexadecimal keys");
            check(!ParseLauncherChord(L"Ctrl++S")&&!ParseLauncherChord(L"Ctrl + Ctrl")&&!ParseLauncherChord(L"F25")&&!ParseLauncherChord(L"0x01")&&!ParseLauncherChord(L"0xE7")&&!ParseLauncherChord(L""),"malformed and unsupported chord rejected");
            check(chordParsed&&ParseLauncherChord(FormatLauncherChord(*chordParsed))==chordParsed,"chord formatting roundtrip");
            app::LauncherEdit props{};props.kind=LauncherEditKind::Properties;props.index=0;props.name=L"Renamed";props.iconPath=L"C:\\icons\\a.png";props.iconGlyph=L"X";
            auto changedProperties=ApplyLauncherEdit(moveFixture,props);
            check(changedProperties.has_value(),"launcher name/icon properties accepted");
            if(changedProperties){
                auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*changedProperties));
                auto row=root.GetNamedArray(L"Launchers").GetAt(0).GetObject();
                check(row.GetNamedNumber(L"Unknown")==7&&row.GetNamedString(L"Target")==L"a.exe"&&row.GetNamedString(L"Name")==L"Renamed"&&row.GetNamedString(L"IconPath")==L"C:\\icons\\a.png","property edit retains original target and unknown data");
            }
            props.keys=std::vector<WORD>{VK_CONTROL,'C'};
            check(!ApplyLauncherEdit(moveFixture,props),"application cannot be silently converted to keyboard shortcut");
            app::LauncherEdit addChord{};addChord.kind=LauncherEditKind::AddShortcut;addChord.name=L"Copy";addChord.keys=std::vector<WORD>{VK_CONTROL,'C'};
            auto addedChord=ApplyLauncherEdit(moveFixture,addChord);
            check(addedChord.has_value(),"new keyboard shortcut added");
            if(addedChord){
                auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*addedChord));
                auto entries=ReadCenterLaunchers(root);
                check(entries.entries.size()==4&&entries.entries.back().action.keys==*addChord.keys,"new chord persists legacy schema");
                app::LauncherEdit changeChord{};changeChord.kind=LauncherEditKind::Properties;changeChord.index=3;changeChord.name=L"Paste";changeChord.keys=std::vector<WORD>{VK_CONTROL,'V'};
                auto changedChord=ApplyLauncherEdit(*addedChord,changeChord);
                check(changedChord&&ReadCenterLaunchers(winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(*changedChord))).entries.back().action.keys==*changeChord.keys,"existing shortcut keys edited");
            }
            addChord.keys=std::vector<WORD>{VK_CONTROL,VK_CONTROL};
            check(!ApplyLauncherEdit(moveFixture,addChord),"duplicate keys rejected at transaction");
            addChord.keys=std::vector<WORD>{0x201};
            check(!ApplyLauncherEdit(moveFixture,addChord),"mouse shortcut rejected at transaction");
            auto normalFit=FitCenterLayout(1920,1040,16,40,12,1.,96);
            check(normalFit.kind==CenterLayoutKind::Portrait&&normalFit.width==450&&normalFit.height==850&&normalFit.factor==1.,"normal monitor preserves preferred scale");
            auto shortFit=FitCenterLayout(1920,480,16,40,12,1.,96);
            check(shortFit.kind==CenterLayoutKind::Portrait&&shortFit.factor<1.&&shortFit.height+40+24<=480,"short work area scales original portrait layout");
            auto tabletFit=FitCenterLayout(2880,1840,32,80,24,2.,192);
            check(tabletFit.kind==CenterLayoutKind::Portrait&&tabletFit.factor<=4.&&tabletFit.width+32+48<=2880&&tabletFit.height+80+48<=1840,"high DPI and large requested scale fit work area");
            auto narrowFit=FitCenterLayout(400,800,16,40,12,2.,96);
            check(narrowFit.kind==CenterLayoutKind::Portrait&&narrowFit.factor<2.&&narrowFit.width+40<=400&&narrowFit.height+64<=800,"narrow monitor scales portrait");
            auto negative=ClampCenterRect({-1920,-100,0,940},500,600,{-2500,1000},12);
            check(negative.left==-1908&&negative.bottom==928&&negative.right-negative.left==500&&negative.bottom-negative.top==600,"negative monitor coordinates clamp");
            auto oversized=ClampCenterRect({0,0,800,400},5000,5000,{1000,-200},12);
            check(oversized.left==12&&oversized.top==12&&oversized.right==788&&oversized.bottom==388,"oversize rectangle constrained");
            for(auto kind:{CenterLayoutKind::Portrait,CenterLayoutKind::Landscape}){
                const auto design=CenterDesign(kind);
                for(auto factor:{0.5,0.75,1.,1.25,1.5,2.,3.}){
                    int w=int(design.cx*factor),h=int(design.cy*factor);
                    auto layout=ArrangeCenter(kind,w,h);
                    bool inside=true,disjoint=true;
                    for(size_t i=0;i<layout.controls.size();++i){
                        const auto& rect=layout.controls[i];
                        inside=inside&&rect.left>=0&&rect.top>=0&&rect.right<=w&&rect.bottom<=h&&rect.right>rect.left&&rect.bottom>rect.top;
                        for(size_t j=0;j<i;++j){RECT overlap{};if(IntersectRect(&overlap,&rect,&layout.controls[j]))disjoint=false;}
                    }
                    check(inside&&disjoint,"all responsive control rectangles inside and non-overlapping");
                }
            }
            auto letterbox=ArrangeCenter(CenterLayoutKind::Portrait,1000,850);
            check(letterbox.controls[size_t(CenterControl::Status)].left==299&&letterbox.factor==1.,"layout centered in extra client space");
            check(CenterToolChord(CenterTool::Screenshot).keys==std::vector<WORD>{VK_LWIN,VK_SHIFT,'S'}&&CenterToolChord(CenterTool::Cast).keys==std::vector<WORD>{VK_LWIN,'K'}&&!CenterToolChord(CenterTool::Camera).Valid(),"fixed system tool chord mappings");
            check(std::wstring_view(CenterToolUri(CenterTool::Calculator))==L"calculator:"&&std::wstring_view(CenterToolUri(CenterTool::SystemSettings))==L"ms-settings:"&&!CenterToolUri(CenterTool::TaskManager),"fixed system tool URI mappings");
            check(!CenterToolAllowed(CenterTool::Screenshot,false,true,true,true,true,true,true)&&CenterToolAllowed(CenterTool::Screenshot,true,false,false,false,false,false,false),"tool keyboard actions need captured focus");
            check(!CenterToolAllowed(CenterTool::Touchpad,true,false,true,true,true,true,true)&&!CenterToolAllowed(CenterTool::Touchpad,true,true,false,true,true,true,true)&&CenterToolAllowed(CenterTool::Touchpad,true,true,true,false,false,false,false),"overlay tool requires display admission and module");
            check(CenterToolAllowed(CenterTool::AppSettings,false,false,false,false,false,false,false)&&!CenterToolAllowed(CenterTool(999),true,true,true,true,true,true,true),"tool action allowlist");
            check(!CenterTaskManagerPath().empty(),"system task manager path available without launch");
            Translations localization;
            localization.Language(L"en-US");
            check(std::wstring_view(localization.Get(L"\u5de5\u5177"))==L"Tools"&&std::wstring_view(localization.Get(L"\u6295\u5c4f"))==L"Cast","embedded English tool translations");
            const wchar_t* localeKeys[]={L"\u5de5\u5177",L"\u6dfb\u52a0\u952e\u76d8\u5feb\u6377\u952e\u2026",L"\u7f16\u8f91\uff0f\u5b8c\u6210",L"\u6682\u65e0\u5e94\u7528"};
            for(auto locale:{L"en",L"ja-JP",L"ko-KR",L"de-DE",L"fr-FR",L"es-ES",L"zh-TW"}){
                localization.Language(locale);
                bool translated=true;
                for(auto key:localeKeys){auto value=std::wstring_view(localization.Get(key));translated=translated&&!value.empty()&&(value!=key||(std::wstring_view(locale)==L"zh-TW"&&std::wstring_view(key)==L"\u5de5\u5177"));}
                check(translated,"embedded launcher and tool translations for configured locales");
            }
            localization.Language(L"zh-CN");
            check(std::wstring_view(localization.Get(L"\u5de5\u5177"))==L"\u5de5\u5177"&&std::wstring_view(localization.Get(L"unknown-test-key"))==L"unknown-test-key","source language and missing-key fallback");
            auto nativeFields=ReadNativeSettings(R"({"Language":"en","ControlCenterScale":1.375,"NativeControlCenterMaterial":6,"Other":42})");
            check(nativeFields&&nativeFields->language==3&&nativeFields->scalePercent==138&&nativeFields->material==4,"native fields read migrated legacy values");
            check(nativeFields&&nativeFields->overlays[TabletOnlyIndex]==0&&!ParseMaterialConfig(NativeSettingsRoot(R"({"Other":42})")).runOnlyInTabletMode,"tablet-only default off for legacy config");
            auto malformedTabletOnly=ReadNativeSettings(R"({"RunOnlyInTabletMode":"true","Other":42})");
            check(malformedTabletOnly&&malformedTabletOnly->overlays[TabletOnlyIndex]<0&&!ParseMaterialConfig(NativeSettingsRoot(R"({"RunOnlyInTabletMode":"true","Other":42})")).runOnlyInTabletMode,"invalid tablet-only value cannot enable");
            NativeSettingsEdit tabletOnlyEdit;tabletOnlyEdit.overlays[TabletOnlyIndex]=1;
            auto tabletOnlyRaw=ApplyNativeSettings(R"({"Other":42})",tabletOnlyEdit);
            check(tabletOnlyEdit.InputSettings()&&tabletOnlyRaw&&ParseMaterialConfig(NativeSettingsRoot(*tabletOnlyRaw)).runOnlyInTabletMode&&NativeSettingsRoot(*tabletOnlyRaw).GetNamedNumber(L"Other")==42,"tablet-only opt-in patch preserves unrelated fields and requires input authorization");
            if(tabletOnlyRaw){tabletOnlyEdit.overlays[TabletOnlyIndex]=0;auto off=ApplyNativeSettings(*tabletOnlyRaw,tabletOnlyEdit);check(off&&!ParseMaterialConfig(NativeSettingsRoot(*off)).runOnlyInTabletMode,"tablet-only off roundtrip");}
            NativeSettingsEdit nativePatch;nativePatch.scalePercent=150;nativePatch.material=0;
            auto nativePatched=ApplyNativeSettings(R"({"Language":"ja","NativeControlCenterMaterial":6,"PanelMaterials":{"ControlCenter":8},"Other":42})",nativePatch);
            check(nativePatched.has_value(),"native settings partial patch accepted");
            if(nativePatched){
                auto root=NativeSettingsRoot(*nativePatched);
                check(!root.HasKey(L"NativeControlCenterMaterial")&&root.GetNamedNumber(L"Other")==42&&root.GetNamedString(L"Language")==L"ja"&&root.GetNamedObject(L"PanelMaterials").GetNamedNumber(L"ControlCenter")==8&&root.GetNamedNumber(L"ControlCenterScale")==1.5,"inherit clears only native override and preserves all other fields");
            }
            check(!ReadNativeSettings("{}")&&!ApplyNativeSettings("{}",nativePatch),"first-run defaults not synthesized partially");
            nativePatch.language=9;check(!ApplyNativeSettings(R"({"Other":1})",nativePatch),"unknown language choice rejected");
            auto glassFields=ReadNativeSettings(R"({"CustomGlass":{"BlurLod":2.456,"RefractionDip":18,"Tint":"#123456","Future":42},"ControlCenterCornerRadius":9.2})");
            check(glassFields&&glassFields->glass[0]==246&&glassFields->glass[2]==18&&glassFields->radius==9&&glassFields->tint==L"#123456","shared appearance reads scaled fields");
            NativeSettingsEdit appearancePatch;appearancePatch.glass[2]=25;appearancePatch.glass[3]=50;
            auto appearanceRaw=ApplyNativeSettings(R"({"CustomGlass":{"BlurLod":2.456,"Tint":"#123456","Future":42},"Other":19})",appearancePatch);
            check(appearanceRaw.has_value(),"partial glass patch accepted");
            if(appearanceRaw){
                auto root=NativeSettingsRoot(*appearanceRaw);auto custom=root.GetNamedObject(L"CustomGlass");
                check(custom.GetNamedNumber(L"BlurLod")==2.456&&custom.GetNamedNumber(L"Future")==42&&custom.GetNamedString(L"Tint")==L"#123456"&&custom.GetNamedNumber(L"Dispersion")==0.5&&root.GetNamedNumber(L"Other")==19,"glass patch preserves unknown fields and untouched precision");
            }
            appearancePatch.glass[3]=51;check(!ApplyNativeSettings(R"({"Other":1})",appearancePatch),"invalid dispersion rejected");
            appearancePatch.glass[3].reset();appearancePatch.tint=L"#ZZZZZZ";check(!ApplyNativeSettings(R"({"Other":1})",appearancePatch),"invalid tint rejected");
            {
                const auto appearance=R"({"PanelMaterial":6,"PanelMaterials":{"Touch":4,"Ark":9,"Dial":7,"Future":42},"Unrelated":17})";
                auto fields=ReadNativeSettings(appearance);
                check(fields&&fields->globalMaterial==4&&fields->overlayMaterials==std::array<int,5>{5,6,0,4,0},"global and overlay legacy presets read");
                check(GamepadGlassAllowed(7,true,false,false)&&GamepadGlassAllowed(8,false,false,false)&&!GamepadGlassAllowed(8,true,false,false)&&!GamepadGlassAllowed(1,false,true,false)&&!GamepadGlassAllowed(1,false,false,true)&&!GamepadGlassAllowed(64,false,false,false),"gamepad glass surface cap, shields and editing exclusion");
                NativeSettingsEdit patch;patch.globalMaterial=5;patch.overlayMaterials[0]=0;patch.overlayMaterials[2]=6;patch.overlayMaterials[4]=4;
                check(patch.InputSettings()&&patch.SharedAppearance()&&!patch.Empty(),"overlay material changes require shared appearance admission");
                auto changed=ApplyNativeSettings(appearance,patch);
                check(changed.has_value(),"overlay material patch accepted");
                if(changed){
                    auto root=NativeSettingsRoot(*changed);auto config=ParseMaterialConfig(root);auto panels=root.GetNamedObject(L"PanelMaterials");
                    check(config.global==MaterialKind::FrostedGlass&&config.For(L"Touch")==MaterialKind::FrostedGlass&&config.For(L"Touchpad")==MaterialKind::CustomGlass&&config.For(L"Ark")==MaterialKind::CustomGlass&&config.For(L"Dial")==MaterialKind::LiquidGlass&&config.For(L"Gamepad")==MaterialKind::LiquidGlass,"global inheritance and explicit overlay presets");
                    check(!panels.HasKey(L"Touch")&&panels.GetNamedNumber(L"Future")==42&&root.GetNamedNumber(L"Unrelated")==17&&ClassifySettingsChange(appearance,*changed)==SettingsChange::Input,"unknown fields preserved; shared material advances input epoch");
                }
                patch.globalMaterial=0;check(!ApplyNativeSettings(appearance,patch),"global material cannot inherit");
                patch.globalMaterial.reset();patch.overlayMaterials[2]=7;check(!ApplyNativeSettings(appearance,patch),"invalid overlay material rejected");
                patch.overlayMaterials[2]=4;check(!ApplyNativeSettings(R"({"PanelMaterials":42})",patch),"malformed material map not overwritten");
            }
            const auto moduleFixture=R"({"PanelMaterials":{"Stage":1,"Touch":5},"ArkSize":58,"ArkProfiles":[{"Options":{"ArkSize":60,"Future":42}},{"Target":"app.exe","Options":{"ArkSize":90}}],"VirtualTouchpad":{"Width":360,"Height":260,"Opacity":0.731,"Other":1},"Dial":{"Size":164,"Sensitivity":1},"Gamepad":{"SlideInput":true,"FastRepeat":true}})";
            auto modules=ReadNativeSettings(moduleFixture);
            check(modules&&modules->stageMaterial==0&&modules->overlays[2]==60&&modules->overlays[4]==360&&modules->overlays[6]==73&&modules->overlays[10]==1,"module fields read correct default profile and nested values");
            NativeSettingsEdit modulePatch;modulePatch.stageMaterial=4;modulePatch.overlays[2]=70;modulePatch.overlays[4]=420;modulePatch.overlays[8]=175;modulePatch.overlays[10]=0;
            auto moduleRaw=ApplyNativeSettings(moduleFixture,modulePatch);
            check(moduleRaw.has_value(),"scoped module patch");
            if(moduleRaw){
                auto root=NativeSettingsRoot(*moduleRaw);auto profiles=root.GetNamedArray(L"ArkProfiles");auto first=profiles.GetAt(0).GetObject().GetNamedObject(L"Options");
                auto pad=root.GetNamedObject(L"VirtualTouchpad");
                check(first.GetNamedNumber(L"ArkSize")==70&&first.GetNamedNumber(L"Future")==42&&profiles.GetAt(1).GetObject().GetNamedObject(L"Options").GetNamedNumber(L"ArkSize")==90&&root.GetNamedNumber(L"ArkSize")==58,"default Ark profile only changed");
                check(pad.GetNamedNumber(L"Width")==420&&pad.GetNamedNumber(L"Opacity")==.731&&pad.GetNamedNumber(L"Other")==1&&!root.GetNamedObject(L"Gamepad").GetNamedBoolean(L"SlideInput")&&root.GetNamedObject(L"Dial").GetNamedNumber(L"Sensitivity")==1.75,"nested modules preserve unknown fields and untouched precision");
                auto material=ParseMaterialConfig(root);
                check(material.For(L"Stage")==MaterialKind::LiquidGlass&&material.touchpad.width==420&&material.arkProfiles.front().size==70&&material.dial.sensitivity==1.75&&!material.gamepad.slide,"native module parser uses saved settings");
                NativeSettingsEdit inherit;inherit.stageMaterial=0;
                auto inherited=ApplyNativeSettings(*moduleRaw,inherit);
                check(inherited&&ParseMaterialConfig(NativeSettingsRoot(*inherited)).For(L"Stage")==MaterialKind::Mica,"Stage inherit restores existing legacy material");
            }
            auto missingModules=ReadNativeSettings(R"({"Other":1})");
            check(missingModules&&missingModules->overlays[4]==-1&&!ApplyNativeSettings(R"({"Other":1})",modulePatch),"absent module objects not synthesized");
            modulePatch.overlays[2]=129;check(!ApplyNativeSettings(moduleFixture,modulePatch),"overlay range validation");
            const auto gestureFixture=R"({"MultiTouch":{"Enabled":true,"EdgeEnabled":false,"HoldSeconds":0.2345,"Bindings":[{"Fingers":2,"Gesture":"Tap","Future":7}]},"GestureApps":[{"Target":"test.exe","Options":{"Enabled":true}}],"EdgeGestures":[{"Kind":1,"Command":"Stage","Enabled":true}],"Other":9})";
            auto gestureFields=ReadNativeSettings(gestureFixture);
            check(gestureFields&&gestureFields->overlays[12]==1&&gestureFields->overlays[17]==1&&gestureFields->overlays[14]==235,"legacy shared edge master read and hold milliseconds");
            NativeSettingsEdit gesturePatch;gesturePatch.overlays[12]=0;gesturePatch.overlays[15]=2000;gesturePatch.overlays[18]=0;gesturePatch.overlays[20]=0;gesturePatch.overlays[21]=45;
            auto gestureEdited=ApplyNativeSettings(gestureFixture,gesturePatch);
            check(gestureEdited.has_value(),"legacy gesture master decoupling accepted");
            if(gestureEdited){
                auto root=NativeSettingsRoot(*gestureEdited);auto multi=root.GetNamedObject(L"MultiTouch");
                check(!multi.GetNamedBoolean(L"Enabled")&&multi.GetNamedBoolean(L"EdgeEnabled")&&multi.GetNamedNumber(L"GestureSchema")==1&&multi.GetNamedNumber(L"HoldSeconds")==.2345,"disabling global master preserves old effective edge state and precision");
                check(multi.GetNamedArray(L"Bindings").GetAt(0).GetObject().GetNamedNumber(L"Future")==7&&root.GetNamedArray(L"GestureApps").GetAt(0).GetObject().GetNamedObject(L"Options").GetNamedBoolean(L"Enabled")&&root.GetNamedArray(L"EdgeGestures").GetAt(0).GetObject().GetNamedBoolean(L"Enabled"),"gesture bindings and profile retained");
                root.SetNamedValue(L"CompatibilityTopHeight",JsonValue::CreateNumberValue(0));
                check(ParseMaterialConfig(root).topEdges.height==1,"native compatibility top height clamps down to 1 DIP");
                root.SetNamedValue(L"CompatibilityTopHeight",JsonValue::CreateNumberValue(72));
                auto config=ParseMaterialConfig(root);
                check(!config.multiTouch.enabled&&config.multiTouch.spacing==2000&&!config.globalEdgeWide&&!config.showBottomIndicator&&config.topEdges.left==45&&config.topEdges.height==72,"native input parser consumes new gesture settings");
            }
            NativeSettingsEdit edgeOff;edgeOff.overlays[17]=0;
            auto edgeDisabled=ApplyNativeSettings(gestureFixture,edgeOff);
            check(edgeDisabled&&NativeSettingsRoot(*edgeDisabled).GetNamedObject(L"MultiTouch").GetNamedBoolean(L"Enabled")&&!NativeSettingsRoot(*edgeDisabled).GetNamedObject(L"MultiTouch").GetNamedBoolean(L"EdgeEnabled"),"legacy edge master disable preserves global gestures");
            check(!ApplyNativeSettings(R"({"MultiTouch":{"GestureSchema":"bad","Enabled":true}})",edgeOff),"malformed legacy master rejected");
            check(!ApplyNativeSettings(R"({"Other":1})",edgeOff),"absent gesture object not synthesized");
            gesturePatch.overlays[14]=3001;check(!ApplyNativeSettings(gestureFixture,gesturePatch),"gesture numeric bounds rejected");
            const auto bindingsFixture=R"({"MultiTouch":{"Enabled":true,"EdgeEnabled":true,"GestureSchema":1,"Bindings":[{"Fingers":2,"Gesture":"Tap","Action":{"Kind":1,"Command":"Desktop","Enabled":true,"Future":7},"FutureRow":8},{"Fingers":2,"Gesture":"Custom","Points":[{"X":1,"Y":2}],"Action":{"Kind":1,"Command":"Wheel"}},{"Fingers":3,"Gesture":"Tap","Action":{"Kind":2,"Command":"app.exe"}}]},"EdgeGestures":[{"Kind":1,"Command":"Stage","Enabled":true,"Unknown":9},{"Kind":1,"Command":"NotificationCenter"},{"Kind":0},{"Kind":0},{"Kind":0}],"GestureApps":[{"Target":"test.exe","Options":{"Bindings":[]}}]})";
            auto slots=ReadNativeSettings(bindingsFixture);
            check(slots&&slots->bindings[0]&&slots->bindings[0]->command==0&&!slots->bindings[1]&&slots->bindings[6]&&slots->bindings[6]->command==10&&!slots->bindings[14],"supported binding slots and unsupported legacy preserved");
            check(BindingSlotAt(5).fingers==1&&BindingSlotAt(5).gesture==3&&BindingSlotAt(37).fingers==5&&BindingSlotAt(37).gesture==7,"all gesture slot boundaries");
            check(!BindingValueValid(2,{BindingMode::Builtin,0,{}})&&BindingValueValid(2,{BindingMode::Builtin,2,{}})&&!BindingValueValid(0,{BindingMode::Builtin,10,{}}),"edge commands restricted by route");
            NativeSettingsEdit bindingPatch;
            bindingPatch.bindings[0]=BindingValue{};bindingPatch.bindings[2]=BindingValue{BindingMode::Builtin,2,{}};
            bindingPatch.bindings[6]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'C'}};
            bindingPatch.bindings[5]=BindingValue{BindingMode::Builtin,5,{}};
            auto bindingRaw=ApplyNativeSettings(bindingsFixture,bindingPatch);
            check(bindingRaw.has_value(),"binding transaction multiple edits");
            if(bindingRaw){
                auto root=NativeSettingsRoot(*bindingRaw);auto edges=root.GetNamedArray(L"EdgeGestures");
                auto list=root.GetNamedObject(L"MultiTouch").GetNamedArray(L"Bindings");auto first=list.GetAt(0).GetObject();
                check(!edges.GetAt(0).GetObject().GetNamedBoolean(L"Enabled")&&edges.GetAt(0).GetObject().GetNamedString(L"Command")==L"Stage"&&edges.GetAt(0).GetObject().GetNamedNumber(L"Unknown")==9&&edges.GetAt(1).GetObject().GetNamedString(L"Command")==L"NotificationCenter","disable preserves old action and unrelated edge");
                check(first.GetNamedNumber(L"FutureRow")==8&&first.GetNamedObject(L"Action").GetNamedNumber(L"Future")==7&&list.GetAt(1).GetObject().GetNamedString(L"Gesture")==L"Custom"&&list.Size()==4&&root.GetNamedArray(L"GestureApps").Size()==1,"preserve unknown and custom rows while appending binding");
                auto cfg=ParseMaterialConfig(root);
                check(cfg.edgeBindings.For(2)==input::EdgeAction::Overview&&cfg.edgeBindings.For(0)==input::EdgeAction::None&&cfg.multiTouch.Find(2,input::MultiGesture::Tap)&&cfg.multiTouch.Find(1,input::MultiGesture::Hold),"saved bindings consumed by native parser");
                check(ApplyNativeSettings(*bindingRaw,bindingPatch).has_value(),"idempotent binding edit");
            }
            bindingPatch.bindings[1]=BindingValue{BindingMode::Builtin,1,{}};
            check(!ApplyNativeSettings(bindingsFixture,bindingPatch),"unsupported original binding read-only");
            NativeSettingsEdit duplicateEdit;duplicateEdit.bindings[6]=BindingValue{BindingMode::Builtin,10,{}};
            check(!ApplyNativeSettings(R"({"MultiTouch":{"Bindings":[{},{"Fingers":2,"Gesture":"Tap"}]}})",duplicateEdit),"duplicate gesture slot rejected");
            duplicateEdit.bindings[6]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,VK_CONTROL}};
            check(!ApplyNativeSettings(bindingsFixture,duplicateEdit),"duplicate chord rejected");
            const auto regionFixture=R"({"TopEdgeOpacity":0.2345,"IndicatorActions":{"Left":{"Kind":3,"Keys":[17,517],"Unknown":8},"Tap":{"Kind":1,"Command":"StartMenu","Future":7}},"Other":9})";
            auto regionFields=ReadNativeSettings(regionFixture);
            check(regionFields&&regionFields->regionOpacity==std::array<int,5>{0,23,0,0,23}&&!regionFields->bindings[38]&&regionFields->bindings[39]&&regionFields->bindings[39]->command==7&&regionFields->bindings[41]&&regionFields->bindings[41]->mode==BindingMode::Disabled,"legacy opacity fallback and inherited indicator defaults");
            NativeSettingsEdit regionEdit;regionEdit.regionOpacity[4]=75;regionEdit.bindings[42]=BindingValue{};regionEdit.bindings[39]=BindingValue{BindingMode::Builtin,2,{}};
            auto regionRaw=ApplyNativeSettings(regionFixture,regionEdit);
            check(regionRaw.has_value(),"region and indicator partial update");
            if(regionRaw){
                auto root=NativeSettingsRoot(*regionRaw);auto array=root.GetNamedArray(L"CompatibilityRegionOpacity");auto indicator=root.GetNamedObject(L"IndicatorActions");
                check(array.Size()==5&&array.GetNumberAt(1)==.2345&&array.GetNumberAt(4)==.75&&root.GetNamedNumber(L"TopEdgeOpacity")==.2345&&root.GetNamedNumber(L"Other")==9,"legacy array migration preserves opposite top precision and unrelated fields");
                check(indicator.GetNamedObject(L"Left").GetNamedNumber(L"Unknown")==8&&indicator.GetNamedObject(L"Tap").GetNamedNumber(L"Future")==7&&!indicator.GetNamedObject(L"Tap").GetNamedBoolean(L"Enabled"),"unsupported and disabled indicator payload preserved");
                auto cfg=ParseMaterialConfig(root);
                check(cfg.indicatorBindings.actions[1]==input::IndicatorCommand::Overview&&cfg.indicatorBindings.actions[4]==input::IndicatorCommand::None&&cfg.indicatorBindings.actions[2]==input::IndicatorCommand::Overview&&std::abs(cfg.topEdges.opacity[4]-.75)<.001&&std::abs(cfg.topEdges.opacity[1]-.2345)<.001,"native config uses edited indicator and top opacity without affecting default up");
            }
            NativeSettingsEdit defaultOff;defaultOff.bindings[38]=BindingValue{};
            auto disabledDefault=ApplyNativeSettings(R"({"Other":1})",defaultOff);
            check(disabledDefault&&ParseMaterialConfig(NativeSettingsRoot(*disabledDefault)).indicatorBindings.actions[0]==input::IndicatorCommand::None&&ParseMaterialConfig(NativeSettingsRoot(*disabledDefault)).indicatorBindings.actions[1]==input::IndicatorCommand::PreviousApp,"explicit disable inherited indicator creates only chosen override");
            check(!ApplyNativeSettings(R"({"IndicatorActions":"bad"})",defaultOff),"malformed indicator object protected");
            regionEdit.regionOpacity[4]=101;check(!ApplyNativeSettings(regionFixture,regionEdit),"invalid region percent rejected");
            regionEdit.regionOpacity[4]=50;check(!ApplyNativeSettings(R"({"CompatibilityRegionOpacity":[0,0]})",regionEdit),"malformed region array protected");
            const auto profilesFixture=R"({"MultiTouch":{"Enabled":true,"Bindings":[{"Fingers":2,"Gesture":"Tap","Action":{"Kind":1,"Command":"Desktop"}}]},"GestureApps":[{"Name":"Editor","Target":"C:\\Apps\\Editor.exe","Options":{"Enabled":false,"Bindings":[{"Fingers":2,"Gesture":"Custom","Points":[{"X":1,"Y":2}],"Action":{"Kind":1,"Command":"Wheel"}}],"Future":8},"Unknown":9},{"Target":"C:\\Apps\\Other.exe","Options":{"Enabled":true,"Bindings":[]}}]})";
            auto profileFields=ReadNativeSettings(profilesFixture);
            check(profileFields&&profileFields->gestureProfiles.size()==2&&profileFields->gestureProfiles[0].enabled==false&&profileFields->gestureProfiles[0].bindings[6]&&!profileFields->gestureProfiles[0].bindings[0]&&!profileFields->gestureProfiles[0].bindings[38],"profile scope has only standard gesture slots");
            NativeSettingsEdit profilePatch;GestureProfileEdit profile{0,L"C:\\Apps\\Editor.exe"};profile.enabled=true;profile.bindings[6]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'A'}};
            profilePatch.gestureProfiles.push_back(profile);
            auto editedProfile=ApplyNativeSettings(profilesFixture,profilePatch);
            check(editedProfile.has_value(),"scoped profile edit");
            if(editedProfile){
                auto root=NativeSettingsRoot(*editedProfile);auto profileRows=root.GetNamedArray(L"GestureApps");auto first=profileRows.GetObjectAt(0);auto options=first.GetNamedObject(L"Options");
                check(first.GetNamedNumber(L"Unknown")==9&&options.GetNamedNumber(L"Future")==8&&options.GetNamedArray(L"Bindings").GetObjectAt(0).GetNamedString(L"Gesture")==L"Custom"&&profileRows.GetObjectAt(1).GetNamedObject(L"Options").GetNamedArray(L"Bindings").Size()==0,"preserves other profiles and custom shape");
                auto config=ParseMaterialConfig(root);
                                const auto* global=config.multiTouch.Find(2,input::MultiGesture::Tap);
                const auto* scoped=config.gestureApps.empty()?nullptr:config.gestureApps[0].options.Find(2,input::MultiGesture::Tap);
                check(global&&global->action.builtin==input::IndicatorCommand::Desktop&&scoped&&config.gestureApps[0].options.enabled&&scoped->action.custom.keys==std::vector<WORD>{VK_CONTROL,'A'},"global and profile bindings remain separate");
                check(input::SelectProfile(config.gestureApps,{L"c:\\apps\\editor.exe"},true)==0&&input::SelectProfile(config.gestureApps,{L"c:\\apps\\editor.exe"},false)==-1,"profile matching retains profileAvailability gate");
            }
            profilePatch.gestureProfiles[0].target=L"wrong.exe";check(!ApplyNativeSettings(profilesFixture,profilePatch),"profile identity mismatch rejected");
            profilePatch.gestureProfiles[0]=profile;profilePatch.gestureProfiles[0].bindings[0]=BindingValue{};check(!ApplyNativeSettings(profilesFixture,profilePatch),"profile cannot change global edge binding");
            profilePatch.gestureProfiles[0]=profile;profilePatch.gestureProfiles.push_back(profile);check(!ApplyNativeSettings(profilesFixture,profilePatch),"duplicate edits rejected");
            auto duplicateProfiles=ReadNativeSettings(R"({"GestureApps":[{"Target":"shell:AppsFolder\\A!B","Options":{}},{"Target":"a!b","Options":{}}]})");
            check(duplicateProfiles&&duplicateProfiles->gestureProfiles.empty(),"duplicate normalized targets not editable");
            NativeSettingsEdit lifecycle;
            GestureProfileEdit ren{1,L"C:\\Apps\\Other.exe"};ren.name=L"Other renamed";ren.options[1]=750;ren.options[2]=1234;
            GestureProfileEdit del{0,L"C:\\Apps\\Editor.exe"};del.remove=true;
            lifecycle.gestureProfiles={del,ren};lifecycle.gestureAdds={{L"New",L"C:\\Apps\\New.exe"},{L"UWP",L"shell:AppsFolder\\Family!App"}};
            auto lifecycleRaw=ApplyNativeSettings(profilesFixture,lifecycle);
            check(lifecycleRaw.has_value(),"profile batch removal rename and add");
            if(lifecycleRaw){
                auto root=NativeSettingsRoot(*lifecycleRaw);auto list=root.GetNamedArray(L"GestureApps");
                auto renamed=list.GetObjectAt(0);auto opts=renamed.GetNamedObject(L"Options");
                check(list.Size()==3&&renamed.GetNamedString(L"Target")==L"C:\\Apps\\Other.exe"&&renamed.GetNamedString(L"Name")==L"Other renamed"&&opts.GetNamedNumber(L"HoldSeconds")==.75&&opts.GetNamedNumber(L"MaxSpacing")==1234,"remove after edits keeps exact index identity");
                check(list.GetObjectAt(1).GetNamedObject(L"Options").Stringify()==root.GetNamedObject(L"MultiTouch").Stringify()&&list.GetObjectAt(2).GetNamedString(L"Target")==L"shell:AppsFolder\\Family!App","new profiles clone current global and allow AUMID");
            }
            lifecycle.gestureAdds.push_back({L"duplicate",L"family!app"});check(!ApplyNativeSettings(profilesFixture,lifecycle),"duplicate added AUMID rejected");
            check(!GestureProfileNewTarget(L"C:\\Apps\\..\\Editor.exe")&&!GestureProfileNewTarget(L"relative.exe")&&!GestureProfileNewTarget(L"C:\\Apps\\Editor.lnk")&&GestureProfileNewTarget(L"C:\\Apps\\Editor.exe"),"new target syntax validation");
            lifecycle.gestureAdds.clear();lifecycle.gestureProfiles[1].options[1]=3001;check(!ApplyNativeSettings(profilesFixture,lifecycle),"profile option bounds");
            const auto overlayFixture=R"({"BallApps":[{"Target":"C:\\Apps\\Editor.exe","Gestures":[{"Kind":1,"Command":"Desktop","Future":7},{"Kind":2,"Command":"app.exe"}]}],"ArkProfiles":[{"Options":{"ArkSize":58}},{"Target":"C:\\Apps\\Editor.exe","Options":{"ArkSize":60,"Future":42},"Buttons":[{"Pinned":true}]}],"DialApps":[{"Target":"C:\\Apps\\Editor.exe","Options":{"Size":100,"Opacity":0.731,"Tools":[{"Name":"Test","Preset":"Volume"}]}}],"BallSize":65,"Dial":{"Size":140}})";
            auto overlayFields=ReadNativeSettings(overlayFixture);
            check(overlayFields&&overlayFields->overlayProfiles.size()==3&&overlayFields->overlayProfiles[0].actions[0]&&!overlayFields->overlayProfiles[0].actions[1]&&!overlayFields->overlayProfiles[0].actions[2]&&overlayFields->overlayProfiles[1].options[3]==60&&overlayFields->overlayProfiles[2].options[0]==100,"overlay profiles scoped read and unsupported preserved");
            NativeSettingsEdit scoped;
            OverlayProfileEdit ballScoped{OverlayProfileKind::Ball,0,L"C:\\Apps\\Editor.exe"};ballScoped.actions[0]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'Z'}};
            OverlayProfileEdit arkScoped{OverlayProfileKind::Ark,1,L"C:\\Apps\\Editor.exe"};arkScoped.options[3]=90;
            OverlayProfileEdit dialScoped{OverlayProfileKind::Dial,0,L"C:\\Apps\\Editor.exe"};dialScoped.options[1]=150;
            scoped.overlayProfiles={ballScoped,arkScoped,dialScoped};
            auto scopedRaw=ApplyNativeSettings(overlayFixture,scoped);
            check(scopedRaw.has_value(),"scoped overlay batch edit");
            if(scopedRaw){
                auto root=NativeSettingsRoot(*scopedRaw);
                auto ball=root.GetNamedArray(L"BallApps").GetObjectAt(0).GetNamedArray(L"Gestures");
                auto arks=root.GetNamedArray(L"ArkProfiles");
                auto dial=root.GetNamedArray(L"DialApps").GetObjectAt(0).GetNamedObject(L"Options");
                check(ball.GetObjectAt(0).GetNamedNumber(L"Future")==7&&ball.GetObjectAt(1).GetNamedNumber(L"Kind")==2&&arks.GetObjectAt(0).GetNamedObject(L"Options").GetNamedNumber(L"ArkSize")==58&&arks.GetObjectAt(1).GetNamedArray(L"Buttons").Size()==1,"preserves global and unsupported overlay rows and buttons");
                check(dial.GetNamedNumber(L"Opacity")==.731&&dial.GetNamedArray(L"Tools").Size()==1&&dial.GetNamedNumber(L"Sensitivity")==1.5&&root.GetNamedObject(L"Dial").GetNamedNumber(L"Size")==140,"dial scope and precision preserved");
            }
            scoped.overlayProfiles[0].actions[1]=BindingValue{};check(!ApplyNativeSettings(overlayFixture,scoped),"unsupported Ball binding protected");
            scoped.overlayProfiles[0]=ballScoped;scoped.overlayProfiles[1].index=0;check(!ApplyNativeSettings(overlayFixture,scoped),"default Ark cannot be edited through app profiles");
            scoped.overlayProfiles[1]=arkScoped;scoped.overlayProfiles[2].target=L"wrong.exe";check(!ApplyNativeSettings(overlayFixture,scoped),"overlay identity mismatch protected");
            const auto cloneOverlayFixture=R"({"Gestures":[{"Kind":1,"Command":"Desktop","Extra":3}],"BallApps":[{"Target":"C:\\Apps\\Old.exe","Gestures":[]}],"ArkProfiles":[{"Target":"","Options":{"ArkSize":58},"Buttons":[{"Pinned":true,"Future":9}]},{"Target":"C:\\Apps\\Old.exe","Options":{"ArkSize":60}},{"Target":"C:\\Apps\\Keep.exe","Options":{"ArkSize":70}}],"Dial":{"Size":140,"Tools":[{"Name":"Volume","Future":5}]},"DialApps":[{"Target":"C:\\Apps\\Old.exe","Options":{"Size":100}}]})";
            NativeSettingsEdit overlayLife;
            OverlayProfileEdit dropArk{OverlayProfileKind::Ark,1,L"C:\\Apps\\Old.exe"};dropArk.remove=true;
            OverlayProfileEdit renameArk{OverlayProfileKind::Ark,2,L"C:\\Apps\\Keep.exe"};renameArk.name=L"Kept";renameArk.options[3]=88;
            overlayLife.overlayProfiles={dropArk,renameArk};
            overlayLife.overlayAdds={{OverlayProfileKind::Ball,L"B",L"Family!App"},{OverlayProfileKind::Ark,L"A",L"C:\\Apps\\New.exe"},{OverlayProfileKind::Dial,L"D",L"Family!App"}};
            auto lifeRaw=ApplyNativeSettings(cloneOverlayFixture,overlayLife);
            check(lifeRaw.has_value(),"overlay lifecycle batch");
            if(lifeRaw){
                auto root=NativeSettingsRoot(*lifeRaw);auto arks=root.GetNamedArray(L"ArkProfiles");
                check(arks.Size()==3&&arks.GetObjectAt(0).GetNamedString(L"Target").empty()&&arks.GetObjectAt(1).GetNamedString(L"Name")==L"Kept"&&arks.GetObjectAt(1).GetNamedObject(L"Options").GetNamedNumber(L"ArkSize")==88,"remove preserves default and exact rename index");
                check(arks.GetObjectAt(2).GetNamedArray(L"Buttons").Stringify()==arks.GetObjectAt(0).GetNamedArray(L"Buttons").Stringify()&&arks.GetObjectAt(2).GetNamedObject(L"Options").GetNamedNumber(L"ArkSize")==58,"clone Ark default and buttons");
                check(root.GetNamedArray(L"BallApps").GetObjectAt(1).GetNamedArray(L"Gestures").Stringify()==root.GetNamedArray(L"Gestures").Stringify()&&root.GetNamedArray(L"DialApps").GetObjectAt(1).GetNamedObject(L"Options").Stringify()==root.GetNamedObject(L"Dial").Stringify(),"clone global Ball and Dial including unknown data");
            }
            overlayLife.overlayAdds.push_back({OverlayProfileKind::Ball,L"Duplicate",L"shell:AppsFolder\\family!app"});check(!ApplyNativeSettings(cloneOverlayFixture,overlayLife),"normalized duplicate per module");
            NativeSettingsEdit invalidArk;invalidArk.overlayAdds={{OverlayProfileKind::Ark,L"A",L"C:\\Apps\\New.exe"}};
            check(!ApplyNativeSettings(R"({"ArkProfiles":[]})",invalidArk)&&!ApplyNativeSettings(R"({"ArkProfiles":[{"Target":"old.exe","Options":{}}]})",invalidArk),"Ark add requires intact default");
            NativeSettingsEdit removeDefault;OverlayProfileEdit defaultArk{OverlayProfileKind::Ark,0,L"C:\\Apps\\Old.exe"};defaultArk.remove=true;removeDefault.overlayProfiles.push_back(defaultArk);
            check(!ApplyNativeSettings(R"({"ArkProfiles":[{"Target":"C:\\Apps\\Old.exe","Options":{}}]})",removeDefault),"Ark default removal forbidden even with target");
            const auto itemFixture=R"({"ArkProfiles":[{"Target":"","Buttons":[{"Pinned":true,"X":99,"Action":{"Kind":3,"Keys":[17,65],"Label":"Copy","Future":7}},{"Action":{"Kind":2,"Command":"app.exe"}}]},{"Target":"C:\\Apps\\Editor.exe","Buttons":[{"Action":{"Kind":1,"Command":"Desktop"}}]}],"Dial":{"Tools":[{"Name":"Scroll","Preset":"Scroll","Clockwise":{"Enabled":true,"Future":5}},{"Name":"Custom","Preset":"Custom","Clockwise":{"Kind":3,"Keys":[17,67]},"CounterClockwise":{"Kind":3,"Keys":[17,90]}}]},"DialApps":[{"Target":"C:\\Apps\\Editor.exe","Options":{"Tools":[{"Name":"Other","Preset":"Volume"}]}}]})";
            auto itemFields=ReadNativeSettings(itemFixture);
            check(itemFields&&itemFields->overlayItems.size()==4&&itemFields->overlayItems[0].items[0].pinned==true&&!itemFields->overlayItems[0].items[1].actions[0]&&itemFields->overlayItems[1].items[0].rotation[0]==true&&!itemFields->overlayItems[1].items[0].actions[1],"overlay item scopes and preset behavior");
            NativeSettingsEdit itemPatch;
            OverlayItemEdit arkEdit{{OverlayProfileKind::Ark,0,L""},0};arkEdit.name=L"Paste";arkEdit.pinned=false;arkEdit.actions[0]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'V'}};
            OverlayItemEdit scrollEdit{{OverlayProfileKind::Dial,0,L""},0};scrollEdit.rotation[0]=false;
            OverlayItemEdit customEdit{{OverlayProfileKind::Dial,0,L""},1};customEdit.actions[2]=BindingValue{BindingMode::Builtin,2,{}};
            OverlayItemEdit appEdit{{OverlayProfileKind::Dial,0,L"C:\\Apps\\Editor.exe"},0};appEdit.rotation[1]=false;
            itemPatch.overlayItems={arkEdit,scrollEdit,customEdit,appEdit};
            auto editedItems=ApplyNativeSettings(itemFixture,itemPatch);
            check(editedItems.has_value(),"overlay items batch edit");
            if(editedItems){
                auto root=NativeSettingsRoot(*editedItems);
                auto a=root.GetNamedArray(L"ArkProfiles").GetObjectAt(0).GetNamedArray(L"Buttons").GetObjectAt(0);
                auto tools=root.GetNamedObject(L"Dial").GetNamedArray(L"Tools");
                check(a.GetNamedNumber(L"X")==99&&a.GetNamedObject(L"Action").GetNamedNumber(L"Future")==7&&a.GetNamedObject(L"Action").GetNamedString(L"Label")==L"Paste","Ark keeps position and action metadata");
                check(tools.GetObjectAt(0).GetNamedString(L"Preset")==L"Scroll"&&!tools.GetObjectAt(0).GetNamedObject(L"Clockwise").GetNamedBoolean(L"Enabled")&&tools.GetObjectAt(0).GetNamedObject(L"Clockwise").GetNamedNumber(L"Future")==5&&tools.GetObjectAt(1).GetNamedObject(L"CounterClockwise").GetNamedString(L"Command")==L"Overview","presets and custom rotation edited independently");
            }
            itemPatch.overlayItems[1].actions[1]=BindingValue{BindingMode::Keyboard,0,{'A'}};check(!ApplyNativeSettings(itemFixture,itemPatch),"preset rotation not replaced with shortcut");
            itemPatch.overlayItems[1]=scrollEdit;itemPatch.overlayItems[0].index=1;check(!ApplyNativeSettings(itemFixture,itemPatch),"unsupported Ark action not replaced");
            {
                NativeSettingsEdit listPatch;
                listPatch.overlayItemLists={{{OverlayProfileKind::Ark,0,L""},2,{1,0},{0}},{{OverlayProfileKind::Dial,0,L""},2,{1},{4}}};
                OverlayItemEdit kept{{OverlayProfileKind::Ark,0,L""},0};kept.name=L"Renamed";
                listPatch.overlayItems={kept};
                auto listResult=ApplyNativeSettings(itemFixture,listPatch);
                check(listResult.has_value(),"list lifecycle scoped batch");
                if(listResult){
                    auto root=NativeSettingsRoot(*listResult);auto buttons=root.GetNamedArray(L"ArkProfiles").GetObjectAt(0).GetNamedArray(L"Buttons");
                    auto tools=root.GetNamedObject(L"Dial").GetNamedArray(L"Tools");
                    check(buttons.Size()==3&&buttons.GetObjectAt(0).GetNamedObject(L"Action").GetNamedNumber(L"Kind")==2&&buttons.GetObjectAt(1).GetNamedObject(L"Action").GetNamedString(L"Label")==L"Renamed"&&buttons.GetObjectAt(1).GetNamedNumber(L"X")==99,"reorder preserves raw unknown action and property edit identity");
                    check(tools.Size()==2&&tools.GetObjectAt(0).GetNamedString(L"Name")==L"Custom"&&tools.GetObjectAt(1).GetNamedString(L"Preset")==L"Undo"&&tools.GetObjectAt(1).GetNamedObject(L"Clockwise").GetNamedBoolean(L"Enabled"),"preset addition and removal");
                }
                listPatch.overlayItemLists[0].order={1,1};check(!ApplyNativeSettings(itemFixture,listPatch),"duplicate order rejected");
                listPatch.overlayItemLists[0].order={1};check(!ApplyNativeSettings(itemFixture,listPatch),"edit removed item rejected");
                NativeSettingsEdit noLast;noLast.overlayItemLists={{{OverlayProfileKind::Dial,0,L""},1,{},{}}};
                check(!ApplyNativeSettings(R"({"Dial":{"Tools":[{"Name":"One"}]}})",noLast),"last tool protected");
                NativeSettingsEdit addEmpty;addEmpty.overlayItemLists={{{OverlayProfileKind::Dial,0,L""},0,{}, {0}}};
                check(ApplyNativeSettings(R"({"Dial":{"Tools":[]}})",addEmpty).has_value()&&!ApplyNativeSettings(R"({"Dial":{}})",addEmpty),"explicit empty list editable, inherited list protected");
                NativeSettingsEdit malformed;malformed.overlayItemLists={{{OverlayProfileKind::Dial,0,L""},2,{0,1},{0}}};
                check(!ApplyNativeSettings(R"({"Dial":{"Tools":[{},null]}})",malformed),"malformed raw rows not rearranged");
            }
            {
                const auto tabletFixture=R"({"TabletButtons":{"InputPath":"reader","VolumeDevice":"device","VolumeMode":"Block","Usage":13,"Actions":{"1":{"Kind":0,"Future":7},"4":{"Kind":2,"Command":"unknown.exe"},"5":{"Kind":1,"Command":"Desktop","Enabled":false}},"Extra":5},"PhysicalKeys":[{"Keys":[65536,65536],"Action":{"Kind":3,"Keys":[17,65],"Extra":9}},{"Keys":[65536,175],"Action":{"Kind":1,"Command":"Wheel"}},{"Keys":[65536,174],"Action":{"Kind":1,"Command":"Desktop"}}],"Other":8})";
                auto f=ReadNativeSettings(tabletFixture);
                check(f&&f->tabletBindings[1]&&f->tabletBindings[1]->keys==std::vector<WORD>{VK_CONTROL,'A'}&&!f->tabletBindings[4]&&f->tabletBindings[5]&&f->tabletBindings[5]->mode==BindingMode::Disabled&&f->tabletBindings[12]&&f->tabletBindings[12]->command==3,"tablet effective fallback and unsupported binding");
                NativeSettingsEdit t;t.tabletBindings[1]=BindingValue{};t.tabletBindings[12]=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'B'}};t.tabletBindings[14]=BindingValue{BindingMode::Builtin,2,{}};
                auto result=ApplyNativeSettings(tabletFixture,t);
                check(result.has_value(),"tablet scoped binding edits");
                if(result){
                    auto root=NativeSettingsRoot(*result);auto tablet=root.GetNamedObject(L"TabletButtons");auto actions=tablet.GetNamedObject(L"Actions");
                    auto a=actions.GetNamedObject(L"1");
                    check(a.GetNamedNumber(L"Kind")==3&&!a.GetNamedBoolean(L"Enabled")&&a.GetNamedNumber(L"Future")==7&&a.GetNamedNumber(L"Extra")==9,"explicit inherited disable preserves kind and metadata");
                    check(tablet.GetNamedString(L"InputPath")==L"reader"&&tablet.GetNamedString(L"VolumeDevice")==L"device"&&tablet.GetNamedString(L"VolumeMode")==L"Block"&&tablet.GetNamedNumber(L"Extra")==5&&!root.HasKey(L"TabletBindingsMigrated")&&root.GetNamedArray(L"PhysicalKeys").Size()==3,"hardware config and old physical entries untouched");
                    auto parsed=ParseMaterialConfig(root);
                    check(!parsed.tabletButtons.actions[1].enabled&&parsed.tabletButtons.actions[12].custom.keys==std::vector<WORD>{VK_CONTROL,'B'}&&parsed.tabletButtons.actions[13].command==L"Desktop"&&parsed.tabletButtons.actions[14].command==L"Overview","disabled legacy cannot revive and unrelated legacy still inherited");
                }
                t.tabletBindings[4]=BindingValue{};check(!ApplyNativeSettings(tabletFixture,t),"unsupported tablet binding read-only");
                NativeSettingsEdit first;first.tabletBindings[0]=BindingValue{BindingMode::Builtin,2,{}};
                check(ApplyNativeSettings(R"({"Other":1})",first).has_value()&&!ApplyNativeSettings(R"({"TabletButtons":{"Actions":"bad"}})",first),"missing tablet config created only for explicit edit, malformed protected");
            }
            {
                const auto externalFixture=R"({"PhysicalKeys":[{"Name":"Keyboard","Source":"Keyboard","Keys":[162,65],"Action":{"Kind":3,"Keys":[66],"Extra":9},"Other":7},{"Source":"Xbox","GamepadButtons":65536,"XboxTrigger":"LongPress","HoldSeconds":0.7891,"CancelOnRelease":true,"WheelConfirmWithA":true,"Action":{"Kind":1,"Command":"Wheel"}},{"Source":"PenTail","PenGesture":"Click","Action":{"Kind":1,"Command":"Desktop"}},{"Source":"Other","Keys":[65536,175],"Action":{"Kind":1,"Command":"Stage"}},{"Source":"Keyboard","Keys":[65],"Action":{"Kind":2,"Command":"app.exe"}}],"TabletButtons":{"VolumeMode":"Block"}})";
                auto f=ReadNativeSettings(externalFixture);
                check(f&&f->physicalBindings.size()==4&&f->physicalBindings[0].chord&&(*f->physicalBindings[0].chord)[0]==VK_LCONTROL&&f->physicalBindings[1].hold==789&&f->physicalBindings[2].trigger==0&&!f->physicalBindings[3].action,"physical scopes and legacy power excluded");
                NativeSettingsEdit p;PhysicalBindingEdit k{0,PhysicalSource::Keyboard};k.chord=std::vector<WORD>{VK_CONTROL,'D'};k.action=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'V'}};
                PhysicalBindingEdit x{1,PhysicalSource::Xbox};x.mask=0x20000;x.cancel=0;x.confirm=-1;
                PhysicalBindingEdit pen{2,PhysicalSource::Pen};pen.trigger=2;p.physicalBindings={k,x,pen};
                auto result=ApplyNativeSettings(externalFixture,p);
                check(result.has_value(),"physical edit batch");
                if(result){
                    auto root=NativeSettingsRoot(*result);auto list=root.GetNamedArray(L"PhysicalKeys");
                    check(list.GetObjectAt(0).GetNamedNumber(L"Other")==7&&list.GetObjectAt(0).GetNamedObject(L"Action").GetNamedNumber(L"Extra")==9&&list.GetObjectAt(1).GetNamedNumber(L"HoldSeconds")==.7891&&!list.GetObjectAt(1).HasKey(L"WheelConfirmWithA")&&list.GetObjectAt(3).GetNamedArray(L"Keys").GetNumberAt(0)==65536&&root.GetNamedObject(L"TabletButtons").GetNamedString(L"VolumeMode")==L"Block","physical metadata precision and tablet preserved");
                }
                p.physicalBindings[0].chord=std::vector<WORD>{VK_CONTROL,VK_LCONTROL};check(!ApplyNativeSettings(externalFixture,p),"normalized duplicate physical key rejected");
                p.physicalBindings[0]=k;p.physicalBindings[1].mask=0x400;check(!ApplyNativeSettings(externalFixture,p),"reserved Xbox bit rejected");
                p.physicalBindings[1]=x;p.physicalBindings[0].index=3;check(!ApplyNativeSettings(externalFixture,p),"legacy tablet row protected");
                p.physicalBindings[0].index=4;check(!ApplyNativeSettings(externalFixture,p),"unsupported physical action protected");
            }
            {
                const auto lifeFixture=R"({"PhysicalKeys":[{"Source":"Keyboard","Keys":[65],"Action":{"Kind":1,"Command":"Desktop"},"Extra":7},{"Source":"Other","Keys":[65536,175],"Action":{"Kind":1,"Command":"Stage"}},{"Source":"Xbox","GamepadButtons":4096,"Action":{"Kind":3,"Keys":[66]}},{"Source":"Keyboard","Keys":[66],"Action":{"Kind":2,"Command":"app.exe"}},{"Source":"PenTail","PenGesture":"Click","Action":{"Kind":1,"Command":"Desktop"}},null],"XboxDefaultsAdded":false})";
                auto lifeFields=ReadNativeSettings(lifeFixture);
                check(lifeFields&&lifeFields->physicalOrder==std::vector<uint32_t>{0,2,4},"physical lifecycle eligibility excludes power and unsupported rows");
                NativeSettingsEdit life;life.physicalList=PhysicalListEdit{{4,0},{PhysicalSource::Xbox}};
                PhysicalBindingEdit renamed{0,PhysicalSource::Keyboard};renamed.name=L"Kept";life.physicalBindings={renamed};
                auto lifeResult=ApplyNativeSettings(lifeFixture,life);
                check(lifeResult.has_value(),"physical list reorder and append");
                if(lifeResult){
                    auto root=NativeSettingsRoot(*lifeResult);auto list=root.GetNamedArray(L"PhysicalKeys");
                    check(list.Size()==6&&list.GetObjectAt(0).GetNamedString(L"Source")==L"PenTail"&&list.GetObjectAt(1).GetNamedArray(L"Keys").GetNumberAt(0)==65536&&list.GetObjectAt(2).GetNamedString(L"Name")==L"Kept"&&list.GetObjectAt(2).GetNamedNumber(L"Extra")==7&&list.GetObjectAt(3).GetNamedObject(L"Action").GetNamedNumber(L"Kind")==2&&list.GetAt(4).ValueType()==JsonValueType::Null&&!root.GetNamedBoolean(L"XboxDefaultsAdded"),"protected rows and migration flags preserved");
                    check(list.GetObjectAt(5).GetNamedNumber(L"GamepadButtons")==4096&&!list.GetObjectAt(5).GetNamedObject(L"Action").GetNamedBoolean(L"Enabled"),"new Xbox binding disabled");
                }
                life.physicalList->order={4,4};check(!ApplyNativeSettings(lifeFixture,life),"duplicate physical order rejected");
                life.physicalList->order={1,0};check(!ApplyNativeSettings(lifeFixture,life),"power row cannot move");
                life.physicalList->order={3,0};check(!ApplyNativeSettings(lifeFixture,life),"unsupported row cannot move");
                check(FormatXboxMask(0x30300)==L"LB + RB + LT + RT"&&FormatXboxMask(0x1000)==L"A","named Xbox button selection matches mask");
                NativeSettingsEdit first;first.physicalList=PhysicalListEdit{{},{PhysicalSource::Keyboard}};
                check(ApplyNativeSettings(R"({"Other":1})",first).has_value()&&!ApplyNativeSettings(R"({"PhysicalKeys":"bad"})",first),"missing physical list explicit creation, malformed protected");
            }
            {
                const auto strokeFixture=R"({"MultiTouch":{"Enabled":true,"Bindings":[{"Fingers":2,"Gesture":"Tap","Action":{"Kind":1,"Command":"Desktop"}},{"Name":"L","Fingers":2,"Gesture":"Custom","Points":[{"X":0,"Y":0},{"X":0,"Y":100},{"X":100,"Y":100}],"Paths":[],"Action":{"Kind":1,"Command":"Overview","Future":4},"Extra":7},{"Name":"Paths","Fingers":2,"Gesture":"Custom","Points":[{"X":0,"Y":0},{"X":100,"Y":0}],"Paths":[[{"X":0,"Y":0},{"X":100,"Y":0}],[{"X":5,"Y":0},{"X":105,"Y":0}]],"Action":{"Kind":1,"Command":"Desktop"}}]},"GestureApps":[{"Name":"Editor","Target":"C:\\Apps\\Editor.exe","Options":{"Enabled":true,"Bindings":[]}}]})";
                auto f=ReadNativeSettings(strokeFixture);
                check(f&&f->customGestures.size()==4&&f->customGestures[0].add&&f->customGestures[1].editable&&!f->customGestures[2].editable&&f->customGestures[3].add,"custom centroid and per-finger shape scope");
                NativeSettingsEdit e;CustomGestureEdit change{{},1};change.name=L"Z";change.points=input::Stroke{{0,0},{100,0},{0,100},{100,100}};
                CustomGestureEdit added{{0,L"C:\\Apps\\Editor.exe"},512,true};added.name=L"L";added.fingers=3;added.points=input::Stroke{{0,0},{0,100},{100,100}};added.action=BindingValue{BindingMode::Keyboard,0,{VK_CONTROL,'C'}};
                e.customGestures={change,added};auto result=ApplyNativeSettings(strokeFixture,e);
                check(result.has_value(),"custom shape scoped edit and add");
                if(result){
                    auto root=NativeSettingsRoot(*result);auto list=root.GetNamedObject(L"MultiTouch").GetNamedArray(L"Bindings");
                    check(list.GetObjectAt(1).GetNamedNumber(L"Extra")==7&&list.GetObjectAt(1).GetNamedObject(L"Action").GetNamedNumber(L"Future")==4&&list.GetObjectAt(2).GetNamedArray(L"Paths").Size()==2&&list.GetObjectAt(0).GetNamedString(L"Gesture")==L"Tap","custom shape preserves standard and multi-path metadata");
                    auto cfg=ParseMaterialConfig(root);auto& shapeBindings=cfg.gestureApps[0].options.bindings;
                    check(shapeBindings.size()==1&&shapeBindings[0].fingers==3&&shapeBindings[0].shape.points.size()==3&&input::MatchShape(*added.points,3,{{3,true,shapeBindings[0].shape.points,{}}})==0,"persisted template matches actual recognizer");
                }
                e.customGestures[0].index=2;check(!ApplyNativeSettings(strokeFixture,e),"per-finger paths not overwritten");
                e.customGestures[0]=change;e.customGestures[0].points=input::Stroke{{1,1},{1,1}};check(!ApplyNativeSettings(strokeFixture,e),"degenerate stroke refused");
                e.customGestures[0]=change;e.customGestures[1].scope.target=L"wrong.exe";check(!ApplyNativeSettings(strokeFixture,e),"custom scope mismatch refused");
                NativeSettingsEdit remove;CustomGestureEdit deleted{{},1};deleted.remove=true;remove.customGestures={deleted};
                auto shapeRemoved=ApplyNativeSettings(strokeFixture,remove);
                check(shapeRemoved&&NativeSettingsRoot(*shapeRemoved).GetNamedObject(L"MultiTouch").GetNamedArray(L"Bindings").GetObjectAt(1).GetNamedString(L"Name")==L"Paths","custom removal preserves other shape");
            }
            {
                OwnerOperationGate owner;
                {
                    OwnerOperationGate::Scope active(owner);
                    check(bool(active)&&!owner.Idle(),"owner operation admitted");
                    OwnerOperationGate::Scope nested(owner);
                    check(!nested,"nested acquisition rejected");
                    {
                        OwnerOperationGate::Scope stop(owner,true);
                        check(bool(stop)&&!active&&!owner.Idle(),"stop invalidates in-flight acquisition");
                    }
                    check(!active&&!owner.Idle(),"invalidated operation still owns local references");
                }
                check(owner.Idle(),"operation scope unwound");
                {
                    AsyncDrain drain;
                    auto listener=winrt::make_self<AudioListener>(nullptr,drain);
                    AudioWatch watch;watch.listener=listener;
                    watch.Stop();drain.Close(3000);
                    check(watch.StopConfirmed()&&drain.Status()==DrainStatus::Pending,"audio callback retained after stop");
                    listener=nullptr;
                    check(drain.Status()==DrainStatus::Drained,"audio callback release drains");
                }
                using Observable=winrt::Windows::Foundation::Collections::IObservableVector<int32_t>;
                CheckedSubscription<Observable,&winrt::impl::abi_t<Observable>::remove_VectorChanged> observed;
                auto vector=winrt::single_threaded_observable_vector<int32_t>();
                unsigned calls{};
                check(observed.Confirmed(),"unacquired subscription confirmed");
                const bool subscribed=observed.Subscribe(vector,[&](auto const& source){
                    return source.VectorChanged([&](auto const&,auto const&){++calls;});
                });
                vector.Append(1);check(subscribed&&calls==1&&!observed.Confirmed(),"active subscription accepted and delivers");
                observed.Reset();vector.Append(2);
                check(calls==1&&observed.Confirmed(),"ABI removal confirmed and callback not delivered");
                const bool reentrant=observed.Subscribe(vector,[&](auto const& source){
                    auto token=source.VectorChanged([&](auto const&,auto const&){++calls;});
                    observed.Reset();
                    check(!observed.Confirmed(),"reentrant reset cannot prove in-flight registration");
                    return token;
                });
                vector.Append(20);
                check(!reentrant&&calls==1&&observed.Confirmed(),"reentrant reset refuses late registration token");
                {
                    CheckedSubscription<Observable,&winrt::impl::abi_t<Observable>::remove_VectorChanged> nested;
                    unsigned oldCalls{},newCalls{};bool inner{};
                    const bool outer=nested.Subscribe(vector,[&](auto const& source){
                        auto token=source.VectorChanged([&](auto const&,auto const&){++oldCalls;});
                        inner=nested.Subscribe(vector,[&](auto const& latest){
                            return latest.VectorChanged([&](auto const&,auto const&){++newCalls;});
                        });
                        return token;
                    });
                    vector.Append(21);
                    check(!outer&&inner&&!oldCalls&&newCalls==1,"superseded registration refused without removing current token");
                    nested.Reset();vector.Append(22);
                    check(nested.Confirmed()&&!oldCalls&&newCalls==1,"nested subscription retires exactly once");
                }
                {
                    AsyncDrain drain;
                    using Delegate=winrt::Windows::Foundation::Collections::VectorChangedEventHandler<int32_t>;
                    Delegate retained(TrackedCallback(drain,[&](auto const&,auto const&){++calls;}));
                    const bool tracked=observed.Subscribe(vector,[&](auto const& source){return source.VectorChanged(retained);});
                    vector.Append(3);check(tracked&&calls==2,"tracked delegate accepted and delivers");
                    observed.Reset();drain.Close(3000);
                    check(observed.Confirmed()&&drain.Status()==DrainStatus::Pending,"ABI revocation not final delegate release");
                    retained=nullptr;
                    check(drain.Status()==DrainStatus::Drained,"final delegate reference proves release");
                    vector.Append(4);check(calls==2,"tracked delegate no post-revoke delivery");
                }
                try{observed.Subscribe(vector,[](auto const&)->winrt::event_token{throw winrt::hresult_error(E_FAIL);});}catch(...){}
                observed.Reset();check(!observed.Confirmed(),"registration fault remains sticky");
                bool attempted=false;
                const bool refused=observed.Subscribe(vector,[&](auto const& source){
                    attempted=true;
                    return source.VectorChanged([&](auto const&,auto const&){++calls;});
                });
                vector.Append(5);
                check(!refused&&!attempted&&calls==2&&!observed.Confirmed(),"uncertain subscription cannot register again");
                {
                    AsyncDrain drain;
                    winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                    auto request=std::make_shared<CenterRequest>(1);
                    request->shutdownTicket=drain.Admit();
                    auto fixture=[](CenterCoroutineFrame<CenterRequest,HANDLE> work)->winrt::fire_and_forget{
                        work.Finish(true);
                        co_await winrt::resume_on_signal(std::get<0>(work.args));
                    };
                    check(bool(release)&&bool(request->shutdownTicket),"coroutine test handles");
                    if(release&&request->shutdownTicket){
                        LaunchCenterCoroutine(drain,fixture,request,release.get());
                        drain.Close(3000);
                        check(request->Done()&&drain.Status()==DrainStatus::Pending,"result completion cannot prove suspended frame release");
                        SetEvent(release.get());
                        check(WaitForSingleObject(drain.Event(),3000)==WAIT_OBJECT_0&&drain.Status()==DrainStatus::Drained,"coroutine frame release drains independent lifetime");
                    }
                }
                {
                    auto a=std::make_shared<CenterRequest>(1);
                    auto b=std::make_shared<RadioReadRequest>(2);
                    a->Finish(true);
                    check(!ReleaseCompletedCenterRequests(a,b)&&a&&b,"terminal requests cannot discard unfinished producer");
                    CancelCenterRequests(a,b);
                    check(!a->Live()&&!b->Live()&&!b->Done(),"cancellation does not publish completion");
                    b->Finish(false);a->Finish(false);
                    check(a->success,"duplicate completion cannot overwrite first result");
                    check(ReleaseCompletedCenterRequests(a,b)&&!a&&!b,"terminal completed requests release together");
                }
                auto wake=std::make_shared<CenterWake>();
                HWND sink=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
                check(sink!=nullptr,"center notification message-only test sink");
                if(sink){
                    check(CenterActionCurrent(7,7,true,true)&&!CenterActionCurrent(7,8,true,true)&&!CenterActionCurrent(7,7,true,false),"center action requires current safe generation");
                    check(CenterActionAfterHide(7,8,false,true)&&!CenterActionAfterHide(7,9,false,true)&&!CenterActionAfterHide(7,8,true,true)&&!CenterActionAfterHide(7,8,false,false),"intentional hide permits only one generation change and safe hidden window");
                    CenterTransition transition;
                    {
                        CenterTransition::Scope operation(transition);
                        transition.Request(sink,false);
                        check(!transition.Take()&&!transition.Settled(),"center hide defers during operation");
                        transition.Request(sink,true);
                        check(!transition.Take(),"center reopen also deferred");
                        MSG queued{};
                        check(!PeekMessageW(&queued,sink,CenterTransition::Message,CenterTransition::Message,PM_REMOVE),"no recursive transition message while busy");
                    }
                    MSG queued{};
                    check(PeekMessageW(&queued,sink,CenterTransition::Message,CenterTransition::Message,PM_REMOVE)&&
                        !PeekMessageW(&queued,sink,CenterTransition::Message,CenterTransition::Message,PM_REMOVE),"one deferred transition wake");
                    auto requested=transition.Take();
                    check(requested&&*requested&&transition.Settled(),"latest center visibility wins after unwind");
                    transition.Request(sink,false);
                    requested=transition.Take();
                    check(requested&&!*requested&&transition.Settled(),"terminal hide takes synchronously");
                    {
                        CenterTransition terminal;
                        {CenterTransition::Scope busy(terminal);terminal.Request(sink,true);terminal.Seal();terminal.Request(sink,true);check(!terminal.Take(),"sealed center defers cleanup while busy");}
                        MSG terminalWake{};
                        check(PeekMessageW(&terminalWake,sink,CenterTransition::Message,CenterTransition::Message,PM_REMOVE),"sealed transition wake");
                        auto hide=terminal.Take();check(hide&&!*hide&&terminal.TerminalSettled(),"terminal seal replaces pending reopen with hide");
                        terminal.Request(sink,true);check(!terminal.Take(),"sealed center cannot reopen");
                    }
                    {
                        RelayTimerSet timers;
                        check(timers.Arm(sink,402,100)&&timers.Arm(sink,408,100),"relay timer slots armed");
                        const auto prior=timers.Id(402);
                        check(timers.Resolve(sink,prior)==402&&!timers.Confirmed(),"relay timer dispatch resolves active slot");
                        check(timers.Stop(402)&&timers.Arm(sink,402,100)&&timers.Id(402)!=prior&&timers.WasOurId(prior)&&!timers.Resolve(sink,prior),"stale relay timer cannot affect fresh generation");
                        check(timers.Stop(402)&&timers.Stop(408)&&timers.Confirmed(),"relay timer slots released");
                        app::WindowTimerSet<421,430,0x5c0000> presentationTimers;
                        check(presentationTimers.Arm(sink,421,100)&&presentationTimers.Arm(sink,422,100)&&
                            presentationTimers.Arm(sink,425,100)&&presentationTimers.Arm(sink,426,100)&&presentationTimers.Arm(sink,430,100),"independent presentation deadlines and guard restore");
                        const auto ballId=presentationTimers.Id(421),dialId=presentationTimers.Id(422),guardId=presentationTimers.Id(426);
                        check(presentationTimers.Stop(421)&&presentationTimers.Resolve(sink,dialId)==422&&presentationTimers.Resolve(sink,guardId)==426&&
                            !presentationTimers.Resolve(sink,ballId),"role timer stop leaves other roles and guard intact");
                        check(presentationTimers.Arm(sink,421,100)&&presentationTimers.Id(421)!=ballId&&
                            presentationTimers.WasOurId(ballId)&&!presentationTimers.Resolve(sink,ballId),"stale role timer rejected after rearm");
                        check(presentationTimers.StopAll()&&presentationTimers.Confirmed(),"all role timers released");
                        app::WindowTimerSet<402,404,0x560000> stageTimers;
                        check(stageTimers.Arm(sink,402,100)&&stageTimers.Id(402)!=timers.Id(402)&&stageTimers.Resolve(sink,stageTimers.Id(402))==402,"stage timer namespace independent");
                        check(stageTimers.StopAll(),"stage timer set released");
                        LauncherDragTimer timer;
                        check(timer.Start(sink)&&!timer.Confirmed(),"drag timer acquired");
                        const auto old=timer.Id();
                        check(timer.Matches(sink,old)&&timer.Stop()&&timer.Confirmed(),"drag timer cancelled");
                        check(timer.Start(sink)&&timer.Id()!=old&&!timer.Matches(sink,old),"old queued timer cannot match next drag");
                        check(timer.Stop()&&timer.Confirmed(),"second drag timer released");
                    }
                    wake->Attach(sink);
                    CenterRequest completion(10);completion.wake=wake;
                    completion.Finish(true);wake->Signal(CenterRadioChanged);wake->Signal(CenterPowerChanged);
                    MSG msg{};
                    check(PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE)&&
                        !PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE),"center wake coalesces completion and state changes");
                    check(wake->Take()==(CenterCompletion|CenterRadioChanged|CenterPowerChanged)&&completion.Done()&&completion.success,"center wake preserves flags and published result");
                    wake->Signal(CenterWorkChanged);
                    check(PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE)&&wake->Take()==CenterWorkChanged,"center wake rearms after drain");
                    wake->Attach(nullptr);wake->Signal();
                    check(!wake->Take()&&!PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE),"center hidden detaches notifications");
                    wake->Close();
                    wake->Attach(sink);wake->Signal(CenterNetworkChanged);
                    check(!wake->Take()&&!PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE),"permanently closed wake cannot reattach");
                    auto fresh=std::make_shared<CenterWake>();fresh->Attach(sink);fresh->Signal(CenterNetworkChanged);
                    check(PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE)&&fresh->Take()==CenterNetworkChanged,"new center generation receives network change");
                    wake->Signal(CenterCompletion);
                    check(!PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE),"old generation cannot wake new window");
                    {
                        AsyncDrain drain;
                        auto listener=winrt::make_self<AudioListener>(fresh,drain);
                        bool securityFault=false;
                        {
                            CheckedUserSecurity security(securityFault);
                            auto attributes=security.Build();
                            winrt::handle event{CreateEventW(&attributes,FALSE,FALSE,nullptr)};
                            check(bool(event)&&attributes.lpSecurityDescriptor&&
                                IsValidSecurityDescriptor(attributes.lpSecurityDescriptor)&&!attributes.bInheritHandle,
                                "center event uses a valid non-inheritable same-user descriptor");
                            check(security.Close()&&security.Close()&&!securityFault,
                                "center event temporary security resources close exactly once");
                            check(bool(event)&&CloseHandle(event.detach())!=FALSE,
                                "center security fixture closes owned event");
                        }
                        {
                            CheckedUserSecurity security(securityFault);
                            (void)security.Build();
                            securityFault=true;
                            check(!security.Close()&&!security.Close(),
                                "center security cleanup cannot clear a sticky owner fault");
                        }
                        securityFault=false;
                        bool securityUnwound=false;
                        try{
                            CheckedUserSecurity security(securityFault);
                            (void)security.Build();
                            throw winrt::hresult_error(E_ABORT);
                        }catch(const winrt::hresult_error& error){securityUnwound=error.code()==E_ABORT;}
                        check(securityUnwound&&!securityFault,"center security resources retire on exceptional scope exit");
                        MediaSource::Lookup lookup{L"fixture"};
                        PROPVARIANT property{};
                        const wchar_t value[]=L"fixture media";
                        property.pwszVal=static_cast<LPWSTR>(CoTaskMemAlloc(sizeof(value)));
                        if(property.pwszVal){std::memcpy(property.pwszVal,value,sizeof(value));property.vt=VT_LPWSTR;}
                        check(property.vt==VT_LPWSTR&&lookup.ReleaseProperty(property)&&property.vt==VT_EMPTY,
                            "media title lookup releases property payload");
                        winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId())};
                        check(bool(process)&&lookup.ReleaseProcess(process)&&!process&&lookup.releaseConfirmed,
                            "media title lookup checks and clears owned process handle");
                        lookup.RecordRelease(false);
                        check(!lookup.ReleaseProperty(property)&&!lookup.ReleaseProcess(process)&&!lookup.releaseConfirmed,
                            "media title release failure remains sticky");
                        auto media=std::make_shared<MediaSource::CallbackGate>();
                        media->wake=fresh;
                        listener->OnNotify(nullptr);
                        listener->OnDefaultDeviceChanged(eRender,eConsole,nullptr);
                        media->Notify(CenterMediaChanged);
                        media->Notify(CenterArtworkChanged);
                        check(PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE)&&
                            !PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE)&&
                            fresh->Take()==(CenterVolumeChanged|CenterOutputChanged|CenterMediaChanged|CenterArtworkChanged),"audio and media coalesce into one center wake");
                        fresh->Close();
                        listener->OnNotify(nullptr);media->Notify(CenterMediaChanged);
                        check(!fresh->Take()&&!PeekMessageW(&msg,sink,CenterWake::Message,CenterWake::Message,PM_REMOVE),"retained audio/media callbacks cannot wake closed generation");
                        listener->Disconnect();media->Disconnect();listener=nullptr;
                        drain.Close(3000);check(drain.Status()==DrainStatus::Drained,"audio callback reference released");
                    }
                    fresh->Close();
                    input::OutsideWatch outside;
                    outside.SetNotify(sink);outside.Arm({0,0,1,1});
                    outside.Mouse({2,2});
                    check(outside.Pending()&&!outside.StopConfirmed(),"outside pending notification is not stopped");
                    outside.SetNotify(nullptr);outside.Disarm();
                    check(!outside.StopConfirmed(),"outside temporary disarm is not terminal");
                    outside.SetNotify(sink);outside.Arm({0,0,1,1});outside.Mouse({2,2});
                    outside.Seal();
                    check(outside.StopConfirmed(),"outside notification sealed");
                    MSG outsideMessage{};
                    while(PeekMessageW(&outsideMessage,sink,input::OutsideWatch::Message,input::OutsideWatch::Message,PM_REMOVE)){}
                    // A stale overlay/relay reference cannot re-arm this generation.
                    outside.SetNotify(sink);outside.Arm({0,0,1,1});outside.Update({0,0,1,1});
                    POINTER_TOUCH_INFO outsideContact{};
                    outsideContact.pointerInfo.pointerFlags=POINTER_FLAG_DOWN;
                    outsideContact.pointerInfo.ptPixelLocation={2,2};
                    outside.Mouse({2,2});
                    check(!outside.Touch(std::span<const POINTER_TOUCH_INFO>(&outsideContact,1),0)&&
                        !outside.Pending()&&!outside.Consume()&&outside.StopConfirmed()&&
                        !PeekMessageW(&outsideMessage,sink,input::OutsideWatch::Message,input::OutsideWatch::Message,PM_REMOVE),
                        "sealed outside watch rejects stale mouse/touch and notification admissions");
                    outside.Seal();check(outside.StopConfirmed(),"outside seal is idempotent");
                    DestroyWindow(sink);
                    input::OutsideWatch failedOutside;failedOutside.SetNotify(sink);failedOutside.Arm({0,0,1,1});failedOutside.Mouse({2,2});
                    failedOutside.Seal();failedOutside.Seal();
                    check(!failedOutside.StopConfirmed(),"outside failed post remains unconfirmed");
                    auto failedWake=std::make_shared<CenterWake>();failedWake->Attach(sink);
                    failedWake->Signal(CenterMediaChanged);
                    check(failedWake->Take()==CenterMediaChanged&&!failedWake->Close()&&!failedWake->Closed(),"failed post retained and closure fault sticky");
                    CenterTransition failedTransition;
                    {CenterTransition::Scope busy(failedTransition);failedTransition.Request(sink,false);}
                    auto pendingHide=failedTransition.Take();
                    check(pendingHide&&!*pendingHide&&!failedTransition.Settled(),"failed deferred post retains request and blocks proof");
                }
                uint64_t due=100+CenterSafetyMs;CenterEarlier(due,220);CenterEarlier(due,400);
                check(due==220,"center brightness debounce deadline precedes watchdog");
            }
            CenterRequest request(10);
            check(!CenterResultCurrent(request,10,true),"pending request not complete");
            request.Finish(true);
            check(CenterResultCurrent(request,10,true)&&request.success&&!CenterResultCurrent(request,11,true)&&!CenterResultCurrent(request,10,false),"completion bound to visible generation");
            request.cancelled=true;
            check(!CenterResultCurrent(request,10,true),"cancelled completion ignored");
        }
        using app::ClassifySettingsChange;using app::SettingsChange;
        check(ClassifySettingsChange(R"({"x":{"a":1,"b":2}})",R"({"x":{"b":2,"a":1}})")==SettingsChange::None,"object ordering not semantic");
        check(ClassifySettingsChange(R"({"Language":"system","PanelMaterials":{"Touch":1}})",R"({"Language":"en","PanelMaterials":{"ControlCenter":2,"Touch":1,"Stage":3}})")==SettingsChange::PanelOnly,"only independently applied panel properties");
        check(ClassifySettingsChange(R"({"PanelMaterials":{"Touch":1}})",R"({"PanelMaterials":{"Touch":2}})")==SettingsChange::Input,"overlay material requires rebuild");
        check(ClassifySettingsChange(R"({"PanelMaterial":1})",R"({"PanelMaterial":2})")==SettingsChange::Input,"global material requires rebuild");
        check(ClassifySettingsChange(R"({"x":[1,2]})",R"({"x":[2,1]})")==SettingsChange::Input,"unknown array order remains meaningful");
        check(ClassifySettingsChange(R"({"Language":"en","Gestures":[1]})",R"({"Language":"zh","Gestures":[2]})")==SettingsChange::Input,"mixed change fails closed");
        check(ClassifySettingsChange("[]","{}")==SettingsChange::Input,"malformed comparison fails closed");
        {
            auto folder=std::filesystem::path(tempName);folder+=L".recovery";
            std::filesystem::create_directory(folder);
            struct RecoveryCleanup{std::filesystem::path folder;~RecoveryCleanup(){std::error_code ec;std::filesystem::remove_all(folder,ec);}} recoveryCleanup{folder};
            auto file=folder/L"settings.json";app::SettingsWriteStore recoveryStore(file);
            unsigned changes=0;
            ipc::SettingsServer recoveryServer(file,[&]{++changes;},L".recovery."+std::to_wstring(GetCurrentProcessId()),{},true);
            const auto defaultBytes=recoveryStore.Snapshot();
            auto [frame,recoveryOriginal]=recoveryServer.ReadForEdit();
            auto root=app::NativeSettingsRoot(recoveryOriginal);
            auto launchers=winrt::Windows::Data::Json::JsonArray::Parse(LR"([{"Name":"Keep","Target":"C:\\App.exe","Future":9}])");
            root.SetNamedValue(L"Launchers",launchers);
            root.SetNamedValue(L"BallSize",winrt::Windows::Data::Json::JsonValue::CreateNumberValue(74));
            auto importing=winrt::to_string(root.Stringify());
            auto epoch=recoveryServer.Epoch();
            check(recoveryServer.CommitNativeReplacement(frame.revision,importing,false,false)==ipc::SettingsStatus::Invalid&&changes==0,"replacement requires authorization");
            check(recoveryServer.CommitNativeReplacement(frame.revision,std::string_view("{}"),false,true)==ipc::SettingsStatus::Invalid&&changes==0,"incomplete import rejected");
            check(recoveryServer.CommitNativeReplacement(frame.revision,importing,false,true)==ipc::SettingsStatus::Ok&&recoveryServer.Epoch()==epoch+1&&changes==1,"native import backup and epoch");
            auto imported=recoveryStore.Snapshot();
            check(recoveryServer.CommitNativeReplacement(frame.revision,std::nullopt,false,true)==ipc::SettingsStatus::Stale,"stale replacement rejected");
            auto [fresh,freshRaw]=recoveryServer.ReadForEdit();
            check(recoveryServer.CommitNativeReplacement(fresh.revision,std::nullopt,true,true)==ipc::SettingsStatus::Ok&&recoveryServer.Epoch()==epoch+2&&changes==2,"reset keeping launchers");
            auto kept=app::NativeSettingsRoot(recoveryStore.Snapshot());
            check(kept.GetNamedNumber(L"BallSize")==58&&kept.GetNamedArray(L"Launchers").Stringify()==launchers.Stringify(),"reset preserves exact raw launcher entries");
            auto [next,nextRaw]=recoveryServer.ReadForEdit();
            check(recoveryServer.CommitNativeReplacement(next.revision,std::nullopt,false,true)==ipc::SettingsStatus::Ok&&recoveryServer.Epoch()==epoch+3&&changes==3,"complete reset");
            check(app::NativeSettingsRoot(recoveryStore.Snapshot()).GetNamedArray(L"Launchers").Size()==0,"reset clears launchers");
            unsigned backups=0;bool foundOriginal=false,foundImported=false;
            for(const auto& entry:std::filesystem::directory_iterator(folder))if(entry.path().filename().wstring().starts_with(L"settings.before-import-")){
                ++backups;auto raw=app::SettingsWriteStore(entry.path()).Snapshot();foundOriginal|=raw==defaultBytes;foundImported|=raw==imported;
            }
            check(backups==3&&foundOriginal&&foundImported,"every successful replacement backs up exact previous bytes");
            auto exportFile=folder/L"export.json";
            check(ui::ExportSettingsFile(exportFile,defaultBytes)&&!ui::ExportSettingsFile(exportFile,"{}"),"export create only");
            check(app::SettingsWriteStore(exportFile).Snapshot()==defaultBytes&&ui::ReadSettingsImport(exportFile).has_value(),"export roundtrip without changing original");
            check(!ui::ExportSettingsFile(file,"{}"),"cannot export over live settings");
            (void)freshRaw;(void)nextRaw;
        }
        {
            auto firstPath=std::filesystem::path(tempName);firstPath+=L".first";
            auto lockPath=firstPath;lockPath+=L".writer.lock";
            struct FirstCleanup{std::filesystem::path file,lock;~FirstCleanup(){DeleteFileW(file.c_str());DeleteFileW(lock.c_str());}} firstCleanup{firstPath,lockPath};
            app::SettingsWriteStore first(firstPath);
            {
                ipc::SettingsServer firstServer(firstPath,{},L".first."+std::to_wstring(GetCurrentProcessId()));
                check(first.Snapshot()=="{}","missing settings initialized under exclusive writer lock");
                check(first.Commit("{}",R"({"BallEnabled":true,"ControlCenterScale":1.5})")==WriteResult::Applied,"first defaults commit");
                check(first.InitializeMissing()&&first.Snapshot().find("ControlCenterScale")!=std::string::npos,"existing settings never reset");
            }
            {
                auto existing=first.Snapshot();
                ipc::SettingsServer existingServer(firstPath,{},L".existing."+std::to_wstring(GetCurrentProcessId()),{},true);
                check(first.Snapshot()==existing,"native initialization preserves existing bytes");
            }
            {std::ofstream empty(firstPath,std::ios::binary|std::ios::trunc);empty<<"  {}  ";}
            {
                ipc::SettingsServer nativeServer(firstPath,{},L".native."+std::to_wstring(GetCurrentProcessId()),{},true);
                auto fields=app::ReadNativeSettings(first.Snapshot());
                auto config=app::ReadMaterialConfig(firstPath);
                check(fields&&config.ball.size==58&&!config.multiTouch.enabled&&config.dial.tools.size()==4&&config.arkProfiles.size()==1,"native empty sentinel upgrade and parsed default parity");
            }
            {std::ofstream bad(firstPath,std::ios::binary|std::ios::trunc);bad<<"broken";}
            bool rejected=false;try{ipc::SettingsServer invalid(firstPath,{},L".invalid."+std::to_wstring(GetCurrentProcessId()),{},true);}catch(...){rejected=true;}
            std::ifstream bad(firstPath);std::string contents((std::istreambuf_iterator<char>(bad)),{});
            check(rejected&&contents=="broken","corrupt existing settings rejected and preserved");
        }
        {
            using namespace winrt::Windows::Data::Json;
            auto root=JsonObject::Parse(LR"({"TabletButtons":{"InputPath":"device","VolumeDevice":"volume","VolumeMode":"Power","Actions":{"0":{"Kind":3,"Keys":[17,67]},"12":{"Kind":1,"Command":"ControlCenter"},"14":{"Kind":1,"Enabled":false,"Command":"Desktop"}}},"PhysicalKeys":[{"Keys":[65536,65536],"Action":{"Kind":1,"Command":"Stage"}},{"Keys":[65536,175],"Action":{"Kind":1,"Command":"Desktop"}}]})");
            auto cfg=app::ParseMaterialConfig(root).tabletButtons;
            check(cfg.path==L"device"&&cfg.volumeDevice==L"volume"&&cfg.mode==input::TabletVolumeMode::Power&&cfg.HasActions(),"tablet persisted config");
            check(cfg.actions[0].custom.keys==std::vector<WORD>{VK_CONTROL,'C'}&&cfg.actions[12].command==L"ControlCenter"&&!cfg.actions[14].enabled,"tablet action slots and disabled action");
            check(cfg.actions[1].command==L"Stage","tablet legacy power binding migration");
            root.SetNamedValue(L"TabletBindingsMigrated",JsonValue::CreateBooleanValue(true));
            cfg=app::ParseMaterialConfig(root).tabletButtons;
            check(!input::PhysicalActionBound(cfg.actions[1]),"tablet migrated marker prevents resurrecting deleted binding");
        }
        auto c=app::ReadMaterialConfig(argv[1]);
        using namespace input;
        check(c.global==app::MaterialKind::LiquidGlass && c.For(L"ControlCenter")==app::MaterialKind::FrostedGlass,"legacy material ordinals");
        check(c.controlCenterScale==3 && !c.showBottomIndicator,"scale clamp and explicit indicator hide");
        check(c.ball.enabled && c.ball.mouse && c.ball.size==128 && c.ball.holdMs==100 &&
            c.ball.position && c.ball.position->x==-100 && c.ball.position->y==200 &&
            c.ball.cancelOutside && c.ball.cancelRadius==6,"legacy ball geometry and settings");
        check(c.ball.actions[0].custom.keys==std::vector<WORD>{VK_CONTROL,'C'} &&
            !c.ball.actions[1].enabled && c.ball.actions[12].command==L"Wheel","legacy ball actions and missing defaults");
        check(c.ball.idleOpacity==.3 && c.ball.idleMs==3000 && !c.ball.shakeToClose,"ball idle and shake settings");
        check(c.ballApps.size()==1 && c.ballApps[0].actions[0].command==L"Desktop" &&
            c.ballApps[0].actions[12].command==L"Wheel","ball profile configuration");
        check(c.arkProfiles.size()==2 && c.arkProfiles[0].enabled && !c.arkProfiles[0].follow &&
            c.arkProfiles[0].size==128 && c.arkProfiles[0].bubbles.size()==1 && c.arkProfiles[0].bubbles[0].pinned &&
            c.arkProfiles[0].bubbles[0].fixed && c.arkProfiles[0].bubbles[0].fixed->x==80 && c.arkProfiles[0].bubbles[0].keyBinding &&
            c.arkProfiles[1].target==L"C:\\Apps\\Editor.exe" && c.arkProfiles[1].bubbles.size()==6,"ark options, fixed bubble and profile parsing");
        check(c.mouseSticks[0].enabled && c.mouseSticks[1].enabled && c.mouseSticks[0].tap.custom.keys==std::vector<WORD>{0x201} && c.mouseSticks[1].tap.custom.keys==std::vector<WORD>{0x202},"legacy touchpad joystick migration");
        check(c.dial.size==320 && c.dial.sensitivity==4 && !c.dial.mouse && c.dial.tools.size()==1 &&
            c.dial.tools[0].preset==DialPreset::Scroll && c.dial.tools[0].cw.enabled && !c.dial.tools[0].ccw.enabled &&
            c.dial.tools[0].tap.custom.keys==std::vector<WORD>{65} && c.dialApps.size()==1 && c.dialApps[0].options.size==100,"legacy dial migration and profiles");
        check(c.gamepad.enabled && !c.gamepad.slide && c.gamepad.active==1 && c.gamepad.layouts.size()==2 &&
            c.gamepad.layouts[0].shields[0].width==100 && c.gamepad.layouts[1].controls.size()==1 &&
            c.gamepad.layouts[1].controls[0].shape==GamepadShape::DPad &&
            c.gamepad.layouts[1].controls[0].directions[0].custom.keys==std::vector<WORD>{87} &&
            !c.gamepad.layouts[1].controls[0].directions[1].enabled,"gamepad legacy active controls and shield");
        check(c.xboxBindings.size()==1 && c.xboxBindings[0].mask==0x10000 && c.xboxBindings[0].holdMs==200 &&
            c.xboxBindings[0].trigger==XboxTrigger::LongPress && c.xboxBindings[0].cancelOnRelease &&
            c.xboxBindings[0].confirmWithA==false,"xbox binding config");
    check(c.physicalBindings.size()==1&&c.physicalBindings[0].keys==std::vector<WORD>{VK_CONTROL,65}&&c.penBindings.size()==1&&c.penBindings[0].gesture==touchtoys::input::PenGesture::LongPress&&c.penBindings[0].confirmWithA==true,"physical and pen configuration");
        check(c.touchpad.enabled && c.touchpad.width==900 && c.touchpad.height==140 && c.touchpad.placement==PadPlacement::Left &&
            c.touchpad.position && c.touchpad.position->x==-150 && c.touchpad.holdMs==200 &&
            !PadConfig::Bound(&c.touchpad.middle[size_t(PadGesture::Tap)]) &&
            !PadConfig::Bound(c.touchpad.Find(2,PadGesture::PinchOut)) &&
            PadConfig::Bound(c.touchpad.Find(2,PadGesture::PinchIn)) &&
            c.touchpad.Find(3,PadGesture::Up)->command==L"Overview","legacy virtual pad settings and binding defaults");
        check(c.multiTouch.enabled && !c.multiTouch.holdOnRelease && c.multiTouch.spacing==40 &&
            c.multiTouch.holdMs==3000 && c.multiTouch.strictness==90,"legacy multi settings");
        check(c.edgeBindings.For(0)==EdgeAction::Stage && c.edgeBindings.For(1)==EdgeAction::ControlCenter &&
            c.edgeBindings.For(2)==EdgeAction::Overview && c.edgeBindings.For(3)==EdgeAction::None,"old gesture schema master migration");
        check(c.indicatorBindings.For(IndicatorAction::Left)==IndicatorCommand::Custom &&
            c.indicatorBindings.custom[0].keys==std::vector<WORD>{VK_CONTROL,0x205},"mixed shortcut");
        check(c.indicatorBindings.For(IndicatorAction::Tap)==IndicatorCommand::None &&
            c.indicatorBindings.For(IndicatorAction::Up)==IndicatorCommand::Overview,"explicit disable and missing defaults");
        check(c.multiTouch.bindings.size()==3 && c.multiTouch.Find(2,MultiGesture::Tap) &&
            !c.multiTouch.Find(1,MultiGesture::Tap),"deduplicate invalid gestures");
        auto brightness=c.multiTouch.Find(1,MultiGesture::Hold);
        check(brightness && brightness->action.custom.keys==std::vector<WORD>{0x100},"legacy brightness shortcut");
        auto b=c.multiTouch.Find(2,MultiGesture::Custom);
        check(b && b->shape.paths.size()==2 && b->shape.points.size()==2 &&
            b->action.custom.kind==CustomKind::Launch,"custom gesture legacy paths and launch");
        check(c.gestureApps.size()==1 && c.gestureApps[0].target==L"C:\\Apps\\Editor.exe" &&
            SelectedMulti(c.multiTouch,c.gestureApps,0).enabled,"application override master");
        check(c.topEdges.left==5 && c.topEdges.right==50 && c.topEdges.opacity[4]==0 && c.topEdges.opacity[1]==1,"top settings clamp");
    } catch(const std::exception& e) {std::printf("Exception: %s\n",e.what());++failures;}
      catch(...) {std::printf("Config parse failed\n");++failures;}
    std::printf("ConfigReader failures: %d\n",failures);return failures?1:0;
}
