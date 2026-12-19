using System;
using Microsoft.UI.Dispatching;
using TouchAssistant.Core;
namespace TouchAssistant.Native;
internal sealed class SummonAnimation : IDisposable
{
    private readonly OverlayTimer timer;private readonly Action draw;private long started;
    private double duration=900;private bool reverse,disposed;
    internal event Action? Finished;
    public double Progress {get;private set;}=1;
    private readonly bool compact;
    public SummonAnimation(Action render,bool compact=false){this.compact=compact;draw=render;timer=new(DispatcherQueue.GetForCurrentThread());timer.Interval=TimeSpan.FromMilliseconds(16);timer.Tick+=(_,_)=>Tick();}
    public void Start()=>Begin(false,compact?300d:900d);
    public void StartReverse(double seconds=0)=>Begin(true,seconds>0?seconds:(compact?220d:450d));
    private void Begin(bool backwards,double milliseconds){
        if(disposed)return;timer.Stop();reverse=backwards;duration=milliseconds;started=Environment.TickCount64;Progress=reverse?1:0;timer.Start();draw();
    }
    internal void Stop(){timer.Stop();}
    private void Tick()
    {
        if(disposed||!timer.IsRunning)return;
        long generation=timer.Generation;bool backwards=reverse;
        double elapsed=(Environment.TickCount64-started)/duration;
        Progress=backwards?Math.Max(0,1-elapsed):Math.Min(1,elapsed);
        bool done=backwards?Progress<=0:Progress>=1;
        draw();
        if(disposed||generation!=timer.Generation)return;
        if(done){timer.Stop();if(backwards)Finished?.Invoke();}
    }
    public (double Inner,double Outer) Sample(double ratio)=>compact?SummonCurve.CompactAt(Progress,ratio):SummonCurve.At(Progress,ratio);
    public void Dispose(){if(disposed)return;disposed=true;timer.Dispose();Finished=null;}
}
