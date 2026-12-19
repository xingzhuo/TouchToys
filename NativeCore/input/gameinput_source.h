#pragma once
#include "xbox_poller.h"
#include <GameInput.h>
#include <winrt/base.h>
#include <mutex>
#include <atomic>
#include <cstring>
namespace touchtoys::input {
inline XINPUT_GAMEPAD TranslateGameInput(const GameInputGamepadState& g)noexcept{
    XINPUT_GAMEPAD result{};
    const std::pair<GameInputGamepadButtons,int> map[]={
        {GameInputGamepadMenu,XINPUT_GAMEPAD_START},{GameInputGamepadView,XINPUT_GAMEPAD_BACK},
        {GameInputGamepadA,XINPUT_GAMEPAD_A},{GameInputGamepadB,XINPUT_GAMEPAD_B},
        {GameInputGamepadX,XINPUT_GAMEPAD_X},{GameInputGamepadY,XINPUT_GAMEPAD_Y},
        {GameInputGamepadDPadUp,XINPUT_GAMEPAD_DPAD_UP},{GameInputGamepadDPadDown,XINPUT_GAMEPAD_DPAD_DOWN},
        {GameInputGamepadDPadLeft,XINPUT_GAMEPAD_DPAD_LEFT},{GameInputGamepadDPadRight,XINPUT_GAMEPAD_DPAD_RIGHT},
        {GameInputGamepadLeftShoulder,XINPUT_GAMEPAD_LEFT_SHOULDER},{GameInputGamepadRightShoulder,XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {GameInputGamepadLeftThumbstick,XINPUT_GAMEPAD_LEFT_THUMB},{GameInputGamepadRightThumbstick,XINPUT_GAMEPAD_RIGHT_THUMB}};
    for(auto [source,target]:map)if(g.buttons&source)result.wButtons|=WORD(target);
    auto axis=[](float v){return SHORT(std::lround(std::clamp(std::isfinite(v)?v:0.f,-1.f,1.f)*32767));};
    auto trigger=[](float v){return BYTE(std::lround(std::clamp(std::isfinite(v)?v:0.f,0.f,1.f)*255));};
    result.bLeftTrigger=trigger(g.leftTrigger);result.bRightTrigger=trigger(g.rightTrigger);
    result.sThumbLX=axis(g.leftThumbstickX);result.sThumbLY=axis(g.leftThumbstickY);
    result.sThumbRX=axis(g.rightThumbstickX);result.sThumbRY=axis(g.rightThumbstickY);
    return result;
}
enum class GameInputDelivery:uint8_t{Full,Recording};
inline bool GameInputSampleChanged(const std::optional<XINPUT_GAMEPAD>& previous,const XINPUT_GAMEPAD& raw,GameInputDelivery delivery)noexcept{
    if(!previous)return true;
    if(delivery==GameInputDelivery::Full)return std::memcmp(&*previous,&raw,sizeof(raw))!=0;
    const auto before=XboxSample::From(*previous),after=XboxSample::From(raw);
    // Recording consumes only buttons (including thresholded triggers) and
    // neutral transitions; preserve initial, release, and reconnect samples.
    return before.buttons!=after.buttons||before.neutral!=after.neutral;
}
struct ControllerEvent {size_t pad{};XboxSample sample{};uint64_t time{};};
class ControllerEventQueue {
    std::array<ControllerEvent,256> entries_{};
    size_t head_{},size_{};bool failed_{};
public:
    bool Push(ControllerEvent event)noexcept{
        if(failed_||size_==entries_.size()){failed_=true;size_=0;return false;}
        entries_[(head_+size_)%entries_.size()]=event;++size_;return true;
    }
    std::optional<ControllerEvent> Pop()noexcept{
        if(failed_||!size_)return {};
        auto e=entries_[head_];head_=(head_+1)%entries_.size();--size_;return e;
    }
    void Fail()noexcept{failed_=true;size_=0;}
    bool Failed()const noexcept{return failed_;}
};
// Owner notification coalescing is protected by State::mutex. A failed
// wake is sticky, even when the queue and runtime callbacks are retired.
class ControllerWakeDelivery {
    bool queued_{},fault_{};
public:
    template<class Post>bool Signal(Post post)noexcept{
        if(fault_)return false;
        if(!queued_){queued_=post();if(!queued_)fault_=true;}
        return !fault_;
    }
    void Clear()noexcept{queued_=false;}
    bool Confirmed()const noexcept{return !queued_&&!fault_;}
};
class GameInputSource {
    struct State{
        std::mutex mutex;
        HWND owner{};
        HANDLE wake{};
        bool Live()const noexcept{return owner||wake;}
        IGameInput* api{};
        ControllerWakeDelivery notification;GameInputDelivery delivery{GameInputDelivery::Full};
        ControllerEventQueue queue;
        struct Pad{winrt::com_ptr<IGameInputDevice> device;std::optional<XINPUT_GAMEPAD> last;};
        std::array<Pad,XUSER_MAX_COUNT> pads;
        void Notify()noexcept{if(Live()&&!notification.Signal([&]{return (wake?SetEvent(wake):PostMessageW(owner,Message,0,0))!=FALSE;}))queue.Fail();}
        void Fail()noexcept{queue.Fail();Notify();}
        size_t Find(IGameInputDevice* device)noexcept{
            for(size_t i=0;i<pads.size();++i)if(pads[i].device.get()==device)return i;
            return pads.size();
        }
        void Read(IGameInputDevice* device,const XINPUT_GAMEPAD& raw){
            std::lock_guard guard(mutex);if(!Live()||queue.Failed())return;
            auto i=Find(device);if(i>=pads.size())return;
            auto& p=pads[i];
            if(!GameInputSampleChanged(p.last,raw,delivery))return;
            p.last=raw;queue.Push({i,XboxSample::From(raw),GetTickCount64()});Notify();
        }
    };
    std::unique_ptr<State> state_;
    winrt::com_ptr<IGameInput> api_;
    HMODULE module_{};
    GameInputCallbackToken deviceToken_{},readingToken_{};
    inline static bool quarantined_{};
    bool registrationFault_{},unloadFault_{},deliveryFault_{};
    HRESULT startError_{S_OK};
    unsigned startStage_{};
    static void CALLBACK Reading(GameInputCallbackToken,void* ctx,IGameInputReading* reading,bool overrun)noexcept{
        auto& s=*static_cast<State*>(ctx);
        try{
            if(overrun){std::lock_guard guard(s.mutex);s.Fail();return;}
            winrt::com_ptr<IGameInputDevice> device;reading->GetDevice(device.put());
            GameInputGamepadState g{};if(device&&reading->GetGamepadState(&g))s.Read(device.get(),TranslateGameInput(g));
        }catch(...){std::lock_guard guard(s.mutex);s.Fail();}
    }
    static void CALLBACK Device(GameInputCallbackToken,void* ctx,IGameInputDevice* device,uint64_t,GameInputDeviceStatus status,GameInputDeviceStatus)noexcept{
        auto& s=*static_cast<State*>(ctx);
        try{
            {
                std::lock_guard guard(s.mutex);if(!s.Live()||s.queue.Failed()||!device)return;
                auto i=s.Find(device);
                const bool connected=(status&GameInputDeviceConnected)&&(status&GameInputDeviceInputEnabled);
                if(!connected){
                    if(i<s.pads.size()){s.queue.Push({i,{},GetTickCount64()});s.pads[i]={};s.Notify();}
                    return;
                }
                if(i<s.pads.size())return;
                for(i=0;i<s.pads.size();++i)if(!s.pads[i].device)break;
                if(i==s.pads.size())return;
                s.pads[i].device.copy_from(device);
            }
            // Seed neutral/held state once on connection; never query in a periodic timer.
            winrt::com_ptr<IGameInputReading> initial;
            if(SUCCEEDED(s.api->GetCurrentReading(GameInputKindGamepad,device,initial.put()))){
                GameInputGamepadState g{};if(initial->GetGamepadState(&g))s.Read(device,TranslateGameInput(g));
            }
        }catch(...){std::lock_guard guard(s.mutex);s.Fail();}
    }
public:
    static constexpr UINT Message=WM_APP+84;
    ~GameInputSource(){Stop();}
    bool Start(HWND owner,GameInputDelivery delivery=GameInputDelivery::Full,HANDLE wake=nullptr){
        if(state_||quarantined_||registrationFault_||unloadFault_||deliveryFault_||module_||(!owner&&!wake)||(owner&&wake))return false;
        startStage_=1;startError_=S_OK;
        module_=LoadLibraryExW(L"GameInput.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module_){startError_=HRESULT_FROM_WIN32(GetLastError());return false;}
        using Create=HRESULT(WINAPI*)(IGameInput**);
        auto create=reinterpret_cast<Create>(GetProcAddress(module_,"GameInputCreate"));
        startStage_=2;
        startError_=create?create(api_.put()):HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        if(FAILED(startError_)||!api_){if(SUCCEEDED(startError_))startError_=E_UNEXPECTED;Stop();return false;}
        try{state_=std::make_unique<State>();}catch(...){Stop();return false;}
        state_->owner=owner;state_->wake=wake;state_->api=api_.get();state_->delivery=delivery;
        api_->SetFocusPolicy(GameInputDefaultFocusPolicy);
        startStage_=3;
        startError_=api_->RegisterReadingCallback(nullptr,GameInputKindGamepad,0.0f,state_.get(),Reading,&readingToken_);
        if(SUCCEEDED(startError_)){
            startStage_=4;
            startError_=api_->RegisterDeviceCallback(nullptr,GameInputKindGamepad,GameInputDeviceConnected|GameInputDeviceInputEnabled,
                GameInputAsyncEnumeration,state_.get(),Device,&deviceToken_);
        }
        if(FAILED(startError_)){
            // E_NOTIMPL with no callback token is a clean capability refusal:
            // the runtime explicitly did not register a callback, so normal
            // teardown is safe and must not quarantine the source/module.
            if(startError_==E_NOTIMPL&&!readingToken_&&!deviceToken_){Stop();return false;}
            registrationFault_=true;Stop();return false;
        }
        startStage_=0;
        return true;
    }
    unsigned StartStage()const noexcept{return startStage_;}
    HRESULT StartError()const noexcept{return startError_;}
    bool Active()const noexcept{return bool(state_);}
    bool ShutdownConfirmed()const noexcept{return !state_&&!api_&&!module_&&!readingToken_&&!deviceToken_&&!quarantined_&&!registrationFault_&&!unloadFault_&&!deliveryFault_;}
    bool Failed(){if(!state_)return true;std::lock_guard guard(state_->mutex);return state_->queue.Failed();}
    std::optional<ControllerEvent> Pop(){
        if(!state_)return {};
        std::lock_guard guard(state_->mutex);auto e=state_->queue.Pop();if(!e)state_->notification.Clear();return e;
    }
    bool ContinueDrain(){
        if(!state_)return false;
        std::lock_guard guard(state_->mutex);
        if(!state_->Live()||state_->queue.Failed())return false;
        state_->notification.Clear();state_->Notify();return !state_->queue.Failed();
    }
    void Stop()noexcept{
        if(state_){
            std::lock_guard guard(state_->mutex);state_->owner=nullptr;state_->wake=nullptr;
            state_->notification.Clear();
            if(!state_->notification.Confirmed())deliveryFault_=true;
        }
        bool safe=true;
        if(api_){
            if(readingToken_){api_->StopCallback(readingToken_);safe=api_->UnregisterCallback(readingToken_,250000)&&safe;}
            if(deviceToken_){api_->StopCallback(deviceToken_);safe=api_->UnregisterCallback(deviceToken_,250000)&&safe;}
        }
        readingToken_=deviceToken_=0;
        if(!safe||registrationFault_){
            // Runtime did not acknowledge callback shutdown: retain inert context and module
            // until process exit; never restart a second source in this process.
            quarantined_=true;(void)state_.release();(void)api_.detach();module_=nullptr;return;
        }
        state_.reset();api_=nullptr;
        if(module_){if(!FreeLibrary(module_)){unloadFault_=true;quarantined_=true;}else module_=nullptr;}
    }
};
}