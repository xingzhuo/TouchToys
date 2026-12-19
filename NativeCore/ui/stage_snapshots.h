#pragma once
#include "../render/capture.h"
#include "../shell/stage_tasks.h"
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include "../app/on_demand_work.h"
#include "../app/supervised_drain.h"
#include "../app/checked_subscription.h"
#include "../render/capture_wake.h"
#include <optional>
#include <deque>

namespace touchtoys::ui {
class StageSnapshots {
    struct Image {
        HWND source{};
        DWORD pid{};
        ULONGLONG time{};
        int w{}, h{};
        std::vector<DWORD> pixels;
    };
    struct Request { HWND view{}; shell::Tile tile; unsigned generation{}; };
    struct State{
        app::AsyncDrain drain;
        std::deque<std::shared_ptr<Image>> cache;
        std::mutex mutex;
        std::optional<Request> next,running;
        std::atomic_bool captureFault{};
        struct CancelEvent{
            std::atomic_bool& fault;
            HANDLE handle=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            explicit CancelEvent(std::atomic_bool& f):fault(f){}
            ~CancelEvent(){if(handle&&!CloseHandle(handle))fault.store(true,std::memory_order_release);}
            explicit operator bool()const noexcept{return handle!=nullptr;}
            HANDLE get()const noexcept{return handle;}
        };
        std::shared_ptr<CancelEvent> cancel;
        unsigned generation{};
        bool stopping{},attempted{},active{},fault{};
    };
    std::shared_ptr<State> state_=std::make_shared<State>();

