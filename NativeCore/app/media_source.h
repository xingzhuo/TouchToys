#pragma once
#include <winrt/Windows.Media.Control.h>
#include <appmodel.h>
#include "text.h"
#include <propsys.h>
#include <propkey.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <memory>
#include <mutex>
#include "center_controls.h"
#include "checked_subscription.h"
#include "owner_operation_gate.h"

namespace touchtoys::app {
struct MediaSource {
    using Manager = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
    using Request = winrt::Windows::Foundation::IAsyncOperation<Manager>;
    struct CallbackGate{
        std::mutex mutex;std::shared_ptr<CenterWake> wake;AsyncDrain::Ticket ticket;
        void Notify(unsigned flags,bool finished=false){
            std::lock_guard guard(mutex);
            if(wake)wake->Signal(flags);
            if(finished)ticket.Complete();
        }
        void Disconnect(){std::lock_guard guard(mutex);wake.reset();}
    };
    std::shared_ptr<CallbackGate> gate;
    bool stopFault{};
    OwnerOperationGate operations;
    AsyncDrain* drain_{}; // UI-owner only; cleared on stop
    Request pending{nullptr};
    Manager manager{nullptr};
    using Session = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
    Session selected{nullptr};
    using SessionInterface=winrt::Windows::Media::Control::IGlobalSystemMediaTransportControlsSession;
    using ManagerInterface=winrt::Windows::Media::Control::IGlobalSystemMediaTransportControlsSessionManager;
    CheckedSubscription<SessionInterface,&winrt::impl::abi_t<SessionInterface>::remove_MediaPropertiesChanged> properties;
    CheckedSubscription<SessionInterface,&winrt::impl::abi_t<SessionInterface>::remove_PlaybackInfoChanged> playback;
    CheckedSubscription<ManagerInterface,&winrt::impl::abi_t<ManagerInterface>::remove_CurrentSessionChanged> sessions;

    bool StopConfirmed()const noexcept{return operations.Idle()&&!stopFault&&!pending&&!gate&&!manager&&!selected&&!drain_&&properties.Confirmed()&&playback.Confirmed()&&sessions.Confirmed();}
    void CancelRequest(const Request& request)noexcept{
        if(request){try{request.Cancel();}catch(...){stopFault=true;}}
    }
    void Stop() noexcept {
        OwnerOperationGate::Scope stopping(operations,true);
        auto callback=std::exchange(gate,nullptr);
        auto request=std::exchange(pending,nullptr);
        auto oldManager=std::exchange(manager,nullptr);
        auto oldSession=std::exchange(selected,nullptr);
        drain_=nullptr;
        if(callback)callback->Disconnect();
        properties.Reset();playback.Reset();sessions.Reset();
        CancelRequest(request);
    }
    void Start(std::shared_ptr<CenterWake> wake,AsyncDrain& drain) {
        if(!operations.Idle())return;
        Stop();
        if(!StopConfirmed())return;
        OwnerOperationGate::Scope operation(operations);
        if(!operation)return;
        auto ticket=drain.Admit();if(!ticket){stopFault=true;return;}
        auto callback=std::make_shared<CallbackGate>();
        callback->wake=std::move(wake);callback->ticket=std::move(ticket);
        // Admit the completion delegate before any reentrant COM call.
        auto completed=TrackedCallback(drain,[callback](auto const&, auto){callback->Notify(CenterMediaChanged,true);});
        gate=callback;drain_=&drain;
        Request request{nullptr};
        try{
            request=Manager::RequestAsync();
            request.Completed(completed);
            if(!operation){CancelRequest(request);return;}
            pending=std::move(request);
        }catch(...){
            stopFault=true;
            CancelRequest(request);
            if(operation)Stop();
            throw;
        }
    }

    struct Lookup {
        std::wstring id;
        wchar_t title[512]{};
        bool releaseConfirmed{true};
        bool RecordRelease(bool clean)noexcept{releaseConfirmed=releaseConfirmed&&clean;return releaseConfirmed;}
        bool ReleaseProperty(PROPVARIANT& property)noexcept{return RecordRelease(SUCCEEDED(PropVariantClear(&property)));}
        bool ReleaseProcess(winrt::handle& process)noexcept{
            const auto raw=process.detach();
            return RecordRelease(!raw||CloseHandle(raw)!=FALSE);
        }
    };

