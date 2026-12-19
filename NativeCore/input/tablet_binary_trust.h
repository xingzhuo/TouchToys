#pragma once
#include <windows.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <appmodel.h>
#include <aclapi.h>
#include <array>
#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include "tablet_signer_config.h"
namespace touchtoys::input {
using TabletSignerHash=std::array<BYTE,32>;
inline int TabletHex(wchar_t c)noexcept{
    return c>=L'0'&&c<=L'9'?c-L'0':c>=L'a'&&c<=L'f'?c-L'a'+10:c>=L'A'&&c<=L'F'?c-L'A'+10:-1;
}
inline std::optional<TabletSignerHash> ParseTabletSignerPin(std::wstring_view pin)noexcept{
    if(pin.size()!=64)return {};
    TabletSignerHash out{};
    for(size_t i=0;i<out.size();++i){
        int a=TabletHex(pin[i*2]),b=TabletHex(pin[i*2+1]);if(a<0||b<0)return {};
        out[i]=BYTE(a*16+b);
    }
    return out;
}
inline bool TabletSignerAllowed(bool trusted,const std::optional<TabletSignerHash>& observed,const std::optional<TabletSignerHash>& pinned)noexcept{
    return trusted&&observed&&pinned&&*observed==*pinned;
}
inline bool TabletPathEqual(std::wstring_view a,std::wstring_view b)noexcept{
    return !a.empty()&&!b.empty()&&CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}
inline bool TabletPathUnder(std::wstring_view path,std::wstring_view root)noexcept{
    return !root.empty()&&path.size()>root.size()+1&&path[root.size()]==L'\\'&&TabletPathEqual(path.substr(0,root.size()),root);
}
struct TabletTrustHandle {
    HANDLE h{};
    explicit TabletTrustHandle(HANDLE value=nullptr):h(value){}
    ~TabletTrustHandle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
    TabletTrustHandle(const TabletTrustHandle&)=delete;
    explicit operator bool()const noexcept{return h&&h!=INVALID_HANDLE_VALUE;}
};
inline std::wstring TabletFinalPath(HANDLE handle){
    std::wstring path(32768,L'\0');auto n=GetFinalPathNameByHandleW(handle,path.data(),DWORD(path.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!n||n>=path.size())return {};path.resize(n);return path;
}
inline bool TabletNoWriteAccess(HANDLE file,HANDLE impersonation,bool directory){
    PSECURITY_DESCRIPTOR sd{};
    PSID owner{},group{};PACL dacl{};
    if(GetSecurityInfo(file,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,&group,&dacl,nullptr,&sd)!=ERROR_SUCCESS)return false;
    struct Free{PSECURITY_DESCRIPTOR p;~Free(){LocalFree(p);}} free{sd};
    GENERIC_MAPPING mapping{FILE_GENERIC_READ,FILE_GENERIC_WRITE,FILE_GENERIC_EXECUTE,FILE_ALL_ACCESS};
    std::vector<BYTE> privileges(1024);DWORD bytes=DWORD(privileges.size()),granted{};BOOL allowed{};
    if(!AccessCheck(sd,impersonation,MAXIMUM_ALLOWED,&mapping,reinterpret_cast<PPRIVILEGE_SET>(privileges.data()),&bytes,&granted,&allowed))return false;
    if(!allowed)return true;
    constexpr DWORD write=FILE_WRITE_DATA|FILE_APPEND_DATA|FILE_WRITE_EA|FILE_WRITE_ATTRIBUTES|DELETE|WRITE_DAC|WRITE_OWNER;
    return !(granted&(write|(directory?FILE_DELETE_CHILD:0)));
}
inline std::wstring TabletProgramFilesRoot(){
    PWSTR raw{};if(FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&raw)))return {};
    struct Free{PWSTR p;~Free(){CoTaskMemFree(p);}} free{raw};
    TabletTrustHandle root(CreateFileW(raw,READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!root)return {};
    auto path=TabletFinalPath(root.h);while(!path.empty()&&path.back()==L'\\')path.pop_back();return path;
}
inline bool TabletPackagePathAllowed(std::wstring_view file,std::wstring_view packageRoot,std::wstring_view programFilesRoot)noexcept{
    return TabletPathUnder(packageRoot,programFilesRoot)&&TabletPathUnder(file,packageRoot);
}
inline bool TabletPackageProtectedPath(HANDLE file,HANDLE ownerProcess,HANDLE impersonation,std::wstring_view filePath){
    UINT32 packageLength{};
    LONG status=GetPackageFullName(ownerProcess,&packageLength,nullptr);
    if(status!=ERROR_INSUFFICIENT_BUFFER||packageLength<2||packageLength>1024)return false;
    std::vector<wchar_t> packageName(packageLength);
    if(GetPackageFullName(ownerProcess,&packageLength,packageName.data())!=ERROR_SUCCESS||packageName.back()!=L'\0')return false;
    UINT32 pathLength{};
    status=GetPackagePathByFullName(packageName.data(),&pathLength,nullptr);
    if(status!=ERROR_INSUFFICIENT_BUFFER||pathLength<2||pathLength>32768)return false;
    std::vector<wchar_t> packagePath(pathLength);
    if(GetPackagePathByFullName(packageName.data(),&pathLength,packagePath.data())!=ERROR_SUCCESS||packagePath.back()!=L'\0')return false;
    std::wstring requestedPackagePath(packagePath.data());
    while(!requestedPackagePath.empty()&&requestedPackagePath.back()==L'\\')requestedPackagePath.pop_back();
    const auto programFiles=TabletProgramFilesRoot();
    TabletTrustHandle root(CreateFileW(packagePath.data(),READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION rootInfo{};
    auto packageRoot=TabletFinalPath(root.h);
    if(!root||!GetFileInformationByHandle(root.h,&rootInfo)||(rootInfo.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!(rootInfo.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
        packageRoot.size()<5||!TabletPathEqual(std::wstring_view(packageRoot).substr(4),requestedPackagePath)||
        !TabletPackagePathAllowed(filePath,packageRoot,programFiles)||!TabletNoWriteAccess(root.h,impersonation,true))return false;
    std::wstring current(filePath);
    if(!TabletNoWriteAccess(file,impersonation,false))return false;
    for(;;){
        if(TabletPathEqual(current,packageRoot))return true;
        auto slash=current.find_last_of(L'\\');if(slash==std::wstring::npos)return false;current.resize(slash);
        if(!TabletPathEqual(current,packageRoot)&&!TabletPathUnder(current,packageRoot))return false;
        TabletTrustHandle directory(CreateFileW(current.c_str(),READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!directory||!GetFileInformationByHandle(directory.h,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||
            !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!TabletPathEqual(TabletFinalPath(directory.h),current)||
            !TabletNoWriteAccess(directory.h,impersonation,true))return false;
    }
}
inline bool TabletProtectedPath(HANDLE file,HANDLE ownerProcess){
    auto path=TabletFinalPath(file);
    if(path.empty())return false;
    HANDLE raw{};if(!OpenProcessToken(ownerProcess,TOKEN_QUERY|TOKEN_DUPLICATE,&raw))return false;
    TabletTrustHandle token(raw);HANDLE imp{};
    if(!DuplicateToken(token.h,SecurityImpersonation,&imp))return false;
    TabletTrustHandle impersonation(imp);
    UINT32 packageLength{};
    const LONG packageStatus=GetPackageFullName(ownerProcess,&packageLength,nullptr);
    if(packageStatus==ERROR_INSUFFICIENT_BUFFER)return TabletPackageProtectedPath(file,ownerProcess,impersonation.h,path);
    if(packageStatus!=APPMODEL_ERROR_NO_PACKAGE)return false;
    auto root=TabletProgramFilesRoot();
    if(!TabletPathUnder(path,root)||!TabletNoWriteAccess(file,impersonation.h,false))return false;
    for(;;){
        auto slash=path.find_last_of(L'\\');if(slash==std::wstring::npos)return false;
        auto parent=path.substr(0,slash);
        if(!TabletPathEqual(parent,root)&&!TabletPathUnder(parent,root))return false;
        TabletTrustHandle directory(CreateFileW(parent.c_str(),READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!directory||!GetFileInformationByHandle(directory.h,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||
            !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!TabletPathEqual(TabletFinalPath(directory.h),parent)||
            !TabletNoWriteAccess(directory.h,impersonation.h,true))return false;
        if(TabletPathEqual(parent,root))return true;
        path=std::move(parent);
    }
}
class TabletTrustedImage {
    TabletTrustHandle file_;
public:
    explicit TabletTrustedImage(const std::wstring& path):file_(CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)){}
    bool Verify(const std::wstring& path,HANDLE ownerProcess){
        return Verify(path,ownerProcess,ParseTabletSignerPin(TabletConfiguredSignerPin));
    }
    bool Verify(const std::wstring& path,HANDLE ownerProcess,const std::optional<TabletSignerHash>& pinned){
        if(!pinned||!file_)return false;
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(file_.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||!TabletProtectedPath(file_.h,ownerProcess))return false;
        const auto final=TabletFinalPath(file_.h);
        if(!TabletPathEqual(final,L"\\\\?\\"+path))return false;
        WINTRUST_FILE_INFO input{};input.cbStruct=sizeof(input);input.pcwszFilePath=path.c_str();input.hFile=file_.h;
        WINTRUST_DATA trust{};trust.cbStruct=sizeof(trust);trust.dwUIChoice=WTD_UI_NONE;trust.fdwRevocationChecks=WTD_REVOKE_WHOLECHAIN;
        trust.dwUnionChoice=WTD_CHOICE_FILE;trust.pFile=&input;trust.dwStateAction=WTD_STATEACTION_VERIFY;
        trust.dwProvFlags=WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT|WTD_CACHE_ONLY_URL_RETRIEVAL;
        GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG result=WinVerifyTrust(nullptr,&policy,&trust);
        std::optional<TabletSignerHash> observed;
        if(result==ERROR_SUCCESS){
            auto data=WTHelperProvDataFromStateData(trust.hWVTStateData);
            auto signer=data?WTHelperGetProvSignerFromChain(data,0,FALSE,0):nullptr;
            auto cert=signer&&signer->csCertChain?signer->pasCertChain[0].pCert:nullptr;
            if(cert){
                TabletSignerHash hash{};DWORD bytes=DWORD(hash.size());
                if(CryptHashCertificate2(L"SHA256",0,nullptr,cert->pbCertEncoded,cert->cbCertEncoded,hash.data(),&bytes)&&bytes==hash.size())observed=hash;
            }
        }
        trust.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(nullptr,&policy,&trust);
        return TabletSignerAllowed(result==ERROR_SUCCESS,observed,pinned);
    }
};
}