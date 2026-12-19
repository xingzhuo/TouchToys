#pragma once
#include "gpu.h"
#include <map>
#include <memory>
#include <stdexcept>

namespace touchtoys::render {
// Render-thread owned; no cross-thread immediate-context access.
// Weak references let devices disappear when the last surface is destroyed.
class GpuPool {
    struct Key {
        LONG high;
        DWORD low;
        bool operator<(const Key& other) const noexcept {
            return high < other.high || (high == other.high && low < other.low);
        }
    };
    std::map<Key, std::weak_ptr<atrium::Gpu>> devices_;
    std::map<HMONITOR, Key> monitors_;
public:
    void PruneExpired()noexcept{
        std::erase_if(devices_,[](const auto& d){return d.second.expired();});
        std::erase_if(monitors_,[this](const auto& m){return !devices_.contains(m.second);});
    }
    std::shared_ptr<atrium::Gpu> Acquire(HMONITOR monitor) {
        PruneExpired();
        if (!monitor) throw std::invalid_argument("Monitor required");
        if (auto m = monitors_.find(monitor); m != monitors_.end()) {
            if (auto d = devices_.find(m->second); d != devices_.end()) {
                if (auto gpu = d->second.lock(); gpu && SUCCEEDED(gpu->device->GetDeviceRemovedReason()))
                    return gpu;
            }
            monitors_.erase(m);
        }
        auto candidate = atrium::Gpu::ForMonitor(monitor);
        auto dxgi = candidate.device.as<IDXGIDevice>();
        winrt::com_ptr<IDXGIAdapter> adapter;
        winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
        DXGI_ADAPTER_DESC desc{};
        winrt::check_hresult(adapter->GetDesc(&desc));
        const Key key{desc.AdapterLuid.HighPart, desc.AdapterLuid.LowPart};
        auto& weak = devices_[key];
        auto gpu = weak.lock();
        if (!gpu || FAILED(gpu->device->GetDeviceRemovedReason())) {
            // Only the final pool holder retires the device. Surface renderers
            // and capture entries release their resources before dropping this
            // reference. Flush deferred D3D destruction; DXGI Trim is advisory.
            // No wait for GPU completion and no recurring idle work.
            gpu = std::shared_ptr<atrium::Gpu>(new atrium::Gpu(std::move(candidate)),
                [](atrium::Gpu* retired)noexcept{
                    if(retired->context){retired->context->ClearState();retired->context->Flush();}
                    if(auto dxgi=retired->device.try_as<IDXGIDevice3>())dxgi->Trim();
                    delete retired;
                });
            weak = gpu;
        }
        monitors_.insert_or_assign(monitor, key);
        return gpu;
    }
    // Call on display topology changes, after releasing affected surfaces.
    void InvalidateTopology() noexcept { monitors_.clear(); devices_.clear(); }
    bool Empty()const noexcept{return devices_.empty()&&monitors_.empty();}
};
} // namespace touchtoys::render
