#pragma once
#include "gpu.h"
#include <cstdint>
#include <memory>
#include <optional>

namespace touchtoys::render {
// Transport only. No capture, named object, process lookup, background thread
// or cross-process handle duplication. A future broker must authorize a
// retained process/lease before transferring this anonymous resource handle.
struct SharedBackdropDescriptor {
    uint32_t width{},height{},generation{};
    LUID adapter{};
    bool Valid()const noexcept{
        return width>0&&height>0&&width<=8192&&height<=8192&&generation&&
            uint64_t(width)*height*4<=128ull*1024*1024;
    }
};
inline bool SameAdapter(LUID a,LUID b)noexcept{return a.LowPart==b.LowPart&&a.HighPart==b.HighPart;}
inline std::optional<LUID> BackdropAdapter(ID3D11Device* device)noexcept{
    if(!device)return {};
    winrt::com_ptr<IDXGIDevice> dxgi;
    winrt::com_ptr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(dxgi.put())))||FAILED(dxgi->GetAdapter(adapter.put()))||FAILED(adapter->GetDesc(&desc)))return {};
    return desc.AdapterLuid;
}
inline bool BackdropTextureMatches(ID3D11Texture2D* texture,const SharedBackdropDescriptor& d)noexcept{
    if(!texture||!d.Valid())return false;
    D3D11_TEXTURE2D_DESC t{};texture->GetDesc(&t);
    return t.Width==d.width&&t.Height==d.height&&t.Format==DXGI_FORMAT_B8G8R8A8_UNORM&&
        t.ArraySize==1&&t.MipLevels==1&&t.SampleDesc.Count==1&&t.SampleDesc.Quality==0;
}
enum class BackdropTransfer {Ready,Busy,Fault};
inline BackdropTransfer TryBackdropKey(IDXGIKeyedMutex* key,UINT64 value)noexcept{
    if(!key)return BackdropTransfer::Fault;
    const HRESULT hr=key->AcquireSync(value,0);
    // WAIT_TIMEOUT and WAIT_ABANDONED are positive HRESULTs; SUCCEEDED is unsafe here.
    return hr==S_OK?BackdropTransfer::Ready:hr==WAIT_TIMEOUT?BackdropTransfer::Busy:BackdropTransfer::Fault;
}
// One producer and one consumer per channel. Producer key 0, consumer key 1.
// If either side is busy, skip this frame; never block the render thread.
// Consumer copies its ROIs synchronously and must not retain the borrowed texture.
class SharedBackdropProducer {
    SharedBackdropDescriptor desc_;
    DWORD thread_=GetCurrentThreadId();
    winrt::com_ptr<ID3D11Device> device_;
    winrt::com_ptr<ID3D11DeviceContext> context_;
    winrt::com_ptr<ID3D11Texture2D> texture_;
    winrt::com_ptr<IDXGIKeyedMutex> key_;
    winrt::handle handle_;
    bool fault_{};
public:
    SharedBackdropProducer()=default;
    SharedBackdropProducer(const SharedBackdropProducer&)=delete;
    SharedBackdropProducer& operator=(const SharedBackdropProducer&)=delete;
    static std::unique_ptr<SharedBackdropProducer> Create(ID3D11Device* device,ID3D11DeviceContext* context,uint32_t width,uint32_t height,uint32_t generation)noexcept{
        try{
            auto adapter=BackdropAdapter(device);
            if(!adapter||!context)return {};
            winrt::com_ptr<ID3D11Device> owner;context->GetDevice(owner.put());
            if(owner.get()!=device||context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE||FAILED(device->GetDeviceRemovedReason()))return {};
            SharedBackdropDescriptor d{width,height,generation,*adapter};
            if(!d.Valid())return {};
            auto p=std::make_unique<SharedBackdropProducer>();
            p->desc_=d;p->device_.copy_from(device);p->context_.copy_from(context);
            D3D11_TEXTURE2D_DESC t{};
            t.Width=width;t.Height=height;t.MipLevels=1;t.ArraySize=1;t.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            t.SampleDesc.Count=1;t.Usage=D3D11_USAGE_DEFAULT;t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            t.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            if(FAILED(device->CreateTexture2D(&t,nullptr,p->texture_.put())))return {};
            p->key_=p->texture_.as<IDXGIKeyedMutex>();
            auto resource=p->texture_.as<IDXGIResource1>();
            HANDLE h{};
            if(FAILED(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ,nullptr,&h))||!h)return {};
            p->handle_.attach(h);return p;
        }catch(...){return {};}
    }
    const SharedBackdropDescriptor& Descriptor()const noexcept{return desc_;}
    // Borrowed handle, not a public name; valid only while producer lives.
    HANDLE LocalHandle()const noexcept{return handle_.get();}
    bool Healthy()const noexcept{return !fault_&&texture_&&device_&&SUCCEEDED(device_->GetDeviceRemovedReason());}
    // Verify the producer owns the empty slot without publishing or blocking.
    BackdropTransfer EmptySlot()noexcept{
        if(thread_!=GetCurrentThreadId()||!Healthy())return BackdropTransfer::Fault;
        const auto result=TryBackdropKey(key_.get(),0);
        if(result==BackdropTransfer::Busy)return result;
        if(result==BackdropTransfer::Fault||key_->ReleaseSync(0)!=S_OK){fault_=true;return BackdropTransfer::Fault;}
        return BackdropTransfer::Ready;
    }
    BackdropTransfer Publish(ID3D11Texture2D* source)noexcept{
        if(thread_!=GetCurrentThreadId()||!Healthy()||!BackdropTextureMatches(source,desc_)||source==texture_.get())return BackdropTransfer::Fault;
        winrt::com_ptr<ID3D11Device> owner;source->GetDevice(owner.put());
        if(owner.get()!=device_.get())return BackdropTransfer::Fault;
        const auto acquired=TryBackdropKey(key_.get(),0);
        if(acquired==BackdropTransfer::Busy)return acquired;
        if(acquired==BackdropTransfer::Fault){fault_=true;return acquired;}
        context_->CopyResource(texture_.get(),source);
        if(key_->ReleaseSync(1)!=S_OK||FAILED(device_->GetDeviceRemovedReason())){fault_=true;return BackdropTransfer::Fault;}
        return BackdropTransfer::Ready;
    }
};
// One anonymous keyed channel per independent consumer host, not per
// floating control. A host consumes one borrowed frame for all its surfaces.
struct SharedBackdropOffer { SharedBackdropDescriptor descriptor; HANDLE handle{}; };
class SharedBackdropSlot {
    std::unique_ptr<SharedBackdropProducer> producer_;
    uint32_t generation_{};
    bool fault_{},paused_{};
public:
    std::optional<SharedBackdropOffer> Begin(ID3D11Device* device,ID3D11DeviceContext* context,uint32_t width,uint32_t height,uint32_t generation)noexcept{
        if(generation_||!generation)return {};
        auto p=SharedBackdropProducer::Create(device,context,width,height,generation);
        if(!p)return {};
        generation_=generation;fault_=paused_=false;producer_=std::move(p);
        return SharedBackdropOffer{producer_->Descriptor(),producer_->LocalHandle()};
    }
    bool Active()const noexcept{return generation_!=0;}
    bool Healthy(uint32_t generation)const noexcept{
        return generation&&generation==generation_&&!fault_&&producer_&&producer_->Healthy();
    }
    bool Paused()const noexcept{return paused_;}
    bool Pause(uint32_t generation)noexcept{
        if(!Healthy(generation)||paused_)return false;
        paused_=true;return true;
    }
    // Resume only when the old frame has been consumed/discarded. A busy
    // or failed resume never enables publication; caller must fail closed.
    bool Resume(uint32_t generation)noexcept{
        if(!Healthy(generation)||!paused_)return false;
        const auto empty=producer_->EmptySlot();
        if(empty==BackdropTransfer::Fault){fault_=true;producer_.reset();return false;}
        if(empty!=BackdropTransfer::Ready)return false;
        paused_=false;return true;
    }
    BackdropTransfer Publish(ID3D11Texture2D* source)noexcept{
        if(!Active()||paused_)return BackdropTransfer::Busy;
        if(fault_||!producer_)return BackdropTransfer::Fault;
        const auto result=producer_->Publish(source);
        if(result==BackdropTransfer::Fault){fault_=true;producer_.reset();}
        return result;
    }
    bool End(uint32_t generation)noexcept{
        if(!generation||generation!=generation_)return false;
        producer_.reset();generation_=0;fault_=paused_=false;return true;
    }
};
class SharedBackdropConsumer {
    SharedBackdropDescriptor desc_;
    DWORD thread_=GetCurrentThreadId();
    winrt::com_ptr<ID3D11Device> device_;
    winrt::com_ptr<ID3D11Texture2D> texture_;
    winrt::com_ptr<IDXGIKeyedMutex> key_;
    bool fault_{};
public:
    SharedBackdropConsumer()=default;
    SharedBackdropConsumer(const SharedBackdropConsumer&)=delete;
    SharedBackdropConsumer& operator=(const SharedBackdropConsumer&)=delete;
    static std::unique_ptr<SharedBackdropConsumer> Open(ID3D11Device* device,HANDLE handle,const SharedBackdropDescriptor& d,uint32_t expectedGeneration)noexcept{
        try{
            auto adapter=BackdropAdapter(device);
            if(!adapter||!handle||!d.Valid()||d.generation!=expectedGeneration||!SameAdapter(*adapter,d.adapter)||FAILED(device->GetDeviceRemovedReason()))return {};
            auto p=std::make_unique<SharedBackdropConsumer>();p->desc_=d;p->device_.copy_from(device);
            auto d1=p->device_.as<ID3D11Device1>();
            if(FAILED(d1->OpenSharedResource1(handle,IID_PPV_ARGS(p->texture_.put())))||!BackdropTextureMatches(p->texture_.get(),d))return {};
            D3D11_TEXTURE2D_DESC t{};p->texture_->GetDesc(&t);
            if((t.MiscFlags&(D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX))!=(D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX))return {};
            p->key_=p->texture_.as<IDXGIKeyedMutex>();
            return p;
        }catch(...){return {};}
    }
    bool Healthy()const noexcept{return !fault_&&texture_&&device_&&SUCCEEDED(device_->GetDeviceRemovedReason());}
    template<class Copy>
    BackdropTransfer Read(uint32_t expectedGeneration,Copy&& copy)noexcept{
        if(thread_!=GetCurrentThreadId()||expectedGeneration!=desc_.generation||!Healthy())return BackdropTransfer::Fault;
        const auto acquired=TryBackdropKey(key_.get(),1);
        if(acquired==BackdropTransfer::Busy)return acquired;
        if(acquired==BackdropTransfer::Fault){fault_=true;return acquired;}
        bool copied=false;
        try{copied=copy(texture_.get());}catch(...){}
        // Always release a successfully acquired key, including callback faults.
        if(key_->ReleaseSync(0)!=S_OK||!copied||FAILED(device_->GetDeviceRemovedReason())){fault_=true;return BackdropTransfer::Fault;}
        return BackdropTransfer::Ready;
    }
};
}
