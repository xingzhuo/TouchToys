#pragma once
#include <windows.h>
#include <cfgmgr32.h>
#include <cfg.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <devpkey.h>
#include <devguid.h>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <algorithm>
namespace touchtoys::input {
inline bool TabletIdEqual(std::wstring_view a,std::wstring_view b)noexcept{
    return !a.empty()&&!b.empty()&&CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}
struct TabletDeviceIdentity {
    std::wstring instance,parent;
    bool hidClass{},systemControl{},consumerControl{},started{},healthy{};
};
inline bool TabletVolumeTargetAllowed(const TabletDeviceIdentity& reader,const TabletDeviceIdentity& target)noexcept{
    return reader.hidClass&&reader.systemControl&&!reader.consumerControl&&reader.started&&reader.healthy&&
        target.hidClass&&target.consumerControl&&!target.systemControl&&target.started&&target.healthy&&
        !reader.instance.empty()&&!target.instance.empty()&&!TabletIdEqual(reader.instance,target.instance)&&
        TabletIdEqual(reader.parent,target.parent)&&!TabletIdEqual(target.instance,reader.parent)&&!TabletIdEqual(reader.instance,target.parent);
}
inline std::optional<std::wstring> TabletNodeId(DEVINST node){
    ULONG chars{};if(CM_Get_Device_ID_Size(&chars,node,0)!=CR_SUCCESS||!chars||chars>32767)return {};
    std::vector<wchar_t> id(size_t(chars)+1);
    if(CM_Get_Device_IDW(node,id.data(),ULONG(id.size()),0)!=CR_SUCCESS)return {};
    return std::wstring(id.data());
}
inline std::vector<std::wstring> TabletNodeIds(DEVINST node,const DEVPROPKEY& key){
    DEVPROPTYPE type{};ULONG bytes{};
    if(CM_Get_DevNode_PropertyW(node,&key,&type,nullptr,&bytes,0)!=CR_BUFFER_SMALL||type!=DEVPROP_TYPE_STRING_LIST||
        !bytes||bytes>65536||bytes%sizeof(wchar_t))return {};
    std::vector<wchar_t> data(bytes/sizeof(wchar_t)+2);
    if(CM_Get_DevNode_PropertyW(node,&key,&type,reinterpret_cast<PBYTE>(data.data()),&bytes,0)!=CR_SUCCESS||type!=DEVPROP_TYPE_STRING_LIST)return {};
    std::vector<std::wstring> ids;
    for(size_t i=0;i<data.size()&&data[i];){
        const auto end=std::find(data.begin()+i,data.end(),L'\0');
        if(end==data.end())return {};
        ids.emplace_back(data.begin()+i,end);i=size_t(end-data.begin())+1;
    }
    return ids;
}
inline std::optional<TabletDeviceIdentity> ReadTabletDeviceIdentity(DEVINST node){
    TabletDeviceIdentity info;
    auto id=TabletNodeId(node);if(!id)return {};
    info.instance=std::move(*id);
    DEVINST parent{};if(CM_Get_Parent(&parent,node,0)!=CR_SUCCESS)return {};
    auto parentId=TabletNodeId(parent);if(!parentId)return {};
    info.parent=std::move(*parentId);
    GUID cls{};ULONG bytes=sizeof(cls);DEVPROPTYPE type{};
    info.hidClass=CM_Get_DevNode_PropertyW(node,&DEVPKEY_Device_ClassGuid,&type,reinterpret_cast<PBYTE>(&cls),&bytes,0)==CR_SUCCESS&&
        type==DEVPROP_TYPE_GUID&&IsEqualGUID(cls,GUID_DEVCLASS_HIDCLASS);
    auto hardware=TabletNodeIds(node,DEVPKEY_Device_HardwareIds);
    auto compatible=TabletNodeIds(node,DEVPKEY_Device_CompatibleIds);
    hardware.insert(hardware.end(),compatible.begin(),compatible.end());
    for(auto const& value:hardware){
        if(TabletIdEqual(value,L"HID_DEVICE_UP:0001_U:000D")||TabletIdEqual(value,L"HID_DEVICE_SYSTEM_CONTROL"))info.systemControl=true;
        if(TabletIdEqual(value,L"HID_DEVICE_UP:000C_U:0001")||TabletIdEqual(value,L"HID_DEVICE_SYSTEM_CONSUMER"))info.consumerControl=true;
    }
    ULONG status{},problem{};
    if(CM_Get_DevNode_Status(&status,&problem,node,0)==CR_SUCCESS){
        info.started=(status&DN_STARTED)!=0;info.healthy=!(status&DN_HAS_PROBLEM)&&problem==0;
    }
    return info;
}
inline std::optional<DEVINST> TabletReaderNode(const std::wstring& path){
    if(path.empty()||path.size()>32767)return {};
    HDEVINFO set=SetupDiCreateDeviceInfoList(nullptr,nullptr);
    if(set==INVALID_HANDLE_VALUE)return {};
    struct Cleanup{HDEVINFO h;~Cleanup(){SetupDiDestroyDeviceInfoList(h);}} cleanup{set};
    SP_DEVICE_INTERFACE_DATA iface{};iface.cbSize=sizeof(iface);
    if(!SetupDiOpenDeviceInterfaceW(set,path.c_str(),0,&iface))return {};
    DWORD bytes{};
    SetupDiGetDeviceInterfaceDetailW(set,&iface,nullptr,0,&bytes,nullptr);
    if(bytes<sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)||bytes>65536)return {};
    std::vector<BYTE> raw(bytes);auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(raw.data());
    detail->cbSize=sizeof(*detail);
    SP_DEVINFO_DATA dev{};dev.cbSize=sizeof(dev);
    if(!SetupDiGetDeviceInterfaceDetailW(set,&iface,detail,bytes,nullptr,&dev))return {};
    return dev.DevInst;
}
inline std::optional<DEVINST> TabletLocateNode(const std::wstring& id){
    if(id.empty()||id.size()>=MAX_DEVICE_ID_LEN)return {};
    DEVINST node{};auto copy=id;
    if(CM_Locate_DevNodeW(&node,copy.data(),CM_LOCATE_DEVNODE_NORMAL)!=CR_SUCCESS)return {};
    auto actual=TabletNodeId(node);
    return actual&&TabletIdEqual(*actual,id)?std::optional<DEVINST>(node):std::nullopt;
}
// Verify the reader really exposes all three chassis button usages; a generic
// keyboard or an unrelated system-control collection cannot authorize a lease.
inline bool TabletReaderDescriptor(const std::wstring& path){
    HANDLE h=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    struct File{HANDLE h;~File(){CloseHandle(h);}} file{h};
    PHIDP_PREPARSED_DATA raw{};if(!HidD_GetPreparsedData(h,&raw))return false;
    struct Parsed{PHIDP_PREPARSED_DATA p;~Parsed(){HidD_FreePreparsedData(p);}} parsed{raw};
    HIDP_CAPS caps{};if(HidP_GetCaps(raw,&caps)!=HIDP_STATUS_SUCCESS||caps.UsagePage!=1||caps.Usage!=13||
        !caps.NumberInputButtonCaps||caps.NumberInputButtonCaps>1024)return false;
    USHORT count=caps.NumberInputButtonCaps;std::vector<HIDP_BUTTON_CAPS> buttons(count);
    if(HidP_GetButtonCaps(HidP_Input,buttons.data(),&count,raw)!=HIDP_STATUS_SUCCESS||count>buttons.size())return false;
    unsigned mask=0;
    for(USHORT i=0;i<count;++i){
        auto const& b=buttons[i];
        for(auto usage:{USHORT(0x81),USHORT(0xe9),USHORT(0xea)}){
            const unsigned bit=b.UsagePage==1&&usage==0x81?1:b.UsagePage==12&&usage==0xe9?2:b.UsagePage==12&&usage==0xea?4:0;
            if(bit&&(b.IsRange?(usage>=b.Range.UsageMin&&usage<=b.Range.UsageMax):usage==b.NotRange.Usage))mask|=bit;
        }
    }
    return mask==7;
}
inline bool TabletDisabledStatus(ULONG status,ULONG problem)noexcept{
    return !(status&DN_STARTED)&&(status&DN_HAS_PROBLEM)&&problem==CM_PROB_DISABLED;
}
struct TabletValidatedTarget {std::wstring instance,parent;};
inline std::optional<TabletValidatedTarget> ValidateTabletVolumeTarget(const std::wstring& readerPath,const std::wstring& targetId){
    auto reader=TabletReaderNode(readerPath),target=TabletLocateNode(targetId);
    if(!reader||!target||!TabletReaderDescriptor(readerPath))return {};
    auto a=ReadTabletDeviceIdentity(*reader),b=ReadTabletDeviceIdentity(*target);
    if(!a||!b||!TabletVolumeTargetAllowed(*a,*b))return {};
    return TabletValidatedTarget{b->instance,b->parent};
}
}