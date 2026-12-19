#pragma once
#include "edge_tracker.h"
#include "custom_action.h"
#include <array>
#include <string_view>
namespace touchtoys::input {
enum class EdgeAction { None, Stage, ControlCenter, Overview, Discrete, Wheel, BallToggle, VirtualDial, Gamepad };
struct EdgeBindings {
    std::array<EdgeAction,5> actions{};
    std::array<CustomAction,5> custom{};
    bool operator==(const EdgeBindings&) const = default;
    EdgeAction For(int edge) const noexcept {
        return edge>=0 && edge<5 ? actions[edge] : EdgeAction::None;
    }
};
inline EdgeAction NativeAction(int edge,bool enabled,bool master,int kind,std::wstring_view command) noexcept {
    if(!enabled || kind!=1 || edge<0 || edge>=5 || (!master && edge!=0 && edge!=3)) return EdgeAction::None;
    if(command==L"Stage" && edge!=2) return EdgeAction::Stage;
    if(command==L"ControlCenter" && (edge==2 || edge==1 || edge==4)) return EdgeAction::ControlCenter;
    if(command==L"Overview" && edge==2) return EdgeAction::Overview;
    if(command==L"Wheel") return EdgeAction::Wheel;
    if(command==L"BallToggle") return EdgeAction::BallToggle;
    if(command==L"VirtualDial") return EdgeAction::VirtualDial;
    if(command==L"Gamepad") return EdgeAction::Gamepad;
    return EdgeAction::None;
}
// Latch the action at Begin, never change it mid-gesture on configuration reload.
class EdgeRouter {
    EdgeBindings bindings_{};
    EdgeAction action_{};
    GesturePacket last_{};
public:
    bool Idle()const noexcept{return action_==EdgeAction::None;}
    template<class Dispatch> void Cancel(Dispatch dispatch) {
        if(action_!=EdgeAction::None) {
            auto p=last_; p.phase=3; p.velocity=0;
            auto action=action_; action_=EdgeAction::None; dispatch(action,p);
        }
    }
    template<class Dispatch> void Configure(EdgeBindings bindings,Dispatch dispatch) {
        if(bindings_==bindings) return;
        Cancel(dispatch); bindings_=bindings;
    }
    template<class Dispatch> bool Route(GesturePacket p,Dispatch dispatch) {
        if(p.token<=0 || p.phase<0 || p.phase>3 || !std::isfinite(p.distance) || !std::isfinite(p.velocity)) return false;
        if(p.phase==0) {
            Cancel(dispatch);
            const auto a=bindings_.For(p.edge);
            if(a==EdgeAction::None)return false;
            // Latch before dispatch so a reentrant cancellation sees the
            // actual route. Do not resurrect it when the callback returns.
            action_=a;last_=p;
            const bool accepted=dispatch(a,p);
            const bool current=action_==a&&last_.token==p.token&&last_.edge==p.edge;
            if(current&&!accepted)action_=EdgeAction::None;
            return current&&accepted;
        }
        if(action_==EdgeAction::None || p.token!=last_.token || p.edge!=last_.edge) return false;
        last_=p;
        const auto a=action_;
        if(p.phase>=2)action_=EdgeAction::None;
        const bool accepted=dispatch(a,p);
        if(p.phase<2&&!accepted&&action_==a&&last_.token==p.token&&last_.edge==p.edge)action_=EdgeAction::None;
        return accepted;
    }
};
}
