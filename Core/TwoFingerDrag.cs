using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;
internal sealed class TwoFingerDrag
{
    private readonly Dictionary<uint,(int X,int Y)> points=new();private bool active;
    private (double X,double Y) Center=>(points.Values.Average(p=>p.X),points.Values.Average(p=>p.Y));
    public bool Feed(uint message,uint id,int x,int y,Action begin,Action<int,int> move,Action end)
    {
        if(message==0x246){points[id]=(x,y);if(!active&&points.Count==2){active=true;begin();}return active;}
        if(!points.ContainsKey(id))return active;
        bool consume=active;var before=Center;points[id]=(x,y);if(active&&points.Count>=2){var after=Center;move((int)Math.Round(after.X-before.X),(int)Math.Round(after.Y-before.Y));}
        if(message==0x247){points.Remove(id);if(points.Count==0&&active){active=false;end();}}return consume;
    }
    public void Reset(){points.Clear();active=false;}
}
