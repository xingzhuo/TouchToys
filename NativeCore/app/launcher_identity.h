#pragma once
#include <windows.h>
#include <string_view>
namespace touchtoys::app {
inline constexpr std::wstring_view AppsFolderPrefix=L"shell:AppsFolder\\";
inline bool AppIdValid(std::wstring_view id)noexcept{
    if(id.empty()||id.size()>256||id.front()==L'.'||id.back()==L'.')return false;
    size_t bangs=0;
    for(auto c:id){
        if(c==L'!'){if(++bangs>1)return false;continue;}
        if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'.'||c==L'_'||c==L'-'||c==L'{'||c==L'}'))return false;
    }
    return id.front()!=L'!'&&id.back()!=L'!';
}
inline std::wstring_view LauncherIdentity(std::wstring_view value)noexcept{
    if(value.size()>AppsFolderPrefix.size()&&CompareStringOrdinal(value.data(),int(AppsFolderPrefix.size()),AppsFolderPrefix.data(),int(AppsFolderPrefix.size()),TRUE)==CSTR_EQUAL&&AppIdValid(value.substr(AppsFolderPrefix.size())))return value.substr(AppsFolderPrefix.size());
    return value;
}
inline bool InstalledTargetEqual(std::wstring_view a,std::wstring_view b)noexcept{
    a=LauncherIdentity(a);b=LauncherIdentity(b);
    return !a.empty()&&!b.empty()&&CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}
}
