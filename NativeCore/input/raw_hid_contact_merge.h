#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <algorithm>

namespace touchtoys::input {
// Descriptor-independent patch emitted by the HID DataIndex decoder. A field
// is changed only when that usage was present in this report. Device handle and
// LinkCollection are part of identity: ContactID alone is not globally unique.
enum RawHidField : uint8_t { RawHidTip=1, RawHidConfidence=2, RawHidX=4, RawHidY=8 };
struct RawHidContactPatch {
    uintptr_t device{};
    uint16_t linkCollection{};
    uint16_t contactId{};
    uint8_t fields{};
    bool tip{};
    bool confidence{};
    uint32_t x{},y{};
};
struct RawHidContactState {
    uintptr_t device{};
    uint16_t linkCollection{},contactId{};
    uint32_t x{},y{};
    bool tipKnown{},tip{};
    bool confidenceKnown{},confidence{};
    bool xKnown{},yKnown{};
    bool used{};
    bool Active() const noexcept { return used&&tipKnown&&tip&&(!confidenceKnown||confidence); }
};

// Small bounded cache. It deliberately does not interpret ContactCount or
// infer Tip=false from an omitted usage: those decisions require descriptor
// semantics and explicit report-completeness evidence from the decoder.
class RawHidContactMerge {
    static constexpr size_t Capacity=40; // up to eight TLC/device groups x five contacts
    std::array<RawHidContactState,Capacity> states_{};
    RawHidContactState* Find(const RawHidContactPatch& p) noexcept {
        for(auto& s:states_) if(s.used&&s.device==p.device&&s.linkCollection==p.linkCollection&&s.contactId==p.contactId)return &s;
        return nullptr;
    }
public:
    static constexpr size_t MaxStates=Capacity;
    size_t Size() const noexcept { size_t n=0;for(const auto& s:states_)n+=s.used;return n; }
    const RawHidContactState* Find(uintptr_t device,uint16_t link,uint16_t id) const noexcept {
        for(const auto& s:states_)if(s.used&&s.device==device&&s.linkCollection==link&&s.contactId==id)return &s;
        return nullptr;
    }
    bool Apply(const RawHidContactPatch& p) noexcept {
        if(!p.device||!p.contactId||!p.fields||(p.fields&~uint8_t(RawHidTip|RawHidConfidence|RawHidX|RawHidY)))return false;
        auto* s=Find(p);if(!s){for(auto& candidate:states_)if(!candidate.used){s=&candidate;*s={};s->used=true;s->device=p.device;s->linkCollection=p.linkCollection;s->contactId=p.contactId;break;}}
        if(!s)return false;
        if(p.fields&RawHidTip){s->tip=p.tip;s->tipKnown=true;}
        if(p.fields&RawHidConfidence){s->confidence=p.confidence;s->confidenceKnown=true;}
        if(p.fields&RawHidX){s->x=p.x;s->xKnown=true;}
        if(p.fields&RawHidY){s->y=p.y;s->yKnown=true;}
        return true;
    }
    void RemoveDevice(uintptr_t device) noexcept {for(auto& s:states_)if(s.used&&s.device==device)s={};}
    void Clear() noexcept {states_={};}
};
}
