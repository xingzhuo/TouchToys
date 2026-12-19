#pragma once
#include "physical_state.h"
#include <array>
#include <cstdint>
namespace touchtoys::input {
enum class TabletVolumeMode { None,Block,Power,Restore };
struct TabletButtonConfig {
    std::wstring path,volumeDevice;
    TabletVolumeMode mode{};
    std::array<BallBinding,15> actions{};
    bool HasActions()const{return std::any_of(actions.begin(),actions.end(),PhysicalActionBound);}
};
// Read-only observation is independent from the privileged volume device lease.
class TabletReportMasks {
    std::array<uint8_t,256> masks_{};
    std::array<bool,256> required_{},seen_{};
public:
    void Reset()noexcept{masks_={};seen_={};}
    void Require(uint8_t report)noexcept{required_[report]=true;}
    bool Required(uint8_t report)const noexcept{return required_[report];}
    bool Ready()const noexcept{
        bool any=false;
        for(size_t i=0;i<required_.size();++i)if(required_[i]){any=true;if(!seen_[i])return false;}
        return any;
    }
    uint8_t Update(uint8_t report,uint8_t mask)noexcept{
        masks_[report]=mask&7;seen_[report]=true;uint8_t merged=0;
        for(auto m:masks_)merged|=m;
        return merged;
    }
};
inline uint8_t TabletUsageMask(uint16_t page,uint16_t usage)noexcept{
    return page==1&&usage==0x81?1:page==12&&usage==0xe9?2:page==12&&usage==0xea?4:0;
}
class TabletGestures {
    std::array<uint64_t,3> downAt_{},deadline_{};
    std::array<unsigned,3> clicks_{};
    unsigned previous_{},consumed_{},combos_{};
    uint64_t last_{};
    bool armed_{};
public:
    void Reset()noexcept{*this=TabletGestures{};}
    bool Pending()const noexcept{return std::any_of(clicks_.begin(),clicks_.end(),[](auto n){return n!=0;});}
    template<class Emit>void Flush(uint64_t now,Emit emit){
        if(now<last_){Reset();return;}last_=now;
        if(!armed_)return;
        for(unsigned i=0;i<3;++i)if(clicks_[i]&&!(previous_&(1u<<i))&&now>=deadline_[i]){
            const auto slot=i*4+clicks_[i]-1;clicks_[i]=0;emit(slot);
        }
    }
    template<class Emit>void Update(unsigned mask,uint64_t now,Emit emit){
        mask&=7;
        if(now<last_)Reset();
        Flush(now,emit);
        // No click or chord until an observed all-neutral report. In particular
        // do not infer a chord from a held key seen during connect/reconnect.
        if(!armed_){armed_=mask==0;previous_=mask;return;}
        for(unsigned i=0;i<3;++i)if((mask&(1u<<i))&&!(previous_&(1u<<i))){
            downAt_[i]=now;consumed_&=~(1u<<i);
        }
        constexpr unsigned pairs[]{3,5,6};unsigned overlap=0;
        for(unsigned i=0;i<3;++i){
            const auto bits=pairs[i];if((mask&bits)!=bits)continue;
            const bool ordered=i==2||((previous_&1)&&downAt_[0]<downAt_[i+1]);
            if(!ordered)continue;
            overlap|=1u<<i;if(combos_&(1u<<i))continue;
            consumed_|=bits;
            for(unsigned b=0;b<3;++b)if(bits&(1u<<b)){clicks_[b]=0;deadline_[b]=0;}
            emit(12+i);
        }
        combos_=overlap;
        for(unsigned i=0;i<3;++i){
            const auto bit=1u<<i;if(!(previous_&bit)||(mask&bit))continue;
            if(consumed_&bit){consumed_&=~bit;continue;}
            const auto held=now-downAt_[i];
            if(held>=5000){clicks_[i]=0;continue;}
            if(held>=500){clicks_[i]=0;emit(i*4+3);}
            else if(++clicks_[i]==3){clicks_[i]=0;emit(i*4+2);}
            else deadline_[i]=now+350;
        }
        previous_=mask;
    }
};
}