    struct CaptureResources{
        using Pool=winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool;
        using PoolInterface=winrt::Windows::Graphics::Capture::IDirect3D11CaptureFramePool;
        std::atomic_bool& fault;
        Pool pool{nullptr};
        winrt::Windows::Graphics::Capture::GraphicsCaptureSession session{nullptr};
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame frame{nullptr};
        app::CheckedSubscription<PoolInterface,&winrt::impl::abi_t<PoolInterface>::remove_FrameArrived> subscription;
        template<class T> void CloseOne(T& resource)noexcept{
            if(resource){try{resource.Close();}catch(...){fault.store(true,std::memory_order_release);}resource=nullptr;}
        }
        void Close()noexcept{
            subscription.Reset();
            if(!subscription.Confirmed())fault.store(true,std::memory_order_release);
            CloseOne(frame);CloseOne(session);CloseOne(pool);
        }
        ~CaptureResources(){Close();}
    };
    static std::shared_ptr<Image> Capture(const shell::Tile& tile,HANDLE cancel,State& state) {
        namespace wc=winrt::Windows::Graphics::Capture;
        namespace dx=winrt::Windows::Graphics::DirectX;
        if (WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT||!tile.Alive() || IsIconic(tile.hwnd) || !wc::GraphicsCaptureSession::IsSupported()) return {};
        auto factory=winrt::get_activation_factory<wc::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        wc::GraphicsCaptureItem item{nullptr};
        winrt::check_hresult(factory->CreateForWindow(tile.hwnd,winrt::guid_of<wc::GraphicsCaptureItem>(),winrt::put_abi(item)));
        auto size=item.Size();
        if (size.Width<=0 || size.Height<=0 || int64_t(size.Width)*size.Height>16777216) return {};
        auto gpu=atrium::Gpu::ForMonitor(MonitorFromWindow(tile.hwnd,MONITOR_DEFAULTTONEAREST));
        winrt::com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(gpu.device.as<IDXGIDevice>().get(),inspectable.put()));
        auto device=inspectable.as<dx::Direct3D11::IDirect3DDevice>();
        CaptureResources resources{state.captureFault};
        resources.pool=wc::Direct3D11CaptureFramePool::CreateFreeThreaded(device,dx::DirectXPixelFormat::B8G8R8A8UIntNormalized,1,size);
        // Disconnect the borrowed event before releasing it on every exit,
        // including cancellation and exceptions. A retained delegate owns the
        // wake gate, not the HANDLE or the Stage window.
        struct FrameSignal{
            std::atomic_bool& fault;
            HANDLE event{};
            std::shared_ptr<atrium::CaptureWake> wake;
            void Disconnect()noexcept{if(wake&&!wake->Disconnect())fault.store(true,std::memory_order_release);}
            ~FrameSignal(){Disconnect();if(event&&!CloseHandle(event))fault.store(true,std::memory_order_release);}
        } signal{state.captureFault,CreateEventW(nullptr,FALSE,FALSE,nullptr)};
        if(!signal.event){state.captureFault.store(true,std::memory_order_release);return {};}
        signal.wake=std::make_shared<atrium::CaptureWake>(signal.event);
        resources.subscription.Subscribe(resources.pool.as<CaptureResources::PoolInterface>(),[wake=signal.wake,&state](const auto& source){
            return source.FrameArrived(app::TrackedCallback(state.drain,[wake](auto const&,auto const&){wake->Signal();}));
        });
        resources.session=resources.pool.CreateCaptureSession(item);
        if(WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT)return {};
        resources.session.StartCapture();
        HANDLE waits[]{cancel,signal.event};
        const DWORD wait=WaitForMultipleObjects(2,waits,FALSE,450);
        const bool ready=wait==WAIT_OBJECT_0+1;
        if(wait!=WAIT_OBJECT_0&&wait!=WAIT_OBJECT_0+1&&wait!=WAIT_TIMEOUT)state.captureFault.store(true,std::memory_order_release);
        signal.Disconnect();
        resources.subscription.Reset();
        if(!resources.subscription.Confirmed())state.captureFault.store(true,std::memory_order_release);
        resources.frame=ready ? resources.pool.TryGetNextFrame() : nullptr;
        if(!resources.frame)return {};
        winrt::com_ptr<ID3D11Texture2D> texture;
        auto access=resources.frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(texture.put())));
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        auto content=resources.frame.ContentSize();
        int width=std::min<int>(desc.Width,content.Width), height=std::min<int>(desc.Height,content.Height);
        if (width<=0 || height<=0) return {};
        desc.Usage=D3D11_USAGE_STAGING;
        desc.BindFlags=desc.MiscFlags=0;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        winrt::com_ptr<ID3D11Texture2D> staging;
        winrt::check_hresult(gpu.device->CreateTexture2D(&desc,nullptr,staging.put()));
        gpu.context->CopyResource(staging.get(),texture.get());
        access=nullptr;texture=nullptr;
        resources.Close();
        auto image=std::make_shared<Image>();
        double ratio=std::min(1.,480./std::max(width,height));
        image->w=std::max(1,int(width*ratio)); image->h=std::max(1,int(height*ratio));
        image->pixels.resize(size_t(image->w)*image->h);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        winrt::check_hresult(gpu.context->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped));
        for (int y=0;y<image->h;++y) {
            auto row=reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(mapped.pData)+
                size_t(y*height/image->h)*mapped.RowPitch);
            for (int x=0;x<image->w;++x) image->pixels[size_t(y)*image->w+x]=row[x*width/image->w];
        }
        gpu.context->Unmap(staging.get(),0);
        image->source=tile.hwnd; image->pid=tile.pid; image->time=GetTickCount64();
        return image;
    }

    static void Run(const std::shared_ptr<State>& state)noexcept{
        auto& s=*state;
        try{
            winrt::init_apartment();
            struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
            for(;;){
                Request request;
                std::shared_ptr<State::CancelEvent> cancel;
                {
                    std::lock_guard lock(s.mutex);
                    // Decide idle and release admission under the same lock as
                    // submission, so an arriving request cannot be stranded.
                    if(s.stopping||!s.next){s.active=false;return;}
                    request=std::move(*s.next);s.next.reset();s.running=request;
                    cancel=std::make_shared<State::CancelEvent>(s.captureFault);
                    if(!*cancel){s.fault=true;s.running.reset();s.active=false;return;}
                    s.cancel=cancel;
                }
                std::shared_ptr<Image> image;
                try{image=Capture(request.tile,cancel->get(),s);}catch(...){}
                std::lock_guard lock(s.mutex);
                s.running.reset();s.cancel.reset();
                if(!image||s.stopping||s.generation!=request.generation||!request.tile.Alive())continue;
                std::erase_if(s.cache,[&](const auto& entry){return entry->source==image->source;});
                if(s.cache.size()>=16)s.cache.pop_front();
                s.cache.push_back(std::move(image));
                if(!PostMessageW(request.view,WM_APP+20,0,0))s.fault=true;
            }
        }catch(...){
            std::lock_guard lock(s.mutex);
            s.fault=true;s.active=false;s.next.reset();s.running.reset();s.cancel.reset();
        }
    }
