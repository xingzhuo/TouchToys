#pragma once
#include <windows.h>
#include <appmodel.h>
#include <string>
#include <string_view>
#include <vector>
namespace touchtoys::input {
inline std::wstring NormalizeTarget(std::wstring_view value) {
    const auto first=value.find_first_not_of(L" \t\r\n\""),last=value.find_last_not_of(L" \t\r\n\"");
    if(first==std::wstring_view::npos) return {};
    value=value.substr(first,last-first+1);
    constexpr std::wstring_view prefix=L"shell:AppsFolder\\";
    if(value.size()>=prefix.size() && CompareStringOrdinal(value.data(),int(prefix.size()),
        prefix.data(),int(prefix.size()),TRUE)==CSTR_EQUAL) value.remove_prefix(prefix.size());
    while(!value.empty() && value.back()==L'\\') value.remove_suffix(1);
    return std::wstring(value);
}
inline bool MatchTarget(std::wstring_view configured,const std::vector<std::wstring>& identities) {
    const auto target=NormalizeTarget(configured);
    if(target.empty()) return false;
    for(const auto& raw:identities) {
        const auto value=NormalizeTarget(raw);
        if(CompareStringOrdinal(target.c_str(),-1,value.c_str(),-1,TRUE)==CSTR_EQUAL) return true;
    }
    return false;
}
struct ProcessIdentity { std::wstring path,aumid; };
inline ProcessIdentity ReadProcessIdentity(DWORD pid) {
    ProcessIdentity result;
    if(!pid || pid==GetCurrentProcessId()) return result;
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process) return result;
    struct Close { HANDLE h; ~Close(){CloseHandle(h);} } close{process};
    wchar_t path[32768]; DWORD n=32768;
    if(QueryFullProcessImageNameW(process,0,path,&n)) result.path.assign(path,n);
    UINT32 size{};
    if(GetApplicationUserModelId(process,&size,nullptr)==ERROR_INSUFFICIENT_BUFFER && size>1 && size<4096) {
        std::wstring id(size,L'\0');
        if(GetApplicationUserModelId(process,&size,id.data())==ERROR_SUCCESS) {
            id.resize(wcslen(id.c_str())); result.aumid=std::move(id);
        }
    }
    return result;
}
inline void ProcessIdentities(DWORD pid,std::vector<std::wstring>& result) {
    auto id=ReadProcessIdentity(pid);
    if(!id.path.empty())result.push_back(std::move(id.path));
    if(!id.aumid.empty())result.push_back(std::move(id.aumid));
}
inline std::vector<std::wstring> WindowIdentities(HWND hwnd) {
    std::vector<std::wstring> result;
    DWORD pid{};
    if(!hwnd || !GetWindowThreadProcessId(hwnd,&pid) || pid==GetCurrentProcessId()) return result;
    ProcessIdentities(pid,result);
    bool frame=false;
    for(const auto& value:result) {
        auto slash=value.find_last_of(L"\\/");
        if(CompareStringOrdinal(value.c_str()+(slash==std::wstring::npos?0:slash+1),-1,L"ApplicationFrameHost.exe",-1,TRUE)==CSTR_EQUAL) frame=true;
    }
    if(frame) EnumChildWindows(hwnd,[](HWND child,LPARAM data)->BOOL{
        DWORD childPid{}; GetWindowThreadProcessId(child,&childPid);
        std::vector<std::wstring> ids; ProcessIdentities(childPid,ids);
        auto& out=*reinterpret_cast<std::vector<std::wstring>*>(data);
        for(auto& id:ids) if(id.find(L'!')!=std::wstring::npos) out.push_back(std::move(id));
        return TRUE;
    },reinterpret_cast<LPARAM>(&result));
    return result;
}
// App-specific profile matching is enabled in every free build.
template<class Profiles>
int SelectProfile(const Profiles& profiles,const std::vector<std::wstring>& identities,bool profilesAvailable) {
    if(!profilesAvailable) return -1;
    for(size_t i=0;i<profiles.size();++i)
        if(MatchTarget(profiles[i].target,identities)) return static_cast<int>(i);
    return -1;
}
}
