#pragma once
#include <windows.h>
#include <cstdint>
#include <span>
#include <string_view>
#include <array>
#include <vector>
namespace touchtoys::app {
inline constexpr std::wstring_view DetachedOriginalHostFlag=L"--native-after-core";
// Private inherited-handle protocol for a NON-ACTIVATING probe. It does
// not confer input authorization, elevation, or permission to write settings.
inline constexpr std::wstring_view SupervisorProbeFlag=L"--native-supervisor-probe";
inline HANDLE ParseLifecycleHandle(std::wstring_view text)noexcept{
    uintptr_t n=0;
    if(text.empty())return nullptr;
    for(wchar_t c:text){
        if(c<L'0'||c>L'9'||n>(UINTPTR_MAX-uintptr_t(c-L'0'))/10)return nullptr;
        n=n*10+uintptr_t(c-L'0');
    }
    return n&&n!=UINTPTR_MAX?reinterpret_cast<HANDLE>(n):nullptr;
}
struct LifecycleHandles {
    HANDLE stop{},ready{},clean{},owner{};
    bool Valid()const noexcept{
        const std::array<HANDLE,4> h{stop,ready,clean,owner};
        for(size_t i=0;i<h.size();++i){
            DWORD flags{};
            if(!h[i]||!GetHandleInformation(h[i],&flags)||!(flags&HANDLE_FLAG_INHERIT))return false;
            for(size_t j=0;j<i;++j)if(h[i]==h[j])return false;
        }
        return true;
    }
};
inline bool ValidOriginalExitRequest(const LifecycleHandles& h,HANDLE request)noexcept{
    DWORD flags{};
    return request&&request!=h.stop&&request!=h.ready&&request!=h.clean&&request!=h.owner&&
        GetHandleInformation(request,&flags)&&(flags&HANDLE_FLAG_INHERIT)&&WaitForSingleObject(request,0)==WAIT_TIMEOUT;
}
inline LifecycleHandles ParseLifecycle(std::span<const std::wstring_view> args)noexcept{
    if(args.size()!=4)return {};
    return {ParseLifecycleHandle(args[0]),ParseLifecycleHandle(args[1]),ParseLifecycleHandle(args[2]),ParseLifecycleHandle(args[3])};
}
inline bool SameOwnerUserSession(HANDLE owner){
    const auto pid=GetProcessId(owner);
    DWORD ownSession{},peerSession{};
    if(!pid||pid==GetCurrentProcessId()||!ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)||
        !ProcessIdToSessionId(pid,&peerSession)||ownSession!=peerSession||
        WaitForSingleObject(owner,0)!=WAIT_TIMEOUT)return false;
    struct Token {HANDLE h{};~Token(){if(h)CloseHandle(h);}} own,peer;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&own.h)||!OpenProcessToken(owner,TOKEN_QUERY,&peer.h))return false;
    auto user=[](HANDLE token){
        DWORD size{};GetTokenInformation(token,TokenUser,nullptr,0,&size);
        if(!size||size>65536)return std::vector<BYTE>{};
        std::vector<BYTE> data(size);
        if(!GetTokenInformation(token,TokenUser,data.data(),size,&size))data.clear();
        return data;
    };
    auto a=user(own.h),b=user(peer.h);
    if(a.empty()||b.empty())return false;
    auto* x=reinterpret_cast<const TOKEN_USER*>(a.data());auto* y=reinterpret_cast<const TOKEN_USER*>(b.data());
    return IsValidSid(x->User.Sid)&&IsValidSid(y->User.Sid)&&EqualSid(x->User.Sid,y->User.Sid);
}
inline constexpr std::wstring_view ChildHandleTransportFlag=L"--native-duplicate-handles";
struct ChildHandleTransport {
    LifecycleHandles lifecycle;
    HANDLE reservation{},exitRequest{};
};
// Shell-launched UIAccess children cannot inherit arbitrary parent handles.
// Instead, the child duplicates a fixed allowlist from its verified same-user
// parent. Target handles remain inheritable for the existing protocol checks.
inline bool DuplicateChildTransport(std::span<const std::wstring_view> args,ChildHandleTransport& out){
    out={};if(args.size()!=7)return false;
    uint64_t pidValue{};
    for(wchar_t c:args[0]){if(c<L'0'||c>L'9'||pidValue>(UINT32_MAX-uint64_t(c-L'0'))/10)return false;pidValue=pidValue*10+uint64_t(c-L'0');}
    if(!pidValue)return false;
    HANDLE parent=OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,DWORD(pidValue));
    if(!parent)return false;
    auto duplicate=[&](std::wstring_view text,HANDLE& target,bool optional){
        if(optional&&text==L"0"){target=nullptr;return true;}
        const HANDLE source=ParseLifecycleHandle(text);if(!source)return false;
        return DuplicateHandle(parent,source,GetCurrentProcess(),&target,0,TRUE,DUPLICATE_SAME_ACCESS)!=FALSE;
    };
    bool ok=duplicate(args[1],out.lifecycle.stop,false)&&duplicate(args[2],out.lifecycle.ready,false)&&
        duplicate(args[3],out.lifecycle.clean,false)&&duplicate(args[4],out.lifecycle.owner,false)&&
        duplicate(args[5],out.reservation,true)&&duplicate(args[6],out.exitRequest,true);
    if(ok)ok=out.lifecycle.Valid()&&GetProcessId(out.lifecycle.owner)==DWORD(pidValue);
    if(ok&&out.reservation&&(out.reservation==out.lifecycle.stop||out.reservation==out.lifecycle.ready||
        out.reservation==out.lifecycle.clean||out.reservation==out.lifecycle.owner))ok=false;
    if(ok&&out.exitRequest&&(out.exitRequest==out.lifecycle.stop||out.exitRequest==out.lifecycle.ready||
        out.exitRequest==out.lifecycle.clean||out.exitRequest==out.lifecycle.owner||out.exitRequest==out.reservation))ok=false;
    if(!CloseHandle(parent))ok=false;
    if(!ok){for(HANDLE h:{out.lifecycle.stop,out.lifecycle.ready,out.lifecycle.clean,out.lifecycle.owner,out.reservation,out.exitRequest})if(h)CloseHandle(h);out={};return false;}
    return true;
}inline bool CleanLifecycleExit(DWORD code,bool acknowledged)noexcept{return code==0&&acknowledged;}
// The parent's signal alone is never proof of actual process teardown.
inline bool ConfirmResidentHandoffExit(HANDLE owner,HANDLE clean)noexcept{
    DWORD code{};
    return WaitForSingleObject(owner,0)==WAIT_OBJECT_0&&GetExitCodeProcess(owner,&code)&&
        CleanLifecycleExit(code,WaitForSingleObject(clean,0)==WAIT_OBJECT_0);
}
inline int RunLifecycleProbe(const LifecycleHandles& h){
    if(!h.Valid()||!SameOwnerUserSession(h.owner))return 2;
    // Ready and clean must start nonsignaled. A stop arriving before
    // readiness is legitimate: the probe has acquired no feature resources.
    if(WaitForSingleObject(h.ready,0)!=WAIT_TIMEOUT||WaitForSingleObject(h.clean,0)!=WAIT_TIMEOUT)return 2;
    const auto stop=WaitForSingleObject(h.stop,0);
    if(WaitForSingleObject(h.owner,0)!=WAIT_TIMEOUT)return 9;
    if(stop==WAIT_OBJECT_0)return SetEvent(h.clean)?0:4;
    if(stop!=WAIT_TIMEOUT)return 2;
    if(!SetEvent(h.ready))return 3;
    HANDLE wait[]{h.owner,h.stop};
    const auto result=WaitForMultipleObjects(2,wait,FALSE,INFINITE);
    if(result==WAIT_OBJECT_0)return 9;
    if(result!=WAIT_OBJECT_0+1||WaitForSingleObject(h.owner,0)!=WAIT_TIMEOUT)return 4;
    // No real resources are acquired in the probe. A future production
    // child must acknowledge only AFTER positive quiescence and cleanup.
    return SetEvent(h.clean)?0:4;
}
}