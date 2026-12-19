#pragma once
#include <windows.h>
#include <appmodel.h>
#include <shellapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.Foundation.h>
#include "default_activation.h"
#include "native_url.h"
namespace touchtoys::app {
inline constexpr wchar_t NativeStartupTaskId[]=L"TouchToysStartup";
enum class SystemActivationKind{Absent,Launch,Startup,Protocol,Invalid};
struct SystemActivation{
    SystemActivationKind kind=SystemActivationKind::Absent;
    std::optional<input::IndicatorCommand> command;
};
inline bool HasPackageIdentity()noexcept{
    UINT32 n{};return GetCurrentPackageFullName(&n,nullptr)==ERROR_INSUFFICIENT_BUFFER;
}
// OS inbox API: no Windows App SDK framework or managed host.
inline SystemActivation ReadSystemActivation()noexcept{
    if(!HasPackageIdentity())return {};
    try{
        using namespace winrt::Windows::ApplicationModel;
        using namespace winrt::Windows::ApplicationModel::Activation;
        auto args=AppInstance::GetActivatedEventArgs();
        if(!args)return {};
        switch(args.Kind()){
        case ActivationKind::Launch:return {SystemActivationKind::Launch,{}};
        case ActivationKind::StartupTask:{
            auto startup=args.try_as<IStartupTaskActivatedEventArgs>();
            return {startup&&startup.TaskId()==NativeStartupTaskId?SystemActivationKind::Startup:SystemActivationKind::Invalid,{}};
        }
        case ActivationKind::Protocol:{
            auto protocol=args.try_as<IProtocolActivatedEventArgs>();
            if(!protocol||!protocol.Uri())return {SystemActivationKind::Invalid,{}};
            auto command=ParseNativeUrl(protocol.Uri().RawUri());
            return {command?SystemActivationKind::Protocol:SystemActivationKind::Invalid,command};
        }
        default:return {SystemActivationKind::Invalid,{}};
        }
    }catch(...){return {SystemActivationKind::Invalid,{}};}
}
// No auto-grant, no registry fallback. The Windows Settings page is the
// authority for user/policy-enabled startup state.
inline bool OpenStartupSettings()noexcept{
    if(!HasPackageIdentity())return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",L"ms-settings:startupapps",nullptr,nullptr,SW_SHOWNORMAL))>32;
}
}
