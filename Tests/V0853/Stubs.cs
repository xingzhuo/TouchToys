namespace TouchAssistant.Models {
 internal sealed class SettingsStore {public Settings Value=new(); public event Action? Changed; public void Notify()=>Changed?.Invoke();}
 internal sealed class Settings {public bool CloseGuardEnabled=true;}
}
namespace TouchAssistant.Native {
 internal static class DesktopVisibility {public static bool Locked=>false;public static bool CanShow(nint h)=>true;public static void ForgetWindow(nint h){} public static event Action? Changed;public static void Notify()=>Changed?.Invoke();}
}
namespace TouchAssistant.Services { internal static class Diagnostics { internal static void State(string name,string value){} internal static void Event(string name,string value){} } }
namespace Microsoft.UI.Dispatching {
 internal sealed class DispatcherQueue {
  public static DispatcherQueue GetForCurrentThread()=>new();
  public DispatcherQueueTimer CreateTimer()=>new();
  public bool TryEnqueue(Action action){action();return true;}
 }
 internal sealed class DispatcherQueueTimer {
  readonly System.Windows.Forms.Timer timer=new();
  public DispatcherQueueTimer(){timer.Tick+=(_,_)=>{if(!IsRepeating)timer.Stop();Tick?.Invoke(this,EventArgs.Empty);};}
  public TimeSpan Interval {set=>timer.Interval=(int)value.TotalMilliseconds;}
  public bool IsRepeating{get;set;}=true;
  public event Action<DispatcherQueueTimer,object>? Tick;
  public bool IsRunning=>timer.Enabled;
  public void Start()=>timer.Start(); public void Stop()=>timer.Stop();
 }
}
