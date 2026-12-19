#pragma once
#include "gesture_profile_edit.h"
#include "overlay_item_edit.h"
#include "../input/shape_gesture.h"
namespace touchtoys::app {
struct CustomGestureScope {
    uint32_t profile{};
    std::wstring target;
    bool operator==(const CustomGestureScope&)const=default;
};
struct CustomGestureFields {
    CustomGestureScope scope;
    uint32_t index{};
    bool add{},editable{};
    std::wstring label,name;
    int fingers=2;
    input::Stroke points;
    std::optional<BindingValue> action;
};
struct CustomGestureEdit {
    CustomGestureScope scope;
    uint32_t index{};
    bool add{},remove{};
    std::optional<std::wstring> name;
    std::optional<int> fingers;
    std::optional<input::Stroke> points;
    std::optional<BindingValue> action;
    bool Empty()const noexcept{return !add&&!remove&&!name&&!fingers&&!points&&!action;}
};
inline JsonArray CustomGestureList(const JsonObject& root,const CustomGestureScope& s){
    JsonObject options{nullptr};
    if(s.target.empty()){
        if(s.profile)return nullptr;
        auto v=root.GetNamedValue(L"MultiTouch",nullptr);
        if(v&&v.ValueType()==JsonValueType::Object)options=v.GetObject();
    }else options=GestureProfileOptions(root,s.profile,s.target);
    if(!options)return nullptr;
    auto v=options.GetNamedValue(L"Bindings",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array||v.GetArray().Size()>512)return nullptr;
    return v.GetArray();
}
inline bool CustomStrokeValid(const input::Stroke& p){
    if(p.size()<2||p.size()>512)return false;
    for(auto pt:p)if(!std::isfinite(pt.x)||!std::isfinite(pt.y)||std::abs(pt.x)>1000000||std::abs(pt.y)>1000000)return false;
    return input::NormalizeStroke(p).has_value();
}
inline std::optional<input::Stroke> ReadCustomStroke(const JsonObject& row){
    auto v=row.GetNamedValue(L"Points",nullptr);
    if(!v||v.ValueType()!=JsonValueType::Array||v.GetArray().Size()>512)return {};
    input::Stroke p;
    for(auto a:v.GetArray()){
        if(a.ValueType()!=JsonValueType::Object)return {};
        auto obj=a.GetObject();auto x=obj.GetNamedValue(L"X",nullptr),y=obj.GetNamedValue(L"Y",nullptr);
        if(!x||!y||x.ValueType()!=JsonValueType::Number||y.ValueType()!=JsonValueType::Number)return {};
        p.push_back({x.GetNumber(),y.GetNumber()});
    }
    return CustomStrokeValid(p)?std::optional<input::Stroke>(std::move(p)):std::nullopt;
}
inline std::optional<CustomGestureFields> ReadCustomGesture(const JsonObject& row,const CustomGestureScope& scope,uint32_t index){
    auto gesture=row.GetNamedValue(L"Gesture",nullptr);
    if(!gesture||gesture.ValueType()!=JsonValueType::String||gesture.GetString()!=L"Custom")return {};
    CustomGestureFields f;f.scope=scope;f.index=index;
    auto name=row.GetNamedValue(L"Name",nullptr);
    bool validName=!name||name.ValueType()==JsonValueType::String;
    if(name&&validName)f.name=std::wstring(name.GetString());
    auto fingers=row.GetNamedValue(L"Fingers",nullptr);
    bool validFingers=!fingers||(fingers.ValueType()==JsonValueType::Number&&fingers.GetNumber()>=1&&fingers.GetNumber()<=5&&std::floor(fingers.GetNumber())==fingers.GetNumber());
    if(fingers&&validFingers)f.fingers=int(fingers.GetNumber());
    auto paths=row.GetNamedValue(L"Paths",nullptr);
    bool centroid=!paths||(paths.ValueType()==JsonValueType::Array&&paths.GetArray().Size()==0);
    auto points=ReadCustomStroke(row);if(points)f.points=std::move(*points);
    auto action=row.GetNamedValue(L"Action",nullptr);
    if(!action)f.action=BindingValue{};
    else if(action.ValueType()==JsonValueType::Object)f.action=ReadBindingAction(EdgeBindingCount,action.GetObject());
    f.editable=validName&&f.name.size()<=128&&validFingers&&centroid&&points.has_value()&&f.action.has_value();
    return f;
}
inline std::vector<CustomGestureFields> ReadCustomGestures(const JsonObject& root){
    std::vector<CustomGestureFields> out;
    auto append=[&](CustomGestureScope s,const std::wstring& label){
        auto list=CustomGestureList(root,s);if(!list)return;
        if(list.Size()<512){
            CustomGestureFields f;f.scope=s;f.index=512;f.add=true;f.editable=true;f.action=BindingValue{};f.label=label+L" - New";f.name=L"New gesture";out.push_back(std::move(f));
        }
        for(uint32_t i=0;i<list.Size();++i){
            auto v=list.GetAt(i);if(v.ValueType()!=JsonValueType::Object)continue;
            if(auto f=ReadCustomGesture(v.GetObject(),s,i)){
                f->label=label+L" - "+std::to_wstring(i+1)+L" - "+f->name;out.push_back(std::move(*f));
            }
        }
    };
    append({},L"Global");
    for(auto& p:ReadGestureProfiles(root))append({p.index,p.target},p.name.empty()?p.target:p.name);
    return out;
}
inline bool CustomGestureEditValid(const CustomGestureEdit& e){
    if(e.scope.profile>=128||e.scope.target.size()>32767||e.scope.target.find(L'\0')!=e.scope.target.npos||(e.scope.target.empty()&&e.scope.profile))return false;
    if(e.add?e.index!=512:e.index>=512)return false;
    if(e.remove&&(e.add||e.name||e.fingers||e.points||e.action))return false;
    if(e.add&&(!e.name||!e.fingers||!e.points||!e.action))return false;
    if(e.name&&(e.name->size()>128||!LauncherPropertyText(*e.name,128,false)))return false;
    if(e.fingers&&(*e.fingers<1||*e.fingers>5))return false;
    if(e.points&&!CustomStrokeValid(*e.points))return false;
    if(e.action&&!BindingValueValid(EdgeBindingCount,*e.action))return false;
    return true;
}
inline bool ApplyCustomGestureBatch(const JsonObject& root,const std::vector<CustomGestureEdit>& edits){
    // Modify existing rows before removing any raw indices or appending.
    for(const auto& e:edits){
        if(!CustomGestureEditValid(e))return false;
        auto list=CustomGestureList(root,e.scope);if(!list)return false;
        if(e.add)continue;
        if(e.index>=list.Size()||list.GetAt(e.index).ValueType()!=JsonValueType::Object)return false;
        auto row=list.GetObjectAt(e.index);auto f=ReadCustomGesture(row,e.scope,e.index);
        if(!f||!f->editable)return false;
    }
    auto write=[](const JsonObject& row,const CustomGestureEdit& e){
        if(e.name)row.SetNamedValue(L"Name",JsonValue::CreateStringValue(winrt::hstring(*e.name)));
        if(e.fingers)row.SetNamedValue(L"Fingers",JsonValue::CreateNumberValue(*e.fingers));
        if(e.points){
            JsonArray points;
            for(auto p:*e.points){JsonObject pt;pt.SetNamedValue(L"X",JsonValue::CreateNumberValue(p.x));pt.SetNamedValue(L"Y",JsonValue::CreateNumberValue(p.y));points.Append(pt);}
            row.SetNamedValue(L"Points",points);
        }
        if(e.action){if(!row.HasKey(L"Action"))row.SetNamedValue(L"Action",NewItemAction());if(!WriteItemAction(row,L"Action",*e.action))return false;}
        return true;
    };
    for(const auto& e:edits)if(!e.add&&!e.remove){
        if(!write(CustomGestureList(root,e.scope).GetObjectAt(e.index),e))return false;
    }
    std::vector<const CustomGestureEdit*> removes;
    for(const auto& e:edits)if(e.remove)removes.push_back(&e);
    std::sort(removes.begin(),removes.end(),[](auto a,auto b){return a->index>b->index;});
    for(auto e:removes)CustomGestureList(root,e->scope).RemoveAt(e->index);
    for(const auto& e:edits)if(e.add){
        auto list=CustomGestureList(root,e.scope);if(list.Size()>=512)return false;
        JsonObject row;row.SetNamedValue(L"Gesture",JsonValue::CreateStringValue(L"Custom"));row.SetNamedValue(L"Paths",JsonArray{});
        if(!write(row,e))return false;list.Append(row);
    }
    return true;
}
}