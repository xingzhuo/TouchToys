#pragma once
#include "raw_hid_data_index_map.h"
#include "raw_top_axes.h"
#include <algorithm>

namespace touchtoys::input {
struct RawTopParallelPrefix {
    uint8_t report{};
    uint8_t size{};
    uint8_t idBits{};
    bool confidence{};
    unsigned reportBytes{};
    std::array<uint16_t,RawHidReportSlots> links{};
    explicit operator bool() const noexcept {return size!=0;}
    bool Matches(uint8_t r,unsigned bytes) const noexcept {return size!=0&&r==report&&bytes==reportBytes;}
    bool ValidId(uint32_t id) const noexcept {return idBits==32||(idBits!=0&&idBits<32&&id<(uint32_t(1)<<idBits));}
};

// The Windows HID parser describes repeated logical Finger collections as
// contact-scoped capabilities with their own data indices. Only disjoint,
// homogeneous groups describe a trustworthy count-delimited prefix. Sort
// descriptor field groups, never device names, link IDs or enumeration order.
inline RawTopParallelPrefix FindRawTopParallelPrefix(
    uint8_t report,unsigned bytes,unsigned dataIndices,const RawTopAxes& axes,
    const HIDP_VALUE_CAPS* values,size_t nv,const HIDP_BUTTON_CAPS* buttons,size_t nb) noexcept {
    constexpr unsigned MaxDescriptorIndices=4096,MaxReportBytes=4096;
    constexpr size_t MaxCaps=256;
    if(bytes<2||bytes>MaxReportBytes||!dataIndices||dataIndices>MaxDescriptorIndices||
       !values||!buttons||nv>MaxCaps||nb>MaxCaps)return {};
    enum Field {Tip,Confidence,Id,X,Y,Fields};
    struct Group {
        uint16_t link{};
        std::array<int,Fields> indexes{{-1,-1,-1,-1,-1}};
        uint8_t idBits{};
        const RawTopAxisPair* axes{};
        int lo{},hi{};
    };
    std::array<Group,RawHidReportSlots> groups{};
    std::array<bool,MaxDescriptorIndices> used{};
    size_t n=0;
    auto record=[&](uint16_t link,unsigned index,Field field)->Group*{
        if(!link||index>=dataIndices||used[index])return nullptr;
        size_t i=0;while(i<n&&groups[i].link!=link)++i;
        if(i==n){if(n==groups.size())return nullptr;groups[n++].link=link;}
        auto& group=groups[i];
        if(group.indexes[field]>=0)return nullptr;
        group.indexes[field]=static_cast<int>(index);
        used[index]=true;
        return &group;
    };
    const auto covers=[](const auto& c,USAGE usage) {
        return c.IsRange?(c.Range.UsageMin<=usage&&usage<=c.Range.UsageMax):c.NotRange.Usage==usage;
    };
    const HIDP_VALUE_CAPS* count=nullptr;
    for(size_t i=0;i<nv;++i){
        const auto& c=values[i];
        if(c.ReportID!=report)continue;
        if(c.UsagePage==RawDigitizerPage&&covers(c,RawContactCountUsage)){
            if(count||c.LinkCollection||c.IsAlias||c.IsRange||c.ReportCount!=1||!c.BitSize||c.BitSize>32||
               c.NotRange.DataIndex>=dataIndices||used[c.NotRange.DataIndex])return {};
            count=&c;used[c.NotRange.DataIndex]=true;continue;
        }
        if(c.UsagePage==RawDigitizerPage&&covers(c,RawContactIdUsage)){
            if(c.IsAlias||c.IsRange||c.ReportCount!=1||!c.BitSize||c.BitSize>32)return {};
            auto* group=record(c.LinkCollection,c.NotRange.DataIndex,Id);if(!group)return {};
            group->idBits=static_cast<uint8_t>(c.BitSize);continue;
        }
        if(c.UsagePage==1&&(covers(c,RawXUsage)||covers(c,RawYUsage))){
            if(c.IsAlias||c.IsRange||!c.IsAbsolute||!c.LinkCollection)return {};
            auto* group=record(c.LinkCollection,c.NotRange.DataIndex,c.NotRange.Usage==RawXUsage?X:Y);
            if(!group)return {};
            group->axes=axes.Find(report,c.LinkCollection);
            if(!group->axes)return {};
            const auto& a=c.NotRange.Usage==RawXUsage?group->axes->x:group->axes->y;
            if(a.lo!=c.LogicalMin||a.hi!=c.LogicalMax||a.bits!=c.BitSize||a.count!=c.ReportCount)return {};
        }
    }
    if(!count||!n)return {};
    for(size_t i=0;i<nb;++i){
        const auto& c=buttons[i];
        if(c.ReportID!=report||c.UsagePage!=RawDigitizerPage||
           (!covers(c,RawTipSwitchUsage)&&!covers(c,RawConfidenceUsage)))continue;
        if(c.IsAlias||c.IsRange||!record(c.LinkCollection,c.NotRange.DataIndex,
           c.NotRange.Usage==RawTipSwitchUsage?Tip:Confidence))return {};
    }
    size_t neededBits=count->BitSize;
    const auto shape=[](const RawTopAxis& a,const RawTopAxis& b){
        return a.lo==b.lo&&a.hi==b.hi&&a.count==b.count&&a.bits==b.bits;
    };
    for(size_t i=0;i<n;++i){
        auto& g=groups[i];
        if(!g.axes||!g.idBits||g.indexes[Tip]<0||g.indexes[X]<0||g.indexes[Y]<0)return {};
        g.lo=g.hi=g.indexes[Tip];
        for(int index:g.indexes)if(index>=0){g.lo=std::min(g.lo,index);g.hi=std::max(g.hi,index);}
        if(g.lo<=count->NotRange.DataIndex&&count->NotRange.DataIndex<=g.hi)return {};
        const auto& reference=groups[0];
        if(g.idBits!=reference.idBits||!shape(g.axes->x,reference.axes->x)||!shape(g.axes->y,reference.axes->y))return {};
        for(size_t f=0;f<Fields;++f){
            const int index=g.indexes[f],expected=reference.indexes[f];
            if((index<0)!=(expected<0)||(index>=0&&index-g.lo!=expected-reference.lo))return {};
        }
        neededBits+=1+(g.indexes[Confidence]>=0?1:0)+g.idBits+g.axes->x.bits*g.axes->x.count+g.axes->y.bits*g.axes->y.count;
    }
    if(neededBits>size_t(bytes-1)*8)return {};
    std::sort(groups.begin(),groups.begin()+n,[](const Group& l,const Group& r){return l.lo<r.lo;});
    RawTopParallelPrefix found{};
    for(size_t i=0;i<n;++i){
        if(i&&groups[i-1].hi>=groups[i].lo)return {};
        found.links[i]=groups[i].link;
    }
    found.report=report;found.size=static_cast<uint8_t>(n);found.idBits=groups[0].idBits;
    found.confidence=groups[0].indexes[Confidence]>=0;found.reportBytes=bytes;
    return found;
}

enum class RawTopPrefixAction {Unavailable,Inert,End,Sample};
inline RawTopPrefixAction RawTopParallelAction(const RawTopParallelPrefix& profile,uint8_t report,unsigned bytes,
    bool countRead,unsigned count,bool buttonsRead,bool tip,bool confidence,bool fieldsRead) noexcept {
    if(!profile.Matches(report,bytes))return RawTopPrefixAction::Unavailable;
    if(!countRead)return RawTopPrefixAction::Inert;
    if(count!=1)return RawTopPrefixAction::End;
    if(!buttonsRead)return RawTopPrefixAction::Inert;
    if(!tip||(profile.confidence&&!confidence))return RawTopPrefixAction::End;
    return fieldsRead?RawTopPrefixAction::Sample:RawTopPrefixAction::Inert;
}

// A prefix is complete if Count fits this report. A zero count can be a
// hybrid continuation and never implies a valid release in this path.
inline bool IsCompletePassivePrefix(const RawTopParallelPrefix& profile,uint8_t report,unsigned bytes,
    unsigned count,unsigned maxContacts) noexcept {
    return profile.Matches(report,bytes)&&count>0&&count<=profile.size&&count<=maxContacts;
}
} // namespace touchtoys::input
