using System;
namespace TouchAssistant.Core;
internal static class EdgeTolerance
{
    internal static double VerticalPixels(bool expanded,double scale,int width,int height)
        // UIAccess top expansion: 40 DIP is easier to hit
        // on the top edge. The bottom route always stays at 8 DIP.
        =>expanded?40*(double.IsFinite(scale)&&scale>0?scale:1):8*(double.IsFinite(scale)&&scale>0?scale:1);

    internal static double BottomPixels(double scale,int width,int height)=>VerticalPixels(false,scale,width,height);
    // Logical size follows each monitor's scaling; cap against its short side.
    internal static double Pixels(double scale,int width,int height)
        =>Math.Max(1,Math.Min(16*(double.IsFinite(scale)&&scale>0?scale:1),Math.Max(1,Math.Min(width,height))*.04));
}
