using System;

namespace TouchAssistant.Native;

// Physical pixels, with the original one-DIP inset and twelve-DIP corner.
internal readonly record struct PadGlassGeometry(float Inset,float Right,float Bottom,float Radius,int RegionInset,int RegionDiameter){
    internal static bool TryCreate(int x,int y,int width,int height,double scale,
        int monitorLeft,int monitorTop,int monitorRight,int monitorBottom,out PadGlassGeometry geometry){
        geometry=default;
        if(!double.IsFinite(scale)||scale<.5||scale>8||width<4||height<4||width>2048||height>2048||
            monitorLeft>=monitorRight||monitorTop>=monitorBottom||x<monitorLeft||y<monitorTop||
            (long)x+width>monitorRight||(long)y+height>monitorBottom)return false;
        float inset=(float)scale,right=width-inset,bottom=height-inset;
        int regionInset=Math.Max(1,(int)Math.Floor(scale)),maxDiameter=Math.Min(width,height)-2*regionInset;
        if(right<=inset||bottom<=inset||maxDiameter<=0)return false;
        float radius=Math.Min((float)(12*scale),Math.Min(right-inset,bottom-inset)*.5f);
        geometry=new(inset,right,bottom,radius,regionInset,Math.Clamp((int)Math.Round(24*scale),1,maxDiameter));
        return true;
    }
}
