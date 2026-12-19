#pragma once
#include "raw_hid_data_index_map.h"
#include "raw_top_axes.h"

namespace touchtoys::input {
struct RawTopParallelPrefix {
    uint8_t report{};
    uint16_t first{};
    explicit operator bool() const noexcept {return first!=0;}
    bool Matches(uint8_t r, unsigned bytes) const noexcept {return first!=0&&r==report&&bytes==169;}
};
// Narrow descriptor proof for the observed 169-byte touchscreen collection.
// Unknown layouts, different report IDs and hybrid streams keep strict selection.
inline RawTopParallelPrefix FindRawTopParallelPrefix(
    unsigned bytes,unsigned dataIndices,const RawTopAxes& axes,
    const HIDP_VALUE_CAPS* values,size_t nv,const HIDP_BUTTON_CAPS* buttons,size_t nb) noexcept {
    if(bytes!=169||dataIndices!=42||!values||!buttons)return {};
    const HIDP_VALUE_CAPS* count=nullptr;
    for(size_t i=0;i<nv;++i){
        const auto& c=values[i];
        if(c.IsAlias||c.IsRange||c.UsagePage!=RawDigitizerPage||c.LinkCollection||
           c.NotRange.Usage!=RawContactCountUsage||c.NotRange.DataIndex!=0||c.BitSize!=8||c.ReportCount!=1)continue;
        if(count)return {};
        count=&c;
    }
    if(!count)return {};
    const auto report=count->ReportID;
    std::array<uint16_t,5> links{};
    for(size_t slot=0;slot<links.size();++slot){
        const auto base=USHORT(2+8*slot);
        for(size_t i=0;i<nb;++i){
            const auto& c=buttons[i];
            if(!c.IsAlias&&!c.IsRange&&c.ReportID==report&&c.UsagePage==RawDigitizerPage&&
               c.NotRange.Usage==RawTipSwitchUsage&&c.NotRange.DataIndex==base&&c.LinkCollection){
                if(links[slot])return {};
                links[slot]=c.LinkCollection;
            }
        }
        const auto link=links[slot];
        if(!link)return {};
        for(size_t j=0;j<slot;++j)if(links[j]==link)return {};
        unsigned bits=0;
        for(size_t i=0;i<nb;++i){
            const auto& c=buttons[i];
            if(!c.IsAlias&&!c.IsRange&&c.ReportID==report&&c.UsagePage==RawDigitizerPage&&
               c.LinkCollection==link&&c.NotRange.Usage==RawConfidenceUsage&&c.NotRange.DataIndex==base+1)bits|=1;
        }
        for(size_t i=0;i<nv;++i){
            const auto& c=values[i];
            if(c.IsAlias||c.IsRange||c.ReportID!=report||c.LinkCollection!=link)continue;
            const auto idx=c.NotRange.DataIndex,u=c.NotRange.Usage;
            if(c.UsagePage==RawDigitizerPage&&u==RawContactIdUsage&&idx==base+2&&c.BitSize==16&&c.ReportCount==1)bits|=2;
            if(c.UsagePage==1&&u==RawXUsage&&idx==base+3&&c.IsAbsolute&&c.BitSize==32&&c.ReportCount==2)bits|=4;
            if(c.UsagePage==1&&u==RawYUsage&&idx==base+5&&c.IsAbsolute&&c.BitSize==32&&c.ReportCount==2)bits|=8;
        }
        const auto* pair=axes.Find(report,link);
        if(bits!=15||!pair||pair->x.lo!=0||pair->y.lo!=0||pair->x.hi!=27388||pair->y.hi!=18258||
           pair->x.count!=2||pair->y.count!=2||pair->x.bits!=32||pair->y.bits!=32)return {};
    }
    return {report,links[0]};
}
enum class RawTopPrefixAction {Unavailable,Inert,End,Sample};
inline RawTopPrefixAction RawTopParallelAction(RawTopParallelPrefix profile,uint8_t report,unsigned bytes,
    bool countRead,unsigned count,bool buttonsRead,bool tip,bool confidence,bool fieldsRead) noexcept {
    if(!profile.Matches(report,bytes))return RawTopPrefixAction::Unavailable;
    if(!countRead)return RawTopPrefixAction::Inert;
    if(count!=1)return RawTopPrefixAction::End;
    if(!buttonsRead)return RawTopPrefixAction::Inert;
    if(!tip||!confidence)return RawTopPrefixAction::End;
    return fieldsRead?RawTopPrefixAction::Sample:RawTopPrefixAction::Inert;
}
} // namespace touchtoys::input
