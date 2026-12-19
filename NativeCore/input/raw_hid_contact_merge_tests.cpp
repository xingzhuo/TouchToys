#include "raw_hid_contact_merge.h"
#include <cstdio>
using namespace touchtoys::input;
static int failures=0;
static void Check(bool ok,const char* name){if(!ok){std::printf("FAIL: %s\n",name);++failures;}}
int main(){
    RawHidContactMerge m;
    RawHidContactPatch p{};p.device=0x100B5;p.linkCollection=1;p.contactId=367;p.fields=RawHidTip|RawHidConfidence|RawHidX|RawHidY;p.tip=true;p.confidence=true;p.x=1222;p.y=803;
    Check(m.Apply(p),"initial full contact patch");
    auto s=m.Find(p.device,1,367);Check(s&&s->Active()&&s->x==1222&&s->y==803,"initial contact becomes active");
    RawHidContactPatch move{};move.device=p.device;move.linkCollection=1;move.contactId=367;move.fields=RawHidX|RawHidY;move.x=1300;move.y=900;
    Check(m.Apply(move),"coordinate-only partial patch");s=m.Find(p.device,1,367);Check(s&&s->Active()&&s->tip&&s->confidence&&s->x==1300&&s->y==900,"omitted tip/confidence preserve prior state");
    RawHidContactPatch other{};other.device=p.device;other.linkCollection=2;other.contactId=367;other.fields=RawHidTip|RawHidX|RawHidY;other.tip=true;other.x=5;other.y=6;
    Check(m.Apply(other)&&m.Size()==2,"same ContactID in another link collection is distinct");
    RawHidContactPatch secondDevice=other;secondDevice.device=0x2222;
    Check(m.Apply(secondDevice)&&m.Size()==3,"same ContactID and link on another device is distinct");
    RawHidContactPatch noTip{};noTip.device=p.device;noTip.linkCollection=3;noTip.contactId=12;noTip.fields=RawHidX|RawHidY;noTip.x=1;noTip.y=2;
    Check(m.Apply(noTip),"coordinate fields can arrive before Tip");s=m.Find(p.device,3,12);Check(s&&!s->Active()&&!s->tipKnown,"unknown Tip never inferred as active");
    RawHidContactPatch tipUp{};tipUp.device=p.device;tipUp.linkCollection=1;tipUp.contactId=367;tipUp.fields=RawHidTip;tipUp.tip=false;
    Check(m.Apply(tipUp),"explicit Tip release patch");s=m.Find(p.device,1,367);Check(s&&!s->Active()&&s->tipKnown&&!s->tip,"explicit Tip false releases contact");
    RawHidContactPatch confidenceDown{};confidenceDown.device=p.device;confidenceDown.linkCollection=2;confidenceDown.contactId=367;confidenceDown.fields=RawHidConfidence;confidenceDown.confidence=false;
    Check(m.Apply(confidenceDown),"confidence update");s=m.Find(p.device,2,367);Check(s&&!s->Active()&&s->tip,"low confidence suppresses active classification");
    RawHidContactPatch bad=move;bad.fields=0;Check(!m.Apply(bad),"empty field patch rejected");bad.fields=0x80;Check(!m.Apply(bad),"unknown field bits rejected");
    m.RemoveDevice(p.device);Check(m.Size()==1&&m.Find(0x2222,2,367),"device removal clears only that device");
    m.Clear();Check(m.Size()==0,"clear releases all cached states");
    std::printf("RawHidContactMerge failures=%d\n",failures);return failures?1:0;
}
