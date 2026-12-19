#include "raw_hid_data_index_map.h"
#include "raw_top_axes.h"
#include "raw_top_parallel_prefix.h"
#include "raw_top_source_gate.h"
#include <iostream>
#include <string_view>
#include <cstdio>
using namespace touchtoys::input;
static int failures=0;static void Check(bool b,const char*n){if(!b){std::printf("FAIL: %s\n",n);++failures;}}
int main(int argc,char** argv){
    if(argc==2&&std::string_view(argv[1])=="--replay-sources"){
        RawTopSourceGate gate;uintptr_t source;uint32_t id;uint64_t now;int event;
        unsigned moves=0,downs=0,blocked=0,foreignEnds=0,frames=0;
        while(std::cin>>source>>id>>now>>event){
            ++frames;
            if(gate.Expired(now))gate.Clear();
            if(event==0){if(gate.Ends(source))gate.Clear();else if(gate.Owner())++foreignEnds;continue;}
            if(event<0)continue;
            switch(gate.Admit(source,id,now)){
                case RawTopSourceGate::Sample::Down:++downs;break;
                case RawTopSourceGate::Sample::Move:++moves;break;
                default:++blocked;break;
            }
        }
        std::printf("rows=%u downs=%u moves=%u blockedForeign=%u ignoredForeignEnds=%u\n",frames,downs,moves,blocked,foreignEnds);
        return frames&&downs==9&&moves==314&&blocked&&foreignEnds?0:1;
    }
    RawTopSourceGate sourceGate;
    Check(!sourceGate.Owner()&&!sourceGate.Ends(1),"descriptor discovery does not claim ownership");
    Check(sourceGate.Admit(2,9,0)==RawTopSourceGate::Sample::Down,"first valid contact takes ownership");
    Check(sourceGate.Admit(1,9,20)==RawTopSourceGate::Sample::Blocked&&!sourceGate.Ends(1),"same ID from another source cannot continue or terminate contact");
    Check(sourceGate.Admit(2,9,30)==RawTopSourceGate::Sample::Move&&sourceGate.Expired(111),"owner retains continuous samples, then can expire");
    sourceGate.Clear();Check(sourceGate.Admit(1,9,112)==RawTopSourceGate::Sample::Down,"source after expiry starts, never merges");
    Check(IsVerifiedRawTouchscreenTlc(0x0d,0x04,0x0d,0x04),"Windows raw and preparsed data independently identify a touchscreen");
    Check(!IsVerifiedRawTouchscreenTlc(0x0d,0x05,0x0d,0x05)&&!IsVerifiedRawTouchscreenTlc(0x0d,0x04,0x0d,0x02)&&
        !IsVerifiedRawTouchscreenTlc(0x0d,0x04,0x01,0x04)&&!IsVerifiedRawTouchscreenTlc(0x01,0x04,0x0d,0x04),
        "reject touchpads, pens and mismatched collection identity");
    RawHidDataIndexMap map;
    HIDP_BUTTON_CAPS buttons[2]{};
    buttons[0].UsagePage=RawDigitizerPage;buttons[0].IsRange=FALSE;buttons[0].NotRange.DataIndex=1;buttons[0].NotRange.Usage=RawTipSwitchUsage;buttons[0].LinkCollection=1;
    buttons[1].UsagePage=RawDigitizerPage;buttons[1].IsRange=FALSE;buttons[1].NotRange.DataIndex=2;buttons[1].NotRange.Usage=RawConfidenceUsage;buttons[1].LinkCollection=1;
    HIDP_VALUE_CAPS values[4]{};
    values[0].UsagePage=RawDigitizerPage;values[0].NotRange.DataIndex=3;values[0].NotRange.Usage=RawContactIdUsage;values[0].LinkCollection=1;
    values[1].UsagePage=1;values[1].NotRange.DataIndex=4;values[1].NotRange.Usage=RawXUsage;values[1].LinkCollection=1;
    values[2].UsagePage=1;values[2].NotRange.DataIndex=5;values[2].NotRange.Usage=RawYUsage;values[2].LinkCollection=1;
    values[3].UsagePage=RawDigitizerPage;values[3].NotRange.DataIndex=6;values[3].NotRange.Usage=RawContactCountUsage;values[3].LinkCollection=0;
    Check(map.AddCaps(buttons,2)&&map.AddCaps(values,4),"descriptor caps mapped");
    HIDP_VALUE_CAPS pressure{};
    pressure.UsagePage=RawDigitizerPage;pressure.NotRange.DataIndex=7;pressure.NotRange.Usage=RawXUsage;pressure.LinkCollection=1;
    Check(map.AddCaps(&pressure,1)&&!map.Lookup(7),"digitizer tip pressure is not desktop X");
    HIDP_VALUE_CAPS irrelevant{};
    irrelevant.UsagePage=0x0c;irrelevant.IsRange=TRUE;irrelevant.Range.UsageMin=1;irrelevant.Range.UsageMax=7;irrelevant.Range.DataIndexMin=8;irrelevant.Range.DataIndexMax=8;
    Check(map.AddCaps(&irrelevant,1)&&!map.Lookup(8),"irrelevant ranges do not reject the touchscreen descriptor");
    Check(map.Lookup(3)&&map.Lookup(3)->usage==RawContactIdUsage&&map.Lookup(3)->linkCollection==1,"data index resolves usage and link collection");
    HIDP_DATA data[6]{};data[0].DataIndex=1;data[0].On=TRUE;data[1].DataIndex=2;data[1].On=TRUE;data[2].DataIndex=3;data[2].RawValue=367;data[3].DataIndex=4;data[3].RawValue=1222;data[4].DataIndex=5;data[4].RawValue=803;data[5].DataIndex=6;data[5].RawValue=1;
    RawHidDecodedReport out{};Check(map.Decode(0x100B5,data,6,out),"report decoded");
    Check(out.contactCount==1&&out.declaredContactCount&&*out.declaredContactCount==1,"contact count kept separate from contact patch count");
    if(out.contactCount){const auto&p=out.contacts[0];Check(p.device==0x100B5&&p.linkCollection==1&&p.contactId==367,"contact identity uses device, link collection and ID");Check(p.fields==(RawHidTip|RawHidConfidence|RawHidX|RawHidY)&&p.tip&&p.confidence&&p.x==1222&&p.y==803,"all fields decoded");}
    auto fixture=out;
    auto& stale=fixture.contacts[1];stale.fields=RawHidConfidence|RawHidX|RawHidY;stale.confidence=true;stale.x=8;stale.y=12;fixture.contactCount=2;
    Check(RawHidSoleTip(fixture)==&fixture.contacts[0],"inactive slot with stale coordinates does not hide the moving finger");
    fixture.declaredContactCount=2;
    Check(!RawHidSoleTip(fixture),"declared multi-touch is ignored even when only one Tip remains active");
    fixture.declaredContactCount=1;stale.fields|=RawHidTip;stale.tip=true;
    Check(!RawHidSoleTip(fixture),"ambiguous active slots do not activate");
    HIDP_DATA partial[2]{};partial[0].DataIndex=3;partial[0].RawValue=367;partial[1].DataIndex=4;partial[1].RawValue=1300;
    Check(map.Decode(0x100B5,partial,2,out)&&out.contactCount==1&&out.contacts[0].fields==RawHidX&&out.contacts[0].x==1300,"partial report emits only fields actually present");
    data[2].RawValue=0;Check(map.Decode(0x100B5,data,6,out)&&out.contactCount==1&&out.contacts[0].contactId==0,"valid zero ContactID is a contact, not a missing usage");
    HIDP_DATA unknown{};unknown.DataIndex=4095;Check(map.Decode(0x100B5,&unknown,1,out)&&out.contactCount==0,"unknown data indices ignored");
    // A single active contact can arrive in a frame with ten populated descriptor slots.
    std::array<HIDP_VALUE_CAPS,27> slotCaps{};
    std::array<HIDP_DATA,33> wideReport{};
    std::copy_n(data,6,wideReport.begin());
    for(USHORT i=0;i<27;++i){
        auto& cap=slotCaps[i];auto& value=wideReport[6u+i];
        cap.UsagePage=(i%3==0)?RawDigitizerPage:USAGE(1);
        cap.LinkCollection=USHORT(2+i/3);
        cap.NotRange.DataIndex=USHORT(10+i);
        cap.NotRange.Usage=(i%3==0)?RawContactIdUsage:((i%3==1)?RawXUsage:RawYUsage);
        value.DataIndex=cap.NotRange.DataIndex;value.RawValue=0;
    }
    Check(map.AddCaps(slotCaps.data(),slotCaps.size())&&map.Decode(0x100B5,wideReport.data(),wideReport.size(),out)
        &&out.contactCount==10&&out.declaredContactCount&&*out.declaredContactCount==1&&out.contacts[0].tip
        &&!(out.contacts[9].fields&RawHidTip),"ten slots do not discard the single active contact");
    const uint8_t packed[]{0x35,0xf2,0xaa};
    uint32_t intended{};
    Check(RawTopFirstArrayValue(packed,sizeof(packed),12,intended)&&intended==0x235,"packed HID extracts intended first coordinate without second coordinate bits");
    Check(!RawTopFirstArrayValue(packed,1,12,intended)&&!RawTopFirstArrayValue(packed,3,33,intended),"coordinate reads reject truncated and oversized usage arrays");
    RawTopAxes axes;
    Check(axes.Add(3,1,false,0,1000)&&axes.Add(3,1,true,0,2000)&&axes.Add(3,2,false,10,500)&&axes.Add(3,2,true,0,600),"per-contact axes recorded");
    auto* first=axes.Find(3,1);auto* second=axes.Find(3,2);
    Check(first&&second&&first->x.Contains(1000)&&!second->x.Contains(1000)&&!axes.Find(4,1),"axis lookup stays within exact report and contact");
    Check(axes.Add(3,2,false,10,550)&&!axes.Find(3,2)&&axes.Find(3,1)&&axes.Any(),"conflicting secondary axes do not reject valid contact");
    {
        HIDP_VALUE_CAPS v[16]{};
        HIDP_BUTTON_CAPS b[10]{};
        RawTopAxes verifiedAxes;
        constexpr USHORT orderedLinks[]{5,3,1,2,4}; // descriptor order is not numeric link order
        v[0].ReportID=1;v[0].UsagePage=RawDigitizerPage;v[0].NotRange.Usage=RawContactCountUsage;
        v[0].BitSize=8;v[0].ReportCount=1;
        for(unsigned slot=0;slot<5;++slot){
            const USHORT base=USHORT(2+slot*8),link=orderedLinks[slot];
            const unsigned dst=4-slot; // enumeration deliberately shuffled
            b[dst*2].ReportID=1;b[dst*2].UsagePage=RawDigitizerPage;b[dst*2].LinkCollection=link;
            b[dst*2].NotRange.Usage=RawTipSwitchUsage;b[dst*2].NotRange.DataIndex=base;
            b[dst*2+1]=b[dst*2];b[dst*2+1].NotRange.Usage=RawConfidenceUsage;b[dst*2+1].NotRange.DataIndex=USHORT(base+1);
            auto& id=v[1+dst*3];
            id.ReportID=1;id.UsagePage=RawDigitizerPage;id.LinkCollection=link;id.NotRange.Usage=RawContactIdUsage;
            id.NotRange.DataIndex=USHORT(base+2);id.BitSize=16;id.ReportCount=1;
            auto& x=v[2+dst*3];x=id;x.UsagePage=1;x.NotRange.Usage=RawXUsage;x.NotRange.DataIndex=USHORT(base+3);
            x.IsAbsolute=TRUE;x.BitSize=32;x.ReportCount=2;x.LogicalMax=27388;
            auto& y=v[3+dst*3];y=x;y.NotRange.Usage=RawYUsage;y.NotRange.DataIndex=USHORT(base+5);y.LogicalMax=18258;
            verifiedAxes.Add(1,link,false,0,27388,2,32);verifiedAxes.Add(1,link,true,0,18258,2,32);
        }
        const auto p=FindRawTopParallelPrefix(169,42,verifiedAxes,v,16,b,10);
        Check(p&&p.first==5&&p.Matches(1,169),"verified Surface layout selects descriptor slot one despite enumeration/link ordering");
        Check(!FindRawTopParallelPrefix(169,41,verifiedAxes,v,16,b,10)&&!FindRawTopParallelPrefix(30,42,verifiedAxes,v,16,b,10),
            "non-matching layouts cannot opt in");
        Check(RawTopParallelAction(p,1,169,true,1,true,true,true,true)==RawTopPrefixAction::Sample,
            "verified first-slot contact is accepted without considering stale downstream slots");
        Check(RawTopParallelAction(p,1,169,true,1,true,false,true,true)==RawTopPrefixAction::End&&
            RawTopParallelAction(p,1,169,true,1,true,true,false,true)==RawTopPrefixAction::End,
            "inactive or low-confidence first slot cannot activate using later slots");
        Check(RawTopParallelAction(p,1,169,true,2,true,true,true,true)==RawTopPrefixAction::End&&
            RawTopParallelAction(p,1,169,true,0,true,true,true,true)==RawTopPrefixAction::End,
            "multi-contact and release cancel rather than activating");
        Check(RawTopParallelAction(p,1,169,true,1,true,true,true,false)==RawTopPrefixAction::Inert&&
            RawTopParallelAction(p,1,169,false,1,true,true,true,true)==RawTopPrefixAction::Inert&&
            RawTopParallelAction(p,2,169,true,1,true,true,true,true)==RawTopPrefixAction::Unavailable,
            "partial or other report ID does not infer a contact");
        b[0].NotRange.DataIndex=2;
        Check(!FindRawTopParallelPrefix(169,42,verifiedAxes,v,16,b,10),"duplicated descriptor slot fails closed");
    }
    std::printf("RawHidDataIndexMap failures=%d\n",failures);return failures?1:0;
}
