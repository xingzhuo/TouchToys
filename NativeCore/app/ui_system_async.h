#pragma once
#include "../ipc/ui_runtime.h"
#include "center_system.h"
#include "media_source.h"
namespace touchtoys::app {
using UiSystemRequest=touchtoys::ipc::UiRuntimeMailbox::Request;
inline void LaunchUiBrightness(WaitableJobThread& worker,AsyncDrain& drain,std::shared_ptr<UiSystemRequest> request){
    auto ticket=drain.Admit();
    if(!ticket){request->Finish({});return;}
    auto owned=std::make_shared<AsyncDrain::Ticket>(std::move(ticket));
    if(!worker.Start([request,owned]() noexcept{
        input::DesktopGate desktop;
        auto guard=[&]{return request->Live()&&desktop.CanInteract();};
        const auto op=uint32_t(request->op);
        auto target=op>=300?std::optional<int>(int(op-300)):std::optional<int>{};
        auto level=CenterBrightness(target,guard);
        request->Finish(level?uint8_t(*level):uint8_t(255));
        owned->Complete();
    })){owned->Complete();request->Finish({});}
}
inline winrt::fire_and_forget QueryUiMedia(std::shared_ptr<UiSystemRequest> request,CenterFrameLifetime lifetime){
    uint8_t state=0;
    try{
        using namespace winrt::Windows::Media::Control;
        if(request->Live()){
            auto manager=co_await GlobalSystemMediaTransportControlsSessionManager::RequestAsync();
            input::DesktopGate desktop;
            if(request->Live()&&desktop.CanInteract()&&manager){
                auto session=manager.GetCurrentSession();
                if(session){
                    auto caps=CenterMediaCapabilities(session);
                    state=uint8_t(16|(caps.previous?1:0)|(caps.toggle?2:0)|(caps.next?4:0)|(caps.playing?8:0));
                }
            }
        }
    }catch(...){}
    request->Finish(state);lifetime.terminal=true;
}
inline constexpr DWORD UiMediaLeaseMs=120000;
class UiMediaLease {
public:
    struct Entry {
        GUID token{};
        MediaSource::Manager manager{nullptr};
        MediaSource::Session session{nullptr};
        ULONGLONG expires{};
    };
private:
    std::mutex lock_;
    std::shared_ptr<Entry> entry_;
    uint64_t generation_{};
public:
    uint64_t Clear(){
        std::shared_ptr<Entry> old;
        uint64_t generation;
        {std::lock_guard lock(lock_);old=std::move(entry_);generation=++generation_;}
        return generation;
    }
    bool Publish(uint64_t generation,std::shared_ptr<Entry> entry,const UiSystemRequest& request){
        std::lock_guard lock(lock_);
        if(generation!=generation_||!request.Live()||entry_)return false;
        entry_=std::move(entry);return true;
    }
    std::shared_ptr<Entry> Take(GUID token){
        std::shared_ptr<Entry> entry;
        {std::lock_guard lock(lock_);
            if(!entry_||!InlineIsEqualGUID(entry_->token,token))return {};
            entry=std::move(entry_);
        }
        if(GetTickCount64()>=entry->expires)return {};
        return entry;
    }
    bool Empty(){std::lock_guard lock(lock_);return !entry_;}
};
inline uint8_t UiMediaMask(MediaCapabilities caps)noexcept{
    return uint8_t(16|(caps.previous?1:0)|(caps.toggle?2:0)|(caps.next?4:0)|(caps.playing?8:0));
}
inline winrt::fire_and_forget SnapshotUiMedia(std::shared_ptr<UiSystemRequest> request,CenterFrameLifetime lifetime,
    std::shared_ptr<UiMediaLease> lease,uint64_t generation,ULONGLONG expires){
    touchtoys::ipc::UiRuntimeReply reply;
    bool cleanupConfirmed=true;
    try{
        if(request->Live()){
            auto manager=co_await MediaSource::Manager::RequestAsync();
            input::DesktopGate desktop;
            if(request->Live()&&desktop.CanInteract()&&manager){
                auto session=manager.GetCurrentSession();
                if(session){
                    auto caps=CenterMediaCapabilities(session);
                    auto lookup=MediaSource::WindowTitle(session);
                    cleanupConfirmed=lookup.releaseConfirmed;
                    auto title=winrt::to_string(lookup.title);
                    auto entry=std::make_shared<UiMediaLease::Entry>();
                    winrt::check_hresult(CoCreateGuid(&entry->token));
                    entry->manager=manager;entry->session=session;entry->expires=expires;
                    if(cleanupConfirmed&&title.size()<=2048&&request->Live()&&desktop.CanInteract()&&manager.GetCurrentSession()==session&&
                        lease->Publish(generation,entry,*request)){
                        reply.state=UiMediaMask(caps);reply.token=entry->token;reply.title=std::move(title);
                    }
                }
            }
        }
    }catch(...){}
    request->FinishDetailed(std::move(reply));
    // Do not convert an unconfirmed lookup release into clean drain evidence.
    lifetime.terminal=cleanupConfirmed;
}
inline winrt::fire_and_forget ExecuteUiMedia(std::shared_ptr<UiSystemRequest> request,CenterFrameLifetime lifetime,
    std::shared_ptr<UiMediaLease::Entry> entry,MediaCommand command){
    bool ok=false;
    try{
        input::DesktopGate desktop;
        auto current=[&]{return request->Live()&&desktop.CanInteract()&&GetTickCount64()<entry->expires&&
            entry->manager.GetCurrentSession()==entry->session;};
        if(current()&&MediaCanExecute(CenterMediaCapabilities(entry->session),command)&&current()){
            switch(command){
            case MediaCommand::Previous:ok=co_await entry->session.TrySkipPreviousAsync();break;
            case MediaCommand::Toggle:ok=co_await entry->session.TryTogglePlayPauseAsync();break;
            case MediaCommand::Next:ok=co_await entry->session.TrySkipNextAsync();break;
            }
        }
    }catch(...){}
    request->Finish(uint8_t(ok));lifetime.terminal=true;
}
}