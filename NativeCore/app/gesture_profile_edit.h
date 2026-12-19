#pragma once
#include "gesture_binding_edit.h"
#include "../input/app_identity.h"
#include "launcher_identity.h"
namespace touchtoys::app {
struct ProfileOptionSpec {const wchar_t* key;int min,max,divisor,defaultValue;bool boolean;};
inline constexpr std::array<ProfileOptionSpec,4> ProfileOptionSpecs{{
    {L"HoldOnRelease",0,1,1,1,true},{L"HoldSeconds",100,3000,1000,200,false},
    {L"MaxSpacing",40,3000,1,800,false},{L"MatchStrictness",30,90,1,60,false}
}};
struct GestureProfileAdd {std::wstring name,target;};
inline bool GestureProfileNewTarget(std::wstring_view target){
    if(target.empty()||target.size()>32767)return false;
    auto id=LauncherIdentity(target);
    if(AppIdValid(id)&&id.find(L'!')!=id.npos)return true;
    if(target.size()<8||target[1]!=L':'||target[2]!=L'\\'||target.find(L':',2)!=target.npos||target.find(L'/')!=target.npos)return false;
    auto drive=target[0];if(!((drive>=L'A'&&drive<=L'Z')||(drive>=L'a'&&drive<=L'z')))return false;
    if(CompareStringOrdinal(target.data()+target.size()-4,4,L".exe",4,TRUE)!=CSTR_EQUAL)return false;
    for(auto c:target)if(c<32||c==127||c==L'*'||c==L'?'||c==L'"'||c==L'<'||c==L'>'||c==L'|')return false;
    for(size_t start=3;start<target.size();){
        auto end=target.find(L'\\',start);if(end==target.npos)end=target.size();
        auto part=target.substr(start,end-start);
        if(part.empty()||part==L"."||part==L".."||part.back()==L'.'||part.back()==L' ')return false;
        start=end+1;
    }
    return true;
}
inline bool GestureProfileAddValid(const GestureProfileAdd& add){
    return LauncherPropertyText(add.name,256,false)&&GestureProfileNewTarget(add.target);
}
inline int ReadProfileOption(const JsonObject& options,const ProfileOptionSpec& spec){
    auto v=options.GetNamedValue(spec.key,nullptr);
    if(!v)return spec.defaultValue;
    if(spec.boolean)return v.ValueType()==JsonValueType::Boolean?(v.GetBoolean()?1:0):-1;
    if(v.ValueType()!=JsonValueType::Number||!std::isfinite(v.GetNumber()))return -1;
    return int(std::lround(std::clamp(v.GetNumber(),double(spec.min)/spec.divisor,double(spec.max)/spec.divisor)*spec.divisor));
}
struct GestureProfileFields {
    uint32_t index{};
    std::wstring target,name;
    std::array<int,ProfileOptionSpecs.size()> options{};
    std::optional<bool> enabled;
    std::array<std::optional<BindingValue>,BindingSlotCount> bindings{};
};
struct GestureProfileEdit {
    uint32_t index{};
    std::wstring target;
    std::optional<bool> enabled;
    std::array<std::optional<BindingValue>,BindingSlotCount> bindings{};
    std::optional<std::wstring> name;
    std::array<std::optional<int>,ProfileOptionSpecs.size()> options{};
    bool remove{};
    bool Empty()const noexcept{
        if(name||remove||std::any_of(options.begin(),options.end(),[](const auto& v){return v.has_value();}))return false;
        return !enabled&&std::none_of(bindings.begin(),bindings.end(),[](const auto& v){return v.has_value();});
    }
};
inline std::wstring GestureProfileTarget(const JsonObject& row){
    auto raw=row.GetNamedValue(L"Target",nullptr);
    if(!raw||raw.ValueType()!=JsonValueType::String)return {};
    auto value=std::wstring(raw.GetString());
    if(value.size()>32767||value.find(L'\0')!=value.npos||input::NormalizeTarget(value).empty())return {};
    return value;
}
inline JsonObject GestureProfileOptions(const JsonObject& root,uint32_t index,std::wstring_view expected){
    auto raw=root.GetNamedValue(L"GestureApps",nullptr);
    if(!raw||raw.ValueType()!=JsonValueType::Array)return nullptr;
    auto list=raw.GetArray();if(list.Size()>128||index>=list.Size()||expected.empty())return nullptr;
    auto selected=list.GetAt(index);if(selected.ValueType()!=JsonValueType::Object)return nullptr;
    auto row=selected.GetObject();if(GestureProfileTarget(row)!=expected)return nullptr;
    for(uint32_t i=0;i<list.Size();++i)if(i!=index){
        auto v=list.GetAt(i);if(v.ValueType()!=JsonValueType::Object)continue;
        if(input::MatchTarget(GestureProfileTarget(v.GetObject()),{std::wstring(expected)}))return nullptr;
    }
    auto options=row.GetNamedValue(L"Options",nullptr);
    return options&&options.ValueType()==JsonValueType::Object?options.GetObject():nullptr;
}
inline std::vector<GestureProfileFields> ReadGestureProfiles(const JsonObject& root){
    std::vector<GestureProfileFields> result;
    auto raw=root.GetNamedValue(L"GestureApps",nullptr);
    if(!raw||raw.ValueType()!=JsonValueType::Array)return result;
    auto list=raw.GetArray();if(list.Size()>128)return result;
    for(uint32_t i=0;i<list.Size();++i){
        auto v=list.GetAt(i);if(v.ValueType()!=JsonValueType::Object)continue;
        auto row=v.GetObject();auto target=GestureProfileTarget(row);if(target.empty())continue;
        auto options=GestureProfileOptions(root,i,target);if(!options)continue;
        GestureProfileFields fields;fields.index=i;fields.target=std::move(target);
        auto name=row.GetNamedValue(L"Name",nullptr);
        if(name&&name.ValueType()==JsonValueType::String)fields.name=LauncherText(std::wstring(name.GetString()),256);
        auto enabled=options.GetNamedValue(L"Enabled",nullptr);
        if(!enabled)fields.enabled=false;
        else if(enabled.ValueType()==JsonValueType::Boolean)fields.enabled=enabled.GetBoolean();
        for(size_t k=0;k<ProfileOptionSpecs.size();++k)fields.options[k]=ReadProfileOption(options,ProfileOptionSpecs[k]);
        JsonObject scope;scope.SetNamedValue(L"MultiTouch",options);
        for(size_t j=EdgeBindingCount;j<IndicatorStart;++j)fields.bindings[j]=ReadBindingSlot(scope,j);
        result.push_back(std::move(fields));
    }
    return result;
}
inline bool GestureProfileEditValid(const GestureProfileEdit& edit){
    if(edit.index>=128||edit.target.empty()||edit.target.size()>32767||edit.target.find(L'\0')!=edit.target.npos)return false;
    if(edit.name&&!LauncherPropertyText(*edit.name,256,false))return false;
    for(size_t i=0;i<edit.options.size();++i)if(edit.options[i]&&(*edit.options[i]<ProfileOptionSpecs[i].min||*edit.options[i]>ProfileOptionSpecs[i].max))return false;
    if(edit.remove&&(edit.name||edit.enabled||std::any_of(edit.options.begin(),edit.options.end(),[](const auto& v){return v.has_value();})||std::any_of(edit.bindings.begin(),edit.bindings.end(),[](const auto& v){return v.has_value();})))return false;
    for(size_t i=0;i<BindingSlotCount;++i)if(edit.bindings[i]&&(i<EdgeBindingCount||i>=IndicatorStart||!BindingValueValid(i,*edit.bindings[i])))return false;
    return true;
}
inline bool ApplyGestureProfile(const JsonObject& root,const GestureProfileEdit& edit){
    if(!GestureProfileEditValid(edit))return false;
    auto options=GestureProfileOptions(root,edit.index,edit.target);if(!options)return false;
    if(edit.remove)return true;
    auto row=root.GetNamedArray(L"GestureApps").GetObjectAt(edit.index);
    if(edit.name)row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(LauncherText(*edit.name,256))));
    for(size_t i=0;i<edit.options.size();++i)if(edit.options[i]){
        const auto& spec=ProfileOptionSpecs[i];
        if(ReadProfileOption(options,spec)<0)return false;
        if(spec.boolean)options.SetNamedValue(spec.key,JsonValue::CreateBooleanValue(*edit.options[i]!=0));
        else options.SetNamedValue(spec.key,JsonValue::CreateNumberValue(double(*edit.options[i])/spec.divisor));
    }
    if(edit.enabled){
        auto old=options.GetNamedValue(L"Enabled",nullptr);
        if(old&&old.ValueType()!=JsonValueType::Boolean)return false;
        if((old?old.GetBoolean():false)!=*edit.enabled)options.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(*edit.enabled));
    }
    JsonObject scope;scope.SetNamedValue(L"MultiTouch",options);
    for(size_t i=EdgeBindingCount;i<IndicatorStart;++i)if(edit.bindings[i]&&!ApplyBindingSlot(scope,i,*edit.bindings[i]))return false;
    return true;
}
inline bool ApplyGestureProfileBatch(const JsonObject& root,const std::vector<GestureProfileEdit>& edits,const std::vector<GestureProfileAdd>& adds){
    if(edits.empty()&&adds.empty())return true;
    auto raw=root.GetNamedValue(L"GestureApps",nullptr);
    if(raw&&raw.ValueType()!=JsonValueType::Array)return false;
    auto list=raw?raw.GetArray():JsonArray{};
    if(list.Size()>128)return false;
    std::vector<uint32_t> removals;
    for(const auto& edit:edits){
        if(!ApplyGestureProfile(root,edit))return false;
        if(edit.remove)removals.push_back(edit.index);
    }
    std::sort(removals.rbegin(),removals.rend());
    for(auto i:removals)list.RemoveAt(i);
    for(const auto& add:adds){
        if(!GestureProfileAddValid(add)||list.Size()>=128)return false;
        for(auto value:list)if(value.ValueType()==JsonValueType::Object&&input::MatchTarget(GestureProfileTarget(value.GetObject()),{add.target}))return false;
        auto multi=root.GetNamedValue(L"MultiTouch",nullptr);
        if(!multi||multi.ValueType()!=JsonValueType::Object)return false;
        auto options=JsonObject::Parse(multi.GetObject().Stringify());
        JsonObject row;row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(LauncherText(add.name,256))));
        row.SetNamedValue(L"Target",JsonValue::CreateStringValue(winrt::hstring(add.target)));
        row.SetNamedValue(L"Options",options);list.Append(row);
    }
    root.SetNamedValue(L"GestureApps",list);return true;
}
}