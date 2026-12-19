#pragma once
#include "../input/tablet_device_scan.h"
#include <winrt/base.h>
namespace touchtoys::app {
struct TabletSelectionPair {
    std::wstring path,target;
    input::TabletDeviceIdentity readerIdentity;
};
inline std::optional<TabletSelectionPair> SelectTabletCandidate(const input::TabletScanResult& result,uint32_t reader,uint32_t volume){
    if(result.incomplete||reader>=result.readers.size())return {};
    const auto& r=result.readers[reader];
    if(r.path.empty()||(volume!=UINT32_MAX&&volume>=r.volumes.size()))return {};
    return TabletSelectionPair{r.path,volume==UINT32_MAX?std::wstring{}:r.volumes[volume].instance,r.identity};
}
inline bool RevalidateTabletCandidate(const TabletSelectionPair& pair)noexcept{
    using namespace touchtoys::input;
    try{
        auto node=TabletReaderNode(pair.path);
        auto identity=node?ReadTabletDeviceIdentity(*node):std::nullopt;
        return identity&&TabletScanReaderAllowed(*identity,TabletReaderDescriptor(pair.path))&&
            TabletIdEqual(identity->instance,pair.readerIdentity.instance)&&TabletIdEqual(identity->parent,pair.readerIdentity.parent)&&
            (pair.target.empty()||ValidateTabletVolumeTarget(pair.path,pair.target).has_value());
    }catch(...){return false;}
}
struct SettingsTabletOwnerCommit {
    GUID revision{};
    uint64_t epoch{};
    winrt::handle process;
    HWND window{};
    DWORD pid{};
    bool Live()const noexcept{
        DWORD current{};
        return process&&GetProcessId(process.get())==pid&&WaitForSingleObject(process.get(),0)==WAIT_TIMEOUT&&
            window&&IsWindowVisible(window)&&GetForegroundWindow()==window&&GetWindowThreadProcessId(window,&current)&&current==pid;
    }
};
struct TabletSelectionCommit:SettingsTabletOwnerCommit {TabletSelectionPair pair;};
struct TabletModeCommit:SettingsTabletOwnerCommit {uint8_t mode{};};
}