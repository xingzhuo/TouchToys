#pragma once
#include "supervisor_lifecycle.h"
#include "formal_role_activation.h"
#include <string>
#include <appmodel.h>
#include <shellapi.h>
namespace touchtoys::app {
// Transport only. The caller must verify the executable and command before
// calling Start. This grants no input or other feature authorization.
class RestrictedChild {
    bool transportFault_{},parentClean_{};
    struct Handle{
        bool& fault;
        HANDLE h{};
        explicit Handle(bool& f,HANDLE value=nullptr):fault(f),h(value){}
        Handle(const Handle&)=delete;
        Handle& operator=(const Handle&)=delete;
        ~Handle(){Reset();}
        void Reset(HANDLE value=nullptr)noexcept{if(h&&!CloseHandle(h))fault=true;h=value;}
        HANDLE Release()noexcept{auto value=h;h=nullptr;return value;}
        explicit operator bool()const noexcept{return h!=nullptr;}
    };
    struct AttributeList{
        bool& fault;
        LPPROC_THREAD_ATTRIBUTE_LIST data{};
        bool initialized{};
        explicit AttributeList(bool& f,DWORD attributes):fault(f){
            SIZE_T bytes{};InitializeProcThreadAttributeList(nullptr,attributes,0,&bytes);
            if(bytes)data=static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(),0,bytes));
            if(data)initialized=InitializeProcThreadAttributeList(data,attributes,0,&bytes)!=FALSE;
        }
        ~AttributeList(){if(initialized)DeleteProcThreadAttributeList(data);if(data&&!HeapFree(GetProcessHeap(),0,data))fault=true;}
    };
    Handle stop_{transportFault_},ready_{transportFault_},clean_{transportFault_},child_{transportFault_},exitRequest_{transportFault_};
    Handle peerStop_{transportFault_},peerReady_{transportFault_},peerClean_{transportFault_},peerOwner_{transportFault_},peerReservation_{transportFault_},peerExitRequest_{transportFault_};
    uint64_t created_{};
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    Handle formalMapping_{transportFault_};
    bool StartFormalHostToCore(const std::wstring& image,std::wstring_view flag,
                                Handle& stop,Handle& ready,Handle& clean,const std::array<HANDLE,4>& allowed){
        GUID id{};wchar_t nonce[39]{};
        if(FAILED(CoCreateGuid(&id))||StringFromGUID2(id,nonce,_countof(nonce))!=39)return false;
        const auto name=FormalRoleHandoffName(nonce);
        Handle mapping(transportFault_,CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FormalRoleHandoffRecord),name.c_str()));
        if(!mapping||GetLastError()==ERROR_ALREADY_EXISTS)return false;
        auto v=static_cast<FormalRoleHandoffRecord*>(MapViewOfFile(mapping.h,FILE_MAP_WRITE,0,0,sizeof(FormalRoleHandoffRecord)));
        if(!v)return false;
        struct View{FormalRoleHandoffRecord* v;~View(){UnmapViewOfFile(v);}} view{v};
        PROCESS_INFORMATION pi{};
        if(!ActivateFormalRole(SupervisorRole::Core,std::wstring(flag)+L" "+std::wstring(FormalBrokerHandoffFlag)+L" "+nonce,image,PROCESS_DUP_HANDLE,pi)){
            InterlockedExchange(&v->state,-1);return false;
        }
        child_.Reset(pi.hProcess);++created_;
        stop_.Reset(stop.Release());ready_.Reset(ready.Release());clean_.Reset(clean.Release());
        v->hostPid=GetCurrentProcessId();v->corePid=pi.dwProcessId;
        HANDLE* target[]{&v->stop,&v->ready,&v->clean,&v->owner};
        for(size_t i=0;i<allowed.size();++i){
            if(!DuplicateHandle(GetCurrentProcess(),allowed[i],child_.h,target[i],0,TRUE,DUPLICATE_SAME_ACCESS)){
                InterlockedExchange(&v->state,-1);return false;
            }
        }
        formalMapping_.Reset(mapping.Release());
        InterlockedExchange(&v->state,1);
        return !transportFault_;
    }
