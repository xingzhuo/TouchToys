#pragma once
#include "overlay_profile_edit.h"
namespace touchtoys::app {
inline constexpr std::array<const wchar_t*,5> DialPresets{L"Custom",L"Volume",L"Scroll",L"Zoom",L"Undo"};
inline constexpr std::array<const wchar_t*,3> ToolActionKeys{L"Tap",L"Clockwise",L"CounterClockwise"};
struct OverlayItemScope {
    OverlayProfileKind kind{};uint32_t profile{};std::wstring target;
    bool operator==(const OverlayItemScope&)const=default;
};
struct OverlayItemFields {
    uint32_t index{};std::wstring name;
    int preset{-1};std::optional<bool> pinned;
    std::array<std::optional<BindingValue>,3> actions{};
    std::array<std::optional<bool>,2> rotation{};
};
struct OverlayItemGroup {
    OverlayItemScope scope;std::wstring name;
    std::vector<OverlayItemFields> items;
    bool listEditable{};
};
struct OverlayItemListEdit {
    OverlayItemScope scope;
    uint32_t originalCount{};
    std::vector<uint32_t> order;
    std::vector<int> additions; // Ark: 0; Dial: preset index, custom starts disabled.
    bool Empty()const noexcept{
        if(!additions.empty()||order.size()!=originalCount)return false;
        for(size_t i=0;i<order.size();++i)if(order[i]!=i)return false;
        return true;
    }
};
inline uint32_t OverlayItemLimit(OverlayProfileKind kind)noexcept{return kind==OverlayProfileKind::Ark?64u:360u;}
inline bool OverlayItemListEditValid(const OverlayItemListEdit& e){
    if((e.scope.kind!=OverlayProfileKind::Ark&&e.scope.kind!=OverlayProfileKind::Dial)||e.scope.profile>=128||e.scope.target.size()>32767||e.scope.target.find(L'\0')!=e.scope.target.npos||(e.scope.target.empty()&&e.scope.profile))return false;
    auto limit=OverlayItemLimit(e.scope.kind);
    if(e.originalCount>limit||e.order.size()>limit||e.additions.size()>limit||e.order.size()+e.additions.size()>limit)return false;
    if(e.scope.kind==OverlayProfileKind::Dial&&e.order.empty()&&e.additions.empty()&&e.originalCount)return false;
    std::array<bool,360> seen{};
    for(auto i:e.order){if(i>=e.originalCount||seen[i])return false;seen[i]=true;}
    for(auto a:e.additions)if(a<0||size_t(a)>=DialPresets.size()||(e.scope.kind==OverlayProfileKind::Ark&&a!=0))return false;
    return true;
}
struct OverlayItemEdit {
    OverlayItemScope scope;uint32_t index{};
    std::optional<std::wstring> name;std::optional<bool> pinned;
    std::array<std::optional<BindingValue>,3> actions{};
    std::array<std::optional<bool>,2> rotation{};
    bool Empty()const noexcept{
        return !name&&!pinned&&std::none_of(actions.begin(),actions.end(),[](auto& a){return a.has_value();})&&std::none_of(rotation.begin(),rotation.end(),[](auto& a){return a.has_value();});
    }
};
inline JsonObject OverlayItemContainer(const JsonObject& root,const OverlayItemScope& s){
    if(s.kind==OverlayProfileKind::Ark){
        if(s.target.empty()){
            if(s.profile!=0)return nullptr;
            auto a=root.GetNamedValue(L"ArkProfiles",nullptr);
            if(!a||a.ValueType()!=JsonValueType::Array||!a.GetArray().Size())return nullptr;
            auto v=a.GetArray().GetAt(0);if(v.ValueType()!=JsonValueType::Object)return nullptr;
            auto row=v.GetObject();auto target=row.GetNamedValue(L"Target",nullptr);
            if(target&&(target.ValueType()!=JsonValueType::String||!target.GetString().empty()))return nullptr;
            return row;
        }
        return OverlayProfileRow(root,s.kind,s.profile,s.target);
    }
    if(s.kind!=OverlayProfileKind::Dial)return nullptr;
    if(s.target.empty()){
        if(s.profile!=0)return nullptr;
        auto v=root.GetNamedValue(L"Dial",nullptr);
        return v&&v.ValueType()==JsonValueType::Object?v.GetObject():nullptr;
    }
    auto row=OverlayProfileRow(root,s.kind,s.profile,s.target);return row?OverlayOptions(row):nullptr;
}
inline JsonArray OverlayItemList(const JsonObject& root,const OverlayItemScope& s){
    auto container=OverlayItemContainer(root,s);if(!container)return nullptr;
    auto v=container.GetNamedValue(s.kind==OverlayProfileKind::Ark?L"Buttons":L"Tools",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array)return nullptr;
    auto a=v.GetArray();return a.Size()<=(s.kind==OverlayProfileKind::Ark?64u:360u)?a:nullptr;
}
inline std::optional<bool> ItemBool(const JsonObject& row,const wchar_t* key,bool fallback){
    auto v=row.GetNamedValue(key,nullptr);
    if(!v)return fallback;
    return v.ValueType()==JsonValueType::Boolean?std::optional<bool>(v.GetBoolean()):std::nullopt;
}
inline OverlayItemFields ReadOverlayItem(const OverlayItemScope& scope,uint32_t i,const JsonObject& row){
    OverlayItemFields f;f.index=i;
    auto name=row.GetNamedValue(L"Name",nullptr);
    if(scope.kind==OverlayProfileKind::Ark){
        f.pinned=ItemBool(row,L"Pinned",false);
        auto a=row.GetNamedValue(L"Action",nullptr);
        if(a&&a.ValueType()==JsonValueType::Object){
            auto action=a.GetObject();f.actions[0]=ReadBindingAction(EdgeBindingCount,action);
            name=action.GetNamedValue(L"Label",nullptr);
        }
    }else{
        auto p=row.GetNamedValue(L"Preset",nullptr);
        if(!p)f.preset=0;
        else if(p.ValueType()==JsonValueType::String){
            for(size_t k=0;k<DialPresets.size();++k)if(p.GetString()==DialPresets[k])f.preset=int(k);
        }
        for(size_t j=0;j<3;++j){
            auto a=row.GetNamedValue(ToolActionKeys[j],nullptr);
            if(j&&f.preset>0){
                if(!a)f.rotation[j-1]=true;
                else if(a.ValueType()==JsonValueType::Object)f.rotation[j-1]=ItemBool(a.GetObject(),L"Enabled",true);
            }else if(f.preset>=0&&a&&a.ValueType()==JsonValueType::Object)
                f.actions[j]=ReadBindingAction(EdgeBindingCount,a.GetObject());
        }
    }
    if(name&&name.ValueType()==JsonValueType::String)f.name=LauncherText(std::wstring(name.GetString()),128);
    return f;
}
inline std::vector<OverlayItemGroup> ReadOverlayItems(const JsonObject& root){
    std::vector<OverlayItemGroup> groups;
    auto append=[&](OverlayItemScope s,std::wstring name){
        auto list=OverlayItemList(root,s);if(!list)return;
        OverlayItemGroup group{std::move(s),std::move(name),{}};
        for(uint32_t i=0;i<list.Size();++i){
            auto v=list.GetAt(i);if(v.ValueType()==JsonValueType::Object)group.items.push_back(ReadOverlayItem(group.scope,i,v.GetObject()));
        }
        group.listEditable=group.items.size()==list.Size();
        groups.push_back(std::move(group));
    };
    append({OverlayProfileKind::Ark,0,{}},L"Ark - Global");
    append({OverlayProfileKind::Dial,0,{}},L"Dial - Global");
    for(auto& p:ReadOverlayProfiles(root))if(p.kind!=OverlayProfileKind::Ball)
        append({p.kind,p.index,p.target},(p.kind==OverlayProfileKind::Ark?L"Ark - ":L"Dial - ")+(p.name.empty()?p.target:p.name));
    return groups;
}
inline bool OverlayItemEditValid(const OverlayItemEdit& e){
    if((e.scope.kind!=OverlayProfileKind::Ark&&e.scope.kind!=OverlayProfileKind::Dial)||e.scope.profile>=128||e.scope.target.size()>32767||e.scope.target.find(L'\0')!=e.scope.target.npos||e.index>=(e.scope.kind==OverlayProfileKind::Ark?64u:360u))return false;
    if(e.scope.target.empty()&&e.scope.profile!=0)return false;
    if(e.name&&!LauncherPropertyText(*e.name,e.scope.kind==OverlayProfileKind::Ark?20:128,true))return false;
    if(e.scope.kind==OverlayProfileKind::Ark&&(e.actions[1]||e.actions[2]||e.rotation[0]||e.rotation[1]))return false;
    if(e.scope.kind==OverlayProfileKind::Dial&&e.pinned)return false;
    for(auto& a:e.actions)if(a&&!BindingValueValid(EdgeBindingCount,*a))return false;
    return true;
}
inline bool WriteItemAction(const JsonObject& row,const wchar_t* key,const BindingValue& v){
    auto raw=row.GetNamedValue(key,nullptr);if(!raw||raw.ValueType()!=JsonValueType::Object)return false;
    auto action=raw.GetObject();auto before=ReadBindingAction(EdgeBindingCount,action);
    if(!before)return false;if(*before==v)return true;
    if(v.mode==BindingMode::Disabled){action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(false));return true;}
    action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(true));
    action.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(v.mode==BindingMode::Builtin?1:3));
    action.SetNamedValue(L"Command",JsonValue::CreateStringValue(v.mode==BindingMode::Builtin?winrt::hstring(BindingCommands[v.command]):winrt::hstring{}));
    JsonArray keys;for(auto k:v.keys)keys.Append(JsonValue::CreateNumberValue(k));action.SetNamedValue(L"Keys",keys);return true;
}
inline bool ApplyOverlayItem(const JsonObject& root,const OverlayItemEdit& e){
    if(!OverlayItemEditValid(e))return false;
    auto list=OverlayItemList(root,e.scope);if(!list||e.index>=list.Size())return false;
    auto v=list.GetAt(e.index);if(v.ValueType()!=JsonValueType::Object)return false;
    auto row=v.GetObject();auto current=ReadOverlayItem(e.scope,e.index,row);
    if(e.name){
        if(e.scope.kind==OverlayProfileKind::Ark){
            auto a=row.GetNamedValue(L"Action",nullptr);
            if(!a||a.ValueType()!=JsonValueType::Object)return false;
            a.GetObject().SetNamedValue(L"Label",JsonValue::CreateStringValue(winrt::hstring(*e.name)));
        }else row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(*e.name)));
    }
    if(e.pinned){if(!current.pinned)return false;row.SetNamedValue(L"Pinned",JsonValue::CreateBooleanValue(*e.pinned));}
    for(size_t i=0;i<3;++i)if(e.actions[i]){
        if(!current.actions[i]||!WriteItemAction(row,e.scope.kind==OverlayProfileKind::Ark?L"Action":ToolActionKeys[i],*e.actions[i]))return false;
    }
    for(size_t i=0;i<2;++i)if(e.rotation[i]){
        if(!current.rotation[i])return false;
        auto raw=row.GetNamedValue(ToolActionKeys[i+1],nullptr);
        auto a=raw?raw.GetObject():JsonObject{};
        a.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(*e.rotation[i]));row.SetNamedValue(ToolActionKeys[i+1],a);
    }
    return true;
}
inline JsonObject NewItemAction(bool enabled=false){
    JsonObject action;action.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(0));
    action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(enabled));return action;
}
inline bool ApplyOverlayItemList(const JsonObject& root,const OverlayItemListEdit& e){
    if(!OverlayItemListEditValid(e))return false;
    auto list=OverlayItemList(root,e.scope);
    if(!list||list.Size()!=e.originalCount)return false;
    for(auto row:list)if(row.ValueType()!=JsonValueType::Object)return false;
    if(e.Empty())return true;
    JsonArray next;
    for(auto i:e.order)next.Append(list.GetAt(i));
    for(auto preset:e.additions){
        JsonObject row;
        if(e.scope.kind==OverlayProfileKind::Ark){
            row.SetNamedValue(L"Pinned",JsonValue::CreateBooleanValue(false));
            row.SetNamedValue(L"X",JsonValue::CreateNumberValue(70));
            row.SetNamedValue(L"Y",JsonValue::CreateNumberValue((next.Size()%8)*54));
            auto a=NewItemAction();a.SetNamedValue(L"Label",JsonValue::CreateStringValue(L"New button"));row.SetNamedValue(L"Action",a);
        }else{
            row.SetNamedValue(L"Name",JsonValue::CreateStringValue(preset==0?L"New tool":DialPresets[preset]));
            row.SetNamedValue(L"Preset",JsonValue::CreateStringValue(DialPresets[preset]));
            row.SetNamedValue(L"Tap",NewItemAction());
            row.SetNamedValue(L"Clockwise",NewItemAction(preset!=0));
            row.SetNamedValue(L"CounterClockwise",NewItemAction(preset!=0));
        }
        next.Append(row);
    }
    auto container=OverlayItemContainer(root,e.scope);if(!container)return false;
    container.SetNamedValue(e.scope.kind==OverlayProfileKind::Ark?L"Buttons":L"Tools",next);
    return true;
}
}