#pragma once
#include "capture.h"
#include "gpu_pool.h"
#include "shared_backdrop_fanout.h"
#include <map>
#include <functional>

namespace touchtoys::render {
// Owned by the render thread. One capture per monitor; frame consumers
// must copy their ROI synchronously, never retain the borrowed texture.
class CapturePool {
    struct Entry {
        std::shared_ptr<atrium::Gpu> gpu;
        std::unique_ptr<atrium::BackdropSource> source;
        uint64_t serial{};

    };
    GpuPool& gpus_;
    HANDLE event_; // caller owns event, and must outlive this pool
    touchtoys::app::AsyncDrain drain_;
    bool stopFault_{};
    bool terminal_{};
    std::shared_ptr<CaptureOwnership> ownership_;
    std::map<HMONITOR, Entry> entries_;
    uint64_t nextSerial_{};
    // Remains quarantined even if a monitor capture disappears.
    std::map<HMONITOR,SharedBackdropFanout> fanouts_;
    void RevokeMonitor(HMONITOR monitor)noexcept{
        auto it=fanouts_.find(monitor);if(it==fanouts_.end())return;
        it->second.RevokeAll();if(it->second.Empty())fanouts_.erase(it);
    }
    void ReleaseIfIdle()noexcept{
        if(stopFault_&&ownership_)ownership_->Poison();
        if(entries_.empty())ownership_.reset();
    }
public:
    CapturePool(GpuPool& gpus, HANDLE event) : gpus_(gpus), event_(event) {
        if (!event) throw std::invalid_argument("Frame event required");
    }
    ~CapturePool(){Clear();}
    // WGC requires all participating windows to be successfully excluded.
    // Until the host verifies that condition, no capture is started.
    bool Ensure(HMONITOR monitor, bool exclusionVerified) {
        if(terminal_||stopFault_)return false;
        if (!exclusionVerified || atrium::RemoteVisible()) {
            Stop(monitor);
            return false;
        }
        auto it = entries_.find(monitor);
        if (it != entries_.end()) {
            if (!it->second.source->Lost() &&
                SUCCEEDED(it->second.gpu->device->GetDeviceRemovedReason())) return true;
            RevokeMonitor(monitor);entries_.erase(it);
            if(stopFault_){ReleaseIfIdle();return false;}
        }
        if(nextSerial_==UINT64_MAX)return false;
        if(!ownership_)ownership_=CaptureOwnership::TryAcquire();
        if(!ownership_)return false;
        try {
            auto gpu = gpus_.Acquire(monitor);
            auto source = std::make_unique<atrium::MonitorCapture>(*gpu, monitor, event_,drain_,stopFault_,ownership_);
            entries_.emplace(monitor, Entry{std::move(gpu), std::move(source),++nextSerial_});
            return true;
        } catch (...) {
            ReleaseIfIdle();return false;
        }
    }
    // Internal transport admission only. A broker must first verify the
    // consumer's exact process/lease and all capture exclusions. Do not start
    // a new capture here; an existing active monitor source is mandatory.
    std::optional<SharedBackdropDeliveryOffer> ExportSharedBackdrop(HMONITOR monitor,uint32_t generation,const std::shared_ptr<SharedBackdropDelivery>& delivery)noexcept{
        auto it=entries_.find(monitor);
        if(terminal_||stopFault_||atrium::RemoteVisible()||!ownership_||it==entries_.end()||it->second.source->Lost())return {};
        MONITORINFO info{sizeof(MONITORINFO)};
        if(!GetMonitorInfoW(monitor,&info))return {};
        const auto width=int64_t(info.rcMonitor.right)-info.rcMonitor.left,height=int64_t(info.rcMonitor.bottom)-info.rcMonitor.top;
        if(width<=0||height<=0||width>8192||height>8192)return {};
        // Global bound includes retired monitors and all quarantined channels.
        size_t count=0;uint64_t bytes=0;
        for(const auto& [m,fanout]:fanouts_){count+=fanout.Count();bytes+=fanout.ReservedBytes();}
        if(count>=SharedBackdropFanout::MaxChannels||uint64_t(width)*uint64_t(height)*4>SharedBackdropFanout::MaxBytes-bytes)return {};
        try{
            auto& fanout=fanouts_.try_emplace(monitor).first->second;
            auto offer=fanout.Export(it->second.gpu->device.get(),it->second.gpu->context.get(),uint32_t(width),uint32_t(height),generation,delivery);
            if(fanout.Empty())fanouts_.erase(monitor);
            return offer;
        }catch(...){return {};}
    }
    bool HasSharedDelivery(HMONITOR monitor,uint32_t generation)const noexcept{
        auto it=fanouts_.find(monitor);return it!=fanouts_.end()&&it->second.HasDelivery(generation);
    }
    bool ObserveSharedDeliveryExit(HMONITOR monitor,uint32_t generation)noexcept{
        auto it=fanouts_.find(monitor);
        if(it==fanouts_.end()||!it->second.ObserveExit(generation))return false;
        if(it->second.Empty())fanouts_.erase(it);
        return true;
    }
    bool SharedBackdropHealthy(HMONITOR monitor,uint32_t generation)const noexcept{
        auto it=entries_.find(monitor);
        auto share=fanouts_.find(monitor);
        return !terminal_&&!stopFault_&&!atrium::RemoteVisible()&&it!=entries_.end()&&!it->second.source->Lost()&&share!=fanouts_.end()&&share->second.Healthy(generation);
    }
    // Internal broker transport operations. Pausing retains the same resource
    // and delivery quarantine; no second offer or handle duplication.
    bool PauseSharedBackdrop(HMONITOR monitor,uint32_t generation)noexcept{
        auto it=fanouts_.find(monitor);
        return SharedBackdropHealthy(monitor,generation)&&it!=fanouts_.end()&&it->second.Pause(generation);
    }
    bool ResumeSharedBackdrop(HMONITOR monitor,uint32_t generation)noexcept{
        auto it=fanouts_.find(monitor);
        return SharedBackdropHealthy(monitor,generation)&&it!=fanouts_.end()&&it->second.Resume(generation);
    }
    bool EndSharedBackdrop(HMONITOR monitor,uint32_t generation)noexcept{
        auto it=fanouts_.find(monitor);
        if(it==fanouts_.end()||!it->second.End(generation))return false;
        if(it->second.Empty())fanouts_.erase(it);return true;
    }
    bool Dispatch(HMONITOR monitor, const std::function<void(ID3D11Texture2D*)>& consume) {
        auto it = entries_.find(monitor);
        if (it == entries_.end() || it->second.source->Lost()) return false;
        auto& source = *it->second.source;
        auto* frame = source.Acquire();
        if (!frame) return false;
        struct ReleaseFrame {
            atrium::BackdropSource& source;
            ~ReleaseFrame() { source.Release(); }
        } release{source};
        // No full-monitor copy unless a channel was explicitly admitted.
        // Local ROI consumers continue if the optional channel drops a frame.
        if(auto share=fanouts_.find(monitor);share!=fanouts_.end())
            share->second.Publish(frame,[](uint32_t,BackdropTransfer)noexcept{});
        consume(frame);
        return true;
    }
    // Stop capture when no visible surface needs this monitor.
    void Stop(HMONITOR monitor) { if(auto it=entries_.find(monitor);it!=entries_.end()){RevokeMonitor(monitor);entries_.erase(it);}ReleaseIfIdle(); }
    void Clear() noexcept { for(auto it=fanouts_.begin();it!=fanouts_.end();){auto current=it++;RevokeMonitor(current->first);}entries_.clear();ReleaseIfIdle(); }
    struct Inventory {uint32_t sources{},channels{},active{};uint64_t reservedBytes{};};
    Inventory ObserveInventory()const noexcept{
        Inventory result{static_cast<uint32_t>(entries_.size())};
        for(const auto& [monitor,fanout]:fanouts_){
            result.channels+=static_cast<uint32_t>(fanout.Count());
            result.active+=static_cast<uint32_t>(fanout.ActiveCount());
            result.reservedBytes+=fanout.ReservedBytes();
        }
        return result;
    }
    uint64_t SourceSerial(HMONITOR monitor)const noexcept{
        auto it=entries_.find(monitor);
        return it!=entries_.end()&&!it->second.source->Lost()?it->second.serial:0;
    }
    bool Empty()const noexcept{return entries_.empty();}
    bool ReleaseConfirmed()noexcept{return entries_.empty()&&fanouts_.empty()&&!ownership_&&!stopFault_&&drain_.IdleConfirmed();}
    bool TerminalFault()const noexcept{return stopFault_;}
    touchtoys::app::AsyncDrain& BeginTerminal(DWORD budget)noexcept{
        terminal_=true;drain_.Close(budget);Clear();return drain_;
    }
};
} // namespace touchtoys::render
