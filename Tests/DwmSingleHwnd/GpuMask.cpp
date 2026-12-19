#include <windows.h>
#include <wrl/client.h>
#include <dcomp.h>
#include <d3d11.h>
#include <d2d1.h>
#include <dxgi.h>
#include <new>
#include <array>
using Microsoft::WRL::ComPtr;
#define TRY(x) do { HRESULT hr_=(x); if(FAILED(hr_))return hr_; }while(0)
struct Mask {
    ComPtr<ID3D11Device> d3d;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDCompositionDevice> comp;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> root;
    ComPtr<ID2D1Factory> factory;
    std::array<ComPtr<IDCompositionSurface>,4> surfaces;
    std::array<ComPtr<IDCompositionVisual>,2> cards;
    std::array<std::array<ComPtr<IDCompositionVisual>,4>,2> corners;
    std::array<RECT,2> old{};
    int radius=0;
    bool placed=false;
    HRESULT Tile(int i,UINT r,UINT color) {
        TRY(comp->CreateSurface(r,r,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,&surfaces[i]));
        POINT offset{};
        ComPtr<IDXGISurface> dxgiSurface;
        TRY(surfaces[i]->BeginDraw(nullptr,IID_PPV_ARGS(&dxgiSurface),&offset));
        HRESULT hr=DrawTile(i,r,color,offset,dxgiSurface.Get());
        dxgiSurface.Reset();
        HRESULT end=surfaces[i]->EndDraw();
        return FAILED(hr)?hr:end;
    }
    HRESULT DrawTile(int i,UINT r,UINT color,POINT offset,IDXGISurface* surface){
        ComPtr<ID2D1RenderTarget> rt;
        auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
        TRY(factory->CreateDxgiSurfaceRenderTarget(surface,&props,&rt));
        float f=float(r);
        ComPtr<ID2D1RectangleGeometry> box;
        ComPtr<ID2D1EllipseGeometry> circle;
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        TRY(factory->CreateRectangleGeometry(D2D1::RectF(0,0,f,f),&box));
        TRY(factory->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F((i&1)?0:f,(i&2)?0:f),f,f),&circle));
        TRY(factory->CreatePathGeometry(&path));TRY(path->Open(&sink));
        TRY(box->CombineWithGeometry(circle.Get(),D2D1_COMBINE_MODE_EXCLUDE,nullptr,sink.Get()));
        TRY(sink->Close());sink.Reset();
        ComPtr<ID2D1SolidColorBrush> brush;
        TRY(rt->CreateSolidColorBrush(D2D1::ColorF(float(color&255)/255,float((color>>8)&255)/255,float((color>>16)&255)/255,1),&brush));
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Translation(float(offset.x),float(offset.y)));
        rt->PushAxisAlignedClip(D2D1::RectF(0,0,f,f),D2D1_ANTIALIAS_MODE_ALIASED);
        rt->Clear(D2D1::ColorF(0,0,0,0));
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->FillGeometry(path.Get(),brush.Get());
        rt->PopAxisAlignedClip();
        return rt->EndDraw();
    }
    HRESULT Init(HWND hwnd,int r,UINT color){
        radius=r;
        if(radius<1||radius>128)return E_INVALIDARG;
        TRY(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d3d,nullptr,nullptr));
        TRY(d3d.As(&dxgi));
        TRY(DCompositionCreateDevice(dxgi.Get(),IID_PPV_ARGS(&comp)));
        TRY(comp->CreateTargetForHwnd(hwnd,TRUE,&target));
        TRY(comp->CreateVisual(&root));TRY(target->SetRoot(root.Get()));
        TRY(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()));
        for(int i=0;i<4;i++)TRY(Tile(i,UINT(r),color));
        for(int c=0;c<2;c++){
            TRY(comp->CreateVisual(&cards[c]));
            TRY(root->AddVisual(cards[c].Get(),FALSE,nullptr));
            for(int i=0;i<4;i++){
                TRY(comp->CreateVisual(&corners[c][i]));
                TRY(corners[c][i]->SetContent(surfaces[i].Get()));
                TRY(cards[c]->AddVisual(corners[c][i].Get(),FALSE,nullptr));
            }
        }
        return S_OK;
    }
    HRESULT Update(const RECT* r){
        for(int c=0;c<2;c++){
            auto& v=r[c];auto& p=old[c];
            if(!placed||v.left!=p.left)TRY(cards[c]->SetOffsetX(float(v.left)));
            if(!placed||v.top!=p.top)TRY(cards[c]->SetOffsetY(float(v.top)));
            auto w=v.right-v.left,h=v.bottom-v.top;
            if(!placed||w!=p.right-p.left||h!=p.bottom-p.top){
                if(w<2*radius||h<2*radius)return E_INVALIDARG;
                for(int i=0;i<4;i++){
                    TRY(corners[c][i]->SetOffsetX(float((i&1)?w-radius:0)));
                    TRY(corners[c][i]->SetOffsetY(float((i&2)?h-radius:0)));
                }
            }
            p=v;
        }
        placed=true;
        return comp->Commit();
    }
    HRESULT Retire(){
        if(!target||!comp)return S_OK;
        TRY(target->SetRoot(nullptr));TRY(comp->Commit());return comp->WaitForCommitCompletion();
    }
};
extern "C" __declspec(dllexport) HRESULT __cdecl GpuMaskCreate(HWND hwnd,int r,UINT color,Mask** result){
    if(!result||!IsWindow(hwnd))return E_INVALIDARG;*result=nullptr;
    auto m=new(std::nothrow) Mask();if(!m)return E_OUTOFMEMORY;
    HRESULT hr=m->Init(hwnd,r,color);if(FAILED(hr)){delete m;return hr;}
    *result=m;return S_OK;
}
extern "C" __declspec(dllexport) HRESULT __cdecl GpuMaskUpdate(Mask* m,RECT a,RECT b){
    if(!m)return E_POINTER;RECT r[]{a,b};return m->Update(r);
}
extern "C" __declspec(dllexport) HRESULT __cdecl GpuMaskDestroy(Mask* m){
    if(!m)return E_POINTER;HRESULT hr=m->Retire();delete m;return hr;
}
