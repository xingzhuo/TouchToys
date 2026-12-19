#pragma once
#include "physical_state.h"
#include "gameinput_source.h"
#include <functional>
namespace touchtoys::input {
enum class RecordingKind:uint8_t{Keyboard=1,Gamepad=2};
struct RecordedPhysicalInput{RecordingKind kind{};uint32_t value{};};
inline constexpr uint32_t RecordableXboxMask=0x3f3ffu;
// Only new physical presses after a neutral start. No actions, no text
// translation, no persistence. Owner thread only.
class PhysicalRecordingState {
    std::bitset<0x204> keys_;
    bool keysArmed_{};
    struct Pad{bool seeded{},armed{};uint32_t previous{};};
    std::array<Pad,XUSER_MAX_COUNT> pads_{};
public:
    void Reset()noexcept{keys_.reset();keysArmed_=false;pads_={};}
    template<class Down>void SeedKeys(Down down){
        keys_.reset();
        for(WORD k=1;k<keys_.size();++k)
            if(PhysicalBindingKey(k)&&k!=VK_SHIFT&&k!=VK_CONTROL&&k!=VK_MENU&&k!=VK_LBUTTON&&k!=VK_RBUTTON&&k!=VK_MBUTTON&&down(PhysicalKey(k)))keys_.set(k);
        keysArmed_=keys_.none();
    }
    std::optional<uint32_t> Key(WORD key,bool down,bool injected)noexcept{
        if(injected||!PhysicalBindingKey(key))return {};
        const bool prior=keys_[key];keys_.set(key,down);
        if(!keysArmed_){keysArmed_=keys_.none();return {};}
        if(!down||prior)return {};
        return uint32_t(NormalizePhysical(key));
    }
    std::optional<uint32_t> Gamepad(size_t slot,XboxSample sample)noexcept{
        if(slot>=pads_.size())return {};
        auto& p=pads_[slot];
        if(!sample.connected){p={};return {};}
        if(sample.buttons&~RecordableXboxMask){p={};return {};}
        const uint32_t previous=p.previous;p.previous=sample.buttons;
        if(!p.seeded||!p.armed){
            p.seeded=true;p.armed=sample.buttons==0&&sample.neutral;return {};
        }
        if(sample.buttons&&(sample.buttons&~previous))return sample.buttons;
        return {};
    }
};
// Scoped observer; admission and exact Settings focus belong to the caller.
// A hook callback never blocks, injects, writes settings, or consumes input.
class PhysicalRecordingSource {
    inline static thread_local PhysicalRecordingSource* owner_{};
    PhysicalRecordingState state_;
    GameInputSource gameInput_;
    HHOOK keyboard_{},mouse_{};
    HWND notify_{};
    std::function<bool()> live_;
    RecordingKind kind_{};
    std::array<uint32_t,32> pending_{};
    size_t count_{};
    bool queued_{},fault_{},releaseFault_{};
    bool Live()noexcept{
        if(!notify_||!live_||fault_)return false;
        try{return live_();}catch(...){return false;}
    }
    void Wake()noexcept{
        if(!queued_&&notify_){queued_=PostMessageW(notify_,Message,0,0)!=FALSE;if(!queued_)fault_=true;}
    }
    void Push(std::optional<uint32_t> value)noexcept{
        if(!value)return;
        if(count_==pending_.size()){fault_=true;count_=0;Wake();return;}
        pending_[count_++]=*value;Wake();
    }
    void Feed(WORD key,bool down,bool injected)noexcept{
        if(!Live()){fault_=true;count_=0;Wake();return;}
        Push(state_.Key(key,down,injected));
    }
    static LRESULT CALLBACK Keyboard(int code,WPARAM w,LPARAM l){
        if(code==HC_ACTION&&owner_&&(w==WM_KEYDOWN||w==WM_SYSKEYDOWN||w==WM_KEYUP||w==WM_SYSKEYUP)){
            const auto& k=*reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
            if(k.vkCode<256)owner_->Feed(WORD(k.vkCode),w==WM_KEYDOWN||w==WM_SYSKEYDOWN,(k.flags&LLKHF_INJECTED)!=0);
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    static LRESULT CALLBACK Mouse(int code,WPARAM w,LPARAM l){
        if(code==HC_ACTION&&owner_){
            const auto& m=*reinterpret_cast<MSLLHOOKSTRUCT*>(l);auto key=PhysicalMouseKey(w,m.mouseData);
            if(key)owner_->Feed(key,w==WM_LBUTTONDOWN||w==WM_RBUTTONDOWN||w==WM_MBUTTONDOWN||w==WM_XBUTTONDOWN,
                (m.flags&LLMHF_INJECTED)!=0||(m.dwExtraInfo&0xffffff00)==0xff515700);
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
public:
    static constexpr UINT Message=WM_APP+125;
    ~PhysicalRecordingSource(){Stop();}
    bool Active()const noexcept{return notify_!=nullptr;}
    bool Healthy()noexcept{return Live();}
    bool Start(HWND notify,RecordingKind kind,std::function<bool()> live){
        if(Active()||owner_||releaseFault_||!notify||!live||
            (kind!=RecordingKind::Keyboard&&kind!=RecordingKind::Gamepad))return false;
        notify_=notify;kind_=kind;live_=std::move(live);fault_=queued_=false;count_=0;state_.Reset();
        if(!Live()){Stop();return false;}
        if(kind==RecordingKind::Keyboard){
            // Seed once, not a periodic hardware scan.
            state_.SeedKeys([](WORD k){return (GetAsyncKeyState(k)&0x8000)!=0;});
            owner_=this;
            keyboard_=SetWindowsHookExW(WH_KEYBOARD_LL,Keyboard,GetModuleHandleW(nullptr),0);
            mouse_=SetWindowsHookExW(WH_MOUSE_LL,Mouse,GetModuleHandleW(nullptr),0);
            if(!keyboard_||!mouse_){Stop();return false;}
        }else if(!gameInput_.Start(notify,GameInputDelivery::Recording)){Stop();return false;}
        if(!Live()){Stop();return false;}
        return true;
    }
    // Existing GameInput callback wake is reused; never poll XInput here.
    void OnGameInput(){
        if(!Active()||kind_!=RecordingKind::Gamepad)return;
        if(!Live()||gameInput_.Failed()){fault_=true;count_=0;Wake();return;}
        // A continuously producing device cannot monopolize the owner thread.
        // Preserve every transition; yield after one bounded batch.
        for(size_t i=0;i<64;++i){
            auto e=gameInput_.Pop();if(!e)break;
            if(!Live()){fault_=true;count_=0;break;}
            const auto now=GetTickCount64();
            if(e->time>now||now-e->time>250){fault_=true;count_=0;break;}
            Push(state_.Gamepad(e->pad,e->sample));
            if(fault_)break;
            if(i==63&&!gameInput_.ContinueDrain()){fault_=true;count_=0;break;}
        }
        if(gameInput_.Failed()){fault_=true;count_=0;}if(fault_)Wake();
    }
    std::optional<std::vector<uint32_t>> Take(){
        queued_=false;
        if(!Live()){count_=0;return {};}
        std::vector<uint32_t> values(pending_.begin(),pending_.begin()+count_);count_=0;return values;
    }
    bool Stop()noexcept{
        notify_=nullptr;
        if(owner_==this)owner_=nullptr;
        if(keyboard_&&!UnhookWindowsHookEx(keyboard_))releaseFault_=true;
        if(mouse_&&!UnhookWindowsHookEx(mouse_))releaseFault_=true;
        keyboard_=mouse_=nullptr;
        gameInput_.Stop();if(!gameInput_.ShutdownConfirmed())releaseFault_=true;
        live_={};state_.Reset();count_=0;pending_={};queued_=fault_=false;
        return !releaseFault_;
    }
};
}