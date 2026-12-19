#include "posture_supervisor_policy.h"
#include "supervisor_lifecycle.h"
#include "supervisor_trust.h"
#include "restricted_child.h"
#include <wtsapi32.h>
#include <psapi.h>
#include <array>
#include <cstdio>
#include <cwchar>
#include <string>
#include <stdexcept>
#include <utility>
namespace {
using namespace touchtoys::app;
struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE h=nullptr)noexcept:value(h){}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
    ~Handle(){reset();}
    void reset(HANDLE h=nullptr)noexcept{if(value)CloseHandle(value);value=h;}
    explicit operator bool()const noexcept{return value!=nullptr;}
};
void Check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
std::wstring Executable(){
    std::wstring path(32768,L'\0');
    auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    Check(n&&n<path.size(),"module path");path.resize(n);return path;
}
std::wstring HandleText(HANDLE h){return std::to_wstring(reinterpret_cast<uintptr_t>(h));}
HANDLE ParseHandle(const wchar_t* text){
    wchar_t* end{};errno=0;
    auto n=wcstoull(text,&end,10);
    if(!*text||*text==L'-'||*text==L'+'||!end||*end||errno||!n||n>UINTPTR_MAX)return nullptr;
    return reinterpret_cast<HANDLE>(uintptr_t(n));
}
class FixtureProcess:public RestrictedChild{
public:
    bool Start(std::wstring_view behavior=L"normal",HANDLE watched=GetCurrentProcess()){
        return RestrictedChild::Start(Executable(),L"--fixture-child",behavior,watched);
    }
};
int Child(int argc,wchar_t** argv){
    if(argc!=7)return 2;
    const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
    const auto h=ParseLifecycle(args);
    const std::wstring_view mode=argv[6];
    if(mode==L"normal"){
        // The child has wait-only stop access. Verify actual enforced access
        // rights; do not signal the stop event even on an unexpected result.
        if(!h.Valid())return 2;
        SetLastError(ERROR_SUCCESS);
        if(ResetEvent(h.stop)||GetLastError()!=ERROR_ACCESS_DENIED)return 8;
        return RunLifecycleProbe(h);
    }
    if(!h.Valid()||!SameOwnerUserSession(h.owner))return 2;
    if(mode==L"exit-early")return 0;
    if(mode!=L"no-ready"&&mode!=L"slow-stop"&&mode!=L"exit-error"&&mode!=L"no-ack"&&mode!=L"abrupt-exit")return 2;
    HANDLE events[]{h.owner,h.stop};
    if(mode!=L"no-ready"&&!SetEvent(h.ready))return 3;
    const auto wait=WaitForMultipleObjects(2,events,FALSE,INFINITE);
    if(wait==WAIT_OBJECT_0+1){
        if(mode==L"slow-stop")WaitForSingleObject(h.owner,400);
        if(mode==L"exit-error")return 7;
        if(mode==L"abrupt-exit")ExitProcess(7); // fixture only: no clean acknowledgement or C++ stack unwinding
        if(mode==L"no-ack")return 0;
        return SetEvent(h.clean)?0:4;
    }
    return wait==WAIT_OBJECT_0?9:4;
}
void PolicyTests(){
    PostureSupervisorPolicy p;
    p.Posture(DevicePosture::Slate);
    Check(p.Reconcile()==FeatureCommand::None,"default inactive");
    Check(!p.Arm(false,true)&&!p.Arm(true,false),"verified and safe required");
    Check(p.Arm(true,true)&&p.Reconcile()==FeatureCommand::Start&&p.Reconcile()==FeatureCommand::None,"one start");
    Check(p.Ready()&&!p.Ready(),"one ready");
    p.Posture(DevicePosture::Unknown);
    Check(p.Reconcile()==FeatureCommand::None,"unknown does not stop active");
    p.Posture(DevicePosture::Laptop);
    Check(p.Reconcile()==FeatureCommand::Stop&&p.Reconcile()==FeatureCommand::None,"one stop");
    p.Posture(DevicePosture::Slate);
    Check(p.Reconcile()==FeatureCommand::None&&!p.Ready(),"wait for clean exit");
    Check(p.Exited(true)&&p.Reconcile()==FeatureCommand::Start,"restart after clean posture stop");
    Check(p.Ready(),"restart ready");
    p.Session(false);
    Check(p.Reconcile()==FeatureCommand::Stop&&p.Exited(true),"lock stops");
    p.Session(true);
    Check(p.Reconcile()==FeatureCommand::None&&!p.Armed(),"unlock does not rearm");
    Check(p.Arm(true,true)&&p.Reconcile()==FeatureCommand::Start,"explicit rearm");
    Check(!p.Exited(true)&&p.Phase()==FeaturePhase::Blocked,"unexpected exit even zero blocks");
    Check(!p.Arm(true,true)&&p.Reconcile()==FeatureCommand::None,"blocked terminal");
    PostureSupervisorPolicy q;
    q.Posture(DevicePosture::Unknown);
    Check(q.Arm(true,true)&&q.Reconcile()==FeatureCommand::None,"unknown never starts");
    q.Posture(DevicePosture::Slate);
    Check(q.Reconcile()==FeatureCommand::Start,"start from unknown");
    q.Disarm();Check(q.Reconcile()==FeatureCommand::Stop&&!q.Exited(false),"unclean stop blocks");
}
struct Observer {
    DevicePostureState posture;
    unsigned postureMessages{},sessionMessages{};
    bool unsafe{},changed{},closing{},sessionPaused{};
    bool testMessages{},trace{};
    uint64_t traceStart{};
    void Trace(const char* kind,WPARAM code=0)const noexcept{
        if(!trace)return;
        const auto digitizer=GetSystemMetrics(SM_DIGITIZER),slate=GetSystemMetrics(SM_CONVERTIBLESLATEMODE);
        std::printf("{\"event\":\"%s\",\"elapsedMs\":%llu,\"code\":%llu,\"digitizer\":%d,\"slateMetric\":%d,\"posture\":%u,\"unsafe\":%s}\n",kind,
            static_cast<unsigned long long>(GetTickCount64()-traceStart),static_cast<unsigned long long>(code),digitizer,slate,
            unsigned(posture.Current()),unsafe?"true":"false");std::fflush(stdout);
    }
    static constexpr UINT TestPosture=WM_APP+92,TestSession=WM_APP+93;
    void SetPosture(DevicePosture p)noexcept{changed|=posture.Update(p);}
    static LRESULT CALLBACK Proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<Observer*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Observer*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self&&msg==WM_SETTINGCHANGE&&lp&&IsPostureNotification(reinterpret_cast<const wchar_t*>(lp))){
            ++self->postureMessages;self->SetPosture(ReadDevicePosture());self->Trace("posture");return 0;
        }
        if(self&&msg==WM_WTSSESSION_CHANGE){
            ++self->sessionMessages;
            if(PausesPostureSession(msg,wp))self->sessionPaused=true;
            else if(ResumesPostureSession(msg,wp))self->sessionPaused=false;
            else if(RevokesPostureSession(msg,wp))self->unsafe=true;
            self->Trace("session",wp);return 0;
        }
        if(self&&msg==WM_POWERBROADCAST){
            if(PausesPostureSession(msg,wp))self->sessionPaused=true;
            else if(ResumesPostureSession(msg,wp))self->sessionPaused=false;
            self->Trace("power",wp);return TRUE;
        }
        if(self&&msg==WM_CLOSE){self->closing=true;return 0;}
        if(self&&msg==WM_QUERYENDSESSION){self->unsafe=true;self->closing=true;return TRUE;}
        // Private fixture messages, accepted only by the isolated self-test.
        if(self&&self->testMessages&&msg==TestPosture&&wp<=unsigned(DevicePosture::Slate)){
            self->SetPosture(static_cast<DevicePosture>(wp));return 0;
        }
        if(self&&self->testMessages&&msg==TestSession){if(!wp)self->unsafe=true;return 0;}
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
uint64_t CpuTicks(){
    FILETIME c{},e{},k{},u{};
    Check(GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&u)!=FALSE,"cpu time");
    auto ticks=[](FILETIME f){return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
    return ticks(k)+ticks(u);
}
int Observe(unsigned seconds){
    Observer observer;observer.posture.Update(ReadDevicePosture());observer.traceStart=GetTickCount64();observer.trace=true;
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TouchToys.Posture.Prototype.Observer";wc.lpfnWndProc=Observer::Proc;
    Check(RegisterClassW(&wc)!=0,"observer class");
    // Hidden top-level HWND receives broadcast system messages; no tray or hooks.
    HWND hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,&observer);
    Check(hwnd!=nullptr,"observer window");
    struct Cleanup{HWND hwnd;bool registered;~Cleanup(){if(registered)WTSUnRegisterSessionNotification(hwnd);DestroyWindow(hwnd);}} cleanup{hwnd,WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE};
    Check(cleanup.registered,"observer WTS registration");
    observer.SetPosture(ReadDevicePosture());observer.Trace("initial");
    Handle timer(CreateWaitableTimerW(nullptr,FALSE,nullptr));Check(bool(timer),"observer deadline");
    LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(seconds)*10000000;
    Check(SetWaitableTimer(timer.value,&due,0,nullptr,nullptr,FALSE)!=FALSE,"observer deadline arm");
    const auto cpu=CpuTicks(),start=GetTickCount64();
    for(;;){
        auto result=MsgWaitForMultipleObjectsEx(1,&timer.value,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_OBJECT_0||observer.closing)break;
        Check(result==WAIT_OBJECT_0+1,"observer wait");
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            Check(msg.message!=WM_QUIT,"observer interrupted");
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
    }
    observer.Trace("final");
    PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);
    Check(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m))!=FALSE,"observer memory");
    std::printf("{\"elapsedMs\":%llu,\"cpuMs\":%.3f,\"privateBytes\":%llu,\"workingBytes\":%llu,\"posture\":%u,\"postureMessages\":%u,\"sessionMessages\":%u,\"wtsRegistered\":%s}\n",
        static_cast<unsigned long long>(GetTickCount64()-start),double(CpuTicks()-cpu)/10000.,
        static_cast<unsigned long long>(m.PrivateUsage),static_cast<unsigned long long>(m.WorkingSetSize),
        unsigned(observer.posture.Current()),observer.postureMessages,observer.sessionMessages,cleanup.registered?"true":"false");
    return 0;
}
class AsyncFixture {
    FixtureProcess child_;
    PostureSupervisorPolicy policy_;
    Handle deadline_{CreateWaitableTimerW(nullptr,FALSE,nullptr)};
    std::wstring behavior_;
    bool timedOut_{},deadlineArmed_{};
    unsigned messages_{};
    static constexpr UINT Probe=WM_APP+91;
    void Deadline(DWORD ms){
        LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(ms)*10000;
        Check(SetWaitableTimer(deadline_.value,&due,0,nullptr,nullptr,FALSE)!=FALSE,"arm deadline");
        deadlineArmed_=true;
    }
    void CancelDeadline()noexcept{CancelWaitableTimer(deadline_.value);deadlineArmed_=false;}
    void Reconcile(){
        switch(policy_.Reconcile()){
        case FeatureCommand::Start:
            if(!child_.Start(behavior_)){policy_.Fault();break;}
            Deadline(behavior_==L"no-ready"?150:5000);break;
        case FeatureCommand::Stop:
            if(!child_.RequestStop()){policy_.Fault();break;}
            Deadline(behavior_==L"slow-stop"?100:5000);break;
        default:break;
        }
    }
public:
    explicit AsyncFixture(std::wstring_view behavior=L"normal",bool armed=true):behavior_(behavior){
        Check(bool(deadline_),"deadline");if(armed)Check(policy_.Arm(true,true),"arm");
    }
    bool Arm(bool verified,bool safe){if(!policy_.Arm(verified,safe))return false;Reconcile();return true;}
    void Disarm(){policy_.Disarm();Reconcile();}
    FeaturePhase Phase()const noexcept{return policy_.Phase();}
    bool HasChild()const noexcept{return child_.Process()!=nullptr;}
    bool TimedOut()const noexcept{return timedOut_;}
    unsigned Messages()const noexcept{return messages_;}
    void Posture(DevicePosture p){policy_.Posture(p);Reconcile();}
    void Session(bool safe){policy_.Session(safe);Reconcile();}
    void ProbeMessage(){Check(PostThreadMessageW(GetCurrentThreadId(),Probe,0,0)!=FALSE,"post probe");}
    // Owner-thread message/event wait. Process exit wins over ready; stop
    // deadline is independent of message arrival. No periodic polling.
    // One owner-loop wait. Drain messages before issuing any restart so a
    // lock/close queued alongside a child-exit signal cannot grant new work.
    bool PumpOnce(DWORD timeout,Observer* observer=nullptr,HANDLE finish=nullptr){
        HANDLE handles[4]{};unsigned count=0,proc=MAXDWORD,ready=MAXDWORD,deadline=MAXDWORD,ending=MAXDWORD;
        if(HasChild()){proc=count;handles[count++]=child_.Process();}
        if(policy_.Phase()==FeaturePhase::Starting&&HasChild()){ready=count;handles[count++]=child_.ReadyEvent();}
        if(deadlineArmed_){deadline=count;handles[count++]=deadline_.value;}
        if(finish){ending=count;handles[count++]=finish;}
        const auto result=MsgWaitForMultipleObjectsEx(count,handles,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        Check(result!=WAIT_FAILED&&result!=WAIT_TIMEOUT,"fixture wait");
        const auto idx=result-WAIT_OBJECT_0;
        bool ended=idx==ending&&ending!=MAXDWORD;
        if(idx==proc&&proc!=MAXDWORD){
            bool clean{};Check(child_.Reap(clean),"reap");
            CancelDeadline();policy_.Exited(clean);
        }else if(idx==ready&&ready!=MAXDWORD){
            CancelDeadline();Check(policy_.Ready(),"ready state");
        }else if(idx==deadline&&deadline!=MAXDWORD){
            CancelDeadline();timedOut_=true;policy_.Fault();
            if(HasChild())Check(child_.RequestStop(),"timeout cooperative stop");
        }else if(!ended&&idx!=count)throw std::runtime_error("invalid wait result");
        MSG msg{};
        for(unsigned i=0;i<64&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i){
            Check(msg.message!=WM_QUIT,"fixture interrupted");
            if(msg.message==Probe)++messages_;
            else{TranslateMessage(&msg);DispatchMessageW(&msg);}
        }
        if(observer){
            if(observer->unsafe)policy_.Session(false);
            if(observer->closing||ended)policy_.Disarm();
            if(observer->sessionPaused&&policy_.Phase()==FeaturePhase::Dormant)policy_.Posture(DevicePosture::Unknown);
            else if(observer->changed){policy_.Posture(observer->posture.Current());observer->changed=false;}
        }
        // If further messages are pending, do not launch until another pump
        // drains them; stop requests must still be applied immediately.
        if(policy_.Phase()!=FeaturePhase::Dormant||!observer||!(HIWORD(GetQueueStatus(QS_ALLINPUT))))Reconcile();
        return ended;
    }
    void PumpUntil(FeaturePhase target,bool reaped=false,Observer* observer=nullptr){
        const auto end=GetTickCount64()+10000;
        while(policy_.Phase()!=target||(reaped&&HasChild())){
            auto now=GetTickCount64();Check(now<end,"test wait deadline");
            PumpOnce(DWORD(end-now),observer);
        }
    }
};
struct ObserverWindow {
    Observer observer;
    HWND hwnd{};
    bool registered{};
    explicit ObserverWindow(bool test){
        observer.testMessages=test;observer.SetPosture(ReadDevicePosture());
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TouchToys.Posture.Prototype.Linked";wc.lpfnWndProc=Observer::Proc;
        Check(RegisterClassW(&wc)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"linked observer class");
        hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,&observer);
        Check(hwnd!=nullptr,"linked observer window");
        registered=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    }
    ~ObserverWindow(){if(registered)WTSUnRegisterSessionNotification(hwnd);if(hwnd)DestroyWindow(hwnd);}
};
bool SessionUnlocked(){
    LPWSTR buffer{};DWORD bytes{};
    if(!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,&buffer,&bytes))return false;
    struct Free{LPWSTR p;~Free(){WTSFreeMemory(p);}} free{buffer};
    if(bytes<sizeof(WTSINFOEXW))return false;
    auto* info=reinterpret_cast<const WTSINFOEXW*>(buffer);
    return info->Level==1&&info->Data.WTSInfoExLevel1.SessionState==WTSActive&&
        info->Data.WTSInfoExLevel1.SessionFlags==WTS_SESSIONSTATE_UNLOCK;
}
int ObserveLinked(unsigned seconds){
    ObserverWindow window(false);AsyncFixture fixture(L"normal",false);
    // Explicit diagnostic only: never arm from an unverified OEM posture.
    // Real system events are delivered through the same loop, but no child
    // is launched here. The linked fixture self-test covers authorized starts.
    Handle timer(CreateWaitableTimerW(nullptr,FALSE,nullptr));Check(bool(timer),"linked deadline");
    LARGE_INTEGER due{};due.QuadPart=-static_cast<LONGLONG>(seconds)*10000000;
    Check(SetWaitableTimer(timer.value,&due,0,nullptr,nullptr,FALSE)!=FALSE,"linked deadline arm");
    const auto start=GetTickCount64(),cpu=CpuTicks();
    while(!fixture.PumpOnce(INFINITE,&window.observer,timer.value))if(window.observer.closing)break;
    Check(!fixture.HasChild(),"diagnostic must not launch");
    std::printf("{\"linkedObserver\":true,\"elapsedMs\":%llu,\"cpuMs\":%.3f,\"wtsRegistered\":%s,\"sessionUnlocked\":%s,\"posture\":%u,\"postureMessages\":%u,\"sessionMessages\":%u}\n",
        static_cast<unsigned long long>(GetTickCount64()-start),double(CpuTicks()-cpu)/10000.,
        window.registered?"true":"false",SessionUnlocked()?"true":"false",unsigned(window.observer.posture.Current()),
        window.observer.postureMessages,window.observer.sessionMessages);
    return 0;
}
void LinkedFixtureTest(){
    ObserverWindow window(true);AsyncFixture fixture(L"normal",false);
    auto& observer=window.observer;
    observer.SetPosture(DevicePosture::Laptop);
    Check(fixture.Arm(true,true),"linked fixture explicit arm");
    auto post=[&](UINT msg,WPARAM value){Check(PostMessageW(window.hwnd,msg,value,0)!=FALSE,"private fixture event");};
    post(Observer::TestPosture,unsigned(DevicePosture::Slate));
    fixture.PumpUntil(FeaturePhase::Active,false,&observer);
    post(Observer::TestPosture,unsigned(DevicePosture::Laptop));
    fixture.PumpUntil(FeaturePhase::Dormant,true,&observer);
    post(Observer::TestPosture,unsigned(DevicePosture::Slate));
    fixture.PumpUntil(FeaturePhase::Active,false,&observer);
    // A terminal logoff/disconnect revocation remains sticky.
    post(Observer::TestSession,0);post(Observer::TestSession,1);
    fixture.PumpUntil(FeaturePhase::Dormant,true,&observer);
    Check(observer.unsafe&&!fixture.HasChild(),"linked lock disarms");
    post(Observer::TestPosture,unsigned(DevicePosture::Slate));
    fixture.PumpOnce(5000,&observer);
    Check(fixture.Phase()==FeaturePhase::Dormant&&!fixture.HasChild(),"linked unlock does not rearm");
}
void PowerLifecycleFixtureTest(){
    ObserverWindow window(true);AsyncFixture fixture(L"normal",false);
    auto& observer=window.observer;
    observer.SetPosture(DevicePosture::Laptop);
    Check(fixture.Arm(true,true),"power fixture explicit arm");
    auto post=[&](UINT msg,WPARAM value){Check(PostMessageW(window.hwnd,msg,value,0)!=FALSE,"fixture power message");};
    post(Observer::TestPosture,unsigned(DevicePosture::Slate));
    fixture.PumpUntil(FeaturePhase::Active,false,&observer);
    // Synthetic messages confined to the fixture's own hidden HWND: no system sleep.
    post(WM_POWERBROADCAST,PBT_APMSUSPEND);
    fixture.PumpOnce(5000,&observer);
    Check(observer.sessionPaused&&fixture.Phase()==FeaturePhase::Active&&fixture.HasChild(),
        "suspend pauses posture changes but keeps an already-active feature host supervised");
    post(WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC);
    post(Observer::TestPosture,unsigned(DevicePosture::Slate));
    fixture.PumpOnce(5000,&observer);
    Check(!observer.sessionPaused&&fixture.Phase()==FeaturePhase::Active&&fixture.HasChild(),
        "resume revalidates without tearing down an active feature host");
}
int SelfTest(){
    PowerLifecycleFixtureTest();
    LinkedFixtureTest();
    PolicyTests();
    for(unsigned flags=0;flags<16;++flags)
        Check(SupervisorReleaseGate(bool(flags&1),bool(flags&2),bool(flags&4),bool(flags&8))==(flags==15),"all release gates required");
    for(unsigned flags=0;flags<8;++flags)
        Check(DormantCoreReleaseGate(bool(flags&1),bool(flags&2),bool(flags&4))==(flags==7),"dormant release requires approval, pin and safe session");
    Check(SupervisorPairPaths(L"C:\\Program Files\\TouchToys\\TouchToysCore.exe",L"C:\\Program Files\\TouchToys\\TouchToysNative.exe"),"expected pair");
    Check(!SupervisorPairPaths(L"C:\\Program Files\\TouchToys\\Other.exe",L"C:\\Program Files\\TouchToys\\TouchToysNative.exe"),"wrong owner image");
    Check(!SupervisorPairPaths(L"C:\\Program Files\\A\\TouchToysCore.exe",L"C:\\Program Files\\B\\TouchToysNative.exe"),"different folders");
    Check(!SupervisorPairPaths(L"TouchToysCore.exe",L"TouchToysNative.exe"),"relative images");
    Check(!SupervisorPairPaths(L"C:\\A\\TouchToysCore.exe:stream",L"C:\\A\\TouchToysNative.exe"),"alternate stream");
    Check(RunTrustedLifecycleProbe({})==2,"missing inherited handles fail");
    Check(!SupervisorPairPaths(Executable(),Executable()),"fixture never trusted feature pair");
    constexpr auto original=SupervisorHostKind::OriginalHost;
    Check(SupervisorPairPaths(L"C:\\Program Files\\TouchToys\\TouchToysCore.exe",L"C:\\Program Files\\TouchToys\\TouchToys.exe",original),"fixed original host pair");
    Check(!SupervisorPairPaths(L"C:\\Program Files\\TouchToys\\TouchToysCore.exe",L"C:\\Program Files\\TouchToys\\TouchToys.exe"),"native default cannot admit original host");
    Check(!SupervisorPairPaths(L"C:\\Program Files\\TouchToys\\TouchToysCore.exe",L"C:\\Program Files\\TouchToys\\TouchToysNative.exe",original),"original mode cannot admit native replica");
    Check(!SupervisorPairPaths(L"C:\\Program Files\\A\\TouchToysCore.exe",L"C:\\Program Files\\B\\TouchToys.exe",original),"original host must be same protected directory");
    Check(!ParseLifecycleHandle(L"0")&&!ParseLifecycleHandle(L"-1")&&!ParseLifecycleHandle(L" 12")&&
        !ParseLifecycleHandle(L"18446744073709551616")&&!ParseLifecycleHandle(L"12x"),"invalid lifecycle handles");
    Check(!ParseLifecycle({}).Valid()&&!CleanLifecycleExit(0,false)&&!CleanLifecycleExit(7,true)&&CleanLifecycleExit(0,true),"clean ack required");
    MSG msg{};PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);
    DWORD before{},warm{},after{};
    Check(GetProcessHandleCount(GetCurrentProcess(),&before)!=FALSE,"handles before");
    for(unsigned i=0;i<32;++i){
        {
            AsyncFixture fixture;
            fixture.Posture(DevicePosture::Slate);fixture.ProbeMessage();
            fixture.PumpUntil(FeaturePhase::Active);
            fixture.Posture(DevicePosture::Laptop);fixture.ProbeMessage();
            fixture.PumpUntil(FeaturePhase::Dormant,true);
            Check(fixture.Messages()==2&&!fixture.HasChild(),"message pump and clean stop");
        }
        if(i==7)Check(GetProcessHandleCount(GetCurrentProcess(),&warm)!=FALSE,"warm handles");
    }
    Check(GetProcessHandleCount(GetCurrentProcess(),&after)!=FALSE,"handles after");
    {
        RestrictedChild failed;
        DWORD pre{},post{};
        Check(GetProcessHandleCount(GetCurrentProcess(),&pre)!=FALSE,"failed launch handles before");
        for(unsigned i=0;i<16;++i)
            Check(!failed.Start(Executable()+L"\\child.exe",L"--fixture-child")&&!failed.Process()&&!failed.ReadyEvent(),"failed launch keeps no events");
        Check(GetProcessHandleCount(GetCurrentProcess(),&post)!=FALSE&&pre==post,"failed launch handle balance");
    }
    {
        AsyncFixture fixture;
        fixture.Posture(DevicePosture::Slate);
        fixture.Posture(DevicePosture::Laptop);
        fixture.Posture(DevicePosture::Slate);
        fixture.PumpUntil(FeaturePhase::Active);
        fixture.Session(false);fixture.Session(true);
        fixture.PumpUntil(FeaturePhase::Dormant,true);
        Check(!fixture.HasChild(),"lock and rapid reversal");
    }
    {
        AsyncFixture fixture(L"exit-early");
        fixture.Posture(DevicePosture::Slate);fixture.PumpUntil(FeaturePhase::Blocked,true);
        Check(!fixture.TimedOut(),"unexpected clean exit blocks");
    }
    {
        AsyncFixture fixture(L"no-ready");
        fixture.Posture(DevicePosture::Slate);fixture.ProbeMessage();
        fixture.PumpUntil(FeaturePhase::Blocked,true);
        Check(fixture.TimedOut()&&fixture.Messages()==1,"ready timeout and responsive queue");
    }
    {
        AsyncFixture fixture(L"slow-stop");
        fixture.Posture(DevicePosture::Slate);fixture.PumpUntil(FeaturePhase::Active);
        fixture.Posture(DevicePosture::Laptop);fixture.ProbeMessage();
        fixture.PumpUntil(FeaturePhase::Blocked,true);
        Check(fixture.TimedOut()&&fixture.Messages()==1,"stop timeout and cooperative reap");
    }
    {
        AsyncFixture fixture(L"exit-error");
        fixture.Posture(DevicePosture::Slate);fixture.PumpUntil(FeaturePhase::Active);
        fixture.Posture(DevicePosture::Laptop);fixture.PumpUntil(FeaturePhase::Blocked,true);
        Check(!fixture.TimedOut(),"unclean exit blocks");
    }
    {
        // A separate fixture serves as the watched owner. Its normal exit
        // signals the exact inherited process handle (same mechanism as
        // owner crash). The dependent gets no stop signal from this test.
        FixtureProcess owner,dependent;
        Check(owner.Start()&&WaitForSingleObject(owner.ReadyEvent(),5000)==WAIT_OBJECT_0,"watched owner ready");
        Check(dependent.Start(L"normal",owner.Process())&&WaitForSingleObject(dependent.ReadyEvent(),5000)==WAIT_OBJECT_0,"dependent ready");
        Check(owner.RequestStop()&&WaitForSingleObject(owner.Process(),5000)==WAIT_OBJECT_0,"watched owner exited");
        bool clean{};Check(owner.Reap(clean)&&clean,"owner reaped");
        Check(WaitForSingleObject(dependent.Process(),5000)==WAIT_OBJECT_0,"dependent observed owner exit");
        DWORD code{};Check(dependent.Reap(clean,&code)&&!clean&&code==9,"dependent parent-signal exit");
    }
    {
        AsyncFixture fixture(L"abrupt-exit");
        fixture.Posture(DevicePosture::Slate);fixture.PumpUntil(FeaturePhase::Active);
        fixture.Posture(DevicePosture::Laptop);fixture.PumpUntil(FeaturePhase::Blocked,true);
        fixture.Posture(DevicePosture::Slate);
        Check(fixture.Phase()==FeaturePhase::Blocked&&!fixture.HasChild(),"abrupt child exit blocks replacement");
    }
    {
        FixtureProcess owner,dependent;
        Check(owner.Start(L"abrupt-exit")&&WaitForSingleObject(owner.ReadyEvent(),5000)==WAIT_OBJECT_0,"abrupt owner ready");
        Check(dependent.Start(L"normal",owner.Process())&&WaitForSingleObject(dependent.ReadyEvent(),5000)==WAIT_OBJECT_0,"abrupt owner dependent ready");
        Check(owner.RequestStop()&&WaitForSingleObject(owner.Process(),5000)==WAIT_OBJECT_0,"abrupt owner exited");
        bool clean{};DWORD code{};
        Check(owner.Reap(clean,&code)&&!clean&&code==7,"abrupt owner no clean ack");
        Check(WaitForSingleObject(dependent.Process(),5000)==WAIT_OBJECT_0,"dependent observed abrupt owner exit");
        Check(dependent.Reap(clean,&code)&&!clean&&code==9,"abrupt owner dependent fail closed");
    }
    {
        AsyncFixture fixture(L"no-ack");
        fixture.Posture(DevicePosture::Slate);fixture.PumpUntil(FeaturePhase::Active);
        fixture.Posture(DevicePosture::Laptop);fixture.PumpUntil(FeaturePhase::Blocked,true);
        Check(!fixture.TimedOut(),"zero exit without clean ack blocks");
    }
    std::printf("{\"policy\":\"passed\",\"fixtureCycles\":32,\"failureCases\":6,\"suspendResume\":true,\"abruptOwnerExit\":true,\"rapidReversal\":true,\"watchedOwnerExit\":true,\"cleanAckRequired\":true,\"handlesBefore\":%lu,\"handlesWarm\":%lu,\"handlesAfter\":%lu}\n",before,warm,after);
    return 0;
}
}
int wmain(int argc,wchar_t** argv){
    try{
        if(argc>=2&&wcscmp(argv[1],L"--fixture-child")==0)return Child(argc,argv);
        if(argc==2&&wcscmp(argv[1],L"--self-test")==0)return SelfTest();
        if(argc==3&&wcscmp(argv[1],L"--observe-linked")==0){
            wchar_t* end{};auto seconds=wcstoul(argv[2],&end,10);
            if(end&&!*end&&seconds>=1&&seconds<=60)return ObserveLinked(unsigned(seconds));
        }
        if(argc==3&&wcscmp(argv[1],L"--observe")==0){
            wchar_t* end{};auto seconds=wcstoul(argv[2],&end,10);
            if(end&&!*end&&seconds>=1&&seconds<=600)return Observe(unsigned(seconds));
        }
        return 2;
    }catch(const std::exception& e){std::fprintf(stderr,"prototype: %s\n",e.what());return 5;}
}