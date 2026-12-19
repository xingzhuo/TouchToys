#pragma once
#include <d2d1_3.h>
#include <d2d1_1helper.h>
#include <winrt/base.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <stdexcept>
#include <cmath>
#include "glass_material.h"

namespace touchtoys::render {
// One rounded glass body inside the original foreground canvas.
// Complex wheel sectors, holes and overlapping animated bodies require a
// dedicated mask representation; never approximate them with this rectangle.
struct OriginalGlassShape {
    float left{},top{},right{},bottom{},radius{},opacity=1;
    bool Valid(int width,int height)const noexcept{
        return std::isfinite(left)&&std::isfinite(top)&&std::isfinite(right)&&std::isfinite(bottom)&&
            std::isfinite(radius)&&std::isfinite(opacity)&&left>=0&&top>=0&&right<=width&&bottom<=height&&
            right>left&&bottom>top&&radius>=0&&radius<=std::min(right-left,bottom-top)*.5f&&opacity>=0&&opacity<=1;
    }
    atrium::GlassParams Params(GlassStyle style,int width,int height,float dpi)const{
        if(!Valid(width,height))throw std::invalid_argument("Original glass shape is outside its canvas");
        style.opacity*=opacity;
        auto p=MakeGlassParams(style,width,height,dpi);
        p.inset=0;p.shapeL=left;p.shapeT=top;p.shapeR=right;p.shapeB=bottom;p.radius=radius;
        return p;
    }
};
// Original gamepad body: distinct ellipse, circular-arc rounded rectangle,
// or concave D-pad. V1 six-float body remains unchanged for other overlays.
enum class OriginalGamepadKind:uint32_t{Rounded=1,Ellipse=2,DPad=3};
struct OriginalGamepadShape {
    OriginalGlassShape body;
    OriginalGamepadKind kind=OriginalGamepadKind::Rounded;
    float inset{};
    struct Cross{float outerX{},outerY{},armX{},armY{},verticalCut{},horizontalCut{};};
    Cross CrossGeometry()const noexcept{
        const float x=(body.right-body.left)*.5f,y=(body.bottom-body.top)*.5f;
        const float a=(x+inset)/3,b=(y+inset)/3;
        return {x,y,a,b,std::min(body.radius,.45f*std::min(2*a,y-b)),
            std::min(body.radius,.45f*std::min(2*b,x-a))};
    }
    bool Valid(int width,int height)const noexcept{
        if(width>2048||height>2048||!body.Valid(width,height)||!std::isfinite(inset)||inset<1||inset>16||
            std::abs(body.left-inset)>.01f||std::abs(body.top-inset)>.01f||
            (kind!=OriginalGamepadKind::Rounded&&kind!=OriginalGamepadKind::Ellipse&&kind!=OriginalGamepadKind::DPad))return false;
        if(kind!=OriginalGamepadKind::DPad)return true;
        const auto c=CrossGeometry();
        return std::abs(c.outerX-c.outerY)<.01f&&c.armX>0&&c.armY>0&&c.armX<c.outerX&&c.armY<c.outerY&&c.verticalCut>=0&&c.horizontalCut>=0;
    }
    // Exact membership of the original quadratic corner (not an ellipse).
    // The GPU uses this sign and a four-segment approximation to its distance.
    bool Contains(float x,float y)const noexcept{
        x=std::abs(x-(body.left+body.right)*.5f);y=std::abs(y-(body.top+body.bottom)*.5f);
        const auto c=CrossGeometry();
        if(kind==OriginalGamepadKind::Ellipse)
            return c.outerX>0&&c.outerY>0&&x*x/(c.outerX*c.outerX)+y*y/(c.outerY*c.outerY)<=1;
        if(kind==OriginalGamepadKind::Rounded){
            float qx=std::max(0.f,x-c.outerX+body.radius),qy=std::max(0.f,y-c.outerY+body.radius);
            return x<=c.outerX&&y<=c.outerY&&qx*qx+qy*qy<=body.radius*body.radius;
        }
        if(kind!=OriginalGamepadKind::DPad)return false;
        auto tip=[](float dx,float dy,float cut){
            return dx>=0&&dy>=0&&(cut<=0||dx>=cut||dy>=cut||std::sqrt(dx/cut)+std::sqrt(dy/cut)>=1);
        };
        return tip(c.armX-x,c.outerY-y,c.verticalCut)||tip(c.outerX-x,c.armY-y,c.horizontalCut);
    }
    atrium::GlassParams Params(GlassStyle style,int width,int height,float dpi)const{
        if(!Valid(width,height))throw std::invalid_argument("Invalid original gamepad geometry");
        auto p=body.Params(style,width,height,dpi);p.pad1=float(uint32_t(kind)+1);p.shadow=0;
        if(kind==OriginalGamepadKind::DPad){
            const auto c=CrossGeometry();
            p.parts[0][0]=c.armX;p.parts[0][1]=c.armY;p.parts[0][2]=c.verticalCut;p.parts[0][3]=c.horizontalCut;
        }
        return p;
    }
};
static_assert(sizeof(OriginalGamepadShape)==32);
// Physical wheel geometry. Angles are shared with the original GDI+
 // paths: outer +/-21.5 degrees, inner +/-20 degrees.
struct OriginalWheelShape {
    float x{},y{},scale{},progress{},visibility{};
    bool Valid(int width,int height)const noexcept{
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(scale)||!std::isfinite(progress)||!std::isfinite(visibility)||
            scale<=0||progress<0||progress>1||visibility<0||visibility>1)return false;
        const float r=108*scale*(.62f+.38f*progress);
        return progress==0||(x-r>=0&&y-r>=0&&x+r<=width&&y+r<=height);
    }
    atrium::GlassParams Params(GlassStyle style,int width,int height,float dpi)const{
        if(!Valid(width,height)||progress<=0)throw std::invalid_argument("Invalid wheel geometry");
        style.opacity*=visibility*progress*(245.f/255.f);
        auto p=MakeGlassParams(style,width,height,dpi);
        const float grow=scale*(.62f+.38f*progress),outer=108*grow;
        p.shapeL=x-outer;p.shapeT=y-outer;p.shapeR=x+outer;p.shapeB=y+outer;
        p.pad1=1;p.parts[0][0]=x;p.parts[0][1]=y;p.parts[0][2]=50*grow;p.parts[0][3]=outer;
        p.shadow=0;p.inset=0; // transparent gutters and central hole
        return p;
    }
};
// Top-down, tightly packed BGRA8 premultiplied alpha. A single bounded
// immutable snapshot of original UI foreground; no desktop pixels.
class OverlayBitmap {
    int width_{},height_{};
    std::vector<uint8_t> pixels_;
    mutable winrt::com_ptr<ID2D1Bitmap1> gpuBitmap_;
    mutable ID2D1DeviceContext2* gpuContext_{};
    mutable bool uploadDirty_{};
public:
    static constexpr size_t MaxBytes=16u*1024u*1024u;
    static bool ValidSize(int w,int h,size_t bytes)noexcept{
        return w>0&&h>0&&w<=4096&&h<=4096&&uint64_t(w)*uint64_t(h)*4<=MaxBytes&&bytes==uint64_t(w)*uint64_t(h)*4;
    }
    static bool ValidFrame(int w,int h,const uint8_t* pixels,size_t bytes)noexcept{
        return pixels?ValidSize(w,h,bytes):bytes==0&&ValidSize(w,h,uint64_t(w)*uint64_t(h)*4);
    }
    bool Assign(int w,int h,const uint8_t* pixels,size_t bytes){
        if(!ValidFrame(w,h,pixels,bytes))return false;
        if(!pixels){
            ClearGpu();std::vector<uint8_t>().swap(pixels_);width_=w;height_=h;return true;
        }
        bool visible=false;
        for(size_t i=0;i<bytes;i+=4){
            const auto a=pixels[i+3];
            if(pixels[i]>a||pixels[i+1]>a||pixels[i+2]>a)return false;
            visible|=a!=0;
        }
        if(!visible)return Assign(w,h,nullptr,0);
        if(w==width_&&h==height_&&pixels_.size()==bytes&&std::memcmp(pixels_.data(),pixels,bytes)==0)return true;
        if(w==width_&&h==height_&&pixels_.size()==bytes)std::memcpy(pixels_.data(),pixels,bytes);
        else{std::vector<uint8_t> next(pixels,pixels+bytes);pixels_.swap(next);ClearGpu();}
        width_=w;height_=h;uploadDirty_=true;return true;
    }
    int Width()const noexcept{return width_;}
    int Height()const noexcept{return height_;}
    bool Empty()const noexcept{return width_==0||height_==0;}
    bool Transparent()const noexcept{return !Empty()&&pixels_.empty();}
    size_t Bytes()const noexcept{return pixels_.size();}
    void ClearGpu()const noexcept{gpuBitmap_=nullptr;gpuContext_=nullptr;uploadDirty_=!pixels_.empty();}
    void Clear()noexcept{ClearGpu();std::vector<uint8_t>().swap(pixels_);width_=height_=0;}
    void Draw(ID2D1DeviceContext2* dc,int width,int height,float opacity=1)const{
        if(!dc||Empty()||width!=width_||height!=height_||!(opacity>=0&&opacity<=1))
            throw std::runtime_error("Original overlay bitmap no longer matches composition surface");
        if(Transparent()||opacity==0)return;
        if(gpuContext_!=dc)ClearGpu();
        if(!gpuBitmap_){
            const auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            winrt::check_hresult(dc->CreateBitmap(D2D1::SizeU(UINT(width),UINT(height)),pixels_.data(),UINT(width)*4,&properties,gpuBitmap_.put()));
            gpuContext_=dc;uploadDirty_=false;
        }else if(uploadDirty_){
            winrt::check_hresult(gpuBitmap_->CopyFromMemory(nullptr,pixels_.data(),UINT(width)*4));uploadDirty_=false;
        }
        const auto rect=D2D1::RectF(0,0,float(width),float(height));
        // Same composition buffer as the Atrium shader. No second HWND target.
        dc->DrawBitmap(gpuBitmap_.get(),&rect,opacity,D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,nullptr,nullptr);
    }
};
}
