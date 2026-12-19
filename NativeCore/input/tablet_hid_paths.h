#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <algorithm>
namespace touchtoys::input {
// No registration or exclusive access: only the standard System Control HID
// collection, matching the legacy Surface Pro X discovery. No device mutation.
inline std::vector<std::wstring> TabletHidPaths(){
    UINT count=0;std::vector<std::wstring> paths;
    if(GetRawInputDeviceList(nullptr,&count,sizeof(RAWINPUTDEVICELIST))==UINT(-1)||!count||count>4096)return paths;
    std::vector<RAWINPUTDEVICELIST> devices(count);
    const UINT got=GetRawInputDeviceList(devices.data(),&count,sizeof(RAWINPUTDEVICELIST));
    if(got==UINT(-1)||got>devices.size())return paths;
    for(UINT i=0;i<got;++i){
        const auto& d=devices[i];if(d.dwType!=RIM_TYPEHID)continue;
        RID_DEVICE_INFO info{};info.cbSize=sizeof(info);UINT bytes=sizeof(info);
        if(GetRawInputDeviceInfoW(d.hDevice,RIDI_DEVICEINFO,&info,&bytes)==UINT(-1)||info.dwType!=RIM_TYPEHID||
            info.hid.usUsagePage!=1||info.hid.usUsage!=13)continue;
        UINT chars=0;if(GetRawInputDeviceInfoW(d.hDevice,RIDI_DEVICENAME,nullptr,&chars)==UINT(-1)||!chars||chars>32768)continue;
        std::vector<wchar_t> name(size_t(chars)+1);
        if(GetRawInputDeviceInfoW(d.hDevice,RIDI_DEVICENAME,name.data(),&chars)==UINT(-1)||!name[0])continue;
        std::wstring path(name.data());
        if(std::none_of(paths.begin(),paths.end(),[&](const auto& old){return CompareStringOrdinal(old.c_str(),-1,path.c_str(),-1,TRUE)==CSTR_EQUAL;}))paths.push_back(std::move(path));
    }
    return paths;
}
inline std::optional<std::wstring> SelectTabletHidPath(const std::vector<std::wstring>& paths,std::wstring_view preferred){
    if(preferred.empty())return paths.size()==1?std::optional<std::wstring>(paths.front()):std::nullopt;
    for(const auto& p:paths)if(CompareStringOrdinal(p.c_str(),-1,preferred.data(),int(preferred.size()),TRUE)==CSTR_EQUAL)return p;
    return {};
}
}
