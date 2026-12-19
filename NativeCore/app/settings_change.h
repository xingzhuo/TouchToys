#pragma once
#include <winrt/Windows.Data.Json.h>
#include <string>
namespace touchtoys::app {
enum class SettingsChange { None, PanelOnly, Input };
using namespace winrt::Windows::Data::Json;
// Object member order is not meaningful; arrays remain ordered. Limit
// recursion and visited nodes: an ambiguous comparison forces a safe stop.
inline bool SameSettingsValue(IJsonValue const& a,IJsonValue const& b,unsigned depth,size_t& budget){
    if(!budget||depth>64)return false;--budget;
    if(!a||!b)return !a&&!b;
    if(a.ValueType()!=b.ValueType())return false;
    switch(a.ValueType()){
    case JsonValueType::Null:return true;
    case JsonValueType::Boolean:return a.GetBoolean()==b.GetBoolean();
    case JsonValueType::Number:return a.GetNumber()==b.GetNumber();
    case JsonValueType::String:return a.GetString()==b.GetString();
    case JsonValueType::Array:{
        auto x=a.GetArray(),y=b.GetArray();if(x.Size()!=y.Size())return false;
        for(uint32_t i=0;i<x.Size();++i)if(!SameSettingsValue(x.GetAt(i),y.GetAt(i),depth+1,budget))return false;
        return true;
    }
    case JsonValueType::Object:{
        auto x=a.GetObject(),y=b.GetObject();if(x.Size()!=y.Size())return false;
        for(auto const& pair:x)if(!y.HasKey(pair.Key())||!SameSettingsValue(pair.Value(),y.GetNamedValue(pair.Key()),depth+1,budget))return false;
        return true;
    }
    }
    return false;
}
inline SettingsChange ClassifySettingsChange(std::string before,std::string after)noexcept{
    try{
        for(auto* s:{&before,&after})if(s->starts_with("\xEF\xBB\xBF"))s->erase(0,3);
        JsonObject a{nullptr},b{nullptr};
        if(!JsonObject::TryParse(winrt::to_hstring(before),a)||!JsonObject::TryParse(winrt::to_hstring(after),b))return SettingsChange::Input;
        size_t budget=100000;
        if(SameSettingsValue(a,b,0,budget))return SettingsChange::None;
        // Only independently applied panel properties. In particular global
        // material, shared custom glass, edge settings, and unknown keys
        // deliberately remain input-generation changes.
        for(auto* root:{&a,&b}){
            for(auto key:{L"Language",L"ControlCenterScale",L"NativeControlCenterMaterial",L"NativeStageMaterial",L"Launchers",L"LauncherSpacing"})if(root->HasKey(key))root->Remove(key);
            auto panels=root->GetNamedValue(L"PanelMaterials",nullptr);
            if(panels&&panels.ValueType()!=JsonValueType::Object)return SettingsChange::Input;
            if(panels){
                auto p=panels.GetObject();
                for(auto key:{L"ControlCenter",L"Stage"})if(p.HasKey(key))p.Remove(key);
                if(!p.Size())root->Remove(L"PanelMaterials");
            }
        }
        budget=100000;
        return SameSettingsValue(a,b,0,budget)?SettingsChange::PanelOnly:SettingsChange::Input;
    }catch(...){return SettingsChange::Input;}
}
}