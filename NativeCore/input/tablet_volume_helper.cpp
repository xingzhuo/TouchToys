#include <initguid.h>
#include "tablet_device_identity.h"
#include "tablet_recovery.h"
#include "tablet_volume_client.h"
#include "tablet_lease_lifecycle.h"
#include "tablet_lease_status.h"
#include "desktop_gate.h"
#include <shellapi.h>
#include <memory>
#include <cwchar>
#include <cstdlib>
#include <limits>
using namespace touchtoys::input;
namespace {
struct Handle {
    HANDLE h{};
    explicit Handle(HANDLE value=nullptr):h(value){}
    ~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    Handle(const Handle&)=delete;
    explicit operator bool()const noexcept{return h&&h!=INVALID_HANDLE_VALUE;}
};
bool SameUser(HANDLE owner){
    Handle a,b;HANDLE raw{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw))return false;a.h=raw;
    if(!OpenProcessToken(owner,TOKEN_QUERY,&raw))return false;b.h=raw;
    auto read=[](HANDLE h){
        DWORD bytes{};GetTokenInformation(h,TokenUser,nullptr,0,&bytes);
        if(!bytes||bytes>65536)return std::vector<BYTE>{};
        std::vector<BYTE> data(bytes);
        if(!GetTokenInformation(h,TokenUser,data.data(),bytes,&bytes))data.clear();
        return data;
    };
    auto x=read(a.h),y=read(b.h);
    return !x.empty()&&!y.empty()&&EqualSid(reinterpret_cast<TOKEN_USER*>(x.data())->User.Sid,reinterpret_cast<TOKEN_USER*>(y.data())->User.Sid);
}
bool VerifyOwner(HANDLE owner,DWORD pid,uint64_t creation){
    DWORD session{},ownSession{};
    if(!ProcessIdToSessionId(pid,&session)||!ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)||session!=ownSession||!SameUser(owner))return false;
    FILETIME start{},exit{},kernel{},user{};
    if(!GetProcessTimes(owner,&start,&exit,&kernel,&user))return false;
    const auto time=(uint64_t(start.dwHighDateTime)<<32)|start.dwLowDateTime;
    if(time!=creation)return false;
    std::wstring image(32768,L'\0'),self(32768,L'\0');DWORD length=DWORD(image.size());
    if(!QueryFullProcessImageNameW(owner,0,image.data(),&length))return false;image.resize(length);
    length=GetModuleFileNameW(nullptr,self.data(),DWORD(self.size()));if(!length||length>=self.size())return false;self.resize(length);
    const auto slash=self.find_last_of(L"\\/");
    if(slash==std::wstring::npos)return false;
    if(!TabletIdEqual(image,self.substr(0,slash+1)+L"TouchToysNative.exe"))return false;
    // Independently check both images with the original, unelevated owner's
    // effective ACL rights. An unsigned development build is never elevated.
    TabletTrustedImage caller(image),helper(self);
    return caller.Verify(image,owner)&&helper.Verify(self,owner);
}
class Device {
    std::wstring reader_;
    TabletValidatedTarget target_;
    TabletMutationIntent intent_;
public:
    Device(std::wstring reader,TabletValidatedTarget target,HANDLE intent):reader_(std::move(reader)),target_(std::move(target)),intent_(intent){}
    bool Disable(){
        auto fresh=ValidateTabletVolumeTarget(reader_,target_.instance);
        if(!fresh||!TabletIdEqual(fresh->parent,target_.parent))return false;
        auto node=TabletLocateNode(target_.instance);
        // No CM_DISABLE_PERSIST: never request a reboot-persistent disable.
        if(!node)return false;
        if(!intent_.Mark())return false;
        if(CM_Disable_DevNode(*node,CM_DISABLE_UI_NOT_OK)!=CR_SUCCESS)return false;
        // A successful request alone is not proof of suppression. Verify
        // the exact devnode reached the disabled state or roll back.
        for(unsigned i=0;i<5;++i){
            auto current=TabletLocateNode(target_.instance);
            if(current){
                auto info=ReadTabletDeviceIdentity(*current);
                ULONG status{},problem{};
                if(info&&TabletIdEqual(info->parent,target_.parent)&&info->hidClass&&info->consumerControl&&!info->systemControl&&
                    CM_Get_DevNode_Status(&status,&problem,*current,0)==CR_SUCCESS&&TabletDisabledStatus(status,problem))return true;
            }
            Sleep(100);
        }
        return false;
    }
    bool Enable(){return RecoverTabletVolumeTarget(target_,intent_);}
};
bool Number(std::wstring_view value,uint64_t& out){
    if(value.empty()||value.size()>20)return false;
    out=0;for(auto c:value){if(c<L'0'||c>L'9'||out>(UINT64_MAX-uint64_t(c-L'0'))/10)return false;out=out*10+uint64_t(c-L'0');}
    return out!=0;
}
std::wstring SelfImage(){
    std::wstring path(32768,L'\0');auto n=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
    if(!n||n>=path.size())return {};path.resize(n);return path;
}
bool Elevated(HANDLE process){
    HANDLE raw{};if(!OpenProcessToken(process,TOKEN_QUERY,&raw))return false;
    Handle token(raw);TOKEN_ELEVATION elevation{};DWORD bytes{};
    return GetTokenInformation(token.h,TokenElevation,&elevation,sizeof(elevation),&bytes)&&elevation.TokenIsElevated;
}
bool VerifySupervisor(HANDLE supervisor){
    if(!supervisor||WaitForSingleObject(supervisor,0)!=WAIT_TIMEOUT||!SameUser(supervisor)||!Elevated(supervisor))return false;
    std::wstring image(32768,L'\0');DWORD n=DWORD(image.size());
    if(!QueryFullProcessImageNameW(supervisor,0,image.data(),&n))return false;image.resize(n);
    return TabletIdEqual(image,SelfImage());
}
struct LeaseArgs {
    std::wstring token,reader,target;
    DWORD pid{};uint64_t creation{};
};
std::optional<LeaseArgs> ParseArgs(wchar_t** argv){
    LeaseArgs args{argv[1],argv[4],argv[5]};
    uint64_t pid{};
    if(!ValidTabletLeaseToken(args.token)||!Number(argv[2],pid)||pid>MAXDWORD||!Number(argv[3],args.creation))return {};
    args.pid=DWORD(pid);return args;
}
constexpr wchar_t SupervisorMutex[]=L"Global\\TouchToys.TabletVolumeLease.v1";
constexpr wchar_t WorkerMutex[]=L"Global\\TouchToys.TabletVolumeWorker.v1";
struct Unlock{HANDLE h;~Unlock(){ReleaseMutex(h);}};
bool Acquire(HANDLE h){const auto result=WaitForSingleObject(h,0);return result==WAIT_OBJECT_0||result==WAIT_ABANDONED;}
int Worker(const LeaseArgs& args,HANDLE supervisor,HANDLE mutation,std::wstring_view expectedParent){
    if(!Elevated(GetCurrentProcess())||!VerifySupervisor(supervisor)||!TabletMutationIntent(mutation).Known())return 10;
    Handle mutex(CreateMutexW(nullptr,FALSE,WorkerMutex));
    if(!mutex||!Acquire(mutex.h))return 10;
    Unlock unlock{mutex.h};
    TabletLeaseStatusEvents status;if(!status.Open(args.token,false))return 10;
    Handle owner(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,args.pid));
    if(!owner||!VerifyOwner(owner.h,args.pid,args.creation))return 10;
    Handle stop(OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(args.token,L"stop").c_str()));
    Handle pause(OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(args.token,L"pause").c_str()));
    Handle pulse(OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(args.token,L"pulse").c_str()));
    if(!stop||!pause||!pulse)return 10;
    auto allowed=ValidateTabletVolumeTarget(args.reader,args.target);
    if(!allowed||!TabletIdEqual(allowed->parent,expectedParent)||WaitForSingleObject(owner.h,0)!=WAIT_TIMEOUT||WaitForSingleObject(stop.h,0)!=WAIT_TIMEOUT||
        WaitForSingleObject(supervisor,0)!=WAIT_TIMEOUT)return 10;
    Device device(args.reader,std::move(*allowed),mutation);
    TabletLeaseLifecycle lifecycle(GetTickCount64());DesktopGate desktop;
    TabletLeaseOutcome outcome=TabletLeaseOutcome::Failed;
    try{
        if(!status.Set(TabletLeaseStatus::Ready))return 10;
        for(;;){
            HANDLE waits[]{stop.h,owner.h,supervisor};
            const DWORD wait=WaitForMultipleObjects(3,waits,FALSE,50);
            outcome=lifecycle.Step(device,GetTickCount64(),WaitForSingleObject(pulse.h,0)==WAIT_OBJECT_0,
                wait==WAIT_TIMEOUT,wait!=WAIT_TIMEOUT,WaitForSingleObject(pause.h,0)==WAIT_OBJECT_0,desktop.CanInteract());
            status.Set(TabletLeaseStatus::Blocked,lifecycle.Attempted());
            if(outcome!=TabletLeaseOutcome::Running)break;
        }
    }catch(...){outcome=lifecycle.Finish(device,true);}
    status.Set(TabletLeaseStatus::Ready,false);status.Set(TabletLeaseStatus::Blocked,false);
    // Only supervisor publishes the terminal restoration acknowledgement.
    return outcome==TabletLeaseOutcome::Restored?0:outcome==TabletLeaseOutcome::RestoreFailed?6:5;
}
bool LaunchWorker(const LeaseArgs& args,HANDLE supervisor,HANDLE mutation,std::wstring_view expectedParent,PROCESS_INFORMATION& pi){
    auto self=SelfImage();if(self.empty())return false;
    auto command=TabletQuoteArg(self)+L" "+TabletLeaseArguments(args.token,args.pid,args.creation,args.reader,args.target)+
        L" --worker "+std::to_wstring(reinterpret_cast<uintptr_t>(supervisor))+L" "+std::to_wstring(reinterpret_cast<uintptr_t>(mutation))+L" "+TabletQuoteArg(expectedParent);
    if(command.size()>32760)return false;
    SIZE_T bytes{};InitializeProcThreadAttributeList(nullptr,1,0,&bytes);if(!bytes)return false;
    std::vector<BYTE> buffer(bytes);
    auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if(!InitializeProcThreadAttributeList(list,1,0,&bytes))return false;
    struct Cleanup{LPPROC_THREAD_ATTRIBUTE_LIST list;~Cleanup(){DeleteProcThreadAttributeList(list);}} cleanup{list};
    HANDLE inherited[]{supervisor,mutation};
    if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr))return false;
    STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=list;
    return CreateProcessW(self.c_str(),command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,
        nullptr,nullptr,&si.StartupInfo,&pi)!=FALSE;
}
int Supervise(const LeaseArgs& args){
    TabletLeaseStatusEvents status;if(!status.Open(args.token,false))return 3;
    auto fail=[&]{status.Set(TabletLeaseStatus::Restored);status.Set(TabletLeaseStatus::Failed);return 4;};
    if(!Elevated(GetCurrentProcess()))return fail();
    Handle owner(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,args.pid));
    if(!owner||!VerifyOwner(owner.h,args.pid,args.creation))return fail();
    Handle stop(OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(args.token,L"stop").c_str()));
    if(!stop)return fail();
    Handle mutex(CreateMutexW(nullptr,FALSE,SupervisorMutex));
    if(!mutex||!Acquire(mutex.h))return fail();
    Unlock unlock{mutex.h};
    // Reject if a worker from a dead supervisor is still unwinding.
    Handle workerMutex(CreateMutexW(nullptr,FALSE,WorkerMutex));
    if(!workerMutex||!Acquire(workerMutex.h))return fail();
    ReleaseMutex(workerMutex.h);
    auto allowed=ValidateTabletVolumeTarget(args.reader,args.target);
    if(!allowed||WaitForSingleObject(owner.h,0)!=WAIT_TIMEOUT||WaitForSingleObject(stop.h,0)!=WAIT_TIMEOUT)return fail();
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable),nullptr,TRUE};
    Handle mutation(CreateEventW(&inheritable,TRUE,FALSE,nullptr));
    Handle self(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,GetCurrentProcessId()));
    if(!mutation||!self)return fail();
    PROCESS_INFORMATION pi{};
    if(!LaunchWorker(args,self.h,mutation.h,allowed->parent,pi))return fail();
    Handle child(pi.hProcess),thread(pi.hThread);
    // Keep the global supervisor mutex until the worker has actually exited.
    // Never terminate a worker with a PnP operation in flight.
    if(WaitForSingleObject(child.h,INFINITE)!=WAIT_OBJECT_0){status.Set(TabletLeaseStatus::RestoreFailed);return 6;}
    DWORD exit=7;GetExitCodeProcess(child.h,&exit);
    status.Set(TabletLeaseStatus::Ready,false);status.Set(TabletLeaseStatus::Blocked,false);
    bool restored=false;
    try{restored=RecoverTabletVolumeTarget(*allowed,TabletMutationIntent(mutation.h));}catch(...){}
    if(!restored){status.Set(TabletLeaseStatus::RestoreFailed);return 6;}
    status.Set(TabletLeaseStatus::Restored);
    if(exit!=0){status.Set(TabletLeaseStatus::Failed);return 5;}
    return 0;
}
int Run(int argc,wchar_t** argv){
    if(argc!=6&&argc!=10)return 2;
    auto args=ParseArgs(argv);if(!args)return 2;
    if(argc==6)return Supervise(*args);
    uint64_t supervisor{},mutation{};
    if(std::wstring_view(argv[6])!=L"--worker"||!Number(argv[7],supervisor)||!Number(argv[8],mutation)||
        supervisor>UINTPTR_MAX||mutation>UINTPTR_MAX)return 2;
    return Worker(*args,reinterpret_cast<HANDLE>(uintptr_t(supervisor)),reinterpret_cast<HANDLE>(uintptr_t(mutation)),argv[9]);
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    if(!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))return 2;
    int argc{};auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 2;
    struct Free{wchar_t** p;~Free(){LocalFree(p);}} free{argv};
    try{return Run(argc,argv);}catch(...){return 7;}
}