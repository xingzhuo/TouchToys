#pragma once
#include "shared_backdrop_delivery.h"
#include <map>

namespace touchtoys::render {
// One monitor source, separate nonblocking keyed resource per consumer.
// A slow consumer cannot retain the key of another. Quarantined resources
// still count against the bound until the exact remote process exits.
class SharedBackdropFanout {
    struct Channel {
        SharedBackdropSlot slot;
        std::shared_ptr<SharedBackdropDelivery> delivery;
        uint64_t bytes{};
    };
    std::map<uint32_t,Channel> channels_;
    uint64_t bytes_{};
public:
    static constexpr size_t MaxChannels=5;
    static constexpr uint64_t MaxBytes=256ull*1024*1024;
    bool Empty()const noexcept{return channels_.empty();}
    size_t Count()const noexcept{return channels_.size();}
    uint64_t ReservedBytes()const noexcept{return bytes_;}
    size_t ActiveCount()const noexcept{size_t n=0;for(const auto& [gen,c]:channels_)if(c.slot.Active())++n;return n;}
    bool HasDelivery(uint32_t generation)const noexcept{
        auto it=channels_.find(generation);return it!=channels_.end()&&bool(it->second.delivery);
    }
    std::optional<SharedBackdropOffer> Begin(ID3D11Device* device,ID3D11DeviceContext* context,
        uint32_t width,uint32_t height,uint32_t generation)noexcept{
        if(!generation||!width||!height||width>8192||height>8192||channels_.contains(generation)||channels_.size()>=MaxChannels)return {};
        const auto bytes=uint64_t(width)*height*4;
        if(bytes>MaxBytes-bytes_)return {};
        try{
            auto [it,inserted]=channels_.try_emplace(generation);
            if(!inserted)return {};
            auto offer=it->second.slot.Begin(device,context,width,height,generation);
            if(!offer){channels_.erase(it);return {};}
            it->second.bytes=bytes;bytes_+=bytes;return offer;
        }catch(...){return {};}
    }
    std::optional<SharedBackdropDeliveryOffer> Export(ID3D11Device* device,ID3D11DeviceContext* context,
        uint32_t width,uint32_t height,uint32_t generation,const std::shared_ptr<SharedBackdropDelivery>& delivery)noexcept{
        if(!delivery||!delivery->Live(generation))return {};
        auto local=Begin(device,context,width,height,generation);
        if(!local)return {};
        // Reserve before remote duplication: a partial offer is quarantined.
        auto it=channels_.find(generation);
        it->second.delivery=delivery;
        auto offer=delivery->Offer(*local);
        if(!offer)End(generation);
        return offer;
    }
    bool Healthy(uint32_t generation)const noexcept{
        auto it=channels_.find(generation);
        return it!=channels_.end()&&it->second.slot.Healthy(generation)&&
            (!it->second.delivery||it->second.delivery->Live(generation));
    }
    bool Pause(uint32_t generation)noexcept{
        auto it=channels_.find(generation);return Healthy(generation)&&it->second.slot.Pause(generation);
    }
    bool Resume(uint32_t generation)noexcept{
        auto it=channels_.find(generation);return Healthy(generation)&&it->second.slot.Resume(generation);
    }
    bool End(uint32_t generation)noexcept{
        auto it=channels_.find(generation);
        if(it==channels_.end())return false;
        if(it->second.delivery)it->second.delivery->Revoke();
        it->second.slot.End(generation);
        if(!it->second.delivery){bytes_-=it->second.bytes;channels_.erase(it);}
        return true;
    }
    bool ObserveExit(uint32_t generation)noexcept{
        auto it=channels_.find(generation);
        if(it==channels_.end()||!it->second.delivery||!it->second.delivery->ObserveExit())return false;
        it->second.slot.End(generation);bytes_-=it->second.bytes;channels_.erase(it);return true;
    }
    // The caller has independently verified every live demand before dispatch.
    // Each slot can independently drop a frame or be revoked without
    // preventing other slots (or local ROI consumers) from using the source.
    template<class Observe>
    void Publish(ID3D11Texture2D* source,Observe&& observe)noexcept{
        for(auto it=channels_.begin();it!=channels_.end();){
            auto current=it++;const auto generation=current->first;auto& c=current->second;
            if(!c.slot.Active())continue;
            if(c.delivery&&!c.delivery->Live(generation)){End(generation);observe(generation,BackdropTransfer::Fault);continue;}
            const auto result=c.slot.Publish(source);
            if((c.delivery&&!c.delivery->Notify(generation,result))||result==BackdropTransfer::Fault){
                End(generation);observe(generation,BackdropTransfer::Fault);
            }else observe(generation,result);
        }
    }
    void RevokeAll()noexcept{
        for(auto it=channels_.begin();it!=channels_.end();){auto current=it++;End(current->first);}
    }
};
}