#endif
    static bool Inherit(HANDLE source,DWORD access,HANDLE& out)noexcept{
        return DuplicateHandle(GetCurrentProcess(),source,GetCurrentProcess(),&out,access,TRUE,0)!=FALSE;
    }
    static std::wstring Text(HANDLE h){return std::to_wstring(reinterpret_cast<uintptr_t>(h));}
public:
    // Host (UIAccess=true) -> Core (UIAccess=false): use CreateProcessW.
    // The ShellExecuteEx open verb is reserved for the reverse Core -> Host
    // transition, where Windows must honor the Host's signed UIAccess manifest.
    // Core is an ordinary asInvoker process; routing this launch through the
    // Shell broker adds a cancellable activation dependency without benefit.
    // No handles are inherited in either packaged or unpackaged mode.
    static bool StartVerifiedNonUiAccessNoInherit(const std::wstring& image,const std::wstring& arguments,PROCESS_INFORMATION& pi){
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
        return ActivateFormalRole(SupervisorRole::Core,arguments,image,0,pi);
#endif
        pi={};
        UINT32 length{};
        const auto status=GetCurrentPackageFullName(&length,nullptr);
        if(status!=APPMODEL_ERROR_NO_PACKAGE&&status!=ERROR_INSUFFICIENT_BUFFER){
            SetLastError(static_cast<DWORD>(status));
            return false;
        }
        auto directory=image;
        const auto slash=directory.find_last_of(L"\\/");
        if(slash!=std::wstring::npos)directory.resize(slash);else directory.clear();
        std::wstring command=L"\""+image+L"\"";
        if(!arguments.empty()){command.push_back(L' ');command+=arguments;}
        const auto workingDirectory=directory.empty()?nullptr:directory.c_str();
        if(status==APPMODEL_ERROR_NO_PACKAGE){
            STARTUPINFOW si{};si.cb=sizeof(si);
            return CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,0,
                nullptr,workingDirectory,&si,&pi)!=FALSE;
        }
        bool fault{};
        AttributeList attrs(fault,1);
        DWORD policy=PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_OVERRIDE;
        if(!attrs.initialized||!UpdateProcThreadAttribute(attrs.data,0,
            PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,&policy,sizeof(policy),nullptr,nullptr))return false;
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs.data;
        return CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,
            EXTENDED_STARTUPINFO_PRESENT,nullptr,workingDirectory,&si.StartupInfo,&pi)!=FALSE;
    }
    // Core (UIAccess=false) -> Host (UIAccess=true): the normal Shell open
    // verb is required so Windows honors the Host's signed UIAccess manifest.
    // This is intentionally distinct from the direct Host -> Core launch path.
    static bool StartVerifiedUiAccessNoInherit(const std::wstring& image,const std::wstring& arguments,PROCESS_INFORMATION& pi){
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
        return ActivateFormalRole(SupervisorRole::Host,arguments,image,0,pi);
#endif
        pi={};
        UINT32 length{};
        const auto status=GetCurrentPackageFullName(&length,nullptr);
        if(status==APPMODEL_ERROR_NO_PACKAGE){
            auto directory=image;
            const auto slash=directory.find_last_of(L"\\/");
            if(slash!=std::wstring::npos)directory.resize(slash);else directory.clear();
            SHELLEXECUTEINFOW execute{};
            execute.cbSize=sizeof(execute);
            execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
            execute.lpVerb=L"open";
            execute.lpFile=image.c_str();
            execute.lpParameters=arguments.empty()?nullptr:arguments.c_str();
            execute.lpDirectory=directory.empty()?nullptr:directory.c_str();
            execute.nShow=SW_SHOWNORMAL;
            if(!ShellExecuteExW(&execute))return false;
            if(!execute.hProcess){SetLastError(ERROR_INVALID_HANDLE);return false;}
            const DWORD processId=GetProcessId(execute.hProcess);
            if(!processId){const DWORD error=GetLastError();CloseHandle(execute.hProcess);SetLastError(error?error:ERROR_INVALID_HANDLE);return false;}
            pi.hProcess=execute.hProcess;
            pi.dwProcessId=processId;
            return true;
        }
        if(status!=ERROR_INSUFFICIENT_BUFFER)return false;
        bool fault{};
        AttributeList attrs(fault,1);
        DWORD policy=PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_OVERRIDE;
        if(!attrs.initialized||!UpdateProcThreadAttribute(attrs.data,0,
            PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,&policy,sizeof(policy),nullptr,nullptr))return false;
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs.data;
        std::wstring command=L"\""+image+L"\"";
        if(!arguments.empty()){command.push_back(L' ');command+=arguments;}
        return CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,
            EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&si.StartupInfo,&pi)!=FALSE;
    }
    ~RestrictedChild(){if(!parentClean_&&child_&&stop_&&!SetEvent(stop_.h))transportFault_=true;}
    bool TransportHealthy()const noexcept{return !transportFault_;}
    bool Start(const std::wstring& image,std::wstring_view flag,std::wstring_view suffix={},
               HANDLE watched=GetCurrentProcess(),HANDLE reservation=nullptr,bool allowExitRequest=false,bool parentClean=false){
        if(transportFault_||child_||image.empty()||flag.empty()||!watched||(parentClean&&allowExitRequest))return false;
        parentClean_=parentClean;
        const bool launched=StartImpl(image,flag,suffix,watched,reservation,allowExitRequest);
        // Locals and inherited handles have been released before this check.
        // A successfully created child remains tracked even on cleanup fault.
        if(transportFault_&&child_&&!parentClean_)RequestStop();
        return launched&&!transportFault_;
    }
