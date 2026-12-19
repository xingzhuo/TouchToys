using System;
using Microsoft.UI.Dispatching;
namespace TouchAssistant.Native;
// No periodic work after the fade completes; held contacts never fade.
internal sealed class IdleOpacity:IDisposable
{
    private readonly DispatcherQueueTimer timer;
    private readonly Func<double> normal,idle;
    private readonly Action changed;
    private bool fading,disposed,armed;
    private long started,due,generation;
    internal double Value {get;private set;}
    internal IdleOpacity(Func<double> normal,Func<double> idle,Action changed)
    {
        this.normal=normal;this.idle=idle;this.changed=changed;Value=normal();
        timer=DispatcherQueue.GetForCurrentThread().CreateTimer();timer.IsRepeating=false;timer.Tick+=Tick;
    }
    internal void Active(bool held)
    {
        if(disposed)return;Pause();long token=generation;fading=false;double next=normal();bool redraw=Math.Abs(Value-next)>.001;Value=next;
        if(redraw)changed();if(!held&&!disposed&&token==generation)Arm(3000);
    }
    internal void Pause(){generation++;armed=false;timer.Stop();}
    private void Arm(long delay){due=Environment.TickCount64+delay;armed=true;timer.Interval=TimeSpan.FromMilliseconds(delay);timer.Start();}
    private void Tick(DispatcherQueueTimer sender,object args)
    {
        if(disposed||!armed)return;
        long now=Environment.TickCount64;
        if(now<due){timer.Interval=TimeSpan.FromMilliseconds(due-now);timer.Start();return;}
        armed=false;long token=generation;
        if(!fading){fading=true;started=now;}
        double t=Math.Clamp((Environment.TickCount64-started)/300d,0,1);double ease=t*t*(3-2*t);
        Value=normal()+(idle()-normal())*ease;changed();
        if(t<1&&!disposed&&token==generation)Arm(30);
    }
    public void Dispose(){if(disposed)return;disposed=true;Pause();timer.Tick-=Tick;}
}
