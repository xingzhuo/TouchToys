#pragma once
#include "shape_recording.h"
#include "indicator_bindings.h"
#include "app_identity.h"
#include <set>
namespace touchtoys::input {
struct MultiAction {
    IndicatorCommand builtin{};
    CustomAction custom{};
    bool requiresProfileAccess{};
    bool Valid() const noexcept {return builtin!=IndicatorCommand::None || custom.Valid();}
};
inline bool AllowedMultiAction(const MultiAction& action,bool profilesAvailable) noexcept {
    return action.Valid() && (!action.requiresProfileAccess || profilesAvailable);
}
inline int MultiPanelEdge(MultiGesture gesture) noexcept {
    switch(gesture) {
    case MultiGesture::Up:return 2;
    case MultiGesture::Down:return 1;
    case MultiGesture::Left:return 3;
    case MultiGesture::Right:return 0;
    default:return -1;
    }
}
struct MultiBinding {
    int fingers{};
    MultiGesture gesture{};
    MultiAction action;
    ShapeTemplate shape;
};
struct MultiOptions {
    bool enabled{}, holdOnRelease=true;
    double spacing=800,holdMs=200,strictness=60;
    std::vector<MultiBinding> bindings;
    const MultiBinding* Find(int fingers,MultiGesture gesture) const noexcept {
        for(const auto& b:bindings) if(b.fingers==fingers && b.gesture==gesture && b.action.Valid()) return &b;
        return nullptr;
    }
    int MaxTaps(int fingers) const noexcept {
        return Find(fingers,MultiGesture::TripleTap)?3:Find(fingers,MultiGesture::DoubleTap)?2:1;
    }
};
struct MultiProfile {std::wstring target; MultiOptions options;};
inline const MultiOptions& ResolveMulti(const MultiOptions& global,const std::vector<MultiProfile>& profiles,
        const std::vector<std::wstring>& identities,bool profilesAvailable) {
    const int index=SelectProfile(profiles,identities,profilesAvailable);
    return index<0?global:profiles[index].options;
}
// Legacy profile options override recognition parameters/bindings, not the global master.
inline MultiOptions SelectedMulti(const MultiOptions& global,const std::vector<MultiProfile>& profiles,int index) {
    auto result=index>=0 && size_t(index)<profiles.size()?profiles[index].options:global;
    result.enabled=global.enabled;
    return result;
}
class MultiSession {
    MultiOptions options_;
    MultiTouchRecognizer recognizer_;
    MultiTapSequence taps_;
    ShapeRecording recording_;
    ShapeTemplateView ShapeAt(size_t i)const noexcept{
        const auto& binding=options_.bindings[i];
        return {binding.fingers,options_.enabled&&binding.action.Valid()&&binding.gesture==MultiGesture::Custom,
            binding.shape.points,binding.shape.paths};
    }
    std::set<uint32_t> active_;
    bool consumed_{};
    uint64_t cooldown_{};
    std::optional<MultiMatch> panel_;
    MultiAction panelAction_{};
    template<class Dispatch> void FinishPanel(int phase,Dispatch dispatch) {
        if(!panel_) return;
        auto m=*panel_;m.phase=phase;panel_.reset();dispatch(panelAction_,m);
    }
    template<class Dispatch> void Emit(const std::optional<MultiMatch>& match,Dispatch dispatch) {
        if(match) if(auto binding=options_.Find(match->fingers,match->gesture)) dispatch(binding->action,*match);
    }
public:
    void Cancel() {recognizer_.Reset();taps_.Reset();recording_.Reset();active_.clear();consumed_=false;panel_.reset();}
    template<class Dispatch> void CancelPanel(Dispatch dispatch) {FinishPanel(3,dispatch);}
    void Configure(MultiOptions options) {
        Cancel(); options_=std::move(options);
    }
    bool Active() const noexcept {return !active_.empty();}
    bool NeedsTick()const noexcept{return options_.enabled&&(Active()||taps_.Pending());}
    template<class Dispatch> void Tick(uint64_t now,Dispatch dispatch) {
        if(!options_.enabled) return;
        if(!consumed_ && !options_.holdOnRelease && Active()) {
            auto held=recognizer_.Held(now,options_.holdMs,options_.strictness);
            if(held && options_.Find(held->fingers,MultiGesture::Hold)) {
                consumed_=true;taps_.Reset();Emit(held,dispatch);
            }
        }
        if(!Active()) Emit(taps_.Flush(now),dispatch);
    }
    template<class Dispatch> void Feed(uint32_t id,double x,double y,bool down,bool up,bool cancel,uint64_t now,Dispatch dispatch) {
        if(!options_.enabled) return;
        if(down) {
            if(active_.empty()) consumed_=false;
            active_.insert(id);
        }
        if(cancel) {consumed_=true;taps_.Reset();}
        if(panel_ && (cancel || (down && active_.size()!=size_t(panel_->fingers)))) FinishPanel(3,dispatch);
        auto shape=recording_.Feed(id,x,y,down,up,cancel,now,options_.spacing);
        auto match=recognizer_.Feed(id,x,y,down,up,cancel,now,options_.spacing,options_.holdMs,options_.strictness);
        if(up||cancel) active_.erase(id);
        if(panel_ && recognizer_.Invalid()) FinishPanel(3,dispatch);
        if(Active()) {
            if(!consumed_ && !panel_) {
                if(auto drag=recognizer_.CurrentDrag(options_.strictness)) {
                    auto binding=options_.Find(drag->match.fingers,drag->match.gesture);
                    if(binding && binding->action.builtin==IndicatorCommand::ControlCenter) {
                        panel_=drag->match;panel_->phase=0;panelAction_=binding->action;
                        consumed_=true;taps_.Reset();dispatch(panelAction_,*panel_);
                    }
                }
            }
            if(panel_) {
                panel_->phase=1;panel_->distance=recognizer_.DragDistance(panel_->gesture);
                dispatch(panelAction_,*panel_);
            }
            return;
        }
        if((!consumed_ || panel_) && shape && now>=cooldown_) {
            auto at=[this](size_t i){return ShapeAt(i);};
            auto best=MatchShapePathsView(shape->paths,options_.bindings.size(),at,options_.strictness);
            if(!best) best=MatchShapeView(shape->center,shape->fingers,options_.bindings.size(),at,options_.strictness);
            if(best) {
                FinishPanel(3,dispatch);
                taps_.Reset();cooldown_=now+650;consumed_=true;
                dispatch(options_.bindings[*best].action,MultiMatch{shape->fingers,MultiGesture::Custom,shape->end.x,shape->end.y});
            }
        }
        if(panel_) {
            panel_->distance=recognizer_.CompletedDistance(panel_->gesture);
            FinishPanel(cancel||recognizer_.CompletedInvalid()?3:2,dispatch);
        }
        if(!consumed_ && match) {
            Emit(taps_.Displaced(*match,now),dispatch);
            Emit(taps_.Feed(*match,now,options_.MaxTaps(match->fingers)),dispatch);
        }
        if(consumed_) taps_.Reset();
        consumed_=false;
    }
};
}
