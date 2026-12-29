using System;

namespace TouchAssistant.Core;

public static class GestureGeometry
{
    internal static bool IsTrackedPointer(bool tracking,uint active,uint incoming)=>tracking&&active==incoming;
    internal static bool TopContactStartsInside(int x,int y,int left,int top,int right,int bottom)
        => x>=left&&x<right&&y>=top&&y<bottom;
    internal static int RawTopDiagnosticBand(int offset,int height)
        => offset<0||offset>=height?4:offset<16?0:offset<64?1:offset<Math.Max(64,height/4)?2:3;
    internal static bool TopSwipeNear(int x,int y,int left,int top,int right,int bottom)
        => x>=left&&x<right&&y>=top&&y<bottom+10;
    internal static bool TopSwipeContinuesDown(long elapsed,int startX,int startY,int x,int y,int left,int right,int bottom)
        => elapsed is >=0 and <=300&&y-startY>=10&&y-startY>Math.Abs(x-startX)&&y>=bottom+10&&y<bottom+100&&x>=left&&x<right;
    internal static bool IsCompatibilityRelayTopDown(bool compatibility,bool relayEdgesDisabled,int active,int frameSize,uint flags,int offset,int height)
        => compatibility&&relayEdgesDisabled&&active==1&&frameSize==1&&offset>=0&&offset<height&&
           (flags&0x1e004)==0x16004;
    internal static bool HardwareTopTouchDown(int device,int origin,uint flags)
        // IMDT_TOUCH, IMO_HARDWARE; in contact + primary + confidence, never canceled.
        => device==4&&origin==1&&(flags&0xe004)==0x6004;
    internal static bool DuplicateTopContact(long elapsed,bool firstRaw,bool secondRaw)
        => firstRaw!=secondRaw&&elapsed is >= -150 and <=150;
    public static double EdgeResistance(double distance)=>distance*.25/(1+Math.Abs(distance)/240);
    public static int DialIndex(double angle,int count)=>count<=0?0:Math.Min(count-1,(int)(((angle+90)%360+360)%360/360*count));

