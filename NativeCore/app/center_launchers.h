#pragma once
#include "../input/custom_action.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
namespace touchtoys::app {
struct CenterLauncher {
    std::wstring name;
    input::CustomAction action;
    std::wstring iconPath,iconGlyph;
    bool operator==(const CenterLauncher&)const=default;
};
struct CenterLaunchers {
    std::vector<CenterLauncher> entries;
    bool incomplete{};
    bool operator==(const CenterLaunchers&)const=default;
};
inline std::wstring LauncherText(std::wstring text,size_t maximum){
    if(text.empty()||text.size()>maximum||text.find(L'\0')!=text.npos)return {};
    for(auto c:text)if(c<32||c==127)return {};
    const auto first=text.find_first_not_of(L" "),last=text.find_last_not_of(L" ");
    return first==text.npos?std::wstring{}:text.substr(first,last-first+1);
}
inline CenterLaunchers ReadCenterLaunchers(const winrt::Windows::Data::Json::JsonObject& root){
    using namespace winrt::Windows::Data::Json;
    CenterLaunchers out;
    try{
        auto value=root.GetNamedValue(L"Launchers",nullptr);
        if(!value||value.ValueType()==JsonValueType::Null)return out;
        if(value.ValueType()!=JsonValueType::Array){out.incomplete=true;return out;}
        auto items=value.GetArray();
        if(items.Size()>256){out.incomplete=true;return out;}
        for(auto const& item:items){
            try{
                if(item.ValueType()!=JsonValueType::Object){out.incomplete=true;continue;}
                auto entry=item.GetObject();
                auto target=LauncherText(std::wstring(entry.GetNamedString(L"Target",L"")),32767);
                auto name=LauncherText(std::wstring(entry.GetNamedString(L"Name",L"")),256);
                input::CustomAction action;
                auto list=entry.GetNamedValue(L"Keys",nullptr);
                if(list&&list.ValueType()!=JsonValueType::Null){
                    if(list.ValueType()!=JsonValueType::Array){out.incomplete=true;continue;}
                    auto keys=list.GetArray();
                    if(keys.Size()>32){out.incomplete=true;continue;}
                    if(keys.Size()){
                        std::vector<int> values;
                        bool valid=true;
                        for(auto const& k:keys){
                            if(k.ValueType()!=JsonValueType::Number){valid=false;break;}
                            const auto n=k.GetNumber();
                            if(!std::isfinite(n)||n<1||n>0x205||std::floor(n)!=n){valid=false;break;}
                            values.push_back(int(n));
                        }
                        if(valid)action=input::DecodeCustom(true,3,L"",values);
                        // Never fall back to launching Target on malformed Keys.
                        if(!action.Valid()){out.incomplete=true;continue;}
                    }
                }
                if(!action.Valid()&&!target.empty())action=input::DecodeCustom(true,2,target,{});
                if(!action.Valid()){out.incomplete=true;continue;}
                if(name.empty())name=action.kind==input::CustomKind::Launch?target.substr(0,256):L"Shortcut";
                auto iconPath=LauncherText(std::wstring(entry.GetNamedString(L"IconPath",L"")),32767);
                auto iconGlyph=LauncherText(std::wstring(entry.GetNamedString(L"IconGlyph",L"")),8);
                out.entries.push_back({std::move(name),std::move(action),std::move(iconPath),std::move(iconGlyph)});
            }catch(...){out.incomplete=true;}
        }
    }catch(...){out.incomplete=true;}
    return out;
}
inline std::wstring LauncherMenuLabel(std::wstring_view name){
    std::wstring text;for(auto c:name){if(c==L'&')text+=L'&';text+=c;}return text;
}
}