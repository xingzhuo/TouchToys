#pragma once
#include <array>
#include <cstdint>
#include <cstddef>

namespace touchtoys::input {
inline bool RawTopFirstArrayValue(const uint8_t* bytes,size_t length,unsigned bits,uint32_t& value) noexcept {
    if(!bytes||bits==0||bits>32||length<(bits+7)/8)return false;
    uint32_t first{};
    for(unsigned i=0;i<(bits+7)/8;++i)first|=uint32_t(bytes[i])<<(8*i);
    value=bits==32?first:first&((uint32_t(1)<<bits)-1);
    return true;
}
struct RawTopAxis {
    int32_t lo{}, hi{};
    bool valid{}, ambiguous{};
    uint16_t count{1},bits{32};
    void Add(int32_t a,int32_t b,uint16_t reportCount,uint16_t bitSize) noexcept {
        if(a<0||b<=a||reportCount<1||reportCount>2||bitSize<1||bitSize>32){ambiguous=true;return;}
        if(!valid){lo=a;hi=b;count=reportCount;bits=bitSize;valid=true;}
        else if(lo!=a||hi!=b||count!=reportCount||bits!=bitSize)ambiguous=true;
    }
    bool Usable() const noexcept {return valid&&!ambiguous;}
    bool Contains(uint32_t value) const noexcept {
        return Usable()&&value>=uint32_t(lo)&&value<=uint32_t(hi);
    }
};
struct RawTopAxisPair {
    uint16_t link{};
    uint8_t report{};
    bool used{};
    RawTopAxis x,y;
    bool Usable() const noexcept {return used&&x.Usable()&&y.Usable();}
};
// Never merge axes from different reports or fingers. A bad optional
// collection does not invalidate the valid contact collection.
class RawTopAxes {
    std::array<RawTopAxisPair,64> entries_{};
public:
    bool Add(uint8_t report,uint16_t link,bool y,int32_t lo,int32_t hi,uint16_t count=1,uint16_t bits=32) noexcept {
        RawTopAxisPair* free=nullptr;
        for(auto& e:entries_){
            if(e.used&&e.report==report&&e.link==link){(y?e.y:e.x).Add(lo,hi,count,bits);return true;}
            if(!e.used&&!free)free=&e;
        }
        if(!free)return false;
        free->used=true;free->report=report;free->link=link;
        (y?free->y:free->x).Add(lo,hi,count,bits);return true;
    }
    const RawTopAxisPair* Find(uint8_t report,uint16_t link) const noexcept {
        for(const auto& e:entries_)if(e.Usable()&&e.report==report&&e.link==link)return &e;
        return nullptr;
    }
    const auto& Entries() const noexcept {return entries_;}
    bool Any() const noexcept {
        for(const auto& e:entries_)if(e.Usable())return true;
        return false;
    }
};
}