using System;
namespace TouchAssistant.Core;

// Require several deliberate reversals. Small jitter and a slow return do not count.
internal sealed class ShakeDetector
{
    private double anchorX,anchorY,lastX,lastY;
    private int axis=-1,direction,reversals;
    private long started,lastTurn;
    public void Reset(double x,double y,long now){anchorX=lastX=x;anchorY=lastY=y;axis=-1;direction=reversals=0;started=lastTurn=now;}
    public bool Add(double x,double y,long now)
    {
        if(now-started>1000||now-lastTurn>450){Reset(x,y,now);return false;}
        double dx=x-anchorX,dy=y-anchorY;
        if(axis<0){if(Math.Max(Math.Abs(dx),Math.Abs(dy))<24)return false;axis=Math.Abs(dx)>Math.Abs(dy)?0:1;direction=Math.Sign(axis==0?dx:dy);lastX=x;lastY=y;lastTurn=now;return false;}
        double delta=axis==0?x-lastX:y-lastY;
        if(Math.Sign(delta)==direction){lastX=x;lastY=y;return false;}
        if(Math.Abs(delta)<24)return false;
        direction=-direction;lastX=x;lastY=y;lastTurn=now;reversals++;
        if(reversals<3)return false;Reset(x,y,now);return true;
    }
}