public:
    ~StageSnapshots(){Stop(0);}
    // UI owner only. A timed-out batch retains its own inert State, not this
    // window/Panel. No unbounded join or thread termination.
    bool Attempted()const noexcept{std::lock_guard lock(state_->mutex);return state_->attempted;}
    void BeginStop(DWORD budget)noexcept{
        auto& s=*state_;
        {
            std::lock_guard lock(s.mutex);
            if(!s.stopping){s.stopping=true;++s.generation;s.next.reset();s.cache.clear();
                if(s.cancel&&!SetEvent(s.cancel->get()))s.fault=true;}
        }
        s.drain.Close(budget);
    }
    bool Stop(DWORD budget,HANDLE owner=nullptr)noexcept{
        BeginStop(budget);
        auto& s=*state_;
        // Use the same bounded STA completion path as the other producers.
        // The owner losing its process lease is never a clean stop.
        bool waitClean=!owner||WaitForSingleObject(owner,0)==WAIT_TIMEOUT;
        if(waitClean&&s.drain.Status()==app::DrainStatus::Pending){
            if(!budget)waitClean=false;
            else {
                const auto result=owner?app::WaitForSupervisedDrain(s.drain,owner,budget):
                    app::WaitForManualDrain(s.drain,budget);
                waitClean=result==app::SupervisedDrainResult::Drained;
            }
        }
        if(owner&&WaitForSingleObject(owner,0)!=WAIT_TIMEOUT)waitClean=false;
        std::lock_guard lock(s.mutex);
        if(!waitClean)s.fault=true;
        const bool drained=s.drain.Status()==app::DrainStatus::Drained;
        const bool closed=drained&&s.drain.ReleaseEvent();
        return s.stopping&&!s.active&&!s.next&&!s.running&&!s.cancel&&s.cache.empty()&&!s.fault&&!s.captureFault.load(std::memory_order_acquire)&&closed;
    }
    void Hide(){
        auto& s=*state_;std::lock_guard lock(s.mutex);
        ++s.generation;s.next.reset();
        if(s.cancel&&!SetEvent(s.cancel->get()))s.fault=true;
    }
    void RequestImage(HWND view,const shell::Tile& tile){
        if(IsIconic(tile.hwnd)||!tile.Alive())return;
        auto& s=*state_;std::lock_guard lock(s.mutex);
        if(s.stopping||s.fault)return;
        for(const auto& i:s.cache)
            if(i->source==tile.hwnd&&i->pid==tile.pid&&GetTickCount64()-i->time<15000)return;
        if(s.running&&s.running->generation==s.generation&&s.running->tile.hwnd==tile.hwnd){
            s.next.reset();return;
        }
        s.next=Request{view,tile,s.generation};
        if(s.active)return;
        s.attempted=true;s.active=true;
        if(!app::SubmitOnDemandWork(s.drain,[state=state_]()noexcept{Run(state);})){
            s.active=false;s.fault=true;s.next.reset();
        }
    }
    bool Draw(HDC dc,RECT area,const shell::Tile& tile) {
        if (!tile.Alive()) return false;
        std::shared_ptr<Image> image;
        { std::lock_guard lock(state_->mutex);
          for (auto& i:state_->cache) if (i->source==tile.hwnd && i->pid==tile.pid) { image=i; break; } }
        if (!image) return false;
        int width=area.right-area.left, height=area.bottom-area.top;
        double scale=std::min(double(width)/image->w,double(height)/image->h);
        int w=int(image->w*scale),h=int(image->h*scale);
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),image->w,-image->h,1,32,BI_RGB};
        StretchDIBits(dc,area.left+(width-w)/2,area.top+(height-h)/2,w,h,0,0,image->w,image->h,
            image->pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        return true;
    }
};
}