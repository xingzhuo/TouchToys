namespace TouchAssistant.Native {
 internal static class DesktopVisibility {public static bool Locked=>false;public static bool CanShow(nint h)=>true;public static event Action? Changed;}
 internal static class InputDesktopState {public static bool CanInteract()=>true;}
}
namespace Microsoft.UI.Dispatching {
 internal sealed class DispatcherQueue {public static DispatcherQueue GetForCurrentThread()=>new();public DispatcherQueueTimer CreateTimer()=>new();}
 internal sealed class DispatcherQueueTimer {
 readonly System.Windows.Forms.Timer timer=new();public bool IsRepeating{get;set;}
 public DispatcherQueueTimer(){timer.Tick+=(_,_)=>{if(!IsRepeating)timer.Stop();Tick?.Invoke(this,EventArgs.Empty);};}
 public TimeSpan Interval {set=>timer.Interval=(int)value.TotalMilliseconds;}public event EventHandler? Tick;
 public void Start()=>timer.Start();public void Stop()=>timer.Stop();
 }
}
