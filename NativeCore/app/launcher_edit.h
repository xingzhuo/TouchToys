#pragma once
#include "center_launchers.h"
#include "launcher_identity.h"
#include "launcher_properties.h"
#include <tuple>
namespace touchtoys::app {
enum class LauncherEditKind { Add,Remove,Up,Down,Move,Properties,AddShortcut };
struct LauncherEdit {
    LauncherEditKind kind{};
    uint32_t index{};
    std::wstring name,target;
    uint32_t destination{};
    std::optional<std::wstring> iconPath,iconGlyph;
    std::optional<std::vector<WORD>> keys;
};
inline std::optional<std::string> ApplyLauncherEdit(std::string snapshot,const LauncherEdit& edit){
    using namespace winrt::Windows::Data::Json;
    try{
        if(snapshot.starts_with("\xEF\xBB\xBF"))snapshot.erase(0,3);
        JsonObject root{nullptr};
        if(!JsonObject::TryParse(winrt::to_hstring(snapshot),root)||!root.Size())return {};
        auto parsed=ReadCenterLaunchers(root);
        // Do not interpret a filtered list index as a raw JSON index.
        if(parsed.incomplete)return {};
        auto value=root.GetNamedValue(L"Launchers",nullptr);
        JsonArray array=value&&value.ValueType()==JsonValueType::Array?value.GetArray():JsonArray{};
        if(array.Size()!=parsed.entries.size())return {};
        auto setProperties=[&](JsonObject entry,bool shortcut){
            if(!LauncherPropertyText(edit.name,256,false))return false;
            entry.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(LauncherText(edit.name,256))));
            for(auto [field,value,limit]:{std::tuple{L"IconPath",&edit.iconPath,size_t(32767)},std::tuple{L"IconGlyph",&edit.iconGlyph,size_t(8)}}){
                if(*value){
                    if(!LauncherPropertyText(**value,limit,true))return false;
                    entry.SetNamedValue(field,JsonValue::CreateStringValue(winrt::hstring(LauncherText(**value,limit))));
                }
            }
            if(edit.keys){
                if(!shortcut||!KeyboardLauncherSupported({input::CustomKind::Shortcut,{},*edit.keys}))return false;
                JsonArray keys;
                std::vector<WORD> seen;
                for(auto k:*edit.keys){if(std::find(seen.begin(),seen.end(),k)!=seen.end())return false;seen.push_back(k);keys.Append(JsonValue::CreateNumberValue(k));}
                entry.SetNamedValue(L"Keys",keys);
            }
            return true;
        };
        if(edit.kind==LauncherEditKind::AddShortcut){
            if(array.Size()>=256||!edit.keys||!edit.target.empty())return {};
            JsonObject entry;
            entry.SetNamedValue(L"Target",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"MatchTarget",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"IconPath",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"IconGlyph",JsonValue::CreateStringValue(L""));
            if(!setProperties(entry,true))return {};
            array.Append(entry);
        }else if(edit.kind==LauncherEditKind::Add){
            auto name=LauncherText(edit.name,256),target=LauncherText(edit.target,32767);
            if(name.empty()||target.empty()||array.Size()>=256||!input::DecodeCustom(true,2,target,{}).Valid())return {};
            for(auto const& item:parsed.entries)if(item.action.kind==input::CustomKind::Launch&&
                InstalledTargetEqual(item.action.target,target))return {};
            JsonObject entry;
            entry.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(name)));
            entry.SetNamedValue(L"Target",JsonValue::CreateStringValue(winrt::hstring(target)));
            entry.SetNamedValue(L"MatchTarget",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"IconGlyph",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"IconPath",JsonValue::CreateStringValue(L""));
            entry.SetNamedValue(L"Keys",JsonArray{});
            array.Append(entry);
        }else{
            if(edit.index>=array.Size())return {};
            switch(edit.kind){
            case LauncherEditKind::Properties:
                if(!setProperties(array.GetAt(edit.index).GetObject(),parsed.entries[edit.index].action.kind==input::CustomKind::Shortcut))return {};
                break;
            case LauncherEditKind::Remove:array.RemoveAt(edit.index);break;
            case LauncherEditKind::Move:{
                if(edit.destination>=array.Size()||edit.destination==edit.index)return {};
                auto item=array.GetAt(edit.index);
                array.RemoveAt(edit.index);array.InsertAt(edit.destination,item);break;
            }
            case LauncherEditKind::Up:
            case LauncherEditKind::Down:{
                if((edit.kind==LauncherEditKind::Up&&edit.index==0)||(edit.kind==LauncherEditKind::Down&&edit.index+1>=array.Size()))return {};
                const auto other=edit.kind==LauncherEditKind::Up?edit.index-1:edit.index+1;
                auto a=array.GetAt(edit.index),b=array.GetAt(other);
                array.SetAt(other,a);array.SetAt(edit.index,b);break;
            }
            default:return {};
            }
        }
        root.SetNamedValue(L"Launchers",array);
        auto after=ReadCenterLaunchers(root);
        if(after.incomplete||after.entries.size()!=array.Size())return {};
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
}