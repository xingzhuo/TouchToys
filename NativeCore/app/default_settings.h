#pragma once
#include <windows.h>
#include <winrt/Windows.Data.Json.h>
#include <string>
#include <stdexcept>
namespace touchtoys::app {
inline constexpr int NativeDefaultsResource=102;
// This resource is the normalized, versioned managed model exported at development time.
// Production initialization has no dependency on the .NET runtime or companion executable.
inline std::string NativeDefaults(){
    auto module=GetModuleHandleW(nullptr);
    auto resource=FindResourceW(module,MAKEINTRESOURCEW(NativeDefaultsResource),RT_RCDATA);
    if(!resource)throw std::runtime_error("native defaults missing");
    auto n=SizeofResource(module,resource);
    auto data=static_cast<const char*>(LockResource(LoadResource(module,resource)));
    if(!data||!n||n>1024*1024)throw std::runtime_error("native defaults invalid resource");
    std::string raw(data,n);
    using namespace winrt::Windows::Data::Json;
    auto root=JsonObject::Parse(winrt::to_hstring(raw));
    if(root.GetNamedNumber(L"SchemaVersion",0)!=11||!root.HasKey(L"MultiTouch")||!root.HasKey(L"TabletButtons")||
       !root.HasKey(L"Gamepad")||!root.HasKey(L"ArkProfiles")||!root.HasKey(L"Dial")||!root.HasKey(L"PhysicalKeys")||
       root.GetNamedObject(L"MultiTouch").GetNamedBoolean(L"Enabled",true)||
       root.GetNamedBoolean(L"RunOnlyInTabletMode",true))
        throw std::runtime_error("native defaults incompatible");
    return raw;
}
}