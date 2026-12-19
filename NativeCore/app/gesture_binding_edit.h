#pragma once
#include "launcher_properties.h"
#include "../input/edge_route.h"
#include "../input/indicator_bindings.h"
namespace touchtoys::app {
using namespace winrt::Windows::Data::Json;
inline constexpr std::array<std::wstring_view,8> BindingGestures{L"Tap",L"DoubleTap",L"TripleTap",L"Hold",L"Up",L"Down",L"Left",L"Right"};
inline constexpr size_t EdgeBindingCount=5,GestureBindingCount=33,IndicatorStart=38,BindingSlotCount=44;
struct BindingSlot {int edge{-1},fingers{},gesture{};};
inline BindingSlot BindingSlotAt(size_t index)noexcept{
    if(index<5)return {int(index),0,0};
    if(index==5)return {-1,1,3};
    if(index<IndicatorStart)return {-1,2+int((index-6)/8),int((index-6)%8)};
    return {};
}
inline constexpr std::array<std::wstring_view,18> BindingCommands{
    L"Stage",L"ControlCenter",L"Overview",L"Wheel",L"BallToggle",L"VirtualDial",L"Gamepad",
    L"PreviousApp",L"NextApp",L"StartMenu",L"Desktop",L"AppSettings",L"ArkOn",L"ArkOff",L"ArkToggle",L"ArkMenu",L"ArkMove",L"Touchpad"
};
enum class BindingMode { Disabled,Builtin,Keyboard };
struct BindingValue {
    BindingMode mode{BindingMode::Disabled};
    int command{};
    std::vector<WORD> keys;
    bool operator==(const BindingValue&)const=default;
};
struct BindingLocation {
    JsonArray list{nullptr};
    JsonObject row{nullptr},action{nullptr};
    bool editable{};
};
inline bool BindingValueValid(size_t index,const BindingValue& value){
    if(index>=BindingSlotCount)return false;
    if(value.mode==BindingMode::Disabled)return true;
    if(value.mode==BindingMode::Keyboard){
        if(!KeyboardLauncherSupported({input::CustomKind::Shortcut,{},value.keys}))return false;
        std::vector<WORD> seen;
        for(auto key:value.keys){if(std::find(seen.begin(),seen.end(),key)!=seen.end())return false;seen.push_back(key);}
        return true;
    }
    if(value.mode!=BindingMode::Builtin||value.command<0||size_t(value.command)>=BindingCommands.size())return false;
    const auto command=BindingCommands[value.command];const auto slot=BindingSlotAt(index);
    return slot.edge>=0?input::NativeAction(slot.edge,true,true,1,command)!=input::EdgeAction::None:
        input::DecodeIndicator(true,1,command)!=input::IndicatorCommand::None;
}
inline std::optional<BindingValue> ReadBindingAction(size_t index,JsonObject const& action){
    if(!action)return BindingValue{};
    auto kind=action.GetNamedValue(L"Kind",nullptr),enabled=action.GetNamedValue(L"Enabled",nullptr);
    if((kind&&kind.ValueType()!=JsonValueType::Number)||(enabled&&enabled.ValueType()!=JsonValueType::Boolean))return {};
    const auto k=kind?kind.GetNumber():0.;
    BindingValue result;
    if(k==0)return result;
    if(k==1){
        auto cmd=action.GetNamedValue(L"Command",nullptr);if(!cmd||cmd.ValueType()!=JsonValueType::String)return {};
        auto text=cmd.GetString();auto it=std::find(BindingCommands.begin(),BindingCommands.end(),std::wstring_view(text));
        if(it==BindingCommands.end())return {};
        result.mode=BindingMode::Builtin;result.command=int(it-BindingCommands.begin());
    }else if(k==3){
        auto keys=action.GetNamedValue(L"Keys",nullptr);if(!keys||keys.ValueType()!=JsonValueType::Array)return {};
        for(auto v:keys.GetArray()){
            if(v.ValueType()!=JsonValueType::Number||result.keys.size()>=32)return {};
            auto n=v.GetNumber();if(!std::isfinite(n)||n<1||n>254||std::floor(n)!=n)return {};
            result.keys.push_back(WORD(n));
        }
        result.mode=BindingMode::Keyboard;
    }else return {};
    if(!BindingValueValid(index,result))return {};
    if(enabled&&!enabled.GetBoolean())return BindingValue{};
    return result;
}
inline BindingLocation LocateBinding(JsonObject const& root,size_t index){
    if(index>=BindingSlotCount)return {};
    auto slot=BindingSlotAt(index);
    if(slot.edge>=0){
        auto v=root.GetNamedValue(L"EdgeGestures",nullptr);
        if(!v||v.ValueType()!=JsonValueType::Array)return {};
        auto list=v.GetArray();if(list.Size()!=5)return {};
        auto row=list.GetAt(uint32_t(slot.edge));if(row.ValueType()!=JsonValueType::Object)return {};
        auto action=row.GetObject();return {list,action,action,true};
    }
    auto m=root.GetNamedValue(L"MultiTouch",nullptr);
    if(!m||m.ValueType()!=JsonValueType::Object)return {};
    auto v=m.GetObject().GetNamedValue(L"Bindings",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array)return {};
    auto list=v.GetArray();if(list.Size()>512)return {};
    JsonObject found{nullptr},action{nullptr};
    for(auto entry:list){
        if(entry.ValueType()!=JsonValueType::Object)continue;
        auto row=entry.GetObject();
        auto fingers=row.GetNamedValue(L"Fingers",nullptr),gesture=row.GetNamedValue(L"Gesture",nullptr);
        // Mirror parser defaults for omitted fields; don't append duplicates.
        if((fingers&&fingers.ValueType()!=JsonValueType::Number)||(gesture&&gesture.ValueType()!=JsonValueType::String))continue;
        if((fingers?fingers.GetNumber():2.)!=slot.fingers||(gesture?std::wstring_view(gesture.GetString()):L"Tap")!=BindingGestures[slot.gesture])continue;
        if(found)return {};
        found=row;
        auto a=row.GetNamedValue(L"Action",nullptr);
        if(a&&a.ValueType()!=JsonValueType::Object)return {};
        if(a)action=a.GetObject();
    }
    return {list,found,action,true};
}
inline std::optional<BindingValue> ReadIndicatorSlot(JsonObject const& root,size_t index){
    if(index<IndicatorStart||index>=BindingSlotCount)return {};
    const auto i=index-IndicatorStart;
    auto indicators=root.GetNamedValue(L"IndicatorActions",nullptr);
    if(indicators&&indicators.ValueType()!=JsonValueType::Null){
        if(indicators.ValueType()!=JsonValueType::Object)return {};
        auto action=indicators.GetObject().GetNamedValue(input::IndicatorKeys[i],nullptr);
        if(action&&action.ValueType()!=JsonValueType::Null){
            if(action.ValueType()!=JsonValueType::Object)return {};
            return ReadBindingAction(index,action.GetObject());
        }
    }
    // The parser inherits these defaults when the property is absent.
    constexpr int defaults[]{8,7,2,-1,9,10};
    return defaults[i]<0?BindingValue{}:BindingValue{BindingMode::Builtin,defaults[i],{}};
}
inline bool ApplyIndicatorSlot(JsonObject const& root,size_t index,const BindingValue& value){
    auto current=ReadIndicatorSlot(root,index);
    if(!current||!BindingValueValid(index,value))return false;
    if(*current==value)return true;
    const auto key=input::IndicatorKeys[index-IndicatorStart];
    auto existing=root.GetNamedValue(L"IndicatorActions",nullptr);
    auto obj=existing&&existing.ValueType()==JsonValueType::Object?existing.GetObject():JsonObject{};
    auto old=obj.GetNamedValue(key,nullptr);
    auto action=old&&old.ValueType()==JsonValueType::Object?old.GetObject():JsonObject{};
    if(value.mode==BindingMode::Disabled)action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(false));
    else{
        action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(true));
        action.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(value.mode==BindingMode::Builtin?1:3));
        action.SetNamedValue(L"Command",JsonValue::CreateStringValue(value.mode==BindingMode::Builtin?winrt::hstring(BindingCommands[value.command]):winrt::hstring{}));
        JsonArray keys;for(auto k:value.keys)keys.Append(JsonValue::CreateNumberValue(k));
        action.SetNamedValue(L"Keys",keys);
    }
    obj.SetNamedValue(key,action);root.SetNamedValue(L"IndicatorActions",obj);return true;
}
inline std::optional<BindingValue> ReadBindingSlot(JsonObject const& root,size_t index){
    if(index>=IndicatorStart)return ReadIndicatorSlot(root,index);
    auto location=LocateBinding(root,index);
    if(!location.editable)return {};
    return ReadBindingAction(index,location.action);
}
inline bool ApplyBindingSlot(JsonObject const& root,size_t index,const BindingValue& value){
    if(!BindingValueValid(index,value))return false;
    if(index>=IndicatorStart)return ApplyIndicatorSlot(root,index,value);
    auto location=LocateBinding(root,index);
    if(!location.editable)return false;
    auto current=ReadBindingAction(index,location.action);
    if(!current)return false;
    if(*current==value)return true;
    auto action=location.action?location.action:JsonObject{};
    if(value.mode==BindingMode::Disabled){
        if(location.action)action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(false));
        return true;
    }
    action.SetNamedValue(L"Enabled",JsonValue::CreateBooleanValue(true));
    action.SetNamedValue(L"Kind",JsonValue::CreateNumberValue(value.mode==BindingMode::Builtin?1:3));
    action.SetNamedValue(L"Command",JsonValue::CreateStringValue(value.mode==BindingMode::Builtin?winrt::hstring(BindingCommands[value.command]):winrt::hstring{}));
    JsonArray keys;for(auto key:value.keys)keys.Append(JsonValue::CreateNumberValue(key));
    action.SetNamedValue(L"Keys",keys);
    if(!location.row){
        if(location.list.Size()>=512)return false;
        const auto slot=BindingSlotAt(index);JsonObject row;
        row.SetNamedValue(L"Fingers",JsonValue::CreateNumberValue(slot.fingers));
        row.SetNamedValue(L"Gesture",JsonValue::CreateStringValue(winrt::hstring(BindingGestures[slot.gesture])));
        row.SetNamedValue(L"Action",action);location.list.Append(row);
    }else if(!location.action)location.row.SetNamedValue(L"Action",action);
    return true;
}
}