#include "exclusive_resident_transfer.h"
#include <iostream>
#include <string>
#include <vector>
using namespace touchtoys::app;
namespace {
struct Handle { HANDLE value{}; ~Handle(){if(value)CloseHandle(value);} };
int Child(const wchar_t* base,const wchar_t* mode){
    const std::wstring n=base;
    Handle lease{OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,(n+L".lease").c_str())};
    Handle ready{OpenEventW(EVENT_MODIFY_STATE,FALSE,(n+L".ready").c_str())};
    Handle clean{OpenEventW(EVENT_MODIFY_STATE,FALSE,(n+L".clean").c_str())};
    Handle finish{OpenEventW(SYNCHRONIZE,FALSE,(n+L".finish").c_str())};
    if(!lease.value||!ready.value||!clean.value||!finish.value||
       WaitForSingleObject(lease.value,0)!=WAIT_OBJECT_0)return 9;
    const std::wstring m=mode;
    if(m!=L"no-ack"&&!SetEvent(clean.value))return 9;
    if(!SetEvent(ready.value)||WaitForSingleObject(finish.value,5000)!=WAIT_OBJECT_0)return 9;
    if(m!=L"abandoned"&&!ReleaseMutex(lease.value))return 9;
    return m==L"failure"?4:0;
}
bool Case(const std::wstring& mode,ResidentTransferResult expected,unsigned index){
    const std::wstring n=L"Local\\TouchToys.ExclusiveTransfer.Test."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(index);
    const std::wstring leaseName=n+L".lease";
    Handle keep{CreateMutexW(nullptr,FALSE,leaseName.c_str())};
    Handle ready{CreateEventW(nullptr,TRUE,FALSE,(n+L".ready").c_str())};
    Handle clean{CreateEventW(nullptr,TRUE,FALSE,(n+L".clean").c_str())};
    Handle finish{CreateEventW(nullptr,TRUE,FALSE,(n+L".finish").c_str())};
    if(!keep.value||!ready.value||!clean.value||!finish.value)return false;
    wchar_t exe[32768]{};
    if(!GetModuleFileNameW(nullptr,exe,32768))return false;
    std::wstring cmd=L"\""+std::wstring(exe)+L"\" --fixture \""+n+L"\" "+mode;
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return false;
    Handle process{pi.hProcess},thread{pi.hThread};
    ExclusiveResidentTransfer successor(leaseName.c_str());
    HANDLE waits[]{process.value,ready.value};
    const bool started=WaitForMultipleObjects(2,waits,FALSE,5000)==WAIT_OBJECT_0+1;
    const bool early=started&&successor.AcquireAfterExit(process.value,clean.value,10)==ResidentTransferResult::Timeout&&!successor.OwnsLease();
    SetEvent(finish.value);
    const auto result=successor.AcquireAfterExit(process.value,clean.value,5000);
    // A second candidate cannot claim the held lease, even after the exact
    // predecessor has exited and the generation clean event is signaled.
    bool duplicate=true;
    if(result==ResidentTransferResult::Acquired){
        DWORD otherResult=0;
        struct Context {const wchar_t* name;HANDLE old,clean;DWORD* result;};
        Context ctx{leaseName.c_str(),process.value,clean.value,&otherResult};
        Handle contender{CreateThread(nullptr,0,[](void* p)->DWORD{
            auto& c=*static_cast<Context*>(p);
            ExclusiveResidentTransfer other(c.name);
            *c.result=other.AcquireAfterExit(c.old,c.clean,100)==ResidentTransferResult::Busy?1:2;
            return 0;
        },&ctx,0,nullptr)};
        duplicate=contender.value&&WaitForSingleObject(contender.value,INFINITE)==WAIT_OBJECT_0&&otherResult==1;
    }
    const bool ok=early&&result==expected&&successor.OwnsLease()==(expected==ResidentTransferResult::Acquired)&&duplicate;
    std::wcout<<mode<<L": "<<(ok?L"PASS":L"FAIL")<<L" result="<<static_cast<int>(result)<<L" early="<<early<<L" duplicate="<<duplicate<<L"\n";
    return ok;
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==4&&std::wstring(argv[1])==L"--fixture")return Child(argv[2],argv[3]);
    if(argc!=1)return 2;
    bool ok=true;
    ok=Case(L"normal",ResidentTransferResult::Acquired,1)&&ok;
    ok=Case(L"no-ack",ResidentTransferResult::Unconfirmed,2)&&ok;
    ok=Case(L"failure",ResidentTransferResult::Unconfirmed,3)&&ok;
    ok=Case(L"abandoned",ResidentTransferResult::Abandoned,4)&&ok;
    ok=Case(L"normal",ResidentTransferResult::Acquired,5)&&ok;
    return ok?0:1;
}