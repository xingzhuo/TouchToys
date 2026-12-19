using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using Microsoft.Win32.SafeHandles;
using TouchAssistant.Models;
using TouchAssistant.Services;
using Windows.UI.Composition;

namespace TouchAssistant.Native;

// One event-driven host for the two original panels, on their existing UI thread.
// No renderer or frame subscription when neither panel requests Atrium.
internal sealed class PanelAtriumBridge : IDisposable {
#if FORMAL_HYBRID
    const string Library="TouchToysPanelGlassBridge.dll";
#else
    const string Library="TouchToysOriginalGlassBridge.dll";
#endif
    internal static bool BorderlessAllowed(){
        try{
            return Windows.Security.Authorization.AppCapabilityAccess.AppCapability.Create("graphicsCaptureWithoutBorder").CheckAccess()==
                Windows.Security.Authorization.AppCapabilityAccess.AppCapabilityAccessStatus.Allowed;
        }catch{return false;}
    }
    internal static async System.Threading.Tasks.Task<bool> RequestBorderlessAsync(){
        using var work=hostWork.Enter();if(work==null)return false;
        if(!AcceptanceChoiceAvailable||!InputDesktopState.CanInteract()||DesktopVisibility.Locked)return false;
        try{
            var result=await Windows.Graphics.Capture.GraphicsCaptureAccess.RequestAccessAsync(Windows.Graphics.Capture.GraphicsCaptureAccessKind.Borderless);
            Diagnostics.State("PanelAtrium.Consent",result.ToString());
            return !hostWork.Closed&&result==Windows.Security.Authorization.AppCapabilityAccess.AppCapabilityAccessStatus.Allowed&&BorderlessAllowed();
        }catch(Exception error){Diagnostics.Error(error,"PanelAtrium.Consent");return false;}
    }
    // Do not expose an unverified production option. The existing isolated
    // acceptance package explicitly supplies the architecture-matched bridge.
    internal static bool AcceptanceChoiceAvailable {
        get {
#if ATRIUM_PANEL_ACCEPTANCE
            return System.IO.File.Exists(System.IO.Path.Combine(AppContext.BaseDirectory,Library));
#else
            return false;
#endif
        }
    }
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Library,ExactSpelling=true)] static extern int TT_PanelGlassAttachV1(nint hwnd,uint role,uint material,nint compositor,in BallGlassStyle style,float radius,out nint wake);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Library,ExactSpelling=true)] static extern int TT_PanelGlassRenderV1();
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Library,ExactSpelling=true)] static extern int TT_PanelGlassStatusV1(nint hwnd);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Library,ExactSpelling=true)] static extern int TT_PanelGlassBrushV1(nint hwnd,out nint brush);
    [DefaultDllImportSearchPaths(DllImportSearchPath.ApplicationDirectory)]
    [DllImport(Library,ExactSpelling=true)] static extern int TT_PanelGlassDetachV1(nint hwnd);
    private sealed class FrameWait:WaitHandle{
        internal FrameWait(nint handle){SafeWaitHandle=new SafeWaitHandle(handle,true);}
    }
    private static readonly List<PanelAtriumBridge> bindings=new();
    private static DispatcherQueue? queue;
    private static FrameWait? frame;
    private static RegisteredWaitHandle? registration;
    private static IDisposable? foreground;
    private static Windows.Security.Authorization.AppCapabilityAccess.AppCapability? captureCapability;
    private static void CaptureAccessChanged(Windows.Security.Authorization.AppCapabilityAccess.AppCapability sender,Windows.Security.Authorization.AppCapabilityAccess.AppCapabilityAccessChangedEventArgs args){
        lock(scheduleGate){
            int epoch=generation;
            queue?.TryEnqueue(()=>{if(epoch==Volatile.Read(ref generation)&&!BorderlessAllowed())FailAll();});
        }
    }
    private static nint desktopHook;
    private static readonly Win32.WinEventProc desktopChanged=(_,_,_,_,_,_,_)=>Schedule();
    private static bool faulted,locked;
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private static ManualResetEvent? waitRetirement;
    internal static void BeginHostExit()=>hostWork.Close();
    internal static async System.Threading.Tasks.Task<bool> ConfirmHostExitAsync(){
        BeginHostExit();foreach(var item in bindings.ToArray())item.Dispose();
        try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));}catch(TimeoutException){return false;}
        return !faulted&&bindings.Count==0&&frame==null&&registration==null&&waitRetirement==null&&captureCapability==null&&foreground==null&&desktopHook==0;
    }
    private static readonly object scheduleGate=new();
    private static int queued,generation;
    private readonly nint hwnd;
    private readonly string group;
    private bool everPresented;
    private readonly Action<CompositionSurfaceBrush?> apply;
    private readonly Action failed;
    private OverlayTimer? firstFrame;
    private CompositionSurfaceBrush? current;
    private bool disposed;
    private PanelAtriumBridge(nint hwnd,string group,Action<CompositionSurfaceBrush?> apply,Action failed){
        this.hwnd=hwnd;this.group=group;this.apply=apply;this.failed=failed;
    }
    internal static PanelAtriumBridge? TryAttach(nint hwnd,string group,PanelMaterial material,Compositor compositor,NativeGlassSettings custom,float radius,
        Action<CompositionSurfaceBrush?> apply,Action failed){
        var owner=DispatcherQueue.GetForCurrentThread();
        if(hostWork.Closed||!AcceptanceChoiceAvailable||faulted||locked||owner==null||!Settings.SupportsAtrium(group)||!Win32.IsWindowVisible(hwnd)||!InputDesktopState.CanInteract())return null;
        if(!BorderlessAllowed()){Diagnostics.State("PanelAtrium."+group,"Acrylic fallback: borderless consent unavailable");return null;}
        if(queue!=null&&!queue.HasThreadAccess)return null;
        var style=new BallGlassStyle{
            BlurLod=(float)custom.BlurLod,BlurMix=(float)custom.BlurMix,RefractionDip=(float)custom.RefractionDip,
            Dispersion=(float)custom.Dispersion,Transparency=(float)custom.Transparency,Highlight=(float)custom.Highlight,
            Shadow=(float)custom.Shadow,TintR=1,TintG=1,TintB=1,RadiusDip=radius,RimDip=16,InsetDip=0,Opacity=1};
        if(custom.Tint is string tint&&tint.Length==7&&tint[0]=='#'&&uint.TryParse(tint.AsSpan(1),System.Globalization.NumberStyles.HexNumber,null,out var rgb)){
            style.TintR=((rgb>>16)&255)/255f;style.TintG=((rgb>>8)&255)/255f;style.TintB=(rgb&255)/255f;
        }
        nint abi=0;
        PanelAtriumBridge? binding=null;
        try{
            abi=WinRT.MarshalInspectable<Compositor>.FromManaged(compositor);
            Diagnostics.LogResources("AtriumBeforeAttach."+group);
            int status=TT_PanelGlassAttachV1(hwnd,group=="ControlCenter"?0u:1u,(uint)material,abi,in style,radius,out nint wake);
            if(status!=1){Diagnostics.State("PanelAtrium."+group,"Attach refused: "+status);if(status<0){faulted=true;FailAll();}return null;}
            Diagnostics.State("PanelAtrium."+group,"Attached");
            binding=new PanelAtriumBridge(hwnd,group,apply,failed);bindings.Add(binding);
            var wait=new FrameWait(wake);
            if(frame==null){
                frame=wait;locked=false;
                int epoch;
                lock(scheduleGate){queue=owner;epoch=++generation;queued=0;}
                registration=ThreadPool.RegisterWaitForSingleObject(frame,(_,_)=>Schedule(epoch),null,Timeout.Infinite,false);
                captureCapability=Windows.Security.Authorization.AppCapabilityAccess.AppCapability.Create("graphicsCaptureWithoutBorder");
                captureCapability.AccessChanged+=CaptureAccessChanged;
                if(captureCapability.CheckAccess()!=Windows.Security.Authorization.AppCapabilityAccess.AppCapabilityAccessStatus.Allowed)
                    throw new InvalidOperationException("Borderless capture consent no longer available.");
                foreground=ForegroundEvents.Subscribe(_=>Schedule());
                desktopHook=Win32.SetWinEventHook(0x20,0x20,0,desktopChanged,0,0,0);
                if(desktopHook==0)throw new InvalidOperationException("Desktop switch subscription unavailable.");
                Microsoft.Win32.SystemEvents.SessionSwitch+=SessionChanged;
                DesktopVisibility.Changed+=DesktopStateChanged;
            }else wait.Dispose();
            binding.firstFrame=new OverlayTimer(owner);binding.firstFrame.IsRepeating=false;
            binding.firstFrame.Interval=TimeSpan.FromMilliseconds(750);
            binding.firstFrame.Tick+=(_,_)=>{if(!binding.disposed&&binding.current==null)binding.Fail();};
            binding.firstFrame.Start();Schedule();
            return binding;
        }catch(Exception e){
            if(binding!=null)binding.Dispose();
            Diagnostics.Error(e,"PanelAtrium.Attach");return null;
        }finally{if(abi!=0)Marshal.Release(abi);}
    }
    private static void SessionChanged(object sender,Microsoft.Win32.SessionSwitchEventArgs e){
        bool unsafeSession=e.Reason is Microsoft.Win32.SessionSwitchReason.SessionLock or Microsoft.Win32.SessionSwitchReason.SessionLogoff or Microsoft.Win32.SessionSwitchReason.RemoteDisconnect or Microsoft.Win32.SessionSwitchReason.ConsoleDisconnect;
        if(!unsafeSession)return;
        lock(scheduleGate){
            int epoch=generation;
            queue?.TryEnqueue(()=>{if(epoch!=Volatile.Read(ref generation))return;locked=true;FailAll();});
        }
    }
    private static void DesktopStateChanged(){if(DesktopVisibility.Locked)FailAll();else Schedule();}
    internal static void Schedule()=>Schedule(Volatile.Read(ref generation));
    private static void Schedule(int epoch){
        lock(scheduleGate){
            if(hostWork.Closed||epoch!=generation||queue==null||queued!=0)return;
            queued=1;
            if(!queue.TryEnqueue(()=>{
                lock(scheduleGate){if(epoch!=generation)return;queued=0;}
                Pump();
            }))queued=0;
        }
    }
    private static void Pump(){
        if(hostWork.Closed||bindings.Count==0)return;
        try{
            if(locked||DesktopVisibility.Locked||!InputDesktopState.CanInteract()){FailAll();return;}
            foreach(var item in bindings.ToArray())if(!Win32.IsWindowVisible(item.hwnd))item.Fail();
            if(bindings.Count==0)return;
            if(TT_PanelGlassRenderV1()!=1){FailAll();return;}
            foreach(var item in bindings.ToArray()){
                if(item.disposed)continue;
                if(!Win32.IsWindowVisible(item.hwnd)){item.Fail();continue;}
                int status=TT_PanelGlassStatusV1(item.hwnd);
                if(status<0){item.Fail();continue;}
                // Keep the same safe surface while its next geometry frame
                // is pending; obtain the actual brush on an exact frame, since a native surface may have been recreated.
                if(item.current!=null&&status==2)continue;
                if(status!=1){
                    if(status==0&&item.current!=null){item.current=null;item.apply(null);}
                    continue;
                }
                int result=TT_PanelGlassBrushV1(item.hwnd,out var abi);
                if(result<0){item.Fail();continue;}
                CompositionSurfaceBrush? brush=null;
                try{if(result==1&&abi!=0)brush=WinRT.MarshalInterface<CompositionSurfaceBrush>.FromAbi(abi);}
                finally{if(abi!=0)Marshal.Release(abi);}
                if(brush!=null){item.firstFrame?.Dispose();item.firstFrame=null;}
                if(!Equals(brush,item.current)){
                    item.current=brush;item.apply(brush);
                    if(brush!=null&&!item.everPresented){
                        item.everPresented=true;Diagnostics.State("PanelAtrium."+item.group,"First GPU brush applied");Diagnostics.LogResources("AtriumFirstFrame."+item.group);
                    }
                }
            }
        }catch(Exception e){Diagnostics.Error(e,"PanelAtrium.Render");FailAll();}
    }
    private static void Retire(Action action){try{action();}catch(Exception error){faulted=true;Diagnostics.Error(error,"PanelAtrium.Release");}}
    private static void FailAll(){foreach(var item in bindings.ToArray())item.Fail();}
    private void Fail(){if(disposed)return;Diagnostics.State("PanelAtrium."+group,"Fallback");Dispose();failed();}
    public void Dispose(){
        if(disposed)return;disposed=true;firstFrame?.Dispose();firstFrame=null;
        // Replace the actual target/mask brush before retiring the native surface.
        try{apply(null);}catch(Exception e){faulted=true;Diagnostics.Error(e,"PanelAtrium.Fallback");}
        current=null;
        try{
            int status=TT_PanelGlassDetachV1(hwnd);
            if(status!=1)faulted=true;
            Diagnostics.State("PanelAtrium."+group,status==1?"Detached":"Detach fault");
            using var process=System.Diagnostics.Process.GetCurrentProcess();
            Diagnostics.Event("PanelAtrium.Resources",$"Panel={group}; Detach={status}; WS={process.WorkingSet64}; Private={process.PrivateMemorySize64}; Managed={GC.GetTotalMemory(false)}; Handles={process.HandleCount}");
        }
        catch(Exception e){faulted=true;Diagnostics.Error(e,"PanelAtrium.Detach");}
        bindings.Remove(this);
        if(bindings.Count!=0)return;
        lock(scheduleGate){++generation;queued=0;queue=null;}
        bool waitClean=true;
        if(registration is {} wait){
            waitRetirement=new ManualResetEvent(false);
            try{waitClean=wait.Unregister(waitRetirement)&&waitRetirement.WaitOne(500);}
            catch(Exception error){waitClean=false;Diagnostics.Error(error,"PanelAtrium.WaitRetire");}
            if(waitClean){registration=null;waitRetirement.Dispose();waitRetirement=null;}
        }
        if(waitClean){frame?.Dispose();frame=null;}else faulted=true; // retain uncertain handles, refuse later attachment
        if(captureCapability is {} capability)Retire(()=>{capability.AccessChanged-=CaptureAccessChanged;captureCapability=null;});
        Retire(()=>{foreground?.Dispose();foreground=null;});
        if(desktopHook!=0){if(!Win32.UnhookWinEvent(desktopHook))faulted=true;else desktopHook=0;}
        Retire(()=>Microsoft.Win32.SystemEvents.SessionSwitch-=SessionChanged);
        Retire(()=>DesktopVisibility.Changed-=DesktopStateChanged);locked=false;
    }
}