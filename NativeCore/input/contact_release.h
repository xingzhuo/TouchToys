#pragma once
#include <windows.h>
#include <array>
#include <span>
#include <cstdint>
namespace touchtoys::input {
// GetPointerInfo can return cached frames or fail after unregister. Neither a
// stale in-contact frame nor a failed lookup proves the contact has ended.
enum class ContactState { Unknown, Active, Released };
inline ContactState ClassifyContact(bool found,POINTER_FLAGS flags) noexcept {
    if(!found) return ContactState::Unknown;
    if(flags&(POINTER_FLAG_UP|POINTER_FLAG_CANCELED)) return ContactState::Released;
    if(flags&POINTER_FLAG_INCONTACT) return ContactState::Active;
    return ContactState::Released;
}
class ContactRelease {
    std::array<UINT32,256> ids_{};
    size_t count_{};
    bool valid_{true};
public:
    bool Capture(std::span<const UINT32> contacts) noexcept {
        count_=0;valid_=contacts.size()<=ids_.size();
        if(!valid_) return false;
        for(auto id:contacts) {
            if(!id) {valid_=false;return false;}
            ids_[count_++]=id;
        }
        return true;
    }
    size_t Pending() const noexcept {return count_;}
    template<class Query> bool Poll(Query query) noexcept {
        if(!valid_) return false;
        for(size_t i=0;i<count_;) {
            if(query(ids_[i])==ContactState::Released) ids_[i]=ids_[--count_];
            else ++i;
        }
        return count_==0;
    }
    bool PollSystem() noexcept {
        return Poll([](UINT32 id) noexcept {
            POINTER_INFO p{};
            const bool found=GetPointerInfo(id,&p)!=FALSE;
            return ClassifyContact(found && p.pointerType==PT_TOUCH,p.pointerFlags);
        });
    }
};
// Initial startup has no observed contact IDs. Require a deliberate user
// acknowledgement; do not treat an idle mouse or an empty ID set as proof.
struct ReleasePermit {
    uint64_t confirmedAt{};
    bool confirmed{};
    bool Fresh(uint64_t now) const noexcept {
        return confirmed && now>=confirmedAt && now-confirmedAt<=5000;
    }
};
inline bool RecoveryMayRegister(bool knownReleased,bool freshConfirmation,bool desktopSafe,
                                bool cleanStop,bool retryable) noexcept {
    return knownReleased && freshConfirmation && desktopSafe && cleanStop && retryable;
}
}