    public static bool CancelWheel(double radius,bool enabled,double multiplier=2) => enabled && radius > 110 * multiplier;
    // Restore the centered indicator's usable touch halo. The saved thickness is
    // additional vertical room, not a taskbar-wide strip detached from the indicator.
    internal static (int X,int Y,int Width,int Height) CompatibilityBottomTarget(int left,int top,int width,int height,int barTop,int barWidth,int barHeight,double scale,double dip=GestureSettingsDefaults.CompatibilityBottomDefaultDip)
    {
        if(width<1||height<1)throw new ArgumentOutOfRangeException(nameof(width));
        int hitWidth=Math.Clamp(barWidth+(int)Math.Round(24*scale),1,width);
        int hitHeight=Math.Clamp(Math.Max(barHeight,(int)Math.Round((32+dip)*scale)),1,height);
        return (left+(width-hitWidth)/2,BottomInputTop(barTop,barHeight,hitHeight,top,top+height),hitWidth,hitHeight);
    }
    internal static bool BottomIndicatorOwnsUp(bool edgeBound,bool indicatorUp,bool nearVisibleBar)
        => indicatorUp&&(!edgeBound||nearVisibleBar);
    // Only supported regions animate, each twice with a silent reset
    // between pulses; no hit-test window is ever moved by these pulses.
    internal static bool ShowStartupTopHint(bool production,bool ordinaryStart,bool settingsOrProtocol)=>production&&ordinaryStart&&!settingsOrProtocol;
    internal static int EdgeHintMask(bool topLeft,bool topRight,bool bottom)
        => (topLeft?1<<4:0)|(topRight?1<<1:0)|(bottom?1<<2:0);
    internal static (double Motion,double Opacity,bool Complete) EdgeHintPulse(double elapsed)
    {
        double enter=PanelSlideMotion.Duration(false),exit=PanelSlideMotion.Duration(true);
        double cycle=enter+exit+70;
        if(elapsed>=2*cycle)return (1,0,true);
        double time=Math.Max(0,elapsed)%cycle;
        return (Math.Min(time/enter,1),1-PanelSlideMotion.Ease((time-enter)/exit,true),false);
    }
    internal static (int X,int Y) EdgeHintInward(int edge,int distance,double progress){
        int step=(int)Math.Round(distance*PanelSlideMotion.Ease(progress,false));
        return edge switch{1 or 4=>(0,step),2=>(0,-step),_=>(0,0)};
    }
    public static int BottomInputTop(int barTop,int barHeight,int inputHeight,int top,int bottom) => Math.Clamp(barTop + barHeight / 2 - inputHeight / 2, top, Math.Max(top,bottom-inputHeight));
    internal static (int Y,int Height) OverviewTopCoverage(int monitorTop,int monitorHeight,int clientTop,int clientHeight)
    {
        if(monitorHeight<=0||clientHeight<=0)return (0,0);
        int topMissing=clientTop-monitorTop,bottomMissing=monitorHeight-clientHeight-topMissing;
        // Correct a small non-client remnant only; do not hide a stale monitor or DPI.
        return topMissing is >=1 and <=4&&bottomMissing is >=-4 and <=4
            ?(-topMissing,topMissing+bottomMissing):(0,0);
    }
    public static bool StartMenuPull(double distance,double screenHeight) => distance >= screenHeight * .65;
    public static (double Width,double Height) CardSize(double aspect,double maxWidth,double maxHeight) { if(!double.IsFinite(aspect)||aspect<=0)aspect=16d/9; double w=Math.Min(maxWidth,maxHeight*aspect);return(w,w/aspect); }
    public static double EdgeDistance(int edge,double dx,double dy)=>edge switch{0=>dx,3=>-dx,2=>-dy,_=>dy};
    public static int BarTop(int screenTop, int bottomAnchor, int height) => Math.Max(screenTop, bottomAnchor - 30 - height);
    public static double Reveal(double distance, double extent) => Math.Clamp(distance / Math.Max(1, extent), 0, 1);
    public static bool CommitReveal(double progress, double velocity) => velocity > .55 || (velocity > -.55 && progress >= .35);
    // Preserve location within the usable ball travel area, not obsolete physical pixels.
    public static (int X, int Y) Remap(int x, int y, int oldLeft, int oldTop, int oldWidth, int oldHeight, double oldScale,
        int left, int top, int width, int height, double scale)
    {
        static int Map(int value, int origin, int length, double dpi, int nextOrigin, int nextLength, double nextDpi)
        {
            int margin = Math.Min((int)Math.Ceiling(110 * dpi), length / 2), nextMargin = Math.Min((int)Math.Ceiling(110 * nextDpi), nextLength / 2);
            double fraction = length > margin * 2 ? Math.Clamp((value - origin - margin) / (double)(length - margin * 2), 0, 1) : .5;
            return nextOrigin + nextMargin + (int)Math.Round(fraction * (nextLength - nextMargin * 2));
        }
        return (Map(x, oldLeft, oldWidth, oldScale, left, width, scale), Map(y, oldTop, oldHeight, oldScale, top, height, scale));
    }
    public static int Direction(double x, double y) => (int)Math.Floor((Math.Atan2(x, -y) * 180 / Math.PI + 382.5) / 45) % 8;
    public static (int X,int Y) CenteredOverlay(int x,int y,int width,int height,int left,int top,int screenWidth,int screenHeight)
        =>(Math.Clamp(x-width/2,left,Math.Max(left,left+screenWidth-width)),Math.Clamp(y-height/2,top,Math.Max(top,top+screenHeight-height)));
    public static int NearestEdge(int x,int y,int left,int top,int width,int height)
    {
        double nx=Math.Clamp((x-left)/(double)Math.Max(1,width),0,1),ny=Math.Clamp((y-top)/(double)Math.Max(1,height),0,1);
        double horizontal=Math.Min(nx,1-nx),vertical=Math.Min(ny,1-ny);
        return vertical<horizontal?(ny<.5?(nx<.5?4:1):2):(nx<.5?0:3);
    }
    public static bool StageDismiss(int axis,bool vertical,double dx,double dy,double outward) => axis==(vertical?2:1) && outward>=72 && outward>1.5*Math.Abs(vertical?dx:dy);
    public static int SpringStep(int value, int target)
    {
        int delta = target - value;
        return value + (Math.Abs(delta) <= 3 ? delta : (int)(delta * .28));
    }
    public static double Ease(double value, double target, double rate, double epsilon) => Math.Abs(target - value) <= epsilon ? target : value + (target - value) * rate;
    public static (int X, int Y) Constrain(int x, int y, int left, int top, int width, int height, double scale, double radius = 110)
    {
        int pad = (int)Math.Ceiling(radius * scale);
        return (Math.Clamp(x, left + Math.Min(pad, width / 2), left + width - Math.Min(pad, width / 2)),
                Math.Clamp(y, top + Math.Min(pad, height / 2), top + height - Math.Min(pad, height / 2)));
    }
}

internal sealed class RawTopCalibration
{
    private (int X,int Y,long At)? raw,pointer,reference;
    private int orientation;
    internal bool Confirmed {get;private set;}
    internal int Orientation=>Confirmed?orientation:0;
    internal void Reset(){raw=pointer=reference=null;orientation=0;Confirmed=false;}
    internal bool Observe(bool isRaw,int x,int y,long now,int width,int height){
        if(Confirmed||width<320||height<200||x<0||x>=width||y<0||y>=height)return false;
        if(isRaw)raw=(x,y,now);else pointer=(x,y,now);
        if(raw is not {} r||pointer is not {} p||Math.Abs(r.At-p.At)>100)return false;
        raw=pointer=null;
        int candidate=-1;
        for(int i=0;i<4;i++){
            var q=Map(r.X,r.Y,width,height,i);
            if(Math.Abs(q.X-p.X)>32||Math.Abs(q.Y-p.Y)>24)continue;
            if(candidate>=0)return false;
            candidate=i;
        }
        if(candidate<0)return false;
        if(reference is {} prior&&now-prior.At is >=200 and <=45000&&Math.Abs(p.X-prior.X)>=width/8&&orientation==candidate){
            Confirmed=true;return true;
        }
        if(reference==null||now-reference.Value.At>45000||orientation!=candidate){
            orientation=candidate;reference=(p.X,p.Y,now);
        }
        return false;
    }
    internal static (int X,int Y) Map(int x,int y,int width,int height,int rotation){
        if(rotation==0||width<=1||height<=1||x<0||x>=width||y<0||y>=height)return (x,y);
        var xx=(int)(((long)x*(height-1)+(width-1)/2)/(width-1));
        var yy=(int)(((long)y*(width-1)+(height-1)/2)/(height-1));
        return rotation switch {1=>(width-1-yy,xx),2=>(width-1-x,height-1-y),3=>(yy,height-1-xx),_=>(x,y)};
    }
}