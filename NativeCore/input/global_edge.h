#pragma once
#include "edge_geometry.h"
#include "edge_route.h"
#include <span>
#include <optional>
#include <climits>
namespace touchtoys::input {
enum class OriginKind { Unknown, External, OwnWindow };
inline OriginKind GlobalOrigin(POINT p) noexcept {
    const HWND hit=WindowFromPoint(p);
    DWORD pid{};
    if(!hit || !GetWindowThreadProcessId(hit,&pid) || !pid) return OriginKind::Unknown;
    return pid==GetCurrentProcessId()?OriginKind::OwnWindow:OriginKind::External;
}
inline bool IsTop(Edge edge) noexcept {return edge==Edge::TopLeft || edge==Edge::TopRight;}
inline std::optional<Edge> GlobalEdgeAt(POINT point,RECT screen,double scale,bool wide,const EdgeBindings& bindings,
                                        OriginKind origin=OriginKind::External) noexcept {
    // Until native caption/settings guard windows are identified, exclude all own/unknown windows.
    if(origin!=OriginKind::External || !PtInRect(&screen,point) || !std::isfinite(scale) || scale<=0) return {};
    const auto g=BuildEdgeGeometry(screen,scale,false,wide,33,33,40,screen.bottom);
    for(int i:{0,3,2,4,1}) {
        const auto action=bindings.For(i);
        if(action!=EdgeAction::None && PtInRect(&g.edges[i],point)) return static_cast<Edge>(i);
    }
    return {};
}
class GlobalEdgeSequence {
    EdgeBindings bindings_{};
    EdgeTracker tracker_;
    std::optional<UINT32> id_,lastFrame_;
    RECT screen_{};
    int token_{};
    bool wide_{};
public:
    bool Active() const noexcept {return id_.has_value();}
    void Configure(EdgeBindings bindings,bool wide) {
        bindings_=std::move(bindings);wide_=wide;id_.reset();lastFrame_.reset();tracker_=EdgeTracker{};
    }
    template<class Emit> void Cancel(Emit emit) {
        tracker_.Cancel(emit);id_.reset();
    }
    bool Reserve(std::span<const POINTER_TOUCH_INFO> frame,size_t active,RECT screen,double scale,uint64_t now,
                 OriginKind origin=OriginKind::External) {
        if(id_ || active) return false;
        const POINTER_INFO* first=nullptr;
        for(const auto& t:frame) if(t.pointerInfo.pointerFlags&POINTER_FLAG_DOWN) {
            if(first) return false;
            first=&t.pointerInfo;
        }
        if(!first || first->pointerFlags&(POINTER_FLAG_UP|POINTER_FLAG_CANCELED)) return false;
        const auto edge=GlobalEdgeAt(first->ptPixelLocation,screen,scale,wide_,bindings_,origin);
        if(!edge) return false;
        token_=token_==INT_MAX?1:token_+1;
        if(!tracker_.Begin(token_,*edge,first->ptPixelLocation,scale,now,false,true)) return false;
        id_=first->pointerId;screen_=screen;
        // Legacy top contacts are forwarded; only side/bottom contacts are reserved.
        return !IsTop(*edge);
    }
    template<class Emit> void Frame(UINT32 frameId,std::span<const POINTER_TOUCH_INFO> frame,uint64_t now,Emit emit) {
        if(lastFrame_ && *lastFrame_==frameId) return;
        lastFrame_=frameId;
        if(!id_) return;
        for(const auto& t:frame) {
            const auto& p=t.pointerInfo;
            if((p.pointerId!=*id_ && (p.pointerFlags&POINTER_FLAG_DOWN)) ||
                (p.pointerId==*id_ && ((p.pointerFlags&POINTER_FLAG_CANCELED) || !PtInRect(&screen_,p.ptPixelLocation)))) {
                Cancel(emit);return;
            }
        }
        for(const auto& t:frame) {
            const auto& p=t.pointerInfo;
            if(p.pointerId!=*id_) continue;
            const bool end=(p.pointerFlags&POINTER_FLAG_UP)!=0;
            tracker_.Sample(p.ptPixelLocation,now,end,emit);
            if(end) id_.reset();
            break;
        }
    }
};
}
