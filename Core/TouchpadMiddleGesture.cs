using System;
namespace TouchAssistant.Core;

// This region owns a single pointer; other fingers may still drag on the pad.
internal sealed class TouchpadMiddleGesture
{
    private readonly Func<string,bool> bound;
    private readonly Action<string,double> emit;
    private readonly Func<double> holdMilliseconds;
    private double startX,startY,lastY,maxTravel;
    private long began,deadline;
    private int taps;
    private bool active,scrolled,held;
    public bool NeedsTick=>active||taps>0;
    public TouchpadMiddleGesture(Func<string,bool> bound,Action<string,double> emit,Func<double> holdMilliseconds){this.bound=bound;this.emit=emit;this.holdMilliseconds=holdMilliseconds;}
    public void Down(double x,double y,long now){Tick(now);active=true;scrolled=held=false;maxTravel=0;startX=x;startY=lastY=y;began=now;}
    public void Move(double x,double y){if(!active)return;maxTravel=Math.Max(maxTravel,Math.Sqrt((x-startX)*(x-startX)+(y-startY)*(y-startY)));double delta=y-lastY;lastY=y;if(held)return;if(Math.Abs(y-startY)>6)scrolled=true;if(scrolled){taps=0;if(delta!=0)emit(delta<0?"Up":"Down",Math.Abs(delta));}}
    public void Up(double x,double y,long now){if(!active)return;Move(x,y);Tick(now);active=false;if(scrolled||held||maxTravel>6)return;taps++;deadline=now+350;int maximum=bound("TripleTap")?3:bound("DoubleTap")?2:1;if(taps>=maximum)Flush();}
    public void Tick(long now){if(active&&!scrolled&&!held&&maxTravel<=6&&now-began>=holdMilliseconds()&&bound("Hold")){held=true;taps=0;emit("Hold",0);}if(!active&&taps>0&&now>=deadline)Flush();}
    private void Flush(){int count=taps;taps=0;if(count>0)emit(count>=3?"TripleTap":count==2?"DoubleTap":"Tap",0);}
    public void Reset(){active=scrolled=held=false;taps=0;maxTravel=0;}
}
