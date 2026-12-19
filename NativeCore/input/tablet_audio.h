#pragma once
#include "tablet_volume_policy.h"
#include "desktop_gate.h"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <winrt/base.h>
namespace touchtoys::input {
// MTA worker only. Rebind to the current default endpoint for each capture
// and restoration; never apply a snapshot to a different output device.
class TabletAudioEndpoint {
    winrt::com_ptr<IMMDeviceEnumerator> enumerator_;
    bool OpenDefault(winrt::com_ptr<IAudioEndpointVolume>& volume,std::wstring& id)noexcept{
        try{
            if(!enumerator_&&FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(enumerator_.put()))))return false;
            winrt::com_ptr<IMMDevice> device;
            if(FAILED(enumerator_->GetDefaultAudioEndpoint(eRender,eConsole,device.put())))return false;
            LPWSTR raw{};if(FAILED(device->GetId(&raw))||!raw)return false;
            std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> key(raw,CoTaskMemFree);id=raw;
            return SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,volume.put_void()));
        }catch(...){return false;}
    }
public:
    std::optional<TabletAudioSnapshot> Capture(uint64_t now)noexcept{
        TabletAudioSnapshot s;winrt::com_ptr<IAudioEndpointVolume> volume;
        BOOL muted{};
        if(!OpenDefault(volume,s.endpoint)||FAILED(volume->GetMasterVolumeLevelScalar(&s.level))||FAILED(volume->GetMute(&muted)))return {};
        s.muted=muted!=FALSE;s.captured=now;
        if(!ValidTabletAudio(s))return {};
        return s;
    }
    template<class Live>bool Restore(const TabletAudioSnapshot& before,DesktopGate& gate,Live live)noexcept{
        TabletAudioSnapshot current;winrt::com_ptr<IAudioEndpointVolume> volume;BOOL muted{};
        if(!live()||!gate.CanInteract()||!OpenDefault(volume,current.endpoint)||FAILED(volume->GetMasterVolumeLevelScalar(&current.level))||FAILED(volume->GetMute(&muted)))return false;
        current.muted=muted!=FALSE;
        if(!MayRestoreTabletAudio(before,current,live()&&gate.CanInteract()))return false;
        if(current.level!=before.level&&(!live()||!gate.CanInteract()||FAILED(volume->SetMasterVolumeLevelScalar(before.level,nullptr))))return false;
        if(FAILED(volume->GetMute(&muted)))return false;
        if((muted!=FALSE)!=before.muted&&(!live()||!gate.CanInteract()||FAILED(volume->SetMute(before.muted,nullptr))))return false;
        return true;
    }
};
}