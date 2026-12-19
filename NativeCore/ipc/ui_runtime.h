#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <mutex>
#include <memory>
#include <optional>
#include <cstdint>
#include <atomic>
#include <string>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <array>
#include "../input/raw_presentation_contacts.h"
namespace touchtoys::app {struct GamepadEditCommit;struct TabletSelectionCommit;struct TabletModeCommit;}
namespace touchtoys::ipc {
enum class UiRuntimeOp:uint32_t {QueryDial=4,ShowDial=5,HideDial=6,QueryOverlays=7,BallOff=8,BallOn=9,ArkOff=10,ArkOn=11,PadOff=12,PadOn=13,GamepadOff=14,GamepadOn=15,QueryAudio=16,Unmute=17,Mute=18,QuerySystemSwitches=19,QueryBrightness=20,QueryMedia=21,MediaSnapshot=22,MediaPrevious=23,MediaToggle=24,MediaNext=25,MediaRelease=26,SubscribeCenter=27,UnsubscribeCenter=28,TakeCenterEvents=29,QueryBallPresentation=30,AcquireBallPresentation=31,BallPointer=32,ReadBallVisual=33,QueryDialPresentation=34,AcquireDialPresentation=35,DialPointer=36,ReadDialVisual=37,QueryPadPresentation=38,AcquirePadPresentation=39,PadPointer=40,ReadPadVisual=41,QueryArkPresentation=42,AcquireArkPresentation=43,ArkPointer=44,ReadArkVisual=45,QueueCenterDialShow=46,QueueCenterDialHide=47,QueryCenterDialHandoff=48,QueryGamepadPresentation=49,AcquireGamepadPresentation=50,GamepadPointer=51,ReadGamepadVisual=52,QueryGamepadNodes=53,RegisterGamepadWindows=54,QueryGamepadTransition=55,AcknowledgeGamepadRelease=56,ObserveGamepadWindows=57,ReserveBallGlass=58,ObserveBallGlass=59,ObserveDialGlass=60,ObserveArkGlass=61,ObservePadGlass=62,ObserveGamepadGlass=63,AcquireSharedBackdrop=64,ObserveSharedBackdrop=65,ResumeGamepadShared=66,ObserveRoleSharedBackdrop=67,ObserveCaptureInventory=68,ObserveSharedAttempt=69,QuerySettingsRuntime=70,BeginGamepadEdit=71,CommitGamepadEdit=72,CancelGamepadEdit=73,BeginPhysicalRecording=74,TakePhysicalRecording=75,EndPhysicalRecording=76,QueryTabletRuntime=77,BeginTabletScan=78,ReadTabletScan=79,EndTabletScan=80,CommitTabletSelection=81,BeginTabletVerification=82,ReadTabletVerification=83,EndTabletVerification=84,SetTabletVolumeMode=85,Volume0=100,Volume100=200,Brightness0=300,Brightness100=400};
inline bool IsUiRuntimeOp(uint32_t v) noexcept{return (v>=4&&v<=85)||(v>=100&&v<=200)||(v>=300&&v<=400);}
inline bool IsPresentationAcquireOp(uint32_t op)noexcept{return op==31||op==35||op==39||op==43||op==50;}
struct SharedAcquireProof {uint64_t legacy{},mode{},role{};};
inline constexpr size_t SharedAcquireSize=25;
inline std::optional<SharedAcquireProof> DecodeSharedAcquire(std::string_view body)noexcept{
    if(body.size()!=SharedAcquireSize||uint8_t(body[0])!=2)return {};
    SharedAcquireProof proof{};std::memcpy(&proof.legacy,body.data()+1,8);
    std::memcpy(&proof.mode,body.data()+9,8);std::memcpy(&proof.role,body.data()+17,8);
    const auto valid=[](uint64_t h){return h&&h<=UINTPTR_MAX&&h<=INT64_MAX;};
    if(!valid(proof.legacy)||!valid(proof.mode)||!valid(proof.role)||proof.legacy==proof.mode||proof.legacy==proof.role||proof.mode==proof.role)return {};
    return proof;
}
inline bool IsOverlayWriteOp(uint32_t v)noexcept{return v>=8&&v<=15;}
inline unsigned OverlayComponent(UiRuntimeOp op)noexcept{return (uint32_t(op)-8)/2;}
inline bool OverlayDesired(UiRuntimeOp op)noexcept{return (uint32_t(op)&1)!=0;}
inline bool IsAudioOp(UiRuntimeOp op)noexcept{auto v=uint32_t(op);return (v>=16&&v<=18)||(v>=100&&v<=200);}
inline bool IsBrightnessOp(UiRuntimeOp op)noexcept{auto v=uint32_t(op);return v==20||(v>=300&&v<=400);}
inline bool IsMediaOp(UiRuntimeOp op)noexcept{return uint32_t(op)>=22&&uint32_t(op)<=26;}
inline bool MediaNeedsToken(uint32_t op)noexcept{return op>=23&&op<=26;}
inline bool IsCenterEventOp(UiRuntimeOp op)noexcept{return uint32_t(op)>=27&&uint32_t(op)<=29;}
inline bool CenterEventNeedsToken(uint32_t op)noexcept{return op==28||op==29;}
inline bool IsDeferredUiOp(UiRuntimeOp op)noexcept{return IsBrightnessOp(op)||op==UiRuntimeOp::QueryMedia||IsMediaOp(op);}
struct UiRuntimeReply {
    uint8_t state{};
    GUID token{};
    std::string title;
    // Internal owner-to-worker handoff. Never serialized to a pipe reply.
    std::shared_ptr<const app::GamepadEditCommit> gamepadEdit;
    std::shared_ptr<const app::TabletSelectionCommit> tabletSelection;
    std::shared_ptr<const app::TabletModeCommit> tabletMode;
    UiRuntimeReply()=default;
    UiRuntimeReply(uint8_t value):state(value){}
};
enum class TabletReaderRuntime:uint8_t{NotRequested,NotStarted,Connected,Disconnected,Error};
// Stable wire enum independent of internal helper enum order.
enum class TabletLeaseRuntime:uint8_t{Idle,Starting,Ready,Blocked,Stopping,Restored,Failed,RestoreUnknown};
inline bool ValidTabletVerificationReply(UiRuntimeOp op,const UiRuntimeReply& reply)noexcept{
    const bool empty=InlineIsEqualGUID(reply.token,GUID{})!=FALSE;
    if(reply.gamepadEdit||reply.tabletSelection||reply.tabletMode||reply.state!=1)return false;
    if(op==UiRuntimeOp::BeginTabletVerification)return !empty&&reply.title.empty();
    if(op==UiRuntimeOp::EndTabletVerification)return empty&&reply.title.empty();
    if(op!=UiRuntimeOp::ReadTabletVerification||!empty||reply.title.size()!=12)return false;
    const auto b=[&](size_t i){return uint8_t(reply.title[i]);};
    // state, failure, step, mask, warmup, coverage, last gesture, cleanup, reports u32.
    return b(0)<=4&&b(1)<=6&&b(2)<=15&&b(3)<=7&&b(4)<=7&&b(5)<=1&&b(6)<=15&&b(7)<=2&&
        (b(0)==2?b(2)==15:b(2)<15)&&(b(0)<2?b(1)==0&&b(7)==0:true)&&
        (b(7)==0||b(0)>=2);
}
inline bool ValidTabletScanReply(UiRuntimeOp op,const UiRuntimeReply& reply)noexcept{
    const bool empty=InlineIsEqualGUID(reply.token,GUID{})!=FALSE;
    if(reply.gamepadEdit||reply.tabletSelection||reply.tabletMode)return false;
    if(op==UiRuntimeOp::BeginTabletScan)return reply.state==1&&!empty&&reply.title.empty();
    if(op==UiRuntimeOp::EndTabletScan)return reply.state==1&&empty&&reply.title.empty();
    if(op!=UiRuntimeOp::ReadTabletScan||!empty)return false;
    if(reply.state==1||reply.state==3)return reply.title.empty();
    return reply.state==2&&reply.title.size()>=2&&reply.title.size()<=262144&&reply.title.front()=='['&&reply.title.back()==']';
}
inline bool ValidTabletRuntimeReply(const UiRuntimeReply& reply)noexcept{
    if(reply.state!=1||reply.title.size()!=7||reply.gamepadEdit||reply.tabletSelection||reply.tabletMode||!InlineIsEqualGUID(reply.token,GUID{}))return false;
    const auto reader=uint8_t(reply.title[0]),lease=uint8_t(reply.title[1]),flags=uint8_t(reply.title[2]);
    uint32_t error{};std::memcpy(&error,reply.title.data()+3,4);
    return reader<=4&&lease<=7&&(flags&~0x1fu)==0&&
        bool(flags&1)==(reader!=0)&&bool(error)==(reader==4);
}
inline UiRuntimeReply TabletRuntimeReply(TabletReaderRuntime reader,TabletLeaseRuntime lease,uint8_t flags,uint32_t error){
    UiRuntimeReply reply(1);reply.title.resize(7);
    reply.title[0]=char(reader);reply.title[1]=char(lease);reply.title[2]=char(flags);
    std::memcpy(reply.title.data()+3,&error,4);return reply;
}
inline bool ValidRecordingReply(UiRuntimeOp op,const UiRuntimeReply& reply)noexcept{
    const bool empty=InlineIsEqualGUID(reply.token,GUID{})!=FALSE;
    if(reply.gamepadEdit||reply.tabletSelection||reply.tabletMode)return false;
    if(op==UiRuntimeOp::BeginPhysicalRecording)return reply.state==1&&!empty&&reply.title.empty();
    if(op==UiRuntimeOp::EndPhysicalRecording)return reply.state==1&&empty&&reply.title.empty();
    if(op!=UiRuntimeOp::TakePhysicalRecording||!empty||(reply.state!=1&&reply.state!=2)||reply.title.size()>128||reply.title.size()%4)return false;
    for(size_t i=0;i<reply.title.size();i+=4){
        uint32_t value{};std::memcpy(&value,reply.title.data()+i,4);
        if(reply.state==1?!(value>0&&value<256)&&!(value>=0x201&&value<=0x203):!value||(value&~0x3f3ffu))return false;
    }
    return true;
}
inline bool ValidMediaReply(UiRuntimeOp op,const UiRuntimeReply& reply)noexcept{
    if(op==UiRuntimeOp::MediaSnapshot)
        return reply.title.size()<=2048&&((reply.state==0&&InlineIsEqualGUID(reply.token,GUID{})&&reply.title.empty())||
            (reply.state>=16&&reply.state<=31&&!InlineIsEqualGUID(reply.token,GUID{})));
    return reply.state<=1&&reply.title.empty()&&InlineIsEqualGUID(reply.token,GUID{});
}
inline bool ValidCenterEventReply(UiRuntimeOp op,const UiRuntimeReply& reply)noexcept{
    if(!reply.title.empty())return false;
    if(op==UiRuntimeOp::SubscribeCenter)return reply.state==1&&!InlineIsEqualGUID(reply.token,GUID{});
    return InlineIsEqualGUID(reply.token,GUID{})&&reply.state<=(op==UiRuntimeOp::TakeCenterEvents?7:1);
}
inline UiRuntimeReply BallPresentationReply(POINT center,bool enabled,bool visible,bool wheel,bool leased){
    UiRuntimeReply reply(uint8_t((enabled?1:0)|(visible?2:0)|(wheel?4:0)|(leased?8:0)));
    // Fixed two signed 32-bit screen coordinates (Windows little-endian).
    // Reuse the bounded runtime reply payload; never interpret as media text.
    static_assert(sizeof(LONG)==4);
    reply.title.append(reinterpret_cast<const char*>(&center.x),4);
    reply.title.append(reinterpret_cast<const char*>(&center.y),4);
    return reply;
}
inline bool ValidBallPresentationReply(const UiRuntimeReply& reply)noexcept{
    return reply.title.size()==8&&InlineIsEqualGUID(reply.token,GUID{})&&reply.state<=15&&
        (!(reply.state&4)||(reply.state&2))&&(!(reply.state&8)||!(reply.state&2));
}
inline bool ValidBallGrantReply(const UiRuntimeReply& reply)noexcept{
    return reply.state==9&&reply.title.size()==8&&!InlineIsEqualGUID(reply.token,GUID{});
}
inline bool IsBallVisualOp(UiRuntimeOp op)noexcept{return op==UiRuntimeOp::BallPointer||op==UiRuntimeOp::ReadBallVisual;}
enum class BallPointerPhase:uint32_t{Down=1,Move=2,Up=3,Cancel=4,TwoBegin=5,TwoMove=6,TwoEnd=7};
struct BallPointerSample{uint32_t phase,sequence;int32_t x,y;};
static_assert(sizeof(BallPointerSample)==16);
inline std::optional<BallPointerSample> DecodeBallPointer(std::string_view body)noexcept{
    if(body.size()!=sizeof(BallPointerSample))return {};
    BallPointerSample sample{};std::memcpy(&sample,body.data(),sizeof(sample));
    if(sample.phase<1||sample.phase>7||!sample.sequence||sample.x < -1000000||sample.x>1000000||sample.y < -1000000||sample.y>1000000)return {};
    return sample;
}
inline UiRuntimeReply BallVisualReply(POINT center,bool pressed,bool moving,bool wheel,int selected){
    UiRuntimeReply reply(uint8_t((pressed?1:0)|(moving?2:0)|(wheel?4:0)));
    reply.title.append(reinterpret_cast<const char*>(&center.x),4);
    reply.title.append(reinterpret_cast<const char*>(&center.y),4);
    reply.title.push_back(char(selected+1));
    return reply;
}
inline bool ValidBallVisualReply(const UiRuntimeReply& reply)noexcept{
    if(reply.state>7||reply.title.size()!=9||!InlineIsEqualGUID(reply.token,GUID{}))return false;
    unsigned selected=uint8_t(reply.title[8]);
    return selected<=8&&(!selected||(reply.state&4))&&(!(reply.state&2)||(reply.state&1));
}
inline UiRuntimeReply DialPresentationReply(POINT center,bool enabled,bool visible,bool menu,int tool,bool leased=false){
    UiRuntimeReply reply(uint8_t((enabled?1:0)|(visible?2:0)|(menu?4:0)|(leased?8:0)));
    int32_t selected=tool;
    reply.title.append(reinterpret_cast<const char*>(&center.x),4);
    reply.title.append(reinterpret_cast<const char*>(&center.y),4);
    reply.title.append(reinterpret_cast<const char*>(&selected),4);
    return reply;
}
inline bool ValidDialPresentationReply(const UiRuntimeReply& reply)noexcept{
    if(reply.title.size()!=12||reply.state>15||!InlineIsEqualGUID(reply.token,GUID{})||
        ((reply.state&2)&&!(reply.state&1))||((reply.state&4)&&!(reply.state&2))||
        ((reply.state&8)&&((reply.state&7)!=1)))return false;
    int32_t selected{};std::memcpy(&selected,reply.title.data()+8,4);
    return selected>=0&&selected<=4095;
}
inline bool ValidDialGrantReply(const UiRuntimeReply& reply)noexcept{
    if(reply.state!=9||InlineIsEqualGUID(reply.token,GUID{})||reply.title.size()!=12)return false;
    int32_t tool{};std::memcpy(&tool,reply.title.data()+8,4);return tool>=0&&tool<=4095;
}
inline bool IsDialVisualOp(UiRuntimeOp op)noexcept{return op==UiRuntimeOp::DialPointer||op==UiRuntimeOp::ReadDialVisual;}
inline UiRuntimeReply DialVisualReply(POINT center,bool pressed,bool inner,bool moving,bool menu,int tool,double angle){
    UiRuntimeReply reply(uint8_t((pressed?1:0)|(inner?2:0)|(moving?4:0)|(menu?8:0)));
    const int32_t index=tool, milli=int32_t(std::lround(angle*1000));
    for(const auto value:{int32_t(center.x),int32_t(center.y),index,milli})
        reply.title.append(reinterpret_cast<const char*>(&value),4);
    return reply;
}
inline bool ValidDialVisualReply(const UiRuntimeReply& reply)noexcept{
    if(reply.state>15||reply.title.size()!=16||!InlineIsEqualGUID(reply.token,GUID{})||((reply.state&6)&&!(reply.state&1)))return false;
    int32_t tool{},angle{};std::memcpy(&tool,reply.title.data()+8,4);std::memcpy(&angle,reply.title.data()+12,4);
    return tool>=0&&tool<=4095&&angle>=-180000&&angle<=180000;
}
inline bool IsPadVisualOp(UiRuntimeOp op)noexcept{return op==UiRuntimeOp::PadPointer||op==UiRuntimeOp::ReadPadVisual;}
inline UiRuntimeReply PadPresentationReply(POINT p,double width,double height,bool enabled,bool visible,bool leased){
    UiRuntimeReply r(uint8_t((enabled?1:0)|(visible?2:0)|(leased?8:0)));
    for(auto v:{int32_t(p.x),int32_t(p.y),int32_t(std::lround(width*1000)),int32_t(std::lround(height*1000))})
        r.title.append(reinterpret_cast<const char*>(&v),4);
    return r;
}
inline bool ValidPadGeometry(std::string_view s)noexcept{
    if(s.size()<16)return false;
    int32_t v[4]{};std::memcpy(v,s.data(),16);
    return v[0]>=-1000000&&v[0]<=1000000&&v[1]>=-1000000&&v[1]<=1000000&&
        v[2]>=180000&&v[2]<=900000&&v[3]>=140000&&v[3]<=700000;
}
inline bool ValidPadPresentationReply(const UiRuntimeReply& r)noexcept{
    return r.title.size()==16&&ValidPadGeometry(r.title)&&InlineIsEqualGUID(r.token,GUID{})&&
        (r.state==0||r.state==1||r.state==3||r.state==9);
}
inline bool ValidPadGrantReply(const UiRuntimeReply& r)noexcept{
    return r.state==9&&r.title.size()==16&&ValidPadGeometry(r.title)&&!InlineIsEqualGUID(r.token,GUID{});
}
inline UiRuntimeReply PadVisualReply(POINT p,double w,double h,size_t count,bool left,bool right,bool middle,bool geometry){
    auto r=PadPresentationReply(p,w,h,false,false,false);
    r.state=uint8_t((left?1:0)|(right?2:0)|(middle?4:0)|(geometry?8:0));
    r.title.push_back(char(count));return r;
}
inline bool ValidPadVisualReply(const UiRuntimeReply& r)noexcept{
    if(r.state>15||r.title.size()!=17||!ValidPadGeometry(r.title)||!InlineIsEqualGUID(r.token,GUID{}))return false;
    auto count=uint8_t(r.title[16]);
    return count<=8&&(count||!r.state)&&(!(r.state&8)||!(r.state&7));
}
inline bool IsArkVisualOp(UiRuntimeOp op)noexcept{return op==UiRuntimeOp::ArkPointer||op==UiRuntimeOp::ReadArkVisual;}
struct ArkPointerSample {int32_t slot;BallPointerSample pointer;};
static_assert(sizeof(ArkPointerSample)==20);
inline std::optional<ArkPointerSample> DecodeArkPointer(std::string_view body)noexcept{
    if(body.size()!=20)return {};
    ArkPointerSample s{};std::memcpy(&s.slot,body.data(),4);
    auto pointer=DecodeBallPointer(body.substr(4));
    if(!pointer||s.slot< -1||s.slot>=128)return {};
    s.pointer=*pointer;return s;
}
template<class T> inline void ArkAppend(std::string& body,T value){body.append(reinterpret_cast<const char*>(&value),sizeof(value));}
inline bool ArkPointValid(std::string_view body,size_t offset)noexcept{
    if(body.size()<offset+8)return false;
    int32_t x{},y{};std::memcpy(&x,body.data()+offset,4);std::memcpy(&y,body.data()+offset+4,4);
    return x>=-1000000&&x<=1000000&&y>=-1000000&&y<=1000000;
}
inline UiRuntimeReply ArkPresentationReply(POINT p,size_t count,bool enabled,bool visible,bool leased){
    UiRuntimeReply r(uint8_t((enabled?1:0)|(visible?2:0)|(leased?8:0)));
    ArkAppend(r.title,int32_t(p.x));ArkAppend(r.title,int32_t(p.y));ArkAppend(r.title,uint16_t(count));return r;
}
inline bool ValidArkHeader(const UiRuntimeReply& r)noexcept{
    if(r.title.size()!=10||!ArkPointValid(r.title,0))return false;
    uint16_t count{};std::memcpy(&count,r.title.data()+8,2);return count<=128;
}
inline bool ValidArkPresentationReply(const UiRuntimeReply& r)noexcept{
    return ValidArkHeader(r)&&InlineIsEqualGUID(r.token,GUID{})&&(r.state==0||r.state==1||r.state==3||r.state==9);
}
inline bool ValidArkGrantReply(const UiRuntimeReply& r)noexcept{
    return ValidArkHeader(r)&&r.state==9&&!InlineIsEqualGUID(r.token,GUID{});
}
inline bool ValidArkVisualReply(const UiRuntimeReply& r)noexcept{
    if(r.state>7||!InlineIsEqualGUID(r.token,GUID{})||r.title.size()<14||!ArkPointValid(r.title,0))return false;
    uint16_t count{};int16_t pressed{},held{};
    std::memcpy(&count,r.title.data()+8,2);std::memcpy(&pressed,r.title.data()+10,2);std::memcpy(&held,r.title.data()+12,2);
    if(count>128||r.title.size()!=14+size_t(count)*9||pressed< -2||pressed>=int(count)||held< -1||held>=int(count))return false;
    for(size_t i=0;i<count;i++){
        size_t offset=14+9*i;auto flags=uint8_t(r.title[offset+8]);
        if(!ArkPointValid(r.title,offset)||flags>3||bool(flags&2)!=bool((r.state&3)||(flags&1)))return false;
        if(int(i)==held&&!(flags&2))return false;
    }
    return true;
}
inline bool IsGamepadVisualOp(UiRuntimeOp op)noexcept{return op==UiRuntimeOp::GamepadPointer||op==UiRuntimeOp::ReadGamepadVisual;}
struct GamepadPointerSample{int32_t slot;input::RawPresentationSample pointer;uint32_t generation=1;};
static_assert(sizeof(GamepadPointerSample)==28);
inline std::optional<GamepadPointerSample> DecodeGamepadPointer(std::string_view body)noexcept{
    if(body.size()!=sizeof(GamepadPointerSample))return {};
    GamepadPointerSample s{};std::memcpy(&s.slot,body.data(),4);
    auto raw=input::DecodeRawPresentationSample(body.substr(4,20));
    std::memcpy(&s.generation,body.data()+24,4);
    if(!raw||!s.generation||(raw->phase==4?s.slot!=-1:s.slot<0||s.slot>=128))return {};
    s.pointer=*raw;return s;
}
inline bool ValidGamepadBatchSize(size_t bytes)noexcept{
    return bytes>=28&&bytes<=8*28&&bytes%28==0;
}
template<class Apply> bool ApplyGamepadBatch(std::string_view body,Apply apply){
    if(!ValidGamepadBatchSize(body.size()))return false;
    uint32_t prior=0,generation=0;
    for(size_t i=0;i<body.size();i+=28){
        auto s=DecodeGamepadPointer(body.substr(i,28));
        if(!s||(i&&(prior==UINT32_MAX||s->pointer.sequence!=prior+1||s->generation!=generation))||
            (s->pointer.phase==4&&i+28!=body.size()))return false;
        prior=s->pointer.sequence;generation=s->generation;
    }
    for(size_t i=0;i<body.size();i+=28)if(!apply(*DecodeGamepadPointer(body.substr(i,28))))return false;
    return true;
}
inline UiRuntimeReply GamepadPresentationReply(size_t layout,size_t count,bool enabled,bool visible,bool leased){
    UiRuntimeReply r(uint8_t((enabled?1:0)|(visible?2:0)|(leased?8:0)));
    ArkAppend(r.title,uint16_t(layout));ArkAppend(r.title,uint16_t(count));return r;
}
inline bool ValidGamepadHeader(const UiRuntimeReply& r)noexcept{
    if(r.title.size()<4)return false;
    uint16_t count{};std::memcpy(&count,r.title.data()+2,2);return count>=1&&count<=128;
}
inline bool ValidGamepadPresentationReply(const UiRuntimeReply& r)noexcept{
    return r.title.size()==4&&ValidGamepadHeader(r)&&InlineIsEqualGUID(r.token,GUID{})&&(r.state==0||r.state==1||r.state==3||r.state==9);
}
inline bool ValidGamepadGrantReply(const UiRuntimeReply& r)noexcept{
    return r.title.size()==4&&ValidGamepadHeader(r)&&r.state==9&&!InlineIsEqualGUID(r.token,GUID{});
}
inline bool ValidGamepadVisualReply(const UiRuntimeReply& r)noexcept{
    if(r.state||!ValidGamepadHeader(r)||!InlineIsEqualGUID(r.token,GUID{}))return false;
    uint16_t count{};std::memcpy(&count,r.title.data()+2,2);
    if(r.title.size()!=4+size_t(count)*26)return false;
    for(size_t i=0;i<count;i++){
        size_t at=4+26*i;int32_t v[6]{};std::memcpy(v,r.title.data()+at,24);
        const auto dir=uint8_t(r.title[at+24]),pressed=uint8_t(r.title[at+25]);
        if(!ArkPointValid(r.title,at)||v[2]<=0||v[2]>4800||v[3]<=0||v[3]>4800||
            std::abs(int64_t(v[4]))>168000||std::abs(int64_t(v[5]))>168000||dir>8||pressed>1||(!pressed&&(dir||v[4]||v[5])))return false;
    }
    return true;
}
// Inventory refers to the current physical native window set, not an
// inferred list of configured controls. All fields are fixed-width LE.
inline UiRuntimeReply GamepadNodesReply(size_t layout,size_t count,bool enabled,bool visible,bool leased){
    return GamepadPresentationReply(layout,count,enabled,visible,leased);
}
inline void AppendGamepadNode(UiRuntimeReply& r,uint8_t role,uint16_t configIndex,uint16_t nativeIndex,RECT rect,double scale){
    r.title.push_back(char(role));ArkAppend(r.title,configIndex);ArkAppend(r.title,nativeIndex);
    for(int32_t v:{int32_t(rect.left),int32_t(rect.top),int32_t(rect.right-rect.left),int32_t(rect.bottom-rect.top),int32_t(std::lround(scale*1000))})ArkAppend(r.title,v);
}
inline bool ValidGamepadNodesReply(const UiRuntimeReply& r)noexcept{
    if(!ValidGamepadHeader(r)||!InlineIsEqualGUID(r.token,GUID{})||(r.state!=1&&r.state!=3&&r.state!=9))return false;
    uint16_t count{};std::memcpy(&count,r.title.data()+2,2);
    if(r.title.size()!=4+size_t(count)*25)return false;
    unsigned controls=0;bool selector=false,shield=false;int previousNative=-1,previousShield=-1;
    for(size_t i=0;i<count;++i){
        size_t at=4+25*i;const auto role=uint8_t(r.title[at]);uint16_t cfg{},native{};
        std::memcpy(&cfg,r.title.data()+at+1,2);std::memcpy(&native,r.title.data()+at+3,2);
        int32_t v[5]{};std::memcpy(v,r.title.data()+at+5,20);
        if(!ArkPointValid(r.title,at+5)||v[2]<=0||v[3]<=0||v[4]<500||v[4]>8000||native<=previousNative)return false;
        if(role==0){if(selector||shield||cfg!=controls||native!=controls)return false;++controls;}
        else if(role==1){if(!controls||selector||shield||cfg||native!=controls)return false;selector=true;}
        else if(role==2){if(!controls||cfg<=previousShield||unsigned(native)!=controls+(selector?1u:0u)+cfg)return false;shield=true;previousShield=cfg;}
        else return false;
        if(v[2]>(role==2?30720:4800)||v[3]>(role==2?17280:4800))return false;
        previousNative=native;
    }
    return controls>0;
}
struct GamepadReleaseWire{uint32_t generation{};uint16_t next{};uint64_t deadline{};};
inline std::optional<GamepadReleaseWire> DecodeGamepadRelease(std::string_view body)noexcept{
    if(body.size()!=14)return {};
    GamepadReleaseWire s{};
    std::memcpy(&s.generation,body.data(),4);std::memcpy(&s.next,body.data()+4,2);std::memcpy(&s.deadline,body.data()+6,8);
    if(!s.generation||!s.deadline)return {};
    return s;
}
inline UiRuntimeReply GamepadTransitionReply(uint32_t generation,bool pressed,std::optional<GamepadReleaseWire> pending={}){
    UiRuntimeReply r(pending?1:pressed?2:0);
    ArkAppend(r.title,generation);ArkAppend(r.title,pending?pending->next:uint16_t(0));ArkAppend(r.title,pending?pending->deadline:uint64_t(0));return r;
}
inline bool ValidGamepadTransitionReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.title.size()!=14||r.state>2)return false;
    uint32_t generation{};std::memcpy(&generation,r.title.data(),4);
    if(!generation)return false;
    if(r.state==1)return DecodeGamepadRelease(r.title).has_value();
    return std::all_of(r.title.begin()+4,r.title.end(),[](char c){return c==0;});
}
inline UiRuntimeReply GamepadObservationReply(uint32_t generation,uint16_t layout,uint32_t pid,uint16_t count){
    UiRuntimeReply r(1);ArkAppend(r.title,generation);ArkAppend(r.title,layout);ArkAppend(r.title,pid);ArkAppend(r.title,count);return r;
}
inline void AppendGamepadObservedWindow(UiRuntimeReply& r,uint64_t hwnd,uint8_t role,RECT rect){
    ArkAppend(r.title,hwnd);r.title.push_back(char(role));
    for(int32_t v:{int32_t(rect.left),int32_t(rect.top),int32_t(rect.right),int32_t(rect.bottom)})ArkAppend(r.title,v);
}
inline bool ValidGamepadObservationReply(const UiRuntimeReply& r)noexcept{
    if(r.state!=1||!InlineIsEqualGUID(r.token,GUID{})||r.title.size()<37)return false;
    uint32_t generation{},pid{};uint16_t count{};std::memcpy(&generation,r.title.data(),4);
    std::memcpy(&pid,r.title.data()+6,4);std::memcpy(&count,r.title.data()+10,2);
    if(!generation||!pid||!count||count>128||r.title.size()!=12+size_t(count)*25)return false;
    std::array<uint64_t,128> handles{};unsigned controls=0,selectors=0;
    for(size_t i=0;i<count;++i){
        const auto at=12+i*25;uint64_t handle{};int32_t rect[4]{};
        std::memcpy(&handle,r.title.data()+at,8);std::memcpy(rect,r.title.data()+at+9,16);
        const auto role=uint8_t(r.title[at+8]);
        if(!handle||role>2||rect[2]<=rect[0]||rect[3]<=rect[1]||!ArkPointValid(r.title,at+9)||!ArkPointValid(r.title,at+17))return false;
        for(size_t j=0;j<i;++j)if(handles[j]==handle)return false;
        handles[i]=handle;controls+=role==0;selectors+=role==1;
    }
    return controls&&selectors<=1;
}
inline UiRuntimeReply BallGlassStyleReply(const std::array<float,14>& style){
    UiRuntimeReply r(1);for(float v:style)ArkAppend(r.title,v);return r;
}
inline UiRuntimeReply BallGlassObservationReply(uint32_t owner,bool live,bool quiescent){
    UiRuntimeReply r(uint8_t((live?1:0)|(quiescent?2:0)));ArkAppend(r.title,owner);return r;
}
inline bool ValidBallGlassObservationReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.state>3||r.title.size()!=4)return false;
    uint32_t owner{};std::memcpy(&owner,r.title.data(),4);
    return !(r.state&1)||(owner!=0&&(r.state&2)!=0);
}
struct RoleSharedObservationQuery {uint8_t role{};uint32_t expectedPid{};};
inline constexpr size_t RoleSharedObservationQuerySize=5;
inline std::optional<RoleSharedObservationQuery> DecodeRoleSharedObservationQuery(std::string_view body)noexcept{
    if(body.size()!=RoleSharedObservationQuerySize||uint8_t(body[0])>=5)return {};
    RoleSharedObservationQuery q{uint8_t(body[0]),0};std::memcpy(&q.expectedPid,body.data()+1,4);return q;
}
inline UiRuntimeReply SharedBackdropObservationReply(uint32_t owner,uint32_t generation,bool live,bool published,bool local){
    UiRuntimeReply r(uint8_t((live?1:0)|(published?2:0)|(local?4:0)));ArkAppend(r.title,owner);ArkAppend(r.title,generation);return r;
}
inline bool ValidSharedBackdropObservationReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.state>7||r.title.size()!=8)return false;
    uint32_t owner{},generation{};std::memcpy(&owner,r.title.data(),4);std::memcpy(&generation,r.title.data()+4,4);
    return owner?generation&&(!(r.state&1)||(r.state&4)):!generation&&!r.state;
}
enum class SharedAttemptStage:uint8_t { None,Entered,LeaseOrMaterial,Package,NodeCount,NodeInventory,Monitor,Geometry,Exclusion,Delivery,
    HostState,DemandScope,DemandInventory,PeerPrivacy,NativeWindow,Registry,Capture,Export,Revalidation,OfferReady,Wire,Offered,Exception };
