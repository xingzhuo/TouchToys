#include "configured_supervisor.h"
#include "core_restart_policy.h"
#include "resident_release_readback.h"
#include "default_activation.h"
#include "core_control.h"
#include "dormant_settings.h"
#include "pending_exit_recovery.h"
#include <objbase.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wtsapi32.h>
#include <cstdio>
#include <stdexcept>
using namespace touchtoys::app;
namespace{
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Sandbox{
    std::filesystem::path dir,file,temp;
    explicit Sandbox(const std::filesystem::path& parent={}){
        wchar_t root[MAX_PATH+1]{};auto n=GetTempPathW(MAX_PATH,root);
        Check(n&&n<MAX_PATH,"temp path");
        GUID guid{};Check(SUCCEEDED(CoCreateGuid(&guid)),"guid");
        wchar_t name[40]{};Check(StringFromGUID2(guid,name,40)>0,"guid name");
        dir=(parent.empty()?std::filesystem::path(root):parent)/(std::wstring(L"TouchToys.CoreConfig.")+name);
        Check(CreateDirectoryW(dir.c_str(),nullptr)!=FALSE,"fixture directory");
        file=dir/L"settings.json";temp=dir/L"settings.tmp";
    }
    ~Sandbox(){DeleteFileW(temp.c_str());DeleteFileW(file.c_str());auto lock=file;lock+=L".writer.lock";DeleteFileW(lock.c_str());RemoveDirectoryW(dir.c_str());}
    void Replace(std::string_view bytes){
        HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        Check(h!=INVALID_HANDLE_VALUE,"temp create");
        DWORD written{};bool ok=WriteFile(h,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(h);
        CloseHandle(h);Check(ok,"fixture write");
        Check(MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE,"atomic replace");
    }
};
void CheckModeSwitchNotifications(){
    using S=CoreTabletSetting;
    using Route=OriginalActivationResult;
    Check(SelectColdRecoveryRoute(true,true)==Route::RecoveryResidentApproved,"cold recovery only in current trusted Host");
    Check(SelectColdRecoveryRoute(false,true)==Route::RecoveryOnly&&SelectColdRecoveryRoute(true,false)==Route::RecoveryOnly,"cold recovery cannot bypass other owners");
    {
        Sandbox fixture;
        const auto app=fixture.dir/L"TouchAssistant";
        Check(CreateDirectoryW(app.c_str(),nullptr)!=FALSE,"recovery route fixture directory");
        const auto journal=app/L"side-edge-restore.json";
        auto write=[&](const char* bytes,DWORD length){
            RecoveryHandle f(CreateFileW(journal.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
            DWORD n{};Check(bool(f)&&WriteFile(f.h,bytes,length,&n,nullptr)&&n==length,"recovery route fixture write");
        };
        Check(!NeedsFeatureAdmissionRecovery(fixture.dir),"clean cold route unchanged");
        write("{\"Left_Edgy_Enabled\":1}",sizeof("{\"Left_Edgy_Enabled\":1}")-1);
        Check(NeedsFeatureAdmissionRecovery(fixture.dir),"nonempty side-edge ledger requests ordinary recovery Host");
        write("{}",2);
        Check(!NeedsFeatureAdmissionRecovery(fixture.dir),"verified empty ledger does not divert cold start");
        DeleteFileW(journal.c_str());RemoveDirectoryW(app.c_str());
    }
    bool cold=false;
    Check(!ConsumeDormantModeNotice(cold,true),"cold/retry observer is silent");
    bool live=true;
    Check(ConsumeDormantModeNotice(live,true)&&!live,"actual dormant notice independent of cleanup proof");
    Check(!ConsumeDormantModeNotice(live,true),"no duplicate notification");
    live=true;
    Check(!ConsumeDormantModeNotice(live,false)&&!live&&!ConsumeDormantModeNotice(live,true),"opt-out consumes transfer without late replay");
    Check(ParseModeSwitchNotifications("{}")==S::Enabled,"old settings default notifications on");
    Check(ParseModeSwitchNotifications(R"({"Other":{"ShowModeSwitchNotifications":false}})")==S::Enabled,"nested preference ignored");
    Check(ParseModeSwitchNotifications(R"({"ShowModeSwitchNotifications":true})")==S::Enabled,"explicit notice on");
    Check(ParseModeSwitchNotifications(R"({"ShowModeSwitchNotifications":false})")==S::Disabled,"explicit notice off");
    Check(ParseModeSwitchNotifications(R"({"ShowModeSwitch\u004eotifications":false})")==S::Disabled,"escaped notice key");
    Check(ParseModeSwitchNotifications(R"({"ShowModeSwitchNotifications":true,"ShowModeSwitchNotifications":false})")==S::Unavailable,"duplicate notice key rejected");
    Check(ParseModeSwitchNotifications(R"({"ShowModeSwitchNotifications":"true"})")==S::Unavailable,"malformed notice key rejected");
    Check(ParseCoreTabletSetting(R"({"ShowModeSwitchNotifications":"true","RunOnlyInTabletMode":true})")==S::Enabled,"malformed notice does not affect posture");
    Sandbox s;
    Check(!ReadModeSwitchNotifications(s.file),"missing file suppresses notices");
    s.Replace(R"({"RunOnlyInTabletMode":true})");
    Check(ReadModeSwitchNotifications(s.file),"snapshot legacy default");
    s.Replace(R"({"ShowModeSwitchNotifications":false,"RunOnlyInTabletMode":true})");
    Check(!ReadModeSwitchNotifications(s.file)&&ReadCoreTabletSetting(s.file)==S::Enabled,"switch-off does not alter runtime policy");
    s.Replace(R"({"ShowModeSwitchNotifications":true)");
    Check(!ReadModeSwitchNotifications(s.file),"broken snapshot suppresses notices");
}
void CheckPendingExitIdentity(){
    auto read=[](const std::filesystem::path& path){
        winrt::handle file{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
        Check(bool(file),"read pending exit fixture");
        char bytes[512]{};DWORD n{};
        Check(ReadFile(file.get(),bytes,sizeof(bytes),&n,nullptr)&&n<sizeof(bytes),"read marker content");
        return std::string(bytes,n);
    };
    {
        Sandbox legacy;
        const std::string v1="TouchToys supervised feature exit unconfirmed v1\n";
        legacy.Replace(v1);
        SupervisorPendingExit pending(legacy.file);
        Check(!pending.ClearForStart()&&!pending.Begin()&&!pending.CompleteAcceptedExit()&&!pending.CancelUnstartedAttempt(),"historical v1 never auto-cleared");
        Check(read(legacy.file)==v1,"historical v1 exact bytes preserved");
    }
    {
        Sandbox fresh;
        SupervisorPendingExit pending(fresh.file);
        Check(!pending.Begin(nullptr)&&pending.ClearForStart(),"invalid predecessor cannot start marker");
        Check(pending.Begin(GetCurrentProcess()),"identity marker prepared");
        FILETIME creation{},exit{},kernel{},user{};
        Check(GetProcessTimes(GetCurrentProcess(),&creation,&exit,&kernel,&user)!=FALSE,"fixture creation time");
        const auto ticks=(static_cast<unsigned long long>(creation.dwHighDateTime)<<32)|creation.dwLowDateTime;
        const auto text=read(fresh.file);
        Check(text.starts_with("TouchToys supervised feature exit unconfirmed v2\n")&&
            text.find("predecessorPid="+std::to_string(GetCurrentProcessId())+"\n")!=std::string::npos&&
            text.find("predecessorCreated="+std::to_string(ticks)+"\n")!=std::string::npos&&
            text.find("writerCreated="+std::to_string(ticks)+"\n")!=std::string::npos,"exact predecessor/creator identity persisted");
        SupervisorPendingExit other(fresh.file);
        Check(!other.Begin()&&!other.CompleteAcceptedExit()&&!other.CancelUnstartedAttempt(),"only creating generation owns marker");
        Check(pending.CompleteAcceptedExit()&&pending.ClearForStart(),"owned confirmed marker removed");
    }
    std::puts("PASS: pending-exit identity, historical v1 retention, generation-owned completion.");
}
void CheckDefaultActivation(){
    Check(CanCompleteModeHandoff(0,true)&&!CanCompleteModeHandoff(0,false)&&!CanCompleteModeHandoff(4,true),"handoff requires actual clean result");
    Check(CoreStatus(FeaturePhase::Dormant,false)==CoreControlStatus::Dormant&&CoreStatus(FeaturePhase::Active,false)==CoreControlStatus::Active&&CoreStatus(FeaturePhase::Stopping,true)==CoreControlStatus::ExitRequested&&CoreStatus(FeaturePhase::Blocked,true)==CoreControlStatus::Blocked,"Core status mapping");
    Check(ExistingCoreRoute(CoreControlStatus::Active)==OriginalActivationResult::Active&&
        ExistingCoreRoute(CoreControlStatus::Dormant)==OriginalActivationResult::Dormant&&
        ExistingCoreRoute(CoreControlStatus::Unavailable)==OriginalActivationResult::FallbackResidentApproved&&
        ExistingCoreRoute(CoreControlStatus::Blocked)==OriginalActivationResult::FallbackResidentApproved&&
        ExistingCoreRoute(CoreControlStatus::Starting)==OriginalActivationResult::FallbackResidentApproved&&
        ExistingCoreRoute(CoreControlStatus::Stopping)==OriginalActivationResult::FallbackResidentApproved&&
        ExistingCoreRoute(CoreControlStatus::ExitRequested)==OriginalActivationResult::FallbackResidentApproved,"unavailable Core status permits full Host fallback");
    uint32_t value=1;COPYDATASTRUCT copy{CoreControlCopyId,sizeof(value),&value};
    Check(DecodeCoreControl(&copy)==CoreControlCommand::Status,"Core status packet");
    value=2;Check(DecodeCoreControl(&copy)==CoreControlCommand::Stop,"Core stop packet");
    value=3;Check(DecodeCoreControl(&copy)==CoreControlCommand::DisableTabletMode,"Core disable request packet");
    value=4;Check(DecodeCoreControl(&copy)==CoreControlCommand::DormantStop,"Core dormant exit packet");
    value=5;Check(DecodeCoreControl(&copy)==CoreControlCommand::WakeResident,"Core wake packet");
    value=6;Check(DecodeCoreControl(&copy)==CoreControlCommand::WakeResidentSettings,"Core settings wake packet");
    value=7;Check(DecodeCoreControl(&copy)==CoreControlCommand::RequestStandby,"resident standby packet");
    value=8;Check(DecodeCoreControl(&copy)==CoreControlCommand::WakeResidentUrl&&ShouldWakeDormantCore(4,true)&&ShouldWakeDormantCore(4,false),"Core URL wake packet");value=9;Check(!DecodeCoreControl(&copy),"Core unknown command rejected");
    Check(CanManageDormant(CoreControlStatus::Dormant,true,true,false)&&
        !CanManageDormant(CoreControlStatus::Active,true,true,false)&&!CanManageDormant(CoreControlStatus::Dormant,false,true,false)&&
        !CanManageDormant(CoreControlStatus::Dormant,true,false,false)&&!CanManageDormant(CoreControlStatus::Dormant,true,true,true),"dormant management admission");
    value=1;copy.cbData=1;Check(!DecodeCoreControl(&copy)&&!DecodeCoreControl(nullptr),"malformed Core control rejected");
    constexpr std::wstring_view launch[]{L"--native-default"},startup[]{L"--native-startup"},mixed[]{L"--native-default",L"--native-global-touch"};
    Check(ParseDefaultActivation({},false)==DefaultActivation::None&&ParseDefaultActivation({},true)==DefaultActivation::Interactive,"approved default only");
    Check(ParseDefaultActivation(launch,false)==DefaultActivation::Invalid&&ParseDefaultActivation(mixed,true)==DefaultActivation::Invalid&&ParseDefaultActivation(startup,true)==DefaultActivation::Startup,"strict default/startup arguments");
    Sandbox s;
    Check(ReadDefaultRoute(s.file,true,true)==DefaultRoute::Resident,"first run missing uses normal resident");
    Check(ReadDefaultRoute(s.file,false,true)==DefaultRoute::Reject&&ReadDefaultRoute(s.file,true,false)==DefaultRoute::Reject,"approval and trust required");
    s.Replace(R"({"RunOnlyInTabletMode":true})");
    Check(ReadDefaultRoute(s.file,true,true)==DefaultRoute::TabletCore,"tablet-only routes to Core");
    s.Replace(R"({"RunOnlyInTabletMode":false})");
    Check(ReadDefaultRoute(s.file,true,true)==DefaultRoute::Resident,"normal routes to resident");
    // Route selection is independent of historical feature journals.
    s.Replace(R"({"RunOnlyInTabletMode":"true"})");
    Check(ReadDefaultRoute(s.file,true,true)==DefaultRoute::Reject,"malformed type rejects");
    s.Replace("{");
    Check(ReadDefaultRoute(s.file,true,true)==DefaultRoute::Reject,"corrupt existing settings reject");
    Check(SelectDefaultRoute(CoreTabletSetting::Pending,false,true,true)==DefaultRoute::Reject,"pending snapshot rejects");
    s.Replace(R"({"RunOnlyInTabletMode":true,"Unknown":{"nested":[1,"keep"]}})");
    auto lock=s.file;lock+=L".writer.lock";
    auto held=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    Check(held!=INVALID_HANDLE_VALUE,"fixture writer held");
    Check(DisableDormantTabletMode(s.file,[]{return true;})==DormantModeWriteResult::Rejected,"live writer blocks management");
    Check(CloseHandle(held)!=FALSE,"fixture writer closed");
    Check(DisableDormantTabletMode(s.file,[]{return false;})==DormantModeWriteResult::Rejected&&ReadCoreTabletSetting(s.file)==CoreTabletSetting::Enabled,"unsafe management preserves setting");
    Check(DisableDormantTabletMode(s.file,[]{return true;})==DormantModeWriteResult::Applied&&ReadCoreTabletSetting(s.file)==CoreTabletSetting::Disabled,"only explicit dormant disable writes");
    auto root=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(SettingsWriteStore(s.file).Snapshot()));
    Check(root.GetNamedObject(L"Unknown").GetNamedArray(L"nested").GetStringAt(1)==L"keep","unknown settings preserved");
    Check(DisableDormantTabletMode(s.file,[]{return true;})==DormantModeWriteResult::Rejected,"already disabled is not another write");
}
void CheckLeanParser(){
    using S=CoreTabletSetting;
    using namespace winrt::Windows::Data::Json;
    auto reference=[](std::string_view bytes){
        try{
            JsonObject root{nullptr};
            if(!JsonObject::TryParse(winrt::to_hstring(bytes),root))return S::Unavailable;
            auto v=root.GetNamedValue(L"RunOnlyInTabletMode",nullptr);
            if(!v)return S::Disabled;
            return v.ValueType()!=JsonValueType::Boolean?S::Unavailable:v.GetBoolean()?S::Enabled:S::Disabled;
        }catch(...){return S::Unavailable;}
    };
    for(auto bytes:{
        R"({ "RunOnlyInTabletMode" : true, "name":"\u4e2d\u6587", "values":[-0,0.5,-120.25e-2,1E+20,null,false,{}] })",
        R"({"RunOnlyInTabletMod\u0065":true,"x":"\ud83d\ude00"})",
        R"({"runOnlyInTabletMode":true,"ignored":1})",
        R"({"RunOnlyInTabletMode":false,"inner":{"RunOnlyInTabletMode":true}})",
        R"({"quote\"\\":true,"slash":"\/","escapes":"\b\f\n\r\t"})",
        R"({"RunOnlyInTabletMode":true,"broken": [1,]})",
        R"({"RunOnlyInTabletMode":true,})",
        R"({"RunOnlyInTabletMode":true,"broken":01})",
        R"({"RunOnlyInTabletMode":true,"broken":1.})",
        R"({"RunOnlyInTabletMode":true,"broken":1e+})",
        R"({"RunOnlyInTabletMode":true,"broken":NaN})",
        R"({"RunOnlyInTabletMode":true}junk)",
        R"({"RunOnlyInTabletMode":true,"broken":"\x10"})"
        })Check(ParseCoreTabletSetting(bytes)==reference(bytes),"lean vs WinRT parser");
    for(auto bytes:{
        R"({"RunOnlyInTabletMode":false,"RunOnlyInTabletMode":true})",
        R"({"RunOnlyInTabletMode":true,"RunOnlyInTabletMod\u0065":true})",
        R"({"RunOnlyInTabletMode":true,"invalid":"\ud800"})",
        R"({"RunOnlyInTabletMode":true,"invalid":"\udc00"})",
        R"({"RunOnlyInTabletMode":true,"invalid":1e999})"
        })Check(ParseCoreTabletSetting(bytes)==S::Unavailable,"ambiguous/invalid must never enable");
    std::string nested="{\"RunOnlyInTabletMode\":true,\"deep\":"+std::string(150,'[')+"0"+std::string(150,']')+"}";
    Check(ParseCoreTabletSetting(nested)==S::Unavailable,"bounded stack for hostile depth");
    // Canonical serialized documents of varying size and nested shape.
    JsonObject root;root.SetNamedValue(L"RunOnlyInTabletMode",JsonValue::CreateBooleanValue(true));
    JsonArray array;
    for(unsigned i=0;i<128;++i){
        JsonObject row;row.SetNamedValue(L"Name",JsonValue::CreateStringValue(L"\u4e2d\u6587 \" x \\ \U0001f600"));
        row.SetNamedValue(L"Number",JsonValue::CreateNumberValue(double(i)*0.125-50.));
        row.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(i%2==0));
        array.Append(row);
    }
    root.SetNamedValue(L"Profiles",array);
    const auto doc=winrt::to_string(root.Stringify());
    LARGE_INTEGER frequency{},start{},middle{},end{};
    QueryPerformanceFrequency(&frequency);QueryPerformanceCounter(&start);
    for(unsigned i=0;i<512;++i)Check(ParseCoreTabletSetting(doc)==S::Enabled,"canonical lean read");
    QueryPerformanceCounter(&middle);
    for(unsigned i=0;i<512;++i)Check(reference(doc)==S::Enabled,"canonical reference read");
    QueryPerformanceCounter(&end);
    std::printf("CORE_JSON_BENCH bytes=%zu iterations=512 leanMs=%.3f winrtMs=%.3f\n",doc.size(),
        1000.*double(middle.QuadPart-start.QuadPart)/double(frequency.QuadPart),
        1000.*double(end.QuadPart-middle.QuadPart)/double(frequency.QuadPart));
    for(size_t i=0;i<doc.size();i+=17)Check(ParseCoreTabletSetting(std::string_view(doc).substr(0,i))==S::Unavailable,"truncated configuration rejects");
    std::printf("PASS: lean parser parity, UTF-8 escaping, full validation, bounds and malformed refusal.\n");
}
CoreTabletSetting Stable(CoreConfigWatch& watch){
    for(unsigned i=0;i<64;++i){
        auto s=watch.Refresh();
        if(s!=CoreTabletSetting::Pending)return s;
    }
    throw std::runtime_error("notification never settles");
}
void Change(CoreConfigWatch& watch,CoreTabletSetting expected){
    Check(WaitForSingleObject(watch.Event(),3000)==WAIT_OBJECT_0,"directory notification");
    Check(Stable(watch)==expected,"updated snapshot");
}
struct IdleSample{
    uint64_t cpu{},privateBytes{},workingBytes{};
    DWORD handles{},threads{};
};
IdleSample SampleIdle(){
    IdleSample s;FILETIME c{},e{},k{},u{};
    Check(GetProcessTimes(GetCurrentProcess(),&c,&e,&k,&u)!=FALSE,"CPU sample");
    auto ticks=[](FILETIME t){return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    s.cpu=ticks(k)+ticks(u);
    PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);
    Check(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m))!=FALSE,"memory sample");
    s.privateBytes=m.PrivateUsage;s.workingBytes=m.WorkingSetSize;
    Check(GetProcessHandleCount(GetCurrentProcess(),&s.handles)!=FALSE,"handle sample");
    auto raw=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    Check(raw!=INVALID_HANDLE_VALUE,"thread snapshot");
    winrt::handle snapshot{raw};THREADENTRY32 entry{};entry.dwSize=sizeof(entry);
    Check(Thread32First(raw,&entry)!=FALSE,"thread enumeration");
    do{if(entry.th32OwnerProcessID==GetCurrentProcessId())++s.threads;entry.dwSize=sizeof(entry);}while(Thread32Next(raw,&entry));
    return s;
}
int IdleBenchmark(unsigned seconds){
    Sandbox fixture;fixture.Replace(R"({"RunOnlyInTabletMode":true})");
    CoreConfigWatch watch(fixture.file);Check(watch.Start(),"idle watcher");
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TouchToys.Core.Idle.Fixture";wc.lpfnWndProc=DefWindowProcW;
    Check(RegisterClassW(&wc)!=0,"idle window class");
    auto hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,nullptr);
    Check(hwnd!=nullptr,"idle hidden window");
    struct Window{HWND h;bool registered;~Window(){if(registered)WTSUnRegisterSessionNotification(h);DestroyWindow(h);}} window{hwnd,WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)!=FALSE};
    Check(window.registered,"idle WTS registration");
    ConfiguredSupervisor supervisor(watch);Check(supervisor.Authorize(true,true),"fixture authorization");
    supervisor.Posture(DevicePosture::Laptop);
    auto pump=[]{
        MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        return true;
    };
    auto never=[](auto&){return false;};
    auto step=[&](DWORD wait){Check(supervisor.Step(wait,pump,never,never)&&!supervisor.HasChild()&&supervisor.Starts()==0&&supervisor.Phase()==FeaturePhase::Dormant,"idle step");};
    step(0);step(0);
    const auto warmUntil=GetTickCount64()+5000;
    while(GetTickCount64()<warmUntil){const auto now=GetTickCount64();if(now>=warmUntil)break;step(DWORD(warmUntil-now));}
    (void)SampleIdle(); // warm the sampling APIs before baseline
    SupervisorWaitCounts waits;supervisor.ObserveWaits(&waits);
    const auto before=SampleIdle();const auto readBefore=watch.Reads();const auto start=GetTickCount64(),end=start+uint64_t(seconds)*1000;
    unsigned wakes{};
    while(GetTickCount64()<end){
        const auto now=GetTickCount64();if(now>=end)break;
        step(DWORD(end-now));++wakes;
    }
    const auto after=SampleIdle();const auto elapsed=GetTickCount64()-start;
    std::printf("CORE_IDLE_FIXTURE elapsedMs=%llu cpuMs=%.3f privateBefore=%llu privateAfter=%llu workingBefore=%llu workingAfter=%llu handlesBefore=%lu handlesAfter=%lu threadsBefore=%lu threadsAfter=%lu reads=%u steps=%u starts=%u\n",
        static_cast<unsigned long long>(elapsed),double(after.cpu-before.cpu)/10000.,
        static_cast<unsigned long long>(before.privateBytes),static_cast<unsigned long long>(after.privateBytes),
        static_cast<unsigned long long>(before.workingBytes),static_cast<unsigned long long>(after.workingBytes),
        before.handles,after.handles,before.threads,after.threads,watch.Reads()-readBefore,wakes,supervisor.Starts());
    std::printf("CORE_IDLE_WAKES timeout=%llu messages=%llu config=%llu parent=%llu process=%llu ready=%llu failed=%llu\n",
        static_cast<unsigned long long>(waits.timeout),static_cast<unsigned long long>(waits.messages),
        static_cast<unsigned long long>(waits.config),static_cast<unsigned long long>(waits.parent),
        static_cast<unsigned long long>(waits.process),static_cast<unsigned long long>(waits.ready),static_cast<unsigned long long>(waits.failed));
    Check(waits.timeout+waits.messages+waits.config+waits.parent+waits.process+waits.ready+waits.failed==wakes,"wake count matches steps");
    Check(!waits.process&&!waits.ready&&!waits.failed,"dormant wake classes");
    return 0;
}
int ProcessCycles(unsigned cycles){
    Sandbox fixture;fixture.Replace(R"({"RunOnlyInTabletMode":true})");
    CoreConfigWatch watch(fixture.file);Check(watch.Start(),"cycle watch");
    const auto marker=fixture.dir/L"pending.v1";
    struct Cleanup{std::filesystem::path path;~Cleanup(){DeleteFileW(path.c_str());}} cleanup{marker};
    SupervisorPendingExit journal(marker);
    ConfiguredSupervisor supervisor(watch,3000,3000,&journal);
    Check(supervisor.Authorize(true,true),"fixture authorization");
    std::wstring exe(32768,L'\0');const auto n=GetModuleFileNameW(nullptr,exe.data(),DWORD(exe.size()));
    Check(n&&n<exe.size(),"fixture executable");exe.resize(n);
    auto pump=[](){
        MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        return true;
    };
    auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--config-fixture",L"normal");};
    auto verify=[](const RestrictedChild& child){return child.TransportHealthy()&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT;};
    auto step=[&](DWORD wait){Check(supervisor.Step(wait,pump,launch,verify),"cycle scheduler step");};
    auto until=[&](FeaturePhase phase){
        const auto deadline=GetTickCount64()+6000;
        while(supervisor.Phase()!=phase){
            const auto now=GetTickCount64();Check(now<deadline&&supervisor.Phase()!=FeaturePhase::Blocked,"cycle deadline");step(DWORD(deadline-now));
        }
    };
    auto cycle=[&]{
        supervisor.Posture(DevicePosture::Slate);step(0);until(FeaturePhase::Active);
        Check(supervisor.HasChild()&&!journal.ClearForStart(),"active child/marker");
        supervisor.Posture(DevicePosture::Laptop);step(0);until(FeaturePhase::Dormant);
        Check(!supervisor.HasChild()&&journal.ClearForStart()&&supervisor.Starts()==supervisor.Exits(),"confirmed process exit/marker clear");
        step(0);
    };
    for(unsigned i=0;i<8;++i)cycle();
    (void)SampleIdle();const auto before=SampleIdle();const auto start=GetTickCount64();
    const auto starts=supervisor.Starts();SupervisorWaitCounts waits;supervisor.ObserveWaits(&waits);
    auto print=[](unsigned i,const IdleSample& s){std::printf("PROCESS_CYCLE completed=%u privateBytes=%llu workingBytes=%llu handles=%lu threads=%lu\n",i,
        static_cast<unsigned long long>(s.privateBytes),static_cast<unsigned long long>(s.workingBytes),s.handles,s.threads);};
    print(0,before);
    for(unsigned i=1;i<=cycles;++i){cycle();if(i%16==0||i==cycles)print(i,SampleIdle());}
    const auto after=SampleIdle();
    Check(supervisor.Starts()-starts==cycles&&supervisor.Exits()==supervisor.Starts()&&!supervisor.HasChild()&&!supervisor.TimedOut()&&!supervisor.WatchFault(),"balanced process generations");
    Check(after.handles<=before.handles+8,"process handles bounded");
    std::printf("PROCESS_CYCLE_RESULT cycles=%u starts=%u exits=%u elapsedMs=%llu readyWakes=%llu processWakes=%llu\n",cycles,supervisor.Starts()-starts,supervisor.Exits()-starts,
        static_cast<unsigned long long>(GetTickCount64()-start),static_cast<unsigned long long>(waits.ready),static_cast<unsigned long long>(waits.process));
    return 0;
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==3&&(std::wstring_view(argv[1])==L"--idle-benchmark"||std::wstring_view(argv[1])==L"--process-cycles")){
        try{
            std::wstring_view v=argv[2];unsigned seconds{};
            for(auto c:v){if(c<L'0'||c>L'9'||seconds>600)return 2;seconds=seconds*10+unsigned(c-L'0');}
            if(std::wstring_view(argv[1])==L"--process-cycles")return seconds>=1&&seconds<=256?ProcessCycles(seconds):2;
            return seconds>=1&&seconds<=600?IdleBenchmark(seconds):2;
        }catch(const std::exception& e){std::fprintf(stderr,"idle benchmark: %s\n",e.what());return 5;}
    }
    // Isolated inherited-event fixture: no real posture/input/host activation.
    if(argc==8&&std::wstring_view(argv[1])==L"--exit-request-fixture"){
        const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
        const auto h=ParseLifecycle(args);
        const auto request=ParseLifecycleHandle(argv[6]);
        if(!h.Valid()||!SameOwnerUserSession(h.owner)||!ValidOriginalExitRequest(h,request)||!SetEvent(request))return 2;
        const std::wstring_view mode=argv[7];
        if(mode==L"normal")return RunLifecycleProbe(h);
        if(mode==L"unsolicited")return 0;
        if(mode!=L"no-ack"||!SetEvent(h.ready))return 3;
        HANDLE waits[]{h.owner,h.stop};
        return WaitForMultipleObjects(2,waits,FALSE,5000)==WAIT_OBJECT_0+1?0:9;
    }
    if((argc==8||argc==9)&&std::wstring_view(argv[1])==L"--config-fixture"){
        const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
        const auto h=ParseLifecycle(args);
        if(!h.Valid()||!SameOwnerUserSession(h.owner))return 2;
        const std::wstring name=argv[7],release=name+L".release";
        const std::wstring_view mode=argv[6];
        if(mode==L"guard-descendant"){
            winrt::handle gate{OpenEventW(SYNCHRONIZE,FALSE,release.c_str())};
            if(!gate||!SetEvent(h.ready))return 3;
            // Keep the inherited reservation while the owner has exited.
            if(WaitForSingleObject(h.owner,5000)!=WAIT_OBJECT_0)return 4;
            return WaitForSingleObject(gate.get(),5000)==WAIT_OBJECT_0?9:4;
        }
        if(mode==L"guard-owner"){
            if(argc!=9)return 2;
            SupervisorPendingExit journal(argv[8]);
            if(!journal.Begin())return 3;
            SetLastError(ERROR_SUCCESS);
            winrt::handle reservation{CreateMutexW(nullptr,FALSE,name.c_str())};
            auto error=GetLastError();
            if(!reservation||error==ERROR_ALREADY_EXISTS)return 3;
            std::wstring exe(32768,L'\0');const auto n=GetModuleFileNameW(nullptr,exe.data(),DWORD(exe.size()));
            if(!n||n>=exe.size())return 3;exe.resize(n);
            RestrictedChild child;
            if(!child.Start(exe,L"--config-fixture",L"guard-descendant "+name,GetCurrentProcess(),reservation.get())||
                WaitForSingleObject(child.ReadyEvent(),3000)!=WAIT_OBJECT_0||!SetEvent(h.ready))return 4;
            HANDLE waits[]{h.owner,h.stop};
            if(WaitForMultipleObjects(2,waits,FALSE,5000)!=WAIT_OBJECT_0+1)return 4;
            ExitProcess(7); // isolated owner crash; no C++ cleanup or child stop
        }
        return 2;
    }
    if(argc==7&&std::wstring_view(argv[1])==L"--config-fixture"){
        const std::array<std::wstring_view,4> args{argv[2],argv[3],argv[4],argv[5]};
        const auto h=ParseLifecycle(args);
        if(std::wstring_view(argv[6])==L"normal")return RunLifecycleProbe(h);
        if(!h.Valid()||!SameOwnerUserSession(h.owner))return 2;
        if(std::wstring_view(argv[6])==L"no-ready"){
            HANDLE waits[]{h.owner,h.stop};
            return WaitForMultipleObjects(2,waits,FALSE,INFINITE)==WAIT_OBJECT_0+1?4:9;
        }
        if(std::wstring_view(argv[6])==L"slow-stop"){
            if(!SetEvent(h.ready))return 3;
            HANDLE waits[]{h.owner,h.stop};
            if(WaitForMultipleObjects(2,waits,FALSE,INFINITE)!=WAIT_OBJECT_0+1)return 9;
            if(WaitForSingleObject(h.owner,400)!=WAIT_TIMEOUT)return 9;
            return SetEvent(h.clean)?0:4;
        }
        if(std::wstring_view(argv[6])==L"no-ack"){
            if(!SetEvent(h.ready))return 3;
            HANDLE waits[]{h.owner,h.stop};
            return WaitForMultipleObjects(2,waits,FALSE,INFINITE)==WAIT_OBJECT_0+1?0:9;
        }
        return 2;
    }
    if(argc!=1)return 2;
    try{
        winrt::init_apartment();
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        CheckPendingExitIdentity();
        CheckDefaultActivation();
        CheckLeanParser();
        using S=CoreTabletSetting;
        CheckModeSwitchNotifications();
        Check(ParseCoreTabletSetting("{}")==S::Disabled,"legacy missing default off");
        Check(ParseCoreTabletSetting("{\"Other\":{\"RunOnlyInTabletMode\":true}}")==S::Disabled,"nested not enabled");
        Check(ParseCoreTabletSetting("{\"RunOnlyInTabletMode\":false}")==S::Disabled,"false");
        Check(ParseCoreTabletSetting("\xEF\xBB\xBF{\"RunOnlyInTabletMode\":true}")==S::Enabled,"BOM true");
        for(auto bytes:{"","[]","{\"RunOnlyInTabletMode\":1}","{\"RunOnlyInTabletMode\":\"true\"}","{\"RunOnlyInTabletMode\":null}","{\"RunOnlyInTabletMode\":true","{\"Other\":\"\xFF\"}"})
            Check(ParseCoreTabletSetting(bytes)==S::Unavailable,"malformed or wrong type");
        Sandbox fixture;
        CoreConfigWatch missing(fixture.dir/L"missing"/L"settings.json");
        Check(!missing.Start()&&!missing.Event()&&missing.Refresh()==S::Unavailable,"missing directory no creation");
        CoreConfigWatch watch(fixture.file);
        Check(watch.Start()&&watch.Event()&&Stable(watch)==S::Unavailable,"initial missing file");
        fixture.Replace("{\"RunOnlyInTabletMode\":true}");Change(watch,S::Enabled);
        fixture.Replace("{\"RunOnlyInTabletMode\":false}");Change(watch,S::Disabled);
        fixture.Replace("{\"RunOnlyInTabletMode\":\"true\"}");Change(watch,S::Unavailable);
        fixture.Replace("{\"RunOnlyInTabletMode\":true}");Change(watch,S::Enabled);
        // Synthetic production-sized and maximum-sized bounded snapshots.
        const std::string prefix=R"({"RunOnlyInTabletMode":true,"padding":")";
        const std::string suffix=R"("})";
        auto sized=[&](size_t size){return prefix+std::string(size-prefix.size()-suffix.size(),'x')+suffix;};
        auto large=sized(136340);
        fixture.Replace(large);Change(watch,S::Enabled);
        for(int i=0;i<8;++i)
            Check(ReadCoreTabletSetting(fixture.file)==S::Enabled,"repeated large snapshot");
        large.back()='!';
        fixture.Replace(large);Change(watch,S::Unavailable);
        fixture.Replace(sized(CoreSettingsMaxBytes));Change(watch,S::Enabled);
        fixture.Replace(std::string(CoreSettingsMaxBytes+1,' '));Change(watch,S::Unavailable);
        fixture.Replace("{\"RunOnlyInTabletMode\":true}");Change(watch,S::Enabled);
        HANDLE writer=CreateFileW(fixture.file.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        Check(writer!=INVALID_HANDLE_VALUE,"exclusive writer");
        auto blocked=ReadCoreTabletSetting(fixture.file);CloseHandle(writer);
        Check(blocked==S::Unavailable,"busy file cannot enable");
        Check(DeleteFileW(fixture.file.c_str())!=FALSE,"fixture delete");Change(watch,S::Unavailable);
        fixture.Replace("{}");Change(watch,S::Disabled);
        Check(WaitForSingleObject(watch.Event(),60)==WAIT_TIMEOUT,"idle no self wake");
        Check(PausesPostureSession(WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK)&&
            PausesPostureSession(WM_POWERBROADCAST,PBT_APMSUSPEND),"lock and suspend are temporary session pauses");
        Check(ResumesPostureSession(WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK)&&
            ResumesPostureSession(WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC)&&
            ResumesPostureSession(WM_POWERBROADCAST,PBT_APMRESUMESUSPEND),"unlock and resume trigger revalidation");
        Check(!RevokesPostureSession(WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK)&&
            !RevokesPostureSession(WM_POWERBROADCAST,PBT_APMSUSPEND)&&
            RevokesPostureSession(WM_WTSSESSION_CHANGE,WTS_SESSION_LOGOFF)&&
            RevokesPostureSession(WM_WTSSESSION_CHANGE,WTS_CONSOLE_DISCONNECT),"only terminal session changes revoke Core authorization");        ConfiguredPosturePolicy policy;
        policy.Posture(DevicePosture::Slate);
        policy.Configuration(Stable(watch));
        Check(!policy.Authorize(false,true)&&!policy.Authorize(true,false)&&policy.Reconcile()==FeatureCommand::None,"unverified session cannot arm");
        Check(policy.Authorize(true,true)&&policy.Reconcile()==FeatureCommand::None,"default off remains dormant");
        fixture.Replace(R"({"RunOnlyInTabletMode":true})");Change(watch,S::Enabled);
        policy.Configuration(Stable(watch));
        Check(policy.Reconcile()==FeatureCommand::Start&&policy.Ready(),"verified enabled slate starts");
        Check(ResidentHandoffAttempts(true)==1&&ResidentHandoffAttempts(false)==2,"single automatic attempt; explicit retry retained");
        Check(CanArmDormantRestart(false,true,false),"clean ordinary observer eligible for WER restart");
        Check(!CanArmDormantRestart(true,true,false),"recovered process cannot rearm WER restart");
        Check(!CanArmDormantRestart(false,false,false),"pending exit prevents restart registration");
        Check(!CanArmDormantRestart(false,true,true),"exhausted handoff cannot rearm via WER");
        Check(std::wstring_view(DormantRestartCommand(false))==RecoverTabletCoreFlag&&
            std::wstring_view(DormantRestartCommand(true))==RecoverManualCoreFlag,"restart preserves observer mode");
        Check(DormantRestartFlags==(RESTART_NO_PATCH|RESTART_NO_REBOOT),"no update or reboot restart");
        Check(!CanUseOrdinaryResidentFallback(true,false,true)&&!CanUseOrdinaryResidentFallback(true,false,false),"automatic handoff never opens ordinary fallback");
        Check(!CanUseOrdinaryResidentFallback(false,true,true)&&CanUseOrdinaryResidentFallback(false,true,false)&&CanUseOrdinaryResidentFallback(false,false,false),"explicit fallback preserves tablet-only semantics");
        TabletHandoffRetryGate exhausted(true);
        Check(exhausted.Observe(DevicePosture::Slate)==DevicePosture::Unknown,"exhausted slate suppressed");
        Check(exhausted.Observe(DevicePosture::Unknown)==DevicePosture::Unknown&&exhausted.Observe(DevicePosture::Slate)==DevicePosture::Unknown,"unknown posture does not rearm failed activation");
        Check(exhausted.Observe(DevicePosture::Laptop)==DevicePosture::Laptop&&exhausted.Observe(DevicePosture::Slate)==DevicePosture::Slate,"real laptop posture rearms");
        Check(!DeferTabletHandoff(true,DevicePosture::Slate),"interactive slate can transfer");
        Check(DeferTabletHandoff(false,DevicePosture::Slate),"locked slate defers transfer");
        Check(DeferTabletHandoff(true,DevicePosture::Laptop)&&DeferTabletHandoff(true,DevicePosture::Unknown),"posture reversal defers transfer");
        {
            ConfiguredSupervisor idle(watch);
            Check(idle.Authorize(true,true),"external wake fixture authorization");
            idle.Posture(DevicePosture::Laptop);
            auto never=[](RestrictedChild&){return false;};
            auto pump=[](){return true;};
            Check(idle.Step(0,pump,never,never),"external wake initial step");
            winrt::handle wake{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            Check(bool(wake),"external wake event");
            SupervisorWaitCounts counts;idle.ObserveWaits(&counts);
            Check(SetEvent(wake.get())!=FALSE,"signal fallback wake");
            auto close=[&]{idle.Close();return true;};
            Check(idle.Step(5000,close,never,never,wake.get()),"external wake step");
            Check(counts.externalWake==1&&counts.timeout==0&&!idle.HasChild()&&idle.Starts()==0,
                "fallback wakes dormant scheduler without polling or starting a child");
        }
        ConfiguredPosturePolicy pendingStart;
        Check(pendingStart.Authorize(true,true),"authorize pending detached start");
        pendingStart.Posture(DevicePosture::Slate);pendingStart.Configuration(S::Enabled);
        Check(pendingStart.Reconcile()==FeatureCommand::Start&&pendingStart.Phase()==FeaturePhase::Starting,"detached start enters starting phase");
        const bool cancelledPendingStart=pendingStart.CancelStart()&&pendingStart.Phase()==FeaturePhase::Dormant;
        pendingStart.Posture(DevicePosture::Unknown);
        Check(cancelledPendingStart&&pendingStart.Reconcile()==FeatureCommand::None,
            "session pause cancels an unlaunched detached start without faulting supervisor");
        policy.Configuration(S::Pending);
        Check(policy.Reconcile()==FeatureCommand::None,"racing write does not stop active generation");
        policy.Posture(DevicePosture::Laptop);
        Check(policy.Reconcile()==FeatureCommand::Stop,"laptop stops regardless of config race");
        Check(policy.Exited(true),"clean exit");
        policy.Posture(DevicePosture::Slate);
        Check(policy.Reconcile()==FeatureCommand::None,"pending config cannot launch");
        policy.Configuration(Stable(watch));
        Check(policy.Reconcile()==FeatureCommand::Start&&policy.Ready(),"stable enabled resumes");
        fixture.Replace(R"({"RunOnlyInTabletMode":false})");Change(watch,S::Disabled);
        policy.Configuration(Stable(watch));
        Check(policy.Reconcile()==FeatureCommand::Stop,"configuration off stops");
        fixture.Replace(R"({"RunOnlyInTabletMode":true})");Change(watch,S::Enabled);
        policy.Configuration(Stable(watch));
        Check(policy.Reconcile()==FeatureCommand::None,"enable waits for clean prior exit");
        Check(policy.Exited(true)&&policy.Reconcile()==FeatureCommand::Start&&policy.Ready(),"clean replacement");
        policy.Session(false);
        Check(policy.Reconcile()==FeatureCommand::Stop&&policy.Exited(true),"session revocation");
        policy.Session(true);policy.Configuration(S::Enabled);
        Check(!policy.Authorize(true,true)&&policy.Reconcile()==FeatureCommand::None,"unlock and config cannot restore revoked authorization");
        Check(ClassifyPosture(193,0,PlatformRoleDesktop)==DevicePosture::Unknown&&ClassifyPosture(193,0,PlatformRoleWorkstation)==DevicePosture::Unknown,"fixed desktop and workstation cannot auto-wake");
        Check(ClassifyPosture(193,0,PlatformRoleMobile)==DevicePosture::Slate&&ClassifyPosture(193,0,PlatformRoleSlate)==DevicePosture::Slate&&ClassifyPosture(193,1,PlatformRoleSlate)==DevicePosture::Laptop,"mobile and slate posture preserved");
        ConfiguredPosturePolicy desktop;
        Check(desktop.Authorize(true,true),"desktop dormant authorization");
        desktop.Configuration(S::Enabled);desktop.Posture(DevicePosture::Unknown);
        Check(!desktop.LaunchCandidate()&&desktop.Reconcile()==FeatureCommand::None,"desktop stays dormant with tablet-only enabled");
        desktop.Posture(DevicePosture::Slate);
        Check(desktop.LaunchCandidate()&&desktop.Reconcile()==FeatureCommand::Start,"verified slate can wake");
        ConfiguredPosturePolicy failed;
        Check(failed.Authorize(true,true),"independent authorized policy");
        failed.Posture(DevicePosture::Slate);failed.Configuration(S::Enabled);
        Check(failed.Reconcile()==FeatureCommand::Start&&failed.Ready(),"independent start");
        failed.Configuration(S::Unavailable);
        Check(failed.Reconcile()==FeatureCommand::Stop&&!failed.Exited(false),"invalid config stops and unconfirmed exit blocks");
        failed.Configuration(S::Enabled);
        Check(failed.Phase()==FeaturePhase::Blocked&&failed.Reconcile()==FeatureCommand::None,"no replacement after unconfirmed exit");
        // Real restricted child, temporary settings, owner-thread event loop.
        // No production image, hooks, user config, or physical posture claims.
        std::wstring exe(32768,L'\0');auto len=GetModuleFileNameW(nullptr,exe.data(),DWORD(exe.size()));
        Check(len&&len<exe.size(),"fixture image");exe.resize(len);
        fixture.Replace("{}");Change(watch,S::Disabled);
        auto run=[&](std::wstring_view mode){
            const auto marker=fixture.dir/L"supervisor-pending-exit.v1";
            struct Cleanup{std::filesystem::path path;~Cleanup(){DeleteFileW(path.c_str());}} cleanup{marker};
            SupervisorPendingExit journal(marker);
            Check(journal.ClearForStart(),"initial marker absent");
            ConfiguredSupervisor supervisor(watch,mode==L"no-ready"?150:3000,mode==L"slow-stop"?100:3000,&journal);
            Check(supervisor.Authorize(true,true),"fixture authorize");
            supervisor.Posture(DevicePosture::Slate);
            bool revoked=false;
            auto pump=[&]{
                MSG msg{};
                while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                    if(msg.message==WM_APP+90){supervisor.Session(false);revoked=true;}
                    else{TranslateMessage(&msg);DispatchMessageW(&msg);}
                }
                return true;
            };
            // Actual OS handle close failure in the parent, not a fake ACK or an
            // injected production bypass. The fixture still exits normally.
            struct ProtectedReady{
                ConfiguredSupervisor& supervisor;HANDLE handle{};
                ~ProtectedReady(){if(handle){SetHandleInformation(handle,HANDLE_FLAG_PROTECT_FROM_CLOSE,0);if(!supervisor.HasChild())CloseHandle(handle);}}
            } protectedReady{supervisor};
            auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--config-fixture",mode==L"close-fault"?L"normal":mode);};
            auto verify=[&](const RestrictedChild& child){
                if(mode==L"close-fault"&&!protectedReady.handle){
                    const auto h=child.ReadyEvent();Check(SetHandleInformation(h,HANDLE_FLAG_PROTECT_FROM_CLOSE,HANDLE_FLAG_PROTECT_FROM_CLOSE)!=FALSE,"protect real ready event");protectedReady.handle=h;
                }
                return child.TransportHealthy()&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT;
            };
            auto step=[&](DWORD wait=0){Check(supervisor.Step(wait,pump,launch,verify),"scheduler step");};
            auto until=[&](FeaturePhase phase,bool gone=false){
                const auto end=GetTickCount64()+6000;
                while(supervisor.Phase()!=phase||(gone&&supervisor.HasChild())){
                    const auto now=GetTickCount64();Check(now<end,"scheduler deadline");
                    step(DWORD(end-now));
                }
            };
            step();Check(!supervisor.HasChild()&&supervisor.Starts()==0&&journal.ClearForStart(),"default off no process or marker");
            const auto idleReads=watch.Reads();step();step();
            Check(watch.Reads()==idleReads,"dormant unchanged configuration not reread");
            fixture.Replace(R"({"RunOnlyInTabletMode":true})");
            if(mode==L"no-ready"){
                until(FeaturePhase::Blocked,true);
                Check(supervisor.TimedOut()&&supervisor.Starts()==1&&supervisor.Exits()==1,"ready timeout blocks replacement");
                step();Check(supervisor.Starts()==1,"timeout terminal");
            }else{
                until(FeaturePhase::Active);
                Check(supervisor.Starts()==1&&supervisor.HasChild()&&!journal.ClearForStart(),"file notification launched child with pending marker");
                SupervisorPendingExit contender(marker);Check(!contender.Begin(),"duplicate marker rejected");
                supervisor.Posture(DevicePosture::Laptop);step();
                if(mode==L"no-ack"||mode==L"slow-stop"||mode==L"close-fault"){
                    until(FeaturePhase::Blocked,true);
                    supervisor.Posture(DevicePosture::Slate);step();
                    Check(supervisor.Starts()==1&&!supervisor.HasChild(),"missing or late ack blocks replacement");
                    if(mode==L"slow-stop")Check(supervisor.TimedOut(),"stop timeout sticky despite late clean ack");
                    if(mode==L"close-fault"){
                        Check(protectedReady.handle&&!supervisor.TimedOut()&&supervisor.Exits()==1,"real close failure blocks otherwise clean process exit");
                        Check(SetHandleInformation(protectedReady.handle,HANDLE_FLAG_PROTECT_FROM_CLOSE,0)!=FALSE,"unprotect fixture event");
                        Check(CloseHandle(protectedReady.handle)!=FALSE,"release protected fixture event");protectedReady.handle=nullptr;
                    }
                }else{
                    until(FeaturePhase::Dormant,true);
                    Check(supervisor.Exits()==1&&journal.ClearForStart(),"clean laptop stop clears marker");
                    supervisor.Posture(DevicePosture::Slate);step();until(FeaturePhase::Active);
                    fixture.Replace("{}");until(FeaturePhase::Dormant,true);
                    Check(supervisor.Starts()==2&&supervisor.Exits()==2,"config off stops");
                    fixture.Replace(R"({"RunOnlyInTabletMode":true})");
                    until(FeaturePhase::Active);
                    // Queue revocation alongside stop/restart signals.
                    MSG msg{};PeekMessageW(&msg,nullptr,0,0,PM_NOREMOVE);
                    Check(PostThreadMessageW(GetCurrentThreadId(),WM_APP+90,0,0)!=FALSE,"queue session revoke");
                    supervisor.Posture(DevicePosture::Laptop);step();
                    until(FeaturePhase::Dormant,true);
                    supervisor.Session(true);supervisor.Posture(DevicePosture::Slate);step();
                    Check(revoked&&supervisor.Starts()==3&&supervisor.Exits()==3&&!supervisor.HasChild(),"session revoke prevents restart");
                }
            }
            if(mode==L"normal")Check(journal.ClearForStart(),"all normal exits clear marker");
            else{SupervisorPendingExit restart(marker);Check(!restart.ClearForStart()&&!restart.Begin(),"failed exit marker blocks new live generation");}
            fixture.Replace("{}");Change(watch,S::Disabled);
        };
        {
            Sandbox mode;mode.Replace(R"({"RunOnlyInTabletMode":true})");
            CoreConfigWatch observed(mode.file);Check(observed.Start(),"mode watch");
            SupervisorPendingExit journal(mode.dir/L"mode.v1");
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal,0,true);
            Check(supervisor.Authorize(true,true),"mode authorize");supervisor.Posture(DevicePosture::Slate);
            auto pump=[](){return true;};
            auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--config-fixture",L"normal");};
            auto verify=[](const RestrictedChild& child){return child.TransportHealthy()&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT;};
            auto until=[&](auto done){
                const auto end=GetTickCount64()+6000;
                while(!done()){
                    const auto now=GetTickCount64();Check(now<end&&supervisor.Phase()!=FeaturePhase::Blocked,"mode deadline");
                    Check(supervisor.Step(DWORD(end-now),pump,launch,verify),"mode step");
                }
            };
            until([&]{return supervisor.Phase()==FeaturePhase::Active;});
            mode.Replace("{}");until([&]{return supervisor.ModeExitRequested();});
            mode.Replace(R"({"RunOnlyInTabletMode":true})");
            until([&]{return !supervisor.HasChild();});
            Check(supervisor.Step(0,pump,launch,verify)&&supervisor.ModeExitRequested()&&supervisor.Starts()==1&&supervisor.Exits()==1&&journal.ClearForStart(),"mode off is sticky; clean stop only, no restart");
        }
        {
            Sandbox mode;mode.Replace(R"({"RunOnlyInTabletMode":true})");
            Check(ResidentRestoreJournalsClear(mode.dir),"clean restore directory");
            const auto recovery=mode.dir/L"taskbar-restore.txt";
            HANDLE marker=CreateFileW(recovery.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            Check(marker!=INVALID_HANDLE_VALUE&&CloseHandle(marker)&&!ResidentRestoreJournalsClear(mode.dir),"restore marker blocks successor");
            Check(DeleteFileW(recovery.c_str())&&ResidentRestoreJournalsClear(mode.dir),"fixture restore marker removed");
            const auto side=mode.dir/L"side-edge-restore.json";
            auto sideWrite=[&](std::string_view value){
                winrt::handle h{CreateFileW(side.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr)};
                DWORD n{};Check(bool(h)&&WriteFile(h.get(),value.data(),DWORD(value.size()),&n,nullptr)&&n==value.size(),"side fixture write");
            };
            sideWrite("{}");Check(ResidentRestoreJournalsClear(mode.dir),"verified empty side ledger accepted");
            sideWrite("{\"Left_Edgy_Enabled\":0}");Check(!ResidentRestoreJournalsClear(mode.dir),"owned side state blocks");
            sideWrite("");Check(!ResidentRestoreJournalsClear(mode.dir),"truncated ledger blocks");
            sideWrite("{}\n");Check(!ResidentRestoreJournalsClear(mode.dir),"unknown ledger format blocks");
            sideWrite("{}");{
                winrt::handle h{CreateFileW(side.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
                Check(bool(h)&&!ResidentRestoreJournalsClear(mode.dir),"locked ledger blocks");
            }
            Check(DeleteFileW(side.c_str())&&ResidentRestoreJournalsClear(mode.dir),"side fixture removed");
            const auto writerPath=mode.dir/L"settings.json.writer.lock";
            HANDLE fixtureWriter=CreateFileW(writerPath.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            Check(fixtureWriter!=INVALID_HANDLE_VALUE&&!ResidentWriterAvailable(mode.dir),"active writer blocks successor");
            Check(CloseHandle(fixtureWriter)&&ResidentWriterAvailable(mode.dir),"writer release readback");
            std::wstring names=L"Local\\TouchToys.Detached.Readback.Test."+std::to_wstring(GetCurrentProcessId());
            const auto instance=names+L".instance",input=names+L".input";
            Check(ResidentNamedOwnersAbsent(instance.c_str(),input.c_str()),"isolated owner names absent");
            HANDLE held=CreateMutexW(nullptr,FALSE,instance.c_str());
            Check(held&&!ResidentNamedOwnersAbsent(instance.c_str(),input.c_str()),"instance owner blocks successor");
            Check(CloseHandle(held),"fixture mutex closed");
            held=CreateEventW(nullptr,TRUE,FALSE,input.c_str());
            Check(held&&!ResidentNamedOwnersAbsent(instance.c_str(),input.c_str()),"edge owner blocks successor");
            Check(CloseHandle(held)&&ResidentNamedOwnersAbsent(instance.c_str(),input.c_str()),"owner release readback");
            CoreConfigWatch observed(mode.file);Check(observed.Start(),"detached watch");
            SupervisorPendingExit journal(mode.dir/L"detached.v1");
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal,0,true,true);
            Check(supervisor.Authorize(true,true),"detached authorize");
            bool launched=false;
            auto pump=[](){return true;};
            auto launch=[&](RestrictedChild&){launched=true;return false;};
            auto verify=[](const RestrictedChild&){return false;};
            supervisor.Posture(DevicePosture::Laptop);
            Check(supervisor.Step(0,pump,launch,verify)&&!supervisor.DetachedStartRequested(),"detached stays dormant in laptop");
            supervisor.Posture(DevicePosture::Slate);
            Check(supervisor.Step(0,pump,launch,verify)&&supervisor.DetachedStartRequested()&&
                !launched&&!supervisor.HasChild()&&supervisor.Starts()==0&&journal.ClearForStart(),
                "detached production decision starts no supervised child and no journal");
        }
        for(const auto mode:{L"normal",L"no-ack",L"unsolicited"}){
            Sandbox attempt;attempt.Replace(R"({"RunOnlyInTabletMode":true})");
            CoreConfigWatch observed(attempt.file);Check(observed.Start(),"exit request watch");
            SupervisorPendingExit journal(attempt.dir/L"exit-request.v1");
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal,0,true);
            Check(supervisor.Authorize(true,true),"exit request authorize");
            supervisor.Posture(DevicePosture::Slate);
            auto pump=[](){return true;};
            auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--exit-request-fixture",mode,GetCurrentProcess(),nullptr,true);};
            auto verify=[](const RestrictedChild& child){return child.TransportHealthy()&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT;};
            const auto end=GetTickCount64()+6000;
            do{
                const auto now=GetTickCount64();Check(now<end,"explicit exit deadline");
                Check(supervisor.Step(DWORD(end-now),pump,launch,verify),"explicit exit step");
            }while(!supervisor.Starts()||supervisor.HasChild());
            const bool clean=std::wstring_view(mode)==L"normal";
            Check(supervisor.ExplicitExitRequested()&&!supervisor.ModeExitRequested()&&supervisor.Exits()==1&&
                supervisor.Phase()==(clean?FeaturePhase::Dormant:FeaturePhase::Blocked)&&journal.ClearForStart()==clean,
                "explicit intent still requires cooperative stop and clean ACK");
            supervisor.Posture(DevicePosture::Slate);
            Check(supervisor.Step(0,pump,launch,verify)&&supervisor.Starts()==1&&!supervisor.HasChild(),"explicit exit never relaunches");
        }
        std::puts("PASS: inherited exit request, clean stop, no ACK and unsolicited exit refusal.");
        run(L"normal");run(L"no-ack");run(L"no-ready");run(L"slow-stop");
        if(!IsDebuggerPresent())run(L"close-fault"); // CloseHandle can raise under a debugger.
        {
            Sandbox attempt;attempt.Replace(R"({"RunOnlyInTabletMode":true})");
            CoreConfigWatch observed(attempt.file);Check(observed.Start(),"settle watch");
            const auto marker=attempt.dir/L"settle.v1";
            struct Cleanup{std::filesystem::path path;~Cleanup(){DeleteFileW(path.c_str());}} cleanup{marker};
            SupervisorPendingExit journal(marker);
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal,1000);
            Check(supervisor.Authorize(true,true),"settle authorize");
            auto pump=[](){
                MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
                return true;
            };
            auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--config-fixture",L"normal");};
            auto verify=[](const RestrictedChild& child){return child.TransportHealthy()&&WaitForSingleObject(child.Process(),0)==WAIT_TIMEOUT;};
            auto step=[&](DWORD wait=0){Check(supervisor.Step(wait,pump,launch,verify),"settle step");};
            auto until=[&](FeaturePhase phase){
                const auto end=GetTickCount64()+6000;
                while(supervisor.Phase()!=phase){
                    const auto now=GetTickCount64();Check(now<end&&supervisor.Phase()!=FeaturePhase::Blocked,"settle deadline");
                    step(DWORD(end-now));
                }
            };
            supervisor.Posture(DevicePosture::Laptop);step();
            supervisor.Posture(DevicePosture::Slate);step();
            Check(!supervisor.HasChild()&&journal.ClearForStart(),"no early child or marker");
            supervisor.Posture(DevicePosture::Laptop);step();
            Check(!supervisor.HasChild()&&journal.ClearForStart(),"short slate cancelled");
            supervisor.Posture(DevicePosture::Slate);step();
            supervisor.Posture(DevicePosture::Slate,true);step(); // batched/repeated notification
            const auto since=GetTickCount64();
            Check(!supervisor.HasChild(),"same final posture notification resets settling");
            until(FeaturePhase::Active);
            Check(supervisor.Starts()==1&&GetTickCount64()-since>=950,"stable slate launches once after deadline");
            supervisor.Posture(DevicePosture::Laptop);step();
            Check(supervisor.Phase()==FeaturePhase::Stopping||supervisor.Phase()==FeaturePhase::Dormant,"laptop stop not delayed");
            until(FeaturePhase::Dormant);
            supervisor.Posture(DevicePosture::Slate);step();
            supervisor.Session(false);step();supervisor.Session(true);step();
            Check(!supervisor.HasChild()&&supervisor.Starts()==1&&supervisor.Exits()==1&&journal.ClearForStart(),"revocation cancels pending start");
        }
        {
            Sandbox attempt;attempt.Replace(R"({"RunOnlyInTabletMode":true})");
            CoreConfigWatch observed(attempt.file);Check(observed.Start(),"failed launch watch");
            SupervisorPendingExit journal(attempt.dir/L"pending.v1");
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal);
            Check(supervisor.Authorize(true,true),"failed launch authorize");
            supervisor.Posture(DevicePosture::Slate);
            auto pump=[](){return true;};
            auto fail=[&](RestrictedChild& child){
                return child.Start((attempt.dir/L"absent.exe").wstring(),L"--config-fixture");
            };
            auto verify=[](const RestrictedChild&){return false;};
            Check(supervisor.Step(0,pump,fail,verify)&&supervisor.Phase()==FeaturePhase::Blocked&&
                !supervisor.HasChild()&&supervisor.Starts()==0&&journal.ClearForStart(),"failed CreateProcess clears own unstarted marker");
        }
        {
            Sandbox attempt;attempt.Replace(R"({"RunOnlyInTabletMode":true})");
            CoreConfigWatch observed(attempt.file);Check(observed.Start(),"ready race watch");
            SupervisorPendingExit journal(attempt.dir/L"pending.v1");
            ConfiguredSupervisor supervisor(observed,3000,3000,&journal);
            Check(supervisor.Authorize(true,true),"ready race authorize");
            supervisor.Posture(DevicePosture::Slate);
            bool revoke=false,delivered=false;
            auto pump=[&]{if(revoke){supervisor.Session(false);delivered=true;}return true;};
            auto launch=[&](RestrictedChild& child){return child.Start(exe,L"--config-fixture",L"normal");};
            auto verify=[&](const RestrictedChild&){revoke=true;return true;};
            auto end=GetTickCount64()+5000;
            do{
                Check(GetTickCount64()<end,"ready race deadline");
                Check(supervisor.Step(1000,pump,launch,verify),"ready race step");
                Check(supervisor.Phase()!=FeaturePhase::Active,"revocation wins over ready");
            }while(!delivered||supervisor.HasChild());
            Check(supervisor.Starts()==1&&supervisor.Exits()==1&&journal.ClearForStart(),"ready race clean stop");
        }
        {
            Sandbox parent;Sandbox other(parent.dir);other.Replace("{}");
            CoreConfigWatch identity(other.file);Check(identity.Start()&&Stable(identity)==S::Disabled,"directory identity start");
            auto sibling=other.dir;sibling+=L".sibling";
            Check(CreateDirectoryW(sibling.c_str(),nullptr)!=FALSE,"unrelated sibling directory");
            struct RemoveSibling{std::filesystem::path path;~RemoveSibling(){RemoveDirectoryW(path.c_str());}} cleanup{sibling};
            Check(WaitForSingleObject(identity.ParentEvent(),3000)==WAIT_OBJECT_0,"unrelated parent event delivered");
            const auto readBefore=identity.Reads();
            Check(identity.RefreshNotification()==S::Disabled&&identity.Reads()==readBefore,"parent-only change reuses stable snapshot");
            other.Replace(R"({"RunOnlyInTabletMode":true})");
            Check(WaitForSingleObject(identity.Event(),3000)==WAIT_OBJECT_0,"actual config change delivered");
            const auto changed=identity.RefreshNotification();
            Check((changed==S::Enabled||changed==S::Pending)&&identity.Reads()==readBefore+1,"file notification reads new settings");
            Check(Stable(identity)==S::Enabled,"file notification converges to updated setting");
            const auto explicitBefore=identity.Reads();
            Check(identity.Refresh()==S::Enabled&&identity.Reads()==explicitBefore+1,"explicit refresh always reads");
            auto moved=other.dir; moved+=L".moved";
            Check(MoveFileExW(other.dir.c_str(),moved.c_str(),0)!=FALSE,"rename watched directory");
            struct Restore{std::filesystem::path from,to;~Restore(){RemoveDirectoryW(to.c_str());MoveFileExW(from.c_str(),to.c_str(),0);}} restore{moved,other.dir};
            Check(CreateDirectoryW(other.dir.c_str(),nullptr)!=FALSE,"replace directory");
            Check(WaitForSingleObject(identity.ParentEvent(),3000)==WAIT_OBJECT_0,"parent change delivered");
            Check(identity.RefreshNotification()==S::Unavailable&&!identity.Event(),"directory replacement sticky unavailable");
        }
        {
            GUID guid{};Check(SUCCEEDED(CoCreateGuid(&guid)),"guard guid");
            wchar_t id[40]{};Check(StringFromGUID2(guid,id,40)>0,"guard name");
            const std::wstring name=std::wstring(L"Local\\TouchToys.Core.Guard.Test.")+id;
            winrt::handle release{CreateEventW(nullptr,TRUE,FALSE,(name+L".release").c_str())};
            Check(bool(release),"guard release event");
            struct Unblock{HANDLE h;~Unblock(){SetEvent(h);}} unblock{release.get()};
            const auto marker=fixture.dir/L"crashed-owner.v1";
            struct Cleanup{std::filesystem::path path;~Cleanup(){DeleteFileW(path.c_str());}} cleanup{marker};
            RestrictedChild owner;
            Check(owner.Start(exe,L"--config-fixture",L"guard-owner "+name+L" \""+marker.wstring()+L"\"")&&
                WaitForSingleObject(owner.ReadyEvent(),4000)==WAIT_OBJECT_0,"owner and descendant ready");
            auto occupied=[&]{
                SetLastError(ERROR_SUCCESS);
                winrt::handle candidate{CreateMutexW(nullptr,FALSE,name.c_str())};
                const auto error=GetLastError();
                Check(bool(candidate),"candidate reservation");
                return error==ERROR_ALREADY_EXISTS;
            };
            Check(occupied(),"live owner prevents another reservation");
            Check(owner.RequestStop()&&WaitForSingleObject(owner.Process(),3000)==WAIT_OBJECT_0,"owner abrupt exit");
            bool clean{};DWORD code{};
            Check(owner.Reap(clean,&code)&&!clean&&code==7,"owner crash without ack");
            Check(occupied(),"orphan descendant retains reservation after owner death");
            Check(SetEvent(release.get())!=FALSE,"allow descendant exit");
            const auto end=GetTickCount64()+4000;
            while(occupied()){Check(GetTickCount64()<end,"reservation not released after descendant exit");Sleep(10);}
            Check(!occupied(),"reservation available only after descendant handle released");
            SupervisorPendingExit restart(marker);
            Check(!restart.ClearForStart()&&!restart.Begin(),"both processes gone but generation journal remains until feature recovery");
        }
        {
            winrt::handle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            winrt::handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            winrt::handle clean{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
            winrt::handle owner{OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,GetCurrentProcessId())};
            Check(stop&&ready&&clean&&owner,"duplicate transport source handles");
            auto text=[](HANDLE h){return std::to_wstring(reinterpret_cast<uintptr_t>(h));};
            const std::array<std::wstring,7> storage{std::to_wstring(GetCurrentProcessId()),text(stop.get()),text(ready.get()),text(clean.get()),text(owner.get()),L"0",L"0"};
            const std::array<std::wstring_view,7> args{storage[0],storage[1],storage[2],storage[3],storage[4],storage[5],storage[6]};
            ChildHandleTransport transport;
            Check(DuplicateChildTransport(args,transport),"duplicate child handles from same-user parent");
            Check(transport.lifecycle.Valid()&&GetProcessId(transport.lifecycle.owner)==GetCurrentProcessId(),"duplicated child handles retain explicit inherit allowlist");
            Check(SetEvent(transport.lifecycle.ready)&&WaitForSingleObject(ready.get(),0)==WAIT_OBJECT_0,"duplicated ready handle addresses parent event");
            for(HANDLE h:{transport.lifecycle.stop,transport.lifecycle.ready,transport.lifecycle.clean,transport.lifecycle.owner})if(h)CloseHandle(h);
        }        std::puts("CORE_CONFIG_WATCH_OK");
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"CoreConfigWatch: %s\n",e.what());return 5;}
}
