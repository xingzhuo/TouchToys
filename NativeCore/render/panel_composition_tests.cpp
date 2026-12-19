#include "panel_composition_surface.h"
#include "glass_material.h"
#include "render_host.h"
#include <winrt/Windows.System.h>
#include <DispatcherQueue.h>
#include <cstdio>
using namespace touchtoys::render;
extern "C" __declspec(dllimport) int WINAPI TT_PanelGlassAttachV1(HWND,unsigned,unsigned,IUnknown*,const GlassStyle*,float,HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_PanelGlassRenderV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_PanelGlassStatusV1(HWND)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_PanelGlassBrushV1(HWND,IUnknown**)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_PanelGlassDetachV1(HWND)noexcept;
namespace comp=winrt::Windows::UI::Composition;
namespace sys=winrt::Windows::System;
int main(){
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    sys::DispatcherQueueController queue{nullptr};
    int result=0;
    try{
        DispatcherQueueOptions options{sizeof(DispatcherQueueOptions),DQTYPE_THREAD_CURRENT,DQTAT_COM_NONE};
        winrt::check_hresult(CreateDispatcherQueueController(options,reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(queue))));
        {
            comp::Compositor compositor;
            auto gpu=atrium::Gpu::ForMonitor(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY));
            bool releaseFault=false;
            {
                atrium::GlassRenderer renderer(gpu,nullptr,64,64,true,false,false,atrium::GlassResourceMode::Direct,&releaseFault,atrium::GlassOutput::ExternalComposition);
                auto surface=CreatePanelCompositionSurface(compositor,renderer);
                auto brush=compositor.CreateSurfaceBrush(surface);
                auto visual=compositor.CreateSpriteVisual();
                visual.Size({64,64});visual.Brush(brush);
                if(!visual.Brush()||!brush.Surface())throw std::runtime_error("composition surface not connected");
                std::puts("PASS caller-owned Windows compositor accepts actual Atrium swap chain");
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width=128;desc.Height=128;desc.MipLevels=1;desc.ArraySize=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
                winrt::com_ptr<ID3D11Texture2D> synthetic;winrt::com_ptr<ID3D11RenderTargetView> target;
                winrt::check_hresult(gpu.device->CreateTexture2D(&desc,nullptr,synthetic.put()));
                winrt::check_hresult(gpu.device->CreateRenderTargetView(synthetic.get(),nullptr,target.put()));
                const float color[]{.2f,.6f,.4f,1.f};
                gpu.context->ClearRenderTargetView(target.get(),color);
                renderer.UpdateBackdrop(synthetic.get(),32,32);
                if(!renderer.Ready()||!renderer.Present(MakeGlassParams(ResolveGlassStyle(GlassMaterial::Liquid),64,64,96),{})||!renderer.HasPresented())
                    throw std::runtime_error("external composition frame failed");
                std::puts("PASS GPU frame submitted to composition surface without desktop capture");
                visual.Brush(nullptr);brush.Surface(nullptr);
                visual.Close();brush.Close();
                surface.as<winrt::Windows::Foundation::IClosable>().Close();
                surface=nullptr;
                std::puts("PASS caller detaches and closes composition surface before renderer");
            }
            if(releaseFault)throw std::runtime_error("renderer release fault");
            {
                winrt::handle frame(CreateEventW(nullptr,FALSE,FALSE,nullptr));
                RenderHost host(frame.get());
                HWND hidden=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"Panel lifecycle fixture",WS_POPUP,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!hidden)throw std::runtime_error("hidden fixture failed");
                struct Cleanup{HWND hwnd;~Cleanup(){DestroyWindow(hwnd);}} cleanup{hidden};
                auto style=ResolveGlassStyle(GlassMaterial::Liquid);
                DWORD prior{},after{};
                if(!GetWindowDisplayAffinity(hidden,&prior))throw std::runtime_error("initial affinity");
                if(host.AttachPanel(hidden,L"ControlCenter",style,compositor)||host.AttachPanel(hidden,L"Stage",style,compositor)||
                    host.AttachPanel(hidden,L"Ball",style,compositor)||host.PresentedPanelBrush(hidden)||
                    !GetWindowDisplayAffinity(hidden,&after)||prior!=after||!host.Quiescent())
                    throw std::runtime_error("hidden/scope admission changed resources");
                std::puts("PASS hidden and out-of-scope panel denied without changing affinity or allocating capture");
                auto identity=reinterpret_cast<IUnknown*>(winrt::get_abi(compositor));
                HANDLE wake{};
                IUnknown* brush{};
                if(TT_PanelGlassAttachV1(hidden,0,7,identity,&style,8,&wake)!=0||wake||
                   TT_PanelGlassAttachV1(hidden,1,7,identity,&style,8,&wake)!=0||wake||
                   TT_PanelGlassAttachV1(hidden,2,7,identity,&style,8,&wake)!=0||wake||
                   TT_PanelGlassAttachV1(hidden,0,1,identity,&style,8,&wake)!=0||wake||
                   TT_PanelGlassRenderV1()!=-1||TT_PanelGlassStatusV1(hidden)!=-1||TT_PanelGlassBrushV1(hidden,&brush)!=-1||brush||
                   TT_PanelGlassDetachV1(hidden)!=-1||
                   !GetWindowDisplayAffinity(hidden,&after)||prior!=after)
                    throw std::runtime_error("panel bridge invalid admission");
                std::puts("PASS actual DLL bridge denies invalid or hidden admission, no frame handle or brush");
            }
            compositor.Close();
        }
    }catch(const winrt::hresult_error& e){std::printf("FAIL HRESULT %08lx\n",static_cast<unsigned long>(e.code().value));result=1;}
    catch(const std::exception& e){std::printf("FAIL %s\n",e.what());result=1;}
    if(queue){
        auto done=queue.ShutdownQueueAsync();
        const auto deadline=GetTickCount64()+2000;
        while(done.Status()==winrt::Windows::Foundation::AsyncStatus::Started&&GetTickCount64()<deadline){
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
            MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);
        }
        if(done.Status()!=winrt::Windows::Foundation::AsyncStatus::Completed){std::puts("FAIL dispatcher shutdown");result=1;}
        else std::puts("PASS fixture dispatcher shutdown");
        queue=nullptr;
    }
    winrt::uninit_apartment();return result;
}