private:
    bool StartImpl(const std::wstring& image,std::wstring_view flag,std::wstring_view suffix,HANDLE watched,HANDLE reservation,bool allowExitRequest){
        auto slash=image.find_last_of(L'\\');if(slash==image.npos)return false;
        auto directory=image.substr(0,slash);
        // Stage handles locally; failed launches leave no retained events.
        Handle stop(transportFault_,CreateEventW(nullptr,TRUE,FALSE,nullptr));
        Handle ready(transportFault_,CreateEventW(nullptr,TRUE,FALSE,nullptr));
        Handle clean(transportFault_,CreateEventW(nullptr,TRUE,FALSE,nullptr));
        Handle exitRequest(transportFault_,allowExitRequest?CreateEventW(nullptr,TRUE,FALSE,nullptr):nullptr),exitPeer(transportFault_);
        Handle stopPeer(transportFault_),readyPeer(transportFault_),cleanPeer(transportFault_),owner(transportFault_),reservationPeer(transportFault_);
        if(!stop||!ready||!clean||
            !Inherit(stop.h,SYNCHRONIZE,stopPeer.h)||
            !Inherit(ready.h,SYNCHRONIZE|EVENT_MODIFY_STATE,readyPeer.h)||
            !Inherit(clean.h,parentClean_?SYNCHRONIZE:SYNCHRONIZE|EVENT_MODIFY_STATE,cleanPeer.h)||
            !Inherit(watched,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,owner.h)||
            (reservation&&!Inherit(reservation,SYNCHRONIZE,reservationPeer.h))||
            (allowExitRequest&&(!exitRequest||!Inherit(exitRequest.h,SYNCHRONIZE|EVENT_MODIFY_STATE,exitPeer.h))))return false;
        UINT32 packageLength{};
        const auto packageStatus=GetCurrentPackageFullName(&packageLength,nullptr);
        const bool packaged=packageStatus==ERROR_INSUFFICIENT_BUFFER;
        if(!packaged&&packageStatus!=APPMODEL_ERROR_NO_PACKAGE)return false;
        bool useFormalHostBroker=false;
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
        if(!packaged)return false;
        if(flag==ResidentHandoffFlag||flag==ManualResidentHandoffFlag){
            if(!parentClean_||allowExitRequest||reservation||!suffix.empty())return false;
            return StartFormalHostToCore(image,flag,stop,ready,clean,{stopPeer.h,readyPeer.h,cleanPeer.h,owner.h});
        }
        useFormalHostBroker=flag==DetachedOriginalHostFlag;
#endif
        // Desktop Bridge normally breaks children out of the package runtime.
        // Keep the verified packaged child inside that runtime, retaining the
        // original allowlist and least-privilege inherited handles.
        AttributeList attrs(transportFault_,packaged?2:1);
        // A wait-only reference to the supervisor reservation can survive an
        // abrupt owner exit. The child keeps it until OS process teardown;
        // it receives no ownership or release authority and needs no argv.
        HANDLE list[6]{stopPeer.h,readyPeer.h,cleanPeer.h,owner.h};
        size_t listCount=4;
        if(reservation)list[listCount++]=reservationPeer.h;
        if(allowExitRequest)list[listCount++]=exitPeer.h;
        const auto listBytes=listCount*sizeof(HANDLE);
        if(!attrs.initialized||!UpdateProcThreadAttribute(attrs.data,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,list,listBytes,nullptr,nullptr))return false;
        DWORD desktopPolicy=PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_OVERRIDE;
        if(packaged&&!UpdateProcThreadAttribute(attrs.data,0,PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,&desktopPolicy,sizeof(desktopPolicy),nullptr,nullptr))return false;
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs.data;
        PROCESS_INFORMATION pi{};
        auto cmd=L"\""+image+L"\" "+std::wstring(flag)+L" "+Text(stopPeer.h)+L" "+Text(readyPeer.h)+L" "+Text(cleanPeer.h)+L" "+Text(owner.h);
        if(allowExitRequest)cmd+=L" "+Text(exitPeer.h);
        if(!suffix.empty())cmd+=L" "+std::wstring(suffix);
        if(useFormalHostBroker||!CreateProcessW(image.c_str(),cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,directory.c_str(),&si.StartupInfo,&pi)){
            const DWORD createError=GetLastError();
            if(!useFormalHostBroker&&createError!=ERROR_ELEVATION_REQUIRED)return false;
            // Only the signed, verified Core-to-host handoff is eligible for
            // ordinary shell activation. Never escalate an arbitrary child.
            if(!parentClean_ || allowExitRequest || reservation ||
               std::wstring_view(flag)!=DetachedOriginalHostFlag) return false;
            // UIAccess children require the shell's ordinary open path. Keep
            // the existing explicit handle allowlist, but duplicate those
            // handles from this same-user parent after the child is created.
            auto clearInherit=[](HANDLE h){return !h||SetHandleInformation(h,HANDLE_FLAG_INHERIT,0)!=FALSE;};
            if(!clearInherit(stopPeer.h)||!clearInherit(readyPeer.h)||!clearInherit(cleanPeer.h)||
                !clearInherit(owner.h)||!clearInherit(reservationPeer.h)||!clearInherit(exitPeer.h))return false;
            auto parameters=std::wstring(flag)+L" "+std::wstring(ChildHandleTransportFlag)+L" "+
                std::to_wstring(GetCurrentProcessId())+L" "+Text(stopPeer.h)+L" "+Text(readyPeer.h)+L" "+
                Text(cleanPeer.h)+L" "+Text(owner.h)+L" "+Text(reservationPeer.h)+L" "+Text(exitPeer.h);
            if(!suffix.empty())parameters+=L" "+std::wstring(suffix);
            SHELLEXECUTEINFOW execute{};execute.cbSize=sizeof(execute);
            execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
            execute.lpVerb=L"open";execute.lpFile=image.c_str();execute.lpParameters=parameters.c_str();
            execute.lpDirectory=directory.c_str();execute.nShow=SW_SHOWNORMAL;
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
            if(useFormalHostBroker){
                PROCESS_INFORMATION role{};
                if(!ActivateFormalRole(SupervisorRole::Host,parameters,image,0,role))return false;
                execute.hProcess=role.hProcess;
            }else
#endif
            if(!ShellExecuteExW(&execute))return false;
            if(!execute.hProcess){SetLastError(ERROR_INVALID_HANDLE);return false;}
            const DWORD processId=GetProcessId(execute.hProcess);
            if(!processId){const DWORD error=GetLastError();CloseHandle(execute.hProcess);SetLastError(error?error:ERROR_INVALID_HANDLE);return false;}
            child_.Reset(execute.hProcess);++created_;
            stop_.Reset(stop.Release());ready_.Reset(ready.Release());clean_.Reset(clean.Release());exitRequest_.Reset(exitRequest.Release());
            peerStop_.Reset(stopPeer.Release());peerReady_.Reset(readyPeer.Release());peerClean_.Reset(cleanPeer.Release());
            peerOwner_.Reset(owner.Release());peerReservation_.Reset(reservationPeer.Release());peerExitRequest_.Reset(exitPeer.Release());
            return !transportFault_;
        }
        child_.Reset(pi.hProcess);++created_;Handle thread(transportFault_,pi.hThread);
        stop_.Reset(stop.Release());ready_.Reset(ready.Release());clean_.Reset(clean.Release());exitRequest_.Reset(exitRequest.Release());
        return true;
    }
