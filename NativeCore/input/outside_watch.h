#pragma once
#include <windows.h>
#include <mutex>
#include <span>
namespace touchtoys::input {
// Shared between the UI and existing relay. Only fresh outside touch sequences
// are reserved; a mouse click is observed without consuming the physical click.
class OutsideWatch {
    std::mutex lock_;
    RECT bounds_{};
    bool armed_{},pending_{},postFault_{},sealed_{};HWND notify_{};
    bool Hit(POINT p) noexcept {
        if(sealed_ || !armed_ || PtInRect(&bounds_,p)) return false;
        armed_=false;pending_=true;
        if(notify_&&!PostMessageW(notify_,Message,0,0))postFault_=true;
        return true;
    }
public:
    static constexpr UINT Message=WM_APP+87;
    void SetNotify(HWND hwnd){std::lock_guard lock(lock_);if(!sealed_)notify_=hwnd;}
    bool Pending(){std::lock_guard lock(lock_);return pending_;}
    void Arm(RECT bounds) {std::lock_guard lock(lock_);if(!sealed_){bounds_=bounds;armed_=true;pending_=false;}}
    void Update(RECT bounds) {std::lock_guard lock(lock_);if(!sealed_)bounds_=bounds;}
    void Disarm() {std::lock_guard lock(lock_);armed_=pending_=false;}
    // A generation may temporarily disarm, but terminal retirement is irreversible.
    // Serialize with mouse/touch producers and reject any retained overlay reference.
    void Seal(){std::lock_guard lock(lock_);sealed_=true;notify_=nullptr;armed_=pending_=false;bounds_={};}
    bool StopConfirmed(){std::lock_guard lock(lock_);return sealed_&&!notify_&&!armed_&&!pending_&&!postFault_;}
    bool Consume() {std::lock_guard lock(lock_);const bool v=pending_;pending_=false;return v;}
    bool Touch(std::span<const POINTER_TOUCH_INFO> frame,size_t active) {
        if(active) return false;
        std::lock_guard lock(lock_);
        for(const auto& t:frame) {
            const auto& p=t.pointerInfo;
            if((p.pointerFlags&POINTER_FLAG_DOWN) && !(p.pointerFlags&POINTER_FLAG_CANCELED) && Hit(p.ptPixelLocation)) return true;
        }
        return false;
    }
    void Mouse(POINT p) noexcept {
        std::unique_lock lock(lock_,std::try_to_lock);
        if(lock.owns_lock()) Hit(p);
    }
};
}
