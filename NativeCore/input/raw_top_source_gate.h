#pragma once
#include <cstdint>

namespace touchtoys::input {
class RawTopSourceGate {
    uintptr_t owner_{};
    uint32_t id_{};
    uint64_t lastGood_{};
public:
    enum class Sample { Blocked, Down, Move };
    uintptr_t Owner() const noexcept {return owner_;}
    uint32_t Id() const noexcept {return id_;}
    bool Expired(uint64_t now) const noexcept {return owner_&&now-lastGood_>80;}
    bool Ends(uintptr_t source) const noexcept {return owner_&&source==owner_;}
    void Clear() noexcept {owner_=0;id_=0;lastGood_=0;}
    Sample Admit(uintptr_t source,uint32_t id,uint64_t now) noexcept {
        if(!source||(owner_&&source!=owner_))return Sample::Blocked;
        const bool down=!owner_||id!=id_;
        owner_=source;id_=id;lastGood_=now;
        return down?Sample::Down:Sample::Move;
    }
};
}