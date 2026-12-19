using System;
using System.Collections.Generic;
using System.Linq;
namespace TouchAssistant.Core;
internal static class ControlLayoutGeometry
{
    internal readonly record struct Rect(double X,double Y,double W,double H) {
        public double Right=>X+W;public double Bottom=>Y+H;
        public bool Intersects(Rect b)=>X<b.Right&&Right>b.X&&Y<b.Bottom&&Bottom>b.Y;
    }
    internal static (double X,double Y) Snap(Rect moving,Rect work,IEnumerable<Rect> others,double tolerance)
    {
        double dx=0,dy=0,bx=tolerance+1,by=tolerance+1;
        void X(double value){if(Math.Abs(value)<bx){bx=Math.Abs(value);dx=value;}}
        void Y(double value){if(Math.Abs(value)<by){by=Math.Abs(value);dy=value;}}
        X(work.X-moving.X);X(work.Right-moving.Right);Y(work.Y-moving.Y);Y(work.Bottom-moving.Bottom);
        foreach(var r in others){
            foreach(double a in new[]{moving.X,moving.X+moving.W/2,moving.Right})
            foreach(double b in new[]{r.X,r.X+r.W/2,r.Right})X(b-a);
            foreach(double a in new[]{moving.Y,moving.Y+moving.H/2,moving.Bottom})
            foreach(double b in new[]{r.Y,r.Y+r.H/2,r.Bottom})Y(b-a);
        }
        return(Math.Clamp(moving.X+(bx<=tolerance?dx:0),work.X,Math.Max(work.X,work.Right-moving.W)),Math.Clamp(moving.Y+(by<=tolerance?dy:0),work.Y,Math.Max(work.Y,work.Bottom-moving.H)));
    }
    internal static (double X,double Y)? Beside(Rect source,Rect work,IReadOnlyList<Rect> occupied,double gap)
    {
        bool Free(double x,double y){var c=new Rect(x,y,source.W,source.H);return x>=work.X&&y>=work.Y&&c.Right<=work.Right&&c.Bottom<=work.Bottom&&!occupied.Any(r=>c.Intersects(r));}
        foreach(var p in new[]{(source.Right+gap,source.Y),(source.X,source.Bottom+gap),(source.X-source.W-gap,source.Y),(source.X,source.Y-source.H-gap)})if(Free(p.Item1,p.Item2))return p;
        var xs=occupied.SelectMany(r=>new[]{r.Right+gap,r.X-source.W-gap}).Append(work.X).Append(work.Right-source.W).Append(source.X).Distinct();
        var ys=occupied.SelectMany(r=>new[]{r.Bottom+gap,r.Y-source.H-gap}).Append(work.Y).Append(work.Bottom-source.H).Append(source.Y).Distinct().ToArray();
        foreach(var p in xs.SelectMany(x=>ys.Select(y=>(X:x,Y:y))).OrderBy(p=>Math.Pow(p.X-source.X,2)+Math.Pow(p.Y-source.Y,2)))if(Free(p.X,p.Y))return p;
        return null;
    }
    // Four rectangular arms; center and outside corners release the held key.
    internal static int DPadDirection(double x,double y,double size)
    {
        if(x<0||y<0||x>=size||y>=size)return -1;
        int col=(int)(x*3/size),row=(int)(y*3/size);
        return (col,row) switch{(1,0)=>0,(2,1)=>2,(1,2)=>4,(0,1)=>6,_=>-1};
    }
}
