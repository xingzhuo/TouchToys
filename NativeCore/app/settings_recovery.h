#pragma once
#include "default_settings.h"
#include "config_reader.h"
namespace touchtoys::app {
// Native import is deliberately limited to complete schema-11 snapshots.
// Older partial exports still require the managed compatibility importer.
inline std::optional<std::string> ValidateNativeImport(std::string_view bytes)noexcept{
    try{
        if(bytes.empty()||bytes.size()>8u*1024*1024)return {};
        if(bytes.starts_with("\xEF\xBB\xBF"))bytes.remove_prefix(3);
        auto root=JsonObject::Parse(winrt::to_hstring(bytes));
        auto defaults=JsonObject::Parse(winrt::to_hstring(NativeDefaults()));
        if(root.GetNamedNumber(L"SchemaVersion",0)!=11)return {};
        for(auto pair:defaults){
            auto v=root.GetNamedValue(pair.Key(),nullptr);
            auto expected=pair.Value().ValueType();
            // Nullable legacy fields are intentionally not restricted to null.
            if(expected==JsonValueType::Null)continue;
            if(!v||v.ValueType()!=expected)return {};
        }
        auto ark=root.GetNamedArray(L"ArkProfiles");
        if(!ark.Size()||ark.GetAt(0).ValueType()!=JsonValueType::Object)return {};
        auto target=ark.GetObjectAt(0).GetNamedValue(L"Target",nullptr);
        if(!target||target.ValueType()!=JsonValueType::String||!target.GetString().empty())return {};
        auto config=ParseMaterialConfig(root);
        if(config.arkProfiles.empty()||config.dial.tools.empty())return {};
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
inline std::optional<std::string> NativeResetDocument(std::string_view previous,bool preserveLaunchers)noexcept{
    try{
        auto root=JsonObject::Parse(winrt::to_hstring(NativeDefaults()));
        if(preserveLaunchers){
            if(previous.starts_with("\xEF\xBB\xBF"))previous.remove_prefix(3);
            auto old=JsonObject::Parse(winrt::to_hstring(previous));
            auto launchers=old.GetNamedValue(L"Launchers",nullptr);
            if(!launchers||launchers.ValueType()!=JsonValueType::Array)return {};
            root.SetNamedValue(L"Launchers",launchers);
        }
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
}