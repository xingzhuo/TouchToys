#pragma once
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <winrt/base.h>
#include <mutex>
#include "center_controls.h"
#include "owner_operation_gate.h"
#include <utility>

namespace touchtoys::app {

// Core Audio invokes these callbacks off the UI thread. The message carries
// no borrowed COM pointers and the window re-reads the current endpoint.
struct AudioListener : winrt::implements<AudioListener, IAudioEndpointVolumeCallback, IMMNotificationClient> {
    CallbackLifetime lifetime;
    explicit AudioListener(std::shared_ptr<CenterWake> target,AsyncDrain& drain) : lifetime(drain),wake(std::move(target)) {}
    std::mutex mutex;
    std::shared_ptr<CenterWake> wake;
    void Disconnect()noexcept{std::lock_guard lock(mutex);wake.reset();}
    void Notify(unsigned flags)noexcept{std::lock_guard lock(mutex);if(wake)wake->Signal(flags);}
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) noexcept override {
        Notify(CenterVolumeChanged);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) noexcept override {
        if (flow == eRender && role == eConsole) Notify(CenterOutputChanged);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) noexcept override { return S_OK; }
};

struct AudioWatch {
    winrt::com_ptr<AudioListener> listener;
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::com_ptr<IAudioEndpointVolume> endpoint;
    bool registered{},endpointRegistered{},stopFault{};
    OwnerOperationGate operations;
    bool StopConfirmed()const noexcept{return operations.Idle()&&!stopFault&&!listener&&!enumerator&&!endpoint&&!registered&&!endpointRegistered;}

private:
    void RemoveEndpoint(const winrt::com_ptr<IAudioEndpointVolume>& value,const winrt::com_ptr<AudioListener>& target)noexcept{
        if(!value||!target||FAILED(value->UnregisterControlChangeNotify(target.get())))stopFault=true;
    }
    void RemoveEnumerator(const winrt::com_ptr<IMMDeviceEnumerator>& value,const winrt::com_ptr<AudioListener>& target)noexcept{
        if(!value||!target||FAILED(value->UnregisterEndpointNotificationCallback(target.get())))stopFault=true;
    }
    void BindOutputImpl(const OwnerOperationGate::Scope& operation)noexcept{
        auto target=listener;
        auto source=enumerator;
        auto previous=std::exchange(endpoint,nullptr);
        const bool wasRegistered=std::exchange(endpointRegistered,false);
        if(wasRegistered)RemoveEndpoint(previous,target);
        if(stopFault||!operation||!target||!source)return;
        winrt::com_ptr<IMMDevice> device;
        if(FAILED(source->GetDefaultAudioEndpoint(eRender,eConsole,device.put()))||!operation||!device)return;
        winrt::com_ptr<IAudioEndpointVolume> next;
        if(FAILED(device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,next.put_void()))||!operation||!next)return;
        if(FAILED(next->RegisterControlChangeNotify(target.get()))){stopFault=true;return;}
        if(!operation){RemoveEndpoint(next,target);return;}
        endpoint=std::move(next);endpointRegistered=true;
    }
public:
    void BindOutput() noexcept {
        OwnerOperationGate::Scope operation(operations);
        if(operation)BindOutputImpl(operation);
    }
    void Stop() noexcept {
        OwnerOperationGate::Scope stopping(operations,true);
        auto target=std::exchange(listener,nullptr);
        auto source=std::exchange(enumerator,nullptr);
        auto output=std::exchange(endpoint,nullptr);
        const bool removeSource=std::exchange(registered,false);
        const bool removeOutput=std::exchange(endpointRegistered,false);
        if(target)target->Disconnect();
        if(removeSource)RemoveEnumerator(source,target);
        if(removeOutput)RemoveEndpoint(output,target);
    }
    void Start(std::shared_ptr<CenterWake> wake,AsyncDrain& drain) {
        if(!operations.Idle())return;
        Stop();
        if(!StopConfirmed())return;
        OwnerOperationGate::Scope operation(operations);
        if(!operation)return;
        auto target=winrt::make_self<AudioListener>(std::move(wake),drain);
        // Publish the disconnectable callback before entering COM.
        listener=target;
        winrt::com_ptr<IMMDeviceEnumerator> source;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(source.put())))||!operation||!source)return;
        if(FAILED(source->RegisterEndpointNotificationCallback(target.get()))){stopFault=true;return;}
        if(!operation){RemoveEnumerator(source,target);return;}
        enumerator=std::move(source);registered=true;
        BindOutputImpl(operation);
    }
    ~AudioWatch() { Stop(); }
};
}