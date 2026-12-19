#pragma once
#include "../input/edge_route.h"
#include "../input/indicator_bindings.h"
namespace touchtoys::app {
using input::EdgeAction;using input::IndicatorCommand;
// Compatibility mode never substitutes a physical bottom strip for the
// indicator-only bottom region, or captures actions requiring a relay overlay.
inline input::EdgeBindings CompatibilityEdges(input::EdgeBindings all) {
    for(int i=0;i<5;++i){
        const auto a=all.For(i);
        if(i==2 || !(a==EdgeAction::Stage||a==EdgeAction::ControlCenter||(a==EdgeAction::Discrete&&all.custom[i].Valid()))){
            all.actions[i]=EdgeAction::None;all.custom[i]={};
        }
    }
    return all;
}
inline input::IndicatorBindings CompatibilityIndicators(input::IndicatorBindings all){
    for(size_t i=0;i<all.actions.size();++i){
        const auto a=all.actions[i];
        if(a!=IndicatorCommand::PreviousApp&&a!=IndicatorCommand::NextApp&&a!=IndicatorCommand::Overview&&a!=IndicatorCommand::StartMenu&&a!=IndicatorCommand::Desktop&&a!=IndicatorCommand::ControlCenter&&a!=IndicatorCommand::Stage&&a!=IndicatorCommand::AppSettings&&!(a==IndicatorCommand::Custom&&all.custom[i].Valid())){
            all.actions[i]=IndicatorCommand::None;all.custom[i]={};
        }
    }return all;
}
inline bool CompatibilityRequested(bool configured,bool uiAccess)noexcept{return configured||!uiAccess;}
inline bool CompatibilityHasTargets(const input::EdgeBindings& edges,const input::IndicatorBindings& indicators,bool show)noexcept{
    return std::any_of(edges.actions.begin(),edges.actions.end(),[](auto a){return a!=EdgeAction::None;})||
        (show&&std::any_of(indicators.actions.begin(),indicators.actions.end(),[](auto a){return a!=IndicatorCommand::None;}));
}
}
