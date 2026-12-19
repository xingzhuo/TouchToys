#pragma once
#include "edge_geometry.h"
#include <vector>
namespace touchtoys::input {
inline LONG TaskbarAnchor(RECT screen) noexcept {
    LONG bottom=screen.bottom;
    for(auto cls:{L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd"}) {
        HWND h{};
        while((h=FindWindowExW(nullptr,h,cls,nullptr))) {
            RECT r{};
            if(IsWindowVisible(h) && GetWindowRect(h,&r) &&
                r.right>screen.left && r.left<screen.right && r.bottom>=screen.bottom-2 &&
                r.top>screen.top+(screen.bottom-screen.top)/2 && r.top<screen.bottom-4)
                bottom=(std::min)(bottom,r.top);
        }
    }
    return bottom;
}
class IndicatorVisual {
    HWND window_{};
    bool light_{true}, sampled_{},releaseFault_{};
    static LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l) {
        if(m==WM_NCHITTEST) return HTTRANSPARENT;
        if(m==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(h,m,w,l);
    }
public:
    IndicatorVisual()=default;
    ~IndicatorVisual(){Close();}
    bool Close()noexcept{if(window_){if(!DestroyWindow(window_))releaseFault_=true;else window_=nullptr;}return !releaseFault_&&!window_;}
    IndicatorVisual(const IndicatorVisual&)=delete;
    IndicatorVisual& operator=(const IndicatorVisual&)=delete;
    void Hide() noexcept { if(window_) ShowWindow(window_,SW_HIDE); }
    bool Show(HINSTANCE instance,RECT r) {
        const LONG w=r.right-r.left,h=r.bottom-r.top;
        if(w<=0 || h<=0 || w>4096 || h>256) return false;
        if(!window_) {
            WNDCLASSW wc{}; wc.hInstance=instance; wc.lpfnWndProc=Proc;
            wc.lpszClassName=L"TouchToys.Native.BottomIndicator";
            if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
            window_=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
                wc.lpszClassName,L"",WS_POPUP,r.left,r.top,w,h,nullptr,nullptr,instance,nullptr);
            if(!window_) return false;
        }
        HDC screen=GetDC(nullptr);
        if(!screen) return false;
        double brightness{}; int count{};
        for(int i=1;i<=5;++i) {
            const auto c=GetPixel(screen,r.left+w*i/6,r.top-3);
            if(c==CLR_INVALID) continue;
            brightness+=.2126*GetRValue(c)+.7152*GetGValue(c)+.0722*GetBValue(c); ++count;
        }
        light_=count==0 || brightness/count<(sampled_?(light_?155.:125.):140.);
        sampled_=true;
        HDC dc=CreateCompatibleDC(screen);
        BITMAPINFO bi{}; bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth=w; bi.bmiHeader.biHeight=-h; bi.bmiHeader.biPlanes=1;
        bi.bmiHeader.biBitCount=32; bi.bmiHeader.biCompression=BI_RGB;
        void* pixels{};
        HBITMAP bitmap=dc?CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&pixels,nullptr,0):nullptr;
        bool success=false;
        if(bitmap && pixels) {
            auto old=SelectObject(dc,bitmap);
            const double radius=h/2.;
            auto* image=static_cast<DWORD*>(pixels);
            for(LONG y=0;y<h;++y) for(LONG x=0;x<w;++x) {
                const double cx=std::clamp(x+.5,radius,(std::max)(radius,w-radius));
                const double dx=x+.5-cx,dy=y+.5-radius;
                const auto a=static_cast<DWORD>(235*std::clamp(radius+.5-std::hypot(dx,dy),0.,1.));
                const auto v=(light_?245u:25u)*a/255u;
                image[y*w+x]=(a<<24)|(v<<16)|(v<<8)|v;
            }
            POINT pos{r.left,r.top},zero{}; SIZE size{w,h};
            BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
            success=UpdateLayeredWindow(window_,screen,&pos,&size,dc,&zero,0,&blend,ULW_ALPHA)!=FALSE;
            if(!old||old==HGDI_ERROR||SelectObject(dc,old)!=bitmap)releaseFault_=true;
        }
        if(bitmap&&!DeleteObject(bitmap))releaseFault_=true;
        if(dc&&!DeleteDC(dc))releaseFault_=true;
        if(!ReleaseDC(nullptr,screen))releaseFault_=true;
        if(success) ShowWindow(window_,SW_SHOWNOACTIVATE); else Hide();
        return success;
    }
};
}