public:
    bool ReleaseBootstrapHandles()noexcept{
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
        formalMapping_.Reset();
#endif
        peerStop_.Reset();peerReady_.Reset();peerClean_.Reset();peerOwner_.Reset();peerReservation_.Reset();peerExitRequest_.Reset();return !transportFault_;}
    HANDLE Process()const noexcept{return child_.h;}
    uint64_t CreatedCount()const noexcept{return created_;}
    HANDLE ReadyEvent()const noexcept{return ready_.h;}
    HANDLE ExitRequestEvent()const noexcept{return exitRequest_.h;}
    bool RequestStop()noexcept{if(!child_)return false;if(!SetEvent(stop_.h)){transportFault_=true;return false;}return true;}
    // Reverse ACK: the original parent confirms cleanup, then releases only
    // its process/event references. The Core must still wait for parent exit.
    bool AcknowledgeParentExit()noexcept{
        if(!parentClean_||transportFault_||!child_||WaitForSingleObject(child_.h,0)!=WAIT_TIMEOUT||
            WaitForSingleObject(ready_.h,0)!=WAIT_OBJECT_0||!SetEvent(clean_.h))return false;
        child_.Reset();stop_.Reset();ready_.Reset();clean_.Reset();ReleaseBootstrapHandles();return !transportFault_;
    }
    bool Reap(bool& clean,DWORD* exitCode=nullptr)noexcept{
        if(!child_||WaitForSingleObject(child_.h,0)!=WAIT_OBJECT_0)return false;
        DWORD code{};const bool read=GetExitCodeProcess(child_.h,&code)!=FALSE;
        clean=read&&CleanLifecycleExit(code,WaitForSingleObject(clean_.h,0)==WAIT_OBJECT_0);
        if(exitCode)*exitCode=read?code:MAXDWORD;
        child_.Reset();stop_.Reset();ready_.Reset();clean_.Reset();exitRequest_.Reset();ReleaseBootstrapHandles();
        clean=clean&&!transportFault_;
        return true; // process exit proved; failed release is not a clean exit
    }
};
}