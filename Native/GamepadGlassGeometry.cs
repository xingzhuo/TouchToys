using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

// Foreground depends on the immutable per-lease visual option and these dynamic fields.
// Position and overall opacity are applied by composition, not rasterization.
internal readonly record struct GamepadGlassForegroundKey(int Width,int Height,double WidthDip,double HeightDip,double Scale,bool Pressed,int Direction,double Dx,double Dy);

// Matches OriginalGamepadShape without changing the existing six-float ABI.
[StructLayout(LayoutKind.Sequential)]
internal readonly struct GamepadGlassGeometry {
    internal enum BodyKind:uint { Rounded=1,Ellipse=2,DPad=3 }
    internal readonly float Left,Top,Right,Bottom,Radius,Opacity;
    internal readonly BodyKind Kind;
    internal readonly float Inset;
    private GamepadGlassGeometry(float inset,float right,float bottom,float radius,float opacity,BodyKind kind){
        Left=Top=Inset=inset;Right=right;Bottom=bottom;Radius=radius;Opacity=opacity;Kind=kind;
    }
    internal static bool Eligible(int controls,bool selector)=>controls>0&&controls<=8-(selector?1:0);
    internal static bool TryCreate(double widthDip,double heightDip,double scale,int width,int height,double cornerRadius,
        double opacity,BodyKind kind,out GamepadGlassGeometry geometry){
        geometry=default;
        if(!double.IsFinite(widthDip)||!double.IsFinite(heightDip)||!double.IsFinite(scale)||!double.IsFinite(cornerRadius)||
            !double.IsFinite(opacity)||widthDip<20||widthDip>600||heightDip<20||heightDip>600||scale<.5||scale>8||
            cornerRadius<0||opacity<0||opacity>1||width<1||height<1||width>2048||height>2048||
            kind is not (BodyKind.Rounded or BodyKind.Ellipse or BodyKind.DPad))return false;
        // Original GDI+ path uses two DIP insets and float transforms.
        float w=(float)widthDip,h=(float)heightDip,s=(float)scale,inset=2*s;
        float right=(w-2)*s,bottom=(h-2)*s;
        if(right<=inset||bottom<=inset||right>width||bottom>height)return false;
        float r=(float)Math.Min(cornerRadius,Math.Min(w,h)/2-2);
        if(kind==BodyKind.Ellipse||kind==BodyKind.Rounded&&r<1)r=0;
        // The original D-pad uses width for both sets of arm coordinates;
        // require square geometry instead of silently changing rectangular input.
        if(kind==BodyKind.DPad&&(w!=h||w/6>=w/2-2))return false;
        geometry=new(inset,right,bottom,Math.Min(r*s,Math.Min(right-inset,bottom-inset)/2),(float)opacity,kind);
        return true;
    }
}
