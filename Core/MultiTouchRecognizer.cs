using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;

// Screen-space recognition only. The host forwards the physical frame before feeding us.
internal sealed class MultiTouchRecognizer
{
    private sealed class Finger { public double X,Y,LastX,LastY,MaxDistance; public bool Active=true; }
    private readonly Dictionary<uint,Finger> fingers=new();
    private long started;
    private bool invalid,releasing;
    private int peak;
    public readonly record struct Match(int Fingers,string Gesture,double X,double Y);
    public readonly record struct Drag(int Fingers,string Gesture,double X,double Y,double Distance);
    public Drag? CurrentDrag(double strictness=60)
    {
        if(invalid||releasing||peak<2||fingers.Count!=peak)return null;
        double dx=fingers.Values.Average(f=>f.LastX-f.X),dy=fingers.Values.Average(f=>f.LastY-f.Y);
        bool horizontal=Math.Abs(dx)>Math.Abs(dy);double major=horizontal?dx:dy;
        if(Math.Abs(major)<12||Math.Abs(major)<(1.15+.7*Math.Clamp((strictness-30)/60,0,1))*Math.Abs(horizontal?dy:dx))return null;
        return new(peak,horizontal?(dx>0?"Right":"Left"):(dy>0?"Down":"Up"),fingers.Values.Average(f=>f.X),fingers.Values.Average(f=>f.Y),Math.Abs(major));
    }
    public Match? Held(long now,double duration,double strictness)
    {
        if(invalid||releasing||peak==0||now-started<duration)return null;
        double tolerance=24-20*Math.Clamp((strictness-30)/60,0,1);
        if(fingers.Values.Any(f=>f.MaxDistance>tolerance))return null;
        return new(peak,"Hold",fingers.Values.Average(f=>f.LastX),fingers.Values.Average(f=>f.LastY));
    }
    public bool Invalid=>invalid;
    public double DragDistance(string direction)=>fingers.Count==0?0:Math.Max(0,fingers.Values.Average(f=>direction switch{"Up"=>f.Y-f.LastY,"Down"=>f.LastY-f.Y,"Left"=>f.X-f.LastX,_=>f.LastX-f.X}));
    private static double Distance(double x,double y)=>Math.Sqrt(x*x+y*y);
    public void Reset(){fingers.Clear();invalid=releasing=false;peak=0;}
    public Match? Feed(uint id,double x,double y,bool down,bool up,bool cancelled,long now,double maxSpacing,double holdMilliseconds,double strictness=60)
    {
        double accuracy=Math.Clamp((strictness-30)/60,0,1);
        if(down){
            if(fingers.Count==0)started=now;
            if(releasing||now-started>220||fingers.ContainsKey(id)||fingers.Count>=GestureSettingsDefaults.MaxTouchContacts)invalid=true;
            if(!fingers.ContainsKey(id))fingers[id]=new(){X=x,Y=y,LastX=x,LastY=y};
            peak=Math.Max(peak,fingers.Values.Count(f=>f.Active));
            foreach(var f in fingers.Values)if(Distance(x-f.X,y-f.Y)>maxSpacing)invalid=true;
        }
        if(cancelled)invalid=true;
        if(fingers.TryGetValue(id,out var finger)){
            finger.LastX=x;finger.LastY=y;finger.MaxDistance=Math.Max(finger.MaxDistance,Distance(x-finger.X,y-finger.Y));
            if(up||cancelled){finger.Active=false;releasing=true;}
        }
        if(fingers.Count==0||fingers.Values.Any(f=>f.Active))return null;
        Match? result=null;
        if(!invalid&&peak==fingers.Count&&peak is >=1 and <=GestureSettingsDefaults.MaxTouchContacts){
            double elapsed=now-started,dx=fingers.Values.Average(f=>f.LastX-f.X),dy=fingers.Values.Average(f=>f.LastY-f.Y);
            string? gesture=null;
            if(fingers.Values.All(f=>f.MaxDistance<=24-20*accuracy))gesture=elapsed>=holdMilliseconds&&elapsed<=10000?"Hold":elapsed<=500?"Tap":null;
            else if(elapsed<=1800&&Math.Max(Math.Abs(dx),Math.Abs(dy))>=48+32*accuracy&&Math.Max(Math.Abs(dx),Math.Abs(dy))>=(1.15+.7*accuracy)*Math.Min(Math.Abs(dx),Math.Abs(dy))){
                bool horizontal=Math.Abs(dx)>Math.Abs(dy);double major=horizontal?dx:dy;
                if(fingers.Values.All(f=>{double primary=horizontal?f.LastX-f.X:f.LastY-f.Y,secondary=horizontal?f.LastY-f.Y:f.LastX-f.X;return primary*Math.Sign(major)>=36+24*accuracy&&Math.Abs(primary)>=(1.05+.5*accuracy)*Math.Abs(secondary);}))gesture=horizontal?(dx>0?"Right":"Left"):(dy>0?"Down":"Up");
            }
            if(peak==1&&gesture!="Hold")gesture=null;
            if(gesture!=null)result=new(peak,gesture,fingers.Values.Average(f=>f.LastX),fingers.Values.Average(f=>f.LastY));
        }
        Reset();return result;
    }
}
