#pragma once
#include "glass_renderer.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Composition.h>
#include <windows.ui.composition.interop.h>

namespace touchtoys::render {
// Called on the owning WinUI composition thread. The caller supplies its
// own compositor; we never create a window target or a second visual tree.
// The caller must detach and close brush/surface before destroying renderer.
inline winrt::Windows::UI::Composition::ICompositionSurface
CreatePanelCompositionSurface(const winrt::Windows::UI::Composition::Compositor& compositor,const atrium::GlassRenderer& renderer){
    auto chain=renderer.ExternalSwapChain();
    if(!compositor||!chain)throw std::invalid_argument("External composition output required");
    auto interop=compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>();
    winrt::Windows::UI::Composition::ICompositionSurface surface{nullptr};
    winrt::check_hresult(interop->CreateCompositionSurfaceForSwapChain(chain,
        reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(winrt::put_abi(surface))));
    return surface;
}
// The original backdrop retains the returned brush only while this binding
// is live. Its owner replaces the target brush before explicit detach.
// Clearing Surface also severs the swap chain on emergency retirement.
class PanelCompositionOutput {
    winrt::Windows::UI::Composition::Compositor compositor_;
    winrt::Windows::UI::Composition::ICompositionSurface surface_{nullptr};
    winrt::Windows::UI::Composition::CompositionSurfaceBrush brush_{nullptr};
public:
    explicit PanelCompositionOutput(winrt::Windows::UI::Composition::Compositor compositor):compositor_(std::move(compositor)){}
    bool Create(const atrium::GlassRenderer& renderer){
        if(!compositor_||surface_||brush_)return false;
        surface_=CreatePanelCompositionSurface(compositor_,renderer);
        brush_=compositor_.CreateSurfaceBrush(surface_);
        brush_.Stretch(winrt::Windows::UI::Composition::CompositionStretch::Fill);
        return bool(brush_);
    }
    auto Brush()const noexcept{return brush_;}
    bool Close()noexcept{
        bool ok=true;
        if(brush_){
            try{brush_.Surface(nullptr);brush_.Close();brush_=nullptr;}catch(...){ok=false;}
        }
        if(surface_){
            try{surface_.as<winrt::Windows::Foundation::IClosable>().Close();surface_=nullptr;}catch(...){ok=false;}
        }
        return ok;
    }
    ~PanelCompositionOutput(){Close();}
};
}
