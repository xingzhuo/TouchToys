#pragma once
#include "gesture_binding_edit.h"
namespace touchtoys::app {
inline constexpr size_t TabletBindingCount=15;
using TabletBindingArray=std::array<std::optional<BindingValue>,TabletBindingCount>;
struct TabletBindingLocation {
    bool valid{},inherited{};
    JsonObject tablet{nullptr},actions{nullptr},direct{nullptr},effective{nullptr};
};
inline TabletBindingLocation LocateTabletBinding(const JsonObject& root,size_t slot){
    TabletBindingLocation l;if(slot>=TabletBindingCount)return l;
    auto t=root.GetNamedValue(L"TabletButtons",nullptr);
    if(t&&t.ValueType()!=JsonValueType::Object&&t.ValueType()!=JsonValueType::Null)return l;
    if(t&&t.ValueType()==JsonValueType::Object){
        l.tablet=t.GetObject();auto a=l.tablet.GetNamedValue(L"Actions",nullptr);
        if(a&&a.ValueType()!=JsonValueType::Object&&a.ValueType()!=JsonValueType::Null)return l;
        if(a&&a.ValueType()==JsonValueType::Object){
            l.actions=a.GetObject();auto v=l.actions.GetNamedValue(winrt::hstring(std::to_wstring(slot)),nullptr);
            if(v&&v.ValueType()!=JsonValueType::Object&&v.ValueType()!=JsonValueType::Null)return l;
            if(v&&v.ValueType()==JsonValueType::Object)l.direct=v.GetObject();
        }
    }
    l.effective=l.direct;
    if(l.direct){
        auto k=l.direct.GetNamedValue(L"Kind",nullptr);
        if(k&&k.ValueType()!=JsonValueType::Number)return l;
        if(k&&k.GetNumber()!=0){l.valid=true;return l;}
        if(!ReadBindingAction(EdgeBindingCount,l.direct))return l;
    }
    auto migrated=root.GetNamedValue(L"TabletBindingsMigrated",nullptr);
    if(migrated&&migrated.ValueType()!=JsonValueType::Boolean)return l;
    if((migrated&&migrated.GetBoolean())||(slot!=1&&slot!=2&&slot!=12&&slot!=13)){l.valid=true;return l;}
    auto old=root.GetNamedValue(L"PhysicalKeys",nullptr);
    if(!old||old.ValueType()==JsonValueType::Null){l.valid=true;return l;}
    if(old.ValueType()!=JsonValueType::Array||old.GetArray().Size()>4096)return l;
    for(auto v:old.GetArray()){
        if(v.ValueType()!=JsonValueType::Object)continue;
        auto row=v.GetObject();auto keys=row.GetNamedValue(L"Keys",nullptr);
        if(!keys||keys.ValueType()!=JsonValueType::Array||keys.GetArray().Size()>32)continue;
        unsigned powers=0;bool plus=false,minus=false;
        for(auto k:keys.GetArray())if(k.ValueType()==JsonValueType::Number){
            const auto n=k.GetNumber();if(n==65536)++powers;if(n==0xaf)plus=true;if(n==0xae)minus=true;
        }
        if(!powers||size_t(plus?12:minus?13:powers==3?2:1)!=slot)continue;
        auto a=row.GetNamedValue(L"Action",nullptr);
        if(!a||a.ValueType()==JsonValueType::Null)continue;
        if(a.ValueType()!=JsonValueType::Object)return l;
        auto action=a.GetObject();auto k=action.GetNamedValue(L"Kind",nullptr);
        if(k&&k.ValueType()!=JsonValueType::Number)return l;
        if(k&&k.GetNumber()!=0){l.effective=action;l.inherited=true;break;}
    }
    l.valid=true;return l;
}
inline TabletBindingArray ReadTabletBindings(const JsonObject& root){
    TabletBindingArray result;
    for(size_t i=0;i<result.size();++i){
        auto l=LocateTabletBinding(root,i);
        if(l.valid)result[i]=ReadBindingAction(EdgeBindingCount,l.effective);
    }
    return result;
}
inline bool ApplyTabletBinding(const JsonObject& root,size_t slot,const BindingValue& value){
    if(!BindingValueValid(EdgeBindingCount,value))return false;
    auto l=LocateTabletBinding(root,slot);if(!l.valid)return false;
    auto before=ReadBindingAction(EdgeBindingCount,l.effective);
    if(!before)return false;
    if(*before==value)return true;
    auto tablet=l.tablet?l.tablet:JsonObject{};
    auto actions=l.actions?l.actions:JsonObject{};
    auto a=l.direct?l.direct:JsonObject{};
    if(value.mode==BindingMode::Disabled){
        // Retain a nonzero Kind so the unmigrated PhysicalKeys fallback cannot revive this slot.
        if(l.inherited){
            if(!l.direct)a=JsonObject::Parse(l.effective.Stringify());
            else{
                for(auto pair:l.effective)if(!a.HasKey(pair.Key()))a.SetNamedValue(pair.Key(),pair.Value());
                a.SetNamedValue(L"Kind",l.effective.GetNamedValue(L"Kind"));
                for(auto key:{L"Command",L"Keys"})if(l.effective.HasKey(key))a.SetNamedValue(key,l.effective.GetNamedValue(key));
            }
        }
        a.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(false));
    }else{
        a.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(value.mode==BindingMode::Builtin?1:3));
        a.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(true));
        a.SetNamedValue(L"Command",JsonValue::CreateStringValue(value.mode==BindingMode::Builtin?winrt::hstring(BindingCommands[value.command]):winrt::hstring{}));
        JsonArray keys;for(auto k:value.keys)keys.Append(JsonValue::CreateNumberValue(k));a.SetNamedValue(L"Keys",keys);
    }
    actions.SetNamedValue(winrt::hstring(std::to_wstring(slot)),a);
    tablet.SetNamedValue(L"Actions",actions);root.SetNamedValue(L"TabletButtons",tablet);return true;
}
}