#include "raw_hid_data_index_map.h"
#include "raw_top_axes.h"
#include "raw_top_source_gate.h"
#include "raw_top_parallel_prefix.h"
#include "passive_touch_orientation.h"
#include "gesture_settings_defaults.h"
#include <algorithm>
#include <array>
#include <memory>
#include <vector>

namespace {
using namespace touchtoys::input;
using ContactCallback=void (WINAPI*)(int,int,int,UINT);
// Complete, timestamped report; native pointer is valid only during the callback.
struct PassiveContact { UINT id{}; int x{},y{}; UINT tip{}; };
static_assert(sizeof(PassiveContact)==16);
using PassiveCallback=void (WINAPI*)(uintptr_t,const PassiveContact*,int,uint64_t);

struct Device {
    HANDLE handle{};
    std::vector<BYTE> descriptor;
    RawTopAxes axes;
    std::vector<RawTopParallelPrefix> parallel;
    const RawTopParallelPrefix* Profile(unsigned id) const noexcept {
        for(const auto& profile:parallel)if(profile.report==id)return &profile;
        return nullptr;
    }
    std::unique_ptr<RawHidDataIndexMap> dataMap;
    std::vector<HIDP_DATA> data;
    struct Confidence { uint8_t report{};uint16_t link{}; };
    std::vector<Confidence> confidence;
    RECT passiveDisplay{};
    unsigned passiveOrientation{};
    int passiveMapping{-1}; // per-source, invalidated for each display topology
    PHIDP_PREPARSED_DATA Prep() noexcept {return reinterpret_cast<PHIDP_PREPARSED_DATA>(descriptor.data());}
};
struct Scope {
    HWND target{}; RECT display{}; bool legacyTop{};
    std::array<std::unique_ptr<Device>,8> devices{};
    HANDLE reportedDevice{};
    RawTopSourceGate stream;
    struct Rejection { HANDLE handle{}; int stage{}; };
    std::array<Rejection,8> rejected{};
};
thread_local Scope scope;

bool SingleIntegratedPrimary(RECT& rect,HMONITOR& handle,unsigned& orientation) {
    // Do not guess the screen or transform of an unidentified digitizer.
    if(GetSystemMetrics(SM_CMONITORS)!=1 ||
       (GetSystemMetrics(SM_DIGITIZER)&(NID_INTEGRATED_TOUCH|NID_READY))!=(NID_INTEGRATED_TOUCH|NID_READY))return false;
    DEVMODEW mode{};mode.dmSize=sizeof(mode);
    if(!EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&mode)||mode.dmDisplayOrientation>DMDO_270)return false;
    orientation=mode.dmDisplayOrientation;
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
    handle=MonitorFromPoint(POINT{},MONITOR_DEFAULTTOPRIMARY);
    if(!handle||!GetMonitorInfoW(handle,&monitor))return false;
    rect=monitor.rcMonitor;return rect.right>rect.left&&rect.bottom>rect.top;
}
std::unique_ptr<Device> OpenDevice(HANDLE h,int& stage) {
    stage=-11; // TLC identity read/validation
    RID_DEVICE_INFO info{};info.cbSize=sizeof(info);UINT bytes=sizeof(info);
    if(GetRawInputDeviceInfoW(h,RIDI_DEVICEINFO,&info,&bytes)==UINT(-1)||
       info.dwType!=RIM_TYPEHID||info.hid.usUsagePage!=RawDigitizerPage||info.hid.usUsage!=RawTouchscreenUsage)return {};
    stage=-13; // preparsed descriptor size
    bytes=0;
    if(GetRawInputDeviceInfoW(h,RIDI_PREPARSEDDATA,nullptr,&bytes)!=0||!bytes||bytes>65536)return {};
    auto d=std::make_unique<Device>();d->handle=h;d->descriptor.resize(bytes);
    stage=-14; // preparsed descriptor read
    const auto got=GetRawInputDeviceInfoW(h,RIDI_PREPARSEDDATA,d->descriptor.data(),&bytes);
    if(!got||got==UINT(-1)||got>d->descriptor.size())return {};
    // RIDI_DEVICENAME is not a device-class proof. Validate the operating
    // system's raw collection and the preparsed collection on this handle.
    stage=-20; // preparsed TLC identity unavailable or does not match Raw Input
    HIDP_CAPS deviceCaps{};
    if(HidP_GetCaps(d->Prep(),&deviceCaps)!=HIDP_STATUS_SUCCESS||
       !IsVerifiedRawTouchscreenTlc(info.hid.usUsagePage,info.hid.usUsage,deviceCaps.UsagePage,deviceCaps.Usage))return {};
    stage=-16; // coordinate capability query
    if(!deviceCaps.NumberInputValueCaps||deviceCaps.NumberInputValueCaps>256)return {};
    std::array<HIDP_VALUE_CAPS,256> caps{};USHORT count=deviceCaps.NumberInputValueCaps;
    if(HidP_GetValueCaps(HidP_Input,caps.data(),&count,d->Prep())!=HIDP_STATUS_SUCCESS||count>caps.size())return {};
    stage=-17; // no unambiguous X/Y pair for any contact collection
    for(USHORT i=0;i<count;++i){
        const auto& c=caps[i];if(c.UsagePage!=1||c.IsAlias||!c.IsAbsolute)continue;
        const USAGE first=c.IsRange?c.Range.UsageMin:c.NotRange.Usage;
        const USAGE last=c.IsRange?c.Range.UsageMax:c.NotRange.Usage;
        if(first<=RawXUsage&&last>=RawXUsage&&!d->axes.Add(c.ReportID,c.LinkCollection,false,c.LogicalMin,c.LogicalMax,c.ReportCount,c.BitSize))return {};
        if(first<=RawYUsage&&last>=RawYUsage&&!d->axes.Add(c.ReportID,c.LinkCollection,true,c.LogicalMin,c.LogicalMax,c.ReportCount,c.BitSize))return {};
    }
    if(!d->axes.Any())return {};
    stage=-18; // invalid or unsupported bounded button descriptor
    std::array<HIDP_BUTTON_CAPS,256> buttons{};USHORT buttonCount=deviceCaps.NumberInputButtonCaps;
    if(!buttonCount||buttonCount>buttons.size()||
       HidP_GetButtonCaps(HidP_Input,buttons.data(),&buttonCount,d->Prep())!=HIDP_STATUS_SUCCESS||buttonCount>buttons.size())return {};
    for(USHORT i=0;i<buttonCount;++i){
        const auto& c=buttons[i];if(c.UsagePage!=RawDigitizerPage||c.IsAlias)continue;
        const USAGE first=c.IsRange?c.Range.UsageMin:c.NotRange.Usage;
        const USAGE last=c.IsRange?c.Range.UsageMax:c.NotRange.Usage;
        if(first<=RawConfidenceUsage&&last>=RawConfidenceUsage)d->confidence.push_back({c.ReportID,c.LinkCollection});
    }
    std::array<bool,256> candidateReports{};
    for(USHORT i=0;i<count;++i){
        const auto& c=caps[i];
        if(c.UsagePage!=RawDigitizerPage||c.LinkCollection||c.IsRange||c.NotRange.Usage!=RawContactCountUsage||
           candidateReports[c.ReportID])continue;
        candidateReports[c.ReportID]=true;
        const auto profile=FindRawTopParallelPrefix(c.ReportID,deviceCaps.InputReportByteLength,
            deviceCaps.NumberInputDataIndices,d->axes,caps.data(),count,buttons.data(),buttonCount);
        if(profile)d->parallel.push_back(profile);
    }
    const auto capacity=HidP_MaxDataListLength(HidP_Input,d->Prep());
    if(capacity&&capacity<=4096){
        auto map=std::make_unique<RawHidDataIndexMap>();
        if(map->Build(d->Prep())){d->data.resize(capacity);d->dataMap=std::move(map);}
    }
    return d;
}
bool ReadCoordinate(Device& d,const RawTopAxis& axis,USHORT link,USAGE usage,char* report,ULONG length,ULONG& value){
    if(axis.count==1)return HidP_GetUsageValue(HidP_Input,1,link,usage,&value,d.Prep(),report,length)==HIDP_STATUS_SUCCESS;
    std::array<uint8_t,8> bytes{};
    const auto needed=static_cast<USHORT>((unsigned(axis.bits)*axis.count+7)/8);
    uint32_t first{};
    if(needed>bytes.size()||HidP_GetUsageValueArray(HidP_Input,1,link,usage,reinterpret_cast<char*>(bytes.data()),needed,d.Prep(),report,length)!=HIDP_STATUS_SUCCESS||
       !RawTopFirstArrayValue(bytes.data(),needed,axis.bits,first))return false;
    value=first;return true;
}
int Scale(uint32_t n,const RawTopAxis& axis,LONG origin,LONG size) {
    return origin+int((int64_t(n-axis.lo)*(size-1)+(axis.hi-axis.lo)/2)/(axis.hi-axis.lo));
}
// No second Raw Input registration or user32 input interception. Complete
// contact frames are decoded only from a validated count-delimited descriptor.
bool ReadPointerMapping(const POINTER_DEVICE_INFO& device,RECT& display,unsigned& rotation) {
    if(device.pointerDeviceType!=POINTER_DEVICE_TYPE_TOUCH||!device.monitor||
       device.displayOrientation<DISPLAYCONFIG_ROTATION_IDENTITY||
       device.displayOrientation>DISPLAYCONFIG_ROTATION_ROTATE270)return false;
    MONITORINFOEXW monitor{};monitor.cbSize=sizeof(monitor);
    if(!GetMonitorInfoW(device.monitor,reinterpret_cast<MONITORINFO*>(&monitor)))return false;
    RECT sensor{},mapped{};
    if(!GetPointerDeviceRects(device.device,&sensor,&mapped))return false;
    const auto r=[](const RECT& q){return PassiveTouchRect{int(q.left),int(q.top),int(q.right),int(q.bottom)};};
    if(!IsUsableTouchRegion(r(mapped),r(monitor.rcMonitor)))return false;
    DEVMODEW mode{};mode.dmSize=sizeof(mode);
    if(!EnumDisplaySettingsW(monitor.szDevice,ENUM_CURRENT_SETTINGS,&mode)||mode.dmDisplayOrientation>DMDO_270)return false;
    display=mapped;rotation=mode.dmDisplayOrientation;return true;
}
bool ResolvePassiveMapping(Device& d) {
    if(scope.legacyTop){
        // Keep the already validated one-screen path unchanged.
        d.passiveDisplay=scope.display;d.passiveOrientation=DMDO_DEFAULT;return true;
    }
    POINTER_DEVICE_INFO direct{};
    if(GetPointerDevice(d.handle,&direct))return ReadPointerMapping(direct,d.passiveDisplay,d.passiveOrientation);
    // Raw Input handles can differ from pointer handles. In that case only
    // one OS-mapped integrated touchscreen with no external digitizer can
    // be inferred; never match by brand, report layout, or monitor order.
    UINT32 count=0;
    if(!GetPointerDevices(&count,nullptr)||!count||count>256)return false; // bounded allocation
    std::vector<POINTER_DEVICE_INFO> devices(count);
    if(!GetPointerDevices(&count,devices.data())||count>devices.size())return false;
    unsigned touchCount=0,validCount=0;
    for(UINT32 i=0;i<count;++i)if(devices[i].pointerDeviceType==POINTER_DEVICE_TYPE_TOUCH&&devices[i].displayOrientation){
        ++touchCount;
        if(ReadPointerMapping(devices[i],d.passiveDisplay,d.passiveOrientation))++validCount;
    }
    const int flags=GetSystemMetrics(SM_DIGITIZER);
    return CanUseSoleIntegratedTouchMapping(touchCount,validCount,
        (flags&(NID_INTEGRATED_TOUCH|NID_READY))==(NID_INTEGRATED_TOUCH|NID_READY),(flags&NID_EXTERNAL_TOUCH)!=0);
}
void ObservePassive(Device& d,char* report,ULONG bytes,const RECT& display,unsigned rotation,uint64_t now,PassiveCallback nearby) {
    ULONG declared{};
    const auto device=reinterpret_cast<uintptr_t>(d.handle);
    const auto reportId=static_cast<uint8_t>(report[0]);
    const auto reject=[&]{nearby(device,nullptr,-1,now);};
    const auto* profile=d.Profile(reportId);
    if(!profile){
        // A non-touch auxiliary report on the same collection is irrelevant;
        // a report advertising contacts without a proven shape is ambiguous.
        if(HidP_GetUsageValue(HidP_Input,RawDigitizerPage,0,RawContactCountUsage,&declared,d.Prep(),report,bytes)==HIDP_STATUS_SUCCESS)reject();
        return;
    }
    if(!profile->Matches(reportId,bytes)||
       HidP_GetUsageValue(HidP_Input,RawDigitizerPage,0,RawContactCountUsage,&declared,d.Prep(),report,bytes)!=HIDP_STATUS_SUCCESS||
       !IsCompletePassivePrefix(*profile,reportId,bytes,declared,touchtoys::gesture_defaults::MaxTouchContacts)){reject();return;}
    std::array<PassiveContact,touchtoys::gesture_defaults::MaxTouchContacts> frame{};
    for(size_t i=0;i<declared;++i){
        const auto* a=d.axes.Find(reportId,profile->links[i]);if(!a){reject();return;}
        std::array<USAGE,32> active{};
        ULONG activeCount=static_cast<ULONG>(active.size());
        if(HidP_GetUsages(HidP_Input,RawDigitizerPage,a->link,active.data(),&activeCount,d.Prep(),report,bytes)!=HIDP_STATUS_SUCCESS||activeCount>active.size()){reject();return;}
        const auto end=active.begin()+activeCount;
        const bool tip=std::find(active.begin(),end,RawTipSwitchUsage)!=end;
        const bool confidence=std::find(active.begin(),end,RawConfidenceUsage)!=end;
        ULONG id{},x{},y{};
        if((tip&&profile->confidence&&!confidence)||
           HidP_GetUsageValue(HidP_Input,RawDigitizerPage,a->link,RawContactIdUsage,&id,d.Prep(),report,bytes)!=HIDP_STATUS_SUCCESS||!profile->ValidId(id)){reject();return;}
        for(size_t j=0;j<i;++j)if(frame[j].id==id){reject();return;}
        // Some devices omit coordinates at lift. The managed recognizer uses
        // the last valid point of the same contact when explicitly released.
        if(tip&&(!ReadCoordinate(d,a->x,a->link,RawXUsage,report,bytes,x)||
                 !ReadCoordinate(d,a->y,a->link,RawYUsage,report,bytes,y)||!a->x.Contains(x)||!a->y.Contains(y))){reject();return;}
        int sx{},sy{};
        if(tip&&!MapPassiveTouchToDesktop(a->x,a->y,x,y,display.left,display.top,
            display.right-display.left,display.bottom-display.top,rotation,sx,sy)){reject();return;}
        frame[i]={static_cast<UINT>(id),sx,sy,tip?1u:0u};
    }
    nearby(device,frame.data(),static_cast<int>(declared),now);
}
void ResetContact(ContactCallback notify) {
    if(scope.stream.Owner()){auto id=scope.stream.Id();scope.stream.Clear();notify(2,0,0,id);}
}
}