struct SharedAttempt {uint32_t pid{};SharedAttemptStage stage{};};
using SharedAttempts=std::array<SharedAttempt,5>;
inline bool ValidSharedAttempt(const SharedAttempt& a)noexcept{
    return uint8_t(a.stage)<=uint8_t(SharedAttemptStage::Exception)&&((a.pid==0)==(a.stage==SharedAttemptStage::None));
}
inline UiRuntimeReply SharedAttemptReply(const SharedAttempts& attempts){
    UiRuntimeReply r(1);
    for(const auto& a:attempts){ArkAppend(r.title,a.pid);r.title.push_back(char(a.stage));}
    return r;
}
inline bool ValidSharedAttemptReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.state!=1||r.title.size()!=25)return false;
    for(size_t i=0;i<5;++i){SharedAttempt a;std::memcpy(&a.pid,r.title.data()+5*i,4);a.stage=SharedAttemptStage(uint8_t(r.title[5*i+4]));if(!ValidSharedAttempt(a))return false;}
    return true;
}
struct CaptureInventoryWire{
    uint32_t sources{},channels{},active{},demands{},externalOwner{};
    uint64_t reservedBytes{};
    std::array<uint64_t,5> roleSources{};
    bool Valid()const noexcept{
        if(channels>5||active>channels||demands>5||reservedBytes>256ull*1024*1024||
            ((channels==0)!=(reservedBytes==0))||(!sources&&active)||
            (externalOwner&&(sources||channels||demands)))return false;
        uint32_t distinct=0,roles=0;
        for(size_t i=0;i<roleSources.size();++i)if(roleSources[i]){
            ++roles;if(std::find(roleSources.begin(),roleSources.begin()+i,roleSources[i])==roleSources.begin()+i)++distinct;
        }
        return roles<=demands&&roles<=active&&distinct<=sources;
    }
};
inline UiRuntimeReply CaptureInventoryReply(const CaptureInventoryWire& w){
    UiRuntimeReply r(1);ArkAppend(r.title,w.sources);ArkAppend(r.title,w.channels);ArkAppend(r.title,w.active);
    ArkAppend(r.title,w.demands);ArkAppend(r.title,w.externalOwner);ArkAppend(r.title,w.reservedBytes);
    for(auto serial:w.roleSources)ArkAppend(r.title,serial);
    return r;
}
inline bool ValidCaptureInventoryReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.state!=1||r.title.size()!=68)return false;
    CaptureInventoryWire w;const auto* p=r.title.data();
    std::memcpy(&w.sources,p,4);std::memcpy(&w.channels,p+4,4);std::memcpy(&w.active,p+8,4);
    std::memcpy(&w.demands,p+12,4);std::memcpy(&w.externalOwner,p+16,4);
    std::memcpy(&w.reservedBytes,p+20,8);std::memcpy(w.roleSources.data(),p+28,40);
    return w.Valid();
}
// Fixed little-endian offer. Handles refer exclusively to the requesting process.
struct SharedBackdropWire {
    uint32_t generation,width,height,adapterLow;
    int32_t adapterHigh,left,top,right,bottom;
    uint64_t texture,frame,revoked;
    std::array<float,14> style;
    bool Valid()const noexcept{
        const auto w=int64_t(right)-left,h=int64_t(bottom)-top;
        const auto handle=[](uint64_t v){return v>0&&v<=INT64_MAX;};
        return generation&&width&&height&&width<=8192&&height<=8192&&
            uint64_t(width)*height*4<=128ull*1024*1024&&w==width&&h==height&&
            left>=-1000000&&top>=-1000000&&right<=1000000&&bottom<=1000000&&
            handle(texture)&&handle(frame)&&handle(revoked)&&texture!=frame&&texture!=revoked&&frame!=revoked&&
            std::all_of(style.begin(),style.end(),[](float v){return std::isfinite(v);});
    }
};
inline UiRuntimeReply SharedBackdropReply(const SharedBackdropWire& offer){
    if(!offer.Valid())return UiRuntimeReply(0);
    UiRuntimeReply r(1);
    for(auto v:{offer.generation,offer.width,offer.height,offer.adapterLow})ArkAppend(r.title,v);
    for(auto v:{offer.adapterHigh,offer.left,offer.top,offer.right,offer.bottom})ArkAppend(r.title,v);
    for(auto v:{offer.texture,offer.frame,offer.revoked})ArkAppend(r.title,v);
    for(auto v:offer.style)ArkAppend(r.title,v);
    return r;
}
inline std::optional<SharedBackdropWire> DecodeSharedBackdropReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{})||r.state!=1||r.title.size()!=116)return {};
    SharedBackdropWire v{};size_t offset=0;
    auto read=[&](auto& field){std::memcpy(&field,r.title.data()+offset,sizeof(field));offset+=sizeof(field);};
    read(v.generation);read(v.width);read(v.height);read(v.adapterLow);read(v.adapterHigh);
    read(v.left);read(v.top);read(v.right);read(v.bottom);read(v.texture);read(v.frame);read(v.revoked);
    for(auto& f:v.style)read(f);
    return v.Valid()?std::optional{v}:std::nullopt;
}
inline bool ValidSharedBackdropReply(const UiRuntimeReply& r)noexcept{
    return InlineIsEqualGUID(r.token,GUID{})&&((r.state==0&&r.title.empty())||DecodeSharedBackdropReply(r).has_value());
}
inline bool ValidBallGlassStyleReply(const UiRuntimeReply& r)noexcept{
    if(!InlineIsEqualGUID(r.token,GUID{}))return false;
    if(r.state==0)return r.title.empty();
    if(r.state!=1||r.title.size()!=56)return false;
    for(size_t i=0;i<14;++i){float v{};std::memcpy(&v,r.title.data()+i*4,4);if(!std::isfinite(v))return false;}
    return true;
}
inline bool ValidUiRuntimeState(UiRuntimeOp op,uint8_t value) noexcept{
    if(op==UiRuntimeOp::QuerySettingsRuntime)return value>=1&&value<=3;
    if(op==UiRuntimeOp::ReserveBallGlass)return value<=1;
    if(op==UiRuntimeOp::RegisterGamepadWindows||op==UiRuntimeOp::ResumeGamepadShared)return value==1;
    if(op==UiRuntimeOp::QueryCenterDialHandoff)return value<=8;
    if(op==UiRuntimeOp::QueueCenterDialShow||op==UiRuntimeOp::QueueCenterDialHide)return value<=1;
    if(IsBrightnessOp(op))return value<=100||value==255;
    if(op==UiRuntimeOp::QueryMedia)return value==0||(value>=16&&value<=31);
    if(IsAudioOp(op))return value==255||(value&127)<=100;
    if(op==UiRuntimeOp::QuerySystemSwitches)return (value&15)<=4&&(value>>4)<=4;
    if(op==UiRuntimeOp::QueryOverlays)return ((value>>4)&~(value&15))==0;
    return value==0||value==1||value==3;
}
inline constexpr UINT UiRuntimeWake=WM_APP+119;
// Single pending command. Owner thread alone may act; expired or stopped
// requests not yet admitted cannot execute. No thread or timer is created here.
class UiRuntimeMailbox {
    struct Retirement {
        std::atomic_uint outstanding{};
        std::atomic_bool fault{};
    };
    // A request can outlive both its caller and the pending slot (deferred
    // work). Its last reference, not cancellation or a result, retires it.
    struct RequestLifetime {
        std::shared_ptr<Retirement> state;
        explicit RequestLifetime(std::shared_ptr<Retirement> value):state(std::move(value)){
            if(state)state->outstanding.fetch_add(1,std::memory_order_relaxed);
        }
        RequestLifetime(const RequestLifetime&)=delete;
        ~RequestLifetime(){if(state)state->outstanding.fetch_sub(1,std::memory_order_release);}
        void Fail()noexcept{if(state)state->fault.store(true,std::memory_order_release);}
    };
public:
    struct Request {
    private:
        RequestLifetime lifetime_; // destroyed last, after handles and payload
        void CloseChecked(winrt::handle& handle)noexcept{
            if(handle&&!CloseHandle(handle.detach()))lifetime_.Fail();
        }
        void Signal()noexcept{if(!done||!SetEvent(done.get()))lifetime_.Fail();}
    public:
        UiRuntimeOp op;
        winrt::handle stop;
        winrt::handle done{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        std::optional<UiRuntimeReply> result;
        GUID token{};
        DWORD clientPid{};
        std::string body;
        std::atomic_bool cancelled{},finished{};
        bool claimed{};
        DWORD budget;
        ULONGLONG deadline;
        explicit Request(UiRuntimeOp value,HANDLE signal,GUID expected={},DWORD pid=0,std::string_view payload={},std::shared_ptr<Retirement> retirement={}):lifetime_(std::move(retirement)),op(value),token(expected),clientPid(pid),body(payload),budget(IsDeferredUiOp(value)?3500:800),deadline(GetTickCount64()+budget){
            HANDLE duplicate{};
            if(signal&&DuplicateHandle(GetCurrentProcess(),signal,GetCurrentProcess(),&duplicate,SYNCHRONIZE,FALSE,0))stop.attach(duplicate);
        }
        ~Request(){CloseChecked(done);CloseChecked(stop);}
        void Cancel()noexcept{cancelled=true;Signal();}
        bool Live()const noexcept{return !cancelled.load()&&stop&&GetTickCount64()<deadline&&WaitForSingleObject(stop.get(),0)==WAIT_TIMEOUT;}
        void FinishDetailed(std::optional<UiRuntimeReply> state)noexcept{
            if(finished.exchange(true))return;
            if(Live())result=std::move(state);
            Signal();
        }
        void Finish(std::optional<uint8_t> state)noexcept{FinishDetailed(state?std::optional<UiRuntimeReply>(UiRuntimeReply(*state)):std::nullopt);}
    };
private:
    mutable std::mutex lock_;
    std::shared_ptr<Retirement> retirement_;
    std::shared_ptr<Request> pending_;
    bool sealed_{};
    std::shared_ptr<Request> Claim(){
        std::lock_guard lock(lock_);
        auto req=pending_;
        if(sealed_||!req||req->claimed)return {};
        if(!req->Live()){pending_.reset();return {};}
        req->claimed=true;return req;
    }
public:
    std::optional<UiRuntimeReply> CallDetailed(UiRuntimeOp op,HWND owner,HANDLE stop,GUID token={},DWORD clientPid=0,std::string_view body={}){
        std::shared_ptr<Request> req;
        {
            std::lock_guard lock(lock_);
            if(sealed_||pending_)return {};
            if(!retirement_)retirement_=std::make_shared<Retirement>();
            req=std::make_shared<Request>(op,stop,token,clientPid,body,retirement_);
            if(!req->done||!req->Live())return {};
            pending_=req;
            if(!PostMessageW(owner,UiRuntimeWake,0,0)){pending_.reset();return {};}
        }
        HANDLE events[]{stop,req->done.get()};
        const auto wait=WaitForMultipleObjects(2,events,FALSE,req->budget);
        std::lock_guard lock(lock_);
        if(pending_==req)pending_.reset();
        if(wait!=WAIT_OBJECT_0+1){req->cancelled=true;return {};}
        if(req->cancelled.load())return {};
        return std::move(req->result);
    }
    std::optional<uint8_t> Call(UiRuntimeOp op,HWND owner,HANDLE stop){auto result=CallDetailed(op,owner,stop);return result?std::optional<uint8_t>(result->state):std::nullopt;}
    void Cancel()noexcept{
        std::lock_guard lock(lock_);
        if(pending_)pending_->Cancel();
    }
    void Seal()noexcept{
        std::lock_guard lock(lock_);
        sealed_=true;
        if(pending_)pending_->Cancel();
        pending_.reset();
    }
    bool Confirmed()const noexcept{
        std::lock_guard lock(lock_);
        return sealed_&&!pending_&&(!retirement_||
            (!retirement_->outstanding.load(std::memory_order_acquire)&&!retirement_->fault.load(std::memory_order_acquire)));
    }
    template<class Action> void Drain(Action action){
        auto req=Claim();if(!req)return;
        try{req->Finish(action(req->op));}catch(...){req->Finish({});}
    }
    template<class Action> void Dispatch(Action action){
        auto req=Claim();if(!req)return;
        try{action(req);}catch(...){req->Finish({});}
    }
};
}