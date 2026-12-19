#pragma once
#include <winrt/Windows.Data.Json.h>
#include <windows.h>
#include <cmath>
namespace touchtoys::app {
using namespace winrt::Windows::Data::Json;
inline void SetNumber(JsonObject const& o,const wchar_t* key,double n){o.SetNamedValue(key,JsonValue::CreateNumberValue(n));}
inline void SetBool(JsonObject const& o,const wchar_t* key,bool value){o.SetNamedValue(key,JsonValue::CreateBooleanValue(value));}
inline bool Number(JsonObject const& o,const wchar_t* key,double& v,double low,double high,bool integral=false){
    v=o.GetNamedNumber(key,NAN);return std::isfinite(v)&&v>=low&&v<=high&&(!integral||std::floor(v)==v);
}
inline bool Coordinate(JsonObject const& o,const wchar_t* key,double& v){return Number(o,key,v,LONG_MIN,LONG_MAX,true);}
inline bool Flag(JsonObject const& o,const wchar_t* key,bool& b){auto v=o.GetNamedValue(key,nullptr);if(!v||v.ValueType()!=JsonValueType::Boolean)return false;b=v.GetBoolean();return true;}
inline JsonObject Section(JsonObject const& parent,const wchar_t* key){
    auto v=parent.GetNamedValue(key,nullptr);
    if(v&&v.ValueType()==JsonValueType::Object)return v.GetObject();
    if(v&&v.ValueType()!=JsonValueType::Null)throw winrt::hresult_invalid_argument();
    JsonObject child;parent.SetNamedValue(key,child);return child;
}
inline JsonObject Item(JsonArray const& array,uint32_t index){
    if(!array||index>=array.Size()||array.GetAt(index).ValueType()!=JsonValueType::Object)throw winrt::hresult_invalid_argument();
    return array.GetObjectAt(index);
}
inline JsonObject Profile(JsonArray const& a,winrt::hstring const& target,bool ark){
    JsonObject match{nullptr};if(!a)return match;
    for(uint32_t i=0;i<a.Size();++i){
        auto o=Item(a,i);auto t=ark&&i==0?winrt::hstring{}:o.GetNamedString(L"Target",L"");
        if(t==target){if(match)throw winrt::hresult_invalid_argument();match=o;}
    }
    return match;
}
inline bool ExtendedOverlayPatch(JsonObject const& root,JsonObject const& edit){
    const auto op=edit.GetNamedString(L"Operation",L"");
    double x{},y{},w{},h{},slot{},layout{};bool enabled{};
    auto point=[&]{return Coordinate(edit,L"X",x)&&Coordinate(edit,L"Y",y);};
    auto xy=[&](JsonObject const& o){SetNumber(o,L"X",x);SetNumber(o,L"Y",y);};
    if(op==L"ArkPosition"||op==L"ArkEnabled"||op==L"ArkPinned"||op==L"ArkBubble"){
        const auto target=edit.GetNamedString(L"Target");auto profiles=root.GetNamedArray(L"ArkProfiles",nullptr);
        auto p=Profile(profiles,target,true);
        if(!p&&!target.empty())return false;
        if(op==L"ArkPosition"||op==L"ArkEnabled"){
            if(op==L"ArkPosition"?(edit.Size()!=5||!point()):(edit.Size()!=4||!Flag(edit,L"Enabled",enabled)))return false;
            auto update=[&](JsonObject const& o){if(op==L"ArkPosition"){SetNumber(o,L"ArkX",x);SetNumber(o,L"ArkY",y);}else SetBool(o,L"ArkEnabled",enabled);};
            if(p){
                auto options=p.GetNamedObject(L"Options",nullptr);
                if(!options){
                    options=Section(p,L"Options");
                    for(auto key:{L"ArkEnabled",L"ArkSize",L"ArkOpacity",L"ArkIdleOpacity",L"ArkIdleSeconds",L"ArkHoldSeconds",L"ArkMoveOutline",L"ArkMouseEnabled",L"ArkFollow",L"ArkX",L"ArkY",L"ArkShakeToClose"})
                        if(root.HasKey(key))options.SetNamedValue(key,root.GetNamedValue(key));
                }
                update(options);
            }
            if(target.empty())update(root);
            return true;
        }
        if(!p)return false;
        if(op==L"ArkPinned"){
            if(edit.Size()!=4||!Flag(edit,L"Pinned",enabled))return false;
            SetBool(p,L"AllPinned",enabled);return true;
        }
        if(edit.Size()!=9||!Number(edit,L"Index",slot,0,63,true)||!Flag(edit,L"Pinned",enabled)||
            !Number(edit,L"OffsetX",x,-10000,10000)||!Number(edit,L"OffsetY",y,-10000,10000))return false;
        auto buttons=p.GetNamedArray(L"Buttons",nullptr);
        if(!buttons||buttons.Size()>64)return false;
        for(auto const& v:buttons)if(v.ValueType()!=JsonValueType::Object)return false;
        auto b=Item(buttons,uint32_t(slot));
        auto fx=edit.GetNamedValue(L"FixedX"),fy=edit.GetNamedValue(L"FixedY");
        if((fx.ValueType()==JsonValueType::Null)!=(fy.ValueType()==JsonValueType::Null))return false;
        if(fx.ValueType()!=JsonValueType::Null&&(!Coordinate(edit,L"FixedX",w)||!Coordinate(edit,L"FixedY",h)))return false;
        SetBool(b,L"Pinned",enabled);SetNumber(b,L"X",x);SetNumber(b,L"Y",y);
        b.SetNamedValue(L"FixedX",fx);b.SetNamedValue(L"FixedY",fy);return true;
    }
    if(op==L"DialPosition"){
        if(edit.Size()!=5||!point())return false;
        auto target=edit.GetNamedString(L"Target");
        if(target.empty())xy(Section(root,L"Dial"));
        else{auto p=Profile(root.GetNamedArray(L"DialApps",nullptr),target,false);if(!p)return false;xy(Section(p,L"Options"));}
        return true;
    }
    if(op==L"StickPosition"||op==L"StickEnabled"){
        bool right{};if(!Flag(edit,L"Right",right))return false;
        if(op==L"StickPosition"?(edit.Size()!=5||!point()):(edit.Size()!=4||!Flag(edit,L"Enabled",enabled)))return false;
        auto sticks=Section(root,L"MouseJoysticks");
        if(!sticks.GetNamedBoolean(L"Migrated",false)){
            auto pad=root.GetNamedObject(L"VirtualTouchpad",nullptr);
            for(bool r:{false,true}){
                auto child=Section(sticks,r?L"RightDrag":L"Pointer");
                SetBool(child,L"Enabled",pad&&pad.GetNamedBoolean(L"Enabled",false)&&pad.GetNamedBoolean(r?L"RightJoystickEnabled":L"JoystickEnabled",true));
                SetNumber(child,L"Size",pad?pad.GetNamedNumber(r?L"RightJoystickSize":L"JoystickSize",80):80);
                if(pad&&pad.HasKey(r?L"RightJoystickTap":L"JoystickTap"))child.SetNamedValue(L"Tap",pad.GetNamedValue(r?L"RightJoystickTap":L"JoystickTap"));
            }
            SetBool(sticks,L"Migrated",true);
        }
        auto child=Section(sticks,right?L"RightDrag":L"Pointer");if(op==L"StickPosition")xy(child);else SetBool(child,L"Enabled",enabled);return true;
    }
    if(op==L"GamepadLayout"||op==L"GamepadGeometry"){
        auto g=root.GetNamedObject(L"Gamepad",nullptr);if(!g)return false;
        auto layouts=g.GetNamedArray(L"Layouts",nullptr);
        if(layouts){if(layouts.Size()>128)return false;for(auto const& v:layouts)if(v.ValueType()!=JsonValueType::Object||v.GetObject().GetNamedString(L"Target",L"").size()>32767)return false;}
        double oldIndex=g.GetNamedNumber(L"ActiveLayout",0);
        if(!std::isfinite(oldIndex)||oldIndex<0||oldIndex>127||std::floor(oldIndex)!=oldIndex)return false;
        const auto old=uint32_t(oldIndex);
        if(!Number(edit,L"Layout",layout,0,127,true))return false;
        const auto index=uint32_t(layout);
        if(op==L"GamepadLayout"){
            if(edit.Size()!=4||!layouts||old>=layouts.Size())return false;
            auto previous=Item(layouts,old),next=Item(layouts,index);
            if(next.GetNamedString(L"Target",L"")!=edit.GetNamedString(L"Target"))return false;
            if(auto controls=g.GetNamedArray(L"Controls",nullptr))previous.SetNamedValue(L"Controls",controls);
            auto controls=next.GetNamedArray(L"Controls",nullptr);if(!controls)return false;
            g.SetNamedValue(L"Controls",controls);SetNumber(g,L"ActiveLayout",index);return true;
        }
        if(edit.Size()!=14||!point()||!Number(edit,L"Index",slot,0,63,true)||!Number(edit,L"Width",w,20,3840)||!Number(edit,L"Height",h,20,2160))return false;
        auto kind=edit.GetNamedString(L"Kind");auto target=edit.GetNamedString(L"Target");
        JsonObject control{nullptr},mirror{nullptr};
        auto getControl=[&](JsonArray const& a){
            if(!a||a.Size()>64)throw winrt::hresult_invalid_argument();
            for(auto const& v:a)if(v.ValueType()!=JsonValueType::Object)throw winrt::hresult_invalid_argument();
            return Item(a,uint32_t(slot));
        };
        JsonObject l{nullptr};
        if(layouts&&layouts.Size()){l=Item(layouts,index);if(l.GetNamedString(L"Target",L"")!=target)return false;}
        else if(index||!target.empty())return false;
        if(kind==L"Selector")control=g.GetNamedObject(L"LayoutSelector",nullptr);
        else if(kind==L"Shield"){
            if(!l||slot>=32||w<100||h<80)return false;
            if(auto a=l.GetNamedArray(L"Shields",nullptr))control=getControl(a);
            else if(slot==0)control=l.GetNamedObject(L"Shield",nullptr);
        }else if(kind==L"Control"){
            if(index==old&&g.GetNamedArray(L"Controls",nullptr)){
                control=getControl(g.GetNamedArray(L"Controls"));
                // Active Controls is authoritative, including when the mirror is stale.
                if(l)l.SetNamedValue(L"Controls",g.GetNamedArray(L"Controls"));
            }else if(l)control=getControl(l.GetNamedArray(L"Controls",nullptr));
        }else return false;
        if(!control)return false;
        double left{},top{},ww{},hh{};
        if(!Number(edit,L"WorkLeft",left,LONG_MIN/2.,LONG_MAX/2.,true)||!Number(edit,L"WorkTop",top,LONG_MIN/2.,LONG_MAX/2.,true)||
           !Number(edit,L"WorkWidth",ww,0,100000,true)||!Number(edit,L"WorkHeight",hh,0,100000,true))return false;
        auto update=[&](JsonObject const& c){
            xy(c);SetNumber(c,L"Width",w);SetNumber(c,L"Height",h);
            if(kind!=L"Shield"){SetNumber(c,L"Size",w);SetNumber(c,L"WorkLeft",left);SetNumber(c,L"WorkTop",top);SetNumber(c,L"WorkWidth",ww);SetNumber(c,L"WorkHeight",hh);}
        };
        if(kind!=L"Shield"&&(w>600||h>400||((control.GetNamedBoolean(L"Joystick",false)||control.GetNamedBoolean(L"DPad",false))&&(w<48||w>400||h!=w))))return false;
        update(control);return true;
    }
    return false;
}
}