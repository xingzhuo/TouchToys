#pragma once
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <filesystem>
namespace touchtoys::input {
// Same compatibility COM interface as the managed touch keyboard.
// It is not a documented stable public Windows API.
MIDL_INTERFACE("37C994E7-432B-4834-A2F7-DCE1F13B834B")
ITipInvocation : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Toggle(HWND window)=0;
};
template<class Guard> bool ToggleTouchKeyboard(Guard allowed) {
    if(!allowed()) return false;
    const HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    struct Apartment {HRESULT hr;~Apartment(){if(SUCCEEDED(hr)) CoUninitialize();}} apartment{hr};
    if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE) return false;
    constexpr CLSID clsid{0x4ce576fa,0x83dc,0x4f88,{0x95,0x1c,0x9d,0x07,0x82,0xb4,0xe3,0x76}};
    Microsoft::WRL::ComPtr<ITipInvocation> invocation;
    if(SUCCEEDED(CoCreateInstance(clsid,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&invocation))) &&
        allowed() && SUCCEEDED(invocation->Toggle(GetDesktopWindow()))) return true;
    if(!allowed()) return false;
    // TabTip may open on launch; never toggle again immediately.
    PWSTR common{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesCommon,0,nullptr,&common))) return false;
    struct Free {PWSTR p;~Free(){CoTaskMemFree(p);}} free{common};
    const auto path=std::filesystem::path(common)/L"Microsoft Shared"/L"ink"/L"TabTip.exe";
    std::error_code ec;
    if(!std::filesystem::is_regular_file(path,ec) || !allowed()) return false;
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask=SEE_MASK_FLAG_NO_UI;info.lpVerb=L"open";info.lpFile=path.c_str();info.nShow=SW_SHOWNORMAL;
    return ShellExecuteExW(&info)!=FALSE;
}
}
