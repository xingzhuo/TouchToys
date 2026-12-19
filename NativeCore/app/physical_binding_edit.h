#pragma once
#include "overlay_item_edit.h"
#include "../input/physical_state.h"
namespace touchtoys::app {
enum class PhysicalSource {Keyboard,Xbox,Pen};
inline constexpr std::array<const wchar_t*,3> XboxTriggers{L"Press",L"LongPress",L"DoubleClick"};
inline constexpr std::array<const wchar_t*,3> PenTriggers{L"Click",L"LongPress",L"DoubleClick"};
struct XboxButtonChoice {const wchar_t* name;unsigned bit;};
inline constexpr std::array<XboxButtonChoice,16> XboxButtonChoices{{
    {L"D-pad Up",1},{L"D-pad Down",2},{L"D-pad Left",4},{L"D-pad Right",8},
    {L"Start",0x10},{L"Back",0x20},{L"Left stick",0x40},{L"Right stick",0x80},
    {L"LB",0x100},{L"RB",0x200},{L"A",0x1000},{L"B",0x2000},
    {L"X",0x4000},{L"Y",0x8000},{L"LT",0x10000},{L"RT",0x20000}
}};
inline std::wstring FormatXboxMask(unsigned mask){
    std::wstring result;
    for(auto b:XboxButtonChoices)if(mask&b.bit){if(!result.empty())result+=L" + ";result+=b.name;}
    return result;
}
struct PhysicalBindingFields {
    uint32_t index{};PhysicalSource source{};std::wstring name;
    std::optional<BindingValue> action;
    std::optional<std::vector<WORD>> chord;
    std::optional<int> trigger,mask,hold,cancel,confirm;
};
struct PhysicalBindingEdit {
    uint32_t index{};PhysicalSource source{};
    std::optional<std::wstring> name;
    std::optional<BindingValue> action;
    std::optional<std::vector<WORD>> chord;
    std::optional<int> trigger,mask,hold,cancel,confirm;
    bool Empty()const noexcept{return !name&&!action&&!chord&&!trigger&&!mask&&!hold&&!cancel&&!confirm;}
};
inline std::optional<PhysicalSource> ReadPhysicalSource(const JsonObject& row){
    auto source=row.GetNamedValue(L"Source",nullptr);
    if(source&&source.ValueType()!=JsonValueType::String)return {};
    const auto s=source?source.GetString():winrt::hstring(L"Keyboard");
    // Old power mappings belong to the tablet editor, even if source is Other.
    auto keys=row.GetNamedValue(L"Keys",nullptr);
    if(keys&&keys.ValueType()==JsonValueType::Array)for(auto k:keys.GetArray())
        if(k.ValueType()==JsonValueType::Number&&k.GetNumber()==65536)return {};
    if(s==L"Keyboard"||s==L"Other")return PhysicalSource::Keyboard;
    if(s==L"Xbox")return PhysicalSource::Xbox;
    if(s==L"PenTail")return PhysicalSource::Pen;
    return {};
}
inline bool PhysicalChordValid(const std::vector<WORD>& keys){
    if(keys.empty()||keys.size()>32)return false;
    std::vector<WORD> seen;
    for(auto k:keys){
        if(!input::PhysicalBindingKey(k))return false;
        k=input::NormalizePhysical(k);
        if(std::find(seen.begin(),seen.end(),k)!=seen.end())return false;
        seen.push_back(k);
    }
    return true;
}
inline std::optional<std::vector<WORD>> ReadPhysicalChord(const JsonObject& row){
    auto v=row.GetNamedValue(L"Keys",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array||v.GetArray().Size()>32)return {};
    std::vector<WORD> result;
    for(auto k:v.GetArray()){
        if(k.ValueType()!=JsonValueType::Number)return {};
        auto n=k.GetNumber();
        if(!std::isfinite(n)||n<1||n>0x203||std::floor(n)!=n||!input::PhysicalBindingKey(int(n)))return {};
        result.push_back(WORD(n));
    }
    if(!PhysicalChordValid(result))return {};
    return result;
}
inline std::optional<int> ReadPhysicalTrigger(const JsonObject& row,PhysicalSource source){
    if(source==PhysicalSource::Keyboard)return {};
    const auto& names=source==PhysicalSource::Xbox?XboxTriggers:PenTriggers;
    auto v=row.GetNamedValue(source==PhysicalSource::Xbox?L"XboxTrigger":L"PenGesture",nullptr);
    if(!v)return 0;
    if(v.ValueType()!=JsonValueType::String)return {};
    for(size_t i=0;i<names.size();++i)if(v.GetString()==names[i])return int(i);
    return {};
}
inline bool PhysicalMaskValid(int n)noexcept{return n>0&&(unsigned(n)&~0x3f3ffu)==0;}
inline PhysicalBindingFields ReadPhysicalRow(const JsonObject& row,uint32_t index,PhysicalSource source){
    PhysicalBindingFields f;f.index=index;f.source=source;
    auto name=row.GetNamedValue(L"Name",nullptr);
    if(name&&name.ValueType()==JsonValueType::String)f.name=LauncherText(std::wstring(name.GetString()),256);
    auto a=row.GetNamedValue(L"Action",nullptr);
    if(!a)f.action=BindingValue{};
    else if(a.ValueType()==JsonValueType::Object)f.action=ReadBindingAction(EdgeBindingCount,a.GetObject());
    if(source==PhysicalSource::Keyboard)f.chord=ReadPhysicalChord(row);
    else{
        f.trigger=ReadPhysicalTrigger(row,source);
        auto confirm=row.GetNamedValue(L"WheelConfirmWithA",nullptr);
        if(!confirm||confirm.ValueType()==JsonValueType::Null)f.confirm=-1;
        else if(confirm.ValueType()==JsonValueType::Boolean)f.confirm=confirm.GetBoolean()?1:0;
    }
    if(source==PhysicalSource::Xbox){
        auto mask=row.GetNamedValue(L"GamepadButtons",nullptr);
        if(mask&&mask.ValueType()==JsonValueType::Number){
            auto n=mask.GetNumber();if(std::isfinite(n)&&n>=1&&n<=0x3ffff&&std::floor(n)==n&&PhysicalMaskValid(int(n)))f.mask=int(n);
        }
        auto hold=row.GetNamedValue(L"HoldSeconds",nullptr);
        if(!hold)f.hold=600;
        else if(hold.ValueType()==JsonValueType::Number&&std::isfinite(hold.GetNumber()))f.hold=int(std::lround(std::clamp(hold.GetNumber(),.2,5.)*1000));
        if(auto c=ItemBool(row,L"CancelOnRelease",false))f.cancel=*c?1:0;
    }
    return f;
}
inline bool PhysicalLifecycleEligible(const PhysicalBindingFields& f){
    if(!f.action)return false;
    if(f.source==PhysicalSource::Keyboard)return f.chord.has_value();
    if(f.source==PhysicalSource::Xbox)return f.mask&&f.trigger&&f.hold&&f.cancel&&f.confirm;
    return f.trigger&&f.confirm;
}
struct PhysicalListEdit {
    std::vector<uint32_t> order;
    std::vector<PhysicalSource> additions;
};
inline std::optional<std::vector<uint32_t>> PhysicalEditableOrder(const JsonObject& root){
    auto v=root.GetNamedValue(L"PhysicalKeys",nullptr);
    if(!v)return std::vector<uint32_t>{};
    if(v.ValueType()!=JsonValueType::Array||v.GetArray().Size()>512)return {};
    std::vector<uint32_t> result;auto list=v.GetArray();
    for(uint32_t i=0;i<list.Size();++i){
        auto r=list.GetAt(i);if(r.ValueType()!=JsonValueType::Object)continue;
        auto row=r.GetObject();auto source=ReadPhysicalSource(row);
        if(source&&PhysicalLifecycleEligible(ReadPhysicalRow(row,i,*source)))result.push_back(i);
    }
    return result;
}
inline bool PhysicalListEditValid(const PhysicalListEdit& e){
    if(e.order.size()>512||e.additions.size()>512||e.order.size()+e.additions.size()>512)return false;
    std::array<bool,512> seen{};
    for(auto i:e.order){if(i>=512||seen[i])return false;seen[i]=true;}
    for(auto s:e.additions)if(int(s)<0||int(s)>2)return false;
    return true;
}
inline bool ApplyPhysicalList(const JsonObject& root,const PhysicalListEdit& e){
    if(!PhysicalListEditValid(e))return false;
    auto eligible=PhysicalEditableOrder(root);if(!eligible)return false;
    for(auto i:e.order)if(std::find(eligible->begin(),eligible->end(),i)==eligible->end())return false;
    auto raw=root.GetNamedValue(L"PhysicalKeys",nullptr);auto list=raw?raw.GetArray():JsonArray{};
    if(list.Size()-eligible->size()+e.order.size()+e.additions.size()>512)return false;
    if(e.order==*eligible&&e.additions.empty())return true;
    JsonArray next;size_t pos=0;
    for(uint32_t i=0;i<list.Size();++i){
        if(std::find(eligible->begin(),eligible->end(),i)!=eligible->end()){
            if(pos<e.order.size())next.Append(list.GetAt(e.order[pos++]));
        }else next.Append(list.GetAt(i));
    }
    for(auto source:e.additions){
        JsonObject row;row.SetNamedValue(L"Action",NewItemAction());
        row.SetNamedValue(L"Name",JsonValue::CreateStringValue(source==PhysicalSource::Keyboard?L"New keyboard binding":source==PhysicalSource::Xbox?L"New Xbox binding":L"New pen binding"));
        row.SetNamedValue(L"Source",JsonValue::CreateStringValue(source==PhysicalSource::Keyboard?L"Keyboard":source==PhysicalSource::Xbox?L"Xbox":L"PenTail"));
        if(source==PhysicalSource::Keyboard){JsonArray keys;keys.Append(JsonValue::CreateNumberValue(VK_F12));row.SetNamedValue(L"Keys",keys);}
        if(source==PhysicalSource::Xbox){row.SetNamedValue(L"GamepadButtons",JsonValue::CreateNumberValue(0x1000));row.SetNamedValue(L"XboxTrigger",JsonValue::CreateStringValue(L"Press"));}
        if(source==PhysicalSource::Pen)row.SetNamedValue(L"PenGesture",JsonValue::CreateStringValue(L"Click"));
        next.Append(row);
    }
    root.SetNamedValue(L"PhysicalKeys",next);return true;
}
inline std::vector<PhysicalBindingFields> ReadPhysicalBindings(const JsonObject& root){
    std::vector<PhysicalBindingFields> out;
    auto v=root.GetNamedValue(L"PhysicalKeys",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array||v.GetArray().Size()>512)return out;
    auto list=v.GetArray();
    for(uint32_t i=0;i<list.Size();++i){
        auto raw=list.GetAt(i);if(raw.ValueType()!=JsonValueType::Object)continue;
        auto row=raw.GetObject();auto source=ReadPhysicalSource(row);
        if(source)out.push_back(ReadPhysicalRow(row,i,*source));
    }
    return out;
}
inline bool PhysicalBindingEditValid(const PhysicalBindingEdit& e){
    if(e.index>=512||int(e.source)<0||int(e.source)>2)return false;
    if(e.name&&!LauncherPropertyText(*e.name,256,false))return false;
    if(e.action&&!BindingValueValid(EdgeBindingCount,*e.action))return false;
    if(e.chord&&(e.source!=PhysicalSource::Keyboard||!PhysicalChordValid(*e.chord)))return false;
    if(e.trigger&&(e.source==PhysicalSource::Keyboard||*e.trigger<0||*e.trigger>2))return false;
    if(e.mask&&(e.source!=PhysicalSource::Xbox||!PhysicalMaskValid(*e.mask)))return false;
    if(e.hold&&(e.source!=PhysicalSource::Xbox||*e.hold<200||*e.hold>5000))return false;
    if(e.cancel&&(e.source!=PhysicalSource::Xbox||*e.cancel<0||*e.cancel>1))return false;
    if(e.confirm&&(e.source==PhysicalSource::Keyboard||*e.confirm< -1||*e.confirm>1))return false;
    return true;
}
inline bool ApplyPhysicalBinding(const JsonObject& root,const PhysicalBindingEdit& e){
    if(!PhysicalBindingEditValid(e))return false;
    auto v=root.GetNamedValue(L"PhysicalKeys",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array)return false;
    auto list=v.GetArray();if(list.Size()>512||e.index>=list.Size())return false;
    auto raw=list.GetAt(e.index);if(raw.ValueType()!=JsonValueType::Object)return false;
    auto row=raw.GetObject();auto source=ReadPhysicalSource(row);if(!source||*source!=e.source)return false;
    auto f=ReadPhysicalRow(row,e.index,e.source);
    // Never change the trigger of an unsupported action, as it could unexpectedly activate legacy behavior.
    if(!f.action&&!e.Empty())return false;
    if(e.name)row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(*e.name)));
    if(e.action){
        if(!row.HasKey(L"Action"))row.SetNamedValue(L"Action",NewItemAction());
        if(!WriteItemAction(row,L"Action",*e.action))return false;
    }
    if(e.chord){
        if(!f.chord)return false;
        JsonArray keys;for(auto k:*e.chord)keys.Append(JsonValue::CreateNumberValue(k));
        row.SetNamedValue(L"Keys",keys);
    }
    if(e.trigger){
        if(!f.trigger)return false;
        auto xbox=e.source==PhysicalSource::Xbox;
        row.SetNamedValue(xbox?L"XboxTrigger":L"PenGesture",JsonValue::CreateStringValue((xbox?XboxTriggers:PenTriggers)[*e.trigger]));
    }
    if(e.mask){if(!f.mask)return false;row.SetNamedValue(L"GamepadButtons",JsonValue::CreateNumberValue(*e.mask));}
    if(e.hold){if(!f.hold)return false;row.SetNamedValue(L"HoldSeconds",JsonValue::CreateNumberValue(*e.hold/1000.));}
    if(e.cancel){if(!f.cancel)return false;row.SetNamedValue(L"CancelOnRelease",JsonValue::CreateBooleanValue(*e.cancel!=0));}
    if(e.confirm){
        if(!f.confirm)return false;
        if(*e.confirm<0){if(row.HasKey(L"WheelConfirmWithA"))row.Remove(L"WheelConfirmWithA");}
        else row.SetNamedValue(L"WheelConfirmWithA",JsonValue::CreateBooleanValue(*e.confirm!=0));
    }
    return true;
}
}