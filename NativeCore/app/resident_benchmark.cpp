#include "render_loop.h"
#include "shutdown_evidence.h"
#include "panel_shutdown_gate.h"
#include "async_drain.h"
#include "on_demand_work.h"
#include "tablet_job_thread.h"
#include "modal_lifecycle_wake.h"
#include "modal_cancellation.h"
#include "supervised_drain.h"
#include <thread>
#include <ctxtcall.h>
#include "../input/relay_heartbeat_clock.h"
#include "../input/action_worker.h"
#include "../input/relay_admission.h"
#include "../input/overlapped_read_guard.h"
#include "relay_timer_set.h"
#include "../input/input_owner.h"
#include "../input/tablet_volume_signals.h"
#include "../input/tablet_lease_status.h"
#include <psapi.h>
#include <tlhelp32.h>
#include <cstdio>
#include <charconv>
#include <string_view>
namespace {
struct ApartmentCompletion{
    touchtoys::app::AsyncDrain::Ticket ticket;
    DWORD thread{};
    std::atomic_bool returned{};
    static HRESULT __stdcall Complete(ComCallData* data)noexcept{
        auto& self=*static_cast<ApartmentCompletion*>(data->pUserDefined);
        self.returned.store(GetCurrentThreadId()==self.thread,std::memory_order_release);
        self.ticket.Complete();return S_OK;
    }
};
struct Sample {
    uint64_t cpu100ns{},privateBytes{},workingBytes{};
    DWORD handles{},threads{},gdi{},user{};
};
uint64_t FileTicks(FILETIME f)noexcept{return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;}
Sample ReadSample(){
    Sample s;FILETIME created{},exited{},kernel{},user{};
    auto process=GetCurrentProcess();
    if(!GetProcessTimes(process,&created,&exited,&kernel,&user))winrt::throw_last_error();
    s.cpu100ns=FileTicks(kernel)+FileTicks(user);
    PROCESS_MEMORY_COUNTERS_EX mem{};mem.cb=sizeof(mem);
    if(!GetProcessMemoryInfo(process,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),sizeof(mem))||
        !GetProcessHandleCount(process,&s.handles))winrt::throw_last_error();
    s.privateBytes=mem.PrivateUsage;s.workingBytes=mem.WorkingSetSize;
    s.gdi=GetGuiResources(process,GR_GDIOBJECTS);s.user=GetGuiResources(process,GR_USEROBJECTS);
    auto raw=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(raw==INVALID_HANDLE_VALUE)winrt::throw_last_error();
    winrt::handle snapshot{raw};THREADENTRY32 t{};t.dwSize=sizeof(t);
    if(!Thread32First(raw,&t))winrt::throw_last_error();
    do{if(t.th32OwnerProcessID==GetCurrentProcessId())++s.threads;t.dwSize=sizeof(t);}while(Thread32Next(raw,&t));
    if(GetLastError()!=ERROR_NO_MORE_FILES||!s.threads)throw std::runtime_error("thread enumeration failed");
    return s;
}
bool ResourceCycle(){
    using namespace touchtoys::app;
    using namespace touchtoys::input;
    // Real OS resources, private test events and an invisible message-only
    // window. No input registration, device calls, settings or rendering.
    struct Window{
        HWND h=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        ~Window(){if(h)DestroyWindow(h);}
        bool Close(){if(!h||!DestroyWindow(h))return false;h=nullptr;return true;}
    } window;
    if(!window.h)return false;
    winrt::handle owner{CreateEventW(nullptr,TRUE,FALSE,nullptr)},stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    if(!owner||!stop)return false;
    ModalLifecycleWake modal;
    if(!modal.Start(window.h,owner.get(),stop.get()))return false;
    RelayTimerSet timers;
    const bool armed=timers.Arm(window.h,402,10000)&&timers.Arm(window.h,408,10000);
    const bool timerStopped=timers.StopAll();
    if(!armed||!timerStopped)return false;
    CenterControlTimerSet center;TaskbarRestoreTimerSet taskbar;
    if(!center.Arm(window.h,409,10000)||!taskbar.Arm(window.h,401,10000))return false;
    const auto oldCenter=center.Id(409),oldTaskbar=taskbar.Id(401);
    if(!center.Stop(409)||!taskbar.Stop(401)||!center.Arm(window.h,409,10000)||!taskbar.Arm(window.h,401,10000))return false;
    if(!center.WasOurId(oldCenter)||center.Resolve(window.h,oldCenter)||!taskbar.WasOurId(oldTaskbar)||taskbar.Resolve(window.h,oldTaskbar)||
        center.Resolve(window.h,center.Id(409))!=409||taskbar.Resolve(window.h,taskbar.Id(401))!=401||center.WasOurId(taskbar.Id(401))||taskbar.WasOurId(center.Id(409)))return false;
    if(!center.StopAll()||!taskbar.StopAll())return false;
    RelayHeartbeatClock clock;
    if(!clock.Start(250))return false;
    clock.Stop();
    if(!clock.StopConfirmed())return false;
    WaitableJobThread job;
    // Capture no borrowed handles; even failed reap is safe to report.
    if(!job.Start([]()noexcept{})||!job.Reap(3000))return false;
    AsyncDrain drain;
    if(!SubmitOnDemandWork(drain,[]()noexcept{}))return false;
    if(WaitForSupervisedDrain(drain,owner.get(),3000)!=SupervisedDrainResult::Drained)return false;
    RenderLoop loop;
    const auto& graphics=loop.Host().BeginTerminalCapture(0);
    (void)graphics;
    if(!loop.Host().TerminalQuiescent())return false;
    TabletVolumeSignals signals;TabletLeaseStatusEvents status;
    if(!signals.Open()||!status.Open(signals.Token(),true))return false;
    if(!status.Set(TabletLeaseStatus::Restored)||!status.Restored())return false;
    if(!status.Close()||!signals.Close())return false;
    // Deliberately never acquire the production input-owner name.
    const auto name=L"Local\\TouchToys.Test.ResourceCycle."+std::to_wstring(GetCurrentProcessId());
    InputOwner lease,other;
    if(!lease.Acquire(name.c_str())||other.Acquire(name.c_str()))return false;
    lease.Release();
    if(!lease.Released()||!other.Acquire(name.c_str()))return false;
    other.Release();
    modal.Stop();
    return other.Released()&&modal.Confirmed()&&window.Close();
}
void PrintCycleSample(unsigned completed,const Sample& s){
    std::printf("RESOURCE_CYCLE completed=%u privateBytes=%llu workingBytes=%llu handles=%lu threads=%lu gdi=%lu user=%lu\n",
        completed,static_cast<unsigned long long>(s.privateBytes),static_cast<unsigned long long>(s.workingBytes),
        s.handles,s.threads,s.gdi,s.user);
}
int ResourceCycles(unsigned cycles){
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
    for(unsigned i=0;i<32;++i)if(!ResourceCycle())return 5;
    const auto before=ReadSample();
    PrintCycleSample(0,before);
    const auto start=GetTickCount64();
    for(unsigned i=1;i<=cycles;++i){
        if(!ResourceCycle()){std::printf("RESOURCE_CYCLE_FAILED index=%u\n",i);return 5;}
        if(i%32==0||i==cycles)PrintCycleSample(i,ReadSample());
    }
    const auto after=ReadSample();
    // Allow OS pool caching, but never accept an accumulating USER/GDI object
    // leak or one handle per cycle. Report memory, not a fixed heap limit.
    const bool bounded=after.handles<=before.handles+8&&after.gdi<=before.gdi&&after.user<=before.user;
    std::printf("RESOURCE_CYCLE_RESULT cycles=%u elapsedMs=%llu bounded=%d\n",cycles,
        static_cast<unsigned long long>(GetTickCount64()-start),int(bounded));
    return bounded?0:5;
}
}
int main(int argc,char** argv){
    // Separate executable: never creates production Panel, user settings,
    // resident mutex, hooks, input capture, visible overlays or GPU capture.
    if(argc==2&&std::string_view(argv[1])=="lifecycle"){
        using namespace touchtoys::app;
        try{
            {
                winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!release)return 5;
                std::thread blocked([h=release.get()]{WaitForSingleObject(h,3000);});
                const bool retained=!touchtoys::input::JoinWithin(blocked,20)&&blocked.joinable();
                SetEvent(release.get());
                const bool joined=touchtoys::input::JoinWithin(blocked,3000);
                if(blocked.joinable())blocked.join();
                if(!retained||!joined||blocked.joinable())return 5;
                touchtoys::input::ActionWorker idleWorker;
                if(!idleWorker.Start(std::make_shared<const std::atomic_bool>(true),{})||!idleWorker.StopWithin(3000)||!idleWorker.StopConfirmed())return 5;
            }
            {
                std::atomic_bool revoked{};
                winrt::handle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!stop)return 5;
                touchtoys::input::RelayAdmission admission{&revoked,stop.get()};
                if(!admission.Open()||!SetEvent(stop.get())||admission.Open()||!ResetEvent(stop.get()))return 5;
                revoked=true;if(admission.Open())return 5;
                revoked=false;HANDLE restricted{};
                if(!DuplicateHandle(GetCurrentProcess(),stop.get(),GetCurrentProcess(),&restricted,EVENT_MODIFY_STATE,FALSE,0))return 5;
                winrt::handle restrictedStop{restricted};
                if(touchtoys::input::RelayAdmission{&revoked,restrictedStop.get()}.Open())return 5;
                winrt::handle ownerSignal{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!ownerSignal)return 5;
                touchtoys::input::SupervisorAdmission supervisor{ownerSignal.get(),stop.get()};
                if(!supervisor.Open()||!SetEvent(ownerSignal.get())||supervisor.Open()||!ResetEvent(ownerSignal.get()))return 5;
                if(!SetEvent(stop.get())||supervisor.Open()||!ResetEvent(stop.get()))return 5;
                if(touchtoys::input::SupervisorAdmission{ownerSignal.get(),nullptr}.Open())return 5;
                if(touchtoys::input::SupervisorAdmission{ownerSignal.get(),restrictedStop.get()}.Open())return 5;
                // Release on an unused logical owner never sends real input.
                touchtoys::input::ActionWorker supervisedWorker;
                if(!supervisedWorker.Start(std::make_shared<const std::atomic_bool>(true),{},true,supervisor))return 5;
                if(!SetEvent(ownerSignal.get()))return 5;
                if(supervisedWorker.Release(1)||!supervisedWorker.StopWithin(3000)||!supervisedWorker.StopConfirmed())return 5;
            }
            {
                // An isolated local named pipe exercises real pending overlapped I/O,
                // without registering or opening any hardware input device.
                const auto path=LR"(\\.\pipe\TouchToys.HidReadGuard.)"+std::to_wstring(GetCurrentProcessId());
                winrt::handle server{CreateNamedPipeW(path.c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_OVERLAPPED,
                    PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT,1,64,64,0,nullptr)};
                if(!server||server.get()==INVALID_HANDLE_VALUE){if(server.get()==INVALID_HANDLE_VALUE)server.detach();return 5;}
                winrt::handle client{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr)};
                if(!client||client.get()==INVALID_HANDLE_VALUE){if(client.get()==INVALID_HANDLE_VALUE)client.detach();return 5;}
                winrt::handle event{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!event)return 5;
                OVERLAPPED ov{};ov.hEvent=event.get();
                std::array<char,16> buffer{};DWORD bytes{};
                std::atomic_bool fault{};
                {
                    touchtoys::input::OverlappedReadGuard guard(server.get(),ov,fault);
                    if(ReadFile(server.get(),buffer.data(),DWORD(buffer.size()),&bytes,&ov)||GetLastError()!=ERROR_IO_PENDING)return 5;
                    guard.Pending();
                }
                if(fault||!HasOverlappedIoCompleted(&ov)||GetOverlappedResult(server.get(),&ov,&bytes,FALSE)||
                    GetLastError()!=ERROR_OPERATION_ABORTED)return 5;
            }
            PanelShutdownGate gate;
            if(!gate.Open()||!gate.Allows(WM_COMMAND)||!gate.Begin()||gate.Begin()||
               gate.Allows(WM_COMMAND)||gate.Allows(WM_COPYDATA)||gate.Allows(WM_APP+77)||
               !gate.Allows(WM_DESTROY)||!gate.Allows(WM_NCDESTROY)||
               !gate.EnterDestroy()||gate.EnterDestroy())return 5;
            gate.Finish();if(gate.Open()||gate.EnterDestroy()||gate.Begin()||!gate.Finished())return 5;
            {
                // Actual owner-thread HWND destruction and idempotent absent proof.
                HWND window=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!window||!DestroyTerminalWindow(window)||IsWindow(window)||!DestroyTerminalWindow(window))return 5;
            }
            PanelShutdownGate modal;
            {
                PanelShutdownGate::Operation outer(modal);
                if(!outer||modal.OperationsDrained())return 5;
                {
                    PanelShutdownGate::Operation nested(modal);
                    if(!nested||!modal.Begin()||outer||nested)return 5;
                    PanelShutdownGate::Operation rejected(modal);
                    if(rejected||modal.OperationsDrained())return 5;
                    modal.QuitWhenDrained();MSG quit{};
                    if(PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE))return 5;
                }
                MSG quit{};if(modal.OperationsDrained()||outer||PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE))return 5;
            }
            MSG quit{};if(!modal.OperationsDrained()||modal.Open()||!PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)||quit.message!=WM_QUIT)return 5;
            AsyncCoverage coverage;
            if(!coverage.NeverAttempted())return 5;
            coverage.Attempt(AsyncProducer::Center);coverage.Attempt(AsyncProducer::Relay);
            coverage.Attempt(AsyncProducer::TabletJob);coverage.Attempt(AsyncProducer::Center);
            if(coverage.NeverAttempted()||coverage.attempted!=7)return 5;
            if(coverage.Clean()||coverage.Unknown()!=7||coverage.Unaudited()!=3)return 5;
            coverage.Record(AsyncProducer::Center,true);
            coverage.Record(AsyncProducer::Relay,true);
            coverage.Record(AsyncProducer::TabletJob,true);
            if(!coverage.RuntimeClean()||coverage.Clean()||coverage.Unknown()||coverage.Unaudited()!=3)return 5;
            coverage.Attempt(AsyncProducer::Center);
            if(coverage.RuntimeClean()||coverage.Unknown()!=1)return 5;
            coverage.Record(AsyncProducer::Center,false);
            coverage.Attempt(AsyncProducer::Center);coverage.Record(AsyncProducer::Center,true);
            if(coverage.RuntimeClean()||coverage.failed!=1||coverage.Unknown())return 5;
            AsyncCoverage tabletOnly;tabletOnly.Attempt(AsyncProducer::TabletJob);
            if(tabletOnly.Clean())return 5;
            tabletOnly.Record(AsyncProducer::TabletJob,true);
            tabletOnly.Record(AsyncProducer::Center,true);
            if(!tabletOnly.Clean()||tabletOnly.confirmed!=4)return 5;
            AsyncCoverage stageOnly;stageOnly.Attempt(AsyncProducer::StageSnapshot);stageOnly.Record(AsyncProducer::StageSnapshot,true);
            if(stageOnly.NeverAttempted()||stageOnly.Clean()||!stageOnly.RuntimeClean()||stageOnly.Unaudited()!=8)return 5;
            {
                TabletJobThread worker;
                winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!release||!worker.Start([h=release.get()]() noexcept{WaitForSingleObject(h,3000);}))return 5;
                if(worker.Reap()||worker.Start([]() noexcept{})){SetEvent(release.get());worker.Reap(3000);return 5;}
                SetEvent(release.get());
                if(!worker.Reap(3000)||!worker.Reap()||!worker.Start([]() noexcept{})||!worker.Reap(3000))return 5;
            }
            {
                WaitableJobThread brightness,icons;
                winrt::handle done{CreateEventW(nullptr,TRUE,FALSE,nullptr)},release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!done||!release)return 5;
                const auto signal=done.get(),allow=release.get();
                bool ok=brightness.Start([signal,allow]() noexcept{SetEvent(signal);WaitForSingleObject(allow,3000);});
                if(ok)ok=WaitForSingleObject(signal,3000)==WAIT_OBJECT_0&&!brightness.Reap()&&!brightness.Start([]() noexcept{});
                if(ok)ok=icons.Start([]() noexcept{})&&icons.Reap(3000)&&!brightness.Reap();
                SetEvent(allow);
                if(!brightness.Reap(3000)||!ok)return 5;
            }
            {
                AsyncDrain drain;
                winrt::handle entered{CreateEventW(nullptr,TRUE,FALSE,nullptr)},release{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
                if(!entered||!release)return 5;
                if(!SubmitOnDemandWork(drain,[a=entered.get(),b=release.get()]()noexcept{
                    SetEvent(a);WaitForSingleObject(b,3000);
                }))return 5;
                bool ok=WaitForSingleObject(entered.get(),3000)==WAIT_OBJECT_0;
                drain.Close(3000);
                ok=ok&&drain.Status()==DrainStatus::Pending&&!SubmitOnDemandWork(drain,[]()noexcept{});
                SetEvent(release.get());
                if(WaitForSingleObject(drain.Event(),3000)!=WAIT_OBJECT_0||!ok||drain.Status()!=DrainStatus::Drained)return 5;
            }
            {
                AsyncDrain drain;
                winrt::handle frame{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
                if(!frame)return 5;
                auto captureWake=std::make_shared<atrium::CaptureWake>(frame.get());
                {
                    auto callback=TrackedCallback(drain,[captureWake](){captureWake->Signal();});
                    callback();
                    if(WaitForSingleObject(frame.get(),0)!=WAIT_OBJECT_0)return 5;
                    captureWake->Disconnect();
                    callback();
                    if(WaitForSingleObject(frame.get(),0)!=WAIT_TIMEOUT)return 5;
                    frame.close();
                    callback();
                    drain.Close(3000);
                    if(drain.Status()!=DrainStatus::Pending)return 5;
                }
                if(drain.Status()!=DrainStatus::Drained)return 5;
                // A real wait-only handle lacks EVENT_MODIFY_STATE.
                winrt::handle original{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
                HANDLE waitOnly{};
                if(!original||!DuplicateHandle(GetCurrentProcess(),original.get(),GetCurrentProcess(),&waitOnly,SYNCHRONIZE,FALSE,0))return 5;
                winrt::handle restricted{waitOnly};
                atrium::CaptureWake failedWake(restricted.get());failedWake.Signal();
                if(failedWake.Disconnect()||failedWake.Disconnect())return 5;
            }
            StageStopEvidence stage;
            for(uint32_t bit=1;bit<=StageStopEvidence::Required;bit<<=1){
                StageStopEvidence partial;
                for(uint32_t item=1;item<=StageStopEvidence::Required;item<<=1)if(item!=bit)partial.Record(static_cast<StageStopPart>(item),true);
                if(partial.Clean()||partial.Unknown()!=bit)return 5;
                partial.Record(static_cast<StageStopPart>(bit),false);partial.Record(static_cast<StageStopPart>(bit),true);
                if(partial.Clean()||partial.failed!=bit||partial.Unknown())return 5;
                stage.Record(static_cast<StageStopPart>(bit),true);
            }
            if(!stage.Clean())return 5;
            RelayStopEvidence relay;
            for(uint32_t bit=1;bit<=RelayStopEvidence::Required;bit<<=1){
                RelayStopEvidence partial;
                for(uint32_t item=1;item<=RelayStopEvidence::Required;item<<=1)if(item!=bit)partial.Record(static_cast<RelayStopPart>(item),true);
                if(partial.Clean()||partial.Unknown()!=bit)return 5;
                partial.Record(static_cast<RelayStopPart>(bit),false);partial.Record(static_cast<RelayStopPart>(bit),true);
                if(partial.Clean()||partial.failed!=bit||partial.Unknown())return 5;
                relay.Record(static_cast<RelayStopPart>(bit),true);
            }
            if(!relay.Clean())return 5;
            CenterStopEvidence center;
            if(center.Clean()||center.Unknown()!=CenterStopEvidence::Required)return 5;
            for(uint32_t bit=1;bit<=CenterStopEvidence::Required;bit<<=1){
                CenterStopEvidence partial;
                for(uint32_t item=1;item<=CenterStopEvidence::Required;item<<=1)
                    if(item!=bit)partial.Record(static_cast<CenterStopPart>(item),true);
                if(partial.Clean()||partial.Unknown()!=bit)return 5;
                partial.Record(static_cast<CenterStopPart>(bit),false);
                partial.Record(static_cast<CenterStopPart>(bit),true);
                if(partial.Clean()||partial.failed!=bit||partial.Unknown())return 5;
                center.Record(static_cast<CenterStopPart>(bit),true);
            }
            if(!center.Clean())return 5;
            ShutdownEvidence evidence;
            if(evidence.Clean()||evidence.Unknown()!=255)return 5;
            for(auto p:{ShutdownPart::Relay,ShutdownPart::Actions,ShutdownPart::Taskbar,ShutdownPart::ParkedWindows,
                        ShutdownPart::TabletLease,ShutdownPart::Settings,ShutdownPart::AsyncWork,ShutdownPart::Graphics})evidence.Record(p,true);
            if(!evidence.Clean())return 5;
            evidence.Begin(ShutdownPart::Relay);
            if(evidence.Clean()||evidence.Unknown()!=1)return 5;
            evidence.Record(ShutdownPart::Relay,true);
            evidence.Record(ShutdownPart::Settings,false);evidence.Record(ShutdownPart::Settings,true);
            if(evidence.Clean()||!evidence.failed||evidence.Unknown())return 5;
            ShutdownEvidence neverAcquired;
            neverAcquired.Record(ShutdownPart::Relay,true);
            neverAcquired.Record(ShutdownPart::Actions,true);
            if(neverAcquired.Clean()||neverAcquired.Unknown()!=252)return 5;
            neverAcquired.Begin(ShutdownPart::Relay);
            neverAcquired.Record(ShutdownPart::Relay,false);
            neverAcquired.Begin(ShutdownPart::Relay);
            neverAcquired.Record(ShutdownPart::Relay,true);
            if(neverAcquired.confirmed!=2||neverAcquired.failed!=1)return 5;
            winrt::init_apartment(winrt::apartment_type::single_threaded);
            RenderLoop loop;
            if(!loop.Host().Quiescent()||loop.Host().TerminalQuiescent())return 5; {RenderLoop sealed;auto& graphics=sealed.Host().BeginTerminalCapture(0);if(graphics.Status()!=DrainStatus::Drained||!sealed.Host().TerminalQuiescent()||!sealed.ReleaseTerminalWake(graphics)||graphics.Event()||!sealed.ReleaseTerminalWake(graphics))return 5;sealed.Wake();if(sealed.Run({},nullptr,[]{})!=1)return 5;}
            {
                AsyncDrain terminal;auto ticket=terminal.Admit();
                if(!ticket||terminal.ReleaseEvent())return 5;
                terminal.Close(3000);if(terminal.ReleaseEvent())return 5;
                ticket.Complete();if(!terminal.ReleaseEvent()||terminal.Event()||terminal.Status()!=DrainStatus::Drained||!terminal.ReleaseEvent())return 5;
                terminal.Close(0);if(terminal.Status()!=DrainStatus::Drained||terminal.Admit())return 5;
            }
            if(!IsDebuggerPresent()){
                AsyncDrain terminal;terminal.Close(0);const auto handle=terminal.Event();
                if(!handle||terminal.Status()!=DrainStatus::Drained||
                   !SetHandleInformation(handle,HANDLE_FLAG_PROTECT_FROM_CLOSE,HANDLE_FLAG_PROTECT_FROM_CLOSE))return 5;
                const bool rejected=!terminal.ReleaseEvent()&&terminal.Status()==DrainStatus::Failed;
                if(!SetHandleInformation(handle,HANDLE_FLAG_PROTECT_FROM_CLOSE,0))return 5;
                // Unprotect only this fixture so its destructor can close it.
                // The real close failure must remain sticky after the handle is valid again.
                if(!rejected||terminal.ReleaseEvent()||terminal.Status()!=DrainStatus::Failed)return 5;
            }
            winrt::handle owner{CreateEventW(nullptr,TRUE,FALSE,nullptr)},stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)},reload{CreateEventW(nullptr,TRUE,TRUE,nullptr)};
            if(!owner||!stop||!reload)return 5;
            {
                // Invisible isolated message-only window: no production modal UI.
                const auto target=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!target)return 5;
                ModalLifecycleWake bridge;
                bool ok=bridge.Start(target,owner.get(),stop.get())&&!bridge.Signaled();
                if(ok){
                    SetEvent(stop.get());
                    const auto deadline=GetTickCount64()+3000;
                    MSG msg{};bool received=false;
                    while(GetTickCount64()<deadline&&!received){
                        const auto now=GetTickCount64();
                        if(now>=deadline)break;
                        if(MsgWaitForMultipleObjectsEx(0,nullptr,DWORD(deadline-now),QS_POSTMESSAGE,MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0)break;
                        received=PeekMessageW(&msg,target,ModalLifecycleWake::Message,ModalLifecycleWake::Message,PM_REMOVE)!=FALSE;
                    }
                    ok=received&&bridge.Signaled();
                }
                bridge.Stop();ResetEvent(stop.get());DestroyWindow(target);
                if(!ok||bridge.Signaled()||!bridge.Confirmed())return 5;
            }
            {
                unsigned outerCalls=0,innerCalls=0;
                auto cancel=[](void* raw)noexcept->HRESULT{++*static_cast<unsigned*>(raw);return S_OK;};
                ModalCancellationSession session(nullptr,owner.get(),stop.get());
                if(ModalCancellationSession::Cancelled()||ModalCancellationSession::CancelCurrent())return 5;
                {
                    ModalCancellationSession::Scope outer(cancel,&outerCalls);
                    {
                        ModalCancellationSession::Scope inner(cancel,&innerCalls);
                        SetEvent(stop.get());
                        if(!ModalCancellationSession::CancelCurrent()||!ModalCancellationSession::CancelCurrent()||innerCalls!=1||outerCalls)return 5;
                    }
                    if(!ModalCancellationSession::CancelCurrent()||outerCalls!=1)return 5;
                }
                if(!session.Confirmed()||ModalCancellationSession::CancelCurrent())return 5;
                {
                    ModalCancellationSession::Scope failed([](void*)noexcept->HRESULT{return E_FAIL;},nullptr);
                    if(!ModalCancellationSession::CancelCurrent())return 5;
                }
                if(session.Confirmed())return 5;
                ResetEvent(stop.get());
            }
            unsigned reloads=0,calls=0;
            auto wake=[&](LifecycleWake reason){++calls;return reason==LifecycleWake::OwnerExited?9:7;};
            SetEvent(stop.get());SetEvent(owner.get());
            if(loop.Run({},reload.get(),[&]{++reloads;},{owner.get(),stop.get(),wake})!=9||calls!=1||reloads)return 5;
            ResetEvent(owner.get());
            if(loop.Run({},reload.get(),[&]{++reloads;},{owner.get(),stop.get(),wake})!=7||calls!=2||reloads)return 5;
            if(loop.Run({},reload.get(),[&]{++reloads;},{stop.get(),stop.get(),wake})!=1)return 5;
            {
                AsyncDrain drain;
                auto a=drain.Admit(),b=drain.Admit();
                if(!a||!b||drain.Status()!=DrainStatus::Open)return 5;
                drain.Close(5000);
                if(drain.Admit()||drain.Status()!=DrainStatus::Pending||
                    WaitForSingleObject(drain.Event(),0)!=WAIT_TIMEOUT)return 5;
                a.Complete();a.Complete();
                std::thread worker([ticket=std::move(b)]()mutable{ticket.Complete();});
                auto wait=WaitForSingleObject(drain.Event(),3000);worker.join();
                if(wait!=WAIT_OBJECT_0||drain.Status()!=DrainStatus::Drained)return 5;
            }
            {
                AsyncDrain drain;auto a=drain.Admit();drain.Close(0);
                if(drain.Status()!=DrainStatus::TimedOut)return 5;
                a.Complete();if(drain.Status()!=DrainStatus::TimedOut)return 5;
            }
            {
                // Completion itself must detect deadline expiry even if the
                // owner has not yet processed the one-shot timeout event.
                AsyncDrain drain;auto a=drain.Admit();drain.Close(1);
                Sleep(32);a.Complete();
                if(drain.Status()!=DrainStatus::TimedOut)return 5;
            }
            {
                AsyncDrain drain;{auto abandoned=drain.Admit();if(!abandoned)return 5;}
                drain.Close(10);if(drain.Status()!=DrainStatus::Failed||drain.Admit())return 5;
            }
            ResetEvent(owner.get());
            {
                AsyncDrain drain;
                auto completion=std::make_shared<ApartmentCompletion>();
                completion->ticket=drain.Admit();if(!completion->ticket)return 5;
                completion->thread=GetCurrentThreadId();
                winrt::com_ptr<IContextCallback> context;
                winrt::check_hresult(CoGetObjectContext(IID_PPV_ARGS(context.put())));
                // Explicit MTA initialization on the producer. ContextCallback
                // marshals completion onto the original STA during CoWait.
                std::thread worker([completion,context]{
                    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
                    if(SUCCEEDED(hr)){
                        ComCallData call{};call.pUserDefined=completion.get();
                        hr=context->ContextCallback(ApartmentCompletion::Complete,&call,IID_ICallbackWithNoReentrancyToApplicationSTA,5,nullptr);
                        CoUninitialize();
                    }
                    if(FAILED(hr))std::fprintf(stderr,"STA context callback HRESULT 0x%08X\n",unsigned(hr));
                });
                auto result=WaitForSupervisedDrain(drain,owner.get(),3000);
                if(result!=SupervisedDrainResult::Drained||!completion->returned.load(std::memory_order_acquire)||drain.Admit()){
                    // Never join a producer blocked on a failed STA dispatch.
                    worker.detach();std::fprintf(stderr,"STA drain result %u\n",unsigned(result));return 5;
                }
                worker.join();
            }
            {
                AsyncDrain drain;auto ticket=drain.Admit();
                if(WaitForSupervisedDrain(drain,owner.get(),35)!=SupervisedDrainResult::TimedOut)return 5;
                ticket.Complete();if(drain.Status()!=DrainStatus::TimedOut)return 5;
            }
            {
                AsyncDrain drain;auto ticket=drain.Admit();
                std::thread worker([h=owner.get()]{Sleep(20);SetEvent(h);});
                const auto result=WaitForSupervisedDrain(drain,owner.get(),3000);
                worker.join();ticket.Complete();
                if(result!=SupervisedDrainResult::OwnerExited)return 5;
            }
            {
                AsyncDrain drain;auto ticket=drain.Admit();ticket.Complete();
                if(WaitForSupervisedDrain(drain,owner.get(),3000)!=SupervisedDrainResult::OwnerExited)return 5;
            }
            ResetEvent(owner.get());
            {
                AsyncDrain drain;{auto abandoned=drain.Admit();if(!abandoned)return 5;}
                if(WaitForSupervisedDrain(drain,owner.get(),3000)!=SupervisedDrainResult::Failed)return 5;
            }
            {
                AsyncDrain drain;auto ticket=drain.Admit();
                std::thread worker([t=std::move(ticket)]()mutable{Sleep(20);t.Complete();});
                const auto result=WaitForManualDrain(drain,3000);worker.join();
                if(result!=SupervisedDrainResult::Drained||drain.Admit())return 5;
                AsyncDrain pending;auto held=pending.Admit();
                if(WaitForManualDrain(pending,20)!=SupervisedDrainResult::TimedOut)return 5;
                held.Complete();if(pending.Status()!=DrainStatus::TimedOut)return 5;
            }
            std::puts("LIFECYCLE_WAIT_EVIDENCE_OK ASYNC_DRAIN_OK STA_SUPERVISED_DRAIN_OK MANUAL_DRAIN_OK");return 0;
        }catch(...){return 6;}
    }
    if(argc!=3)return 2;
    if(std::string_view(argv[1])=="resource-cycles"){
        std::string_view arg=argv[2];unsigned count{};const auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),count);
        if(parsed.ec!=std::errc{}||parsed.ptr!=arg.data()+arg.size()||count<1||count>1000)return 2;
        try{return ResourceCycles(count);}catch(...){return 6;}
    }
    std::string_view mode=argv[1],arg=argv[2];
    unsigned seconds{};
    auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),seconds);
    if(parsed.ec!=std::errc{}||parsed.ptr!=arg.data()+arg.size()||seconds<1||seconds>60)return 2;
    if(mode!="idle"&&mode!="heartbeat-idle"&&mode!="heartbeat-active"&&mode!="worker-idle")return 2;
    try{
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        touchtoys::app::RenderLoop loop;
        touchtoys::input::RelayHeartbeatClock heartbeat;
        winrt::handle finish;
        touchtoys::input::ActionWorker worker;
        // No requests are submitted to the worker; no keys or mouse are injected.
        const bool withWorker=mode=="worker-idle";
        if(withWorker){
            touchtoys::input::DesktopGate desktop;
            if(!desktop.CanInteract()){std::puts("SKIP worker: interactive desktop unavailable");return 3;}
            if(!worker.Start(std::make_shared<const std::atomic_bool>(true),{}))return 4;
        }
        HANDLE wait{};
        const bool pulse=mode=="heartbeat-idle"||mode=="heartbeat-active";
        if(pulse){
            if(!heartbeat.Start(mode=="heartbeat-idle"?250:25))return 4;
            wait=heartbeat.Handle();
        }else{
            finish.attach(CreateWaitableTimerW(nullptr,FALSE,nullptr));
            if(!finish)return 4;
            LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(seconds)*10000000;
            if(!SetWaitableTimer(finish.get(),&due,0,nullptr,nullptr,FALSE))return 4;
            wait=finish.get();
        }
        unsigned callbacks=0,failures=0;
        const auto before=ReadSample();
        const auto started=GetTickCount64();
        const int status=loop.Run([&](HWND){++failures;},wait,[&]{
            ++callbacks;
            if(!pulse||GetTickCount64()-started>=uint64_t(seconds)*1000)PostQuitMessage(0);
        });
        const auto elapsed=GetTickCount64()-started;
        const auto after=ReadSample();
        worker.Stop();heartbeat.Stop();finish.close();
        const auto released=ReadSample();
        if(status||failures||worker.Failed()||!elapsed||!callbacks||(!pulse&&callbacks!=1))return 5;
        if(withWorker&&before.threads<=released.threads){
            std::puts("SKIP worker: no live worker thread observed");return 3;
        }
        const auto cpu=double(after.cpu100ns-before.cpu100ns)/10000.;
        std::printf("{\"mode\":\"%s\",\"elapsedMs\":%llu,\"callbacks\":%u,\"cpuMs\":%.3f,"
            "\"privateBefore\":%llu,\"privateAfter\":%llu,\"workingAfter\":%llu,"
            "\"threadsBefore\":%lu,\"threadsAfter\":%lu,\"threadsReleased\":%lu,"
            "\"handlesBefore\":%lu,\"handlesAfter\":%lu,\"handlesReleased\":%lu}\n",
            argv[1],static_cast<unsigned long long>(elapsed),callbacks,cpu,
            static_cast<unsigned long long>(before.privateBytes),static_cast<unsigned long long>(after.privateBytes),
            static_cast<unsigned long long>(after.workingBytes),before.threads,after.threads,released.threads,
            before.handles,after.handles,released.handles);
        return 0;
    }catch(...){std::puts("benchmark failed");return 6;}
}