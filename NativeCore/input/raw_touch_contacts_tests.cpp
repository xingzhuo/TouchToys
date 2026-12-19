#include "raw_touch_contacts.h"
#include <cstdio>
#include <vector>
using namespace touchtoys::input;
static int failures=0;
static void Check(bool ok,const char* name){if(!ok){std::printf("FAIL: %s\n",name);++failures;}}
static RawTouchFrame One(uint32_t id,uint32_t x,uint32_t y){RawTouchFrame f{};f.contactCount=1;f.contacts[0]={id,x,y,true,false,true};return f;}
int main(){
    RawTouchContacts tracker;std::vector<RawTouchEvent> events;
    auto feed=[&](const RawTouchFrame& f){events.clear();return tracker.Apply(f,[&](RawTouchEvent e){events.push_back(e);});};
    Check(feed(One(10,100,200))&&events.size()==1&&events[0].phase==RawTouchPhase::Down,"first contact DOWN");
    Check(feed(One(10,100,200))&&events.empty(),"unchanged sample emits nothing");
    Check(feed(One(10,110,220))&&events.size()==1&&events[0].phase==RawTouchPhase::Move,"coordinate change MOVE");
    RawTouchFrame two{};two.contactCount=2;two.contacts[0]={10,110,220,true,false,true};two.contacts[1]={11,900,800,true,false,true};
    Check(feed(two)&&events.size()==1&&events[0].phase==RawTouchPhase::Down&&events[0].id==11,"second contact DOWN");
    RawTouchFrame reordered{};reordered.contactCount=2;reordered.contacts[0]=two.contacts[1];reordered.contacts[1]=two.contacts[0];
    Check(feed(reordered)&&events.empty(),"slot reorder preserves contact identity");
    Check(feed(One(11,900,800))&&events.size()==1&&events[0].phase==RawTouchPhase::Up&&events[0].id==10,"missing contact UP");
    RawTouchFrame none{};Check(feed(none)&&events.size()==1&&events[0].phase==RawTouchPhase::Up&&tracker.Count()==0,"empty frame releases all");
    Check(feed(One(20,1,2)),"new generation contact accepted");
    RawTouchFrame duplicate{};duplicate.contactCount=2;duplicate.contacts[0]={21,1,2,true,false,true};duplicate.contacts[1]={21,3,4,true,false,true};
    Check(!feed(duplicate)&&tracker.Count()==0&&events.size()==1&&events[0].phase==RawTouchPhase::Cancel,"duplicate IDs fail closed and cancel active");
    RawTouchFrame palm{};palm.contactCount=0;palm.contacts[0]={30,5,6,true,true,false};
    Check(feed(palm)&&tracker.Count()==0,"low-confidence palm ignored");
    RawTouchFrame tooMany{};tooMany.contactCount=6;
    Check(!feed(tooMany)&&tracker.Count()==0,"contact count over descriptor capacity rejected");
    Check(feed(One(40,4,5)),"device loss setup");events.clear();tracker.DeviceLost([&](RawTouchEvent e){events.push_back(e);});
    Check(tracker.Count()==0&&events.size()==1&&events[0].phase==RawTouchPhase::Cancel,"device removal cancels active contact");
    RawTouchFrame five{};five.contactCount=5;for(uint32_t i=0;i<5;++i)five.contacts[i]={100+i,i*100,i*200,true,false,true};
    Check(feed(five)&&tracker.Count()==5&&events.size()==5,"five simultaneous contacts");
    std::printf("RawTouchContacts failures=%d\n",failures);return failures?1:0;
}
