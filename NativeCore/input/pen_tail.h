#pragma once
#include "physical_state.h"
#include "../app/checked_subscription.h"
#include "../app/async_drain.h"
#include <winrt/Windows.Devices.Input.h>
#include <memory>
#include <mutex>
#include <deque>
namespace touchtoys::input {
class PenTailObserver {
    using Listener=winrt::Windows::Devices::Input::PenButtonListener;
    using Interface=winrt::Windows::Devices::Input::IPenButtonListener;
    struct Mailbox {
        std::mutex mutex;HWND target{};std::deque<PenGesture> events;
        void Push(PenGesture g) noexcept{
            try{std::lock_guard lock(mutex);if(!target||events.size()>=16)return;
                events.push_back(g);if(!PostMessageW(target,Message,0,0))events.pop_back();
            }catch(...){}
        }
    };
    std::shared_ptr<Mailbox> mailbox_=std::make_shared<Mailbox>();
    Listener listener_{nullptr};
    app::CheckedSubscription<Interface,&winrt::impl::abi_t<Interface>::remove_TailButtonClicked> clicked_;
    app::CheckedSubscription<Interface,&winrt::impl::abi_t<Interface>::remove_TailButtonDoubleClicked> doubled_;
    app::CheckedSubscription<Interface,&winrt::impl::abi_t<Interface>::remove_TailButtonLongPressed> held_;
    std::array<bool,3> subscribed_{},hotkeys_{};
    bool attempted_{},stopFault_{};
    HWND hwnd_{};
public:
    static constexpr UINT Message=WM_APP+76;
    static constexpr int FirstHotkey=0x7101;
    ~PenTailObserver(){Stop();}
    bool Start(HWND hwnd,const std::vector<PenBinding>& bindings,app::AsyncDrain& drain){
        if(attempted_||!hwnd)return false;
        attempted_=true;
        hwnd_=hwnd;{std::lock_guard lock(mailbox_->mutex);mailbox_->target=hwnd;}
        std::array<bool,3> wanted{};
        for(auto& b:bindings)if(PhysicalActionBound(b.action))wanted[size_t(b.gesture)]=true;
        try{listener_=Listener::GetDefault();}catch(...){}
        if(listener_){
            auto box=mailbox_;
            if(wanted[0])try{clicked_.Subscribe(listener_.as<Interface>(),[box,&drain](auto const& source){return source.TailButtonClicked(app::TrackedCallback(drain,[box](auto&&,auto&&){box->Push(PenGesture::Click);}));});subscribed_[0]=true;}catch(...){stopFault_=true;}
            if(wanted[1])try{doubled_.Subscribe(listener_.as<Interface>(),[box,&drain](auto const& source){return source.TailButtonDoubleClicked(app::TrackedCallback(drain,[box](auto&&,auto&&){box->Push(PenGesture::DoubleClick);}));});subscribed_[1]=true;}catch(...){stopFault_=true;}
            if(wanted[2])try{held_.Subscribe(listener_.as<Interface>(),[box,&drain](auto const& source){return source.TailButtonLongPressed(app::TrackedCallback(drain,[box](auto&&,auto&&){box->Push(PenGesture::LongPress);}));});subscribed_[2]=true;}catch(...){stopFault_=true;}
        }
        constexpr UINT keys[]={VK_F20,VK_F19,VK_F18};
        for(int i=0;i<3;++i)if(wanted[i])hotkeys_[i]=RegisterHotKey(hwnd,FirstHotkey+i,MOD_WIN|MOD_NOREPEAT,keys[i])!=FALSE;
        return std::any_of(subscribed_.begin(),subscribed_.end(),[](bool v){return v;})||std::any_of(hotkeys_.begin(),hotkeys_.end(),[](bool v){return v;});
    }
    std::optional<PenGesture> Hotkey(WPARAM id)const{
        if(id<FirstHotkey||id>=FirstHotkey+3||!hotkeys_[id-FirstHotkey])return {};
        return PenGesture(id-FirstHotkey);
    }
    std::optional<PenGesture> Pop(){
        std::lock_guard lock(mailbox_->mutex);if(mailbox_->events.empty())return {};
        auto g=mailbox_->events.front();mailbox_->events.pop_front();return g;
    }
    bool StopConfirmed()noexcept{
        Stop();return !stopFault_&&clicked_.Confirmed()&&doubled_.Confirmed()&&held_.Confirmed();
    }
    void Stop()noexcept{
        {std::lock_guard lock(mailbox_->mutex);mailbox_->target=nullptr;mailbox_->events.clear();}
        for(int i=0;i<3;++i)if(hotkeys_[i]){if(!UnregisterHotKey(hwnd_,FirstHotkey+i))stopFault_=true;hotkeys_[i]=false;}
        clicked_.Reset();doubled_.Reset();held_.Reset();
        listener_=nullptr;subscribed_={};hwnd_=nullptr;
    }
};
}