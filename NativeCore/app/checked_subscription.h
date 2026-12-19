#pragma once
#include <winrt/base.h>
#include <optional>
#include <utility>
#include <cstdint>
namespace touchtoys::app {
// C++/WinRT projected event removal can discard the ABI HRESULT.
// Keep the same subscribing interface and inspect the actual remove result.
// The callback must also be independently disconnected from any owner.
template<class Interface,auto Remove>
class CheckedSubscription {
    Interface source_{nullptr};
    std::optional<winrt::event_token> token_;
    bool fault_{};
    uint64_t generation_{};
    unsigned inFlight_{};
    struct Flight{unsigned& count;explicit Flight(unsigned& n):count(n){++count;}~Flight(){--count;}};
    void RemoveToken(const Interface& source,winrt::event_token token)noexcept{
        if(!source){fault_=true;return;}
        auto abi=static_cast<winrt::impl::abi_t<Interface>*>(winrt::get_abi(source));
        if((abi->*Remove)(token)<0)fault_=true;
    }
    void Detach()noexcept{
        auto token=std::exchange(token_,std::nullopt);
        auto source=std::exchange(source_,nullptr);
        if(token)RemoveToken(source,*token);
    }
public:
    CheckedSubscription()=default;
    CheckedSubscription(const CheckedSubscription&)=delete;
    CheckedSubscription& operator=(const CheckedSubscription&)=delete;
    ~CheckedSubscription(){Reset();}
    template<class Add>
    bool Subscribe(Interface source,Add&& add){
        Flight flight(inFlight_);
        const auto generation=++generation_;
        Detach();
        if(generation!=generation_||fault_)return false;
        if(!source){fault_=true;return false;}
        try{
            const auto token=std::forward<Add>(add)(source);
            // A synchronous COM call can reenter Reset/Subscribe before
            // returning its token. Never resurrect a superseded registration.
            if(generation!=generation_||fault_){RemoveToken(source,token);return false;}
            source_=std::move(source);token_=token;return true;
        }catch(...){fault_=true;throw;}
    }
    void Reset()noexcept{
        Flight flight(inFlight_);++generation_;Detach();
    }
    bool Confirmed()const noexcept{return !fault_&&!inFlight_&&!token_&&!source_;}
};
}