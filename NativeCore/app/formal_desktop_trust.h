#pragma once
#include "../input/tablet_binary_trust.h"
namespace touchtoys::app {
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_DESKTOP
// This build has no package identity or signer trust. Only an exact ordinary
// desktop pair deployed by an administrator in protected Program Files is admitted.
inline std::wstring DesktopRoot(){auto r=input::TabletProgramFilesRoot();return r.starts_with(L"\\\\?\\")?r.substr(4)+L"\\TouchToys":std::wstring{};}
inline std::optional<input::TabletSignerHash> DesktopHash(const BYTE* data,DWORD size){input::TabletSignerHash h{};DWORD count=DWORD(h.size());if(!CryptHashCertificate2(L"SHA256",0,nullptr,data,size,h.data(),&count)||count!=h.size())return {};return h;}
inline bool DesktopProtectedFile(HANDLE f,HANDLE owner,const std::wstring& expected){BY_HANDLE_FILE_INFORMATION i{};return f&&f!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(f,&i)&&!(i.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))&&input::TabletPathEqual(input::TabletFinalPath(f),L"\\\\?\\"+expected)&&input::TabletProtectedPath(f,owner);}
inline std::wstring DesktopRolePath(HANDLE process){std::wstring path(32768,L'\0');DWORD size=DWORD(path.size());if(!QueryFullProcessImageNameW(process,0,path.data(),&size)||!size||size>=path.size())return {};path.resize(size);return path;}
inline std::optional<int> DesktopRoleIndex(std::wstring_view path){auto root=DesktopRoot();if(root.empty())return {};if(input::TabletPathEqual(path,root+L"\\TouchToys.exe"))return 0;if(input::TabletPathEqual(path,root+L"\\TouchToysCore.exe"))return 1;return {};}
inline bool DesktopRoleAllowed(HANDLE process)noexcept{try{UINT32 n{};if(GetPackageFullName(process,&n,nullptr)!=APPMODEL_ERROR_NO_PACKAGE)return false;auto path=DesktopRolePath(process);if(!DesktopRoleIndex(path))return false;input::TabletTrustHandle file(CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));return file&&DesktopProtectedFile(file.h,process,path);}catch(...){return false;}}
inline std::optional<std::array<BYTE,128>> DesktopPinBytes(HANDLE owner){if(!DesktopRoleAllowed(owner))return {};auto path=DesktopRoot()+L"\\desktop-pair.sha256";input::TabletTrustHandle f(CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));LARGE_INTEGER size{};std::array<BYTE,128> bytes{};DWORD count{};if(!f||!DesktopProtectedFile(f.h,owner,path)||!GetFileSizeEx(f.h,&size)||size.QuadPart!=128||!ReadFile(f.h,bytes.data(),DWORD(bytes.size()),&count,nullptr)||count!=bytes.size())return {};for(auto c:bytes)if(!(c>='0'&&c<='9')&&!(c>='A'&&c<='F'))return {};return bytes;}
inline std::optional<input::TabletSignerHash> DesktopPairPin(HANDLE owner)noexcept{try{auto b=DesktopPinBytes(owner);return b?DesktopHash(b->data(),DWORD(b->size())):std::nullopt;}catch(...){return {};}}
class SupervisorTrustedImage {
    input::TabletTrustHandle file_;
public:
    explicit SupervisorTrustedImage(const std::wstring& p):file_(CreateFileW(p.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)){}
    bool Verify(const std::wstring& path,HANDLE owner,const std::optional<input::TabletSignerHash>& pin){try{auto role=DesktopRoleIndex(path);auto bytes=DesktopPinBytes(owner);if(!role||!pin||!bytes||DesktopHash(bytes->data(),DWORD(bytes->size()))!=pin||!file_||!DesktopProtectedFile(file_.h,owner,path))return false;LARGE_INTEGER sz{},zero{};if(!GetFileSizeEx(file_.h,&sz)||sz.QuadPart<=0||sz.QuadPart>16*1024*1024||!SetFilePointerEx(file_.h,zero,nullptr,FILE_BEGIN))return false;std::vector<BYTE> content(size_t(sz.QuadPart));DWORD count{};if(!ReadFile(file_.h,content.data(),DWORD(content.size()),&count,nullptr)||count!=content.size())return false;std::wstring expected;for(int i=0;i<64;++i)expected.push_back(wchar_t((*bytes)[*role*64+i]));auto actual=DesktopHash(content.data(),DWORD(content.size()));auto expectedHash=input::ParseTabletSignerPin(expected);return actual&&expectedHash&&*actual==*expectedHash;}catch(...){return false;}}
};
#else
using SupervisorTrustedImage=input::TabletTrustedImage;
#endif
}