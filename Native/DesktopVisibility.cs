using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal static class DesktopVisibility
{
    private static DispatcherQueue? queue;
    private static nint hook,desktopHook;private static IDisposable? foregroundSubscription;private static bool sessionLocked;
    private static OverlayTimer? desktopPoll;private static bool desktopPollPersistent;
    private static bool started;
    internal static bool Monitoring=>started&&!stopped;
    private static long visibilityGeneration;
    private static readonly Win32.WinEventProc desktopChanged=(source,_,_,_,_,_,_)=>{if(!stopped&&source==desktopHook&&desktopHook!=0)queue?.TryEnqueue(DesktopSwitchCheck);};
    private static readonly Win32.WinEventProc shown=Shown;
    private static readonly HashSet<nint> hidden=new();
    private static volatile bool locked,stopped;
    private static bool releaseFault;
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    internal static bool DebugSkipSystemEvents;
    private static void Sample(string stage)=>DebugMemorySample?.Invoke("desktop visibility: "+stage);
#else
    private const bool DebugSkipSystemEvents=false;
#endif
    private static void EnsureDesktopPoll(bool persistent=false){
        if(persistent)desktopPollPersistent=true;
        if(stopped||queue==null)return;
        if(desktopPoll==null){
            desktopPoll=new OverlayTimer(queue);
            desktopPoll.Interval=TimeSpan.FromMilliseconds(150);
            desktopPoll.Tick+=(_,_)=>PollDesktop();
        }
        if(!desktopPoll.IsRunning)desktopPoll.Start();
    }
    private static void StopTemporaryDesktopPoll(){
        if(desktopPollPersistent||desktopPoll==null)return;
        desktopPoll.Dispose();desktopPoll=null;
    }
    private static void PollDesktop(){
        if(stopped)return;
        CheckDesktop();
        if(desktopHook!=0&&!desktopPollPersistent&&!locked&&!sessionLocked)StopTemporaryDesktopPoll();
    }
    private static void DesktopSwitchCheck(){
        if(stopped)return;
        CheckDesktop();
        if(locked&&desktopHook!=0&&!sessionLocked)EnsureDesktopPoll();
        else if(!locked)StopTemporaryDesktopPoll();
    }
    private static void Release(ref nint value){if(value==0)return;if(Win32.UnhookWinEvent(value))value=0;else releaseFault=true;}
    public static bool Locked=>locked;
    public static nint AllowedWindow {get;set;}
    public static event Action? Changed;
    private delegate bool EnumProc(nint h,nint p);
    [DllImport("user32")]private static extern bool EnumWindows(EnumProc callback,nint parameter);
    [DllImport("user32")]private static extern bool IsWindowVisible(nint h);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    [DllImport("user32")]private static extern bool IsWindow(nint h);
    public static bool CanShow(nint h)=>!Locked&&InputDesktopState.CanInteract();
    // A transient window may expire while the secure desktop is active. It must
    // no longer participate in the later restoration of persistent controls.
    internal static async Task<bool> DebugTestLateWindowRestoreAsync(){
        if(stopped||locked||queue==null)throw new InvalidOperationException("DesktopVisibility must be started and unlocked for this test.");
        var cls="TouchToys.VisibilityProbe."+Guid.NewGuid().ToString("N");
        Win32.WndProc proc=(h,m,w,l)=>Win32.DefWindowProc(h,m,w,l);
        var wc=new Win32.WNDCLASS{lpfnWndProc=proc,hInstance=Win32.GetModuleHandle(null),lpszClassName=cls};
        if(Win32.RegisterClass(ref wc)==0)throw new InvalidOperationException("Could not register visibility probe window.");
        var hwnd=Win32.CreateWindowEx(0,cls,"TouchToys visibility probe",0x80000000,0,0,12,12,0,0,wc.hInstance,0);
        if(hwnd==0){UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Could not create visibility probe window.");}
        try{
            DebugSetLocked(true);
            Win32.ShowWindow(hwnd,4);
            await Task.Delay(200);
            var hiddenWhileLocked=!IsWindowVisible(hwnd);
            DebugSetLocked(false);
            await Task.Delay(100);
            if(!hiddenWhileLocked||!IsWindowVisible(hwnd))return false;
            DebugSetLocked(true);
            HideFeatureWindow(hwnd);
            DebugSetLocked(false);
            await Task.Delay(100);
            if(IsWindowVisible(hwnd))return false;
            // A queued SHOW event must not re-register an already hidden HWND.
            DebugSetLocked(true);
            Win32.ShowWindow(hwnd,4);
            HideFeatureWindow(hwnd);
            await Task.Delay(200);
            DebugSetLocked(false);
            await Task.Delay(100);
            return !IsWindowVisible(hwnd);
        }finally{
            DebugSetLocked(false);
            ForgetWindow(hwnd);
            Win32.DestroyWindow(hwnd);
            UnregisterClass(cls,wc.hInstance);
        }
    }
    internal static void ForgetWindow(nint h)=>hidden.Remove(h);
    // Explicit feature suppression is not a secure-desktop hide. Do not
    // resurrect a control which was deliberately hidden during the lock.
    internal static void HideFeatureWindow(nint h){
        ForgetWindow(h);
        if(h!=0)Win32.ShowWindow(h,0);
    }
    public static void Start(){
        if(stopped||started)return;
        started=true;queue=DispatcherQueue.GetForCurrentThread();
#if DEBUG
        Sample("dispatcher");
#endif
        if(!DebugSkipSystemEvents)Microsoft.Win32.SystemEvents.SessionSwitch+=Session;

#if DEBUG
        Sample("session subscription");
#endif
        hook=Win32.SetWinEventHook(0x8002,0x8002,0,shown,(uint)Environment.ProcessId,0,0);
#if DEBUG
        Sample("owned-window hook");
#endif
        desktopHook=Win32.SetWinEventHook(0x20,0x20,0,desktopChanged,0,0,0);
#if DEBUG
        Sample("desktop hook");
#endif
        foregroundSubscription??=ForegroundEvents.Subscribe(_=>CheckDesktop());
#if DEBUG
        Sample("foreground subscription");
#endif
        if(!DebugSkipSystemEvents)Microsoft.Win32.SystemEvents.PowerModeChanged+=PowerChanged;

#if DEBUG
        Sample("power subscription");
#endif
        if(desktopHook==0)EnsureDesktopPoll(persistent:true);
#if DEBUG
        Sample("poll timer");
#endif
        CheckDesktop();
#if DEBUG
        Sample("initial desktop check");
#endif
    }
    public static bool StopForHostExit(){stopped=true;if(!DebugSkipSystemEvents){Microsoft.Win32.SystemEvents.SessionSwitch-=Session;Microsoft.Win32.SystemEvents.PowerModeChanged-=PowerChanged;}desktopPoll?.Dispose();
desktopPoll=null;desktopPollPersistent=false;visibilityGeneration++;Release(ref hook);Release(ref desktopHook);foregroundSubscription?.Dispose();foregroundSubscription=null;hidden.Clear();queue=null;return !releaseFault&&hook==0&&desktopHook==0;}
    public static void Stop()=>StopForHostExit();
    private static void Session(object sender,Microsoft.Win32.SessionSwitchEventArgs e){
        if(e.Reason is Microsoft.Win32.SessionSwitchReason.SessionLock or Microsoft.Win32.SessionSwitchReason.SessionLogoff)
            queue?.TryEnqueue(()=>{if(stopped)return;sessionLocked=true;SetLocked(true);});
        else if(e.Reason is Microsoft.Win32.SessionSwitchReason.SessionUnlock or Microsoft.Win32.SessionSwitchReason.SessionLogon)
            queue?.TryEnqueue(()=>{if(stopped)return;sessionLocked=false;CheckDesktop();if(locked&&desktopHook!=0&&!sessionLocked)EnsureDesktopPoll();else StopTemporaryDesktopPoll();});
    }
    private static void PowerChanged(object sender,Microsoft.Win32.PowerModeChangedEventArgs e){
        if(e.Mode==Microsoft.Win32.PowerModes.Resume)queue?.TryEnqueue(()=>{if(stopped)return;CheckDesktop();if(locked&&desktopHook!=0&&!sessionLocked)EnsureDesktopPoll();else StopTemporaryDesktopPoll();});
    }
    private static void Shown(nint h,uint e,nint w,int obj,int child,uint t,uint ms){
        if(stopped||h!=hook||hook==0||obj!=0||child!=0)return;
        queue?.TryEnqueue(()=>{if(stopped)return;CheckDesktop();if(!CanShow(w)&&Owned(w)&&IsWindowVisible(w)){hidden.Add(w);Win32.ShowWindow(w,0);}});
    }
    public static void CheckDesktop(){if(!stopped)SetLocked(sessionLocked||!InputDesktopState.CanInteract());}
    private static bool Owned(nint h){return h!=0&&IsWindow(h)&&Win32.GetWindowThreadProcessId(h,out uint pid)!=0&&pid==Environment.ProcessId;}
    // Smoke tests must exercise the same session flag used by real lock
    // notifications, otherwise a queued WinEvent desktop check undoes them.
    internal static void DebugSetLocked(bool value){
        sessionLocked=value;CheckDesktop();
    }
    internal static void SetLocked(bool value){
        if(stopped||locked==value)return;
        locked=value;visibilityGeneration++;
        if(value){
            EnumWindows((h,_)=>{Win32.GetWindowThreadProcessId(h,out var pid);if(pid==Environment.ProcessId&&IsWindowVisible(h)){hidden.Add(h);Win32.ShowWindow(h,0);}return true;},0);
            Diagnostics.Event("DesktopVisibility",$"Locked; hidden={hidden.Count}; generation={visibilityGeneration}");
        }else{
            var restore=new List<nint>(hidden);hidden.Clear();int restored=0;
            foreach(var h in restore)if(Owned(h)){Win32.ShowWindow(h,4);restored++;}
            Diagnostics.Event("DesktopVisibility",$"Unlocked; restored={restored}; stale={restore.Count-restored}; generation={visibilityGeneration}");
        }
        // One failing overlay must not prevent later subscribers from
        // receiving the desktop transition.
        if(Changed is {} changed)foreach(Action subscriber in changed.GetInvocationList()){
            try{subscriber();}catch(Exception error){Diagnostics.Error(error,"DesktopVisibility.Changed");}
        }
    }
}
