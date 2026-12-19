#pragma once
#include "material_config.h"
#include "center_launchers.h"
#include "../input/edge_route.h"
#include "../input/edge_geometry.h"
#include "../input/indicator_bindings.h"
#include "../input/multi_session.h"
#include "../input/ball_gesture.h"
#include "../input/ark_state.h"
#include "../input/touchpad_state.h"
#include "../input/mouse_stick.h"
#include "../input/dial_state.h"
#include "../input/gamepad_state.h"
#include "../input/physical_state.h"
#include "../input/tablet_buttons.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

namespace touchtoys::app {
struct MaterialConfig {
    MaterialKind global = MaterialKind::Mica;
    std::map<std::wstring, MaterialKind> panels;
    std::wstring language=L"system";
    bool runOnlyInTabletMode{};
    double controlCenterScale = 1.0;
    int appearanceColorMode=0;
    bool useSystemAccent=true;
    COLORREF accentColor=RGB(30,144,255);
    CenterLaunchers launchers;
    input::EdgeBindings edgeBindings{};
    input::TopEdgeConfig topEdges{};
    input::IndicatorBindings indicatorBindings{};
    bool showBottomIndicator=true;
    input::MultiOptions multiTouch;
    input::BallConfig ball;
    input::PadConfig touchpad;
    input::DialConfig dial;
    input::GamepadConfig gamepad;
    std::vector<input::XboxBinding> xboxBindings;
    std::vector<input::PhysicalBinding> physicalBindings;
    std::vector<input::PenBinding> penBindings;
    input::TabletButtonConfig tabletButtons;
    std::vector<input::DialProfile> dialApps;
    std::array<input::MouseStickConfig,2> mouseSticks{input::MouseStickConfig(false),input::MouseStickConfig(true)};
    std::vector<input::BallProfile> ballApps;
    std::vector<input::ArkProfile> arkProfiles{input::ArkProfile{}};
    bool globalEdgeWide=true, transparentEdgeMode=false;
    std::vector<input::MultiProfile> gestureApps;
    render::GlassStyle custom{};
    std::optional<MaterialKind> AtriumFor(const std::wstring& group)const{
        if(!SupportsAtrium(group))return {};
        auto it=panels.find(group);
        if(it==panels.end()||!IsAtrium(it->second))return {};
        return it->second;
    }
    MaterialKind For(const std::wstring& group) const {
        auto it = panels.find(group);
        return it == panels.end() ? global : it->second;
    }
};

inline MaterialConfig ParseMaterialConfig(const winrt::Windows::Data::Json::JsonObject& root) {
    using namespace winrt::Windows::Data::Json;
    MaterialConfig result;
    result.launchers=ReadCenterLaunchers(root);
    auto decode = [](IJsonValue const& v, MaterialKind fallback) {
        if (!v || v.ValueType() != JsonValueType::Number) return fallback;
        double n = v.GetNumber();
        if (!std::isfinite(n) || n < 0 || n > 9 || std::floor(n) != n) return fallback;
        return MigrateMaterial(static_cast<std::uint32_t>(n));
    };
    result.language=root.GetNamedString(L"Language",L"system");
    auto colorMode=root.GetNamedValue(L"AppearanceColorMode",nullptr);
    if(colorMode&&colorMode.ValueType()==JsonValueType::Number){auto n=colorMode.GetNumber();if(n==1||n==2)result.appearanceColorMode=int(n);}
    auto systemAccent=root.GetNamedValue(L"UseSystemAccent",nullptr);
    if(systemAccent&&systemAccent.ValueType()==JsonValueType::Boolean)result.useSystemAccent=systemAccent.GetBoolean();
    auto color=root.GetNamedValue(L"AccentColor",nullptr);
    if(color&&color.ValueType()==JsonValueType::String){auto v=color.GetString();if(v.size()==7&&v[0]==L'#'&&wcsspn(v.c_str()+1,L"0123456789ABCDEFabcdef")==6){auto rgb=wcstoul(v.c_str()+1,nullptr,16);result.accentColor=RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255);}}
    const auto tabletOnly=root.GetNamedValue(L"RunOnlyInTabletMode",nullptr);
    result.runOnlyInTabletMode=tabletOnly&&tabletOnly.ValueType()==JsonValueType::Boolean&&tabletOnly.GetBoolean();
    result.showBottomIndicator=root.GetNamedBoolean(L"ShowBottomIndicator",true);
    const auto clamp=[](double x,double lo,double hi,double fallback){
        return std::isfinite(x)?std::clamp(x,lo,hi):fallback;
    };
    result.topEdges.left=clamp(root.GetNamedNumber(L"CompatibilityLeftWidth",100./3),5,50,100./3);
    result.topEdges.right=clamp(root.GetNamedNumber(L"CompatibilityRightWidth",100./3),5,50,100./3);
    result.topEdges.height=clamp(root.GetNamedNumber(L"CompatibilityTopHeight",gesture_defaults::CompatibilityTopDefaultDip),
        gesture_defaults::CompatibilityHeightMinDip,gesture_defaults::CompatibilityHeightMaxDip,gesture_defaults::CompatibilityTopDefaultDip);
    const auto alpha=clamp(root.GetNamedNumber(L"TopEdgeOpacity",.2),.01,1,.2);
    result.topEdges.opacity={0.,alpha,0.,0.,alpha};
    if(auto regions=root.GetNamedArray(L"CompatibilityRegionOpacity",nullptr); regions && regions.Size()==5) {
        for(int i=0;i<5;++i) {
            const auto v=regions.GetAt(i);
            if(v.ValueType()==JsonValueType::Number)
                result.topEdges.opacity[i]=clamp(v.GetNumber(),0,1,0);
        }
    }
    const auto custom=[](JsonObject const& binding) {
        std::vector<int> keys;
        const auto kind=binding.GetNamedNumber(L"Kind",0);
        if(auto list=binding.GetNamedArray(L"Keys",nullptr); kind==3 && list) {
            if(list.Size()>32) return input::CustomAction{};
            for(auto const& v:list) {
                if(v.ValueType()!=JsonValueType::Number) return input::CustomAction{};
                double n=v.GetNumber();
                if(!std::isfinite(n) || n<=0 || n>0x205 || std::floor(n)!=n || (!input::SupportedInput(static_cast<int>(n)) && !input::BrightnessKey(static_cast<WORD>(n)))) return input::CustomAction{};
                keys.push_back(static_cast<int>(n));
            }
        }
        auto command=binding.GetNamedString(L"Command",L"");
        return input::DecodeCustom(binding.GetNamedBoolean(L"Enabled",true),kind,
            std::wstring_view(command.c_str(),command.size()),keys);
    };
    result.ball.enabled=root.GetNamedBoolean(L"BallEnabled",true);
    result.ball.mouse=root.GetNamedBoolean(L"MouseEnabled",true);
    result.ball.size=clamp(root.GetNamedNumber(L"BallSize",58),40,128,58);
    result.ball.holdMs=1000*clamp(root.GetNamedNumber(L"HoldSeconds",.2),.1,3,.2);
    result.ball.opacity=clamp(root.GetNamedNumber(L"Opacity",1),0,1,1);
    result.ball.idleOpacity=clamp(root.GetNamedNumber(L"IdleOpacity",.2),0,1,.2);
    result.ball.idleMs=1000*clamp(root.GetNamedNumber(L"IdleSeconds",2),0,3600,2);
    result.ball.shakeToClose=root.GetNamedBoolean(L"BallShakeToClose",true);
    result.ball.confirmWithA=root.GetNamedBoolean(L"WheelConfirmWithA",false);
    result.ball.cancelOutside=root.GetNamedBoolean(L"WheelCancelOutside",false);
    result.ball.cancelRadius=clamp(root.GetNamedNumber(L"WheelCancelRadius",2),1,6,2);
    auto bx=root.GetNamedValue(L"BallX",nullptr),by=root.GetNamedValue(L"BallY",nullptr);
    if(bx && by && bx.ValueType()==JsonValueType::Number && by.ValueType()==JsonValueType::Number) {
        const auto x=bx.GetNumber(),y=by.GetNumber();
        if(std::isfinite(x)&&std::isfinite(y)&&x>=LONG_MIN&&x<=LONG_MAX&&y>=LONG_MIN&&y<=LONG_MAX)
            result.ball.position=POINT{LONG(x),LONG(y)};
    }
    const auto parseBall=[&](JsonArray const& gestures) {
        auto actions=input::BallConfig{}.actions;
        for(uint32_t i=0;gestures && i<gestures.Size() && i<actions.size();++i) {
            auto v=gestures.GetAt(i);
            if(v.ValueType()!=JsonValueType::Object) continue;
            auto b=v.GetObject();auto& a=actions[i];
            const double kind=b.GetNamedNumber(L"Kind",0);
            a.enabled=b.GetNamedBoolean(L"Enabled",true) && kind!=0;
            a.command=kind==1?std::wstring(b.GetNamedString(L"Command",L"")):L"";
            a.label=b.GetNamedString(L"Label",L"");if(a.label.size()>20) a.label.resize(20);
            a.icon=b.GetNamedString(L"Icon",L"");if(a.icon.size()>2) a.icon.clear();
            a.iconPath=b.GetNamedString(L"IconPath",L"");if(a.iconPath.size()>32767) a.iconPath.clear();
            a.iconFont=input::BallIconFont(std::wstring(b.GetNamedString(L"IconFont",L"Segoe Fluent Icons")));
            a.appearance=unsigned(clamp(b.GetNamedNumber(L"AppearanceDestination",3),0,3,3));
            a.color=input::BallTextColor(std::wstring(b.GetNamedString(L"TextColor",L"#FFFFFF")));
            a.textOpacity=clamp(b.GetNamedNumber(L"TextOpacity",.8),0,1,.8);
            a.custom=custom(b);
        }
        return actions;
    };
    result.ball.actions=parseBall(root.GetNamedArray(L"Gestures",nullptr));
    if(auto profiles=root.GetNamedArray(L"BallApps",nullptr)) for(const auto& v:profiles) {
        if(result.ballApps.size()>=128) break;
        if(v.ValueType()!=JsonValueType::Object) continue;
        auto b=v.GetObject();auto target=b.GetNamedString(L"Target",L"");
        if(target.empty() || target.size()>32767) continue;
        result.ballApps.push_back({std::wstring(target),parseBall(b.GetNamedArray(L"Gestures",nullptr))});
    }
    const auto arkBinding=[&](JsonObject const& b) {
        input::BallBinding a;
        if(!b) return a;
        const auto kind=b.GetNamedNumber(L"Kind",0);
        a.enabled=b.GetNamedBoolean(L"Enabled",true)&&kind!=0;
        a.command=kind==1?std::wstring(b.GetNamedString(L"Command",L"")):L"";
        a.label=b.GetNamedString(L"Label",L"");if(a.label.size()>20) a.label.resize(20);
        a.icon=b.GetNamedString(L"Icon",L"");if(a.icon.size()>2) a.icon.clear();
        a.iconPath=b.GetNamedString(L"IconPath",L"");if(a.iconPath.size()>32767) a.iconPath.clear();
        a.iconFont=input::BallIconFont(std::wstring(b.GetNamedString(L"IconFont",L"Segoe Fluent Icons")));
        a.color=input::BallTextColor(std::wstring(b.GetNamedString(L"TextColor",L"#FFFFFF")));
        a.textOpacity=clamp(b.GetNamedNumber(L"TextOpacity",.8),0,1,.8);
        a.custom=custom(b);return a;
    };
    std::array<bool,15> tabletConfigured{};
    if(auto tablet=root.GetNamedObject(L"TabletButtons",nullptr)){
        auto path=tablet.GetNamedString(L"InputPath",L"");
        if(path.size()<=32767)result.tabletButtons.path=path;
        auto device=tablet.GetNamedString(L"VolumeDevice",L"");
        if(device.size()<=32767)result.tabletButtons.volumeDevice=device;
        const auto mode=tablet.GetNamedString(L"VolumeMode",L"None");
        result.tabletButtons.mode=mode==L"Block"?input::TabletVolumeMode::Block:mode==L"Power"?input::TabletVolumeMode::Power:mode==L"Restore"?input::TabletVolumeMode::Restore:input::TabletVolumeMode::None;
        if(auto actions=tablet.GetNamedObject(L"Actions",nullptr)){
            for(unsigned i=0;i<15;++i){
                auto key=winrt::hstring(std::to_wstring(i));
                if(auto a=actions.GetNamedObject(key,nullptr)){
                    result.tabletButtons.actions[i]=arkBinding(a);
                    tabletConfigured[i]=a.GetNamedNumber(L"Kind",0)!=0;
                }
            }
        }
    }
    // Read the same legacy power slots without writing or reviving a binding
    // whose migration marker is already set.
    if(!root.GetNamedBoolean(L"TabletBindingsMigrated",false))
        if(auto old=root.GetNamedArray(L"PhysicalKeys",nullptr))for(auto const& item:old){
            if(item.ValueType()!=JsonValueType::Object)continue;
            auto o=item.GetObject();auto keys=o.GetNamedArray(L"Keys",nullptr);
            if(!keys||keys.Size()>32)continue;
            unsigned powers=0;bool plus=false,minus=false;
            for(auto const& key:keys)if(key.ValueType()==JsonValueType::Number){
                const double value=key.GetNumber();if(value==65536)++powers;if(value==0xaf)plus=true;if(value==0xae)minus=true;
            }
            if(!powers)continue;
            const unsigned slot=plus?12:minus?13:powers==3?2:1;
            auto a=o.GetNamedObject(L"Action",nullptr);
            if(!tabletConfigured[slot]&&a&&a.GetNamedBoolean(L"Enabled",true)&&a.GetNamedNumber(L"Kind",0)!=0){
                result.tabletButtons.actions[slot]=arkBinding(a);tabletConfigured[slot]=true;
            }
        }
    const auto arkPoint=[](JsonObject const& o,const wchar_t* xKey,const wchar_t* yKey)->std::optional<POINT> {
        auto x=o.GetNamedValue(xKey,nullptr),y=o.GetNamedValue(yKey,nullptr);
        if(!x||!y||x.ValueType()!=JsonValueType::Number||y.ValueType()!=JsonValueType::Number) return {};
        auto a=x.GetNumber(),b=y.GetNumber();
        if(!std::isfinite(a)||!std::isfinite(b)||a<LONG_MIN||a>LONG_MAX||b<LONG_MIN||b>LONG_MAX) return {};
        return POINT{LONG(a),LONG(b)};
    };
    const auto arkOptions=[&](input::ArkProfile& p,JsonObject const& o) {
        p.enabled=o.GetNamedBoolean(L"ArkEnabled",false);
        p.mouse=o.GetNamedBoolean(L"ArkMouseEnabled",true);
        p.follow=o.GetNamedBoolean(L"ArkFollow",true);
        p.shake=o.GetNamedBoolean(L"ArkShakeToClose",true);
        p.size=clamp(o.GetNamedNumber(L"ArkSize",58),40,128,58);
        p.opacity=clamp(o.GetNamedNumber(L"ArkOpacity",1),0,1,1);
        p.idleOpacity=clamp(o.GetNamedNumber(L"ArkIdleOpacity",.2),0,1,.2);
        p.idleMs=1000*clamp(o.GetNamedNumber(L"ArkIdleSeconds",2),0,10,2);
        p.holdMs=1000*clamp(o.GetNamedNumber(L"ArkHoldSeconds",.2),0,3,.2);
        p.position=arkPoint(o,L"ArkX",L"ArkY");
    };
    arkOptions(result.arkProfiles[0],root);
    if(auto profiles=root.GetNamedArray(L"ArkProfiles",nullptr); profiles && profiles.Size()) {
        std::vector<input::ArkProfile> parsed;
        for(const auto& v:profiles) {
            if(parsed.size()>=128) break;
            if(v.ValueType()!=JsonValueType::Object) continue;
            auto b=v.GetObject();input::ArkProfile p;
            if(auto o=b.GetNamedObject(L"Options",nullptr)) arkOptions(p,o);else arkOptions(p,root);
            p.target=parsed.empty()?L"":std::wstring(b.GetNamedString(L"Target",L""));
            if(!parsed.empty() && (p.target.empty()||p.target.size()>32767)) continue;
            auto follow=b.GetNamedValue(L"Follow",nullptr);
            if(follow && follow.ValueType()==JsonValueType::Boolean) p.follow=follow.GetBoolean();
            p.allPinned=b.GetNamedBoolean(L"AllPinned",false);
            p.color=input::BallTextColor(std::wstring(b.GetNamedString(L"Color",L"#30343B")));
            p.bubbleColor=input::BallTextColor(std::wstring(b.GetNamedString(L"BubbleColor",L"#30343B")));
            p.panelOpacity=clamp(b.GetNamedNumber(L"Opacity",1),0,1,1);
            p.bubbleOpacity=clamp(b.GetNamedNumber(L"BubbleOpacity",1),0,1,1);
            constexpr const wchar_t* names[]={L"Tap",L"DoubleTap",L"TripleTap",L"Drag",L"Hold"};
            for(int i=0;i<5;++i) if(auto g=b.GetNamedObject(names[i],nullptr)) p.gestures[i]=arkBinding(g);
            if(auto bubbles=b.GetNamedArray(L"Buttons",nullptr)) {
                p.bubbles.clear();
                for(const auto& item:bubbles) {
                    if(p.bubbles.size()>=64) break;
                    if(item.ValueType()!=JsonValueType::Object) continue;
                    auto o=item.GetObject();input::ArkBubble bubble;
                    bubble.pinned=o.GetNamedBoolean(L"Pinned",false);
                    bubble.x=clamp(o.GetNamedNumber(L"X",0),-10000,10000,0);
                    bubble.y=clamp(o.GetNamedNumber(L"Y",0),-10000,10000,0);
                    bubble.fixed=arkPoint(o,L"FixedX",L"FixedY");
                    auto action=o.GetNamedObject(L"Action",nullptr);
                    bubble.action=arkBinding(action);bubble.keyBinding=action && action.GetNamedNumber(L"Kind",0)==3;
                    p.bubbles.push_back(std::move(bubble));
                }
            }
            parsed.push_back(std::move(p));
        }
        if(!parsed.empty()) result.arkProfiles=std::move(parsed);
    }
    if(auto o=root.GetNamedObject(L"VirtualTouchpad",nullptr)) {
        auto& p=result.touchpad;
        p.enabled=o.GetNamedBoolean(L"Enabled",false);p.shake=o.GetNamedBoolean(L"ShakeToClose",true);
        p.width=clamp(o.GetNamedNumber(L"Width",360),180,900,360);
        p.height=clamp(o.GetNamedNumber(L"Height",260),140,700,260);
        p.opacity=clamp(o.GetNamedNumber(L"Opacity",.75),0,1,.75);
        p.idleOpacity=clamp(o.GetNamedNumber(L"IdleOpacity",.4),0,1,.4);
        p.holdMs=1000*clamp(o.GetNamedNumber(L"GestureHoldSeconds",.5),.1,3,.5);
        p.middleWidth=clamp(o.GetNamedNumber(L"MiddleWidth",36),20,160,36);
        p.middleHeight=clamp(o.GetNamedNumber(L"MiddleHeight",64),24,120,64);
        p.position=arkPoint(o,L"X",L"Y");
        auto value=o.GetNamedValue(L"ButtonPlacement",nullptr);
        const auto place=value && value.ValueType()==JsonValueType::String?value.GetString():winrt::hstring{};
        p.placement=place==L"Top"?input::PadPlacement::Top:place==L"Left"?input::PadPlacement::Left:
            place==L"Right"?input::PadPlacement::Right:place==L"Bottom"?input::PadPlacement::Bottom:
            o.GetNamedBoolean(L"ButtonsOnTop",false)?input::PadPlacement::Top:input::PadPlacement::Bottom;
        if(auto actions=o.GetNamedObject(L"MiddleActions",nullptr)) {
            for(size_t i=0;i<8;++i) if(auto a=actions.GetNamedObject(input::PadGestureNames[i],nullptr)) p.middle[i]=arkBinding(a);
        }
        if(auto gestures=o.GetNamedArray(L"Gestures",nullptr)) {
            p.gestures.clear();
            for(const auto& v:gestures) {
                if(v.ValueType()!=JsonValueType::Object) continue;
                auto b=v.GetObject();const double n=b.GetNamedNumber(L"Fingers",0);
                if(n<2||n>5||std::floor(n)!=n) continue;
                auto name=b.GetNamedString(L"Gesture",L"");
                auto it=std::find(input::PadGestureNames.begin(),input::PadGestureNames.end(),std::wstring_view(name));
                if(it==input::PadGestureNames.end()) continue;
                auto g=static_cast<input::PadGesture>(it-input::PadGestureNames.begin());
                if(n!=2 && (g==input::PadGesture::PinchIn||g==input::PadGesture::PinchOut)) continue;
                p.gestures.try_emplace(std::make_pair(int(n),g),arkBinding(b.GetNamedObject(L"Action",nullptr)));
            }
            input::PadConfig defaults;
            for(auto& [k,a]:defaults.gestures) p.gestures.try_emplace(k,a);
        }
    }
    auto stickOptions=root.GetNamedObject(L"MouseJoysticks",nullptr);
    if(stickOptions && stickOptions.GetNamedBoolean(L"Migrated",false)) {
        for(size_t i=0;i<2;++i) if(auto o=stickOptions.GetNamedObject(i?L"RightDrag":L"Pointer",nullptr)) {
            auto& j=result.mouseSticks[i];
            j.enabled=o.GetNamedBoolean(L"Enabled",false);j.shake=o.GetNamedBoolean(L"ShakeToClose",true);
            j.size=clamp(o.GetNamedNumber(L"Size",80),32,160,80);j.opacity=clamp(o.GetNamedNumber(L"Opacity",.75),0,1,.75);
            j.position=arkPoint(o,L"X",L"Y");
            if(auto tap=o.GetNamedObject(L"Tap",nullptr)) j.tap=arkBinding(tap);
        }
    } else if(auto o=root.GetNamedObject(L"VirtualTouchpad",nullptr)) {
        for(size_t i=0;i<2;++i) {
            auto& j=result.mouseSticks[i];
            j.enabled=result.touchpad.enabled && o.GetNamedBoolean(i?L"RightJoystickEnabled":L"JoystickEnabled",true);
            j.size=clamp(o.GetNamedNumber(i?L"RightJoystickSize":L"JoystickSize",80),32,160,80);
            if(auto tap=o.GetNamedObject(i?L"RightJoystickTap":L"JoystickTap",nullptr)) j.tap=arkBinding(tap);
        }
    }
    const auto parseDial=[&](JsonObject const& o) {
        input::DialConfig d;
        if(!o) return d;
        d.size=clamp(o.GetNamedNumber(L"Size",164),80,320,164);
        d.sensitivity=clamp(o.GetNamedNumber(L"Sensitivity",1),.05,4,1);
        d.opacity=clamp(o.GetNamedNumber(L"Opacity",1),0,1,1);
        d.idleOpacity=clamp(o.GetNamedNumber(L"IdleOpacity",.35),0,1,.35);
        d.idleMs=1000*clamp(o.GetNamedNumber(L"IdleSeconds",3),0,10,3);
        d.holdMs=1000*clamp(o.GetNamedNumber(L"HoldSeconds",.2),.1,3,.2);
        d.mouse=o.GetNamedBoolean(L"MouseEnabled",true);d.sound=o.GetNamedBoolean(L"RotationSound",false);
        d.moveOutline=o.GetNamedBoolean(L"MoveOutline",true);d.hint=o.GetNamedBoolean(L"CenterToolHint",true);d.shake=o.GetNamedBoolean(L"ShakeToClose",true);
        d.position=arkPoint(o,L"X",L"Y");
        d.outerColor=input::BallTextColor(std::wstring(o.GetNamedString(L"OuterColor",L"#000000")));
        d.innerColor=input::BallTextColor(std::wstring(o.GetNamedString(L"InnerColor",L"#3A3A3A")));
        auto tap=input::DialKeys({VK_VOLUME_MUTE});if(auto t=o.GetNamedObject(L"Tap",nullptr))tap=arkBinding(t);
        for(auto& t:d.tools)t.tap=tap;
        if(auto tools=o.GetNamedArray(L"Tools",nullptr)) {
            d.tools.clear();
            for(const auto& v:tools) {
                if(d.tools.size()>=360)break;
                if(v.ValueType()!=JsonValueType::Object)continue;
                auto b=v.GetObject();input::DialTool t;
                t.name=b.GetNamedString(L"Name",L"");if(t.name.size()>128)t.name.resize(128);
                auto preset=b.GetNamedString(L"Preset",L"Custom");
                t.preset=preset==L"Volume"?input::DialPreset::Volume:preset==L"Scroll"?input::DialPreset::Scroll:preset==L"Zoom"?input::DialPreset::Zoom:preset==L"Undo"?input::DialPreset::Undo:input::DialPreset::Custom;
                t.tap=tap;if(auto a=b.GetNamedObject(L"Tap",nullptr))t.tap=arkBinding(a);
                auto rotation=[&](const wchar_t* key){
                    auto a=b.GetNamedObject(key,nullptr);auto action=arkBinding(a);
                    if(t.preset!=input::DialPreset::Custom)action.enabled=!a||a.GetNamedBoolean(L"Enabled",true);
                    return action;
                };
                t.cw=rotation(L"Clockwise");t.ccw=rotation(L"CounterClockwise");d.tools.push_back(std::move(t));
            }
        }
        return d;
    };
    result.dial=parseDial(root.GetNamedObject(L"Dial",nullptr));
    if(auto profiles=root.GetNamedArray(L"DialApps",nullptr)) for(const auto& v:profiles) {
        if(result.dialApps.size()>=128)break;
        if(v.ValueType()!=JsonValueType::Object)continue;
        auto o=v.GetObject();std::wstring target(o.GetNamedString(L"Target",L""));
        if(target.empty()||target.size()>32767)continue;
        result.dialApps.push_back({std::move(target),parseDial(o.GetNamedObject(L"Options",nullptr))});
    }
    const auto parseGamepadControl=[&](JsonObject const& o,input::GamepadControl c) {
        if(!o)return c;
        c.name=o.GetNamedString(L"Name",c.name);if(c.name.size()>128)c.name.resize(128);
        auto style=o.GetNamedString(L"Style",L"Circle");
        c.shape=o.GetNamedBoolean(L"DPad",false)?input::GamepadShape::DPad:o.GetNamedBoolean(L"Joystick",false)?input::GamepadShape::Stick:
            style==L"Square"?input::GamepadShape::Square:style==L"Rounded"?input::GamepadShape::Rounded:input::GamepadShape::Circle;
        const double size=clamp(o.GetNamedNumber(L"Size",72),c.Directional()?48:20,400,72);
        auto w=o.GetNamedNumber(L"Width",size),h=o.GetNamedNumber(L"Height",size);
        c.width=c.Directional()?size:clamp(w>0?w:size,20,600,72);
        c.height=c.Directional()||c.shape==input::GamepadShape::Circle||c.shape==input::GamepadShape::Square?c.width:clamp(h>0?h:size,20,400,72);
        c.radius=clamp(o.GetNamedNumber(L"CornerRadius",16),0,200,16);
        c.opacity=clamp(o.GetNamedNumber(L"Opacity",1),0,1,1);c.idleOpacity=clamp(o.GetNamedNumber(L"IdleOpacity",.45),0,1,.45);
        c.background=input::BallTextColor(std::wstring(o.GetNamedString(L"BackgroundColor",L"#141414")));
        c.outline=input::BallTextColor(std::wstring(o.GetNamedString(L"OutlineColor",L"#FFFFFF")));
        c.center=input::BallTextColor(std::wstring(o.GetNamedString(L"CenterColor",L"#FFFFFF")));
        c.position=arkPoint(o,L"X",L"Y");
        auto left=clamp(o.GetNamedNumber(L"WorkLeft",0),LONG_MIN/2.,LONG_MAX/2.,0);
        auto top=clamp(o.GetNamedNumber(L"WorkTop",0),LONG_MIN/2.,LONG_MAX/2.,0);
        auto width=clamp(o.GetNamedNumber(L"WorkWidth",0),0,100000,0),height=clamp(o.GetNamedNumber(L"WorkHeight",0),0,100000,0);
        c.oldWork={LONG(left),LONG(top),LONG(left+width),LONG(top+height)};
        c.action=arkBinding(o.GetNamedObject(L"Action",nullptr));
        c.centerTap=arkBinding(o.GetNamedObject(L"CenterTap",nullptr));c.centerDouble=arkBinding(o.GetNamedObject(L"CenterDoubleTap",nullptr));
        if(auto a=o.GetNamedObject(L"Appearance",nullptr))c.appearance=arkBinding(a);
        else {c.appearance.label=o.GetNamedString(L"Text",L"");c.appearance.icon=o.GetNamedString(L"Icon",L"");c.appearance.textOpacity=.9;}
        if(auto directions=o.GetNamedArray(L"Directions",nullptr)){
            c.directions={};for(uint32_t i=0;i<std::min(directions.Size(),8u);++i){auto a=directions.GetAt(i);if(a.ValueType()==JsonValueType::Object)c.directions[i]=arkBinding(a.GetObject());}
        }
        return c;
    };
    const auto parseControls=[&](JsonArray const& a){
        std::vector<input::GamepadControl> controls;
        if(a)for(const auto& v:a){if(controls.size()>=64)break;if(v.ValueType()==JsonValueType::Object)controls.push_back(parseGamepadControl(v.GetObject(),input::GamepadControl{}));}
        return controls;
    };
    const auto parseShield=[&](JsonObject const& o){
        input::GamepadShieldConfig s;s.enabled=o.GetNamedBoolean(L"Enabled",false);s.width=clamp(o.GetNamedNumber(L"Width",900),100,3840,900);s.height=clamp(o.GetNamedNumber(L"Height",360),80,2160,360);s.position=arkPoint(o,L"X",L"Y");return s;
    };
    if(auto o=root.GetNamedObject(L"Gamepad",nullptr)){
        auto& g=result.gamepad;
        g.enabled=o.GetNamedBoolean(L"Enabled",false);g.autoEnglish=o.GetNamedBoolean(L"AutoSwitchEnglish",true);
        g.slide=o.GetNamedBoolean(L"SlideInput",true);g.fastRepeat=o.GetNamedBoolean(L"FastRepeat",true);g.showSelector=o.GetNamedBoolean(L"ShowLayoutSelector",false);
        if(auto s=o.GetNamedObject(L"LayoutSelector",nullptr))g.selector=parseGamepadControl(s,g.selector);
        if(auto layouts=o.GetNamedArray(L"Layouts",nullptr);layouts&&layouts.Size()){
            std::vector<input::GamepadLayout> parsed;
            for(const auto& v:layouts){
                if(parsed.size()>=128)break;
                if(v.ValueType()!=JsonValueType::Object)continue;
                auto b=v.GetObject();input::GamepadLayout l;l.name=b.GetNamedString(L"Name",L"Default");l.target=b.GetNamedString(L"Target",L"");
                if(l.target.size()>32767)continue;
                l.scanCodes=b.GetNamedBoolean(L"ScanCodeInput",false);l.controls=parseControls(b.GetNamedArray(L"Controls",nullptr));
                if(auto areas=b.GetNamedArray(L"Shields",nullptr)){for(const auto& area:areas){if(l.shields.size()>=32)break;if(area.ValueType()==JsonValueType::Object)l.shields.push_back(parseShield(area.GetObject()));}}
                else if(auto area=b.GetNamedObject(L"Shield",nullptr))l.shields.push_back(parseShield(area));
                parsed.push_back(std::move(l));
            }
            if(!parsed.empty())g.layouts=std::move(parsed);
        }
        g.active=size_t(clamp(o.GetNamedNumber(L"ActiveLayout",0),0,double(g.layouts.size()-1),0));
        if(auto controls=o.GetNamedArray(L"Controls",nullptr))g.layouts[g.active].controls=parseControls(controls);
    }
    if(auto keys=root.GetNamedArray(L"PhysicalKeys",nullptr))for(const auto& v:keys){
        if(v.ValueType()!=JsonValueType::Object)continue;
        auto o=v.GetObject();const auto source=o.GetNamedString(L"Source",L"Keyboard");
        if(source==L"Keyboard"||source==L"Other"){
            if(result.physicalBindings.size()>=128)continue;
            input::PhysicalBinding b;b.action=arkBinding(o.GetNamedObject(L"Action",nullptr));
            if(!input::PhysicalActionBound(b.action))continue;
            auto ks=o.GetNamedArray(L"Keys",nullptr);if(!ks||!ks.Size()||ks.Size()>32)continue;
            bool valid=true;
            for(const auto& k:ks){
                if(k.ValueType()!=JsonValueType::Number){valid=false;break;}
                double n=k.GetNumber();if(!std::isfinite(n)||n<1||n>0x203||std::floor(n)!=n||!input::PhysicalBindingKey(int(n))){valid=false;break;}
                auto key=input::NormalizePhysical(WORD(n));if(std::find(b.keys.begin(),b.keys.end(),key)==b.keys.end())b.keys.push_back(key);
            }
            if(valid)result.physicalBindings.push_back(std::move(b));continue;
        }
        if(source==L"PenTail"){
            if(result.penBindings.size()>=128)continue;
            input::PenBinding b;b.action=arkBinding(o.GetNamedObject(L"Action",nullptr));
            if(!input::PhysicalActionBound(b.action))continue;
            auto gesture=o.GetNamedString(L"PenGesture",L"Click");
            b.gesture=gesture==L"LongPress"?input::PenGesture::LongPress:gesture==L"DoubleClick"?input::PenGesture::DoubleClick:input::PenGesture::Click;
            auto confirm=o.GetNamedValue(L"WheelConfirmWithA",nullptr);if(confirm&&confirm.ValueType()==JsonValueType::Boolean)b.confirmWithA=confirm.GetBoolean();
            result.penBindings.push_back(std::move(b));continue;
        }
        if(source!=L"Xbox"||result.xboxBindings.size()>=128)continue;
        const double mask=o.GetNamedNumber(L"GamepadButtons",0);
        if(!std::isfinite(mask)||mask<1||mask>0x3ffff||std::floor(mask)!=mask)continue;
        input::XboxBinding b;b.mask=uint32_t(mask)&0x3f3ff;if(!b.mask)continue;
        auto trigger=o.GetNamedString(L"XboxTrigger",L"Press");
        b.trigger=trigger==L"LongPress"?input::XboxTrigger::LongPress:trigger==L"DoubleClick"?input::XboxTrigger::DoubleClick:input::XboxTrigger::Press;
        b.holdMs=1000*clamp(o.GetNamedNumber(L"HoldSeconds",.6),.2,5,.6);b.cancelOnRelease=o.GetNamedBoolean(L"CancelOnRelease",false);
        auto confirm=o.GetNamedValue(L"WheelConfirmWithA",nullptr);if(confirm&&confirm.ValueType()==JsonValueType::Boolean)b.confirmWithA=confirm.GetBoolean();
        const auto action=o.GetNamedObject(L"Action",nullptr);
        b.action=arkBinding(action);
        if(!input::PhysicalActionBound(b.action))continue;
        const auto name=o.GetNamedString(L"Name",L"");
        const bool untouchedPreset=(name==L"XBOX手柄环形菜单"||name==L"Xbox 环形菜单")&&b.mask==0x30300&&
            trigger==L"Press"&&o.GetNamedNumber(L"HoldSeconds",.6)==.6&&!b.cancelOnRelease&&
            (!confirm||confirm.ValueType()==JsonValueType::Null)&&action&&
            action.GetNamedNumber(L"Kind",0)==1&&b.action.command==L"Wheel";
        if(untouchedPreset&&!root.GetNamedBoolean(L"XboxPresetOptInMigrated",false))continue;
        result.xboxBindings.push_back(std::move(b));
    }
    const auto parseMulti=[&](JsonObject const& object) {
        input::MultiOptions options;
        options.enabled=object.GetNamedBoolean(L"Enabled",false);
        options.holdOnRelease=object.GetNamedBoolean(L"HoldOnRelease",true);
        options.spacing=clamp(object.GetNamedNumber(L"MaxSpacing",800),40,3000,800);
        options.holdMs=1000*clamp(object.GetNamedNumber(L"HoldSeconds",.2),.1,3,.2);
        options.strictness=clamp(object.GetNamedNumber(L"MatchStrictness",60),30,90,60);
        constexpr std::array<std::wstring_view,9> names{L"Tap",L"DoubleTap",L"TripleTap",L"Hold",L"Up",L"Down",L"Left",L"Right",L"Custom"};
        auto points=[](JsonArray const& list) {
            input::Stroke stroke;
            if(!list) return stroke;
            for(auto const& v:list) {
                if(stroke.size()>=512) break;
                if(v.ValueType()!=JsonValueType::Object) continue;
                auto p=v.GetObject();
                const auto x=p.GetNamedNumber(L"X",NAN),y=p.GetNamedNumber(L"Y",NAN);
                if(std::isfinite(x)&&std::isfinite(y)) stroke.push_back({x,y});
            }
            return stroke;
        };
        std::set<std::pair<int,int>> seen;
        if(auto list=object.GetNamedArray(L"Bindings",nullptr)) for(auto const& v:list) {
            if(options.bindings.size()>=512) break;
            if(v.ValueType()!=JsonValueType::Object) continue;
            const auto b=v.GetObject();
            const auto n=b.GetNamedNumber(L"Fingers",2);
            if(!std::isfinite(n)||n<1||n>5||std::floor(n)!=n) continue;
            const auto name=b.GetNamedString(L"Gesture",L"Tap");
            const auto it=std::find(names.begin(),names.end(),std::wstring_view(name.c_str(),name.size()));
            if(it==names.end()) continue;
            input::MultiBinding binding;
            binding.fingers=int(n);binding.gesture=static_cast<input::MultiGesture>(it-names.begin());
            if(n==1 && binding.gesture!=input::MultiGesture::Hold && binding.gesture!=input::MultiGesture::Custom) continue;
            if(binding.gesture!=input::MultiGesture::Custom && !seen.emplace(binding.fingers,int(binding.gesture)).second) continue;
            if(auto a=b.GetNamedObject(L"Action",nullptr)) {
                const auto command=a.GetNamedString(L"Command",L"");
                binding.action.builtin=input::DecodeIndicator(a.GetNamedBoolean(L"Enabled",true),
                    a.GetNamedNumber(L"Kind",0),std::wstring_view(command.c_str(),command.size()));
                if(binding.action.builtin==input::IndicatorCommand::None) binding.action.custom=custom(a);
            }
            if(binding.gesture==input::MultiGesture::Custom) {
                binding.shape.points=points(b.GetNamedArray(L"Points",nullptr));
                if(auto paths=b.GetNamedArray(L"Paths",nullptr)) for(auto const& path:paths) {
                    if(binding.shape.paths.size()>=5) break;
                    if(path.ValueType()!=JsonValueType::Array) continue;
                    auto stroke=points(path.GetArray());
                    if(!stroke.empty()) binding.shape.paths.push_back(std::move(stroke));
                }
            }
            options.bindings.push_back(std::move(binding));
        }
        return options;
    };
    if(auto multi=root.GetNamedObject(L"MultiTouch",nullptr)) {
        result.multiTouch=parseMulti(multi);
        result.globalEdgeWide=multi.GetNamedBoolean(L"EdgeCompatibilityMode",true);
        result.transparentEdgeMode=multi.GetNamedBoolean(L"TransparentEdgeMode",false);
    }
    if(auto profiles=root.GetNamedArray(L"GestureApps",nullptr)) for(auto const& v:profiles) {
        if(result.gestureApps.size()>=128) break;
        if(v.ValueType()!=JsonValueType::Object) continue;
        auto p=v.GetObject();auto target=p.GetNamedString(L"Target",L"");
        if(target.empty() || target.size()>32767) continue;
        if(auto options=p.GetNamedObject(L"Options",nullptr))
            result.gestureApps.push_back({std::wstring(target.c_str(),target.size()),parseMulti(options)});
    }
    result.indicatorBindings.actions={input::IndicatorCommand::NextApp,input::IndicatorCommand::PreviousApp,
        input::IndicatorCommand::Overview,input::IndicatorCommand::None,input::IndicatorCommand::StartMenu,input::IndicatorCommand::Desktop};
    if(auto indicators=root.GetNamedObject(L"IndicatorActions",nullptr)) {
        for(size_t i=0;i<input::IndicatorKeys.size();++i) {
            if(auto binding=indicators.GetNamedObject(input::IndicatorKeys[i],nullptr)) {
                auto command=binding.GetNamedString(L"Command",L"");
                result.indicatorBindings.actions[i]=input::DecodeIndicator(binding.GetNamedBoolean(L"Enabled",true),
                    binding.GetNamedNumber(L"Kind",0),std::wstring_view(command.c_str(),command.size()));
                if(result.indicatorBindings.actions[i]==input::IndicatorCommand::None) {
                    auto a=custom(binding);
                    if(a.Valid()) { result.indicatorBindings.custom[i]=std::move(a);
                        result.indicatorBindings.actions[i]=input::IndicatorCommand::Custom; }
                }
            }
        }
    }
    if (auto multi=root.GetNamedObject(L"MultiTouch",nullptr)) {
        const bool master=multi.GetNamedBoolean(L"EdgeEnabled",false) ||
            (multi.GetNamedNumber(L"GestureSchema",0)<1 && multi.GetNamedBoolean(L"Enabled",false));
        if(auto bindings=root.GetNamedArray(L"EdgeGestures",nullptr)) {
            for(uint32_t i=0;i<5 && i<bindings.Size();++i) {
                const auto v=bindings.GetAt(i);
                if(v.ValueType()!=JsonValueType::Object) continue;
                const auto b=v.GetObject();
                const auto kind=b.GetNamedNumber(L"Kind",0);
                if(kind!=1 && kind!=2 && kind!=3) continue;
                const auto command=b.GetNamedString(L"Command",L"");
                // Physical bottom interception is not equivalent to the legacy transparent indicator mode.
                if(i==2 && multi.GetNamedBoolean(L"TransparentEdgeMode",false)) continue;
                result.edgeBindings.actions[i]=input::NativeAction(int(i),b.GetNamedBoolean(L"Enabled",true),
                    master,static_cast<int>(kind),std::wstring_view(command.c_str(),command.size()));
                if(result.edgeBindings.actions[i]==input::EdgeAction::None && (master || i==0 || i==3)) {
                    auto a=custom(b);
                    if(a.Valid()) { result.edgeBindings.custom[i]=std::move(a);
                        result.edgeBindings.actions[i]=input::EdgeAction::Discrete; }
                }
            }
        }
    }
    if (root.HasKey(L"PanelMaterial"))
        result.global = decode(root.GetNamedValue(L"PanelMaterial"), result.global);
    if (root.HasKey(L"PanelMaterials")) {
        auto value = root.GetNamedValue(L"PanelMaterials");
        if (value.ValueType() == JsonValueType::Object)
            for (auto const& pair : value.GetObject())
                result.panels.emplace(std::wstring(pair.Key()), decode(pair.Value(), result.global));
    }
    if (root.HasKey(L"NativeControlCenterMaterial"))
        result.panels[L"ControlCenter"] = decode(root.GetNamedValue(L"NativeControlCenterMaterial"),
            result.For(L"ControlCenter"));
    if (root.HasKey(L"NativeStageMaterial"))
        result.panels[L"Stage"] = decode(root.GetNamedValue(L"NativeStageMaterial"),result.For(L"Stage"));
    if (auto glass = root.GetNamedObject(L"CustomGlass", nullptr)) {
        auto number = [&](const wchar_t* key, float& field, float low, float high) {
            auto v = glass.GetNamedNumber(key, field);
            if (std::isfinite(v)) field = static_cast<float>(std::clamp(v, double(low), double(high)));
        };
        auto& style = result.custom;
        number(L"BlurLod", style.blurLod, 0, 5);
        number(L"BlurMix", style.blurMix, 0, 1);
        number(L"RefractionDip", style.refractionDip, 0, 48);
        number(L"Dispersion", style.dispersion, 0, .5f);
        number(L"Transparency", style.transparency, 0, 1);
        number(L"Highlight", style.highlight, 0, 1);
        number(L"Shadow", style.shadow, 0, 1);
        auto tint = glass.GetNamedString(L"Tint", L"");
        if (tint.size() == 7 && tint[0] == L'#' && wcsspn(tint.c_str()+1, L"0123456789ABCDEFabcdef") == 6) {
            auto rgb = wcstoul(tint.c_str()+1, nullptr, 16);
            style.tintR = ((rgb >> 16) & 255) / 255.f;
            style.tintG = ((rgb >> 8) & 255) / 255.f;
            style.tintB = (rgb & 255) / 255.f;
        }
    }
    if (root.HasKey(L"ControlCenterScale")) {
        auto value = root.GetNamedValue(L"ControlCenterScale");
        if (value.ValueType() == JsonValueType::Number && std::isfinite(value.GetNumber()))
            result.controlCenterScale = std::clamp(value.GetNumber(), 0.5, 3.0);
    }
    if (root.HasKey(L"ControlCenterCornerRadius")) {
        auto v = root.GetNamedValue(L"ControlCenterCornerRadius");
        if (v.ValueType() == JsonValueType::Number)
            result.custom.radiusDip = render::SafeRange(static_cast<float>(v.GetNumber()), 0, 64, 8);
    }
    return result;
}
inline MaterialConfig ReadMaterialConfig(const std::filesystem::path& file) {
    using namespace winrt::Windows::Data::Json;
    MaterialConfig result;
    if (!std::filesystem::exists(file)) return result;
    if (std::filesystem::file_size(file) > 8 * 1024 * 1024)
        throw std::runtime_error("Settings file exceeds limit");
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw std::runtime_error("Settings read failed");
    std::string utf8((std::istreambuf_iterator<char>(stream)), {});
    if (utf8.starts_with("\xEF\xBB\xBF")) utf8.erase(0, 3);
    JsonObject root{nullptr};
    if (!JsonObject::TryParse(winrt::to_hstring(utf8), root))
        throw std::runtime_error("Invalid settings JSON");
    return ParseMaterialConfig(root);
}
} // namespace touchtoys::app
