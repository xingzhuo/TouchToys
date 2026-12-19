#pragma once
#include "tablet_device_identity.h"
#include "tablet_hid_paths.h"
#include <atomic>
#include <mutex>
namespace touchtoys::input {
struct TabletScanReader {
    std::wstring path,name;
    TabletDeviceIdentity identity;
    std::vector<TabletDeviceIdentity> volumes;
};
struct TabletScanResult {
    std::vector<TabletScanReader> readers;
    unsigned rejected{};
    bool incomplete{};
};
inline bool TabletScanReaderAllowed(const TabletDeviceIdentity& info,bool descriptor)noexcept{
    return descriptor&&info.hidClass&&info.systemControl&&!info.consumerControl&&info.started&&info.healthy&&!info.instance.empty()&&!info.parent.empty();
}
inline std::vector<TabletDeviceIdentity> TabletScanVolumeCandidates(const TabletDeviceIdentity& reader,const std::vector<TabletDeviceIdentity>& siblings){
    std::vector<TabletDeviceIdentity> out;
    for(auto const& candidate:siblings)if(TabletVolumeTargetAllowed(reader,candidate)&&
        std::none_of(out.begin(),out.end(),[&](auto const& old){return TabletIdEqual(old.instance,candidate.instance);}))out.push_back(candidate);
    return out;
}
inline std::wstring TabletScanName(DEVINST node,const std::wstring& fallback){
    for(const auto* key:{&DEVPKEY_Device_FriendlyName,&DEVPKEY_Device_DeviceDesc}){
        DEVPROPTYPE type{};ULONG bytes{};
        if(CM_Get_DevNode_PropertyW(node,key,&type,nullptr,&bytes,0)!=CR_BUFFER_SMALL||type!=DEVPROP_TYPE_STRING||bytes<2||bytes>4096||bytes%sizeof(wchar_t))continue;
        std::vector<wchar_t> name(bytes/sizeof(wchar_t)+1);
        if(CM_Get_DevNode_PropertyW(node,key,&type,reinterpret_cast<PBYTE>(name.data()),&bytes,0)==CR_SUCCESS&&type==DEVPROP_TYPE_STRING&&name[0])return name.data();
    }
    return fallback;
}
template<class Cancelled> TabletScanResult ScanTabletDevices(Cancelled cancelled){
    TabletScanResult result;
    const auto paths=TabletHidPaths();
    if(paths.size()>64){result.incomplete=true;return result;}
    for(auto const& path:paths){
        if(cancelled()){result.incomplete=true;return result;}
        auto node=TabletReaderNode(path);
        auto identity=node?ReadTabletDeviceIdentity(*node):std::nullopt;
        if(!identity||!TabletScanReaderAllowed(*identity,TabletReaderDescriptor(path))){++result.rejected;continue;}
        TabletScanReader reader{path,TabletScanName(*node,identity->instance),*identity,{}};
        DEVINST parent{},child{};
        if(CM_Get_Parent(&parent,*node,0)!=CR_SUCCESS){result.incomplete=true;return result;}
        auto status=CM_Get_Child(&child,parent,0);
        std::vector<TabletDeviceIdentity> siblings;
        unsigned count=0;
        while(status==CR_SUCCESS){
            if(cancelled()||++count>128){result.incomplete=true;return result;}
            auto info=ReadTabletDeviceIdentity(child);
            if(info)siblings.push_back(std::move(*info));
            DEVINST next{};status=CM_Get_Sibling(&next,child,0);child=next;
        }
        if(status!=CR_NO_SUCH_DEVNODE){result.incomplete=true;return result;}
        reader.volumes=TabletScanVolumeCandidates(reader.identity,siblings);
        if(reader.volumes.size()>16||result.readers.size()>=16){result.incomplete=true;return result;}
        result.readers.push_back(std::move(reader));
    }
    return result;
}
// Detached bounded scan owns only its shared data; never touches panel HWND
// or settings. Cancel invalidates results even if a device API is stalled.
struct TabletScanJob {
    std::atomic_bool cancel{},done{};
    TabletScanResult result;
    void Run()noexcept{
        try{result=ScanTabletDevices([&]{return cancel.load();});}
        catch(...){result.incomplete=true;}
        done.store(true,std::memory_order_release);
    }
};
}