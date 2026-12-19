#pragma once
#include <windows.h>
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

namespace touchtoys::input {
// Wire-compatible with PresentationRawContacts.Sample. Not registered as a
// runtime operation until a component-bound presentation lease admits it.
struct RawPresentationSample {uint32_t phase,sequence,id;int32_t x,y;};
static_assert(sizeof(RawPresentationSample)==20);
inline bool ValidRawPresentationSample(const RawPresentationSample& s)noexcept {
    return s.phase>=1&&s.phase<=4&&s.sequence&&
        (s.phase==4?s.id==0&&s.x==0&&s.y==0:s.id>0&&s.id<=65535&&
        s.x>=-1000000&&s.x<=1000000&&s.y>=-1000000&&s.y<=1000000);
}
inline std::optional<RawPresentationSample> DecodeRawPresentationSample(std::string_view body)noexcept {
    if(body.size()!=sizeof(RawPresentationSample))return {};
    RawPresentationSample s{};std::memcpy(&s,body.data(),sizeof(s));
    if(!ValidRawPresentationSample(s))return {};return s;
}
inline constexpr size_t RawPresentationBatchMax=8;
inline bool ValidRawPresentationBatchSize(size_t bytes)noexcept {
    return bytes>=sizeof(RawPresentationSample)&&bytes<=RawPresentationBatchMax*sizeof(RawPresentationSample)&&bytes%sizeof(RawPresentationSample)==0;
}
// Validate every frame before dispatch; preserve exact event order.
template<class Apply> bool ApplyRawPresentationBatch(std::string_view body,Apply apply){
    if(!ValidRawPresentationBatchSize(body.size()))return false;
    for(size_t i=0;i<body.size();i+=sizeof(RawPresentationSample))
        if(!DecodeRawPresentationSample(body.substr(i,sizeof(RawPresentationSample))))return false;
    for(size_t i=0;i<body.size();i+=sizeof(RawPresentationSample)){
        auto sample=DecodeRawPresentationSample(body.substr(i,sizeof(RawPresentationSample)));
        if(!apply(*sample))return false;
    }
    return true;
}
// Fixed capacity, one lease lifetime. Strict contiguous sequence, distinct
// physical IDs, and no resumption after loss or protocol failure.
class RawPresentationContacts {
    std::array<uint32_t,8> ids_{};
    size_t count_{};
    uint32_t sequence_{};
    bool active_{};
public:
    void Start()noexcept{ids_.fill(0);count_=0;sequence_=0;active_=true;}
    void Stop()noexcept{ids_.fill(0);count_=0;active_=false;}
    bool Active()const noexcept{return active_;}
    size_t Count()const noexcept{return count_;}
    template<class Feed,class Cancel> bool Apply(const RawPresentationSample& s,Feed feed,Cancel cancel){
        if(!active_)return false;
        auto fail=[&]{Stop();cancel();return false;};
        if(!ValidRawPresentationSample(s)||sequence_==UINT32_MAX||s.sequence!=sequence_+1)return fail();
        sequence_=s.sequence;
        if(s.phase==4){Stop();cancel();return true;}
        const auto end=ids_.begin()+count_;
        const auto it=std::find(ids_.begin(),end,s.id);
        if(s.phase==1){
            if(it!=end||count_==ids_.size())return fail();
            ids_[count_++]=s.id;
        }else if(it==end)return fail();
        if(!feed(s.phase==1?WM_POINTERDOWN:s.phase==2?WM_POINTERUPDATE:WM_POINTERUP,s.id,POINT{s.x,s.y}))return fail();
        if(s.phase==3){*it=ids_[--count_];ids_[count_]=0;}
        return true;
    }
};
}
