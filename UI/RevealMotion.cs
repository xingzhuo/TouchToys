using System;
using Microsoft.UI.Dispatching;
using TouchAssistant.Native;
namespace TouchAssistant.UI;
internal sealed class RevealMotion : IDisposable
{
    private readonly OverlayTimer timer;
    private readonly Action<double> apply;
    private readonly Action hidden;
    private double from, target;
    private long started;
    private readonly Func<bool>? useSlide;
    private bool sliding, gentle, disposed;
    public double Progress { get; private set; }
    public RevealMotion(DispatcherQueue queue, Action<double> apply, Action hidden,Func<bool>? useSlide=null)
    {
        this.useSlide=useSlide;this.apply = apply; this.hidden = hidden; timer = new OverlayTimer(queue); timer.Interval = TimeSpan.FromMilliseconds(16);
        timer.Tick += (_, _) => { long generation=timer.Generation; double t = Math.Clamp((Environment.TickCount64 - started) / (gentle?Core.TopPanelPull.SettleDuration(target<from,Math.Abs(target-from)):sliding?Core.PanelSlideMotion.Duration(target<from):180d), 0, 1); Progress = from + (target - from) * (gentle?Core.TopPanelPull.SettleEase(t):sliding?Core.PanelSlideMotion.Ease(t,target<from):(1 - Math.Pow(1 - t, 3))); apply(Progress); if (!disposed && generation==timer.Generation && t == 1) { timer.Stop(); if (target == 0) hidden(); } };
    }
    public void Set(double progress) { if(disposed)return; timer.Stop(); Progress = Math.Clamp(progress, 0, 1); apply(Progress); }
    public void To(double value,bool gentleMotion=false) { if(disposed)return; timer.Stop(); from = Progress; target = value;gentle=gentleMotion;sliding=useSlide?.Invoke()==true; started = Environment.TickCount64; timer.Start(); }
    public void Stop() => timer.Stop();
    public void Dispose(){if(disposed)return;disposed=true;timer.Dispose();}
}
