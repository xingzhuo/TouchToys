#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
namespace touchtoys::app {
enum class CenterLayoutKind { Portrait,Landscape };
enum class CenterControl : size_t { Status,Volume,Mute,Network,Power,Artwork,Media,Previous,Playback,Next,Wifi,Bluetooth,Brightness,BrightnessLabel,Hotspot,Energy,Flight,Rotation,LauncherPrevious,LauncherMenu,LauncherNext,Tile0,Tools=31,Clock=32,Date=33,Tool0=34,Count=50 };
inline constexpr SIZE CenterDesign(CenterLayoutKind)noexcept{
    return SIZE{450,850};
}
struct CenterFit {CenterLayoutKind kind{};double factor{};int width{},height{};};
inline CenterFit FitCenterLayout(int workWidth,int workHeight,int frameWidth,int frameHeight,int gap,double requested,UINT dpi)noexcept{
    const int w=(std::max)(1,workWidth-2*gap-(std::max)(0,frameWidth));
    const int h=(std::max)(1,workHeight-2*gap-(std::max)(0,frameHeight));
    const double desired=std::clamp(std::isfinite(requested)?requested:1.,0.5,3.)*(dpi?dpi:96)/96.;
    auto fit=[&](CenterLayoutKind kind){
        const auto design=CenterDesign(kind);
        const auto factor=(std::min)({desired,double(w)/design.cx,double(h)/design.cy});
        return CenterFit{kind,factor,(std::max)(1,int(std::floor(design.cx*factor))),(std::max)(1,int(std::floor(design.cy*factor)))};
    };
    auto portrait=fit(CenterLayoutKind::Portrait);
    return portrait;
}
inline RECT ClampCenterRect(RECT work,int width,int height,POINT preferred,int gap)noexcept{
    const LONG w=(std::max)(1L,work.right-work.left),h=(std::max)(1L,work.bottom-work.top);
    const LONG gx=(std::min)(LONG((std::max)(0,gap)),(std::max)(0L,(w-1)/2));
    const LONG gy=(std::min)(LONG((std::max)(0,gap)),(std::max)(0L,(h-1)/2));
    const LONG ww=std::clamp(LONG(width),1L,w-2*gx),hh=std::clamp(LONG(height),1L,h-2*gy);
    const LONG x=std::clamp(preferred.x,work.left+gx,work.right-gx-ww);
    const LONG y=std::clamp(preferred.y,work.top+gy,work.bottom-gy-hh);
    return {x,y,x+ww,y+hh};
}
struct CenterLayout {
    std::array<RECT,size_t(CenterControl::Count)> controls{};
    double factor{};
};
inline CenterLayout ArrangeCenter(CenterLayoutKind kind,int clientWidth,int clientHeight)noexcept{
    CenterLayout result;auto design=CenterDesign(kind);
    if(clientWidth<=0||clientHeight<=0)return result;
    const double f=(std::min)(double(clientWidth)/design.cx,double(clientHeight)/design.cy);
    result.factor=f;
    const int ox=int(std::floor((clientWidth-design.cx*f)/2)),oy=int(std::floor((clientHeight-design.cy*f)/2));
    auto put=[&](CenterControl c,int x,int y,int w,int h){
        result.controls[size_t(c)]={ox+LONG(std::lround(x*f)),oy+LONG(std::lround(y*f)),
            ox+LONG(std::lround((x+w)*f)),oy+LONG(std::lround((y+h)*f))};
    };
    put(CenterControl::Clock,24,22,402,74);
    put(CenterControl::Date,24,96,402,25);
    put(CenterControl::Artwork,24,137,166,100);
    put(CenterControl::Media,24,239,166,16);
    put(CenterControl::Previous,24,257,50,46);put(CenterControl::Playback,82,257,50,46);put(CenterControl::Next,140,257,50,46);
    put(CenterControl::Wifi,198,137,50,50);put(CenterControl::Bluetooth,256,137,50,50);
    put(CenterControl::Energy,314,137,50,50);put(CenterControl::Flight,372,137,50,50);
    put(CenterControl::Hotspot,198,195,50,50);put(CenterControl::Power,198,253,50,50);
    put(CenterControl::Rotation,256,253,50,50);put(CenterControl::Mute,256,195,50,50);
    put(CenterControl::Brightness,314,195,50,86);put(CenterControl::Volume,372,195,50,108);
    put(CenterControl::BrightnessLabel,314,283,50,20);
    for(size_t i=0;i<16;++i)put(CenterControl(size_t(CenterControl::Tool0)+i),24+int(i%7)*58,319+int(i/7)*58,50,50);
    put(CenterControl::Tools,140,435,282,50);
    put(CenterControl::LauncherPrevious,24,501,40,32);put(CenterControl::LauncherMenu,72,501,306,32);put(CenterControl::LauncherNext,386,501,40,32);
    for(size_t i=0;i<10;++i)put(CenterControl(size_t(CenterControl::Tile0)+i),24+int(i%5)*80,549+int(i/5)*80,68,68);
    put(CenterControl::Network,24,771,402,25);put(CenterControl::Status,24,804,402,25);
    return result;
}
}