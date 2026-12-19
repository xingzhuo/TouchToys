using System;

namespace TouchAssistant.Core;

// Gesture interpretation only. Producers are responsible for authenticating hardware,
// device ownership, and passing input from the original contact.
internal sealed class TopPanelPull
{
    private bool dragging, rejected;
    private readonly bool canTap;
    private double maxDistance,commitDistance=12;
    private readonly double scale;
    private readonly int originX, originY;
    internal TopPanelPull(int x,int y,double scale,bool canTap)
    {
        originX=x;originY=y;this.scale=scale>0&&double.IsFinite(scale)?scale:1;this.canTap=canTap;
    }
    internal readonly record struct Sample(bool Began,bool Tracking,double Distance);
    internal readonly record struct Finish(bool Tap,bool Tracking,bool Commit,double Distance);
    internal double Distance {get;private set;}
    internal bool Dragging=>dragging;
    internal bool CanTap=>canTap;
    internal Sample Move(int x,int y,bool qualified=false)
    {
        if(rejected)return default;
        double dx=Math.Abs(x-originX)/scale,dy=(y-originY)/scale;
        Distance=Math.Max(0,dy);
        maxDistance=Math.Max(maxDistance,Math.Max(dx,Math.Abs(dy)));
        bool began=false;
        if(!dragging)
        {
            if(qualified&&dy>0){dragging=began=true;commitDistance=Math.Min(12,dy);}
            else if(dy>=6&&dy>dx*1.1){dragging=began=true;}
            else if(dy<=-10||dx>=14&&dx>dy*1.5){rejected=true;}
        }
        return new(began,dragging,Distance);
    }
    internal Finish End(bool cancel)
    {
        if(cancel||rejected)return new(false,dragging,false,Distance);
        // A stationary tap retains touch-to-open. A real drag commits only on release
        // and reverse drags below the short-gesture threshold cancel.
        return new(canTap&&!dragging&&maxDistance<9,dragging,dragging&&Distance>=commitDistance,Distance);
    }
    internal static double Progress(double distance,double dpi,double travel)
        => Math.Clamp(Math.Max(0,distance)*dpi/Math.Max(1,travel),0,1);
    internal static double SettleDuration(bool closing,double remaining)
        => (closing?160:235)+(closing?125:160)*Math.Clamp(remaining,0,1);
    internal static double SettleEase(double progress)
    {
        double t=Math.Clamp(progress,0,1);
        return t*t*(3-2*t);
    }
}