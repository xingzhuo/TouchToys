#pragma once
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>
#include "raw_hid_contact_merge.h"

namespace touchtoys::input {
inline constexpr USAGE RawDigitizerPage=0x0D;
inline constexpr USAGE RawTouchscreenUsage=0x04;
inline constexpr bool IsVerifiedRawTouchscreenTlc(USAGE rawPage,USAGE rawUsage,USAGE parsedPage,USAGE parsedUsage) noexcept {
    return rawPage==RawDigitizerPage&&rawUsage==RawTouchscreenUsage&&parsedPage==rawPage&&parsedUsage==rawUsage;
}
inline constexpr USAGE RawTipSwitchUsage=0x42;
inline constexpr USAGE RawConfidenceUsage=0x47;
inline constexpr USAGE RawContactIdUsage=0x51;
inline constexpr USAGE RawContactCountUsage=0x54;
inline constexpr USAGE RawXUsage=0x30;
inline constexpr USAGE RawYUsage=0x31;
struct RawHidDataIndexEntry { USAGE page{},usage{}; USHORT linkCollection{}; bool used{}; };
inline constexpr size_t RawHidReportSlots=32; // descriptor slots, not simultaneous active fingers
struct RawHidDecodedReport {
    std::array<RawHidContactPatch,RawHidReportSlots> contacts{};
    size_t contactCount{};
    std::optional<uint32_t> declaredContactCount;
};

inline const RawHidContactPatch* RawHidSoleTip(const RawHidDecodedReport& report) noexcept {
    if(!report.declaredContactCount||*report.declaredContactCount!=1||report.contactCount>report.contacts.size())return nullptr;
    const RawHidContactPatch* selected=nullptr;
    for(size_t i=0;i<report.contactCount;++i){
        const auto& c=report.contacts[i];
        if(!(c.fields&RawHidTip)||!c.tip)continue;
        if(selected||((c.fields&RawHidConfidence)&&!c.confidence))return nullptr;
        selected=&c;
    }
    return selected;
}

// Immutable per-device descriptor map. Only digitizer usages needed by the
// contact merger are retained; DataIndex is resolved through HIDP caps, never
// guessed from ordering or assumed to equal Usage/LinkCollection.
class RawHidDataIndexMap {
    std::array<RawHidDataIndexEntry,4096> entries_{};
    bool coordinates_=true;
    bool Relevant(USAGE page,USAGE usage) const noexcept {
        return (coordinates_&&page==1&&(usage==RawXUsage||usage==RawYUsage))||(page==RawDigitizerPage&&(usage==RawTipSwitchUsage||usage==RawConfidenceUsage||
            usage==RawContactIdUsage||usage==RawContactCountUsage));
    }
    bool Add(USHORT index,USAGE page,USAGE usage,USHORT link) noexcept {
        if(index>=entries_.size()||!Relevant(page,usage))return true;
        auto& e=entries_[index];if(e.used)return e.page==page&&e.usage==usage&&e.linkCollection==link;
        e={page,usage,link,true};return true;
    }
public:
    template<class Caps> bool AddCaps(const Caps* caps,size_t count) noexcept {
        if(count&&!caps)return false;
        for(size_t i=0;i<count;++i){const auto& c=caps[i];
            if(c.IsRange){
                const auto relevant=[&](USAGE usage){return c.Range.UsageMin<=usage&&usage<=c.Range.UsageMax&&Relevant(c.UsagePage,usage);};
                if(!relevant(RawXUsage)&&!relevant(RawYUsage)&&!relevant(RawTipSwitchUsage)&&!relevant(RawConfidenceUsage)&&!relevant(RawContactIdUsage)&&!relevant(RawContactCountUsage))continue;
                if(c.Range.DataIndexMax<c.Range.DataIndexMin||c.Range.UsageMax<c.Range.UsageMin)return false;
                const size_t n=size_t(c.Range.DataIndexMax-c.Range.DataIndexMin)+1;
                if(n!=size_t(c.Range.UsageMax-c.Range.UsageMin)+1)return false;
                for(size_t j=0;j<n;++j)if(!Add(USHORT(c.Range.DataIndexMin+j),c.UsagePage,USAGE(c.Range.UsageMin+j),c.LinkCollection))return false;
            }else if(!Add(c.NotRange.DataIndex,c.UsagePage,c.NotRange.Usage,c.LinkCollection))return false;
        }
        return true;
    }
    const RawHidDataIndexEntry* Lookup(USHORT index) const noexcept {return index<entries_.size()&&entries_[index].used?&entries_[index]:nullptr;}
    bool Build(PHIDP_PREPARSED_DATA preparsed,bool coordinates=true) noexcept {
        coordinates_=coordinates;
        if(!preparsed)return false;HIDP_CAPS caps{};if(HidP_GetCaps(preparsed,&caps)!=HIDP_STATUS_SUCCESS||caps.NumberInputDataIndices>entries_.size())return false;
        std::array<HIDP_BUTTON_CAPS,256> buttons{};USHORT bc=caps.NumberInputButtonCaps;
        if(caps.NumberInputButtonCaps){if(caps.NumberInputButtonCaps>buttons.size()||HidP_GetButtonCaps(HidP_Input,buttons.data(),&bc,preparsed)!=HIDP_STATUS_SUCCESS||bc>buttons.size())return false;}
        std::array<HIDP_VALUE_CAPS,256> values{};USHORT vc=caps.NumberInputValueCaps;
        if(caps.NumberInputValueCaps){if(caps.NumberInputValueCaps>values.size()||HidP_GetValueCaps(HidP_Input,values.data(),&vc,preparsed)!=HIDP_STATUS_SUCCESS||vc>values.size())return false;}
        return AddCaps(buttons.data(),bc)&&AddCaps(values.data(),vc);
    }
    bool Decode(uintptr_t device,const HIDP_DATA* data,size_t count,RawHidDecodedReport& out) const noexcept {
        out={};if(!device||(count&&!data)||count>4096)return false;
        struct Partial {USHORT link{},id{};uint8_t fields{};bool tip{},confidence{};uint32_t x{},y{};bool idKnown{};};
        std::array<Partial,RawHidReportSlots> partials{};size_t n=0;
        for(size_t i=0;i<count;++i){const auto* e=Lookup(data[i].DataIndex);if(!e)continue;
            if(e->usage==RawContactCountUsage){out.declaredContactCount=data[i].RawValue;continue;}
            size_t slot=0;for(;slot<n;++slot)if(partials[slot].link==e->linkCollection)break;
            if(slot==n){if(n==partials.size())return false;partials[n].link=e->linkCollection;++n;}
            auto& p=partials[slot];
            switch(e->usage){case RawTipSwitchUsage:p.fields|=RawHidTip;p.tip=data[i].On!=FALSE;break;
            case RawConfidenceUsage:p.fields|=RawHidConfidence;p.confidence=data[i].On!=FALSE;break;
            case RawContactIdUsage:if(data[i].RawValue>65535)return false;p.id=USHORT(data[i].RawValue);p.idKnown=true;break;
            case RawXUsage:p.fields|=RawHidX;p.x=data[i].RawValue;break;
            case RawYUsage:p.fields|=RawHidY;p.y=data[i].RawValue;break;default:break;}
        }
        for(size_t i=0;i<n;++i){const auto& p=partials[i];if(!p.idKnown||!p.fields)continue;
            auto& dst=out.contacts[out.contactCount++];dst.device=device;dst.linkCollection=p.link;dst.contactId=p.id;dst.fields=p.fields;dst.tip=p.tip;dst.confidence=p.confidence;dst.x=p.x;dst.y=p.y;
        }
        return true;
    }
};
}
