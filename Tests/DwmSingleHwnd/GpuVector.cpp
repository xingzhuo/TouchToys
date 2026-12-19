#include <windows.h>
#include <wrl/client.h>
#include <d2d1.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <windows.graphics.interop.h>
#include <windows.ui.composition.interop.h>
#include <array>
using Microsoft::WRL::ComPtr;
namespace wc=winrt::Windows::UI::Composition;
namespace wd=winrt::Windows::UI::Composition::Desktop;
struct GeoSource : winrt::implements<GeoSource,winrt::Windows::Graphics::IGeometrySource2D,ABI::Windows::Graphics::IGeometrySource2DInterop>{
    int index;float r;
    GeoSource(int i,float radius):index(i),r(radius){}
    HRESULT Build(ID2D1Factory* factory,ID2D1Geometry** out) noexcept {
        if(!factory||!out)return E_POINTER;*out=nullptr;
        try{
            ComPtr<ID2D1RectangleGeometry> box;ComPtr<ID2D1EllipseGeometry> circle;ComPtr<ID2D1PathGeometry> path;ComPtr<ID2D1GeometrySink> sink;
            winrt::check_hresult(factory->CreateRectangleGeometry(D2D1::RectF(0,0,r,r),&box));
            winrt::check_hresult(factory->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F((index&1)?0:r,(index&2)?0:r),r,r),&circle));
            winrt::check_hresult(factory->CreatePathGeometry(&path));winrt::check_hresult(path->Open(&sink));
            winrt::check_hresult(box->CombineWithGeometry(circle.Get(),D2D1_COMBINE_MODE_EXCLUDE,nullptr,sink.Get()));
            winrt::check_hresult(sink->Close());return path.CopyTo(out);
        }catch(...){return winrt::to_hresult();}
    }
    HRESULT __stdcall GetGeometry(ID2D1Geometry** out) noexcept override{
        ComPtr<ID2D1Factory> f;HRESULT hr=D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,f.GetAddressOf());
        return FAILED(hr)?hr:Build(f.Get(),out);
    }
    HRESULT __stdcall TryGetGeometryUsingFactory(ID2D1Factory* f,ID2D1Geometry** out) noexcept override{return Build(f,out);}
};
struct VectorMask {
    wc::Compositor comp{nullptr};
    wd::DesktopWindowTarget target{nullptr};
    wc::ContainerVisual root{nullptr};
    std::array<wc::ShapeVisual,2> cards{nullptr,nullptr};
    std::array<std::array<wc::CompositionSpriteShape,4>,2> corners{{ {nullptr,nullptr,nullptr,nullptr},{nullptr,nullptr,nullptr,nullptr} }};
    std::array<RECT,2> old{};
    bool placed=false;
    int radius=0;
    void Init(HWND hwnd,int r,UINT color){
        radius=r;if(r<1||r>128)winrt::throw_hresult(E_INVALIDARG);
        // Never create an extra dispatch thread/queue if none is already present.
        if(!winrt::Windows::System::DispatcherQueue::GetForCurrentThread())winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_NOT_READY));
        comp=wc::Compositor();
        auto interop=comp.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
        winrt::check_hresult(interop->CreateDesktopWindowTarget(hwnd,TRUE,reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target))));
        root=comp.CreateContainerVisual();target.Root(root);
        auto brush=comp.CreateColorBrush(winrt::Windows::UI::Color{255,uint8_t(color&255),uint8_t((color>>8)&255),uint8_t((color>>16)&255)});
        std::array<wc::CompositionPathGeometry,4> geo{nullptr,nullptr,nullptr,nullptr};
        for(int i=0;i<4;i++)geo[i]=comp.CreatePathGeometry(wc::CompositionPath(winrt::make<GeoSource>(i,float(r))));
        for(int c=0;c<2;c++){
            cards[c]=comp.CreateShapeVisual();root.Children().InsertAtTop(cards[c]);
            for(int i=0;i<4;i++){
                corners[c][i]=comp.CreateSpriteShape(geo[i]);corners[c][i].FillBrush(brush);cards[c].Shapes().Append(corners[c][i]);
            }
        }
    }
    void Update(const RECT* rects){
        for(int c=0;c<2;c++){
            auto& v=rects[c];auto& p=old[c];auto w=v.right-v.left,h=v.bottom-v.top;
            if(w<2*radius||h<2*radius)winrt::throw_hresult(E_INVALIDARG);
            if(!placed||v.left!=p.left||v.top!=p.top)cards[c].Offset({float(v.left),float(v.top),0});
            if(!placed||w!=p.right-p.left||h!=p.bottom-p.top){
                cards[c].Size({float(w),float(h)});
                for(int i=0;i<4;i++)corners[c][i].Offset({float((i&1)?w-radius:0),float((i&2)?h-radius:0)});
            }
            p=v;
        }
        placed=true;
    }
    void Retire(){
        if(target){target.Root(nullptr);target.Close();target=nullptr;}
        if(root){root.Children().RemoveAll();root.Close();root=nullptr;}
        for(auto& card:cards)if(card){card.Shapes().Clear();card.Close();card=nullptr;}
        for(auto& group:corners)for(auto& corner:group)if(corner){corner.Close();corner=nullptr;}
        if(comp){comp.Close();comp=nullptr;}
    }
};
extern "C" __declspec(dllexport) HRESULT __cdecl GpuVectorCreate(HWND hwnd,int r,UINT color,VectorMask** result){
    if(!result||!IsWindow(hwnd))return E_INVALIDARG;*result=nullptr;
    auto m=new(std::nothrow) VectorMask();if(!m)return E_OUTOFMEMORY;
    try{m->Init(hwnd,r,color);*result=m;return S_OK;}catch(...){auto hr=winrt::to_hresult();try{m->Retire();}catch(...){}delete m;return hr;}
}
extern "C" __declspec(dllexport) HRESULT __cdecl GpuVectorUpdate(VectorMask* m,RECT a,RECT b){
    if(!m)return E_POINTER;try{RECT r[]{a,b};m->Update(r);return S_OK;}catch(...){return winrt::to_hresult();}
}
extern "C" __declspec(dllexport) HRESULT __cdecl GpuVectorDestroy(VectorMask* m){
    if(!m)return E_POINTER;HRESULT hr=S_OK;try{m->Retire();}catch(...){hr=winrt::to_hresult();}delete m;return hr;
}
