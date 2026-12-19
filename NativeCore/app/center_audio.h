#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <winrt/base.h>
#include <optional>
#include <algorithm>
#include <cmath>
namespace touchtoys::app {
struct CenterAudioState {int level;bool muted;};
enum class CenterAudioAction {Read,SetLevel,SetMute,ToggleMute};
// Shared endpoint transaction. Guard is checked after every potentially
// reentrant COM call and before each mutation. No retained COM objects.
template<class Guard>
std::optional<CenterAudioState> CenterAudio(CenterAudioAction action,int value,Guard current)noexcept{
    if(!current())return {};
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::com_ptr<IMMDevice> device;
    winrt::com_ptr<IAudioEndpointVolume> endpoint;
    HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(enumerator.put()));
    if(FAILED(hr)||!current())return {};
    hr=enumerator->GetDefaultAudioEndpoint(eRender,eConsole,device.put());
    if(FAILED(hr)||!current())return {};
    hr=device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,endpoint.put_void());
    if(FAILED(hr)||!current())return {};
    if(action==CenterAudioAction::SetLevel){
        if(value<0||value>100)return {};
        hr=endpoint->SetMasterVolumeLevelScalar(float(value)/100.f,nullptr);
        if(FAILED(hr)||!current())return {};
        // Avoid redundant mute notifications while retaining slider unmute behavior.
    }
    BOOL muted{};
    hr=endpoint->GetMute(&muted);
    if(FAILED(hr)||!current())return {};
    if(action==CenterAudioAction::SetLevel && (muted!=FALSE)!=(value==0)){
        hr=endpoint->SetMute(value==0,nullptr);
        if(FAILED(hr)||!current())return {};
        hr=endpoint->GetMute(&muted);
        if(FAILED(hr)||!current())return {};
    }
    if(action==CenterAudioAction::SetMute||action==CenterAudioAction::ToggleMute){
        hr=endpoint->SetMute(action==CenterAudioAction::ToggleMute?!muted:value!=0,nullptr);
        if(FAILED(hr)||!current())return {};
        hr=endpoint->GetMute(&muted);
        if(FAILED(hr)||!current())return {};
    }
    float level{};
    hr=endpoint->GetMasterVolumeLevelScalar(&level);
    if(FAILED(hr)||!current()||!std::isfinite(level)||level<0||level>1)return {};
    return CenterAudioState{int(std::lround(level*100)),muted!=FALSE};
}
}