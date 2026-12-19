#pragma once
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Media.Control.h>
#include <atomic>
#include <memory>
#include <array>
#include <windows.h>
#include <mutex>
#include <algorithm>
#include <optional>
#include <tuple>
#include "async_drain.h"
namespace touchtoys::app {
enum class RadioValue { Unknown,Unavailable,Off,On,Disabled };
enum class RadioCommand { Wifi,Bluetooth };
enum class MediaCommand { Previous,Toggle,Next };
inline RadioValue RadioValueFor(winrt::Windows::Devices::Radios::RadioState s)noexcept{
    using S=winrt::Windows::Devices::Radios::RadioState;
    switch(s){case S::On:return RadioValue::On;case S::Off:return RadioValue::Off;case S::Disabled:return RadioValue::Disabled;default:return RadioValue::Unknown;}
}
inline bool RadioCanToggle(RadioValue value)noexcept{return value==RadioValue::On||value==RadioValue::Off;}
inline bool RadioTargetOn(RadioValue value)noexcept{return value==RadioValue::Off;}
struct MediaCapabilities {bool previous{},toggle{},next{},playing{};};
inline bool MediaCanExecute(MediaCapabilities c,MediaCommand command)noexcept{
    switch(command){case MediaCommand::Previous:return c.previous;case MediaCommand::Next:return c.next;case MediaCommand::Toggle:return c.toggle;}return false;
}
enum CenterWakeFlags:unsigned {CenterCompletion=1,CenterRadioChanged=2,CenterPowerChanged=4,CenterWorkChanged=8,CenterNetworkChanged=16,CenterMediaChanged=32,CenterArtworkChanged=64,CenterVolumeChanged=128,CenterOutputChanged=256};
class CenterWake {
    std::mutex mutex_;
    HWND owner_{};
    bool queued_{},closed_{},fault_{};
    unsigned pending_{};
    UINT message_;
public:
    static constexpr UINT Message=WM_APP+88;
    explicit CenterWake(UINT message=Message):message_(message){}
    void Attach(HWND hwnd){std::lock_guard guard(mutex_);if(closed_)return;owner_=hwnd;queued_=false;pending_=0;}
    bool Close()noexcept{std::lock_guard guard(mutex_);closed_=true;owner_=nullptr;queued_=false;pending_=0;return !fault_;}
    void Signal(unsigned flags=CenterCompletion)noexcept{
        std::lock_guard guard(mutex_);
        if(!owner_)return;
        pending_|=flags;
        if(!queued_){queued_=PostMessageW(owner_,message_,0,0)!=FALSE;if(!queued_)fault_=true;}
    }
    bool Closed()noexcept{std::lock_guard guard(mutex_);return closed_&&!owner_&&!queued_&&!pending_&&!fault_;}
    unsigned Take()noexcept{std::lock_guard guard(mutex_);auto flags=pending_;pending_=0;queued_=false;return flags;}
};
inline constexpr uint64_t CenterSafetyMs=1000;
inline void CenterEarlier(uint64_t& due,uint64_t next)noexcept{due=(std::min)(due,next);}
struct CenterRequest {
    std::atomic_bool cancelled{},done{},finishing{};
    bool success{};
    uint64_t generation{};
    std::shared_ptr<CenterWake> wake;
    AsyncDrain::Ticket shutdownTicket;
    explicit CenterRequest(uint64_t g):generation(g){}
    bool Live()const noexcept{return !cancelled.load();}
    bool Done()const noexcept{return done.load(std::memory_order_acquire);}
    void Finish(bool ok)noexcept{
        if(finishing.exchange(true,std::memory_order_acq_rel))return;
        success=ok;done.store(true,std::memory_order_release);
        if(wake)wake->Signal();shutdownTicket.Complete();
    }
};
// Own all coroutine parameters together; destruction of captured COM/request
// data precedes completion of the independent frame-lifetime ticket.
struct CenterFrameLifetime {
    AsyncDrain::Ticket ticket;
    bool terminal{};
    explicit CenterFrameLifetime(AsyncDrain::Ticket t)noexcept:ticket(std::move(t)){}
    CenterFrameLifetime(CenterFrameLifetime&&)=default;
    ~CenterFrameLifetime(){if(terminal)ticket.Complete();}
};
template<class Request,class... Args> struct CenterCoroutineFrame {
    CenterFrameLifetime lifetime;
    std::shared_ptr<Request> request;
    std::tuple<Args...> args;
    void Finish(bool ok)noexcept{request->Finish(ok);lifetime.terminal=true;}
};
template<class Fn,class Request,class... Args>
void LaunchCenterCoroutine(AsyncDrain& drain,Fn fn,const std::shared_ptr<Request>& request,Args&&... args)noexcept{
    if(!request->Live()){request->Finish(false);return;}
    auto ticket=drain.Admit();
    if(!ticket){request->Finish(false);return;}
    try{
        fn(CenterCoroutineFrame<Request,std::decay_t<Args>...>{
            CenterFrameLifetime(std::move(ticket)),request,{std::forward<Args>(args)...}});
    }catch(...){request->Finish(false);}
}
template<class... Requests>
void CancelCenterRequests(const Requests&... requests)noexcept{
    ((requests?void(requests->cancelled.store(true,std::memory_order_release)):void()),...);
}
// Only the UI owner calls this, after terminal admission closure. Never
// release unfinished request state as evidence that the producer has stopped.
template<class... Requests>
bool ReleaseCompletedCenterRequests(Requests&... requests)noexcept{
    if(!((!requests||requests->Done())&&...))return false;
    (requests.reset(),...);
    return true;
}
inline bool CenterResultCurrent(const CenterRequest& r,uint64_t generation,bool visible)noexcept{
    return r.Done()&&r.Live()&&visible&&r.generation==generation;
}
struct RadioReadRequest:CenterRequest {
    std::array<RadioValue,2> values{RadioValue::Unavailable,RadioValue::Unavailable};
    std::array<winrt::Windows::Devices::Radios::Radio,2> radios{nullptr,nullptr};
    using CenterRequest::CenterRequest;
};
inline winrt::fire_and_forget ReadCenterRadios(CenterCoroutineFrame<RadioReadRequest> work){
    auto& request=work.request;
    using namespace winrt::Windows::Devices::Radios;
    bool ok=false;
    try{
        if(!request->Live()){work.Finish(false);co_return;}
        auto radios=co_await Radio::GetRadiosAsync();
        if(request->Live()){
            std::array<bool,2> seen{};
            for(auto radio:radios){
                if(!request->Live())break;
                auto kind=radio.Kind();
                if(kind!=RadioKind::WiFi&&kind!=RadioKind::Bluetooth)continue;
                auto i=kind==RadioKind::WiFi?0u:1u;
                if(!seen[i]){seen[i]=true;request->radios[i]=radio;request->values[i]=RadioValueFor(radio.State());}
            }
            ok=request->Live();
        }
    }catch(...){}
    work.Finish(ok);
}
inline winrt::fire_and_forget ToggleCenterRadio(CenterCoroutineFrame<CenterRequest,RadioCommand> work){
    auto& request=work.request;const auto command=std::get<0>(work.args);
    using namespace winrt::Windows::Devices::Radios;
    bool ok=false;
    try{
        if(request->Live()&&(co_await Radio::RequestAccessAsync())==RadioAccessStatus::Allowed&&request->Live()){
            auto radios=co_await Radio::GetRadiosAsync();
            for(auto radio:radios){
                if(!request->Live())break;
                if(radio.Kind()!=(command==RadioCommand::Wifi?RadioKind::WiFi:RadioKind::Bluetooth))continue;
                auto value=RadioValueFor(radio.State());
                if(RadioCanToggle(value)&&request->Live())ok=(co_await radio.SetStateAsync(RadioTargetOn(value)?RadioState::On:RadioState::Off))==RadioAccessStatus::Allowed;
                break; // preserve legacy first-matching-radio behavior
            }
        }
    }catch(...){}
    work.Finish(ok);
}
using CenterMediaSession=winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
inline MediaCapabilities CenterMediaCapabilities(const CenterMediaSession& session)noexcept{
    using namespace winrt::Windows::Media::Control;
    try{
        if(!session)return {};
        auto info=session.GetPlaybackInfo();if(!info)return {};
        auto c=info.Controls();if(!c)return {};
        return {c.IsPreviousEnabled(),c.IsPlayPauseToggleEnabled(),c.IsNextEnabled(),info.PlaybackStatus()==GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing};
    }catch(...){return {};}
}
inline winrt::fire_and_forget ExecuteCenterMedia(CenterCoroutineFrame<CenterRequest,CenterMediaSession,MediaCommand> work){
    auto& request=work.request;auto& session=std::get<0>(work.args);const auto command=std::get<1>(work.args);
    bool ok=false;
    try{
        if(request->Live()&&MediaCanExecute(CenterMediaCapabilities(session),command)&&request->Live()){
            switch(command){
            case MediaCommand::Previous:ok=co_await session.TrySkipPreviousAsync();break;
            case MediaCommand::Next:ok=co_await session.TrySkipNextAsync();break;
            case MediaCommand::Toggle:ok=co_await session.TryTogglePlayPauseAsync();break;
            }
        }
    }catch(...){}
    work.Finish(ok);
}
}