static int StartRawTouch(HWND target,bool passiveAllowed) noexcept {
    try {
        if(!IsWindow(target)||scope.target)return target&&target==scope.target&&(passiveAllowed||scope.legacyTop)?(scope.legacyTop?1:2):-1;
        std::array<RAWINPUTDEVICE,64> prev{};
        UINT count=static_cast<UINT>(prev.size());
        const UINT written=GetRegisteredRawInputDevices(prev.data(),&count,sizeof(RAWINPUTDEVICE));
        if(written==UINT(-1)||written>prev.size())return -2;
        for(UINT i=0;i<written;++i)if(prev[i].usUsagePage==0x0d&&prev[i].usUsage==4)return -3;
        RECT display{};HMONITOR monitor{};unsigned orientation{};
        const bool legacy=SingleIntegratedPrimary(display,monitor,orientation)&&orientation==DMDO_DEFAULT;
        if(!legacy&&!passiveAllowed)return -4;
        RAWINPUTDEVICE registration{0x0d,4,RIDEV_INPUTSINK|RIDEV_DEVNOTIFY,target};
        if(!RegisterRawInputDevices(&registration,1,sizeof(registration)))return -5;
        scope.target=target;scope.display=display;scope.legacyTop=legacy;return legacy?1:2;
    }catch(...){return -6;}
}
extern "C" __declspec(dllexport) int WINAPI TT_RawTopStartV1(HWND target) noexcept {
    return StartRawTouch(target,false);
}
extern "C" __declspec(dllexport) int WINAPI TT_RawTopStartV2(HWND target) noexcept {
    return StartRawTouch(target,true);
}
extern "C" __declspec(dllexport) int WINAPI TT_RawTopStopV1(HWND target) noexcept {
    if(!scope.target)return 1;
    if(scope.target!=target)return 0;
    RAWINPUTDEVICE registration{0x0d,4,RIDEV_REMOVE,nullptr};
    if(!RegisterRawInputDevices(&registration,1,sizeof(registration)))return 0;
    scope=Scope{};return 1;
}
extern "C" __declspec(dllexport) void WINAPI TT_RawTopResetV1(HWND target) noexcept {
    if(scope.target==target){scope.devices={};scope.rejected={};scope.reportedDevice=nullptr;scope.stream.Clear();}
}
extern "C" __declspec(dllexport) int WINAPI TT_RawTopMappingV1(HWND target,int* orientation,int* sameDisplay) noexcept {
    if(!orientation||!sameDisplay||scope.target!=target||!scope.reportedDevice)return 0;
    *orientation=0;*sameDisplay=-1;
    const auto primary=MonitorFromPoint(POINT{},MONITOR_DEFAULTTOPRIMARY);
    const auto integrated=[&](const POINTER_DEVICE_INFO& p){
        return p.pointerDeviceType==POINTER_DEVICE_TYPE_TOUCH&&p.monitor==primary&&p.displayOrientation>=1&&p.displayOrientation<=4;
    };
    const auto record=[&](const POINTER_DEVICE_INFO& p){
        *orientation=static_cast<int>(p.displayOrientation);
        RECT device{},display{};
        if(GetPointerDeviceRects(p.device,&device,&display))*sameDisplay=EqualRect(&display,&scope.display)?1:0;
    };
    POINTER_DEVICE_INFO direct{};
    if(GetPointerDevice(scope.reportedDevice,&direct)&&integrated(direct)){record(direct);return 1;}
    std::array<POINTER_DEVICE_INFO,16> devices{};
    UINT32 count=static_cast<UINT32>(devices.size());
    if(!GetPointerDevices(&count,devices.data())||count>devices.size())return 0;
    const POINTER_DEVICE_INFO* match=nullptr;
    for(UINT32 i=0;i<count;++i)if(integrated(devices[i])){
        if(match)return 0; // do not infer identity from an ambiguous enumeration
        match=&devices[i];
    }
    if(!match)return 0;
    record(*match);return 2; // observation only; not a confirmed raw handle match
}
static int ConsumeRawTouch(HWND target,HRAWINPUT input,ContactCallback notify,PassiveCallback passive) noexcept {
    try {
        if(!scope.legacyTop)notify=nullptr; // legacy top edge keeps its existing single display route
        if((!notify&&!passive)||!input||!scope.target||scope.target!=target)return 0;
        alignas(RAWINPUT) std::array<BYTE,4096> bytes{};UINT cb=UINT(bytes.size());
        const UINT len=GetRawInputData(input,RID_INPUT,bytes.data(),&cb,sizeof(RAWINPUTHEADER));
        constexpr size_t hdr=offsetof(RAWINPUT,data)+offsetof(RAWHID,bRawData);
        if(len==UINT(-1)||len<hdr||len>bytes.size())return -1;
        auto* raw=reinterpret_cast<RAWINPUT*>(bytes.data());
        if(raw->header.dwType!=RIM_TYPEHID||!raw->header.hDevice)return -2;
        auto& reports=raw->data.hid;
        if(!reports.dwSizeHid||!reports.dwCount||reports.dwCount>(len-hdr)/reports.dwSizeHid)return -3;
        const auto display=scope.display;
        const auto handle=raw->header.hDevice;
        size_t deviceSlot=0;
        Device* device=nullptr;
        for(size_t i=0;i<scope.devices.size();++i)
            if(scope.devices[i]&&scope.devices[i]->handle==handle){device=scope.devices[i].get();deviceSlot=i;break;}
        if(!device){
            for(const auto& rejected:scope.rejected)if(rejected.handle==handle)return rejected.stage;
            for(deviceSlot=0;deviceSlot<scope.devices.size()&&scope.devices[deviceSlot];++deviceSlot){}
            if(deviceSlot==scope.devices.size())return -22;
            int stage=-4;
            auto parsed=OpenDevice(handle,stage);
            if(!parsed){for(auto& slot:scope.rejected)if(!slot.handle){slot={handle,stage};break;}return stage;}
            device=parsed.get();
            scope.devices[deviceSlot]=std::move(parsed);
            if(notify)notify(4,static_cast<int>(deviceSlot+1),static_cast<int>(reports.dwSizeHid),0); // anonymous source slot only
        }
        auto& d=*device;
        if(passive){
            if(d.passiveMapping<0)d.passiveMapping=ResolvePassiveMapping(d)?1:0;
            if(!d.passiveMapping){passive(reinterpret_cast<uintptr_t>(handle),nullptr,-1,GetTickCount64());return -24;}
        }
        const auto source=reinterpret_cast<uintptr_t>(handle);
        const auto emit=[&](UINT id,int x,int y,ULONGLONG now){
            if(scope.stream.Ends(source)&&scope.stream.Id()!=id)ResetContact(notify);
            const auto action=scope.stream.Admit(source,id,now);
            if(action==RawTopSourceGate::Sample::Blocked)return false;
            if(scope.reportedDevice!=handle){
                scope.reportedDevice=handle;
                notify(3,static_cast<int>(deviceSlot+1),static_cast<int>(reports.dwSizeHid),0);
            }
            notify(action==RawTopSourceGate::Sample::Down?0:1,x,y,id);
            return true;
        };
        int result=2;
        for(DWORD i=0;i<reports.dwCount;++i){
            auto* report=reinterpret_cast<char*>(reports.bRawData+size_t(i)*reports.dwSizeHid);
            const auto reportId=static_cast<uint8_t>(report[0]);
            const auto now=GetTickCount64();
            if(passive)ObservePassive(d,report,reports.dwSizeHid,d.passiveDisplay,d.passiveOrientation,now,passive);
            if(!notify)continue;
            if(scope.stream.Expired(now))ResetContact(notify);
            if(const auto* profile=d.Profile(reportId);profile){
                if(!profile->Matches(reportId,reports.dwSizeHid)){
                    result=-15;if(scope.stream.Ends(source))ResetContact(notify);
                    continue;
                }
                // This verified parallel shape declares the valid prefix. A later slot can retain
                // Tip and coordinates from an earlier contact; it cannot open a panel or release the owner.
                ULONG count{},id{},x{},y{};
                const auto reportBytes=reports.dwSizeHid;
                const bool gotCount=HidP_GetUsageValue(HidP_Input,RawDigitizerPage,0,RawContactCountUsage,&count,d.Prep(),report,reportBytes)==HIDP_STATUS_SUCCESS;
                const auto* a=d.axes.Find(reportId,profile->links[0]);
                bool gotButtons=false,tip=false,confidence=false,fields=false;
                if(gotCount&&count==1&&a){
                    std::array<USAGE,32> usages{};ULONG n=static_cast<ULONG>(usages.size());
                    gotButtons=HidP_GetUsages(HidP_Input,RawDigitizerPage,a->link,usages.data(),&n,d.Prep(),report,reportBytes)==HIDP_STATUS_SUCCESS&&n<=usages.size();
                    if(gotButtons){
                        const auto end=usages.begin()+n;
                        tip=std::find(usages.begin(),end,RawTipSwitchUsage)!=end;
                        confidence=std::find(usages.begin(),end,RawConfidenceUsage)!=end;
                        if(tip&&(!profile->confidence||confidence))fields=HidP_GetUsageValue(HidP_Input,RawDigitizerPage,a->link,RawContactIdUsage,&id,d.Prep(),report,reportBytes)==HIDP_STATUS_SUCCESS&&profile->ValidId(id)&&
                            ReadCoordinate(d,a->x,a->link,RawXUsage,report,reportBytes,x)&&ReadCoordinate(d,a->y,a->link,RawYUsage,report,reportBytes,y)&&a->x.Contains(x)&&a->y.Contains(y);
                    }
                }
                switch(RawTopParallelAction(*profile,reportId,reportBytes,gotCount,count,gotButtons,tip,confidence,fields)){
                    case RawTopPrefixAction::Sample:
                        result=emit(UINT(id),Scale(x,a->x,display.left,display.right-display.left),
                            Scale(y,a->y,display.top,display.bottom-display.top),now)?5:4;
                        break;
                    case RawTopPrefixAction::End:
                        result=-12;if(scope.stream.Ends(source))ResetContact(notify);break;
                    default:result=-15;break;
                }
                continue; // Never fall through to a stale secondary slot of this confirmed layout.
            }
            if(d.dataMap){
                ULONG count=static_cast<ULONG>(d.data.size());
                RawHidDecodedReport decoded{};
                if(HidP_GetData(HidP_Input,d.data.data(),&count,d.Prep(),report,reports.dwSizeHid)==HIDP_STATUS_SUCCESS&&
                   count<=d.data.size()&&d.dataMap->Decode(reinterpret_cast<uintptr_t>(d.handle),d.data.data(),count,decoded)){
                    if(const auto* c=RawHidSoleTip(decoded);c&&(c->fields&(RawHidX|RawHidY))==(RawHidX|RawHidY)){
                        const auto* a=d.axes.Find(reportId,c->linkCollection);
                        const bool requireConfidence=std::any_of(d.confidence.begin(),d.confidence.end(),[&](const auto& q){return q.report==reportId&&q.link==c->linkCollection;});
                        if(a&&a->x.count==1&&a->y.count==1&&(!requireConfidence||((c->fields&RawHidConfidence)&&c->confidence))&&a->x.Contains(c->x)&&a->y.Contains(c->y)){
                            result=emit(UINT(c->contactId),Scale(c->x,a->x,display.left,display.right-display.left),
                                Scale(c->y,a->y,display.top,display.bottom-display.top),now)?3:4;
                            continue;
                        }
                    }
                }
            }
            ULONG declared{};
            if(HidP_GetUsageValue(HidP_Input,RawDigitizerPage,0,RawContactCountUsage,&declared,d.Prep(),report,reports.dwSizeHid)!=HIDP_STATUS_SUCCESS){
                result=-7;continue; // no confirmed release in an incomplete report
            }
            if(declared!=1){result=-8;if(scope.stream.Ends(source))ResetContact(notify);continue;}
            const RawTopAxisPair* axes=nullptr;
            bool seenButtons=false,rejected=false;
            for(const auto& a:d.axes.Entries()){
                if(!a.Usable()||a.report!=reportId||!a.link)continue;
                std::array<USAGE,32> on{};ULONG count=static_cast<ULONG>(on.size());
                if(HidP_GetUsages(HidP_Input,RawDigitizerPage,a.link,on.data(),&count,d.Prep(),report,reports.dwSizeHid)!=HIDP_STATUS_SUCCESS||count>on.size())continue;
                seenButtons=true;
                const auto end=on.begin()+count;
                if(std::find(on.begin(),end,RawTipSwitchUsage)==end)continue;
                const bool requiresConfidence=std::any_of(d.confidence.begin(),d.confidence.end(),[&](const auto& c){return c.report==reportId&&c.link==a.link;});
                if(axes||(requiresConfidence&&std::find(on.begin(),end,RawConfidenceUsage)==end)){rejected=true;break;}
                axes=&a;
            }
            if(rejected||(!axes&&seenButtons)){result=-9;if(scope.stream.Ends(source))ResetContact(notify);continue;}
            if(!axes){result=-21;continue;}
            ULONG x{},y{},contact{};
            if(HidP_GetUsageValue(HidP_Input,RawDigitizerPage,axes->link,RawContactIdUsage,&contact,d.Prep(),report,reports.dwSizeHid)!=HIDP_STATUS_SUCCESS||contact>65535||
               !ReadCoordinate(d,axes->x,axes->link,RawXUsage,report,reports.dwSizeHid,x)||
               !ReadCoordinate(d,axes->y,axes->link,RawYUsage,report,reports.dwSizeHid,y)||
               !axes->x.Contains(x)||!axes->y.Contains(y)){
                result=-19;continue; // skip this packet without painting an invented point
            }
            result=emit(UINT(contact),Scale(x,axes->x,display.left,display.right-display.left),
                Scale(y,axes->y,display.top,display.bottom-display.top),now)?1:4;
        }
        return result;
    }catch(...){return -10;}
}

extern "C" __declspec(dllexport) int WINAPI TT_RawTopConsumeV1(HWND target,HRAWINPUT input,ContactCallback notify) noexcept {
    return ConsumeRawTouch(target,input,notify,nullptr);
}
extern "C" __declspec(dllexport) int WINAPI TT_RawTopConsumeV2(HWND target,HRAWINPUT input,ContactCallback notify,PassiveCallback passive) noexcept {
    return ConsumeRawTouch(target,input,notify,passive);
}