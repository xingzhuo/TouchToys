#pragma once
#include <cstdint>
#include "raw_top_axes.h"

namespace touchtoys::input {
struct PassiveTouchRect { int left,top,right,bottom; };
inline bool IsUsableTouchRegion(PassiveTouchRect area,PassiveTouchRect monitor) noexcept {
    return int64_t(area.right)-area.left>1&&int64_t(area.bottom)-area.top>1&&
        area.left>=monitor.left&&area.top>=monitor.top&&area.right<=monitor.right&&area.bottom<=monitor.bottom&&
        int64_t(area.right)-area.left<=INT32_MAX&&int64_t(area.bottom)-area.top<=INT32_MAX;
}
inline bool CanUseSoleIntegratedTouchMapping(unsigned pointerTouchCount,unsigned validCount,bool integratedReady,bool externalPresent) noexcept {
    return integratedReady&&!externalPresent&&pointerTouchCount==1&&validCount==1;
}
// DMDO rotates the image counterclockwise. Sensor-to-image is its inverse.
// Swap axes before scaling: HID ranges and desktop aspect ratios can differ.
inline bool MapPassiveTouchToDesktop(const RawTopAxis& xAxis,const RawTopAxis& yAxis,
    uint32_t x,uint32_t y,int left,int top,int width,int height,unsigned dmdo,int& sx,int& sy) noexcept {
    if(width<=1||height<=1||dmdo>3||!xAxis.Contains(x)||!yAxis.Contains(y))return false;
    const int64_t a=int64_t(x)-xAxis.lo,b=int64_t(y)-yAxis.lo;
    const int64_t xr=int64_t(xAxis.hi)-xAxis.lo,yr=int64_t(yAxis.hi)-yAxis.lo;
    const auto scaled=[](int64_t value,int64_t range,int pixels){return int((value*(pixels-1)+range/2)/range);};
    int px{},py{};
    switch(dmdo){
    case 0:px=scaled(a,xr,width);py=scaled(b,yr,height);break;
    case 1:px=scaled(yr-b,yr,width);py=scaled(a,xr,height);break;
    case 2:px=scaled(xr-a,xr,width);py=scaled(yr-b,yr,height);break;
    case 3:px=scaled(b,yr,width);py=scaled(xr-a,xr,height);break;
    }
    sx=left+px;sy=top+py;return true;
}
}
