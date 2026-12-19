#pragma once
#include "physical_state.h"
#include "relay_admission.h"
#include <atomic>
#include <functional>
#include <memory>
namespace touchtoys::input {
class PhysicalObserver {
    inline static thread_local PhysicalObserver* owner_{};
    PhysicalChordState state_;
    HHOOK keyboard_{},mouse_{};
    bool stopFault_{};
    std::shared_ptr<const std::atomic_bool> permit_;
    std::function<void(size_t)> emit_;
    void Feed(WORD key,bool down,bool injected)noexcept{
        if(!permit_||!permit_->load())return;
        try{state_.Feed(key,down,injected,[&](size_t i){emit_(i);});}catch(...){}
    }
    static LRESULT CALLBACK Keyboard(int code,WPARAM w,LPARAM l){
        if(code==HC_ACTION&&owner_){
            const auto& k=*reinterpret_cast<KBDLLHOOKSTRUCT*>(l);
            owner_->Feed(WORD(k.vkCode),w==WM_KEYDOWN||w==WM_SYSKEYDOWN,(k.flags&LLKHF_INJECTED)!=0);
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    static LRESULT CALLBACK Mouse(int code,WPARAM w,LPARAM l){
        if(code==HC_ACTION&&owner_){
            const auto& m=*reinterpret_cast<MSLLHOOKSTRUCT*>(l);auto key=PhysicalMouseKey(w,m.mouseData);
            if(key)owner_->Feed(key,w==WM_LBUTTONDOWN||w==WM_RBUTTONDOWN||w==WM_MBUTTONDOWN||w==WM_XBUTTONDOWN,(m.flags&LLMHF_INJECTED)!=0||(m.dwExtraInfo&0xffffff00)==0xff515700);
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
public:
    ~PhysicalObserver(){Stop();}
    bool StopConfirmed()noexcept{Stop();return !stopFault_&&!keyboard_&&!mouse_&&owner_!=this&&!permit_&&!emit_;}
    bool Start(HINSTANCE instance,const std::vector<PhysicalBinding>& bindings,std::shared_ptr<const std::atomic_bool> permit,std::function<void(size_t)> emit,RelayAdmission admission={}){
        if(!admission.Open())return false;
        if(bindings.empty())return true;
        if(owner_||stopFault_)return false;
        state_.Configure(bindings);permit_=std::move(permit);emit_=std::move(emit);owner_=this;
        keyboard_=SetWindowsHookExW(WH_KEYBOARD_LL,Keyboard,instance,0);
        if(!admission.Open()){Stop();return false;}
        if(state_.NeedsMouse())mouse_=SetWindowsHookExW(WH_MOUSE_LL,Mouse,instance,0);
        if(!keyboard_||(state_.NeedsMouse()&&!mouse_)){Stop();return false;}
        if(!admission.Open()){Stop();return false;}
        state_.Seed([](WORD k){return (GetAsyncKeyState(k)&0x8000)!=0;});
        if(!admission.Open()){Stop();return false;}
        return true;
    }
    void Stop()noexcept{
        if(owner_==this)owner_=nullptr;
        if(keyboard_&&!UnhookWindowsHookEx(keyboard_))stopFault_=true;
        if(mouse_&&!UnhookWindowsHookEx(mouse_))stopFault_=true;
        keyboard_=mouse_=nullptr;permit_.reset();emit_={};
    }
};
}