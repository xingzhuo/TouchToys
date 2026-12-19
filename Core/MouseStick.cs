using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;
internal sealed class MouseStick
{
    private static double Length(double x,double y)=>Math.Sqrt(x*x+y*y);
    public double X=270,Y=110,Size=80,DX,DY;
    public event Action? Changed;public event Action? Tap;public event Action? Saved;
    private readonly Dictionary<uint,(double X,double Y)> points=new();private bool editing,moved,centerTap;private long began;
    private double lastCX,lastCY,lastDistance;
    public bool Active=>points.Count>0;
    public bool Contains(uint id)=>points.ContainsKey(id);
    public bool Hit(double x,double y)=>Length(x-X,y-Y)<=Size/2;
    public bool Moving=>!editing&&points.Count==1&&(DX!=0||DY!=0);
    public bool Feed(uint message,uint id,double x,double y,long now){
        if(message==0x246){if(points.Count==0){if(Length(x-X,y-Y)>Size/2)return false;began=now;editing=moved=false;centerTap=Length(x-X,y-Y)<Size*.25;}points[id]=(x,y);if(points.Count>=2){editing=true;DX=DY=0;Baseline();}Changed?.Invoke();return true;}
        if(!points.ContainsKey(id))return false;points[id]=(x,y);
        if(message==0x245){if(editing&&points.Count==2){var p=points.Values.ToArray();double cx=(p[0].X+p[1].X)/2,cy=(p[0].Y+p[1].Y)/2,d=Length(p[0].X-p[1].X,p[0].Y-p[1].Y);X+=cx-lastCX;Y+=cy-lastCY;if(lastDistance>10)Size=Math.Clamp(Size*d/lastDistance,32,160);Baseline();}else if(!editing){double dx=x-X,dy=y-Y,len=Length(dx,dy);if(len>6)moved=true;double r=Size/2;DX=len<6?0:dx/Math.Max(r,len);DY=len<6?0:dy/Math.Max(r,len);}Changed?.Invoke();}
        if(message==0x247){points.Remove(id);DX=DY=0;if(points.Count==0){bool click=!editing&&!moved&&centerTap&&now-began<=600;bool save=editing;editing=false;Changed?.Invoke();if(save)Saved?.Invoke();if(click)Tap?.Invoke();}else Changed?.Invoke();}return true;
    }
    private void Baseline(){var p=points.Values.Take(2).ToArray();lastCX=(p[0].X+p[1].X)/2;lastCY=(p[0].Y+p[1].Y)/2;lastDistance=Length(p[0].X-p[1].X,p[0].Y-p[1].Y);}
    public void Reset(){points.Clear();DX=DY=0;editing=false;Changed?.Invoke();}
}
