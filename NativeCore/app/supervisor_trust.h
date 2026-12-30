#pragma once
#include "supervisor_lifecycle.h"
#include "../input/tablet_binary_trust.h"
#include "supervisor_signer_config.h"
#include "formal_desktop_trust.h"
#include <appmodel.h>
namespace touchtoys::app {
inline constexpr std::wstring_view TrustedSupervisorProbeFlag=L"--native-supervisor-trusted-probe";
inline constexpr std::wstring_view TrustedSupervisorPanelFlag=L"--native-supervisor-panel";
// Independent hard gate: do not activate the original host until external
// cleanup, signed deployment and hardware acceptance are proven.
inline constexpr bool OriginalHostLifecycleApproved=false;
// Test-only enablement is bounded to its fixed package family, not a release
// sign-off, UIAccess grant, posture override, or cleanup evidence.
inline bool SupervisorFunctionalTestImageLeaf(std::wstring_view path)noexcept{
    const auto slash=path.find_last_of(L"\\/");
    if(slash==path.npos||slash+1>=path.size())return false;
    const auto leaf=path.substr(slash+1);
    return input::TabletPathEqual(leaf,L"TouchToys.exe")||input::TabletPathEqual(leaf,L"TouchToysCore.exe");
}
inline bool SupervisorFunctionalTestImageLeaf(HANDLE process)noexcept{
    std::array<wchar_t,MAX_PATH> image{};DWORD length=DWORD(image.size());
    return process&&QueryFullProcessImageNameW(process,0,image.data(),&length)&&length&&length<image.size()&&
        SupervisorFunctionalTestImageLeaf(std::wstring_view(image.data(),length));
}inline bool SupervisorUnpackagedFunctionalTestImage(HANDLE process)noexcept{
#if TOUCHTOYS_SUPERVISOR_UNPACKAGED_FUNCTIONAL_TEST
    // The only accepted fixed test paths are shorter than MAX_PATH.
    std::array<wchar_t,MAX_PATH> image;DWORD length=DWORD(image.size());
    if(!QueryFullProcessImageNameW(process,0,image.data(),&length)||!length||length>=image.size())return false;
    const std::wstring_view path(image.data(),length);
    constexpr std::wstring_view root=L"C:\\Program Files\\TouchToys-SupervisorFunctionalTest";
    if(!input::TabletPathUnder(path,root))return false;
    return SupervisorFunctionalTestImageLeaf(path);
#else
    (void)process;return false;
#endif
}
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_LOCAL_SIGNER
inline std::optional<input::TabletSignerHash> ParseFormalLocalSignerPin(std::string_view bytes) noexcept {
    if(bytes.size()!=64)return {};
    std::array<wchar_t,64> pin{};
    for(size_t i=0;i<bytes.size();++i){
        const char ch=bytes[i];
        if(!(ch>='0'&&ch<='9')&&!(ch>='A'&&ch<='F'))return {};
        pin[i]=wchar_t(ch);
    }
    return input::ParseTabletSignerPin(std::wstring_view(pin.data(),pin.size()));
}
#endif
inline std::optional<input::TabletSignerHash> LoadSupervisorSignerPin() noexcept {
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_DESKTOP
    return DesktopPairPin(GetCurrentProcess());
#else
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_LOCAL_SIGNER
    try {
        using namespace input;
        const auto process=GetCurrentProcess();
        std::array<wchar_t,PACKAGE_FAMILY_NAME_MAX_LENGTH+1> family{};
        UINT32 length=UINT32(family.size());
        if(GetPackageFamilyName(process,&length,family.data())!=ERROR_SUCCESS||
           std::wstring_view(family.data())!=FormalPackageFamily)return {};
        UINT32 fullLength{};
        if(GetPackageFullName(process,&fullLength,nullptr)!=ERROR_INSUFFICIENT_BUFFER||
           fullLength<2||fullLength>PACKAGE_FULL_NAME_MAX_LENGTH+1)return {};
        std::vector<wchar_t> full(fullLength);
        if(GetPackageFullName(process,&fullLength,full.data())!=ERROR_SUCCESS||full.back()!=L'\0')return {};
        UINT32 pathLength{};
        if(GetPackagePathByFullName(full.data(),&pathLength,nullptr)!=ERROR_INSUFFICIENT_BUFFER||
           pathLength<2||pathLength>32768)return {};
        std::vector<wchar_t> packagePath(pathLength);
        if(GetPackagePathByFullName(full.data(),&pathLength,packagePath.data())!=ERROR_SUCCESS||
           packagePath.back()!=L'\0')return {};
        std::wstring root(packagePath.data());
        while(!root.empty()&&root.back()==L'\\')root.pop_back();
        if(root.empty())return {};
        // An exact registered role must be executing directly in this package.
        // The file is never loaded from the working directory or app data.
        std::wstring image(32768,L'\0');
        DWORD imageLength=DWORD(image.size());
        if(!QueryFullProcessImageNameW(process,0,image.data(),&imageLength)||
           !imageLength||imageLength>=image.size())return {};
        image.resize(imageLength);
        if(!TabletPathEqual(image,root+L"\\TouchToys.exe")&&
           !TabletPathEqual(image,root+L"\\TouchToysCore.exe"))return {};
        const auto pinPath=root+L"\\local-signer.sha256";
        // The pin lives inside the signed MSIX. Reject reparse points and aliases
        // and require the same package location and no-write ACL as the images.
        TabletTrustHandle file(CreateFileW(pinPath.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!file||!GetFileInformationByHandle(file.h,&info)||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
           info.nFileSizeHigh!=0||info.nFileSizeLow!=64||
           !TabletPathEqual(TabletFinalPath(file.h),L"\\\\?\\"+pinPath)||
           !TabletProtectedPath(file.h,process))return {};
        std::array<char,64> bytes{};DWORD count{};
        if(!ReadFile(file.h,bytes.data(),DWORD(bytes.size()),&count,nullptr)||count!=bytes.size())return {};
        return ParseFormalLocalSignerPin(std::string_view(bytes.data(),bytes.size()));
    }catch(...){return {};}
#elif TOUCHTOYS_SUPERVISOR_LOCAL_INSTALL_SIGNER
    try {
    // The installer writes this once into the protected, exact installation.
    // No fallback to the source-payload certificate or user-writable config.
    const auto process=GetCurrentProcess();
    if(!SupervisorUnpackagedFunctionalTestImage(process))return {};
    const auto path=input::TabletProgramFilesRoot()+L"\\TouchToys-SupervisorFunctionalTest\\local-signer.sha256";
    input::TabletTrustHandle file(CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if(!file||!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
       info.nFileSizeHigh!=0||info.nFileSizeLow!=64||!input::TabletPathEqual(input::TabletFinalPath(file.h),path)||
       !input::TabletProtectedPath(file.h,process))return {};
    char bytes[64]{};DWORD count{};
    if(!ReadFile(file.h,bytes,sizeof(bytes),&count,nullptr)||count!=sizeof(bytes))return {};
    return input::ParseTabletSignerPin(std::wstring(bytes,bytes+sizeof(bytes)));
    }catch(...){return {};}
#else
    return input::ParseTabletSignerPin(SupervisorConfiguredSignerPin);
#endif
#endif
}
inline bool OriginalHostRuntimeEnabled(HANDLE process=GetCurrentProcess())noexcept{
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_DESKTOP
    return DesktopRoleAllowed(process);
#else
#if TOUCHTOYS_SUPERVISOR_FUNCTIONAL_TEST
    if(SupervisorReleaseApproved)return false;
    UINT32 length=PACKAGE_FAMILY_NAME_MAX_LENGTH+1;
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1]{};
    const LONG packageStatus=GetPackageFamilyName(process,&length,family);
    if(packageStatus==ERROR_SUCCESS)return std::wstring_view(family)==L"8CA9F71E.TouchToys.SupervisorFunctionalTest_pjecw6hemym0y"&&SupervisorFunctionalTestImageLeaf(process);
#if TOUCHTOYS_SUPERVISOR_UNPACKAGED_FUNCTIONAL_TEST
    if(packageStatus==APPMODEL_ERROR_NO_PACKAGE)return SupervisorUnpackagedFunctionalTestImage(process);
#endif
    return false;
#else
    (void)process;
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    // Explicitly built local distribution, bound to the exact formal package.
    // The pinned signer, image, token, input and ownership checks still apply.
    UINT32 length=PACKAGE_FAMILY_NAME_MAX_LENGTH+1;
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH+1]{};
    return GetPackageFamilyName(process,&length,family)==ERROR_SUCCESS&&
        std::wstring_view(family)==FormalPackageFamily&&SupervisorFunctionalTestImageLeaf(process);
#else
    return SupervisorReleaseApproved&&OriginalHostLifecycleApproved;
#endif
#endif
#endif
}
#if TOUCHTOYS_SUPERVISOR_ISOLATED_ACCEPTANCE
// Fixed test identity; never authorize ordinary resident or input activation.
inline bool IsIsolatedSupervisorPackage(HANDLE process){
    UINT32 length{};
    if(GetPackageFullName(process,&length,nullptr)!=ERROR_INSUFFICIENT_BUFFER||!length||length>512)return false;
    std::wstring name(length,L'\0');
    if(GetPackageFullName(process,&length,name.data())!=ERROR_SUCCESS)return false;
    return name.starts_with(L"8CA9F71E.TouchToys.SupervisorProbe_")&&!SupervisorReleaseApproved;
}
#endif
inline constexpr std::wstring_view TrustedOriginalHostFlag=L"--native-supervisor-original";
inline constexpr std::wstring_view TabletSupervisorFlag=L"--supervise-tablet";
inline constexpr std::wstring_view ResidentHandoffFlag=L"--supervise-after-resident";
inline constexpr std::wstring_view ManualResidentHandoffFlag=L"--supervise-manual-after-resident";
// Build-time approval is a release sign-off, not a hardware probe or user input grant.
constexpr bool SupervisorReleaseGate(bool approved,bool pinned,bool knownPosture,bool safeSession)noexcept{
    return approved&&pinned&&knownPosture&&safeSession;
}
// Dormant-only admission does not require integrated hardware; automatic active admission remains Slate-only.
constexpr bool DormantCoreReleaseGate(bool approved,bool pinned,bool safeSession)noexcept{
    return approved&&pinned&&safeSession;
}
inline constexpr std::wstring_view CoreImageName=L"TouchToysCore.exe",FeatureImageName=L"TouchToysNative.exe";
enum class SupervisorHostKind { NativeFeature, OriginalHost };
inline constexpr std::wstring_view SupervisorHostImage(SupervisorHostKind kind)noexcept{
    return kind==SupervisorHostKind::OriginalHost?L"TouchToys.exe":FeatureImageName;
}
// Pair names are fixed, siblings, and absolute drive paths. The separate
// image verifier checks final path, ACLs, reparse points and pinned signature.
inline bool SupervisorPairPaths(std::wstring_view owner,std::wstring_view child,SupervisorHostKind kind=SupervisorHostKind::NativeFeature)noexcept{
    auto valid=[](std::wstring_view p){
        return p.size()>3&&((p[0]>=L'A'&&p[0]<=L'Z')||(p[0]>=L'a'&&p[0]<=L'z'))&&
            p[1]==L':'&&p[2]==L'\\'&&p.find(L'/')==p.npos&&p.find(L':',2)==p.npos;
    };
    if(!valid(owner)||!valid(child))return false;
    const auto a=owner.find_last_of(L'\\'),b=child.find_last_of(L'\\');
    using input::TabletPathEqual;
    return a!=owner.npos&&b!=child.npos&&TabletPathEqual(owner.substr(0,a),child.substr(0,b))&&
        TabletPathEqual(owner.substr(a+1),CoreImageName)&&TabletPathEqual(child.substr(b+1),SupervisorHostImage(kind));
}
inline std::wstring SupervisorImagePath(HANDLE process){
    // The returned path can live for the entire dormant residency. Construct
    // it at its actual length rather than retaining a 64 KiB string capacity.
    std::array<wchar_t,MAX_PATH> buffer;DWORD length=DWORD(buffer.size());
    if(QueryFullProcessImageNameW(process,0,buffer.data(),&length)){
        if(!length||length>=buffer.size())return {};
        return std::wstring(buffer.data(),length);
    }
    if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER)return {};
    // Preserve the original extended-path limit and fail-closed behavior.
    std::wstring path(32768,L'\0');length=DWORD(path.size());
    if(!QueryFullProcessImageNameW(process,0,path.data(),&length)||!length||length>=path.size())return {};
    return std::wstring(path.data(),length);
}
inline bool SupervisorUIAccess(HANDLE process)noexcept{
    HANDLE raw{};if(!OpenProcessToken(process,TOKEN_QUERY,&raw))return false;
    input::TabletTrustHandle token(raw);DWORD value{},size{};
    return GetTokenInformation(raw,TokenUIAccess,&value,sizeof(value),&size)!=FALSE&&size==sizeof(value)&&value!=0;
}
inline bool SupervisorSameTokenContext(HANDLE owner){
    using input::TabletTrustHandle;
    HANDLE a{},b{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&a))return false;
    TabletTrustHandle self(a);
    if(!OpenProcessToken(owner,TOKEN_QUERY,&b))return false;
    TabletTrustHandle peer(b);
    auto tokenInfo=[](HANDLE token,TOKEN_INFORMATION_CLASS cls,void* data,DWORD size){
        DWORD got{};return GetTokenInformation(token,cls,data,size,&got)&&got==size;
    };
    TOKEN_STATISTICS x{},y{};TOKEN_ELEVATION ex{},ey{};DWORD uiA{},uiB{};
    if(!tokenInfo(a,TokenStatistics,&x,sizeof(x))||!tokenInfo(b,TokenStatistics,&y,sizeof(y))||
       !tokenInfo(a,TokenElevation,&ex,sizeof(ex))||!tokenInfo(b,TokenElevation,&ey,sizeof(ey))||
       !tokenInfo(a,TokenUIAccess,&uiA,sizeof(uiA))||!tokenInfo(b,TokenUIAccess,&uiB,sizeof(uiB)))return false;
    // Reject cross-logon or elevation/UIAccess mismatch. No elevation
    // is requested; this check is not a defense against a hostile same user.
    return x.AuthenticationId.HighPart==y.AuthenticationId.HighPart&&x.AuthenticationId.LowPart==y.AuthenticationId.LowPart&&
        ex.TokenIsElevated==ey.TokenIsElevated&&uiA==uiB;
}
enum class SupervisorRole { Core, Host };
// UIAccess is optional for Host input features, never peer identity.
// Core remains non-UIAccess; neither role may be elevated.
inline constexpr bool SupervisorRoleTokenAllowed(SupervisorRole role,DWORD ui,bool elevated)noexcept{
#if TOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE
    // Formal compatibility-only package: both roles must be ordinary tokens.
    (void)role;
    return !elevated&&ui==0u;
#else
    return !elevated&&(ui==0u||(ui==1u&&role==SupervisorRole::Host));
#endif
}
inline bool SupervisorRoleToken(HANDLE process,SupervisorRole role)noexcept{
    HANDLE raw{};if(!OpenProcessToken(process,TOKEN_QUERY,&raw))return false;
    input::TabletTrustHandle token(raw);
    DWORD ui{},size{};TOKEN_ELEVATION elevation{};
    return GetTokenInformation(raw,TokenUIAccess,&ui,sizeof(ui),&size)&&size==sizeof(ui)&&
        GetTokenInformation(raw,TokenElevation,&elevation,sizeof(elevation),&size)&&size==sizeof(elevation)&&
        SupervisorRoleTokenAllowed(role,ui,elevation.TokenIsElevated!=0);
}
inline bool SupervisorRoleContext(HANDLE owner,SupervisorRole selfRole,SupervisorRole peerRole)noexcept{
    const auto selfProcess=GetCurrentProcess();
    if(!SupervisorRoleToken(selfProcess,selfRole)||!SupervisorRoleToken(owner,peerRole))return false;
    HANDLE a{},b{};
    if(!OpenProcessToken(selfProcess,TOKEN_QUERY,&a))return false;
    input::TabletTrustHandle self(a);
    if(!OpenProcessToken(owner,TOKEN_QUERY,&b))return false;
    input::TabletTrustHandle peer(b);
    TOKEN_STATISTICS x{},y{};DWORD size{};
    return GetTokenInformation(a,TokenStatistics,&x,sizeof(x),&size)&&size==sizeof(x)&&
        GetTokenInformation(b,TokenStatistics,&y,sizeof(y),&size)&&size==sizeof(y)&&
        x.AuthenticationId.HighPart==y.AuthenticationId.HighPart&&x.AuthenticationId.LowPart==y.AuthenticationId.LowPart;
}
// Both applications have independently verified the pinned protected pair.
// HWND identity is a cooperating-peer check, not a hostile same-user boundary.
inline bool CoreControlPeer(HWND window,std::wstring_view expected,SupervisorRole selfRole,SupervisorRole peerRole){
    DWORD pid{};if(!window||!GetWindowThreadProcessId(window,&pid)||!pid)return false;
    input::TabletTrustHandle peer(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
    if(!peer||!SameOwnerUserSession(peer.h)||!SupervisorRoleContext(peer.h,selfRole,peerRole)||
       !input::TabletPathEqual(SupervisorImagePath(peer.h),expected))return false;
    DWORD actual{};return GetWindowThreadProcessId(window,&actual)&&actual==pid;
}
// Strict path, no configuration/env override or Debug bypass. Keep the file
// handles alive until the non-activating probe exits to deny write/delete.
inline int RunTrustedLifecycleProbe(const LifecycleHandles& h,int(*host)(const LifecycleHandles&)=RunLifecycleProbe){
    const auto pin=LoadSupervisorSignerPin();
    if(!pin||!h.Valid()||!SameOwnerUserSession(h.owner)||!SupervisorSameTokenContext(h.owner))return 2;
    const auto owner=SupervisorImagePath(h.owner),child=SupervisorImagePath(GetCurrentProcess());
    if(!SupervisorPairPaths(owner,child))return 2;
    SupervisorTrustedImage core(owner),feature(child);
    if(!core.Verify(owner,h.owner,pin)||!feature.Verify(child,h.owner,pin)||
       WaitForSingleObject(h.owner,0)!=WAIT_TIMEOUT)return 2;
    return host?host(h):2;
}
}