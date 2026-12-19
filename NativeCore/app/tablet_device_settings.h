#pragma once
#include <winrt/Windows.Data.Json.h>
#include <string>
#include <optional>
#include <string_view>
namespace touchtoys::app {
struct TabletVolumePreference {
    std::string document;
    std::wstring reader,target;
    bool changed{};
};
// Preference only. No device mutation, helper launch or input authorization.
inline std::optional<TabletVolumePreference> EditTabletVolumePreference(std::string snapshot,uint8_t mode){
    using namespace winrt::Windows::Data::Json;
    try{
        constexpr const wchar_t* names[]{L"None",L"Block",L"Restore"};
        if(mode>=3)return {};
        auto parse=snapshot;if(parse.starts_with("\xEF\xBB\xBF"))parse.erase(0,3);
        JsonObject root{nullptr};
        if(!JsonObject::TryParse(winrt::to_hstring(parse),root)||!root.Size())return {};
        auto current=root.GetNamedValue(L"TabletButtons",nullptr);
        if(current&&current.ValueType()!=JsonValueType::Object&&current.ValueType()!=JsonValueType::Null)return {};
        JsonObject tablet=current&&current.ValueType()==JsonValueType::Object?current.GetObject():JsonObject{};
        auto reader=std::wstring(tablet.GetNamedString(L"InputPath",L""));
        auto target=std::wstring(tablet.GetNamedString(L"VolumeDevice",L""));
        if(reader.size()>32767||target.size()>32767||reader.find(L'\0')!=std::wstring::npos||target.find(L'\0')!=std::wstring::npos||
            (mode==1&&(reader.empty()||target.empty())))return {};
        const bool changed=tablet.GetNamedString(L"VolumeMode",L"None")!=names[mode];
        if(changed){
            tablet.SetNamedValue(L"VolumeMode",JsonValue::CreateStringValue(names[mode]));
            root.SetNamedValue(L"TabletButtons",tablet);snapshot=winrt::to_string(root.Stringify());
        }
        return TabletVolumePreference{std::move(snapshot),std::move(reader),std::move(target),changed};
    }catch(...){return {};}
}
inline std::optional<std::string> TabletDeviceSelection(std::string snapshot,std::wstring_view reader,std::wstring_view target){
    using namespace winrt::Windows::Data::Json;
    try{
        if(reader.empty()||reader.size()>32767||target.size()>32767||reader.find(L'\0')!=std::wstring_view::npos||target.find(L'\0')!=std::wstring_view::npos)return {};
        if(snapshot.starts_with("\xEF\xBB\xBF"))snapshot.erase(0,3);
        JsonObject root{nullptr};
        if(!JsonObject::TryParse(winrt::to_hstring(snapshot),root)||!root.Size())return {};
        auto current=root.GetNamedValue(L"TabletButtons",nullptr);
        if(current&&current.ValueType()!=JsonValueType::Object&&current.ValueType()!=JsonValueType::Null)return {};
        JsonObject tablet=current&&current.ValueType()==JsonValueType::Object?current.GetObject():JsonObject{};
        const auto mode=tablet.GetNamedString(L"VolumeMode",L"None");
        if(target.empty()&&(mode==L"Block"||mode==L"Power"))return {};
        tablet.SetNamedValue(L"InputPath",JsonValue::CreateStringValue(winrt::hstring(reader)));
        tablet.SetNamedValue(L"VolumeDevice",JsonValue::CreateStringValue(winrt::hstring(target)));
        tablet.SetNamedValue(L"UsagePage",JsonValue::CreateNumberValue(1));
        tablet.SetNamedValue(L"Usage",JsonValue::CreateNumberValue(13));
        root.SetNamedValue(L"TabletButtons",tablet);
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
}