    static BOOL CALLBACK FindSource(HWND window, LPARAM context) {
        auto& lookup = *reinterpret_cast<Lookup*>(context);
        if (!IsWindowVisible(window) || !GetWindowTextLengthW(window)) return TRUE;
        winrt::com_ptr<IPropertyStore> properties;
        PROPVARIANT property{};
        bool match = false;
        if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(properties.put()))) &&
            SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &property)) && property.vt == VT_LPWSTR &&
            property.pwszVal) match = !_wcsicmp(property.pwszVal, lookup.id.c_str());
        if(!lookup.ReleaseProperty(property))return FALSE;
        if (!match) {
            DWORD pid{};
            GetWindowThreadProcessId(window, &pid);
            winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
            if (!process) return TRUE;
            wchar_t id[APPLICATION_USER_MODEL_ID_MAX_LENGTH + 1]{};
            UINT32 size = ARRAYSIZE(id);
            match = GetApplicationUserModelId(process.get(), &size, id) == ERROR_SUCCESS &&
                !_wcsicmp(id, lookup.id.c_str());
            if (!match) {
                wchar_t path[MAX_PATH]{};
                DWORD length = ARRAYSIZE(path);
                if (QueryFullProcessImageNameW(process.get(), 0, path, &length)) {
                    auto name = wcsrchr(path, L'\\');
                    match = !_wcsicmp(name ? name + 1 : path, lookup.id.c_str());
                }
            }
            if(!lookup.ReleaseProcess(process))return FALSE;
        }
        if (match && GetWindowTextW(window, lookup.title, ARRAYSIZE(lookup.title))) return FALSE;
        return TRUE;
    }

    struct TitleResult{std::wstring title;bool releaseConfirmed{true};};
    static TitleResult WindowTitle(const Session& session){
        if(!session)return {};
        Lookup lookup{std::wstring(session.SourceAppUserModelId())};
        if(!lookup.id.empty())EnumWindows(FindSource,reinterpret_cast<LPARAM>(&lookup));
        return {lookup.releaseConfirmed?std::wstring(lookup.title):std::wstring{},lookup.releaseConfirmed};
    }
    void Refresh(HWND label) {
        OwnerOperationGate::Scope operation(operations);
        if(!operation||!gate||!drain_)return;
        auto callback=gate;
        auto* drain=drain_;
        try {
            if(pending){
                auto request=pending;
                const auto status=request.Status();
                if(!operation||status==winrt::Windows::Foundation::AsyncStatus::Started)return;
                pending=nullptr;
                auto result=request.GetResults();
                if(!operation)return;
                manager=result;
                if(result){
                    auto source=result.as<ManagerInterface>();
                    if(!operation)return;
                    sessions.Subscribe(std::move(source),[callback,drain](const auto& subscribing){
                        return subscribing.CurrentSessionChanged(TrackedCallback(*drain,[callback](auto const&,auto const&){callback->Notify(CenterMediaChanged);}));
                    });
                    if(!operation)return;
                }
            }
            auto currentManager=manager;
            auto session=currentManager?currentManager.GetCurrentSession():nullptr;
            if(!operation)return;
            if(session!=selected){
                properties.Reset();if(!operation)return;
                playback.Reset();if(!operation)return;
                selected=session;
                if(session){
                    auto source=session.as<SessionInterface>();
                    if(!operation)return;
                    properties.Subscribe(source,[callback,drain](const auto& subscribing){
                        return subscribing.MediaPropertiesChanged(TrackedCallback(*drain,[callback](auto const&,auto const&){callback->Notify(CenterArtworkChanged);}));
                    });
                    if(!operation)return;
                    playback.Subscribe(std::move(source),[callback,drain](const auto& subscribing){
                        return subscribing.PlaybackInfoChanged(TrackedCallback(*drain,[callback](auto const&,auto const&){callback->Notify(CenterMediaChanged);}));
                    });
                    if(!operation)return;
                }
            }
            if (!session) { SetWindowTextW(label, touchtoys::app::Tr(L"暂无媒体")); return; }
            if(!label)return;
            auto result=WindowTitle(session);
            if(!result.releaseConfirmed)stopFault=true;
            const auto& title=result.title;
            if(!operation)return;
            SetWindowTextW(label, !title.empty() ? title.c_str() : touchtoys::app::Tr(L"媒体来源窗口不可用"));
        } catch (...) {
            if(!operation)return;
            properties.Reset();if(!operation)return;
            playback.Reset();if(!operation)return;
            selected=nullptr;
            if(operation)SetWindowTextW(label,touchtoys::app::Tr(L"媒体暂不可用"));
        }
    }
};
}