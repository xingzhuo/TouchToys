using System;
using Microsoft.UI.Dispatching;
using TouchAssistant.Core;
namespace TouchAssistant.Native;

// Wrap the existing WinUI timer, not another timer or dispatcher work item.
internal sealed class OverlayTimer:IDisposable
{
    private readonly DispatcherQueue queue;
    private DispatcherQueueTimer? timer;
    private OverlayTimerGate gate;
    internal OverlayTimer(DispatcherQueue queue){this.queue=queue;}
    internal bool IsRepeating{get;set;}=true;
    internal TimeSpan Interval{get;set;}=TimeSpan.FromMilliseconds(1);
    internal bool IsRunning=>gate.Running;
#if DEBUG
    internal bool NativeTimerCreated=>timer!=null;
#endif
    internal long Generation=>gate.Generation;
    internal event Action<OverlayTimer,object>? Tick;
    internal void Start(){
        long delay=Math.Max(1,(long)Math.Ceiling(Interval.TotalMilliseconds));
        if(gate.Closed||(gate.Running&&IsRepeating))return;
        // A never-started feature needs no native dispatcher timer.
        if(timer==null){timer=queue.CreateTimer();timer.Tick+=OnTick;}
        if(!gate.Start(Environment.TickCount64,delay,IsRepeating))return;
        timer.Stop();timer.IsRepeating=IsRepeating;timer.Interval=TimeSpan.FromMilliseconds(delay);timer.Start();
    }
    internal void Stop(){if(gate.Closed)return;gate.Stop();timer?.Stop();}
    private void OnTick(DispatcherQueueTimer sender,object args){
        if(!gate.Enter(Environment.TickCount64,IsRepeating,out long remaining)){
            if(remaining>0&&!IsRepeating){sender.Stop();sender.Interval=TimeSpan.FromMilliseconds(remaining);sender.Start();}
            return;
        }
        Tick?.Invoke(this,args);
    }
    public void Dispose(){if(gate.Closed)return;gate.Close();if(timer!=null){timer.Stop();timer.Tick-=OnTick;timer=null;}Tick=null;}
}
