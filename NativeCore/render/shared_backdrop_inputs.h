#pragma once
#include "shared_backdrop.h"
#include "gpu_pool.h"
#include <map>

namespace touchtoys::render {
// Render-thread input for a broker-authorized consumer. No local capture,
// handle duplication, waits, or background thread. The broker retains the
// process and channel lease; this class owns only the opened GPU resource.
class SharedBackdropInputs {
    struct Entry {
        SharedBackdropDescriptor descriptor;
        std::shared_ptr<atrium::Gpu> gpu;
        std::unique_ptr<SharedBackdropConsumer> input;
    };
    GpuPool& gpus_;
    std::map<HMONITOR,Entry> entries_;
    bool terminal_{};
    static bool MatchesMonitor(HMONITOR monitor,const SharedBackdropDescriptor& d)noexcept{
        MONITORINFO info{sizeof(MONITORINFO)};
        return monitor&&d.Valid()&&GetMonitorInfoW(monitor,&info)&&
            int64_t(info.rcMonitor.right)-info.rcMonitor.left==d.width&&
            int64_t(info.rcMonitor.bottom)-info.rcMonitor.top==d.height;
    }
public:
    explicit SharedBackdropInputs(GpuPool& gpus)noexcept:gpus_(gpus){}
    bool Install(HMONITOR monitor,const SharedBackdropDescriptor& descriptor,HANDLE handle,uint32_t expectedGeneration)noexcept{
        if(terminal_||entries_.contains(monitor)||!handle||!MatchesMonitor(monitor,descriptor)||descriptor.generation!=expectedGeneration)return false;
        try{
            auto gpu=gpus_.Acquire(monitor);
            auto input=SharedBackdropConsumer::Open(gpu->device.get(),handle,descriptor,expectedGeneration);
            if(!input){gpu.reset();gpus_.PruneExpired();return false;}
            entries_.emplace(monitor,Entry{descriptor,std::move(gpu),std::move(input)});
            return true;
        }catch(...){gpus_.PruneExpired();return false;}
    }
    bool Healthy(HMONITOR monitor)const noexcept{
        auto i=entries_.find(monitor);
        return !terminal_&&i!=entries_.end()&&MatchesMonitor(monitor,i->second.descriptor)&&i->second.input->Healthy();
    }
    // The same device/context is used by every surface on this monitor.
    std::shared_ptr<atrium::Gpu> Device(HMONITOR monitor)const noexcept{
        auto i=entries_.find(monitor);
        return Healthy(monitor)?i->second.gpu:nullptr;
    }
    template<class Copy>
    BackdropTransfer Dispatch(HMONITOR monitor,Copy&& copy)noexcept{
        auto i=entries_.find(monitor);
        if(!Healthy(monitor))return BackdropTransfer::Fault;
        return i->second.input->Read(i->second.descriptor.generation,std::forward<Copy>(copy));
    }
    bool End(HMONITOR monitor,uint32_t generation)noexcept{
        auto i=entries_.find(monitor);
        if(i==entries_.end()||!generation||i->second.descriptor.generation!=generation)return false;
        entries_.erase(i);gpus_.PruneExpired();return true;
    }
    void Clear()noexcept{entries_.clear();gpus_.PruneExpired();}
    void Terminal()noexcept{terminal_=true;Clear();}
    bool Empty()const noexcept{return entries_.empty();}
};
// A previously copied ROI is valid only for its exact client geometry.
// A move or resize must not certify an old desktop crop as a current frame.
struct BackdropGeometry {
    LONG x{},y{},width{},height{};
    bool operator==(const BackdropGeometry&)const noexcept=default;
    bool Valid()const noexcept{return width>0&&height>0;}
};
inline bool CurrentBackdrop(const std::optional<BackdropGeometry>& copied,const BackdropGeometry& current)noexcept{
    return current.Valid()&&copied&&*copied==current;
}
}
