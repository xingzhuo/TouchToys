#pragma once
#include <cstdint>
namespace touchtoys::app {
// Evidence, not a request to shut down. Unknown is deliberately not clean.
// A failure is sticky even if a later check reports success.
enum class ShutdownPart:uint32_t{
    Relay=1,Actions=2,Taskbar=4,ParkedWindows=8,TabletLease=16,
    Settings=32,AsyncWork=64,Graphics=128
};
enum class AsyncProducer:uint32_t{Center=1,Relay=2,TabletJob=4,StageSnapshot=8,StageEdges=16};
// Runtime completion and audited lifetime coverage are distinct. A producer
// attempt remains recorded across generations; local success alone does not
// authorize a clean exit for an unaudited producer.
struct AsyncCoverage{
    static constexpr uint32_t Audited=static_cast<uint32_t>(AsyncProducer::TabletJob);
    uint32_t attempted{},confirmed{},failed{};
    constexpr void Attempt(AsyncProducer p)noexcept{const auto bit=static_cast<uint32_t>(p);attempted|=bit;confirmed&=~bit;}
    constexpr void Record(AsyncProducer p,bool clean)noexcept{
        const auto bit=static_cast<uint32_t>(p);
        if(!(attempted&bit))return;
        if(!clean){failed|=bit;confirmed&=~bit;}
        else if(!(failed&bit))confirmed|=bit;
    }
    constexpr bool NeverAttempted()const noexcept{return attempted==0;}
    constexpr uint32_t Unknown()const noexcept{return attempted&~(confirmed|failed);}
    constexpr uint32_t Unaudited()const noexcept{return attempted&~Audited;}
    constexpr bool RuntimeClean()const noexcept{return !failed&&!Unknown()&&confirmed==attempted;}
    constexpr bool Clean()const noexcept{return RuntimeClean()&&!Unaudited();}
};
// Center-local evidence is useful for diagnosis independently of release
// approval and the broader AsyncCoverage gate. A missing check is not clean.
enum class CenterStopPart:uint32_t{
    Transition=1,Mailbox=2,Timers=4,Interaction=8,Workers=16,
    Requests=32,Callbacks=64,Subscriptions=128,MediaAudio=256,Cache=512
};
struct CenterStopEvidence{
    static constexpr uint32_t Required=1023;
    uint32_t confirmed{},failed{};
    constexpr void Record(CenterStopPart part,bool clean)noexcept{
        const auto bit=static_cast<uint32_t>(part);
        if(!clean){failed|=bit;confirmed&=~bit;}
        else if(!(failed&bit))confirmed|=bit;
    }
    constexpr uint32_t Unknown()const noexcept{return Required&~(confirmed|failed);}
    constexpr bool Clean()const noexcept{return confirmed==Required&&!failed;}
};
enum class RelayStopPart:uint32_t{
    Transport=1,Actions=2,Timers=4,Observers=8,ProfileAccess=16,
    Overlays=32,Queues=64,Callbacks=128
};
struct RelayStopEvidence{
    static constexpr uint32_t Required=255;
    uint32_t confirmed{},failed{};
    constexpr void Record(RelayStopPart part,bool clean)noexcept{
        const auto bit=static_cast<uint32_t>(part);
        if(!clean){failed|=bit;confirmed&=~bit;}
        else if(!(failed&bit))confirmed|=bit;
    }
    constexpr uint32_t Unknown()const noexcept{return Required&~(confirmed|failed);}
    constexpr bool Clean()const noexcept{return confirmed==Required&&!failed;}
};
enum class StageStopPart:uint32_t{Edges=1,Windows=2,Thumbnails=4,Snapshots=8,Callbacks=16};
struct StageStopEvidence{
    static constexpr uint32_t Required=31;
    uint32_t confirmed{},failed{};
    constexpr void Record(StageStopPart part,bool clean)noexcept{
        const auto bit=static_cast<uint32_t>(part);
        if(!clean){failed|=bit;confirmed&=~bit;}
        else if(!(failed&bit))confirmed|=bit;
    }
    constexpr uint32_t Unknown()const noexcept{return Required&~(confirmed|failed);}
    constexpr bool Clean()const noexcept{return confirmed==Required&&!failed;}
};
struct ShutdownEvidence{
    static constexpr uint32_t Required=255;
    uint32_t confirmed{},failed{};
    constexpr void Record(ShutdownPart part,bool clean)noexcept{
        const auto bit=static_cast<uint32_t>(part);
        if(clean&&!(failed&bit))confirmed|=bit;
        else if(!clean){failed|=bit;confirmed&=~bit;}
    }
    // A new generation invalidates a previous positive result, not a failure.
    constexpr void Begin(ShutdownPart part)noexcept{confirmed&=~static_cast<uint32_t>(part);}
    constexpr uint32_t Unknown()const noexcept{return Required&~(confirmed|failed);}
    constexpr bool Clean()const noexcept{return confirmed==Required&&failed==0;}
};
}