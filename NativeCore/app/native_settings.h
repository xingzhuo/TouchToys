#pragma once
#include "settings_change.h"
#include "material_config.h"
#include "gesture_binding_edit.h"
#include "gesture_profile_edit.h"
#include "overlay_profile_edit.h"
#include "overlay_item_edit.h"
#include "tablet_binding_edit.h"
#include "physical_binding_edit.h"
#include "custom_gesture_edit.h"
#include <optional>
#include <array>
#include <cmath>
namespace touchtoys::app {
inline constexpr std::array<std::wstring_view,9> SettingsLanguages{L"system",L"zh-CN",L"zh-TW",L"en",L"ja",L"ko",L"de",L"fr",L"es"};
inline constexpr std::array<int,7> SettingsMaterials{-1,0,1,5,7,8,9};
// Touchpad covers its two mouse sticks; gamepad uses a bounded set of surfaces.
inline constexpr std::array<const wchar_t*,5> OverlayMaterialGroups{L"Touch",L"Ark",L"Touchpad",L"Dial",L"Gamepad"};
struct GlassSettingSpec {const wchar_t* key;int maximum,divisor,defaultValue;};
inline constexpr std::array<GlassSettingSpec,7> NativeGlassSpecs{{
    {L"BlurLod",500,100,300},{L"BlurMix",100,100,35},{L"RefractionDip",48,1,18},
    {L"Dispersion",50,100,10},{L"Transparency",100,100,90},{L"Highlight",100,100,35},{L"Shadow",100,100,20}
}};
inline bool NativeTintValid(std::wstring_view tint)noexcept{
    if(tint.size()!=7||tint[0]!=L'#')return false;
    return std::all_of(tint.begin()+1,tint.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'A'&&c<=L'F')||(c>=L'a'&&c<=L'f');});
}
struct OverlaySettingSpec {const wchar_t* object;const wchar_t* key;int minimum,maximum,divisor,defaultValue;bool boolean;};
inline constexpr std::array<OverlaySettingSpec,24> NativeOverlaySpecs{{
    {L"",L"BallSize",40,128,1,58,false},{L"",L"Opacity",0,100,100,100,false},
    {L"Ark",L"ArkSize",40,128,1,58,false},{L"Ark",L"ArkOpacity",0,100,100,100,false},
    {L"VirtualTouchpad",L"Width",180,900,1,360,false},{L"VirtualTouchpad",L"Height",140,700,1,260,false},{L"VirtualTouchpad",L"Opacity",0,100,100,75,false},
    {L"Dial",L"Size",80,320,1,164,false},{L"Dial",L"Sensitivity",5,400,100,100,false},{L"Dial",L"Opacity",0,100,100,100,false},
        {L"Gamepad",L"SlideInput",0,1,1,1,true},{L"Gamepad",L"FastRepeat",0,1,1,1,true},
    {L"MultiTouch",L"Enabled",0,1,1,0,true},{L"MultiTouch",L"HoldOnRelease",0,1,1,1,true},
    {L"MultiTouch",L"HoldSeconds",100,3000,1000,200,false},{L"MultiTouch",L"MaxSpacing",40,3000,1,800,false},
    {L"MultiTouch",L"MatchStrictness",30,90,1,60,false},{L"MultiTouch",L"EdgeEnabled",0,1,1,0,true},
    {L"MultiTouch",L"EdgeCompatibilityMode",0,1,1,1,true},{L"MultiTouch",L"TransparentEdgeMode",0,1,1,0,true},
    {L"",L"ShowBottomIndicator",0,1,1,1,true},{L"",L"CompatibilityLeftWidth",5,50,1,33,false},
    {L"",L"CompatibilityRightWidth",5,50,1,33,false},
    {L"",L"RunOnlyInTabletMode",0,1,1,0,true}
}};
inline JsonObject OverlaySettingsObject(const JsonObject& root,const OverlaySettingSpec& spec){
    if(!*spec.object)return root;
    if(std::wstring_view(spec.object)==L"Ark"){
        auto v=root.GetNamedValue(L"ArkProfiles",nullptr);
        if(!v||v.ValueType()==JsonValueType::Null)return root;
        if(v.ValueType()!=JsonValueType::Array)return nullptr;
        auto a=v.GetArray();if(!a.Size())return root;
        // The first profile must be an object; do not guess through malformed arrays.
        auto first=a.GetAt(0);if(first.ValueType()!=JsonValueType::Object)return nullptr;
        auto options=first.GetObject().GetNamedValue(L"Options",nullptr);
        if(!options||options.ValueType()==JsonValueType::Null)return root;
        return options.ValueType()==JsonValueType::Object?options.GetObject():nullptr;
    }
    auto obj=root.GetNamedValue(spec.object,nullptr);
    return obj&&obj.ValueType()==JsonValueType::Object?obj.GetObject():nullptr;
}
inline constexpr size_t GestureMasterIndex=12,EdgeMasterIndex=17,TabletOnlyIndex=23;
struct EdgeMasterState {bool legacy{},effective{};};
inline std::optional<EdgeMasterState> ReadEdgeMaster(const JsonObject& multi){
    if(!multi)return {};
    auto readBool=[&](const wchar_t* key)->std::optional<bool>{
        auto v=multi.GetNamedValue(key,nullptr);
        if(!v)return false;
        if(v.ValueType()!=JsonValueType::Boolean)return {};
        return v.GetBoolean();
    };
    auto enabled=readBool(L"Enabled"),edge=readBool(L"EdgeEnabled");
    auto schema=multi.GetNamedValue(L"GestureSchema",nullptr);
    if(!enabled||!edge||(schema&&schema.ValueType()!=JsonValueType::Number))return {};
    const auto n=schema?schema.GetNumber():0.;
    if(!std::isfinite(n)||n<0||std::floor(n)!=n)return {};
    return EdgeMasterState{n<1,*edge||(n<1&&*enabled)};
}
inline int ReadMaterialChoice(IJsonValue const& value){
    if(!value||value.ValueType()==JsonValueType::Null)return 0;
    if(value.ValueType()!=JsonValueType::Number)return -1;
    const auto n=value.GetNumber();if(!std::isfinite(n)||n<0||n>9||std::floor(n)!=n)return -1;
    auto it=std::find(SettingsMaterials.begin(),SettingsMaterials.end(),int(MigrateMaterial(uint32_t(n))));
    return it==SettingsMaterials.end()?-1:int(it-SettingsMaterials.begin());
}
inline std::array<std::optional<double>,5> ReadRegionOpacity(const JsonObject& root){
    std::array<std::optional<double>,5> result{};
    auto raw=root.GetNamedValue(L"CompatibilityRegionOpacity",nullptr);
    if(raw&&raw.ValueType()!=JsonValueType::Null){
        if(raw.ValueType()!=JsonValueType::Array||raw.GetArray().Size()!=5)return result;
        auto list=raw.GetArray();
        for(uint32_t i=0;i<5;++i){
            auto v=list.GetAt(i);
            if(v.ValueType()==JsonValueType::Number&&std::isfinite(v.GetNumber()))result[i]=std::clamp(v.GetNumber(),0.,1.);
        }
        return result;
    }
    auto top=root.GetNamedValue(L"TopEdgeOpacity",nullptr);
    if(top&&(top.ValueType()!=JsonValueType::Number||!std::isfinite(top.GetNumber())))return result;
    const double alpha=top?std::clamp(top.GetNumber(),.01,1.):.2;
    return {0.,alpha,0.,0.,alpha};
}
inline bool ApplyRegionOpacity(const JsonObject& root,const std::array<std::optional<int>,5>& edits){
    if(std::none_of(edits.begin(),edits.end(),[](const auto& v){return v.has_value();}))return true;
    auto values=ReadRegionOpacity(root);
    auto raw=root.GetNamedValue(L"CompatibilityRegionOpacity",nullptr);
    const bool existing=raw&&raw.ValueType()!=JsonValueType::Null;
    if(existing&&(raw.ValueType()!=JsonValueType::Array||raw.GetArray().Size()!=5))return false;
    JsonArray list=existing?raw.GetArray():JsonArray{};
    if(!existing){
        for(auto value:values){if(!value)return false;list.Append(JsonValue::CreateNumberValue(*value));}
    }
    for(uint32_t i=0;i<5;++i)if(edits[i]){
        if(!values[i]||*edits[i]<0||*edits[i]>100)return false;
        list.SetAt(i,JsonValue::CreateNumberValue(*edits[i]/100.));
    }
    root.SetNamedValue(L"CompatibilityRegionOpacity",list);return true;
}
struct NativeSettingsFields {
    std::vector<GestureProfileFields> gestureProfiles;
    std::vector<CustomGestureFields> customGestures;
    std::vector<OverlayProfileFields> overlayProfiles;
    std::vector<OverlayItemGroup> overlayItems;
    int language{},scalePercent{100},material{},radius{8},stageMaterial{},globalMaterial{2};
    std::array<int,OverlayMaterialGroups.size()> overlayMaterials{};
    std::array<int,NativeOverlaySpecs.size()> overlays{};
    std::array<int,5> regionOpacity{};
    std::array<std::optional<BindingValue>,BindingSlotCount> bindings{};
    TabletBindingArray tabletBindings{};
    std::vector<PhysicalBindingFields> physicalBindings;
    std::optional<std::vector<uint32_t>> physicalOrder;
    std::array<int,NativeGlassSpecs.size()> glass{};
    std::wstring tint=L"#FFFFFF";
};
struct NativeSettingsEdit {
    std::vector<GestureProfileEdit> gestureProfiles;
    std::vector<CustomGestureEdit> customGestures;
    std::vector<OverlayProfileEdit> overlayProfiles;
    std::vector<OverlayProfileAdd> overlayAdds;
    std::vector<OverlayItemEdit> overlayItems;
    std::vector<OverlayItemListEdit> overlayItemLists;
    std::vector<GestureProfileAdd> gestureAdds;
    std::optional<int> language,scalePercent,material;
    std::optional<int> radius,stageMaterial,globalMaterial;
    std::array<std::optional<int>,OverlayMaterialGroups.size()> overlayMaterials{};
    std::array<std::optional<int>,NativeOverlaySpecs.size()> overlays{};
    std::array<std::optional<int>,5> regionOpacity{};
    std::array<std::optional<BindingValue>,BindingSlotCount> bindings{};
    TabletBindingArray tabletBindings{};
    std::vector<PhysicalBindingEdit> physicalBindings;
    std::optional<PhysicalListEdit> physicalList;
    bool InputSettings()const noexcept{
        return !customGestures.empty()||physicalList.has_value()||!physicalBindings.empty()||std::any_of(tabletBindings.begin(),tabletBindings.end(),[](const auto& v){return v.has_value();})||!overlayItemLists.empty()||!overlayItems.empty()||!overlayProfiles.empty()||!overlayAdds.empty()||!gestureProfiles.empty()||!gestureAdds.empty()||SharedAppearance()||std::any_of(regionOpacity.begin(),regionOpacity.end(),[](const auto& v){return v.has_value();})||std::any_of(overlays.begin(),overlays.end(),[](const auto& v){return v.has_value();})||std::any_of(bindings.begin(),bindings.end(),[](const auto& v){return v.has_value();});
    }
    std::array<std::optional<int>,NativeGlassSpecs.size()> glass{};
    std::optional<std::wstring> tint;
    bool SharedAppearance()const noexcept{
        return radius||tint||globalMaterial||std::any_of(overlayMaterials.begin(),overlayMaterials.end(),[](const auto& v){return v.has_value();})||std::any_of(glass.begin(),glass.end(),[](const auto& v){return v.has_value();});
    }
    bool Empty()const noexcept{return !language&&!scalePercent&&!material&&!stageMaterial&&!InputSettings();}
};
inline JsonObject NativeSettingsRoot(std::string raw){
    if(raw.starts_with("\xEF\xBB\xBF"))raw.erase(0,3);
    JsonObject root{nullptr};
    if(!JsonObject::TryParse(winrt::to_hstring(raw),root)||!root.Size())return nullptr;
    return root;
}
inline std::optional<NativeSettingsFields> ReadNativeSettings(std::string raw){
    try{
        auto root=NativeSettingsRoot(std::move(raw));if(!root)return {};
        NativeSettingsFields fields;
        auto language=root.GetNamedString(L"Language",L"system");
        auto lang=std::find(SettingsLanguages.begin(),SettingsLanguages.end(),std::wstring_view(language));
        fields.language=lang==SettingsLanguages.end()?-1:int(lang-SettingsLanguages.begin());
        const auto scale=root.GetNamedNumber(L"ControlCenterScale",1.);
        if(!std::isfinite(scale))return {};
        fields.scalePercent=int(std::lround(std::clamp(scale,0.5,3.)*100));
        auto value=root.GetNamedValue(L"NativeControlCenterMaterial",nullptr);
        if(value&&value.ValueType()!=JsonValueType::Null){
            if(value.ValueType()!=JsonValueType::Number)fields.material=-1;
            else{
                const auto n=value.GetNumber();
                if(!std::isfinite(n)||n<0||n>9||std::floor(n)!=n)fields.material=-1;
                else{
                    const auto material=int(MigrateMaterial(uint32_t(n)));
                    auto it=std::find(SettingsMaterials.begin(),SettingsMaterials.end(),material);
                    fields.material=it==SettingsMaterials.end()?-1:int(it-SettingsMaterials.begin());
                }
            }
        }
        auto radius=root.GetNamedNumber(L"ControlCenterCornerRadius",8);
        if(!std::isfinite(radius))return {};
        fields.radius=int(std::lround(std::clamp(radius,0.,64.)));
        auto rawGlass=root.GetNamedValue(L"CustomGlass",nullptr);
        if(rawGlass&&rawGlass.ValueType()!=JsonValueType::Object&&rawGlass.ValueType()!=JsonValueType::Null)return {};
        auto glass=rawGlass&&rawGlass.ValueType()==JsonValueType::Object?rawGlass.GetObject():JsonObject{};
        for(size_t i=0;i<NativeGlassSpecs.size();++i){
            const auto& spec=NativeGlassSpecs[i];
            const auto number=glass.GetNamedNumber(spec.key,double(spec.defaultValue)/spec.divisor);
            if(!std::isfinite(number))return {};
            fields.glass[i]=int(std::lround(std::clamp(number,0.,double(spec.maximum)/spec.divisor)*spec.divisor));
        }
        fields.tint=std::wstring(glass.GetNamedString(L"Tint",L"#FFFFFF"));
        if(!NativeTintValid(fields.tint))fields.tint=L"#FFFFFF";
        fields.stageMaterial=ReadMaterialChoice(root.GetNamedValue(L"NativeStageMaterial",nullptr));
        const auto global=root.GetNamedValue(L"PanelMaterial",nullptr);
        if(global)fields.globalMaterial=ReadMaterialChoice(global);
        if(fields.globalMaterial==0)fields.globalMaterial=-1; // no inherit for the root
        const auto panelMaterials=root.GetNamedValue(L"PanelMaterials",nullptr);
        for(size_t i=0;i<OverlayMaterialGroups.size();++i){
            if(panelMaterials&&panelMaterials.ValueType()!=JsonValueType::Object&&panelMaterials.ValueType()!=JsonValueType::Null){fields.overlayMaterials[i]=-1;continue;}
            fields.overlayMaterials[i]=panelMaterials&&panelMaterials.ValueType()==JsonValueType::Object?ReadMaterialChoice(panelMaterials.GetObject().GetNamedValue(OverlayMaterialGroups[i],nullptr)):0;
        }
        for(size_t i=0;i<NativeOverlaySpecs.size();++i){
            const auto& spec=NativeOverlaySpecs[i];auto obj=OverlaySettingsObject(root,spec);
            fields.overlays[i]=-1;
            if(!obj)continue;
            auto rawValue=obj.GetNamedValue(spec.key,nullptr);
            if(!rawValue){fields.overlays[i]=spec.defaultValue;continue;}
            if(spec.boolean){if(rawValue.ValueType()==JsonValueType::Boolean)fields.overlays[i]=rawValue.GetBoolean()?1:0;continue;}
            if(rawValue.ValueType()!=JsonValueType::Number)continue;
            const auto n=rawValue.GetNumber();if(!std::isfinite(n))continue;
            fields.overlays[i]=int(std::lround(std::clamp(n,double(spec.minimum)/spec.divisor,double(spec.maximum)/spec.divisor)*spec.divisor));
        }
        auto multi=OverlaySettingsObject(root,NativeOverlaySpecs[GestureMasterIndex]);
        if(auto master=ReadEdgeMaster(multi))fields.overlays[EdgeMasterIndex]=master->effective?1:0;
        else{fields.overlays[GestureMasterIndex]=-1;fields.overlays[EdgeMasterIndex]=-1;}
        auto opacity=ReadRegionOpacity(root);
        for(size_t i=0;i<opacity.size();++i)fields.regionOpacity[i]=opacity[i]?int(std::lround(*opacity[i]*100)):-1;
        for(size_t i=0;i<BindingSlotCount;++i)fields.bindings[i]=ReadBindingSlot(root,i);
        fields.gestureProfiles=ReadGestureProfiles(root);
        fields.customGestures=ReadCustomGestures(root);
        fields.overlayProfiles=ReadOverlayProfiles(root);
        fields.overlayItems=ReadOverlayItems(root);
        fields.tabletBindings=ReadTabletBindings(root);
        fields.physicalBindings=ReadPhysicalBindings(root);
        fields.physicalOrder=PhysicalEditableOrder(root);
        return fields;
    }catch(...){return {};}
}
inline bool NativeSettingsEditValid(const NativeSettingsEdit& edit)noexcept{
    return (!edit.language||(*edit.language>=0&&size_t(*edit.language)<SettingsLanguages.size()))&&
        (!edit.scalePercent||(*edit.scalePercent>=50&&*edit.scalePercent<=300))&&
        (!edit.material||(*edit.material>=0&&size_t(*edit.material)<SettingsMaterials.size()))&&
        (!edit.radius||(*edit.radius>=0&&*edit.radius<=64))&&
        (!edit.stageMaterial||(*edit.stageMaterial>=0&&size_t(*edit.stageMaterial)<SettingsMaterials.size()))&&
        (!edit.globalMaterial||(*edit.globalMaterial>0&&size_t(*edit.globalMaterial)<SettingsMaterials.size()))&&
        (!edit.tint||NativeTintValid(*edit.tint))&&[&]{
            for(auto v:edit.overlayMaterials)if(v&&(*v<0||size_t(*v)>=SettingsMaterials.size()))return false;
            for(size_t i=0;i<edit.glass.size();++i)if(edit.glass[i]&&(*edit.glass[i]<0||*edit.glass[i]>NativeGlassSpecs[i].maximum))return false;
            for(size_t i=0;i<edit.overlays.size();++i)if(edit.overlays[i]&&(*edit.overlays[i]<NativeOverlaySpecs[i].minimum||*edit.overlays[i]>NativeOverlaySpecs[i].maximum))return false;
            for(auto v:edit.regionOpacity)if(v&&(*v<0||*v>100))return false;
            for(size_t i=0;i<BindingSlotCount;++i)if(edit.bindings[i]&&!BindingValueValid(i,*edit.bindings[i]))return false;
            if(edit.customGestures.size()>512)return false;
            for(size_t i=0;i<edit.customGestures.size();++i){
                auto& e=edit.customGestures[i];if(!CustomGestureEditValid(e))return false;
                for(size_t j=0;j<i;++j)if(e.scope==edit.customGestures[j].scope&&e.index==edit.customGestures[j].index)return false;
                for(const auto& p:edit.gestureProfiles)if(p.remove&&!e.scope.target.empty()&&p.index==e.scope.profile&&p.target==e.scope.target)return false;
            }
            if(edit.physicalBindings.size()>512)return false;
            if(edit.physicalList&&!PhysicalListEditValid(*edit.physicalList))return false;
            std::array<bool,512> physicalSeen{};
            for(const auto& p:edit.physicalBindings){
                if(!PhysicalBindingEditValid(p)||physicalSeen[p.index])return false;
                physicalSeen[p.index]=true;
            }
            for(auto& binding:edit.tabletBindings)if(binding&&!BindingValueValid(EdgeBindingCount,*binding))return false;
            if(edit.overlayItemLists.size()>258||edit.overlayItems.size()>1024)return false;
            for(size_t i=0;i<edit.overlayItemLists.size();++i){
                const auto& list=edit.overlayItemLists[i];
                if(!OverlayItemListEditValid(list))return false;
                for(size_t j=0;j<i;++j)if(list.scope==edit.overlayItemLists[j].scope)return false;
                for(const auto& profile:edit.overlayProfiles)if(profile.remove&&profile.kind==list.scope.kind&&profile.index==list.scope.profile&&profile.target==list.scope.target)return false;
                for(const auto& item:edit.overlayItems)if(item.scope==list.scope&&std::find(list.order.begin(),list.order.end(),item.index)==list.order.end())return false;
            }
            for(size_t i=0;i<edit.overlayItems.size();++i){
                const auto& item=edit.overlayItems[i];
                if(!OverlayItemEditValid(item))return false;
                for(size_t j=0;j<i;++j)if(item.scope==edit.overlayItems[j].scope&&item.index==edit.overlayItems[j].index)return false;
                for(const auto& profile:edit.overlayProfiles)if(profile.remove&&profile.kind==item.scope.kind&&profile.index==item.scope.profile&&profile.target==item.scope.target)return false;
            }
            if(edit.overlayProfiles.size()>384||edit.overlayAdds.size()>384)return false;
            for(const auto& a:edit.overlayAdds)if(!OverlayProfileAddValid(a))return false;
            std::array<std::array<bool,128>,3> overlaySeen{};
            for(const auto& p:edit.overlayProfiles){
                if(!OverlayProfileEditValid(p)||overlaySeen[size_t(p.kind)][p.index])return false;
                overlaySeen[size_t(p.kind)][p.index]=true;
            }
            if(edit.gestureProfiles.size()>128||edit.gestureAdds.size()>128)return false;
            for(const auto& add:edit.gestureAdds)if(!GestureProfileAddValid(add))return false;
            std::array<bool,128> seen{};
            for(const auto& profile:edit.gestureProfiles){
                if(!GestureProfileEditValid(profile)||seen[profile.index])return false;
                seen[profile.index]=true;
            }
            return true;
        }();
}
inline std::optional<std::string> ApplyNativeSettings(std::string raw,const NativeSettingsEdit& edit){
    try{
        if(!NativeSettingsEditValid(edit))return {};
        auto root=NativeSettingsRoot(std::move(raw));if(!root)return {};
        if(edit.language)root.SetNamedValue(L"Language",JsonValue::CreateStringValue(winrt::hstring(SettingsLanguages[*edit.language])));
        if(edit.scalePercent)root.SetNamedValue(L"ControlCenterScale",JsonValue::CreateNumberValue(*edit.scalePercent/100.));
        if(edit.material){
            if(*edit.material==0){if(root.HasKey(L"NativeControlCenterMaterial"))root.Remove(L"NativeControlCenterMaterial");}
            else root.SetNamedValue(L"NativeControlCenterMaterial",JsonValue::CreateNumberValue(SettingsMaterials[*edit.material]));
        }
        if(edit.globalMaterial)root.SetNamedValue(L"PanelMaterial",JsonValue::CreateNumberValue(SettingsMaterials[*edit.globalMaterial]));
        if(std::any_of(edit.overlayMaterials.begin(),edit.overlayMaterials.end(),[](const auto& v){return v.has_value();})){
            const auto existing=root.GetNamedValue(L"PanelMaterials",nullptr);
            if(existing&&existing.ValueType()!=JsonValueType::Object&&existing.ValueType()!=JsonValueType::Null)return {};
            auto panels=existing&&existing.ValueType()==JsonValueType::Object?existing.GetObject():JsonObject{};
            for(size_t i=0;i<edit.overlayMaterials.size();++i)if(edit.overlayMaterials[i]){
                const auto key=OverlayMaterialGroups[i];const int choice=*edit.overlayMaterials[i];
                if(choice==0){if(panels.HasKey(key))panels.Remove(key);}
                else panels.SetNamedValue(key,JsonValue::CreateNumberValue(SettingsMaterials[choice]));
            }
            if(panels.Size())root.SetNamedValue(L"PanelMaterials",panels);
            else if(root.HasKey(L"PanelMaterials"))root.Remove(L"PanelMaterials");
        }
        if(edit.radius)root.SetNamedValue(L"ControlCenterCornerRadius",JsonValue::CreateNumberValue(*edit.radius));
        if(edit.tint||std::any_of(edit.glass.begin(),edit.glass.end(),[](const auto& v){return v.has_value();})){
            auto existing=root.GetNamedValue(L"CustomGlass",nullptr);
            if(existing&&existing.ValueType()!=JsonValueType::Object&&existing.ValueType()!=JsonValueType::Null)return {};
            auto glass=existing&&existing.ValueType()==JsonValueType::Object?existing.GetObject():JsonObject{};
            for(size_t i=0;i<edit.glass.size();++i)if(edit.glass[i])
                glass.SetNamedValue(NativeGlassSpecs[i].key,JsonValue::CreateNumberValue(double(*edit.glass[i])/NativeGlassSpecs[i].divisor));
            if(edit.tint)glass.SetNamedValue(L"Tint",JsonValue::CreateStringValue(winrt::hstring(*edit.tint)));
            root.SetNamedValue(L"CustomGlass",glass);
        }
        if(edit.stageMaterial){
            if(*edit.stageMaterial==0){if(root.HasKey(L"NativeStageMaterial"))root.Remove(L"NativeStageMaterial");}
            else root.SetNamedValue(L"NativeStageMaterial",JsonValue::CreateNumberValue(SettingsMaterials[*edit.stageMaterial]));
        }
        if(edit.overlays[GestureMasterIndex]||edit.overlays[EdgeMasterIndex]){
            auto multi=OverlaySettingsObject(root,NativeOverlaySpecs[GestureMasterIndex]);
            auto master=ReadEdgeMaster(multi);if(!master)return {};
            if(master->legacy){
                // Decouple the old shared master without unexpectedly turning off/on edges.
                multi.SetNamedValue(L"GestureSchema",JsonValue::CreateNumberValue(1));
                multi.SetNamedValue(L"EdgeEnabled",JsonValue::CreateBooleanValue(master->effective));
            }
        }
        for(size_t i=0;i<edit.overlays.size();++i)if(edit.overlays[i]){
            const auto& spec=NativeOverlaySpecs[i];auto obj=OverlaySettingsObject(root,spec);if(!obj)return {};
            if(spec.boolean)obj.SetNamedValue(spec.key,JsonValue::CreateBooleanValue(*edit.overlays[i]!=0));
            else obj.SetNamedValue(spec.key,JsonValue::CreateNumberValue(double(*edit.overlays[i])/spec.divisor));
        }
        if(!ApplyRegionOpacity(root,edit.regionOpacity))return {};
        for(size_t i=0;i<BindingSlotCount;++i)if(edit.bindings[i]&&!ApplyBindingSlot(root,i,*edit.bindings[i]))return {};
        if(!ApplyCustomGestureBatch(root,edit.customGestures))return {};
        if(!ApplyGestureProfileBatch(root,edit.gestureProfiles,edit.gestureAdds))return {};
        for(const auto& p:edit.physicalBindings)if(!ApplyPhysicalBinding(root,p))return {};
        for(size_t i=0;i<edit.tabletBindings.size();++i)if(edit.tabletBindings[i]&&!ApplyTabletBinding(root,i,*edit.tabletBindings[i]))return {};
        if(edit.physicalList&&!ApplyPhysicalList(root,*edit.physicalList))return {};
        for(const auto& item:edit.overlayItems)if(!ApplyOverlayItem(root,item))return {};
        for(const auto& list:edit.overlayItemLists)if(!ApplyOverlayItemList(root,list))return {};
        if(!ApplyOverlayProfileBatch(root,edit.overlayProfiles,edit.overlayAdds))return {};
        return winrt::to_string(root.Stringify());
    }catch(...){return {};}
}
}