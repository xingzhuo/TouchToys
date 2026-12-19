#include "edge_window.h"
#include "edge_geometry.h"
#include "edge_route.h"
#include "bottom_gesture.h"
#include "overview_dispatch.h"
#include "indicator_bindings.h"
#include "indicator_visual.h"
#include "indicator_commands.h"
#include "center_reveal.h"
#include "app_identity.h"
#include "multi_touch.h"
#include "shape_gesture.h"
#include "multi_session.h"
#include "relay_session.h"
#include "relay_thread.h"
#include "held_input.h"
#include "action_worker.h"
#include "cursor_position.h"
#include "ball_gesture.h"
#include "ark_state.h"
#include "touchpad_state.h"
#include "pad_router.h"
#include "mouse_stick.h"
#include "dial_state.h"
#include "gamepad_state.h"
#include "xbox_poller.h"
#include "wheel_gamepad.h"
#include "../ui/raster_icon.h"
#include "ball_motion.h"
#include "two_contact_drag.h"
#include "tablet_hid.h"
#include "tablet_volume_signals.h"
#include <vector>
#include <cstdio>
#include <cstring>
using namespace touchtoys::input;
int main(int argc,char** argv) {
    EdgeTracker t; std::vector<GesturePacket> events;
    auto emit=[&](GesturePacket p){events.push_back(p);};
    int failures=0;
    auto check=[&](bool ok,const char* name){if(!ok){++failures;std::fprintf(stderr,"FAIL %s\n",name);}};
    {
        DesktopReleaseEvidence release;
        check(release.Confirmed(),"desktop never failed");
        release.Record(false);release.Record(true);
        check(!release.Confirmed(),"desktop release failure sticky");
        POINT cursor{2,2};int writes=0;bool safe=true;
        auto allowed=[&]{return safe;};
        auto read=[&]()->std::optional<POINT>{return cursor;};
        auto inside=[](POINT p){return p.x<10;};
        auto target=[](POINT)->std::optional<POINT>{return POINT{20,20};};
        auto write=[&](POINT p){++writes;cursor=p;return true;};
        check(RelocatePadCursor(allowed,read,inside,target,write)&&cursor.x==20&&writes==1,"verified cursor relocation");
        check(RelocatePadCursor(allowed,read,inside,target,write)&&writes==1,"outside no write");
        cursor={2,2};safe=false;
        check(!RelocatePadCursor(allowed,read,inside,target,write)&&writes==1,"unsafe cursor refusal");
        safe=true;
        check(!RelocatePadCursor(allowed,read,inside,[](POINT)->std::optional<POINT>{return POINT{3,3};},write)&&writes==1,"inside target refused");
        int reads=0;
        check(RelocatePadCursor(allowed,[&]()->std::optional<POINT>{return ++reads==1?POINT{2,2}:POINT{30,30};},inside,target,write)&&writes==1,"external movement preserved");
        check(!RelocatePadCursor(allowed,read,inside,target,[](POINT){return true;}),"cursor mismatched readback");
        check(!RelocatePadCursor(allowed,read,inside,target,[](POINT){return false;}),"cursor rejected setter");
        if(argc==2&&std::strcmp(argv[1],"--desktop-cursor")==0){
            if(!failures)std::puts("PASS: 9 desktop release/cursor policy checks (recording only)");
            return failures?1:0;
        }
    }
    {
        int value=2,writes=0;bool permitted=true;
        auto allowed=[&]{return permitted;};
        auto read=[&]()->std::optional<int>{return value;};
        auto write=[&](int v){++writes;value=v;return true;};
        check(RestoreLanguageValue(1,allowed,read,write)&&value==1&&writes==1,"language verified restoration");
        check(RestoreLanguageValue(1,allowed,read,write)&&writes==1,"language unchanged no write");
        permitted=false;value=2;
        check(!RestoreLanguageValue(1,allowed,read,write)&&writes==1,"language unsafe target no write");
        permitted=true;
        check(!RestoreLanguageValue(1,allowed,[]()->std::optional<int>{return {};},write)&&writes==1,"language unreadable no write");
        check(!RestoreLanguageValue(1,allowed,read,[](int){return false;}),"language rejected setter");
        check(!RestoreLanguageValue(1,allowed,read,[](int){return true;}),"language mismatched readback");
        check(!RestoreLanguageValue(1,allowed,[&]()->std::optional<int>{permitted=false;return value;},write)&&writes==1,"language target invalidated before write");
        permitted=true;
        check(!RestoreLanguageValue(1,allowed,read,[&](int){permitted=false;return true;}),"language target invalidated after write");
        LanguageRestoreAttempt attempt;
        auto noRestore=[&]{++writes;return false;};
        attempt.Accepted(0x201,true);attempt.Accepted(VK_CONTROL,false);
        check(attempt.Finish(noRestore)&&writes==1&&!attempt.Attempted(),"mouse/up only does not restore");
        attempt.Accepted(VK_CONTROL,true);
        check(!attempt.Finish(noRestore)&&writes==2&&attempt.Attempted(),"accepted keyboard down requires result");
        check(attempt.Finish([]{return true;}),"accepted keyboard verified result");
        LanguageRestoreAttempt releaseFault;releaseFault.ReleaseFault();
        check(!releaseFault.Finish(noRestore)&&writes==2,"capture release fault remains without any accepted input");
        if(argc==2&&std::strcmp(argv[1],"--language-restore")==0){
            if(!failures)std::puts("PASS: 12 native language restore policy checks (recording only)");
            return failures?1:0;
        }
    }
    {
        {
            using Mode=TabletVolumeMode;
            TabletBlockMailbox mailbox;
            check(!mailbox.Read(0),"tablet no implicit reader proof");
            check(mailbox.Publish({false,false,100})&&!mailbox.Read(99)&&mailbox.Read(850)&&!mailbox.Read(851),"tablet reader sample age fail closed");
            check(!mailbox.Publish({false,false,200}),"tablet identical heartbeat does not post update");
            check(mailbox.Publish({true,true,250})&&mailbox.Read(250)->block&&mailbox.Read(250)->known,"tablet new block request visible");
            mailbox.Clear();check(!mailbox.Read(250),"tablet disconnect clears block request");
            TabletButtonConfig prepared,current;
            prepared.mode=current.mode=Mode::Power;
            prepared.path=current.path=L"reader";prepared.volumeDevice=current.volumeDevice=L"consumer";
            check(PrivilegedTabletVolume(Mode::Power)&&PrivilegedTabletVolume(Mode::Block)&&!PrivilegedTabletVolume(Mode::None)&&!PrivilegedTabletVolume(Mode::Restore),"tablet explicit privilege classification");
            check(SameTabletVolumeTarget(prepared,current),"tablet exact approved target");
            current.path=L"other";check(!SameTabletVolumeTarget(prepared,current),"tablet reader substitution rejected");
            current.path=prepared.path;current.volumeDevice=L"other";check(!SameTabletVolumeTarget(prepared,current),"tablet volume substitution rejected");
            current.volumeDevice=prepared.volumeDevice;current.mode=Mode::Block;check(!SameTabletVolumeTarget(prepared,current),"tablet mode substitution rejected");
            current=prepared;current.path.clear();check(!SameTabletVolumeTarget(current,current),"tablet implicit reader selection not privileged");
            TabletVolumePolicy none(Mode::None),block(Mode::Block),power(Mode::Power),restore(Mode::Restore);
            check(!none.Update(0,0,true,true,true).block&&!none.Update(1,1,true,true,true).block,"tablet None never blocks");
            check(!block.Update(0,0,true,false,true).block&&!block.Update(1,1,true,true,true).block,"tablet block needs observed neutral");
            check(block.Update(0,2,true,true,true).block&&block.Update(2,3,true,true,true).block,"tablet Block always while armed");
            check(!block.Update(2,4,false,true,true).block&&!block.Update(2,5,true,true,true).block&&block.Update(0,6,true,true,true).block,"tablet Block re-arms only after safe neutral");
            check(!power.Update(0,10,true,true,true).block&&!power.Update(2,20,true,true,true).block,"tablet Power leaves volume alone");
            check(power.Update(3,30,true,true,true).block&&power.Update(2,40,true,true,true).block,"tablet Power stays blocked through chord release");
            check(!power.Update(0,50,true,true,true).block,"tablet Power restores after full release");
            check(power.Update(1,60,true,true,true).block&&!power.Update(1,10060,true,true,true).block&&!power.Update(3,10061,true,true,true).block,"tablet Power ten-second fail-safe");
            check(!power.Update(0,10062,true,true,true).block&&power.Update(1,10063,true,true,true).block,"tablet Power next sequence re-arms");
            check(!power.Update(1,10064,true,true,false).block&&!power.Update(1,10065,true,true,true).block,"tablet dead lease cannot re-arm with key held");
            check(!power.Update(0,10066,true,true,true).block&&power.Update(1,10067,true,true,true).block,"tablet lease re-arm after neutral");
            check(restore.Update(0,1,true,true,false).sample&&restore.Update(2,2,true,true,false).freeze,"tablet Restore freezes on first volume down");
            check(!restore.Update(6,3,true,true,false).sample&&!restore.Update(4,4,true,true,false).restore&&restore.Update(0,5,true,true,false).restore,"tablet Restore waits until both volume buttons release");
            check(restore.Update(0,6,true,true,false).sample&&restore.Update(2,7,true,true,false).freeze&&restore.Update(2,8,false,true,false).discard,"tablet Restore discards on unsafe desktop");
            TabletAudioSequence audio;
            audio.Sample(TabletAudioSnapshot{L"speaker",.4f,true,100});
            audio.Freeze(200);
            check(audio.Frozen(),"tablet audio fresh baseline frozen");
            auto saved=audio.Release();
            check(saved&&saved->level==.4f&&saved->muted&&!audio.Release(),"tablet audio restore at most once");
            audio.Sample(TabletAudioSnapshot{L"speaker",.4f,false,100});audio.Freeze(351);
            check(!audio.Frozen(),"tablet audio stale baseline rejected");
            audio.Sample(TabletAudioSnapshot{L"speaker",.4f,false,500});audio.Freeze(501);audio.Discard();
            check(!audio.Release(),"tablet audio lock or disconnect discards frozen state");
            check(saved&&MayRestoreTabletAudio(*saved,{L"speaker",.5f,false,300},true)&&!MayRestoreTabletAudio(*saved,{L"headset",.5f,false,300},true)&&!MayRestoreTabletAudio(*saved,{L"speaker",.5f,false,300},false),"tablet restore only same endpoint and safe desktop");
            audio.Sample(TabletAudioSnapshot{L"speaker",2.0f,false,500});audio.Freeze(501);check(!audio.Frozen(),"tablet invalid audio sample rejected");
            TabletVolumeSignals signals;
            check(signals.Open()&&signals.Token().size()==32,"tablet unique helper event namespace");
            auto stop=OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(signals.Token(),L"stop").c_str());
            auto pause=OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(signals.Token(),L"pause").c_str());
            auto pulse=OpenEventW(SYNCHRONIZE,FALSE,TabletVolumeSignals::Name(signals.Token(),L"pulse").c_str());
            check(stop&&pause&&pulse&&WaitForSingleObject(stop,0)==WAIT_TIMEOUT&&WaitForSingleObject(pause,0)==WAIT_TIMEOUT,"tablet helper starts unblocked");
            if(stop&&pause&&pulse){
                check(signals.Update(true,true)&&WaitForSingleObject(pause,0)==WAIT_OBJECT_0&&WaitForSingleObject(pulse,0)==WAIT_OBJECT_0&&WaitForSingleObject(pulse,0)==WAIT_TIMEOUT,"tablet helper pause and auto-reset heartbeat");
                check(signals.Update(false,true)&&WaitForSingleObject(pause,0)==WAIT_TIMEOUT,"tablet helper resume");
                check(signals.Update(true,true)&&!signals.Update(true,false)&&WaitForSingleObject(stop,0)==WAIT_OBJECT_0&&WaitForSingleObject(pause,0)==WAIT_TIMEOUT&&!signals.Update(true,true),"tablet helper failure unblocks and signals irreversible stop");
            }
            for(auto handle:{stop,pause,pulse})if(handle)CloseHandle(handle);
            check(TabletHelperReady(ParseTabletHelperStatus(L"Ready\r\n"),true,true)&&TabletHelperReady(ParseTabletHelperStatus(L"Blocked"),true,true)&&!TabletHelperReady(ParseTabletHelperStatus(L"Ready"),true,false)&&!TabletHelperReady(ParseTabletHelperStatus(L"RestoreFailed"),true,true)&&!TabletHelperReady(ParseTabletHelperStatus(L"unexpected"),true,true),"tablet helper status fail closed");
        }
        {
            using S=TabletVerifyState;using F=TabletVerifyFailure;
            TabletVerifier verify(0);uint64_t now=10;
            auto report=[&](unsigned mask){verify.Report(mask,true,now);};
            verify.Report(1,false,1);verify.Report(0,false,2);verify.Report(2,true,3);
            check(verify.Progress().state==S::Waiting&&verify.Progress().step==0,"verification requires complete neutral");
            report(0);
            check(verify.Progress().state==S::Waiting&&verify.Progress().warmupSeen==3,"coverage alone does not satisfy all three warmup presses");
            now+=10;report(4);now+=10;report(0);
            check(verify.Progress().state==S::Testing,"verification begins on verified neutral and all three warmup presses");
            for(unsigned step=0;step<TabletVerifyOrder.size();++step){
                auto slot=TabletVerifyOrder[step],mask=TabletVerifyMasks[slot];
                now+=100;
                if(slot<12){
                    const unsigned kind=slot%4, clicks=kind==3?1:kind+1;
                    for(unsigned i=0;i<clicks;++i){
                        report(mask);now+=kind==3?700:60;report(0);now+=80;
                    }
                }else{
                    report(slot==14?2:1);now+=70;report(mask);now+=60;report(0);now+=80;
                }
                verify.Tick(now+300);
                check(verify.Progress().step==step,"verification waits for quiet release");
                now+=550;verify.Tick(now);
                check(verify.Progress().step==step+1,"verification automatically advances expected gesture");
            }
            check(verify.Progress().state==S::Passed&&verify.Progress().step==15,"all fifteen gestures automatically verified");
            verify.Abort(F::Unsafe);check(verify.Progress().state==S::Passed,"terminal pass immutable");
            auto warm=[](TabletVerifier& v,uint64_t start){
                v.Report(1,true,start);v.Report(0,true,start+1);v.Report(2,true,start+2);v.Report(0,true,start+3);v.Report(4,true,start+4);v.Report(0,true,start+5);
            };
            TabletVerifier wrong(0);warm(wrong,1);wrong.Report(2,true,10);
            check(wrong.Progress().state==S::Failed&&wrong.Progress().failure==F::UnexpectedMask,"wrong physical button rejected");
            TabletVerifier extra(0);warm(extra,1);extra.Report(1,true,10);extra.Report(0,true,60);extra.Report(1,true,100);extra.Report(0,true,150);extra.Tick(600);
            check(extra.Progress().state==S::Failed&&extra.Progress().failure==F::UnexpectedGesture,"double click cannot satisfy single test");
            TabletVerifier held(0);held.Report(1,true,1);held.Tick(30001);
            check(held.Progress().state==S::Failed&&held.Progress().failure==F::Timeout,"held-on-connect and timeout fail");
            TabletVerifier missing(0);warm(missing,1);missing.Report(1,false,10);
            check(missing.Progress().state==S::Failed&&missing.Progress().failure==F::Disconnected,"lost report coverage invalidates verification");
            TabletVerifier cancelled(0);warm(cancelled,1);cancelled.Report(1,true,20);cancelled.Abort(F::Unsafe);cancelled.Report(0,true,40);cancelled.Tick(1000);
            check(cancelled.Progress().state==S::Cancelled&&cancelled.Progress().step==0,"cancel cannot pass later reports");
            TabletVerifier clock(100);warm(clock,101);clock.Tick(99);
            check(clock.Progress().state==S::Failed&&clock.Progress().failure==F::Clock,"backward clock invalidates test");
        }
        TabletReportMasks masks;
        check(TabletUsageMask(1,0x81)==1&&TabletUsageMask(12,0xe9)==2&&TabletUsageMask(12,0xea)==4&&TabletUsageMask(1,0xe9)==0,"tablet usage decoding");
        check(masks.Update(1,1)==1&&masks.Update(2,2)==3&&masks.Update(1,0)==2&&masks.Update(2,0)==0,"tablet report IDs merge independently");
        masks.Update(3,4);masks.Reset();check(masks.Update(1,0)==0,"tablet mask reset");
        masks.Reset();masks.Require(1);masks.Require(2);
        masks.Update(3,0);check(!masks.Ready(),"unrelated report is not neutral evidence");
        masks.Update(1,0);check(!masks.Ready(),"partial report coverage is not neutral evidence");
        check(masks.Update(2,2)==2&&masks.Ready(),"all relevant report IDs observed, held input not neutral");
        check(masks.Update(2,0)==0&&masks.Ready(),"complete neutral report mask");
        masks.Reset();check(!masks.Ready()&&masks.Required(1)&&masks.Required(2),"reconnect resets proof, retains descriptor");
        check(!SelectTabletHidPath({},L"")&&!SelectTabletHidPath({L"a",L"b"},L"")&&
            SelectTabletHidPath({L"a",L"b"},L"B")==L"b"&&!SelectTabletHidPath({L"a"},L"missing")&&
            SelectTabletHidPath({L"a"},L"")==L"a","tablet exact or unique HID selection");
        std::vector<unsigned> seen;
        auto action=[&](unsigned slot){seen.push_back(slot);};
        for(unsigned key=0;key<3;++key)for(unsigned n=1;n<=3;++n){
            TabletGestures g;seen.clear();g.Update(0,0,action);
            for(unsigned i=0;i<n;++i){g.Update(1u<<key,10+i*120,action);g.Update(0,40+i*120,action);}
            g.Flush(1000,action);
            check(seen==std::vector<unsigned>{key*4+n-1},"tablet single double triple parity");
        }
        for(unsigned key=0;key<3;++key){
            TabletGestures g;seen.clear();g.Update(0,0,action);g.Update(1u<<key,10,action);
            g.Update(0,510,action);g.Flush(2000,action);
            check(seen==std::vector<unsigned>{key*4+3},"tablet hold emits once");
            g.Reset();seen.clear();g.Update(0,0,action);g.Update(1u<<key,10,action);g.Update(0,5010,action);g.Flush(6000,action);
            check(seen.empty(),"tablet excessive hold ignored");
        }
        constexpr std::array<std::array<unsigned,3>,3> pairs{{{1,3,12},{1,5,13},{2,6,14}}};
        for(auto pair:pairs){
            TabletGestures g;seen.clear();g.Update(0,0,action);g.Update(pair[0],10,action);
            g.Update(pair[1],30,action);g.Update(pair[1],40,action);g.Update(0,100,action);g.Flush(1000,action);
            check(seen==std::vector<unsigned>{pair[2]},"tablet chord emitted once and consumes releases");
        }
        TabletGestures g;seen.clear();g.Update(0,0,action);g.Update(2,10,action);g.Update(3,20,action);
        check(seen.empty(),"tablet volume-first not power chord");
        g.Reset();g.Update(0,0,action);g.Update(3,10,action);g.Update(3,20,action);
        check(seen.empty(),"tablet simultaneous power-volume not ordered");
        g.Reset();g.Update(1,0,action);g.Update(3,10,action);g.Update(0,20,action);g.Flush(1000,action);
        check(seen.empty(),"tablet held-on-connect ignored until neutral");
        g.Update(2,1010,action);g.Update(0,1040,action);check(g.Pending(),"tablet release pending");
        g.Reset();g.Flush(2000,action);check(seen.empty(),"tablet disconnect drops pending clicks");
        g.Update(0,2000,action);g.Update(1,2010,action);g.Update(0,2040,action);g.Flush(1900,action);g.Flush(3000,action);
        check(seen.empty(),"tablet backwards clock cancels gesture");
    }
    check(t.Begin(1,Edge::Bottom,{100,200},2,100,false),"begin");
    check(!t.Begin(2,Edge::Left,{0,0},1,100,false),"exclusive");
    t.Sample({100,190},110,false,emit); check(events.empty(),"DPI threshold");
    t.Sample({100,160},120,false,emit);
    check(events.size()==2 && events[0].phase==0 && events[1].distance==20,"begin update");
    t.Sample({100,160},130,true,emit);
    check(events.size()==4 && events.back().phase==2 && events.back().velocity==1.5,"release velocity");
    check(EdgeTracker::TopDownwardCandidate(Edge::TopRight,{0,0},{1,8},1),"top downward candidate");
    check(!EdgeTracker::TopDownwardCandidate(Edge::TopRight,{0,0},{-12,2},1),"top horizontal not intercepted");
    check(!EdgeTracker::TopDownwardCandidate(Edge::TopLeft,{0,0},{0,-10},1),"top upward not intercepted");
    check(EdgeTracker::TopDownwardCandidate(Edge::TopLeft,{0,0},{2,1},1),"top tap tolerance");
    events.clear(); check(t.Begin(101,Edge::TopRight,{0,0},1,150,true),"top compat start sideways");
    t.Sample({20,1},160,true,emit);
    check(events.empty()&&!t.Active(),"top compat sideways no route");
    events.clear(); check(t.Begin(102,Edge::TopRight,{0,0},1,170,true),"top compat start up");
    t.Sample({0,-20},180,true,emit);
    check(events.empty()&&!t.Active(),"top compat upward no route");
    events.clear(); t.Begin(2,Edge::TopRight,{0,0},1,200,true);
    t.Sample({0,4},210,false,emit); t.Cancel(emit);
    check(events.size()==3 && events.back().phase==3 && !t.Active(),"top threshold cancel");
    {
        EdgeTracker nested;std::vector<int> phases;
        check(nested.Begin(100,Edge::Left,{0,0},1,1000,false),"nested cancellation begin");
        auto cancel=[&](GesturePacket p){phases.push_back(p.phase);nested.Cancel([](auto){});};
        nested.Sample({20,0},1010,false,[&](GesturePacket p){phases.push_back(p.phase);if(p.phase==0)nested.Cancel(cancel);});
        check(!nested.Active()&&phases==std::vector<int>{0,3},"reentrant cancellation cannot emit stale updates or duplicate cancellation");
    }
    events.clear(); t.Begin(3,Edge::Bottom,{0,100},1,300,true);
    check(t.Sample({0,80},320,true,emit)==Indicator::Up && events.empty(),"compat up");
    t.Begin(4,Edge::Bottom,{0,100},1,400,false);
    check(t.Sample({60,100},420,true,emit)==Indicator::Right,"horizontal");
    t.Begin(5,Edge::Bottom,{0,100},1,500,false);
    check(t.Sample({0,120},520,true,emit)==Indicator::Down,"down");
    t.Begin(6,Edge::Bottom,{0,100},1,600,false);
    check(t.Sample({1,101},650,true,emit)==Indicator::TapCandidate,"tap");
    for(auto edge:{Edge::Left,Edge::Right,Edge::TopLeft,Edge::TopRight}) {
        events.clear(); t.Begin(7,edge,{0,0},1,700,false);
        POINT end=edge==Edge::Left?POINT{20,0}:edge==Edge::Right?POINT{-20,0}:POINT{0,20};
        t.Sample(end,720,true,emit);
        check(events.size()==3 && events.back().distance==20 && events.back().phase==2,"edge direction");
    }
    wchar_t lease[96]{};
    swprintf_s(lease,L"Local\\TouchToys.EdgeInput.Test.%lu",GetCurrentProcessId());
    InputOwner first,second;
    check(first.Acquire(lease),"lease acquire");
    check(!second.Acquire(lease),"lease exclusive");
    first.Release();
    check(second.Acquire(lease),"lease reacquire");
    second.Release();
    // Compile and link the real window component; no windows/hooks are installed.
    EdgeWindows windows(emit,[](Indicator,POINT){});
    check(!windows.Add(GetModuleHandleW(nullptr),RECT{0,0,0,0},Edge::Left,1,false),"invalid target rejected");
    windows.Clear();
    const auto normal=BuildEdgeGeometry({-1920,0,0,1080},1,false,false,33,33,40,1040);
    check(normal.edges[0].right==-1904 && normal.edges[1].left==-640,"negative monitor origin");
    check(normal.edges[2].top==1072 && normal.edges[3].left==-16,"normal edge depth");
    const auto wide=BuildEdgeGeometry({-1920,0,0,1080},1,false,true,33,33,40,1040);
    check(wide.edges[2].top==normal.edges[2].top&&wide.edges[1].bottom==40&&wide.edges[4].bottom==40,"expanded top leaves bottom unchanged");
    const auto taller=BuildEdgeGeometry({0,-1440,2560,0},2,true,false,25,40,120,-80);
    check(taller.edges[1].top==-1440&&taller.edges[4].top==-1440&&taller.edges[1].bottom==-1320&&taller.edges[4].bottom==-1320,"compat height grows down from monitor top");
    check(IsLockShortcut({VK_LWIN,0x4c})&&IsLockShortcut({0x4c,VK_RWIN})&&!IsLockShortcut({VK_LWIN,0x4c,VK_SHIFT})&&!IsLockShortcut({VK_CONTROL,0x4c}),"exact Win+L recognition without locking desktop");
    check(normal.indicator.top==1005 && normal.indicatorInput.top==991,"indicator position");
    const auto compat=BuildEdgeGeometry({0,-1440,2560,0},2,true,true,25,40,80,-80);
    check(compat.edges[0].right==32 && compat.edges[4].right==640,"high DPI side and top");
    check(compat.edges[1].left==1536 && compat.edges[1].bottom==-1360,"compat top geometry");
    check(compat.edges[2].bottom==0 && compat.edges[2].right==0,"compat physical bottom disabled");
    check(NativeAction(0,true,false,1,L"Stage")==EdgeAction::Stage,"side independent of master");
    check(NativeAction(2,true,false,1,L"ControlCenter")==EdgeAction::None,"bottom master");
    check(NativeAction(1,true,true,1,L"ControlCenter")==EdgeAction::ControlCenter,"top right center");
    check(NativeAction(4,true,true,1,L"Stage")==EdgeAction::Stage,"top left stage");
    check(NativeAction(1,true,false,1,L"ControlCenter")==EdgeAction::None,"top master");
    TopEdgeConfig top; top.opacity={.25,.5,.75,1.,0.};
    check(top.Alpha(0)==64&&top.Alpha(1)==128&&top.Alpha(2)==191&&top.Alpha(3)==255&&top.Alpha(4)==1,"canonical five-region opacity");
    check(top.Alpha(-1)==1&&top.Alpha(5)==1&&TopEdgeConfig{}.Alpha(0)==1&&TopEdgeConfig{}.Alpha(4)==51,"legacy default and invalid edge opacity");
    check(NativeAction(2,true,true,1,L"Overview")==EdgeAction::Overview,"overview bottom route");
    check(NativeAction(2,true,false,1,L"Overview")==EdgeAction::None,"overview master disabled");
    check(NativeAction(0,true,true,1,L"Overview")==EdgeAction::None,"overview side excluded");
    EdgeBindings bindings{}; bindings.actions[0]=EdgeAction::Stage;
    EdgeRouter router; events.clear();
    auto dispatch=[&](EdgeAction action,GesturePacket p){check(action==EdgeAction::Stage,"route action");events.push_back(p);return true;};
    router.Configure(bindings,dispatch);
    check(router.Route({8,0,0,0,0,0,0},dispatch),"route begin");
    check(!router.Route({9,1,0,0,0,20,1},dispatch),"wrong token rejected");
    check(router.Route({8,1,0,0,0,20,1},dispatch),"route update");
    router.Configure({},dispatch);
    check(events.size()==3 && events.back().phase==3,"configuration change cancels active route");
    check(!router.Route({8,2,0,0,0,20,1},dispatch),"stale release rejected");
    {
        EdgeRouter nested;std::vector<int> phases;
        nested.Configure(bindings,[](auto,auto){return true;});
        auto cancel=[&](EdgeAction,GesturePacket p){phases.push_back(p.phase);return true;};
        check(!nested.Route({10,0,0,0,0,0,0},[&](EdgeAction,GesturePacket p){
            phases.push_back(p.phase);nested.Cancel(cancel);return true;
        }),"route begin revoked inside owner callback");
        check(nested.Idle()&&phases==std::vector<int>{0,3}&&!nested.Route({10,1,0,0,0,20,1},cancel),"revoked route never resurrected");
    }
    BottomGesture bottom;
    const RECT screen{0,0,1920,1080};
    check(bottom.Begin({10,0,2,960,1078,0,0},screen,1,1000),"bottom begin");
    auto b=bottom.Sample({10,1,2,960,1078,48,.1},1400);
    check(b.indicator && b.taskbar && !b.openCards,"bottom taskbar threshold");
    b=bottom.Sample({10,1,2,960,1078,140,.2},1500);
    check(b.openCards && b.updateCards && b.progress==0 && !b.taskbar,"bottom card threshold");
    b=bottom.Sample({10,2,2,960,1078,130,-.1},1600);
    check(b.finishCards && !b.commitCards,"bottom retreat cancels");
    check(bottom.Begin({11,0,2,960,1078,0,0},screen,1,2000),"quick begin");
    b=bottom.Sample({11,2,2,960,1078,60,.8},2100);
    check(b.openCards && b.finishCards && b.commitCards,"bottom quick flick");
    check(bottom.Begin({12,0,2,960,1078,0,0},screen,1,3000),"start begin");
    b=bottom.Sample({12,1,2,960,1078,160,.3},3400);
    check(b.openCards,"start preview");
    b=bottom.Sample({12,1,2,960,1078,540,.3},3800);
    check(b.openStart && b.finishCards && !b.commitCards,"upper half opens Start");
    b=bottom.Sample({12,2,2,960,1078,560,.1},3900);
    check(!b.openStart && !b.openCards,"start only once");
    check(bottom.Begin({13,0,2,-500,-2,0,0},{-2560,-1440,0,0},2,4000),"scaled bottom begin");
    b=bottom.Sample({13,1,2,-500,-2,140,.1},4400);
    check(b.openCards && !b.openStart,"scaled card threshold");
    b=bottom.Sample({13,3,2,-500,-2,140,0},4500);
    check(b.finishCards && !b.commitCards,"bottom cancellation");
    OverviewDispatch overview;
    std::vector<int> order;
    auto preview=[&](int,int phase,POINT,double){order.push_back(phase);return true;};
    auto indicator=[&]{order.push_back(10);};
    auto taskbar=[&]{order.push_back(11);};
    auto start=[&]{order.push_back(12);};
    check(overview.Begin({14,0,2,960,1078,0,0},screen,1,5000,preview),"overview dispatch begin");
    overview.Sample({14,1,2,960,1078,160,.3},5400,preview,indicator,taskbar,start);
    check(order==std::vector<int>{10,11,0,1},"overview dispatch order");
    order.clear();
    overview.Sample({14,1,2,960,1078,540,.3},5800,preview,indicator,taskbar,start);
    check(order==std::vector<int>{10,3,12},"cancel preview before Start");
    order.clear();
    overview.Sample({14,2,2,960,1078,560,.1},5900,preview,indicator,taskbar,start);
    check(order.empty(),"Start not duplicated");
    check(overview.Begin({15,0,2,960,1078,0,0},screen,1,6000,preview),"overview restart");
    overview.Sample({15,2,2,960,1078,60,.8},6100,preview,indicator,taskbar,start);
    check(order==std::vector<int>{10,11,0,1,2},"quick release commits");
    IndicatorTaps taps;
    std::vector<IndicatorAction> actions;
    auto action=[&](IndicatorAction a,POINT){actions.push_back(a);};
    taps.Press(); taps.Release(Indicator::TapCandidate,{100,100},1,100,500,action);
    taps.Flush(599,action); check(actions.empty() && taps.Pending(),"single waits");
    taps.Flush(600,action); check(actions==std::vector<IndicatorAction>{IndicatorAction::Tap},"single timeout");
    actions.clear();
    taps.Press(); taps.Release(Indicator::TapCandidate,{100,100},2,1000,500,action);
    taps.Press(); taps.Flush(1500,action);
    taps.Release(Indicator::TapCandidate,{140,140},2,1500,500,action);
    check(actions==std::vector<IndicatorAction>{IndicatorAction::DoubleTap},"double DPI and paused flush");
    actions.clear();
    taps.Press(); taps.Release(Indicator::TapCandidate,{100,100},1,2000,500,action);
    taps.Press(); taps.Motion(11); taps.Release(Indicator::Left,{100,100},1,2200,500,action);
    check(actions==std::vector<IndicatorAction>{IndicatorAction::Left},"motion cancels pending tap");
    check(DecodeIndicator(true,1,L"Desktop")==IndicatorCommand::Desktop &&
        DecodeIndicator(false,1,L"Desktop")==IndicatorCommand::None &&
        DecodeIndicator(true,2,L"Desktop")==IndicatorCommand::None,"indicator binding filter");
    IndicatorVisual visual;
    check(!visual.Show(GetModuleHandleW(nullptr),{0,0,0,0}),"reject invalid visual geometry");
    check(CenterProgress(1,8,2,600)==0 && CenterProgress(4,38,2,600)==.25,"top reveal fixed DIP span");
    check(CenterProgress(2,75,2,600)==.25,"bottom DPI span");
    check(CenterCommit(1,18,.08,false,true),"compat right shortcut");
    check(!CenterCommit(4,18,.08,false,true),"left has no shortcut");
    check(!CenterCommit(1,17,.24,false,true) && !CenterCommit(1,100,1,true,true),"center retreat/cancel");
    check(CenterCommit(4,38,.25,false,true),"quarter progress commits");
    const auto shortcut=DecodeCustom(true,3,L"",{VK_CONTROL,'C',VK_CONTROL});
    check(shortcut.Valid() && shortcut.keys.size()==2,"custom shortcut dedup");
    const auto packets=MakeShortcut(shortcut.keys);
    check(packets.size()==4 && packets[0].ki.wVk==VK_CONTROL && packets[1].ki.wVk=='C' &&
        packets[2].ki.wVk=='C' && (packets[2].ki.dwFlags&KEYEVENTF_KEYUP) &&
        packets[3].ki.wVk==VK_CONTROL,"shortcut reverse release");
    check(!DecodeCustom(true,3,L"",{VK_CONTROL,0x102}).Valid(),"unmigrated pseudo key rejected");
    check(!DecodeCustom(false,2,L"notepad.exe",{}).Valid(),"disabled launch");
    check(DecodeCustom(true,2,L"notepad.exe",{}).kind==CustomKind::Launch,"launch decode only");
    check(DecodeCustom(true,1,L"NotificationCenter",{}).keys==std::vector<WORD>{VK_LWIN,'N'},"notification shortcut");
    check(!DiscreteCommit(2,47) && DiscreteCommit(2,48) && DiscreteCommit(1,18) &&
        !DiscreteCommit(4,35) && DiscreteCommit(4,36),"discrete thresholds");
    const auto mouse=DecodeCustom(true,3,L"",{VK_CONTROL,0x201,0x205});
    const auto mixed=MakeShortcut(mouse.keys);
    check(mouse.Valid() && mixed.size()==5 && mixed[1].mi.dwFlags==MOUSEEVENTF_LEFTDOWN &&
        mixed[2].mi.dwFlags==MOUSEEVENTF_WHEEL && mixed[2].mi.mouseData==static_cast<DWORD>(-120) &&
        mixed[3].mi.dwFlags==MOUSEEVENTF_LEFTUP && mixed[4].ki.wVk==VK_CONTROL,"mixed mouse chord and wheel");
    check(MakeShortcut({0x204}).size()==1,"wheel has no release");
    check(PhysicalKey(0x203)==VK_MBUTTON && !SupportedInput(0x101),"brightness not a keyboard packet");
    {
        auto bright=DecodeCustom(true,3,L"",{0x100,VK_CONTROL,0x101,0x205});
        check(bright.Valid() && MakeShortcut(bright.keys).size()==3,"brightness filtered from shortcut packets");
        std::vector<int> levels;
        auto writeLevel=[&](int value){levels.push_back(value);return true;};
        check(ApplyBrightness(bright.keys,[]{return std::optional<int>{95};},writeLevel) &&
            levels==std::vector<int>{100,90},"brightness order and upper clamp");
        levels.clear();
        check(ApplyBrightness({0x101},[]{return std::optional<int>{};},writeLevel) &&
            levels==std::vector<int>{40},"brightness fallback");
        levels.clear();
        check(ApplyBrightness({0x101},[]{return std::optional<int>{5};},writeLevel) &&
            levels==std::vector<int>{0},"brightness lower clamp");
        check(!ApplyBrightness({0x100},[]{return std::optional<int>{50};},[](int){return false;}),"brightness failure");
        ScanPacketCache cache;std::vector<INPUT> scanPackets;
        auto deliverScan=[&](INPUT packet){scanPackets.push_back(packet);return true;};
        auto mapA=[](WORD){return UINT(0x1e);};auto mapB=[](WORD){return UINT(0x30);};
        check(cache.Send('A',true,mapA,deliverScan)&&cache.Send('A',true,mapB,deliverScan)&&cache.Send('A',false,mapB,deliverScan)&&
            scanPackets.size()==3&&scanPackets[0].ki.wScan==0x1e&&scanPackets[1].ki.wScan==0x1e&&scanPackets[2].ki.wScan==0x1e&&
            (scanPackets[2].ki.dwFlags&(KEYEVENTF_SCANCODE|KEYEVENTF_KEYUP))==(KEYEVENTF_SCANCODE|KEYEVENTF_KEYUP),
            "scan packet stable across layout changes");
        const auto rightCtrl=KeyboardPacket(VK_RCONTROL,0xe01d,false);
        const auto pause=KeyboardPacket(VK_PAUSE,0xe11d,false);
        check(rightCtrl.ki.wVk==0&&rightCtrl.ki.wScan==0x1d&&(rightCtrl.ki.dwFlags&KEYEVENTF_EXTENDEDKEY)&&
            pause.ki.wVk==VK_PAUSE&&!(pause.ki.dwFlags&KEYEVENTF_SCANCODE),"extended scan and pause fallback");
        check(EnglishInputMode(MAKELANGID(LANG_ENGLISH,SUBLANG_ENGLISH_US),false,0)&&
            EnglishInputMode(MAKELANGID(LANG_CHINESE,SUBLANG_CHINESE_SIMPLIFIED),true,0)&&
            !EnglishInputMode(MAKELANGID(LANG_CHINESE,SUBLANG_CHINESE_SIMPLIFIED),true,IME_CMODE_NATIVE),"English IME mode detection");
        HeldInput held;
        std::vector<std::pair<WORD,bool>> heldPackets;
        auto sendHeld=[&](WORD k,bool pressed){heldPackets.emplace_back(k,pressed);return true;};
        auto physical=[](WORD){return false;};
        const std::array<WORD,2> chord{VK_CONTROL,VK_PRIOR};
        check(held.Acquire(1,chord,1000,sendHeld,physical) &&
            held.Acquire(2,chord,1001,sendHeld,physical) && heldPackets.size()==2,"held shared owners");
        held.Tick(1349,sendHeld);check(heldPackets.size()==2,"held initial delay");
        held.Tick(1350,sendHeld);check(heldPackets.size()==3 && heldPackets.back()==std::pair<WORD,bool>{WORD(VK_PRIOR),true},"held ordinary repeat only");
        held.Release(1,1400,sendHeld);check(heldPackets.size()==3 && held.Owners(VK_CONTROL)==1,"shared release does not send up");
        held.Release(2,1401,sendHeld);check(heldPackets.size()==5 && heldPackets.back()==std::pair<WORD,bool>{WORD(VK_CONTROL),false},"final owner releases reverse");
        check(held.WaitForKeys(chord,1402)==21,"rapid repress wait preserves neutral interval");
        {
            HeldInput ordered;std::vector<std::pair<WORD,bool>> orderedEvents;
            auto orderedEmit=[&](WORD k,bool down){orderedEvents.emplace_back(k,down);return true;};
            const std::array<WORD,2> winChord{VK_LWIN,'D'};
            check(ordered.Acquire(1,winChord,100,orderedEmit,physical)&&ordered.Suspend(110,orderedEmit),"Win chord suspend");
            check(orderedEvents==std::vector<std::pair<WORD,bool>>{{WORD(VK_LWIN),true},{WORD('D'),true},{WORD('D'),false},{WORD(VK_LWIN),false}},"suspend releases original chord in reverse");
            orderedEvents.clear();ordered.Resume(120,physical);
            check(ordered.Tick(141,orderedEmit)&&orderedEvents.empty(),"resume neutral delay");
            check(ordered.Tick(142,orderedEmit)&&orderedEvents==std::vector<std::pair<WORD,bool>>{{WORD(VK_LWIN),true},{WORD('D'),true}},"resume Win modifier before ordinary key");
            ordered.ReleaseAll(150,orderedEmit);orderedEvents.clear();
            check(ordered.Acquire(2,winChord,151,orderedEmit,physical)&&orderedEvents.empty()&&ordered.Tick(172,orderedEmit)&&orderedEvents==std::vector<std::pair<WORD,bool>>{{WORD(VK_LWIN),true},{WORD('D'),true}},"deferred Win chord original order");
            ordered.ReleaseAll(180,orderedEmit);
            check(!ordered.HasUnownedInjected(),"ordered chord clean");
        }
        HeldInput noNeutral(0);const std::array<WORD,1> quick{'A'};
        auto silent=[](WORD,bool){return true;};
        check(noNeutral.Acquire(1,quick,100,silent,physical)&&noNeutral.Release(1,101,silent)&&
            noNeutral.WaitForKeys(quick,102)==0&&noNeutral.Acquire(2,quick,102,silent,physical),"disabled fast repeat has no forced neutral delay");
        held.Acquire(3,chord,1402,sendHeld,physical);check(heldPackets.size()==5,"neutral interval deferred");
        held.Tick(1423,sendHeld);check(heldPackets.size()==7,"neutral interval elapsed");
        held.ReleaseAll(1430,sendHeld);check(held.Owners(VK_CONTROL)==0,"release all");
        heldPackets.clear();
        const std::array<WORD,1> wheel{0x204};
        held.Acquire(4,wheel,2000,sendHeld,physical);held.Tick(2080,sendHeld);held.Release(4,2100,sendHeld);
        check(heldPackets==std::vector<std::pair<WORD,bool>>{{WORD(0x204),true},{WORD(0x204),true}},"wheel repeat no up");
        heldPackets.clear();
        const std::array<WORD,1> button{0x201};
        held.Acquire(5,button,3000,sendHeld,[](WORD key){return key==VK_LBUTTON;});
        held.Release(5,3100,sendHeld);check(heldPackets.empty(),"borrowed physical button untouched");
        held.Acquire(6,button,4000,sendHeld,physical);
        check(!held.Release(6,4100,[](WORD,bool){return false;}),"failed release retained");
        held.Tick(4120,sendHeld);check(heldPackets.back()==std::pair<WORD,bool>{WORD(0x201),false},"failed release retried");
        heldPackets.clear();
        check(!held.Acquire(7,chord,5000,[&](WORD k,bool press){if(k==VK_PRIOR && press)return false;return sendHeld(k,press);},physical) &&
            held.Owners(VK_CONTROL)==0 && heldPackets==std::vector<std::pair<WORD,bool>>{{WORD(VK_CONTROL),true},{WORD(VK_CONTROL),false}},"partial acquire rollback");
    }
    {
        ActionQueue requests;
        for(uint64_t i=1;i<=64;++i)
            check(requests.Push({ActionOp::Acquire,{},i,{WORD(VK_CONTROL)},false}),"action queue capacity");
        check(!requests.Push({ActionOp::Release,{},65,{},false}),"action queue overflow");
        for(uint64_t i=1;i<=64;++i) {
            auto request=requests.Pop();
            check(request && request->owner==i,"action FIFO");
        }
        check(requests.Empty() && !requests.Pop(),"action queue empty");
        requests.Push({ActionOp::Release,{},1,{},false});requests.Clear();
        check(requests.Empty(),"action queue cancellation");
        check(ActionAllowed(true,true,true,true) && !ActionAllowed(false,true,false,true) &&
            !ActionAllowed(true,false,false,true) && !ActionAllowed(true,true,true,false),"worker safety gate");
        check(ActionWaitMs(false,false,false)==250,"idle action worker low frequency safety check");
        check(ActionWaitMs(true,false,false)==20&&ActionWaitMs(false,true,false)==20&&ActionWaitMs(false,false,true)==20,
            "logical held ownership and failed release retain fast checks");
        HeldInput arbitration;
        std::vector<std::pair<WORD,bool>> arbitrationEvents;
        auto sendArbitration=[&](WORD key,bool pressed){arbitrationEvents.emplace_back(key,pressed);return true;};
        auto notPhysical=[](WORD){return false;};
        std::array<WORD,1> modifier{VK_CONTROL};
        arbitration.Acquire(1,modifier,1000,sendArbitration,notPhysical);
        check(arbitration.Suspend(1050,sendArbitration) && arbitration.Owners(VK_CONTROL)==1 &&
            !arbitration.HasInjected()&&arbitration.HasOwners(),"suspend retains logical owner and fast watchdog");
        arbitration.Tick(1100,sendArbitration);
        check(arbitrationEvents.size()==2,"suspended hold does not repeat");
        arbitration.Resume(1100,notPhysical);arbitration.Tick(1121,sendArbitration);
        check(arbitrationEvents.size()==2,"restore waits neutral interval");
        arbitration.Tick(1122,sendArbitration);
        check(arbitrationEvents.size()==3 && arbitration.HasInjected(),"resume reasserts owned modifier");
        arbitration.ReleaseAll(1150,sendArbitration);
        check(!arbitration.HasInjected() && arbitration.Owners(VK_CONTROL)==0,"arbitration cleanup");
        // No input or user configuration changes: start an empty queue and
        // verify stop/cancel wakes it without waiting for the idle interval.
        {
            ActionWorker idle;auto permit=std::make_shared<std::atomic_bool>(true);
            check(idle.Start(permit,{}),"idle action worker starts");
            idle.Cancel();idle.Stop();
            check(!idle.Failed()&&!idle.Execute(DecodeCustom(true,3,L"",{VK_CONTROL})),"cancelled idle worker stops without input");
        }
        ActionWorker inactive;
        check(!inactive.Start(std::make_shared<std::atomic_bool>(false),{}) &&
            !inactive.Execute(DecodeCustom(true,3,L"",{VK_CONTROL})),"worker rejects inactive permit");
    }
    struct Profile { std::wstring target; };
    const std::vector<Profile> profiles{{L"C:\\Apps\\Other.exe"},{L"shell:AppsFolder\\Example!App"},{L"C:\\Apps\\Editor.exe"}};
    const std::vector<std::wstring> ids{L"example!app",L"c:\\apps\\editor.exe"};
    check(SelectProfile(profiles,ids,true)==1,"first matching application profile");
    check(SelectProfile(profiles,ids,false)==-1,"disabled profile availability blocks per-app selection");
    check(!MatchTarget(L"Editor.exe",ids) && MatchTarget(L"\"C:\\Apps\\Editor.exe\"",ids),"exact normalized app identity");
    MultiTouchRecognizer multi;
    auto feed=[&](uint32_t id,double x,double y,bool down,bool up,bool cancel,uint64_t time){
        return multi.Feed(id,x,y,down,up,cancel,time,800,200,60);
    };
    feed(1,10,20,true,false,false,1000); feed(2,40,20,true,false,false,1010);
    feed(1,11,20,false,true,false,1100);
    auto m=feed(2,41,20,false,true,false,1110);
    check(m && m->fingers==2 && m->gesture==MultiGesture::Tap,"two finger tap");
    feed(1,10,20,true,false,false,2000);
    check(multi.Held(2200,200,60).has_value(),"single hold");
    m=feed(1,10,20,false,true,false,2250);
    check(m && m->gesture==MultiGesture::Hold,"hold release");
    feed(1,10,20,true,false,false,3000); feed(2,40,20,true,false,false,3010);
    feed(1,90,20,false,false,false,3080); feed(2,120,20,false,false,false,3080);
    auto drag=multi.CurrentDrag();
    check(drag && drag->distance==80 && drag->match.gesture==MultiGesture::Right,"parallel drag");
    feed(1,90,20,false,true,false,3100);
    m=feed(2,120,20,false,true,false,3110);
    check(m && m->gesture==MultiGesture::Right,"parallel swipe");
    feed(1,10,20,true,false,false,4000); feed(2,40,20,true,false,false,4010);
    feed(1,90,20,false,true,false,4100);
    m=feed(2,-40,20,false,true,false,4110);
    check(!m,"opposed motion rejected");
    feed(1,10,20,true,false,false,5000); feed(2,40,20,true,false,false,5230);
    feed(1,10,20,false,true,false,5250); m=feed(2,40,20,false,true,false,5260);
    check(!m,"late contact rejected");
    feed(1,10,20,true,false,false,6000); feed(2,40,20,true,false,false,6010);
    feed(1,10,20,false,false,true,6050); m=feed(2,40,20,false,true,false,6060);
    check(!m,"cancel rejects sequence");
    MultiTapSequence tapSeries;
    const MultiMatch tap{2,MultiGesture::Tap,10,20};
    check(!tapSeries.Feed(tap,100,3) && !tapSeries.Feed(tap,250,3),"defer multi tap");
    m=tapSeries.Feed(tap,400,3);
    check(m && m->gesture==MultiGesture::TripleTap,"triple tap");
    tapSeries.Feed(tap,800,2); m=tapSeries.Flush(1200);
    check(m && m->gesture==MultiGesture::Tap,"deferred single");
    tapSeries.Feed(tap,1300,2); m=tapSeries.Feed(tap,1500,2);
    check(m && m->gesture==MultiGesture::DoubleTap,"double tap");
    const Stroke sample{{100,200},{200,200},{200,300}};
    const Stroke normalized{{0,0},{50,0},{50,50}};
    const Stroke reversed{{50,50},{50,0},{0,0}};
    const std::vector<ShapeTemplate> templates{{1,true,normalized,{}},{1,true,reversed,{}}};
    check(MatchShape(sample,1,templates)==0,"shape translation and scale");
    const std::vector<ShapeTemplate> indexed{{1,false,normalized,{}},{1,true,normalized,{}}};
    auto shapeAt=[&](size_t i){return ViewShape(indexed[i]);};
    check(MatchShapeView(sample,1,indexed.size(),shapeAt)==1,"shape views retain original binding index and disabled filter");
    check(&shapeAt(1).points==&indexed[1].points,"shape views borrow points without copying");
    check(!MatchShape(sample,1,{{1,true,normalized,{}},{1,true,normalized,{}}}),"ambiguous shapes rejected");
    const ShapePaths paths{sample,{{5,5}}};
    check(MatchShapePaths(paths,{{2,true,{},{{{0,0}},normalized}}})==0,"unordered finger strokes");
    const std::vector<ShapeTemplate> indexedPaths{{2,false,{},{{{0,0}},normalized}},{2,true,{},{{{0,0}},normalized}}};
    auto pathsAt=[&](size_t i){return ViewShape(indexedPaths[i]);};
    check(MatchShapePathsView(paths,indexedPaths.size(),pathsAt)==1 && &pathsAt(1).paths==&indexedPaths[1].paths,"path views borrow and preserve index");
    MultiOptions options; options.enabled=true; options.holdOnRelease=false;
    const MultiAction act{IndicatorCommand::Desktop,{}};
    options.bindings={{2,MultiGesture::Tap,act,{}},{2,MultiGesture::DoubleTap,act,{}},
        {1,MultiGesture::Hold,act,{}},{1,MultiGesture::Custom,act,{1,true,normalized,{}}}};
    MultiSession session;session.Configure(options);
    std::vector<MultiGesture> dispatched;
    auto dispatchMulti=[&](const MultiAction& action,MultiMatch match){
        check(action.Valid(),"valid multi action");dispatched.push_back(match.gesture);
    };
    auto contact=[&](uint32_t id,double x,double y,bool down,bool up,bool cancel,uint64_t time){
        session.Feed(id,x,y,down,up,cancel,time,dispatchMulti);
    };
    contact(1,0,0,true,false,false,1000);contact(2,30,0,true,false,false,1010);
    contact(1,0,0,false,true,false,1050);contact(2,30,0,false,true,false,1060);
    check(dispatched.empty(),"session defers single");
    contact(1,0,0,true,false,false,1200);contact(2,30,0,true,false,false,1210);
    contact(1,0,0,false,true,false,1250);contact(2,30,0,false,true,false,1260);
    check(dispatched==std::vector<MultiGesture>{MultiGesture::DoubleTap},"session double dispatch");
    dispatched.clear();
    contact(1,0,0,true,false,false,2000);
    session.Tick(2200,dispatchMulti);session.Tick(2300,dispatchMulti);
    contact(1,0,0,false,true,false,2400);
    check(dispatched==std::vector<MultiGesture>{MultiGesture::Hold},"hold dispatch only once");
    dispatched.clear();
    contact(1,100,200,true,false,false,3000);
    contact(1,200,200,false,false,false,3100);
    contact(1,200,300,false,true,false,3200);
    check(dispatched==std::vector<MultiGesture>{MultiGesture::Custom},"recorded shape dispatch");
    dispatched.clear();
    contact(1,0,0,true,false,false,4000);contact(1,100,0,false,false,false,4100);
    contact(1,100,100,false,false,true,4200);session.Tick(5000,dispatchMulti);
    check(dispatched.empty(),"cancelled shape not dispatched");
    {
        MultiOptions centerOptions;centerOptions.enabled=true;
        MultiAction centerAction{IndicatorCommand::ControlCenter,{}};
        centerOptions.bindings={{2,MultiGesture::Right,centerAction,{}}};
        MultiSession centerSession;centerSession.Configure(centerOptions);
        std::vector<MultiMatch> centerEvents;
        auto emitCenter=[&](const MultiAction&,MultiMatch centerMatch){centerEvents.push_back(centerMatch);};
        auto point=[&](uint32_t id,double x,bool start,bool end,bool cancel,uint64_t t){
            centerSession.Feed(id,x,100,start,end,cancel,t,emitCenter);
        };
        point(1,10,true,false,false,1000);point(2,40,true,false,false,1010);
        point(1,90,false,false,false,1100);point(2,120,false,false,false,1100);
        check(!centerEvents.empty() && centerEvents.front().phase==0 && centerEvents.back().phase==1 &&
            centerEvents.back().distance==80,"multi center begin/update");
        point(1,20,false,false,false,1150);point(2,50,false,false,false,1150);
        check(centerEvents.back().distance==10,"multi center drag reverses");
        point(1,20,false,true,false,1200);point(2,50,false,true,false,1210);
        check(centerEvents.back().phase==2 && centerEvents.back().distance==10,"multi center release final distance");
        check(!CenterCommit(0,10,CenterProgress(0,10,1,360),false,false),"short horizontal reveal not committed");
        check(CenterHorizontal(0) && CenterHorizontal(3) && !CenterHorizontal(2) &&
            CenterInterpolate(-360,12,.5)==-174,"horizontal geometry");
        centerEvents.clear();
        point(1,10,true,false,false,2000);point(2,40,true,false,false,2010);
        point(1,90,false,false,false,2100);point(2,120,false,false,false,2100);
        point(3,60,true,false,false,2110);
        check(centerEvents.back().phase==3,"extra finger cancels preview");
        centerSession.Cancel();centerEvents.clear();
        point(1,10,true,false,false,3000);point(2,40,true,false,false,3010);
        point(1,90,false,false,false,3100);point(2,120,false,false,false,3100);
        centerSession.CancelPanel(emitCenter);
        check(centerEvents.back().phase==3,"suppression cancels preview");
        check(MultiPanelEdge(MultiGesture::Up)==2 && MultiPanelEdge(MultiGesture::Down)==1 &&
            MultiPanelEdge(MultiGesture::Left)==3 && MultiPanelEdge(MultiGesture::Right)==0 &&
            MultiPanelEdge(MultiGesture::Hold)==-1,"all four panel directions");
        centerOptions.bindings.push_back({2,MultiGesture::Custom,act,{2,true,{{0,0},{80,0}}, {}}});
        centerSession.Configure(centerOptions);centerEvents.clear();
        point(1,10,true,false,false,4000);point(2,40,true,false,false,4010);
        point(1,90,false,false,false,4100);point(2,120,false,false,false,4100);
        point(1,90,false,true,false,4200);point(2,120,false,true,false,4210);
        check(centerEvents.size()>=3 && centerEvents[centerEvents.size()-2].phase==3 &&
            centerEvents.back().gesture==MultiGesture::Custom && centerEvents.back().phase==-1,"custom shape cancels preview before action");
        RelayMailbox centerMailbox;
        MultiMatch centerMatch{2,MultiGesture::Right,10,100,0,0};
        centerMailbox.Push(centerAction,centerMatch);centerMatch.phase=1;centerMatch.distance=20;centerMailbox.Push(centerAction,centerMatch);
        centerMatch.distance=80;centerMailbox.Push(centerAction,centerMatch);centerMatch.phase=2;centerMailbox.Push(centerAction,centerMatch);
        auto begin=centerMailbox.Pop(),update=centerMailbox.Pop(),end=centerMailbox.Pop();
        check(begin && begin->match.phase==0 && update && update->match.distance==80 &&
            end && end->match.phase==2 && !centerMailbox.Pop(),"panel mailbox update coalescing");
    }
    MultiOptions disabled;const std::vector<MultiProfile> multiProfiles{{L"C:\\Apps\\Editor.exe",disabled}};
    check(ResolveMulti(options,multiProfiles,ids,false).enabled,"disabled profile availability falls back to global options");
    check(!ResolveMulti(options,multiProfiles,ids,true).enabled,"enabled profile availability selects matching override");
    check(SelectedMulti(options,multiProfiles,0).enabled &&
        SelectedMulti(options,multiProfiles,0).bindings.empty(),"global master remains enabled, profile bindings selected");
    check(!SelectedMulti(disabled,{{L"editor",options}},0).enabled,"profile cannot override disabled global master");
    check(SelectedMulti(options,multiProfiles,-1).bindings.size()==options.bindings.size(),"global fallback");
    auto appSpecificAction=act;appSpecificAction.requiresProfileAccess=true;
    check(AllowedMultiAction(act,false) && AllowedMultiAction(appSpecificAction,true) &&
        !AllowedMultiAction(appSpecificAction,false) && !AllowedMultiAction({},true),"queued app-specific action requires current profile availability");
    auto touch=[](UINT32 id,POINTER_FLAGS flags,LONG x) {
        POINTER_TOUCH_INFO t{};t.pointerInfo.pointerType=PT_TOUCH;t.pointerInfo.pointerId=id;
        t.pointerInfo.pointerFlags=flags;t.pointerInfo.ptPixelLocation={x,100};t.pressure=400;
        t.orientation=90;t.touchMask=7;return t;
    };
    {
        GlobalIndicatorSequence indicatorSequence;
        std::vector<IndicatorAction> indicatorEvents;
        auto emitIndicator=[&](IndicatorAction a,POINT){indicatorEvents.push_back(a);};
        check(indicatorSequence.Begin(51,{100,100},1,1000),"global indicator start");
        std::array indicatorFrame{touch(51,POINTER_FLAG_UP,100)};
        indicatorSequence.Frame(indicatorFrame,1050,emitIndicator);
        check(indicatorEvents.empty(),"global indicator tap deferred");
        indicatorSequence.Tick(1050+GetDoubleClickTime(),emitIndicator);
        check(indicatorEvents==std::vector<IndicatorAction>{IndicatorAction::Tap},"global indicator tap");
        indicatorEvents.clear();
        indicatorSequence.Begin(52,{100,100},1,2000);
        indicatorFrame[0]=touch(52,POINTER_FLAG_UP,170);
        indicatorSequence.Frame(indicatorFrame,2100,emitIndicator);
        check(indicatorEvents==std::vector<IndicatorAction>{IndicatorAction::Right},"global indicator horizontal swipe");
        indicatorEvents.clear();
        indicatorSequence.Begin(53,{100,100},1,3000);
        indicatorFrame[0]=touch(53,POINTER_FLAG_UP,100);
        indicatorFrame[0].pointerInfo.ptPixelLocation.y=70;
        indicatorSequence.Frame(indicatorFrame,3100,emitIndicator);
        check(indicatorEvents==std::vector<IndicatorAction>{IndicatorAction::Up},"global indicator up");
        indicatorEvents.clear();
        indicatorSequence.Begin(54,{100,100},1,4000);
        indicatorFrame[0]=touch(55,POINTER_FLAG_DOWN,130);
        indicatorSequence.Frame(indicatorFrame,4020,emitIndicator);
        check(!indicatorSequence.Active() && indicatorEvents.empty(),"global indicator second finger cancels");
        indicatorSequence.Begin(56,{100,100},1,5000);
        indicatorFrame[0]=touch(56,POINTER_FLAG_UP,100);
        indicatorSequence.Frame(indicatorFrame,5001,emitIndicator);
        indicatorSequence.Begin(57,{100,100},1,5001);
        indicatorFrame[0]=touch(57,POINTER_FLAG_UP,100);
        indicatorSequence.Frame(indicatorFrame,5001,emitIndicator);
        check(indicatorEvents==std::vector<IndicatorAction>{IndicatorAction::DoubleTap},"global indicator double tap");
    }
    check(RealMouseActivity(0,0) && !RealMouseActivity(0xff515780u,0) &&
        !RealMouseActivity(0,LLMHF_INJECTED),"mouse observer excludes touch and injection");
    check(IndicatorMayShow(1500,1000,false) && !IndicatorMayShow(1499,1000,false) &&
        !IndicatorMayShow(1500,1000,true),"indicator mouse cooldown");
    check(DecodeIndicator(true,1,L"AppSettings")==IndicatorCommand::AppSettings &&
        DecodeIndicator(false,1,L"AppSettings")==IndicatorCommand::None,"settings action decode");
    check(DecodeCustom(true,1,L"TouchKeyboard",{}).kind==CustomKind::TouchKeyboard &&
        !DecodeCustom(false,1,L"TouchKeyboard",{}).Valid(),"touch keyboard action decode");
    {
        BallConfig config;
        BallGesture ball;ball.Configure(config);ball.Position({500,400},1);
        RECT ballScreen{0,0,1000,800};
        std::vector<int> slots;
        auto ballAction=[&](int slot){slots.push_back(slot);if(slot==11) ball.EnterMove();if(slot==12) ball.OpenWheel(ballScreen);};
        check(BallDirection(0,-1)==0 && BallDirection(1,0)==2 && BallDirection(0,1)==4 &&
            BallDirection(-1,0)==6,"ball direction ordinals");
        check(!ball.NextDeadline(),"ball idle has no deadline");
        check(ball.Down({500,400},1000,ballAction)&&ball.NextDeadline()==1200,"ball down schedules exact hold");
        ball.Tick(1199,ballAction);check(slots.empty(),"ball hold threshold");
        ball.Tick(1200,ballAction);check(ball.Wheel() && slots==std::vector<int>{12}&&!ball.NextDeadline(),"ball hold opens wheel and clears deadline");
        ball.Move({570,400},ballAction);ball.Up({570,400},1250,400,ballAction);
        check(!ball.Wheel() && slots==std::vector<int>{12,2},"wheel sector commit");
        slots.clear();
        ball.Down({500,400},2000,ballAction);ball.Up({500,400},2010,400,ballAction);
        ball.Down({500,400},2100,ballAction);ball.Up({500,400},2110,400,ballAction);
        check(ball.NextDeadline()==2510,"ball pending double tap deadline");
        ball.Tick(2510,ballAction);check(slots==std::vector<int>{9}&&!ball.NextDeadline(),"ball double tap clears deadline");
        slots.clear();
        for(uint64_t ballTime:{3000,3100,3200}) {ball.Down({500,400},ballTime,ballAction);ball.Up({500,400},ballTime+10,400,ballAction);}
        check(slots==std::vector<int>{10},"ball triple tap immediate");
        slots.clear();
        ball.Down({500,400},4000,ballAction);ball.Move({520,400},ballAction);
        ball.Up({550,400},4100,400,ballAction);
        check(slots==std::vector<int>{11} && ball.Center().x==550,"ball move drag");
        slots.clear();ball.Down({550,400},5000,ballAction);ball.Cancel();ball.Tick(6000,ballAction);
        check(slots.empty(),"ball cancellation drops hold");
        const auto bounded=BallConstrain({5,5},ballScreen,1);
        check(bounded.x==110 && bounded.y==110,"ball monitor clamp");
    }
    {
        TwoContactDrag twoContact;
        int beginCount=0,endCount=0;LONG dxTotal=0,dyTotal=0;
        auto feedContact=[&](UINT32 id,POINT p,bool start,bool end){
            return twoContact.Feed(id,p,start,end,[&]{++beginCount;},
                [&](LONG x,LONG y){dxTotal+=x;dyTotal+=y;},[&]{++endCount;});
        };
        check(!feedContact(1,{0,0},true,false) && feedContact(2,{20,0},true,false) &&
            beginCount==1,"two contacts begin");
        feedContact(1,{1,2},false,false);feedContact(2,{21,2},false,false);
        check(dxTotal==1 && dyTotal==2,"centroid preserves fractional movement");
        feedContact(1,{1,2},false,true);feedContact(2,{100,100},false,false);
        check(dxTotal==1 && dyTotal==2 && twoContact.Consumed(),"remaining finger cannot trigger action");
        feedContact(2,{100,100},false,true);
        check(endCount==1 && !twoContact.Consumed(),"two contacts final release");
        feedContact(1,{0,0},true,false);feedContact(2,{20,0},true,false);
        feedContact(3,{30,0},true,false);feedContact(1,{100,0},false,false);
        check(dxTotal==1,"third finger cancels centroid motion");twoContact.Reset();
    }
    {
        OutsideWatch watch;
        RECT watchRect{100,100,300,300};
        watch.Arm(watchRect);
        std::array outsideFrame{touch(81,POINTER_FLAG_DOWN,150)};
        check(!watch.Touch(outsideFrame,0) && !watch.Consume(),"wheel inside contact not reserved");
        outsideFrame[0]=touch(82,POINTER_FLAG_DOWN,350);
        check(!watch.Touch(outsideFrame,1),"outside contact during existing sequence not reserved");
        check(watch.Touch(outsideFrame,0) && !watch.Touch(outsideFrame,0) && watch.Consume() &&
            !watch.Consume(),"fresh outside touch reserves once");
        watch.Arm(watchRect);watch.Mouse({350,150});
        check(watch.Pending()&&watch.Consume()&&!watch.Pending(),"outside mouse dismissal pending bit");
        watch.Arm(watchRect);watch.Mouse({150,150});check(!watch.Consume(),"inside mouse stays open");
        watch.Disarm();watch.Mouse({350,150});check(!watch.Pending()&&!watch.Consume(),"disarmed wheel ignores input");
        BallConfig idle;
        check(BallOpacity(idle,2999,1000,false)==1 && BallOpacity(idle,3000,1000,false)==.2 &&
            BallOpacity(idle,4000,1000,true)==1,"ball idle opacity threshold");
        std::vector<BallProfile> ballProfiles{{L"C:\\Apps\\Editor.exe",idle.actions}};
        check(SelectProfile(ballProfiles,{L"c:\\apps\\editor.exe"},true)==0 &&
            SelectProfile(ballProfiles,{L"c:\\apps\\editor.exe"},false)==-1,"ball profile appSpecific gate");
    }
    {
        BallShake ballShake;ballShake.Reset(0,0,1000);
        check(!ballShake.Add(40,0,1100) && !ballShake.Add(-40,0,1200) &&
            !ballShake.Add(40,0,1300) && ballShake.Add(-40,0,1400),"ball shake requires three reversals");
        ballShake.Reset(0,0,2000);
        check(!ballShake.Add(10,0,2100) && !ballShake.Add(-10,0,2200) &&
            !ballShake.Add(40,0,2800),"ball shake ignores jitter and stale movement");
        BallMomentum momentum;momentum.Reset({0,0},1000);momentum.Sample({100,0},1050);
        momentum.Release(1051,1);auto firstStep=momentum.Step(1076);
        check(momentum.Active() && firstStep.x>0 && firstStep.x<=38 && !firstStep.y,"ball momentum clamped");
        for(uint64_t clock=1100;clock<2000;clock+=25) momentum.Step(clock);
        check(!momentum.Active(),"ball momentum decays");
        momentum.Reset({0,0},2000);momentum.Sample({100,0},2050);momentum.Release(2151,1);
        check(!momentum.Active(),"ball stale velocity discarded");
    }
    {
        check(!BallSuppressed(true,false,false,false) && BallSuppressed(false,false,false,false) &&
            BallSuppressed(true,true,false,false) && BallSuppressed(true,false,true,false) &&
            BallSuppressed(true,false,false,true) && BallSuppressed(true,true,true,true),"ball overlay visibility policy");
        BallGesture externalBall;externalBall.Position({120,140},1);
        externalBall.OpenExternalWheel({1500,400},2,{1000,0,2000,800});
        check(externalBall.Wheel() && externalBall.Center().x==1500,"external wheel on chosen monitor");
        externalBall.CloseWheel();
        check(!externalBall.Wheel() && externalBall.Center().x==120 && externalBall.Center().y==140,"external wheel restores anchor");
        externalBall.OpenExternalWheel({1500,400},2,{1000,0,2000,800});externalBall.Cancel();
        check(externalBall.Center().x==120 && !externalBall.Wheel(),"cancel external wheel restores anchor");
        check(DecodeIndicator(true,1,L"Wheel")==IndicatorCommand::Wheel &&
            DecodeIndicator(true,1,L"BallToggle")==IndicatorCommand::BallToggle,"external ball action decode");
    }
    check(NativeAction(0,true,false,1,L"Wheel")==EdgeAction::Wheel &&
        NativeAction(2,true,false,1,L"Wheel")==EdgeAction::None &&
        NativeAction(3,true,false,1,L"BallToggle")==EdgeAction::BallToggle,"ball edge actions and master gate");
    check(BallTextColor(L"#aB12cd")==0xab12cd && BallTextColor(L"#xx1234")==0xffffff &&
        BallIconFont(L"Segoe UI Symbol")==L"Segoe UI Symbol" && BallIconFont(L"unknown")==L"Segoe Fluent Icons","ball appearance normalization");
    {
        WheelGamepad shared;WheelPadSamples samples;WheelReserved reserved{};
        XINPUT_GAMEPAD g{};g.wButtons=XINPUT_GAMEPAD_A;g.sThumbLX=18000;
        samples[0]=g;reserved[0]=XINPUT_GAMEPAD_A;shared.Prefer(0);
        auto nav=shared.ReadSamples(samples,reserved,true);
        check(nav.direction==2&&nav.commit==-1,"reserved chord cannot confirm wheel and preferred controller can navigate");
        g.wButtons=0;g.sThumbLX=0;samples[0]=g;reserved[0]=0;
        check(shared.ReadSamples(samples,reserved,true).commit==-1,"shared wheel waits for A");
        g.wButtons=XINPUT_GAMEPAD_A;samples[0]=g;
        check(shared.ReadSamples(samples,reserved,true).commit==2,"shared wheel confirms selected sector once");
        samples[0].reset();check(shared.ReadSamples(samples,reserved,true).cancel,"shared wheel owner disconnect cancels");
        WheelMenuSelection menu;
        check(WheelDirection(XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_DPAD_RIGHT,0,0)==1 &&
            WheelDirection(0,5000,5000)==-1 && WheelDirection(0,-18000,0)==6,"wheel controller direction");
        check(menu.Feed(3,0,true).commit==-1 && menu.Feed(-1,0,true).commit==-1 &&
            menu.Feed(-1,XINPUT_GAMEPAD_A,true).commit==3,"wheel confirm with A");
        check(menu.Feed(5,0,false).commit==-1 && menu.Feed(-1,0,false).commit==5 &&
            menu.Feed(-1,0,false).commit==-1,"wheel confirm on release once");
        menu.Feed(7,0,true);check(menu.Feed(7,XINPUT_GAMEPAD_B,true).cancel &&
            menu.Feed(-1,XINPUT_GAMEPAD_A,true).commit==-1,"wheel B cancels pending selection");
    }
    {
        // Decode a tiny BMP through WIC without using any real user image.
        const HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        wchar_t temp[MAX_PATH]{},path[MAX_PATH]{};
        if(SUCCEEDED(hr) && GetTempPathW(MAX_PATH,temp) && GetTempFileNameW(temp,L"TTI",0,path)) {
            BITMAPFILEHEADER file{};BITMAPINFOHEADER info{};
            file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(info);file.bfSize=file.bfOffBits+8;
            info.biSize=sizeof(info);info.biWidth=2;info.biHeight=1;info.biPlanes=1;info.biBitCount=24;
            const BYTE pixels[8]={0,0,255,0,255,0,0,0};
            HANDLE h=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            DWORD bytes{};
            bool written=h!=INVALID_HANDLE_VALUE && WriteFile(h,&file,sizeof(file),&bytes,nullptr) &&
                WriteFile(h,&info,sizeof(info),&bytes,nullptr) && WriteFile(h,pixels,sizeof(pixels),&bytes,nullptr);
            if(h!=INVALID_HANDLE_VALUE) CloseHandle(h);
            const auto image=touchtoys::ui::RasterIcon::Load(path);
            check(written && image.Valid() && image.width==2 && image.height==1 &&
                image.pixels->size()==8 && (*image.pixels)[2]==255 && (*image.pixels)[3]==255 &&
                (*image.pixels)[5]==255,"WIC icon decodes premultiplied BGRA");
            DeleteFileW(path);
            check(!touchtoys::ui::RasterIcon::Load(path).Valid(),"missing image ignored");
        } else check(false,"WIC test fixture setup");
        if(SUCCEEDED(hr)) CoUninitialize();
        check(!touchtoys::ui::RasterIcon::Load(L"relative.png").Valid() &&
            !touchtoys::ui::RasterIcon::Load(L"\\\\invalid\\icon.png").Valid(),"icon path rejects relative and UNC");
    }
    {
        ArkContactOwner arkOwner;
        check(arkOwner.Begin(0) && !arkOwner.Begin(-1) && arkOwner.Owns(0),"ark competing window rejected");
        arkOwner.End(-1);check(arkOwner.Owns(0),"ark unrelated release ignored");
        arkOwner.End(0);check(!arkOwner.Busy() && arkOwner.Begin(-1),"ark next owner allowed");
        arkOwner.Reset();check(!arkOwner.Busy(),"ark cancellation resets owner");
        std::array<RECT,1> snapPeers{{{100,200,180,248}}};
        auto snapped=ArkSnap({184,205},80,48,{0,0,1000,800},snapPeers,1);
        check(snapped.y==200 && snapped.x==184,"ark peer alignment within tolerance");
        snapped=ArkSnap({5,6},80,48,{0,0,1000,800},{},1);
        check(snapped.x==0 && snapped.y==0,"ark work area snapping");
        check(ArkEase(0,1,.25)==.25 && ArkEase(.995,1,.25)==1 && ArkEase(.005,0,.22)==0,"ark expansion animation settles");
        ArkProfile profile;profile.enabled=true;profile.bubbles[0].pinned=true;
        auto dedicated=profile;dedicated.target=L"C:\\Apps\\Editor.exe";
        std::vector<ArkProfile> arkProfiles{profile,dedicated};
        check(ArkSelectedProfile(SelectProfile(arkProfiles,{L"c:\\apps\\editor.exe"},true))==1 &&
            ArkSelectedProfile(SelectProfile(arkProfiles,{L"c:\\apps\\editor.exe"},false))==0,"ark profile match and profileAvailability fallback");
        ArkState ark;std::vector<ArkEvent> arkEvents;
        auto event=[&](ArkEvent e){arkEvents.push_back(e);};
        ark.Configure(profile,{300,300},event);
        check(ark.Visible(0) && !ark.Visible(1),"ark independent pin visibility");
        check(!ark.NextDeadline(),"ark idle has no deadline");
        ark.Down(-1,{310,310},1,1000,event);check(ark.NextDeadline()==1200,"ark main hold deadline");
        ark.Tick(1199,1,event);check(!ark.Profile().allPinned,"ark main hold not early");
        ark.Tick(1200,1,event);check(!ark.NextDeadline(),"ark hold deadline consumed");ark.Up(1210,400,event);
        check(ark.Profile().allPinned && ark.Visible(1),"ark main hold pins all");
        ark.Down(-1,{310,310},1,1300,event);ark.Up(1310,400,event);
        check(!ark.Profile().allPinned && ark.Visible(0) && !ark.Visible(1),"ark unpin all preserves individual pin");
        arkEvents.clear();ark.Down(0,{155,242},1,2000,event);
        check(ark.NextDeadline()==2500,"ark bubble hold deadline");
        ark.Up(2010,400,event);check(ark.NextDeadline()==2410,"ark pinned bubble pending tap");
        ark.Down(0,{155,242},1,2100,event);ark.Up(2110,400,event);
        check(ark.Held()==0 && arkEvents.size()==1 && arkEvents.back().kind==ArkEventKind::Acquire,"ark pinned double tap acquires");
        check(!ark.NextDeadline(),"ark held binding has no gesture timer");
        ark.Cancel(event);check(ark.Held()==-1 && arkEvents.back().kind==ArkEventKind::Release&&!ark.NextDeadline(),"ark cancel releases held and clears deadline");
        ark.Down(0,{155,242},1,2200,event);ark.Up(2210,400,event);check(ark.NextDeadline()==2610,"ark deferred single pinned bubble");
        ark.Tick(2610,1,event);check(!ark.NextDeadline()&&arkEvents.back().kind==ArkEventKind::Invoke,"ark deferred bubble invokes and clears deadline");
        ark.ToggleMenu(1);ark.Down(1,{370,242},1,3000,event);ark.Up(3010,400,event);
        check(!ark.Expanded() && arkEvents.back().kind==ArkEventKind::Invoke,"ark ordinary bubble invokes and collapses");
        ark.Down(-1,{310,310},1,4000,event);ark.Move({330,350},1,event);
        check(!ark.NextDeadline(),"ark drag cancels long press deadline");ark.Up(4100,400,event);
        check(ark.Position().x==320 && ark.Position().y==340,"ark main drag");
        profile.follow=false;ark.Configure(profile,{100,100},event);ark.InitializeFixed(1);
        auto pos=ArkBubblePosition(ark.Profile(),ark.Profile().bubbles[0],{400,400},1);
        check(pos.x==-45 && pos.y==42,"ark fixed bubble does not follow");
    }
    {
        PadConfig padConfig;
        PadRouter routing;
        check(PadHit(padConfig,100,10)==PadRole::Handle && PadHit(padConfig,350,250)==PadRole::Resize && PadHit(padConfig,30,220)==PadRole::Left,"pad hit routing");
        check(routing.Down(10,PadRole::Left) && routing.Down(11,PadRole::Surface) && routing.Down(12,PadRole::Middle) && routing.Down(13,PadRole::Middle) && routing.Role(13)==PadRole::Ignore,"pad separate contact roles");
        routing.Reset();for(UINT32 id=1;id<=5;++id) routing.Down(id,PadRole::Surface);
        check(!routing.Down(6,PadRole::Surface) && routing.Role(1)==PadRole::Ignore,"pad excess contacts block entire sequence");
        routing.Down(7,PadRole::Surface);check(routing.Role(7)==PadRole::Ignore,"pad stays blocked until last release");
        for(UINT32 id=1;id<=7;++id) routing.Up(id);
        check(!routing.Busy() && routing.Down(8,PadRole::Surface) && routing.Role(8)==PadRole::Surface,"pad resumes after full release");
        auto sourcePermit=std::make_shared<std::atomic_bool>(true);
        ActionQueue motionQueue;ActionRequest motion{};motion.op=ActionOp::Move;motion.source=sourcePermit;motion.dx=8;motion.dy=-3;
        check(motionQueue.Push(motion) && motionQueue.Push(motion),"mouse movement queued");
        auto merged=motionQueue.Pop();check(merged && merged->dx==16 && merged->dy==-6 && motionQueue.Empty(),"adjacent move coalescing");
        motionQueue.Push(motion);ActionRequest boundary{};boundary.op=ActionOp::Release;motionQueue.Push(boundary);motionQueue.Push(motion);
        check(motionQueue.Pop()->dx==8 && motionQueue.Pop()->op==ActionOp::Release && motionQueue.Pop()->dx==8,"mouse move does not cross release boundary");
        sourcePermit->store(false);check(!ActionSourceAllowed(sourcePermit),"pad source revoked");
        auto mousePackets=RelativeMousePackets(true,-20,30);check(mousePackets.size()==2 && mousePackets[0].mi.dwFlags==MOUSEEVENTF_HWHEEL && LONG(mousePackets[0].mi.mouseData)==-20 && mousePackets[1].mi.dwFlags==MOUSEEVENTF_WHEEL,"signed wheel packets");
        PadLayout padLayout(360,260,PadPlacement::Top,36,64);
        check(padLayout.Hit(30,40)==0x201 && padLayout.Hit(180,40)==0x203 && padLayout.Hit(330,40)==0x202 && padLayout.Hit(180,110)==0,"pad top button layout");
        PadLayout sideLayout(360,260,PadPlacement::Right,80,64);
        check(sideLayout.Hit(230,50)==0x201 && sideLayout.Hit(230,200)==0x202 && sideLayout.Hit(330,50)==0x203 && sideLayout.surface.w==216,"pad side button layout");
        PadGestureState pad(padConfig);std::vector<PadEvent> padEvents;
        auto padEmit=[&](PadEvent e){padEvents.push_back(e);};
        auto feedPad=[&](UINT msg,UINT32 id,double x,double y,uint64_t t){pad.Feed(msg,id,x,y,t,padEmit);};
        feedPad(WM_POINTERDOWN,1,10,10,1000);feedPad(WM_POINTERUP,1,10,10,1050);
        check(padEvents.size()==1 && padEvents[0].kind==PadEventKind::Click && padEvents[0].key==0x201,"pad one-finger tap");
        padEvents.clear();
        feedPad(WM_POINTERDOWN,1,10,10,2000);feedPad(WM_POINTERUPDATE,1,22,14,2050);feedPad(WM_POINTERUP,1,22,14,2060);
        check(padEvents.size()==1 && padEvents[0].kind==PadEventKind::Move && padEvents[0].x==12,"pad relative cursor");
        padEvents.clear();
        feedPad(WM_POINTERDOWN,1,0,0,3000);feedPad(WM_POINTERDOWN,2,40,0,3010);
        feedPad(WM_POINTERUP,1,0,0,3050);feedPad(WM_POINTERUP,2,40,0,3060);
        check(padEvents.size()==1 && padEvents[0].key==0x202,"pad two-finger right click");
        padEvents.clear();
        feedPad(WM_POINTERDOWN,1,0,0,4000);feedPad(WM_POINTERDOWN,2,40,0,4010);
        feedPad(WM_POINTERUPDATE,1,-15,0,4050);feedPad(WM_POINTERUPDATE,2,55,0,4060);
        feedPad(WM_POINTERUP,1,-15,0,4100);feedPad(WM_POINTERUP,2,55,0,4110);
        check(padEvents.size()==2 && padEvents[0].gesture==PadGesture::PinchOut && padEvents[1].gesture==PadGesture::PinchOut,"pad pinch quantization");
        padEvents.clear();
        feedPad(WM_POINTERDOWN,1,0,0,5000);feedPad(WM_POINTERDOWN,2,40,0,5010);
        feedPad(WM_POINTERUPDATE,2,50,0,5150);pad.Reset(padEmit);
        check(padEvents.size()==3 && padEvents[0].kind==PadEventKind::Down && padEvents.back().kind==PadEventKind::Up,"pad anchor drag cancellation");
        padEvents.clear();
        feedPad(WM_POINTERDOWN,1,0,0,6000);feedPad(WM_POINTERDOWN,2,40,0,6010);
        feedPad(WM_POINTERUPDATE,1,0,12,6040);feedPad(WM_POINTERUPDATE,2,40,12,6050);
        check(padEvents.size()==1 && padEvents[0].kind==PadEventKind::Wheel && padEvents[0].y==-18,"pad two-finger scrolling");
        pad.Reset(padEmit);padEvents.clear();
        PadMiddleState middle(padConfig);middle.Down(0,0,7000,padEmit);middle.Move(0,-10,padEmit);middle.Up(0,-10,7100,padEmit);
        check(padEvents.size()==1 && padEvents[0].kind==PadEventKind::Middle && padEvents[0].gesture==PadGesture::Up && padEvents[0].y==10,"pad middle scroll");
        PadConfig deadlines;
        deadlines.holdMs=512.5;
        deadlines.gestures[{1,PadGesture::Hold}]=DialKeys({'H'});
        deadlines.gestures[{1,PadGesture::DoubleTap}]=DialKeys({'D'});
        deadlines.middle[size_t(PadGesture::Hold)]=DialKeys({'H'});
        deadlines.middle[size_t(PadGesture::DoubleTap)]=DialKeys({'D'});
        PadGestureState timed(deadlines);PadMiddleState timedMiddle(deadlines);padEvents.clear();
        check(!timed.NextDeadline()&&!timedMiddle.NextDeadline(),"idle pad recognizers no deadline");
        timed.Feed(WM_POINTERDOWN,1,10,10,10000,padEmit);
        check(timed.NextDeadline()==10513,"pad hold deadline rounds up");
        timed.Tick(10512,padEmit);check(padEvents.empty(),"pad hold does not trigger early");
        timed.Tick(10513,padEmit);check(padEvents.size()==1&&padEvents.back().gesture==PadGesture::Hold&&!timed.NextDeadline(),"pad hold consumes deadline");
        timed.Feed(WM_POINTERUP,1,10,10,10520,padEmit);
        timed.Feed(WM_POINTERDOWN,1,10,10,11000,padEmit);timed.Feed(WM_POINTERUP,1,10,10,11030,padEmit);
        check(timed.NextDeadline()==11380,"pad deferred tap deadline");
        timed.Tick(11380,padEmit);check(!timed.NextDeadline()&&padEvents.back().kind==PadEventKind::Click,"pad deferred single tap");
        timedMiddle.Down(0,0,12000,padEmit);check(timedMiddle.NextDeadline()==12513,"middle hold deadline");
        timedMiddle.Move(0,7,padEmit);check(!timedMiddle.NextDeadline(),"middle movement cancels hold deadline");
        timedMiddle.Reset();timedMiddle.Down(0,0,13000,padEmit);timedMiddle.Up(0,0,13040,padEmit);
        check(timedMiddle.NextDeadline()==13390,"middle deferred tap");
        timedMiddle.Reset();check(!timedMiddle.NextDeadline(),"middle cancellation clears deadline");
    }
    {
        MouseStick stick;stick.Geometry(100,100,80);
        stick.Feed(WM_POINTERDOWN,1,100,100,1000);
        check(stick.Active() && stick.Feed(WM_POINTERUP,1,100,100,1050),"stick center tap");
        stick.Feed(WM_POINTERDOWN,1,100,100,2000);
        stick.Feed(WM_POINTERUPDATE,1,120,100,2050);
        check(stick.Moving() && stick.DX()==.5 && stick.DY()==0,"stick proportional movement");
        stick.Feed(WM_POINTERDOWN,2,80,100,2060);
        check(!stick.Moving(),"stick second contact stops movement");
        stick.Feed(WM_POINTERUPDATE,1,140,100,2070);
        check(stick.Size()==120 && stick.X()==110,"stick pinch and centroid");
        stick.Feed(WM_POINTERUP,2,80,100,2080);
        stick.Feed(WM_POINTERUPDATE,1,150,100,2090);
        check(!stick.Moving() && !stick.Feed(WM_POINTERUP,1,150,100,2100),"stick edit consumes until final release");
        StickMotion stickMotion;
        auto d=stickMotion.Step(.5,0,1,16);
        check(d.x==6 && d.y==0,"stick time-scaled movement");
        stickMotion.Reset();d=stickMotion.Step(.01,0,1,16);check(d.x==0,"stick fractional accumulation");
        for(int n=0;n<9;++n) d=stickMotion.Step(.01,0,1,16);
        check(d.x==0 || d.x==1,"stick fractional step bounded");
    }
    {
        check(DecodeIndicator(true,1,L"VirtualDial")==IndicatorCommand::VirtualDial,"dial builtin decoder");
        check(NativeAction(0,true,false,1,L"VirtualDial")==EdgeAction::VirtualDial && NativeAction(2,true,false,1,L"VirtualDial")==EdgeAction::None,"dial edge master gate");
        DialConfig c;DialState dial(c);dial.Geometry({100,100},1);
        std::vector<DialEvent> dialEvents;auto emitDial=[&](DialEvent e){dialEvents.push_back(e);};
        check(DialDelta(179,-179)==2 && DialDelta(-179,179)==-2,"dial wraparound");
        check(DialIndex(90,4)==0 && DialIndex(180,4)==1,"dial selection angle");
        check(!dial.NextDeadline(900),"dial idle has no work deadline");
        dial.Down({100,100},1000,emitDial);check(dial.NextDeadline(1000)==1200,"dial long press exact deadline");
        dial.Tick(1199,emitDial);check(!dial.Menu(),"dial hold cannot fire early");
        dial.Tick(1200,emitDial);check(!dial.NextDeadline(1200),"dial hold deadline consumed");dial.Up(1210,350,emitDial);
        check(dial.Menu(),"dial center hold menu");
        dial.Down({150,100},1300,emitDial);dial.Move({100,150},emitDial);dial.Up(1320,350,emitDial);
        check(dial.Tool()==0 && dial.Menu(),"dial outer menu selection");
        dial.Down({100,100},1400,emitDial);dial.Up(1420,350,emitDial);check(!dial.Menu(),"dial confirm menu");
        dialEvents.clear();dial.Select(1);
        dial.Down({150,100},2000,emitDial);check(!dial.NextDeadline(2000),"stationary outer ring has no recognition deadline");dial.Move({100,150},emitDial);
        check(dial.NextDeadline(2010)==2035,"dial pending rotation schedules batching");dial.Up(2050,350,emitDial);
        check(dialEvents.size()==1 && dialEvents[0].kind==DialEventKind::Scroll && dialEvents[0].wheel==-720&&!dial.NextDeadline(2050),"dial continuous scroll and release clears deadline");
        dialEvents.clear();dial.Select(0);dial.Down({150,100},2100,emitDial);dial.Move({100,150},emitDial);dial.Tick(2130,emitDial);
        check(dialEvents.size()==1&&dialEvents[0].kind==DialEventKind::Rotate&&!dial.NextDeadline(2130),"dial rotation flush stops timer without release");
        dial.Up(2140,350,emitDial);
        dialEvents.clear();dial.Select(2);
        dial.Down({150,100},3000,emitDial);dial.Move({100,150},emitDial);dial.Up(3050,350,emitDial);
        check(dialEvents.size()==1 && dialEvents[0].steps==6 && dialEvents[0].direction==1,"dial quantized rotation");
        dialEvents.clear();dial.Down({100,100},4000,emitDial);dial.Up(4010,350,emitDial);
        check(dial.NextDeadline(4010)==4360,"dial deferred single tap deadline");
        dial.Down({100,100},4100,emitDial);dial.Up(4110,350,emitDial);check(dial.Menu(),"dial double tap menu");
        dial.Cancel();dial.Down({100,100},5000,emitDial);dial.Move({120,125},emitDial);dial.Up(5050,350,emitDial);
        check(dial.Center().x==120 && dial.Center().y==125,"dial inner drag");
        dialEvents.clear();dial.Select(1);dial.Down({170,125},6000,emitDial);dial.Move({120,175},emitDial);dial.BeginTwo();dial.EndTwo();dial.Tick(6100,emitDial);
        check(dialEvents.empty() && !dial.Pressed()&&!dial.NextDeadline(6100),"dial two-contact edit cancels pending rotation");
        dial.Down(dial.Center(),7000,emitDial);dial.Up(7010,350,emitDial);check(dial.NextDeadline(7010)==7360,"dial pending tap before cancel");
        dial.Cancel();check(!dial.NextDeadline(7011),"dial cancellation clears all deadlines");
    }
    {
        check(DecodeIndicator(true,1,L"Gamepad")==IndicatorCommand::Gamepad,"gamepad builtin decoder");
        check(NativeAction(0,true,false,1,L"Gamepad")==EdgeAction::Gamepad && NativeAction(2,true,false,1,L"Gamepad")==EdgeAction::None,"gamepad edge master gate");
        GamepadConfig cfg;auto& l=cfg.layouts[0];
        check(GamepadDirection(l.controls[0],90,90)==-1 && GamepadDirection(l.controls[0],90,20)==0 &&
            GamepadDirection(l.controls[0],155,20)==1,"gamepad stick directions");
        GamepadControl cross;cross.shape=GamepadShape::DPad;cross.width=cross.height=90;
        check(GamepadDirection(cross,45,10)==0 && GamepadDirection(cross,10,10)==-1 &&
            GamepadDirection(cross,80,45)==2 && GamepadDirection(cross,45,45)==-1,"gamepad dpad arms");
        l.controls[0].centerTap=DialKeys({'A'});l.controls[0].centerDouble=DialKeys({'B'});
        GamepadState state;std::vector<GamepadEvent> ev;auto emitGamepad=[&](GamepadEvent e){ev.push_back(e);};
        state.Configure(l,true,emitGamepad);
        check(!state.NextDeadline(),"virtual gamepad idle has no pending tap deadline");
        check(!GamepadOpacityWake(3000,1000,false,.45,1,.45),"settled idle opacity needs no timer");
        check(GamepadOpacityWake(1500,1000,false,1,1,.45)==3000,"opacity waits until inactivity deadline");
        check(GamepadOpacityWake(3000,1000,false,1,1,.45)==3040,"opacity animates only while changing");
        check(!GamepadOpacityWake(3000,1000,true,1,1,.45)&&GamepadOpacityWake(3000,1000,true,.45,1,.45)==3040,"held control fades to active opacity only");
        check(!GamepadOpacityWake(1500,1000,false,1,1,1),"equal idle and active opacity no timer");
        state.Down(1,1,10,10,100,emitGamepad);state.Move(1,2,10,10,emitGamepad);state.Up(1,200,emitGamepad);
        check(ev.size()==4 && ev[0].slot==1 && ev[1].kind==GamepadEventKind::Release && ev[2].slot==2 &&
            ev[3].kind==GamepadEventKind::Release,"gamepad slide release and activate");
        ev.clear();state.Down(1,1,10,10,300,emitGamepad);state.Down(2,2,10,10,310,emitGamepad);
        state.Move(1,2,10,10,emitGamepad);state.Cancel(emitGamepad);
        check(ev.size()==4 && ev[2].slot==1 && ev[3].slot==2,"gamepad independent contacts and occupied target");
        ev.clear();state.Down(1,0,90,90,1000,emitGamepad);state.Up(1,1010,emitGamepad);state.Tick(1409,emitGamepad);
        check(ev.empty()&&state.NextDeadline()==1410,"gamepad center tap defers to exact deadline");state.Tick(1410,emitGamepad);
        check(!state.NextDeadline(),"gamepad tap deadline clears after dispatch");
        check(ev.size()==1 && ev[0].kind==GamepadEventKind::CenterTap,"gamepad center single tap");
        ev.clear();state.Down(1,0,90,90,2000,emitGamepad);state.Up(1,2010,emitGamepad);state.Down(1,0,90,90,2200,emitGamepad);state.Up(1,2210,emitGamepad);
        check(ev.size()==1 && ev[0].kind==GamepadEventKind::CenterDouble,"gamepad center double tap");
        ev.clear();state.Down(1,0,90,90,3000,emitGamepad);state.Up(1,3010,emitGamepad);state.Cancel(emitGamepad);state.Tick(4000,emitGamepad);
        check(ev.empty()&&!state.NextDeadline(),"gamepad cancel pending tap and deadline");
        check(GamepadReflow(400,0,1000,100,2000,200)==1000,"gamepad work area reflow");
        GamepadLayout dedicated;dedicated.target=L"C:\\Apps\\Editor.exe";cfg.layouts.push_back(dedicated);cfg.active=1;
        check(GamepadLayoutIndex(cfg,{L"c:\\apps\\editor.exe"},true)==1 && GamepadLayoutIndex(cfg,{L"c:\\apps\\editor.exe"},false)==0,"gamepad app layout gate");
        XboxBinding test;test.mask=0x1000;test.action=DialKeys({'A'});
        XboxPoller poller;std::vector<XboxBinding> sampleBindings{test};
        std::vector<size_t> fired,revoked;
        auto feedXboxSample=[&](size_t p,XboxSample s,bool nav=false){poller.Feed(p,s,sampleBindings,true,nav,100,
            [&](size_t i,XboxEvent e){if(e.kind==XboxEventKind::Invoke)fired.push_back(i);},[&](size_t i){revoked.push_back(i);});};
        feedXboxSample(0,{true,0x1000,true});feedXboxSample(1,{true,0,true});feedXboxSample(1,{true,0x1000,true});
        check(fired.size()==1&&fired[0]==1,"xinput independent controller neutral gate");
        feedXboxSample(1,{});feedXboxSample(1,{true,0x1000,true});check(revoked.size()==1&&fired.size()==1,"xinput disconnect revokes and reconnect requires neutral");
        feedXboxSample(0,{true,0,true});feedXboxSample(0,{true,0x1000,true},true);feedXboxSample(0,{true,0x1000,true});
        check(revoked.size()==2&&fired.size()==1,"xinput navigation suppresses mappings until neutral");
        feedXboxSample(0,{true,0,true});feedXboxSample(0,{true,0x1000,true});check(fired.size()==2&&fired[1]==0,"xinput mapping resumes after neutral");
        XboxBinding a;a.mask=0x1000;a.action=DialKeys({'A'});XboxBinding ab=a;ab.mask=0x3000;
        XboxBinding hold=a;hold.mask=0x100;hold.trigger=XboxTrigger::LongPress;hold.cancelOnRelease=true;
        XboxBinding twice=a;twice.mask=0x200;twice.trigger=XboxTrigger::DoubleClick;
        std::vector<XboxBinding> binds{a,ab,hold,twice};XboxState xbox;std::vector<XboxEvent> xe;auto output=[&](XboxEvent e){xe.push_back(e);};
        auto poll=[&](uint32_t mask,uint64_t t,bool allowed=true,bool nav=false){xbox.Feed(binds,mask,true,allowed,nav,t,output);};
        check(XboxButtons(0x1000,29,30)==0x21000,"xbox trigger threshold");
        poll(0x1000,100);poll(0x1000,300);check(xe.empty(),"xbox starts blocked until neutral");
        poll(0,400);poll(0x1000,500);poll(0x3000,550);poll(0x1000,600);poll(0,700);
        check(xe.size()==1 && xe[0].binding==1,"xbox longer chord wins and suppresses prefix");
        xe.clear();poll(0x1000,1000);poll(0,1050);check(xe.size()==1 && xe[0].binding==0,"xbox short prefix tap");
        xe.clear();poll(0x100,2000);poll(0x100,2600);poll(0x100,2700);poll(0,2800);
        check(xe.size()==2 && xe[0].binding==2 && xe[1].kind==XboxEventKind::Release,"xbox hold once then release");
        xe.clear();poll(0x200,3000);poll(0,3050);poll(0x200,3200);poll(0,3250);
        check(xe.size()==1 && xe[0].binding==3,"xbox double click");
        xe.clear();poll(0x100,4000);poll(0x100,4600);poll(0x100,4700,true,true);poll(0x100,5000);
        check(xe.size()==2 && xe[1].kind==XboxEventKind::Release,"xbox navigation cancels held action");
        xe.clear();poll(0,5100);poll(0x100,5200);poll(0x100,5800);xbox.Reset(output);
        check(xe.size()==2 && xe[1].kind==XboxEventKind::Release,"xbox disconnect releases held action");
        xe.clear();poll(0x100,6000);poll(0x100,6700);check(xe.empty(),"xbox reconnect held blocked");
        poll(0,6800);poll(0x100,6900);poll(0x100,7500);poll(0x100,7600,false);
        check(xe.size()==2 && xe[1].kind==XboxEventKind::Release,"xbox unsafe context releases held action");
    }
    TouchRelay relay;
    std::vector<POINTER_TOUCH_INFO> sent;
    auto send=[&](std::span<const POINTER_TOUCH_INFO> frame){sent.assign(frame.begin(),frame.end());return true;};
    auto fail=[](std::span<const POINTER_TOUCH_INFO>){return false;};
    const auto down=POINTER_FLAG_DOWN|POINTER_FLAG_INRANGE|POINTER_FLAG_INCONTACT;
    const auto update=POINTER_FLAG_UPDATE|POINTER_FLAG_INRANGE|POINTER_FLAG_INCONTACT;
    std::array initial{touch(800,down,50),touch(900,down,80)};
    check(relay.Forward(1,initial,send)==TouchRelay::Result::Forwarded && relay.Count()==2 &&
        sent[0].pointerInfo.pointerId!=sent[1].pointerInfo.pointerId && sent[0].pressure==0 &&
        sent[0].touchMask==TOUCH_MASK_CONTACTAREA,"relay normalized unique ids");
    std::array move{touch(800,down,60)};
    check(relay.Forward(2,move,send)==TouchRelay::Result::Forwarded && sent.size()==2 &&
        sent[0].pointerInfo.pointerFlags==update,"duplicate down becomes update");
    check(relay.Forward(2,move,fail)==TouchRelay::Result::Duplicate,"frame dedup");
    move[0]=touch(800,update,70);
    check(relay.Forward(3,move,fail)==TouchRelay::Result::SendFailed,"transaction failure");
    move[0]=touch(800,POINTER_FLAG_UP,999);
    check(relay.Forward(4,move,send)==TouchRelay::Result::Forwarded && relay.Count()==1 &&
        sent[0].pointerInfo.ptPixelLocation.x==60,"up uses committed position");
    check(relay.Heartbeat(send) && sent.size()==1 && sent[0].pointerInfo.pointerFlags==update,"relay heartbeat");
    check(!relay.Cancel(fail) && relay.Count()==1,"cancel failure retains state");
    check(relay.Cancel(send) && relay.Count()==0 &&
        sent[0].pointerInfo.pointerFlags==(POINTER_FLAG_UP|POINTER_FLAG_CANCELED),"relay cancellation");
    check(RetryDelay(1)==1500 && RetryDelay(2)==3000 && RetryDelay(20)==30000,"recovery backoff");
    RelayRecovery recovery;
    check(recovery.Fail(1000,true,true) && !recovery.Ready(2500,1,true) &&
        recovery.Ready(2500,0,true) && !recovery.Ready(2500,0,false),"recovery waits for safe release");
    check(RelayCanReset(0,60000,ERROR_TIMEOUT,true) && !RelayCanReset(1,60000,ERROR_TIMEOUT,true),"idle reset guard");
    check(RelayStartAllowed(true,true,true,true,true),"relay start gates allow");
    check(!RelayStartAllowed(false,true,true,true,true) && !RelayStartAllowed(true,false,true,true,true) &&
        !RelayStartAllowed(true,true,false,true,true) && !RelayStartAllowed(true,true,true,false,true) &&
        !RelayStartAllowed(true,true,true,true,false),"all relay start gates required");
    PhysicalBinding physicalChord;physicalChord.keys={VK_CONTROL,'A'};physicalChord.action.enabled=true;physicalChord.action.command=L"Wheel";
    PhysicalChordState chordState;chordState.Configure({physicalChord});int physicalInvoked=0;
    auto physicalEmit=[&](size_t){++physicalInvoked;};
    chordState.Seed([](WORD k){return k==VK_LCONTROL;});
    chordState.Feed('A',true,false,physicalEmit);check(!physicalInvoked,"physical startup neutral");
    chordState.Feed('A',false,false,physicalEmit);chordState.Feed(VK_LCONTROL,false,false,physicalEmit);
    chordState.Feed(VK_LCONTROL,true,false,physicalEmit);chordState.Feed(VK_RCONTROL,true,false,physicalEmit);
    chordState.Feed(VK_LCONTROL,false,false,physicalEmit);chordState.Feed('A',true,true,physicalEmit);
    check(!physicalInvoked,"physical injected ignored");
    chordState.Feed('A',true,false,physicalEmit);chordState.Feed('A',true,false,physicalEmit);
    check(physicalInvoked==1,"physical normalized modifiers and repeat once");
    chordState.Feed('A',false,false,physicalEmit);chordState.Feed('A',true,false,physicalEmit);
    check(physicalInvoked==2,"physical release rearms");
    PenDedup penDedup;check(penDedup.Accept(PenGesture::Click,false,100)&&!penDedup.Accept(PenGesture::Click,true,200)&&penDedup.Accept(PenGesture::Click,true,500),"pen cross-source dedup");
    RelayMailbox mailbox;
    check(mailbox.PushPhysical(7),"physical mailbox push");
    auto physicalQueued=mailbox.Pop();check(physicalQueued&&physicalQueued->physical==7,"physical mailbox index");
    for(int i=0;i<32;++i) check(mailbox.Push(act,MultiMatch{2,MultiGesture::Tap,double(i),0}),"mailbox bounded push");
    check(!mailbox.Push(act,tap),"mailbox rejects overflow");
    for(int i=0;i<32;++i) {
        auto queued=mailbox.Pop();
        check(queued && queued->action.Valid() && queued->match.x==i,"mailbox FIFO");
    }
    check(!mailbox.Pop(),"mailbox empty");
    mailbox.Push(act,tap); mailbox.Clear();
    check(!mailbox.Pop(),"mailbox discards stale actions");
    const GesturePacket beginEdge{91,0,0,0,100,0,0}, updateEdge{91,1,0,0,100,12,0}, endEdge{91,2,0,0,100,40,0};
    auto updateLater=updateEdge;updateLater.distance=30;
    check(mailbox.PushEdge(beginEdge) && mailbox.PushEdge(updateEdge) && mailbox.PushEdge(updateLater) &&
        mailbox.PushEdge(endEdge),"edge mailbox enqueue");
    auto q1=mailbox.Pop(),q2=mailbox.Pop(),q3=mailbox.Pop();
    check(q1 && q1->edge && q1->edge->phase==0 && q2 && q2->edge && q2->edge->distance==30 &&
        q3 && q3->edge && q3->edge->phase==2 && !mailbox.Pop(),"edge updates coalesced with boundaries preserved");
    check(mailbox.Push(act,tap),"pending before terminal seal");mailbox.Seal();mailbox.Clear();
    check(mailbox.SealedAndEmpty()&&!mailbox.Push(act,tap)&&!mailbox.PushPhysical(7)&&!mailbox.PushEdge(beginEdge)&&!mailbox.Pop(),"terminal mailbox rejects every late producer even after clear");
    {
    EdgeBindings globalBindings;globalBindings.actions[0]=EdgeAction::Stage;globalBindings.actions[2]=EdgeAction::ControlCenter;
    globalBindings.actions[3]=EdgeAction::Discrete;globalBindings.actions[1]=EdgeAction::ControlCenter;
    const RECT globalScreen{0,0,1000,800};
    check(GlobalEdgeAt({1,100},globalScreen,1,false,globalBindings)==Edge::Left &&
        GlobalEdgeAt({500,799},globalScreen,1,false,globalBindings)==Edge::Bottom &&
        GlobalEdgeAt({900,1},globalScreen,1,false,globalBindings)==Edge::TopRight &&
        !GlobalEdgeAt({500,1},globalScreen,1,false,globalBindings),"global edge geometry");
    auto excluded=globalBindings;excluded.actions[2]=EdgeAction::Overview;
    check(GlobalEdgeAt({500,799},globalScreen,1,false,excluded)==Edge::Bottom,"overview bottom route");
    check(!GlobalEdgeAt({900,1},globalScreen,1,false,globalBindings,OriginKind::OwnWindow) &&
        !GlobalEdgeAt({1,100},globalScreen,1,false,globalBindings,OriginKind::Unknown),"own and unknown origin excluded");
    GlobalEdgeSequence global;global.Configure(globalBindings,false);
    std::vector<GesturePacket> edgePackets;
    auto edgeEmit=[&](GesturePacket packet){edgePackets.push_back(packet);};
    std::array edgeFrame{touch(555,down,1)};
    check(global.Reserve(edgeFrame,0,globalScreen,1,1000),"reserve edge down");
    global.Frame(1,edgeFrame,1000,edgeEmit);
    edgeFrame[0]=touch(555,update,60);
    global.Frame(2,edgeFrame,1100,edgeEmit);global.Frame(2,edgeFrame,1100,edgeEmit);
    check(edgePackets.size()==2 && edgePackets.front().phase==0,"global edge duplicate ignored");
    edgeFrame[0]=touch(555,POINTER_FLAG_UP,70);global.Frame(3,edgeFrame,1120,edgeEmit);
    check(edgePackets.back().phase==2,"global edge release");
    edgePackets.clear();edgeFrame[0]=touch(556,down,1);
    check(global.Reserve(edgeFrame,0,globalScreen,1,2000),"second edge reserve");
    global.Frame(4,edgeFrame,2000,edgeEmit);edgeFrame[0]=touch(556,update,60);global.Frame(5,edgeFrame,2100,edgeEmit);
    edgeFrame[0]=touch(557,down,40);global.Frame(6,edgeFrame,2110,edgeEmit);
    check(!edgePackets.empty() && edgePackets.back().phase==3,"second contact cancels edge");
    edgePackets.clear();edgeFrame[0]=touch(558,down,900);edgeFrame[0].pointerInfo.ptPixelLocation.y=1;
    check(!global.Reserve(edgeFrame,0,globalScreen,1,3000) && global.Active(),"top observed but not reserved");
    global.Frame(7,edgeFrame,3000,edgeEmit);
    edgeFrame[0]=touch(558,update,900);edgeFrame[0].pointerInfo.ptPixelLocation.y=12;
    global.Frame(8,edgeFrame,3050,edgeEmit);
    check(edgePackets.empty(),"global top 12 DIP threshold");
    edgeFrame[0].pointerInfo.ptPixelLocation.y=13;
    global.Frame(9,edgeFrame,3060,edgeEmit);
    check(edgePackets.size()==2 && edgePackets[0].edge==1 && edgePackets[0].phase==0,"top begin at threshold");
    edgeFrame[0].pointerInfo.ptPixelLocation.y=-1;
    global.Frame(10,edgeFrame,3070,edgeEmit);
    check(edgePackets.back().phase==3 && !global.Active(),"cross-monitor cancellation");
    }
    {
        ContactRelease contacts;
        const std::array<UINT32,2> known{800,900};
        check(contacts.Capture(known),"capture known physical contacts");
        check(!contacts.Poll([](UINT32 id){return id==800?ContactState::Released:ContactState::Unknown;}) &&
            contacts.Pending()==1,"missing pointer info not release");
        check(!contacts.Poll([](UINT32){return ContactState::Active;}),"stale active contact blocks");
        check(contacts.Poll([](UINT32){return ContactState::Released;}) && !contacts.Pending(),"terminal evidence clears contacts");
        check(ClassifyContact(false,POINTER_FLAG_UP)==ContactState::Unknown &&
            ClassifyContact(true,POINTER_FLAG_INCONTACT)==ContactState::Active &&
            ClassifyContact(true,POINTER_FLAG_UP)==ContactState::Released,"contact classification");
        ReleasePermit permit{1000,true};
        check(permit.Fresh(1000) && permit.Fresh(6000) && !permit.Fresh(6001) &&
            !permit.Fresh(999) && !ReleasePermit{}.Fresh(1000),"manual acknowledgement expiry");
        check(RecoveryMayRegister(true,true,true,true,true) && !RecoveryMayRegister(false,true,true,true,true) &&
            !RecoveryMayRegister(true,false,true,true,true) && !RecoveryMayRegister(true,true,false,true,true) &&
            !RecoveryMayRegister(true,true,true,false,true) && !RecoveryMayRegister(true,true,true,true,false),"restart safety conditions");
        const std::array<UINT32,1> invalidContact{0};
        check(!contacts.Capture(invalidContact)&&contacts.Pending()==0&&!contacts.Poll([](UINT32){return ContactState::Released;}),
            "empty pending count after invalid capture does not establish release");
    }
    RelayThread worker;
    check(worker.Status()==RelayThreadStatus::Idle && !worker.Pop() && !worker.ContactsReleased(),"worker initially inactive without proof of release");
    check(ShouldRestoreTaskbar(ABS_AUTOHIDE|ABS_ALWAYSONTOP,ABS_ALWAYSONTOP) &&
        !ShouldRestoreTaskbar(ABS_AUTOHIDE|ABS_ALWAYSONTOP,0) &&
        !ShouldRestoreTaskbar(ABS_AUTOHIDE,ABS_AUTOHIDE),"taskbar restore only owned state");
    {
        RelaySession overflow;overflow.Configure(options);check(overflow.Resume(true),"overflow fixture start");
        std::array<POINTER_TOUCH_INFO,1> frame{};
        for(UINT32 i=1;i<=256;++i){frame[0]=touch(i,down,20);check(overflow.Frame(i,frame,1,1000+i,true,true,send,dispatchMulti),"bounded physical tracking");}
        frame[0]=touch(257,down,20);
        check(!overflow.Frame(257,frame,1,1300,true,true,send,dispatchMulti)&&!overflow.PhysicalTrackingValid()&&overflow.Paused()&&overflow.PhysicalCount()==256,"physical tracking overflow is a sticky fault");
        check(!overflow.Resume(true),"invalid physical history cannot resume");
    }
    RelaySession rs;
    rs.Configure(options); check(rs.Resume(true),"relay session start");
    dispatched.clear();
    std::array one{touch(10,down,20)};
    check(rs.Frame(1,one,1,1000,true,true,send,dispatchMulti) && rs.InjectedCount()==0,"reserved sequence");
    one[0]=touch(11,down,40);
    check(rs.Frame(2,one,1,1010,true,false,send,dispatchMulti) && rs.InjectedCount()==0,"reservation latched");
    std::array ends{touch(10,POINTER_FLAG_UP,20),touch(11,POINTER_FLAG_UP,40)};
    rs.Frame(3,ends,1,1060,true,false,send,dispatchMulti);
    check(rs.PhysicalCount()==0 && dispatched.empty(),"reserved ends without action");
    rs.SuppressRecognition();
    one[0]=touch(20,down,20);
    rs.Frame(40,one,1,1200,true,false,send,dispatchMulti);
    check(rs.InjectedCount()==1,"observed top still forwards");
    rs.Tick(1450,true,dispatchMulti);
    one[0]=touch(20,POINTER_FLAG_UP,20);rs.Frame(41,one,1,1460,true,false,send,dispatchMulti);
    check(dispatched.empty() && !rs.PhysicalCount() && !rs.InjectedCount(),"observed top suppresses competing action");
    one[0]=touch(12,down,20);rs.Frame(4,one,1,2000,true,false,send,dispatchMulti);
    one[0]=touch(12,update,30);
    check(!rs.Frame(5,one,1,2050,true,false,fail,dispatchMulti) && rs.Paused(),"failed forward pauses");
    rs.Tick(2400,true,dispatchMulti);
    check(dispatched.empty(),"failed forwarding cannot trigger recognition");
    one[0]=touch(12,POINTER_FLAG_UP,30);rs.Frame(6,one,1,2100,true,false,send,dispatchMulti);
    check(rs.RecoveryReady(3550,true) && !rs.Resume(true),"retained injected contact blocks resume");
    check(rs.Pause(true,send) && rs.Resume(true),"successful cleanup allows explicit resume");
    AdjacentOrder adjacent;
    auto tile=[](UINT_PTR handle,DWORD pid){return touchtoys::shell::Tile{reinterpret_cast<HWND>(handle),pid,L"test"};};
    auto a=tile(1,11),c=tile(2,22),d=tile(3,33);
    check(adjacent.Select({{a},{c},{d}},a.hwnd,1)==c.hwnd,"adjacent next");
    check(adjacent.Select({{d},{c},{a}},c.hwnd,1)==d.hwnd,"stable order despite Z-order");
    check(adjacent.Select({{a},{c},{d}},a.hwnd,-1)==d.hwnd,"adjacent wraps");
    check(adjacent.Select({{d},{a}},a.hwnd,1)==d.hwnd,"remove closed window");
    check(adjacent.Select({{a}},a.hwnd,1)==nullptr,"single window no switch");
    std::printf("EdgeTracker failures: %d\n",failures); return failures?1:0;
}
