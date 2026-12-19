#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <sddl.h>
#include <memory>
#include <array>
#include <cstdint>

namespace touchtoys::app {
enum class PresentationRole : uint8_t { Ball, Dial, Pad, Ark, Gamepad, Count };
inline constexpr size_t PresentationRoleCount=static_cast<size_t>(PresentationRole::Count);
inline constexpr bool ValidPresentationRole(PresentationRole role) noexcept {
    return static_cast<size_t>(role)<PresentationRoleCount;
}
// Owner thread only. A revocation is not a release: keep the original
// surface suppressed until the exact acquired process handle signals exit.
class PresentationLease {
    winrt::handle process_,revoke_,changed_;
    PTP_WAIT wait_{};
    HWND owner_{};
    PresentationRole role_{PresentationRole::Ball};
    DWORD pid_{};
    GUID token_{};
    bool revoked_{},fault_{},sharedOnly_{};
    static void CALLBACK Exited(PTP_CALLBACK_INSTANCE,void* context,PTP_WAIT,TP_WAIT_RESULT)noexcept{
        const auto& lease=*static_cast<PresentationLease*>(context);
        PostMessageW(lease.owner_,ExitMessage,static_cast<WPARAM>(lease.role_),static_cast<LPARAM>(lease.pid_));
    }
    void CloseHandles()noexcept{
        if(wait_){SetThreadpoolWait(wait_,nullptr,nullptr);WaitForThreadpoolWaitCallbacks(wait_,TRUE);CloseThreadpoolWait(wait_);wait_=nullptr;}
        changed_.close();revoke_.close();process_.close();pid_=0;owner_=nullptr;token_={};revoked_=false;sharedOnly_=false;
    }
public:
    static constexpr UINT ExitMessage=WM_APP+122;
    static constexpr wchar_t SharedGuardName[]=L"Local\\TouchToys.Presentation.SharedOnly.Guard.v2";
    static constexpr wchar_t GuardName[]=L"Local\\TouchToys.Ball.Presentation.Guard.v1";
    // Existence guard belongs to the client for its entire process lifetime.
    // A restarted native owner must refuse startup while that guard exists.
    enum class GuardState { Missing, Present, Unknown };
    static GuardState ReadGuard(const wchar_t* name) noexcept {
        if(!name)return GuardState::Unknown;
        SetLastError(ERROR_SUCCESS);
        winrt::handle guard{OpenEventW(SYNCHRONIZE,FALSE,name)};
        if(guard)return GuardState::Present;
        return GetLastError()==ERROR_FILE_NOT_FOUND?GuardState::Missing:GuardState::Unknown;
    }
    static bool RestartBlocked()noexcept{
        return ReadGuard(GuardName)!=GuardState::Missing;
    }
    static const wchar_t* RoleGuardName(PresentationRole role) noexcept {
        switch(role){
        case PresentationRole::Ball:return L"Local\\TouchToys.Presentation.Ball.Guard.v2";
        case PresentationRole::Dial:return L"Local\\TouchToys.Presentation.Dial.Guard.v2";
        case PresentationRole::Pad:return L"Local\\TouchToys.Presentation.Pad.Guard.v2";
        case PresentationRole::Ark:return L"Local\\TouchToys.Presentation.Ark.Guard.v2";
        case PresentationRole::Gamepad:return L"Local\\TouchToys.Presentation.Gamepad.Guard.v2";
        default:return nullptr;
        }
    }
    static bool RoleRestartBlocked(PresentationRole role) noexcept {
        return ReadGuard(RoleGuardName(role))!=GuardState::Missing;
    }
    // During exclusive compatibility a v1-only client may still acquire.
    // If any v2 guard exists, it must be the exact requested role.
    // Named guard presence is a cooperative restart signal, not PID proof.
    static bool GuardAdmission(PresentationRole role,GuardState legacy,
        const std::array<GuardState,PresentationRoleCount>& roles) noexcept {
        if(!ValidPresentationRole(role)||legacy!=GuardState::Present)return false;
        for(size_t i=0;i<roles.size();++i){
            if(roles[i]==GuardState::Unknown)return false;
            if(roles[i]==GuardState::Present&&i!=static_cast<size_t>(role))return false;
        }
        return true;
    }
    static bool GuardAdmission(PresentationRole role) noexcept {
        std::array<GuardState,PresentationRoleCount> roles{};
        for(size_t i=0;i<roles.size();++i)roles[i]=ReadGuard(RoleGuardName(static_cast<PresentationRole>(i)));
        return ReadGuard(SharedGuardName)==GuardState::Missing&&GuardAdmission(role,ReadGuard(GuardName),roles);
    }
    static bool AnyRestartBlocked() noexcept {
        if(RestartBlocked()||ReadGuard(SharedGuardName)!=GuardState::Missing)return true;
        for(size_t i=0;i<PresentationRoleCount;++i)
            if(RoleRestartBlocked(static_cast<PresentationRole>(i)))return true;
        return false;
    }
    struct SharedGuardProof {uint64_t legacy{},mode{},role{};};
    // Duplicate only SYNCHRONIZE rights from the exact pipe peer process.
    // Compare kernel object identity, not numeric handle equality; never
    // retain guard handles on the backend (that would extend their lifetime).
    static bool VerifySharedGuard(HANDLE process,DWORD pid,PresentationRole role,SharedGuardProof proof,
        std::wstring_view suffix={})noexcept{
        if(!process||!pid||!ValidPresentationRole(role)||GetProcessId(process)!=pid||
            WaitForSingleObject(process,0)!=WAIT_TIMEOUT)return false;
        const auto valid=[](uint64_t h){return h&&h<=UINTPTR_MAX&&h<=INT64_MAX;};
        if(!valid(proof.legacy)||!valid(proof.mode)||!valid(proof.role)||
            proof.legacy==proof.mode||proof.legacy==proof.role||proof.mode==proof.role)return false;
        try{
            auto match=[&](uint64_t remote,const wchar_t* name){
                const auto full=std::wstring(name)+std::wstring(suffix);
                winrt::handle expected{OpenEventW(SYNCHRONIZE,FALSE,full.c_str())};
                HANDLE raw{};
                if(!expected||!DuplicateHandle(process,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(remote)),
                    GetCurrentProcess(),&raw,SYNCHRONIZE,FALSE,0))return false;
                winrt::handle actual{raw};
                return CompareObjectHandles(expected.get(),actual.get())&&WaitForSingleObject(actual.get(),0)==WAIT_TIMEOUT;
            };
            return match(proof.legacy,GuardName)&&match(proof.mode,SharedGuardName)&&
                match(proof.role,RoleGuardName(role))&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
        }catch(...){return false;}
    }
    PresentationLease()=default;
    PresentationRole Role()const noexcept{return role_;}
    PresentationLease(const PresentationLease&)=delete;
    PresentationLease& operator=(const PresentationLease&)=delete;
    ~PresentationLease(){Revoke();CloseHandles();}
    static std::wstring EventName(GUID token){
        wchar_t id[40]{};StringFromGUID2(token,id,40);
        return std::wstring(L"Local\\TouchToys.Ball.Presentation.Revoke.")+id;
    }
    static std::wstring ChangedName(GUID token){
        wchar_t id[40]{};StringFromGUID2(token,id,40);
        return std::wstring(L"Local\\TouchToys.Ball.Presentation.Changed.")+id;
    }
    bool SignalChanged()noexcept{return changed_&&!revoked_&&SetEvent(changed_.get())!=FALSE;}
    bool Held()const noexcept{return bool(process_);}
    bool Confirmed()const noexcept{return !Held()&&!revoke_&&!changed_&&!wait_&&!fault_;}
    bool Revoked()const noexcept{return revoked_;}
    bool SharedOnly()const noexcept{return Held()&&sharedOnly_;}
    DWORD HeldOwnerPid()const noexcept{return Held()?pid_:0;}
    DWORD LiveOwnerPid()const noexcept{return Held()&&!revoked_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT?pid_:0;}
    bool Matches(GUID token,DWORD pid)const noexcept{
        return Held()&&!revoked_&&pid_==pid&&InlineIsEqualGUID(token_,token)&&
            WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;
    }
    // Open additional rights only on demand, and verify the opened object
    // is exactly the retained lease process, never a reused PID.
    winrt::handle BackdropProcess(GUID token,DWORD pid)const noexcept{
        if(!Matches(token,pid))return {};
        winrt::handle candidate{OpenProcess(PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid)};
        if(!candidate||!CompareObjectHandles(candidate.get(),process_.get())||!Matches(token,pid))return {};
        return candidate;
    }
    std::optional<GUID> Acquire(HWND owner,DWORD pid,PresentationRole role=PresentationRole::Ball,HANDLE expectedProcess=nullptr,bool sharedOnly=false){
        if(!Confirmed()||!owner||!pid||!ValidPresentationRole(role))return {};
        DWORD session{},ours{};
        if(!ProcessIdToSessionId(pid,&session)||!ProcessIdToSessionId(GetCurrentProcessId(),&ours)||session!=ours)return {};
        winrt::handle process{OpenProcess(SYNCHRONIZE,FALSE,pid)};
        if(!process||WaitForSingleObject(process.get(),0)!=WAIT_TIMEOUT||(expectedProcess&&!CompareObjectHandles(process.get(),expectedProcess))||(sharedOnly&&!expectedProcess))return {};
        try{
            GUID token{};winrt::check_hresult(CoCreateGuid(&token));
            HANDLE raw{};winrt::check_bool(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw));winrt::handle userToken{raw};
            DWORD bytes{};GetTokenInformation(raw,TokenUser,nullptr,0,&bytes);std::vector<BYTE> user(bytes);
            winrt::check_bool(GetTokenInformation(raw,TokenUser,user.data(),bytes,&bytes));
            PWSTR sidText{};winrt::check_bool(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sidText));
            std::unique_ptr<void,decltype(&LocalFree)> sid(sidText,LocalFree);
            auto acl=std::wstring(L"D:P(A;;GA;;;")+sidText+L")";
            PSECURITY_DESCRIPTOR descriptor{};
            winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr));
            std::unique_ptr<void,decltype(&LocalFree)> sd(descriptor,LocalFree);
            SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
            winrt::handle revoke{CreateEventW(&sa,TRUE,FALSE,EventName(token).c_str())};
            if(!revoke||GetLastError()==ERROR_ALREADY_EXISTS)return {};
            winrt::handle changed{CreateEventW(&sa,FALSE,FALSE,ChangedName(token).c_str())};
            if(!changed||GetLastError()==ERROR_ALREADY_EXISTS)return {};
            auto wait=CreateThreadpoolWait(Exited,this,nullptr);
            if(!wait)return {};
            process_=std::move(process);revoke_=std::move(revoke);changed_=std::move(changed);wait_=wait;owner_=owner;role_=role;pid_=pid;token_=token;sharedOnly_=sharedOnly;
            SetThreadpoolWait(wait_,process_.get(),nullptr);
            return token;
        }catch(...){return {};}
    }
    bool Revoke()noexcept{
        if(!Held())return Confirmed();
        revoked_=true;
        if(!revoke_||!SetEvent(revoke_.get()))fault_=true;
        return !fault_;
    }
    bool ObserveExitNotice(WPARAM role,LPARAM pid) noexcept {
        return Held()&&role==static_cast<WPARAM>(role_)&&pid==static_cast<LPARAM>(pid_)&&ObserveExit();
    }
    bool ObserveExit(DWORD budget=0)noexcept{
        if(!Held())return Confirmed();
        if(WaitForSingleObject(process_.get(),budget)!=WAIT_OBJECT_0)return false;
        CloseHandles();return Confirmed();
    }
};
// Owner-thread registry. A revoked role remains reserved until actual exit.
class PresentationLeaseRegistry {
    std::array<PresentationLease,PresentationRoleCount> leases_{};
public:
    PresentationLease* Find(PresentationRole role) noexcept {
        return ValidPresentationRole(role)?&leases_[static_cast<size_t>(role)]:nullptr;
    }
    const PresentationLease* Find(PresentationRole role) const noexcept {
        return ValidPresentationRole(role)?&leases_[static_cast<size_t>(role)]:nullptr;
    }
    bool Confirmed() const noexcept {
        for(const auto& lease:leases_)if(!lease.Confirmed())return false;
        return true;
    }
    std::optional<GUID> Acquire(PresentationRole role,HWND owner,DWORD pid) {
        auto* lease=Find(role);if(!lease||!lease->Confirmed()||!pid)return {};
        for(const auto& other:leases_)if(other.HeldOwnerPid()==pid)return {};
        return lease->Acquire(owner,pid,role);
    }
    // Caller must also prove package identity, hidden HWNDs and input/capture
    // interlocks before using this path from the production Panel.
    std::optional<GUID> AcquireVerifiedShared(PresentationRole role,HWND owner,DWORD pid,HANDLE peer,
        PresentationLease::SharedGuardProof proof,std::wstring_view suffix={}) {
        auto* lease=Find(role);
        if(!lease||!lease->Confirmed()||!pid)return {};
        for(const auto& other:leases_){
            if(!other.Held()&&!other.Confirmed())return {};
            if(other.Held()&&(!other.SharedOnly()||other.HeldOwnerPid()==pid))return {};
        }
        if(!PresentationLease::VerifySharedGuard(peer,pid,role,proof,suffix))return {};
        return lease->Acquire(owner,pid,role,peer,true);
    }
    std::optional<GUID> AcquireExclusive(PresentationRole role,HWND owner,DWORD pid) {
        if(!Confirmed())return {};
        return Acquire(role,owner,pid);
    }
    PresentationLease* Match(PresentationRole role,GUID token,DWORD pid) noexcept {
        auto* lease=Find(role);
        return lease&&lease->Matches(token,pid)?lease:nullptr;
    }
    std::optional<PresentationRole> MatchRole(GUID token,DWORD pid) noexcept {
        for(size_t i=0;i<leases_.size();++i)
            if(leases_[i].Matches(token,pid))return static_cast<PresentationRole>(i);
        return {};
    }
    bool AllHeldShared()const noexcept {
        for(const auto& lease:leases_)
            if(lease.Held()?!lease.SharedOnly():!lease.Confirmed())return false;
        return true;
    }
    std::optional<PresentationRole> SoleHeldRole() const noexcept {
        std::optional<PresentationRole> result;
        for(size_t i=0;i<leases_.size();++i)if(leases_[i].Held()){
            if(result)return {};
            result=static_cast<PresentationRole>(i);
        }
        return result;
    }
    bool Revoke(PresentationRole role) noexcept {
        auto* lease=Find(role);return lease&&lease->Revoke();
    }
    bool RevokeAll() noexcept {
        bool ok=true;for(auto& lease:leases_)if(!lease.Revoke())ok=false;
        return ok;
    }
    bool ObserveExitNotice(WPARAM role,LPARAM pid) noexcept {
        if(role>=PresentationRoleCount)return false;
        auto* lease=Find(static_cast<PresentationRole>(role));
        return lease&&lease->ObserveExitNotice(role,pid);
    }
};
}