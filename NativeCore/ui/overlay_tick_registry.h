#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace touchtoys::ui {
// Owner-thread registry. A generation prevents a callback from acting on a
// destroyed/recreated host at the same address during a dispatch pass.
template<class T,size_t Capacity=256> class OverlayTickRegistry {
public:
    struct Entry{T* host{};uint64_t generation{};};
    using Snapshot=std::array<Entry,Capacity>;
private:
    Snapshot entries_{};
    uint64_t generation_{};
    size_t count_{};
public:
    bool Add(T* host)noexcept{
        if(!host)return false;
        for(const auto& entry:entries_)if(entry.host==host)return true;
        for(auto& entry:entries_)if(!entry.host){
            if(++generation_==0)++generation_;
            entry={host,generation_};++count_;return true;
        }
        return false;
    }
    void Remove(T* host)noexcept{
        if(!host)return;
        for(auto& entry:entries_)if(entry.host==host){entry={};--count_;return;}
    }
    bool Current(size_t index,Entry entry)const noexcept{
        return index<Capacity&&entry.host&&entries_[index].host==entry.host&&entries_[index].generation==entry.generation;
    }
    Snapshot Read()const noexcept{return entries_;}
    size_t Count()const noexcept{return count_;}
};
}