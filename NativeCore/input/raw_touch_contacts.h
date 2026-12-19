#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstddef>

namespace touchtoys::input {
// A complete, already descriptor-decoded contact snapshot. HID parsing and
// partial-report merging stay outside this state machine.
inline constexpr size_t RawTouchMaxContacts = 5;
struct RawTouchContact {
    uint32_t id{};
    uint32_t x{};
    uint32_t y{};
    bool tip{};
    bool confidenceKnown{};
    bool confidence{true};
};
struct RawTouchFrame {
    uint8_t contactCount{};
    std::array<RawTouchContact, RawTouchMaxContacts> contacts{};
};
enum class RawTouchPhase : uint8_t { Down=1, Move=2, Up=3, Cancel=4 };
struct RawTouchEvent {
    RawTouchPhase phase{};
    uint32_t id{};
    uint32_t x{};
    uint32_t y{};
};

// Fixed-capacity, allocation-free lifecycle tracker. The caller must feed
// complete snapshots in report order; malformed snapshots cancel the current
// generation rather than risking stuck contacts.
class RawTouchContacts {
    struct Active { uint32_t id{},x{},y{}; bool used{}; };
    std::array<Active,RawTouchMaxContacts> active_{};
    size_t count_{};
    uint64_t generation_{};

    template<class Emit> void CancelAll(Emit emit) {
        for(auto& a:active_) if(a.used) emit(RawTouchEvent{RawTouchPhase::Cancel,a.id,a.x,a.y});
        active_={}; count_=0; ++generation_;
    }
public:
    size_t Count() const noexcept { return count_; }
    uint64_t Generation() const noexcept { return generation_; }
    void Reset() noexcept { active_={}; count_=0; ++generation_; }

    template<class Emit> bool Apply(const RawTouchFrame& frame, Emit emit) {
        auto invalid=[&] { CancelAll(emit); return false; };
        if(frame.contactCount>RawTouchMaxContacts) return invalid();
        std::array<RawTouchContact,RawTouchMaxContacts> incoming{};
        size_t incomingCount=0;
        for(const auto& c:frame.contacts) {
            if(!c.tip || (c.confidenceKnown&&!c.confidence)) continue;
            if(!c.id || c.id>65535 || c.x>65535 || c.y>65535) return invalid();
            for(size_t i=0;i<incomingCount;++i) if(incoming[i].id==c.id) return invalid();
            if(incomingCount==incoming.size()) return invalid();
            incoming[incomingCount++]=c;
        }
        if(incomingCount!=frame.contactCount) return invalid();

        // Emit UP for contacts absent from this complete frame first, preserving
        // the previous last-known position for consumers that need it.
        for(auto& old:active_) if(old.used) {
            bool found=false;
            for(size_t i=0;i<incomingCount;++i) if(incoming[i].id==old.id){found=true;break;}
            if(!found) { emit(RawTouchEvent{RawTouchPhase::Up,old.id,old.x,old.y}); old={}; --count_; }
        }
        for(size_t i=0;i<incomingCount;++i) {
            const auto& c=incoming[i]; Active* found=nullptr; Active* free=nullptr;
            for(auto& a:active_) { if(a.used&&a.id==c.id) found=&a; else if(!a.used&&!free) free=&a; }
            if(found) {
                if(found->x!=c.x||found->y!=c.y) {
                    found->x=c.x; found->y=c.y;
                    emit(RawTouchEvent{RawTouchPhase::Move,c.id,c.x,c.y});
                }
            } else {
                if(!free) return invalid();
                *free=Active{c.id,c.x,c.y,true}; ++count_;
                emit(RawTouchEvent{RawTouchPhase::Down,c.id,c.x,c.y});
            }
        }
        return true;
    }

    template<class Emit> void DeviceLost(Emit emit) { CancelAll(emit); }
};
}
