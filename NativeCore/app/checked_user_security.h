#pragma once
#include <windows.h>
#include <sddl.h>
#include <winrt/base.h>
#include <string>
#include <utility>
#include <vector>

namespace touchtoys::app {
// Demand-scoped same-user security attributes. The owning session must not
// publish an object until all temporary security resources are released.
class CheckedUserSecurity {
    bool& fault_;
    HANDLE token_{};
    PWSTR sid_{};
    PSECURITY_DESCRIPTOR descriptor_{};
public:
    explicit CheckedUserSecurity(bool& fault)noexcept:fault_(fault){}
    CheckedUserSecurity(const CheckedUserSecurity&)=delete;
    CheckedUserSecurity& operator=(const CheckedUserSecurity&)=delete;
    ~CheckedUserSecurity(){Close();}

    SECURITY_ATTRIBUTES Build(){
        if(fault_||token_||sid_||descriptor_)winrt::throw_hresult(E_UNEXPECTED);
        winrt::check_bool(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token_));
        DWORD size{};
        GetTokenInformation(token_,TokenUser,nullptr,0,&size);
        std::vector<BYTE> user(size);
        winrt::check_bool(GetTokenInformation(token_,TokenUser,user.data(),size,&size));
        winrt::check_bool(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sid_));
        auto acl=std::wstring(L"D:P(A;;GA;;;")+sid_+L")";
        winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor_,nullptr));
        return {sizeof(SECURITY_ATTRIBUTES),descriptor_,FALSE};
    }
    bool Close()noexcept{
        if(auto value=std::exchange(descriptor_,nullptr);value&&LocalFree(value))fault_=true;
        if(auto value=std::exchange(sid_,nullptr);value&&LocalFree(value))fault_=true;
        if(auto value=std::exchange(token_,nullptr);value&&!CloseHandle(value))fault_=true;
        return !fault_;
    }
};
}
