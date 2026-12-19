#pragma once
#include "gesture_profile_edit.h"
namespace touchtoys::app {
enum class OverlayProfileKind { Ball,Ark,Dial };
inline constexpr std::array<const wchar_t*,3> OverlayProfileLists{L"BallApps",L"ArkProfiles",L"DialApps"};
inline constexpr std::array<ProfileOptionSpec,8> ArkProfileSpecs{{
    {L"ArkEnabled",0,1,1,0,true},{L"ArkMouseEnabled",0,1,1,1,true},{L"ArkShakeToClose",0,1,1,1,true},
    {L"ArkSize",40,128,1,58,false},{L"ArkOpacity",0,100,100,100,false},{L"ArkIdleOpacity",0,100,100,20,false},
    {L"ArkIdleSeconds",0,10000,1000,2000,false},{L"ArkHoldSeconds",0,3000,1000,200,false}
}};
inline constexpr std::array<ProfileOptionSpec,8> DialProfileSpecs{{
    {L"Size",80,320,1,164,false},{L"Sensitivity",5,400,100,100,false},{L"Opacity",0,100,100,100,false},
    {L"IdleOpacity",0,100,100,35,false},{L"IdleSeconds",0,10000,1000,3000,false},{L"HoldSeconds",100,3000,1000,200,false},
    {L"MouseEnabled",0,1,1,1,true},{L"RotationSound",0,1,1,0,true}
}};
struct OverlayProfileFields {
    OverlayProfileKind kind{};uint32_t index{};std::wstring target,name;
    std::array<int,8> options{};
    std::array<std::optional<BindingValue>,13> actions{};
};
struct OverlayProfileAdd {OverlayProfileKind kind{};std::wstring name,target;};
inline bool OverlayProfileAddValid(const OverlayProfileAdd& a){
    return size_t(a.kind)<OverlayProfileLists.size()&&GestureProfileAddValid({a.name,a.target});
}
struct OverlayProfileEdit {
    OverlayProfileKind kind{};uint32_t index{};std::wstring target;
    std::array<std::optional<int>,8> options{};
    std::array<std::optional<BindingValue>,13> actions{};
    std::optional<std::wstring> name;
    bool remove{};
    bool Empty()const noexcept{
        if(name||remove)return false;
        return std::none_of(options.begin(),options.end(),[](const auto& v){return v.has_value();})&&
            std::none_of(actions.begin(),actions.end(),[](const auto& v){return v.has_value();});
    }
};
inline JsonObject OverlayProfileRow(const JsonObject& root,OverlayProfileKind kind,uint32_t index,std::wstring_view target){
    if(size_t(kind)>=OverlayProfileLists.size()||target.empty())return nullptr;
    auto v=root.GetNamedValue(OverlayProfileLists[size_t(kind)],nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array)return nullptr;
    auto list=v.GetArray();if(list.Size()>128||index>=list.Size())return nullptr;
    // The native Ark parser always assigns the first parsed object to the global profile.
    if(kind==OverlayProfileKind::Ark&&(index==0||list.GetAt(0).ValueType()!=JsonValueType::Object))return nullptr;
    auto raw=list.GetAt(index);if(raw.ValueType()!=JsonValueType::Object)return nullptr;
    auto row=raw.GetObject();if(GestureProfileTarget(row)!=target)return nullptr;
    for(uint32_t i=0;i<list.Size();++i)if(i!=index){
        auto other=list.GetAt(i);if(other.ValueType()!=JsonValueType::Object)continue;
        if(input::MatchTarget(GestureProfileTarget(other.GetObject()),{std::wstring(target)}))return nullptr;
    }
    return row;
}
inline JsonObject OverlayOptions(const JsonObject& row){
    auto v=row.GetNamedValue(L"Options",nullptr);
    return v&&v.ValueType()==JsonValueType::Object?v.GetObject():nullptr;
}
inline JsonObject BallProfileAction(const JsonObject& row,size_t i){
    auto v=row.GetNamedValue(L"Gestures",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array)return nullptr;
    auto list=v.GetArray();if(i>=13||i>=list.Size())return nullptr;
    auto a=list.GetAt(uint32_t(i));return a.ValueType()==JsonValueType::Object?a.GetObject():nullptr;
}
inline std::vector<OverlayProfileFields> ReadOverlayProfiles(const JsonObject& root){
    std::vector<OverlayProfileFields> result;
    for(size_t k=0;k<OverlayProfileLists.size();++k){
        auto v=root.GetNamedValue(OverlayProfileLists[k],nullptr);
        if(!v||v.ValueType()!=JsonValueType::Array)continue;
        auto list=v.GetArray();if(list.Size()>128)continue;
        for(uint32_t i=0;i<list.Size();++i){
            auto raw=list.GetAt(i);if(raw.ValueType()!=JsonValueType::Object)continue;
            auto target=GestureProfileTarget(raw.GetObject());
            auto kind=OverlayProfileKind(k);auto row=OverlayProfileRow(root,kind,i,target);if(!row)continue;
            OverlayProfileFields f;f.kind=kind;f.index=i;f.target=std::move(target);f.options.fill(-1);
            auto name=row.GetNamedValue(L"Name",nullptr);
            if(name&&name.ValueType()==JsonValueType::String)f.name=LauncherText(std::wstring(name.GetString()),256);
            if(kind==OverlayProfileKind::Ball){
                for(size_t j=0;j<f.actions.size();++j)if(auto a=BallProfileAction(row,j))f.actions[j]=ReadBindingAction(EdgeBindingCount,a);
            }else if(auto o=OverlayOptions(row)){
                const auto& specs=kind==OverlayProfileKind::Ark?ArkProfileSpecs:DialProfileSpecs;
                for(size_t j=0;j<specs.size();++j)f.options[j]=ReadProfileOption(o,specs[j]);
            }
            result.push_back(std::move(f));
        }
    }
    return result;
}
inline bool OverlayProfileEditValid(const OverlayProfileEdit& e){
    if(size_t(e.kind)>=OverlayProfileLists.size()||e.index>=128||e.target.empty()||e.target.size()>32767||e.target.find(L'\0')!=e.target.npos)return false;
    const auto& specs=e.kind==OverlayProfileKind::Ark?ArkProfileSpecs:DialProfileSpecs;
    if(e.name&&!LauncherPropertyText(*e.name,256,false))return false;
    if(e.remove&&(e.name||std::any_of(e.options.begin(),e.options.end(),[](const auto& v){return v.has_value();})||std::any_of(e.actions.begin(),e.actions.end(),[](const auto& v){return v.has_value();})))return false;
    for(size_t i=0;i<e.options.size();++i)if(e.options[i]&&(e.kind==OverlayProfileKind::Ball||*e.options[i]<specs[i].min||*e.options[i]>specs[i].max))return false;
    for(const auto& a:e.actions)if(a&&(e.kind!=OverlayProfileKind::Ball||!BindingValueValid(EdgeBindingCount,*a)))return false;
    return true;
}
inline bool ApplyOverlayProfile(const JsonObject& root,const OverlayProfileEdit& e){
    if(!OverlayProfileEditValid(e))return false;
    auto row=OverlayProfileRow(root,e.kind,e.index,e.target);if(!row)return false;
    if(e.remove)return true;
    if(e.name)row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(LauncherText(*e.name,256))));
    if(e.kind==OverlayProfileKind::Ball){
        for(size_t i=0;i<e.actions.size();++i)if(e.actions[i]){
            auto action=BallProfileAction(row,i);if(!action)return false;
            auto before=ReadBindingAction(EdgeBindingCount,action);if(!before)return false;
            auto& value=*e.actions[i];if(*before==value)continue;
            if(value.mode==BindingMode::Disabled){action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(false));continue;}
            action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(true));
            action.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(value.mode==BindingMode::Builtin?1:3));
            action.SetNamedValue(L"Command",JsonValue::CreateStringValue(value.mode==BindingMode::Builtin?winrt::hstring(BindingCommands[value.command]):winrt::hstring{}));
            JsonArray keys;for(auto k:value.keys)keys.Append(JsonValue::CreateNumberValue(k));action.SetNamedValue(L"Keys",keys);
        }
    }else{
        if(std::none_of(e.options.begin(),e.options.end(),[](const auto& v){return v.has_value();}))return true;
        auto options=OverlayOptions(row);if(!options)return false;
        const auto& specs=e.kind==OverlayProfileKind::Ark?ArkProfileSpecs:DialProfileSpecs;
        for(size_t i=0;i<e.options.size();++i)if(e.options[i]){
            auto& spec=specs[i];if(ReadProfileOption(options,spec)<0)return false;
            if(spec.boolean)options.SetNamedValue(spec.key,JsonValue::CreateBooleanValue(*e.options[i]!=0));
            else options.SetNamedValue(spec.key,JsonValue::CreateNumberValue(double(*e.options[i])/spec.divisor));
        }
    }
    return true;
}
inline bool ApplyOverlayProfileBatch(const JsonObject& root,const std::vector<OverlayProfileEdit>& edits,const std::vector<OverlayProfileAdd>& adds){
    for(const auto& e:edits)if(!ApplyOverlayProfile(root,e))return false;
    for(size_t k=0;k<OverlayProfileLists.size();++k){
        std::vector<uint32_t> removals;
        for(const auto& e:edits)if(size_t(e.kind)==k&&e.remove)removals.push_back(e.index);
        bool adding=std::any_of(adds.begin(),adds.end(),[&](const auto& a){return size_t(a.kind)==k;});
        if(removals.empty()&&!adding)continue;
        auto raw=root.GetNamedValue(OverlayProfileLists[k],nullptr);
        if(raw&&raw.ValueType()!=JsonValueType::Array)return false;
        auto list=raw?raw.GetArray():JsonArray{};
        if(list.Size()>128)return false;
        std::sort(removals.rbegin(),removals.rend());
        for(auto i:removals)list.RemoveAt(i);
        for(const auto& a:adds)if(size_t(a.kind)==k){
            if(!OverlayProfileAddValid(a)||list.Size()>=128)return false;
            for(auto v:list)if(v.ValueType()==JsonValueType::Object&&input::MatchTarget(GestureProfileTarget(v.GetObject()),{a.target}))return false;
            JsonObject row;
            if(a.kind==OverlayProfileKind::Ball){
                auto global=root.GetNamedValue(L"Gestures",nullptr);
                if(!global||global.ValueType()!=JsonValueType::Array)return false;
                row.SetNamedValue(L"Gestures",JsonArray::Parse(global.GetArray().Stringify()));
            }else if(a.kind==OverlayProfileKind::Dial){
                auto global=root.GetNamedValue(L"Dial",nullptr);
                if(!global||global.ValueType()!=JsonValueType::Object)return false;
                row.SetNamedValue(L"Options",JsonObject::Parse(global.GetObject().Stringify()));
            }else{
                if(!list.Size()||list.GetAt(0).ValueType()!=JsonValueType::Object)return false;
                auto first=list.GetObjectAt(0);
                auto target=first.GetNamedValue(L"Target",nullptr);
                if(!OverlayOptions(first)||(target&&(target.ValueType()!=JsonValueType::String||!target.GetString().empty())))return false;
                row=JsonObject::Parse(first.Stringify());
            }
            row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(LauncherText(a.name,256))));
            row.SetNamedValue(L"Target",JsonValue::CreateStringValue(winrt::hstring(a.target)));
            list.Append(row);
        }
        root.SetNamedValue(OverlayProfileLists[k],list);
    }
    return true;
}
}