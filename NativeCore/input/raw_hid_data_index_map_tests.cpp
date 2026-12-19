#include "raw_hid_data_index_map.h"
#include "raw_top_axes.h"
#include "passive_touch_orientation.h"
#include "raw_top_parallel_prefix.h"
#include "raw_top_source_gate.h"
#include <iostream>
#include <string_view>
#include <cstdio>
using namespace touchtoys::input;
static int failures=0;static void Check(bool b,const char*n){if(!b){std::printf("FAIL: %s\n",n);++failures;}}
struct SurfacePrefixFixture {
    HIDP_VALUE_CAPS values[16]{};
    HIDP_BUTTON_CAPS buttons[10]{};
    RawTopAxes axes;
    explicit SurfacePrefixFixture(UCHAR report,bool shuffled) {
        constexpr USHORT order[]{5,3,1,2,4};
        auto& count=values[0];
        count.ReportID=report;count.UsagePage=RawDigitizerPage;count.NotRange.Usage=RawContactCountUsage;
        count.BitSize=8;count.ReportCount=1;
        for(unsigned slot=0;slot<5;++slot){
            const USHORT base=USHORT(2+slot*8),link=shuffled?order[slot]:USHORT(slot+1);
            const unsigned dst=shuffled?4-slot:slot;
            auto& tip=buttons[dst*2];tip.ReportID=report;tip.UsagePage=RawDigitizerPage;tip.LinkCollection=link;
            tip.NotRange.Usage=RawTipSwitchUsage;tip.NotRange.DataIndex=base;
            auto& confidence=buttons[dst*2+1];confidence=tip;
            confidence.NotRange.Usage=RawConfidenceUsage;confidence.NotRange.DataIndex=USHORT(base+1);
            auto& id=values[1+dst*3];id.ReportID=report;id.UsagePage=RawDigitizerPage;id.LinkCollection=link;
            id.NotRange.Usage=RawContactIdUsage;id.NotRange.DataIndex=USHORT(base+2);id.BitSize=16;id.ReportCount=1;
            auto& x=values[2+dst*3];x=id;x.UsagePage=1;x.NotRange.Usage=RawXUsage;x.NotRange.DataIndex=USHORT(base+3);
            x.IsAbsolute=TRUE;x.BitSize=32;x.ReportCount=2;x.LogicalMax=27388;
            auto& y=values[3+dst*3];y=x;y.NotRange.Usage=RawYUsage;y.NotRange.DataIndex=USHORT(base+5);y.LogicalMax=18258;
            axes.Add(report,link,false,0,27388,2,32);axes.Add(report,link,true,0,18258,2,32);
        }
    }
    RawTopParallelPrefix Find(unsigned report,unsigned bytes,unsigned indices) const {
        return FindRawTopParallelPrefix(static_cast<uint8_t>(report),bytes,indices,axes,values,16,buttons,10);
    }
};
struct PortablePrefixFixture {
    HIDP_VALUE_CAPS values[11]{};
    HIDP_BUTTON_CAPS buttons[3]{};
    RawTopAxes axes;
    explicit PortablePrefixFixture(UCHAR report) {
        values[0].ReportID=report;values[0].UsagePage=RawDigitizerPage;
        values[0].NotRange.Usage=RawContactCountUsage;values[0].NotRange.DataIndex=21;
        values[0].BitSize=4;values[0].ReportCount=1;
        values[10]=values[0];values[10].ReportID=3;
        values[10].NotRange.DataIndex=22; // an unrelated report does not steal the topology.
        constexpr USHORT links[]{20,9,6},bases[]{4,10,16};
        for(unsigned slot=0;slot<3;++slot){
            const USHORT link=links[slot],base=bases[slot];
            auto& tip=buttons[slot];tip.ReportID=report;tip.UsagePage=RawDigitizerPage;tip.LinkCollection=link;
            tip.NotRange.DataIndex=base;tip.NotRange.Usage=RawTipSwitchUsage;
            auto& id=values[1+slot*3];id.ReportID=report;id.UsagePage=RawDigitizerPage;id.LinkCollection=link;
            id.NotRange.DataIndex=USHORT(base+1);id.NotRange.Usage=RawContactIdUsage;id.BitSize=11;id.ReportCount=1;
            auto& x=values[2+slot*3];x=id;x.UsagePage=1;x.NotRange.DataIndex=USHORT(base+2);x.NotRange.Usage=RawXUsage;
            x.IsAbsolute=TRUE;x.LogicalMin=32;x.LogicalMax=3021;x.BitSize=12;
            auto& y=values[3+slot*3];y=x;y.NotRange.DataIndex=USHORT(base+3);y.NotRange.Usage=RawYUsage;y.LogicalMin=7;y.LogicalMax=2500;
            axes.Add(report,link,false,32,3021,1,12);axes.Add(report,link,true,7,2500,1,12);
        }
    }
    RawTopParallelPrefix Find(unsigned report=4,unsigned bytes=15,unsigned indices=23) const {
        return FindRawTopParallelPrefix(static_cast<uint8_t>(report),bytes,indices,axes,values,11,buttons,3);
    }
};
static int ReplayPrefixes(){
    const SurfacePrefixFixture fixture(0,false);
    const auto profile=fixture.Find(0,169,42);
    if(!profile)return 2;
    struct Sample{int fields{};unsigned id{},x{},y{},tip{},confidence{};};
    unsigned rows=0,legacy=0,complete=0,multi=0,lifts=0;
    unsigned report,bytes,declared;
    std::array<Sample,5> slots{};
    while(std::cin>>report>>bytes>>declared){
        ++rows;
        for(auto& q:slots)if(!(std::cin>>q.fields>>q.id>>q.x>>q.y>>q.tip>>q.confidence))return 3;
        const auto valid=[&](unsigned i){
            const auto& q=slots[profile.links[i]-1];
            const auto a=fixture.axes.Find(profile.report,profile.links[i]);
            return q.fields&&profile.ValidId(q.id)&&a&&(!q.tip||(q.confidence&&a->x.Contains(q.x)&&a->y.Contains(q.y)));
        };
        const auto first=slots[profile.links[0]-1];
        if(RawTopParallelAction(profile,static_cast<uint8_t>(report),bytes,true,declared,true,first.tip!=0,first.confidence!=0,valid(0))==RawTopPrefixAction::Sample)++legacy;
        if(!IsCompletePassivePrefix(profile,static_cast<uint8_t>(report),bytes,declared,5))return 4;
        for(unsigned i=0;i<declared;++i){
            if(!valid(i))return 5;
            const auto& q=slots[profile.links[i]-1];
            for(unsigned j=0;j<i;++j)if(q.id==slots[profile.links[j]-1].id)return 6;
            if(!q.tip)++lifts;
        }
        if(declared>1)++multi;
        ++complete;
    }
    std::printf("decoded_report_rows=%u proven_legacy_samples=%u proven_complete_frames=%u multi_frames=%u explicit_lifts=%u\n",
        rows,legacy,complete,multi,lifts);
    // Capture row 340 has an explicit lift in slot 1 and a stale still-tipped
    // duplicate in slot 2. The old verified prefix also returns End, not Sample.
    return rows==340&&legacy==322&&complete==340&&multi==10&&lifts==9?0:1;
}
int main(int argc,char** argv){
    if(argc==2&&std::string_view(argv[1])=="--replay-prefixes")return ReplayPrefixes();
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
    {
        RawTopAxis xAxis,yAxis;xAxis.Add(10,1010,1,16);yAxis.Add(20,520,1,16);
        int x{},y{};
        const auto map=[&](unsigned r,uint32_t sx,uint32_t sy,int ex,int ey){
            return MapPassiveTouchToDesktop(xAxis,yAxis,sx,sy,-200,30,301,701,r,x,y)&&x==ex&&y==ey;
        };
        Check(map(0,10,20,-200,30)&&map(0,1010,520,100,730),"default orientation preserves endpoints");
        Check(map(1,10,20,100,30)&&map(1,1010,520,-200,730),"DMDO 90 swaps sensor axes before scaling");
        Check(map(2,10,20,100,730)&&map(2,1010,520,-200,30),"DMDO 180 reverses both axes");
        Check(map(3,10,20,-200,730)&&map(3,1010,520,100,30),"DMDO 270 mirrors the inverse portrait");
        Check(map(1,260,270,-50,205)&&map(3,260,270,-50,555),"portrait maps mixed fractional coordinates and desktop origin");
        Check(!MapPassiveTouchToDesktop(xAxis,yAxis,9,270,-200,30,301,701,1,x,y)&&
              !MapPassiveTouchToDesktop(xAxis,yAxis,260,270,-200,30,301,701,4,x,y)&&
              !MapPassiveTouchToDesktop(xAxis,yAxis,260,270,-200,30,1,701,1,x,y),"bad axes, rotation and geometry fail closed");
    }
    {
        const PassiveTouchRect primary{0,0,1920,1080},left{-1280,0,0,1024},above{100,-800,1600,0};
        Check(IsUsableTouchRegion(left,left)&&IsUsableTouchRegion(above,above),"allow touch display left or above origin");
        Check(!IsUsableTouchRegion(primary,left)&&!IsUsableTouchRegion({-100,0,100,900},left),
              "reject projection onto another monitor or spanning both");
        Check(IsUsableTouchRegion({-1200,60,-50,940},left)&&!IsUsableTouchRegion({-50,80,-49,940},left),
              "accept mapped subregion, reject degenerate rectangle");
        Check(CanUseSoleIntegratedTouchMapping(1,1,true,false)&&!CanUseSoleIntegratedTouchMapping(2,1,true,false)&&
              !CanUseSoleIntegratedTouchMapping(1,0,true,false)&&!CanUseSoleIntegratedTouchMapping(1,1,true,true)&&
              !CanUseSoleIntegratedTouchMapping(1,1,false,false),"fallback never guesses among multiple or external pointers");
        RawTopAxis xAxis,yAxis;xAxis.Add(0,32767,1,16);yAxis.Add(0,32767,1,16);int x{},y{};
        Check(MapPassiveTouchToDesktop(xAxis,yAxis,32767,0,left.left,left.top,1280,1024,1,x,y)&&x==-1&&y==1023,
              "rotated touch monitor left of origin uses its own geometry");
        Check(MapPassiveTouchToDesktop(xAxis,yAxis,32767,32767,above.left,above.top,1500,800,0,x,y)&&x==1599&&y==-1,
              "non-touch primary position must not leak into upper display transform");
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
        SurfacePrefixFixture f(1,true);
        const auto p=f.Find(1,169,42);
        Check(p&&p.size==5&&p.links[0]==5&&p.links[1]==3&&p.Matches(1,169),
            "Surface layout selects descriptor slot one despite enumeration/link ordering");
        Check(!f.Find(1,38,42)&&!f.Find(1,169,39)&&!f.Find(2,169,42)&&!f.Find(1,4097,42),
            "truncated report, out-of-range data index, unknown report ID and oversize report fail closed");
        Check(RawTopParallelAction(p,1,169,true,1,true,true,true,true)==RawTopPrefixAction::Sample,
            "verified first-slot contact accepted without considering stale downstream slots");
        Check(RawTopParallelAction(p,1,169,true,1,true,false,true,true)==RawTopPrefixAction::End&&
              RawTopParallelAction(p,1,169,true,1,true,true,false,true)==RawTopPrefixAction::End,
            "inactive or low-confidence first slot cannot activate using later slots");
        Check(RawTopParallelAction(p,1,169,true,2,true,true,true,true)==RawTopPrefixAction::End&&
              RawTopParallelAction(p,1,169,true,0,true,true,true,true)==RawTopPrefixAction::End,
            "multi-contact and release cancel top edge rather than activating");
        Check(RawTopParallelAction(p,1,169,true,1,true,true,true,false)==RawTopPrefixAction::Inert&&
              RawTopParallelAction(p,1,169,false,1,true,true,true,true)==RawTopPrefixAction::Inert&&
              RawTopParallelAction(p,2,169,true,1,true,true,true,true)==RawTopPrefixAction::Unavailable,
            "partial or other report ID does not infer a contact");
        Check(IsCompletePassivePrefix(p,1,169,5,5)&&!IsCompletePassivePrefix(p,1,169,5,4)&&
              !IsCompletePassivePrefix(p,1,169,0,5)&&!IsCompletePassivePrefix(p,1,169,6,5),
              "passive frames honor physical slot count and caller contact limit; zero may be hybrid");
        f.buttons[0].NotRange.DataIndex=2;
        Check(!f.Find(1,169,42),"duplicated descriptor field fails closed");
    }
    {
        PortablePrefixFixture f(4);
        const auto p=f.Find();
        Check(p&&p.Matches(4,15)&&!p.Matches(4,16)&&p.size==3&&p.links[0]==20&&p.links[1]==9&&p.links[2]==6&&
            !p.confidence&&p.ValidId(2047)&&!p.ValidId(2048),
            "different lengths, bounds, field widths, report IDs and slot count are derived, with optional confidence");
        Check(RawTopParallelAction(p,4,15,true,1,true,true,false,true)==RawTopPrefixAction::Sample,
            "unadvertised confidence is not required");
        Check(IsCompletePassivePrefix(p,4,15,2,5)&&!IsCompletePassivePrefix(p,4,15,4,5),
            "counts spanning additional hybrid reports are not treated as partial complete frames");
        Check(!f.Find(4,14,23)&&!f.Find(3)&&!f.Find(4,15,20),"wrong report, missing root count and out-of-range metadata are rejected");
        auto malformed=f;malformed.values[5].ReportCount=3;
        Check(!malformed.Find(),"coordinate cap inconsistent with validated axes is rejected");
        malformed=f;malformed.values[4].NotRange.DataIndex=7;
        Check(!malformed.Find(),"overlapping contact groups are rejected");
        malformed=f;malformed.values[4].BitSize=16;
        Check(!malformed.Find(),"inhomogeneous repeated fields are rejected");
        malformed=f;malformed.values[10]=malformed.values[0];malformed.values[10].NotRange.DataIndex=22;
        Check(!malformed.Find(),"ambiguous top-level Count is rejected");
        malformed=f;malformed.buttons[2].IsAlias=TRUE;
        Check(!malformed.Find(),"aliased finger button is not an independent slot");
        malformed=f;malformed.buttons[2].LinkCollection=0;
        Check(!malformed.Find(),"root button cannot complete a finger collection");
    }
    std::printf("RawHidDataIndexMap failures=%d\n",failures);return failures?1:0;
}
