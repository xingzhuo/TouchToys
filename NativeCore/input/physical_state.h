#pragma once
#include "ball_gesture.h"
#include "input_packets.h"
#include <bitset>
namespace touchtoys::input {
inline WORD NormalizePhysical(WORD key) noexcept {
    switch(key){
    case VK_LSHIFT:case VK_RSHIFT:return VK_SHIFT;
    case VK_LCONTROL:case VK_RCONTROL:return VK_CONTROL;
    case VK_LMENU:case VK_RMENU:return VK_MENU;
    case VK_RWIN:return VK_LWIN;
    default:return key;
    }
}
inline bool PhysicalBindingKey(int k) noexcept {return (k>0&&k<256)||(k>=0x201&&k<=0x203);}
struct PhysicalBinding {std::vector<WORD> keys;BallBinding action;};
enum class PenGesture {Click,DoubleClick,LongPress};
struct PenBinding {PenGesture gesture{};std::optional<bool> confirmWithA;BallBinding action;};
inline bool PhysicalActionBound(const BallBinding& a){return a.enabled&&(!a.command.empty()||a.custom.Valid());}
inline WORD PhysicalMouseKey(WPARAM msg,DWORD data) noexcept {
    switch(msg){
    case WM_LBUTTONDOWN:case WM_LBUTTONUP:return 0x201;
    case WM_RBUTTONDOWN:case WM_RBUTTONUP:return 0x202;
    case WM_MBUTTONDOWN:case WM_MBUTTONUP:return 0x203;
    case WM_XBUTTONDOWN:case WM_XBUTTONUP:return HIWORD(data)==XBUTTON1?VK_XBUTTON1:VK_XBUTTON2;
    default:return 0;
    }
}
class PhysicalChordState {
    std::vector<std::vector<WORD>> chords_;
    std::vector<bool> fired_;
    std::bitset<0x204> relevant_,down_;
    bool armed_{};
    bool Down(WORD k)const{
        for(size_t i=1;i<down_.size();++i)if(down_[i]&&NormalizePhysical(WORD(i))==k)return true;
        return false;
    }
public:
    void Configure(const std::vector<PhysicalBinding>& bindings){
        chords_.clear();fired_.clear();relevant_.reset();down_.reset();armed_=false;
        for(const auto& b:bindings){
            chords_.push_back(PhysicalActionBound(b.action)?b.keys:std::vector<WORD>{});fired_.push_back(false);
            for(auto k:chords_.back())if(PhysicalBindingKey(k))relevant_.set(NormalizePhysical(k));
        }
    }
    bool NeedsMouse()const{return relevant_[0x201]||relevant_[0x202]||relevant_[0x203]||relevant_[VK_XBUTTON1]||relevant_[VK_XBUTTON2];}
    template<class IsDown>void Seed(IsDown isDown){
        down_.reset();for(WORD k=1;k<down_.size();++k)
            if(k!=VK_SHIFT&&k!=VK_CONTROL&&k!=VK_MENU&&relevant_[NormalizePhysical(k)]&&isDown(PhysicalKey(k)))down_.set(k);
        armed_=down_.none();
    }
    template<class Emit>void Feed(WORD k,bool down,bool injected,Emit emit){
        if(injected||!PhysicalBindingKey(k)||!relevant_[NormalizePhysical(k)])return;
        down_.set(k,down);
        if(!armed_){armed_=down_.none();return;}
        for(size_t i=0;i<chords_.size();++i){
            const auto& chord=chords_[i];
            bool matched=!chord.empty()&&std::all_of(chord.begin(),chord.end(),[&](auto key){return Down(NormalizePhysical(key));});
            if(!matched){fired_[i]=false;continue;}
            if(down&&!fired_[i]){fired_[i]=true;emit(i);}
        }
    }
};
class PenDedup {
    std::optional<PenGesture> previous_;bool source_{};ULONGLONG time_{};
public:
    bool Accept(PenGesture g,bool source,ULONGLONG now){
        if(previous_==g&&source_!=source&&now>=time_&&now-time_<300)return false;
        previous_=g;source_=source;time_=now;return true;
    }
};
}