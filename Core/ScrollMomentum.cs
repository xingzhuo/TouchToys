using System;
namespace TouchAssistant.Core;
internal sealed class ScrollMomentum
{
    private double lastPosition,velocity;private long lastSample,lastTick;
    public bool Running {get;private set;}
    public void Reset(double position,long now){Running=false;lastPosition=position;lastSample=lastTick=now;velocity=0;}
    public void Sample(double position,long now){long elapsed=now-lastSample;if(elapsed>0){double measured=(position-lastPosition)/elapsed;velocity=elapsed>100?measured:velocity*.35+measured*.65;lastSample=now;lastPosition=position;}}
    public void Release(long now){Running=now-lastSample<100&&Math.Abs(velocity)>.04;lastTick=now;}
    public double Step(long now){if(!Running)return 0;double dt=Math.Clamp(now-lastTick,0,50);lastTick=now;double decay=Math.Exp(-dt/240);double delta=velocity*240*(1-decay);velocity*=decay;if(Math.Abs(velocity)<.015)Running=false;return delta;}
    public void Stop(){Running=false;velocity=0;}
}
