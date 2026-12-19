using System.Drawing;
namespace TouchAssistant.Core;
internal readonly struct TouchpadLayout
{
    public readonly RectangleF LeftButton,RightButton,MiddleButton,Surface;
    public TouchpadLayout(double width,double height,string placement,double middleWidth=36,double middleHeight=64)
    {
        float w=(float)width,h=(float)height;float mw=(float)System.Math.Clamp(middleWidth,20,System.Math.Min(160,w/3)),mh=(float)System.Math.Clamp(middleHeight,24,System.Math.Min(120,h-60));
        if(placement is "Left" or "Right") {
            float x=placement=="Left"?0:w-64-mw,half=(h-30)/2;
            LeftButton=new(x,30,64,half);RightButton=new(x,30+half,64,half);
            MiddleButton=new(x+64,30,mw,h-30);
            Surface=new(placement=="Left"?64+mw:0,30,w-64-mw,h-30);
        } else {
            float y=placement=="Top"?30:h-mh;
            float middle=mw,side=(w-middle)/2;
            LeftButton=new(0,y,side,mh);MiddleButton=new(side,y,middle,mh);RightButton=new(side+middle,y,side,mh);
            Surface=new(0,placement=="Top"?30+mh:30,w,h-30-mh);
        }
    }
    public int Hit(double x,double y)=>MiddleButton.Contains((float)x,(float)y)?0x203:LeftButton.Contains((float)x,(float)y)?0x201:RightButton.Contains((float)x,(float)y)?0x202:0;
}
