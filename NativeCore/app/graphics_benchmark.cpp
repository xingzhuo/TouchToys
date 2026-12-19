#include "../render/glass_material.h"
#include "../log.h"
#include <psapi.h>
#include <cstdio>
#include <cstdarg>
#include <charconv>
#include <string_view>
#include <cstring>
#include <algorithm>
// This test binary resolves renderer logging to stderr, not the production log.
namespace atrium {
void Log(const wchar_t* format,...){va_list args;va_start(args,format);vfwprintf(stderr,format,args);va_end(args);fputwc(L'\n',stderr);}
void ShutdownLog(){}
struct GlassBenchmarkAccess {
    // Verify the actual GPU ROI, including every off-screen texel. This
    // exercises the shared packed border shader independently of glass style.
    static void CheckEdge(GlassRenderer& r,ID3D11Texture2D* source,
        const std::vector<uint32_t>& pattern,UINT width,UINT height,int x,int y){
        r.UpdateBackdrop(source,x,y);
        D3D11_TEXTURE2D_DESC desc{};r.roi_->GetDesc(&desc);
        desc.MipLevels=1;desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
        winrt::com_ptr<ID3D11Texture2D> staging;
        winrt::check_hresult(r.gpu_.device->CreateTexture2D(&desc,nullptr,staging.put()));
        auto ctx=r.gpu_.context;
        ctx->CopySubresourceRegion(staging.get(),0,0,0,0,r.roi_.get(),0,nullptr);ctx->Flush();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        winrt::check_hresult(ctx->Map(staging.get(),0,D3D11_MAP_READ,0,&mapped));
        struct Unmap{ID3D11DeviceContext* ctx;ID3D11Texture2D* t;~Unmap(){ctx->Unmap(t,0);}} unmap{ctx.get(),staging.get()};
        const int originX=x-r.roiOrigin_.x,originY=y-r.roiOrigin_.y;
        for(UINT row=0;row<desc.Height;++row){
            auto pixels=reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData)+size_t(row)*mapped.RowPitch);
            for(UINT col=0;col<desc.Width;++col){
                int sx=std::clamp(originX+int(col),0,int(width)-1);
                int sy=std::clamp(originY+int(row),0,int(height)-1);
                if(pixels[col]!=pattern[size_t(sy)*width+sx])
                    throw std::runtime_error("GPU packed border pixel mismatch");
            }
        }
        if(r.edgeRows_&&r.edgeColumns_){
            D3D11_TEXTURE2D_DESC rows{},columns{};
            r.edgeRows_->GetDesc(&rows);r.edgeColumns_->GetDesc(&columns);
            if(rows.Width!=desc.Width||rows.Height!=2||columns.Width!=2||columns.Height!=desc.Height)
                throw std::runtime_error("unexpected scratch allocation size");
            auto old=uint64_t(desc.Width)*desc.Height*4;
            auto packed=uint64_t(rows.Width*rows.Height+columns.Width*columns.Height)*4;
            std::printf("{\"phase\":\"edge-exact\",\"x\":%d,\"y\":%d,\"roiPixels\":%llu,\"oldScratchBytes\":%llu,\"packedScratchBytes\":%llu}\n",
                x,y,static_cast<unsigned long long>(desc.Width)*desc.Height,
                static_cast<unsigned long long>(old),static_cast<unsigned long long>(packed));
        }
    }
    static std::vector<uint8_t> DrawPixels(GlassRenderer& renderer,const GlassParams& params,const std::function<void(ID2D1DeviceContext2*)>& overlay){
        if(!renderer.DrawFrame(std::span<const GlassParams>(&params,1),overlay,true))throw std::runtime_error("draw failed");
        winrt::com_ptr<ID3D11Texture2D> back;
        winrt::check_hresult(renderer.swap_->GetBuffer(0,IID_PPV_ARGS(back.put())));
        D3D11_TEXTURE2D_DESC desc{};back->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
        winrt::com_ptr<ID3D11Texture2D> staging;
        winrt::check_hresult(renderer.gpu_.device->CreateTexture2D(&desc,nullptr,staging.put()));
        auto ctx=renderer.gpu_.context;
        ctx->CopyResource(staging.get(),back.get());ctx->Flush();
        D3D11_MAPPED_SUBRESOURCE mapped{};const auto deadline=GetTickCount64()+3000;
        for(;;){
            auto hr=ctx->Map(staging.get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(SUCCEEDED(hr))break;
            if(hr!=DXGI_ERROR_WAS_STILL_DRAWING||GetTickCount64()>=deadline)winrt::check_hresult(hr);
            Sleep(5);
        }
        struct Unmap{ID3D11DeviceContext* ctx;ID3D11Texture2D* texture;~Unmap(){ctx->Unmap(texture,0);}} unmap{ctx.get(),staging.get()};
        std::vector<uint8_t> data(size_t(desc.Width)*desc.Height*4);
        for(UINT y=0;y<desc.Height;++y)std::memcpy(data.data()+size_t(y)*desc.Width*4,static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,size_t(desc.Width)*4);
        return data;
    }
};
}
namespace {
struct Window {
    HWND hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Native graphics benchmark",
        WS_POPUP,0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    ~Window(){if(hwnd)DestroyWindow(hwnd);}
};
struct Sample{uint64_t privateBytes{},workingBytes{};DWORD handles{};uint64_t local{},nonlocal{};bool gpuValid{};};
Sample Measure(IDXGIAdapter3* adapter){
    Sample result;PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);
    if(!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m))||
        !GetProcessHandleCount(GetCurrentProcess(),&result.handles))winrt::throw_last_error();
    result.privateBytes=m.PrivateUsage;result.workingBytes=m.WorkingSetSize;
    DXGI_QUERY_VIDEO_MEMORY_INFO a{},b{};
    if(adapter&&SUCCEEDED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&a))&&
        SUCCEEDED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL,&b))){
        result.gpuValid=true;result.local=a.CurrentUsage;result.nonlocal=b.CurrentUsage;
    }
    return result;
}
void Print(const char* phase,unsigned cycle,const Sample& s){
    std::printf("{\"phase\":\"%s\",\"cycle\":%u,\"privateBytes\":%llu,\"workingBytes\":%llu,\"handles\":%lu,",
        phase,cycle,static_cast<unsigned long long>(s.privateBytes),static_cast<unsigned long long>(s.workingBytes),s.handles);
    if(s.gpuValid)std::printf("\"localBytes\":%llu,\"nonlocalBytes\":%llu}\n",static_cast<unsigned long long>(s.local),static_cast<unsigned long long>(s.nonlocal));
    else std::puts("\"localBytes\":null,\"nonlocalBytes\":null}");
}
void DrainGpu(atrium::Gpu& gpu){
    gpu.context->ClearState();
    D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
    winrt::com_ptr<ID3D11Query> q;winrt::check_hresult(gpu.device->CreateQuery(&desc,q.put()));
    gpu.context->End(q.get());gpu.context->Flush();
    const auto end=GetTickCount64()+3000;
    for(;;){
        auto hr=gpu.context->GetData(q.get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr==S_OK)return;
        if(FAILED(hr))winrt::check_hresult(hr);
        if(GetTickCount64()>=end)throw std::runtime_error("GPU completion timeout");
        Sleep(5);
    }
}
}
namespace {
int DeviceCycles(unsigned cycles){
    // Keep only the telemetry adapter between iterations, never a device,
    // immediate context, texture, renderer or HWND.
    winrt::com_ptr<IDXGIAdapter3> budget;
    LUID firstLuid{};
    Print("cold-process",0,Measure(nullptr));
    for(unsigned i=1;i<=cycles;++i){
        {
            atrium::Gpu gpu;
            const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
            winrt::check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                levels,ARRAYSIZE(levels),D3D11_SDK_VERSION,gpu.device.put(),nullptr,gpu.context.put()));
            auto dxgi=gpu.device.as<IDXGIDevice>();
            winrt::com_ptr<IDXGIAdapter> adapter;
            winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
            DXGI_ADAPTER_DESC desc{};winrt::check_hresult(adapter->GetDesc(&desc));
            if(i==1){firstLuid=desc.AdapterLuid;budget=adapter.try_as<IDXGIAdapter3>();}
            else if(desc.AdapterLuid.HighPart!=firstLuid.HighPart||desc.AdapterLuid.LowPart!=firstLuid.LowPart)
                throw std::runtime_error("benchmark adapter changed");
            winrt::check_hresult(adapter->GetParent(IID_PPV_ARGS(gpu.factory.put())));
            D3D11_TEXTURE2D_DESC td{1024,768,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET};
            winrt::com_ptr<ID3D11Texture2D> backdrop;
            winrt::check_hresult(gpu.device->CreateTexture2D(&td,nullptr,backdrop.put()));
            winrt::com_ptr<ID3D11RenderTargetView> rtv;
            winrt::check_hresult(gpu.device->CreateRenderTargetView(backdrop.get(),nullptr,rtv.put()));
            const float color[]{.22f,.4f,.65f,1.f};gpu.context->ClearRenderTargetView(rtv.get(),color);
            {
                Window window;if(!window.hwnd||IsWindowVisible(window.hwnd))throw std::runtime_error("hidden window unavailable");
                atrium::GlassRenderer renderer(gpu,window.hwnd,640,480,true,true,false,atrium::GlassResourceMode::Direct);
                renderer.UpdateBackdrop(backdrop.get(),64,64);
                const auto params=touchtoys::render::MakeGlassParams({},640,480,96);
                unsigned draws=0;
                if(!renderer.Present(params,[&](ID2D1DeviceContext2* dc){
                    winrt::com_ptr<ID2D1SolidColorBrush> brush;
                    winrt::check_hresult(dc->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),brush.put()));
                    dc->FillRectangle(D2D1::RectF(20,20,50,50),brush.get());++draws;
                })||draws!=1||!renderer.HasPresented()||renderer.ReadbackPending())return 5;
                DrainGpu(gpu);Print("device-allocated",i,Measure(budget.get()));
            }
            rtv=nullptr;backdrop=nullptr;DrainGpu(gpu);
        }
        Sleep(200);Print("device-cycle-released",i,Measure(budget.get()));
    }
    Sleep(3000);Print("settled-with-adapter",cycles,Measure(budget.get()));
    budget=nullptr;
    Sleep(1000);Print("all-owned-references-released",cycles,Measure(nullptr));
    std::printf("{\"deviceCycles\":%u}\n",cycles);
    return 0;
}
}
int main(int argc,char** argv){
    if(argc!=3)return 2;
    std::string_view mode=argv[1],arg=argv[2];unsigned cycles{};
    auto parsed=std::from_chars(arg.data(),arg.data()+arg.size(),cycles);
    if(parsed.ec!=std::errc{}||parsed.ptr!=arg.data()+arg.size()||!cycles||cycles>30||
        (mode!="direct"&&mode!="cached"&&mode!="compare"&&mode!="device-cycle"&&mode!="edge-check"))return 2;
    try{
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        if(mode=="device-cycle")return DeviceCycles(cycles);
        atrium::Gpu gpu;
        const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        winrt::check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels,ARRAYSIZE(levels),D3D11_SDK_VERSION,gpu.device.put(),nullptr,gpu.context.put()));
        auto dxgi=gpu.device.as<IDXGIDevice>();winrt::com_ptr<IDXGIAdapter> adapter;
        winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
        winrt::check_hresult(adapter->GetParent(IID_PPV_ARGS(gpu.factory.put())));
        auto budget=adapter.try_as<IDXGIAdapter3>();
        // Synthetic solid-colour texture only; no WGC, desktop duplication or monitor reads.
        D3D11_TEXTURE2D_DESC td{1024,768,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET};
        winrt::com_ptr<ID3D11Texture2D> backdrop;winrt::check_hresult(gpu.device->CreateTexture2D(&td,nullptr,backdrop.put()));
        winrt::com_ptr<ID3D11RenderTargetView> rtv;winrt::check_hresult(gpu.device->CreateRenderTargetView(backdrop.get(),nullptr,rtv.put()));
        const float color[]{.22f,.4f,.65f,1.f};gpu.context->ClearRenderTargetView(rtv.get(),color);
        DrainGpu(gpu);Print("baseline",0,Measure(budget.get()));
        if(mode=="edge-check"){
            std::vector<uint32_t> pattern(size_t(td.Width)*td.Height);
            for(UINT y=0;y<td.Height;++y)for(UINT x=0;x<td.Width;++x)
                pattern[size_t(y)*td.Width+x]=0xff000000u|((x*255/(td.Width-1))<<16)|((y*255/(td.Height-1))<<8)|(((x/7+y/11)%2)?230u:30u);
            gpu.context->UpdateSubresource(backdrop.get(),0,nullptr,pattern.data(),td.Width*4,0);
            unsigned count=0;
            for(bool aligned:{false,true}){
                bool fault=false;
                atrium::GlassRenderer r(gpu,nullptr,640,480,true,false,aligned,atrium::GlassResourceMode::Direct,&fault,atrium::GlassOutput::ExternalComposition);
                for(POINT p:std::vector<POINT>{{0,0},{384,288},{0,128},{128,0},{384,128},{128,288},{-800,0},{1200,0},{0,-700},{0,900},{-800,-700},{1200,900},{128,128},{-20,270}}){
                    atrium::GlassBenchmarkAccess::CheckEdge(r,backdrop.get(),pattern,td.Width,td.Height,p.x,p.y);
                    ++count;
                }
                if(fault)throw std::runtime_error("edge renderer fault");
            }
            std::printf("{\"edgeCases\":%u}\n",count);
            return 0;
        }
        if(mode=="compare"){
            // Deterministic gradient and checkerboard, not desktop content.
            std::vector<uint32_t> pattern(size_t(td.Width)*td.Height);
            for(UINT y=0;y<td.Height;++y)for(UINT x=0;x<td.Width;++x)
                pattern[size_t(y)*td.Width+x]=0xff000000u|((x*255/(td.Width-1))<<16)|((y*255/(td.Height-1))<<8)|(((x/32+y/32)%2)?230u:30u);
            gpu.context->UpdateSubresource(backdrop.get(),0,nullptr,pattern.data(),td.Width*4,0);
            unsigned compared=0;
            for(auto material:{touchtoys::render::GlassMaterial::Liquid,touchtoys::render::GlassMaterial::Frosted,touchtoys::render::GlassMaterial::Custom}){
                for(bool edge:{false,true}){
                    auto style=touchtoys::render::ResolveGlassStyle(material);
                    if(material==touchtoys::render::GlassMaterial::Custom){style.tintR=.45f;style.blurMix=.65f;style.opacity=.8f;}
                    const auto params=touchtoys::render::MakeGlassParams(style,640,480,96);
                    auto pixels=[&](atrium::GlassResourceMode kind){
                        Window window;if(!window.hwnd||IsWindowVisible(window.hwnd))throw std::runtime_error("hidden window unavailable");
                        atrium::GlassRenderer r(gpu,window.hwnd,640,480,true,true,false,kind);
                        r.UpdateBackdrop(backdrop.get(),edge?0:128,edge?0:128);
                        auto overlay=[&](ID2D1DeviceContext2* dc){
                            winrt::com_ptr<ID2D1SolidColorBrush> brush;winrt::check_hresult(dc->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),brush.put()));
                            dc->FillRectangle(D2D1::RectF(20,20,50,50),brush.get());
                            winrt::com_ptr<IDWriteTextFormat> text;winrt::check_hresult(r.DWrite()->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,20,L"en-US",text.put()));
                            dc->DrawTextW(L"TouchToys",9,text.get(),D2D1::RectF(70,60,300,100),brush.get());
                        };
                        auto data=atrium::GlassBenchmarkAccess::DrawPixels(r,params,overlay);
                        DrainGpu(gpu);return data;
                    };
                    auto direct=pixels(atrium::GlassResourceMode::Direct),cached=pixels(atrium::GlassResourceMode::CachedComparison);
                    if(direct.size()!=cached.size()||direct.empty())return 5;
                    size_t different=0;unsigned maxDelta=0;
                    for(size_t i=0;i<direct.size();i+=4){
                        bool changed=false;
                        for(size_t c=0;c<4;++c){auto delta=unsigned(std::abs(int(direct[i+c])-int(cached[i+c])));maxDelta=std::max(maxDelta,delta);changed|=delta!=0;}
                        different+=changed;
                    }
                    std::printf("{\"material\":%u,\"edge\":%s,\"pixels\":%zu,\"different\":%zu,\"maxDelta\":%u}\n",unsigned(material),edge?"true":"false",direct.size()/4,different,maxDelta);
                    if(different)return 8;
                    ++compared;
                }
            }
            std::printf("{\"compared\":%u}\n",compared);
            return 0;
        }
        unsigned overlays=0;
        auto draw=[&](ID2D1DeviceContext2* dc){
            winrt::com_ptr<ID2D1SolidColorBrush> brush;winrt::check_hresult(dc->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),brush.put()));
            dc->FillRectangle(D2D1::RectF(20,20,50,50),brush.get());++overlays;
        };
        const auto resources=mode=="direct"?atrium::GlassResourceMode::Direct:atrium::GlassResourceMode::CachedComparison;
        for(unsigned i=1;i<=cycles;++i){
            {
                Window window;if(!window.hwnd||IsWindowVisible(window.hwnd))throw std::runtime_error("hidden window unavailable");
                atrium::GlassRenderer renderer(gpu,window.hwnd,640,480,true,true,false,resources);
                renderer.UpdateBackdrop(backdrop.get(),64,64);
                auto params=touchtoys::render::MakeGlassParams({},640,480,96);
                if(!renderer.Present(params,draw)||!renderer.HasPresented()||!renderer.LastPresentDrewGlass())return 5;
                if(mode=="direct"&&(renderer.ReadbackPending()||renderer.Poll()))return 5;
                DrainGpu(gpu);Print("allocated",i,Measure(budget.get()));
            }
            DrainGpu(gpu);
            // Give DWM asynchronous release a bounded opportunity to complete.
            Sleep(100);
            Print("released",i,Measure(budget.get()));
        }
        if(overlays!=cycles)return 5;
        // Drop all test-owned device and texture references; retain only adapter
        // for telemetry. Driver/DWM allocations can outlive COM references.
        rtv=nullptr;backdrop=nullptr;DrainGpu(gpu);
        dxgi=nullptr;gpu={};
        Sleep(1000);Print("device-released",cycles,Measure(budget.get()));
        std::printf("{\"completed\":%u,\"overlays\":%u}\n",cycles,overlays);
        return 0;
    }catch(const winrt::hresult_error& e){std::fprintf(stderr,"graphics HRESULT 0x%08X\n",static_cast<unsigned>(e.code().value));return 6;}
    catch(const std::exception& e){std::fprintf(stderr,"graphics failure: %s\n",e.what());return 7;}
}