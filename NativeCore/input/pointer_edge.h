#pragma once
#include "edge_tracker.h"
#include "contact_release.h"
#include <limits>
namespace touchtoys::input {
// One owner across edge windows. The host decides whether a window is enabled,
// supplies the origin monitor's scale, and routes emitted packets.
class PointerEdge {
    EdgeTracker tracker_;
    ContactRelease cancelledContact_;
    HWND owner_{};
    UINT32 pointer_{};
    int sequence_{};
    POINT origin_{};
    void Reset() noexcept { owner_=nullptr; pointer_=0; }
public:
    bool Active() const noexcept { return tracker_.Active(); }
    HWND Owner() const noexcept { return owner_; }
    // Cancellation of recognition is not evidence of a physical UP.
    bool ContactsReleased()noexcept{return !pointer_&&cancelledContact_.PollSystem();}
    template<class Emit> void Cancel(Emit emit) {
        if(pointer_){
            const std::array<UINT32,1> ids{pointer_};
            cancelledContact_.Capture(ids);
            cancelledContact_.PollSystem();
        }
        Reset();tracker_.Cancel(emit);
    }
    template<class Emit,class Indicate,class Lifecycle>
    bool Handle(HWND hwnd,UINT msg,WPARAM wp,Edge edge,double scale,bool compat,
                bool enabled,Emit emit,Indicate indicate,Lifecycle lifecycle) {
        const UINT32 id=GET_POINTERID_WPARAM(wp);
        if(msg==WM_CANCELMODE || msg==WM_DESTROY) {
            if(owner_==hwnd) { Cancel(emit); lifecycle(3,origin_,0.); }
            return false;
        }
        if(msg==WM_POINTERCAPTURECHANGED) {
            if(owner_==hwnd && pointer_==id) { Cancel(emit); lifecycle(3,origin_,0.); return true; }
            return false;
        }
        if(msg!=WM_POINTERDOWN && msg!=WM_POINTERUPDATE && msg!=WM_POINTERUP) return false;
        POINTER_INFO info{};
        if(msg==WM_POINTERDOWN) {
            if(!enabled || Active() || owner_ || !ContactsReleased() || !GetPointerInfo(id,&info) ||
               info.pointerType!=PT_TOUCH || (info.pointerFlags&POINTER_FLAG_CANCELED)) return false;
            sequence_=sequence_==(std::numeric_limits<int>::max)()?1:sequence_+1;
            origin_=info.ptPixelLocation;
            if(!tracker_.Begin(sequence_,edge,origin_,scale,GetTickCount64(),compat)) return false;
            owner_=hwnd; pointer_=id;
            lifecycle(0,origin_,0.);
            return true;
        }
        if(owner_!=hwnd || pointer_!=id || !Active()) return false;
        if(!enabled || !GetPointerInfo(id,&info) || (info.pointerFlags&POINTER_FLAG_CANCELED)) {
            Cancel(emit); lifecycle(3,origin_,0.); return true;
        }
        const bool release=msg==WM_POINTERUP;
        const double travel=(std::max)(std::abs(double(info.ptPixelLocation.x)-origin_.x),
            std::abs(double(info.ptPixelLocation.y)-origin_.y))/scale;
        lifecycle(1,origin_,travel);
        const auto result=tracker_.Sample(info.ptPixelLocation,GetTickCount64(),release,emit);
        // A nested owner cancellation may have revoked this pointer.
        if(owner_!=hwnd||pointer_!=id)return true;
        if(release) {
            Reset();
            indicate(result,origin_);
            lifecycle(2,origin_,travel);
        }
        return true;
    }
};
}
