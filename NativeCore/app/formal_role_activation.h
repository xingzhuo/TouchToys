#pragma once
#include "supervisor_trust.h"
#include <shobjidl.h>
#include <string>
namespace touchtoys::app {
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
inline constexpr std::wstring_view FormalBrokerHandoffFlag=L"--formal-core-broker-handoff";
inline constexpr wchar_t FormalPackageFamily[]=L"8CA9F71E.TouchToys_pjecw6hemym0y";
struct FormalRoleHandoffRecord {
    volatile LONG state;
    DWORD hostPid,corePid;
    HANDLE stop,ready,clean,owner;
};
inline std::wstring FormalRoleHandoffName(std::wstring_view nonce){return L"Local\\TouchToys.FormalCoreHandoff.v1."+std::wstring(nonce);}
inline bool FormalRoleNonceValid(std::wstring_view nonce)noexcept{
    if(nonce.size()!=38||nonce.front()!=L'{'||nonce.back()!=L'}')return false;
    for(size_t i=1;i<37;++i){
        const wchar_t c=nonce[i];
        if(i==9||i==14||i==19||i==24){if(c!=L'-')return false;}
        else if(!((c>=L'0'&&c<=L'9')||(c>=L'A'&&c<=L'F')||(c>=L'a'&&c<=L'f')))return false;
    }
    return true;
}
inline bool SameFormalPackage(HANDLE peer)noexcept{
    wchar_t a[PACKAGE_FULL_NAME_MAX_LENGTH+1]{},b[PACKAGE_FULL_NAME_MAX_LENGTH+1]{};
    UINT32 x=_countof(a),y=_countof(b);
    return GetCurrentPackageFullName(&x,a)==ERROR_SUCCESS&&GetPackageFullName(peer,&y,b)==ERROR_SUCCESS&&
        std::wstring_view(a)==std::wstring_view(b);
}
// Packaged activation goes through Windows, not a direct executable child of
// the UIAccess process. Caller verification and normal tokens remain required.
inline bool ActivateFormalRole(SupervisorRole role,const std::wstring& arguments,const std::wstring& expected,
                               DWORD extraAccess,PROCESS_INFORMATION& pi){
    pi={};
    if(!OriginalHostRuntimeEnabled()){SetLastError(ERROR_ACCESS_DENIED);return false;}
    const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(com)&&com!=RPC_E_CHANGED_MODE){SetLastError(static_cast<DWORD>(com));return false;}
    struct Apartment{HRESULT r;~Apartment(){if(SUCCEEDED(r))CoUninitialize();}} apartment{com};
    IApplicationActivationManager* raw{};
    auto hr=CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&raw));
    if(FAILED(hr)){SetLastError(static_cast<DWORD>(hr));return false;}
    struct Activation{IApplicationActivationManager* p;~Activation(){p->Release();}} activation{raw};
    const auto aumid=std::wstring(FormalPackageFamily)+(role==SupervisorRole::Core?L"!Core":L"!App");
    DWORD pid{};
    hr=raw->ActivateApplication(aumid.c_str(),arguments.empty()?nullptr:arguments.c_str(),AO_NONE,&pid);
    if(FAILED(hr)||!pid){SetLastError(FAILED(hr)?static_cast<DWORD>(hr):ERROR_INVALID_HANDLE);return false;}
    input::TabletTrustHandle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION|extraAccess,FALSE,pid));
    const auto selfRole=role==SupervisorRole::Core?SupervisorRole::Host:SupervisorRole::Core;
    if(!process||!OriginalHostRuntimeEnabled(process.h)||!SameFormalPackage(process.h)||!SameOwnerUserSession(process.h)||
        !SupervisorRoleContext(process.h,selfRole,role)||!input::TabletPathEqual(SupervisorImagePath(process.h),expected)){
        SetLastError(ERROR_ACCESS_DENIED);return false;
    }
    pi.hProcess=std::exchange(process.h,nullptr);pi.dwProcessId=pid;
    return true;
}
inline bool ReadFormalCoreHandoff(std::wstring_view nonce,LifecycleHandles& result){
    result={};
    if(!FormalRoleNonceValid(nonce)||!OriginalHostRuntimeEnabled()||!SupervisorRoleToken(GetCurrentProcess(),SupervisorRole::Core))return false;
    const auto name=FormalRoleHandoffName(nonce);
    input::TabletTrustHandle mapping(OpenFileMappingW(FILE_MAP_READ,FALSE,name.c_str()));
    if(!mapping)return false;
    auto v=static_cast<const FormalRoleHandoffRecord*>(MapViewOfFile(mapping.h,FILE_MAP_READ,0,0,sizeof(FormalRoleHandoffRecord)));
    if(!v)return false;
    struct View{const FormalRoleHandoffRecord* v;~View(){UnmapViewOfFile(v);}} view{v};
    const auto deadline=GetTickCount64()+4000;
    while(v->state==0&&GetTickCount64()<deadline)Sleep(10);
    if(v->state!=1)return false;
    MemoryBarrier();
    if(v->corePid!=GetCurrentProcessId())return false;
    LifecycleHandles h{v->stop,v->ready,v->clean,v->owner};
    if(!h.Valid()||GetProcessId(h.owner)!=v->hostPid||
       !SameOwnerUserSession(h.owner)||!OriginalHostRuntimeEnabled(h.owner)||!SameFormalPackage(h.owner)||
       !SupervisorRoleContext(h.owner,SupervisorRole::Core,SupervisorRole::Host))return false;
    result=h;
    return true;
}
#endif
}
