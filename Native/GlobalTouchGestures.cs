using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Text.Json;
using Microsoft.UI.Dispatching;
using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;

// Dedicated message thread: never wait for UI work while forwarding touch input.
internal sealed partial class GlobalTouchGestures : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct Touch { public Win32.POINTER_INFO Info;public uint Flags,Mask;public Win32.RECT Contact,ContactRaw;public uint Orientation,Pressure; }
    [StructLayout(LayoutKind.Sequential)] private struct Message { public nint H;public uint Id;public nuint W;public nint L;public uint Time;public Win32.POINT Point;public uint Private; }
    [DllImport("user32",SetLastError=true)] private static extern bool RegisterPointerInputTarget(nint h,uint type);
    [DllImport("user32",SetLastError=true)] private static extern bool UnregisterPointerInputTarget(nint h,uint type);
    [DllImport("user32",SetLastError=true)] private static extern bool InitializeTouchInjection(uint count,uint feedback);
    [DllImport("user32",SetLastError=true)] private static extern bool InjectTouchInput(uint count,[In]Touch[] touches);
    [DllImport("user32",SetLastError=true)] private static extern bool GetPointerFrameTouchInfo(uint id,ref uint count,[Out]Touch[]? touches);
    [DllImport("user32")] private static extern nuint SetTimer(nint h,nuint id,uint milliseconds,nint callback);
    [DllImport("user32")] private static extern bool KillTimer(nint h,nuint id);
    [DllImport("user32")] private static extern int GetMessage(out Message message,nint h,uint min,uint max);
    [DllImport("user32")] private static extern nint DispatchMessage(ref Message message);
    [DllImport("user32")] private static extern bool PostMessage(nint h,uint message,nuint w,nint l);
    [DllImport("user32")] private static extern void PostQuitMessage(int code);
    [DllImport("user32")] private static extern nint WindowFromPoint(Win32.POINT point);
    [DllImport("kernel32")] private static extern nint GetCurrentProcess();
    [DllImport("advapi32",SetLastError=true)] private static extern bool OpenProcessToken(nint process,uint access,out nint token);
    [DllImport("advapi32",SetLastError=true)] private static extern bool GetTokenInformation(nint token,int info,out int value,int size,out int length);
    [DllImport("kernel32")] private static extern bool CloseHandle(nint h);
    private readonly SettingsStore store;
    private readonly DispatcherQueue ui;
    private readonly Thread thread;
    private readonly Win32.WndProc callback;
    private readonly Func<Touch[],bool> trackedSender;
    private readonly object gate=new();
    private MultiTouchSettings pending=new(),options=new();
    private readonly Dictionary<uint,Touch> active=new();
    private readonly Touch[] frameBuffer=new Touch[256];
    private readonly Touch[][] frameCache=new Touch[257][],packetCache=new Touch[257][];
    private readonly Dictionary<uint,Touch> nextFrame=new(256);
    private readonly HashSet<uint> recoveryContacts=new();
    private readonly Core.RelayContactRecovery recoveryFrames=new();
    private long recoveryStarted, sequenceNumber;
    private bool recovering,customShapes;private int recoveryAttempt;
    private readonly TouchGcLatency touchLatency=new();
    private Touch[] HeartbeatPacket(){var packet=packetCache[active.Count]??=new Touch[active.Count];int i=0;foreach(var value in active.Values){var t=value;t.Info.pointerFlags=0x20006;packet[i++]=t;}return packet;}
    private readonly MultiTouchRecognizer recognizer=new();
    private readonly ShapeSequence shapes=new();
    private readonly TapSequence tapSequence=new();
    private double tapScale=1;
    private volatile bool bottomBound;
    private readonly HashSet<uint> edgeContacts=new();
    private bool edgeReserved;private bool sideStarted;private EdgeKind sideKind;
    private ManualResetEvent? heartbeatStop;
    private Thread? heartbeatThread;
    private volatile bool releaseUnconfirmed; private bool relayFinalized;
    private int tickQueued;
    private bool bottomStarted,topStarted;
    private EdgeKind topKind;
    private EdgeSwipe? panelSwipe;private int panelFingers;private bool panelConsumed;
    public event Action<EdgeSwipe>? PanelGesture;
    public event Action<EdgeSwipe>? TopGesture;
    internal event Action<uint,uint,Win32.POINT>? CompatibilityTopPhysicalPoint;
    private (uint Id,nint Device)? compatibilityTopWatch;
    [StructLayout(LayoutKind.Sequential)] private struct RelayInputSource { public int Device,Origin; }
    [DllImport("user32")] private static extern bool GetCurrentInputMessageSource(out RelayInputSource source);
    public event Action<EdgeSwipe>? BottomSwipe;
    private volatile nint window;
    private bool registered,suspended,sequenceInvalid,guardEdgeSequence,desktopPaused,posturePaused;
    private volatile bool disposed;
    private string settingsStamp="";
    private uint? lastFrame;
    private string forwardFailure="";
    private readonly record struct RelayFrame(DateTimeOffset At,string Stage,int Contacts,uint Flags,int Active,double Gap,double Api,int Error,int GC0,int GC2);
    private readonly Queue<RelayFrame> recentFrames=new();
    private long lastSend;private string injectionStage="forward";
    private bool injectionAttempted;
    private bool SendTracked(Touch[] touches)
    {
        if(touches.Length==0)return true;
        long now=System.Diagnostics.Stopwatch.GetTimestamp();double gap=lastSend==0?0:System.Diagnostics.Stopwatch.GetElapsedTime(lastSend,now).TotalMilliseconds;
        injectionAttempted=true;bool ok=Send(touches);
        // Recovery is restricted to a failed first DOWN after a long idle with no
        // injected contacts. Never replay UPDATE/UP or reconstruct an active stroke.
        if(!ok && Core.RelayRecovery.CanReset(active.Count,gap,lastInjectionError,touches.All(t=>t.Info.pointerFlags==0x10006))){
            int original=lastInjectionError;
            if(InitializeTouchInjection(256,3)){ok=Send(touches);injectionStage=ok?"idle-reset-recovered":"idle-reset";}
            else lastInjectionError=Marshal.GetLastWin32Error();
            ui.TryEnqueue(()=>Diagnostics.Event("TouchRelay.IdleReset",$"First DOWN after idle; original={original}; recovered={ok}"));
        }
        double elapsed=System.Diagnostics.Stopwatch.GetElapsedTime(now).TotalMilliseconds;lastSend=System.Diagnostics.Stopwatch.GetTimestamp();
        uint flags=0;foreach(var touch in touches)flags|=touch.Info.pointerFlags;
        recentFrames.Enqueue(new(DateTimeOffset.Now,ok?injectionStage:injectionStage+"-FAILED",touches.Length,flags,active.Count,gap,elapsed,ok?0:lastInjectionError,GC.CollectionCount(0),GC.CollectionCount(2)));
        while(recentFrames.Count>96)recentFrames.Dequeue();return ok;
    }
    [ThreadStatic] private static int lastInjectionError;
    private static string InjectionError=>lastInjectionError==0?"系统返回失败但未提供错误码":$"错误 {lastInjectionError} {new System.ComponentModel.Win32Exception(lastInjectionError).Message}";
    internal Action<string>? RelayDiagnostic;
    private long cooldown;
    private Win32.RECT monitor;
    private double scale=1;
    private readonly HashSet<uint> physical=new();
    private Win32.POINT singleStart,singleLast;
    private long singleTime;
    private bool singleCandidate;
    internal bool IsActive=>Volatile.Read(ref registered);
    private volatile bool stopping;
    internal bool ReleasedForPassive=>!stopping&&!IsActive&&!releaseUnconfirmed&&!stopping;
    public string Status {get;private set;}="全局触摸手势未启用";
    public event Action<GestureAction,Win32.POINT>? Trigger;
    public event Action<bool>? AvailabilityChanged;
    
    public GlobalTouchGestures(SettingsStore settings)
    {
        store=settings;ui=DispatcherQueue.GetForCurrentThread();callback=Procedure;trackedSender=SendTracked;
        pending=Snapshot();bottomBound=TouchAssistant.Services.ApplicationBindings.Bottom(store.Value).Enabled&&TouchAssistant.Services.ApplicationBindings.Bottom(store.Value).Kind!=ActionKind.None;settingsStamp=SettingsStamp();thread=new Thread(Run){IsBackground=true,Priority=ThreadPriority.AboveNormal,Name="TouchAssistant.TouchRelay"};thread.Start();store.Changed+=StoreSettingsChanged;OverlayOrder.ForegroundChanged+=ForegroundBindings;
        Microsoft.Win32.SystemEvents.SessionSwitch+=SessionChanged;Microsoft.Win32.SystemEvents.PowerModeChanged+=PowerChanged;
        Microsoft.Win32.SystemEvents.DisplaySettingsChanged+=DisplayChanged;
        DesktopVisibility.Changed+=InputDesktopChanged;TabletRuntime.Changed+=InputDesktopChanged;
    }
    private MultiTouchSettings Snapshot(){var copy=JsonSerializer.Deserialize<MultiTouchSettings>(JsonSerializer.Serialize(TouchAssistant.Services.ApplicationBindings.Gestures(store.Value)))!;bool passive=CompatibilityRequested(store.Value.MultiTouch);copy.Enabled=store.Value.MultiTouch.Enabled&&!passive;copy.GlobalCompatibilityMode=passive;copy.EdgeEnabled=!passive&&!store.Value.MultiTouch.TransparentEdgeMode&&HasAccess()&&store.Value.IsEdgeGroupEnabled(0,1,2,3,4);copy.EdgeCompatibilityMode=store.Value.MultiTouch.EdgeCompatibilityMode;return copy;}
    private void StoreSettingsChanged(){if(store.ChangesInclude(SettingsChangeScope.GestureRelay))Changed();}
    private void ForegroundBindings(nint h)=>Changed();
    private string SettingsStamp()=>JsonSerializer.Serialize(new{Gestures=TouchAssistant.Services.ApplicationBindings.Gestures(store.Value),store.Value.MultiTouch.Enabled,store.Value.MultiTouch.EdgeEnabled,store.Value.MultiTouch.EdgeCompatibilityMode,store.Value.MultiTouch.TransparentEdgeMode,store.Value.MultiTouch.GlobalCompatibilityMode,Edges=store.Value.EdgeGestures,Bottom=TouchAssistant.Services.ApplicationBindings.Bottom(store.Value)});
    private void Changed(){bottomBound=TouchAssistant.Services.ApplicationBindings.Bottom(store.Value).Enabled&&TouchAssistant.Services.ApplicationBindings.Bottom(store.Value).Kind!=ActionKind.None;string stamp=SettingsStamp();if(stamp==settingsStamp)return;settingsStamp=stamp;lock(gate)pending=Snapshot();if(window!=0)PostMessage(window,0x8001,0,0);}
    private void DisplayChanged(object? sender,EventArgs e){if(window!=0)PostMessage(window,0x8004,0,0);}
    private void InputDesktopChanged(){if(window!=0)PostMessage(window,0x8006,0,0);}
    private void RefreshInputDesktop(){
        bool pause=DesktopVisibility.Locked||!InputDesktopState.CanInteract();bool tablet=TabletRuntime.Paused;
        if(pause==desktopPaused&&tablet==posturePaused)return;
        desktopPaused=pause;posturePaused=tablet;Configure();
    }
    private void SessionChanged(object sender,Microsoft.Win32.SessionSwitchEventArgs e){if(e.Reason is Microsoft.Win32.SessionSwitchReason.SessionLock or Microsoft.Win32.SessionSwitchReason.SessionLogoff)PostMessage(window,0x8002,1,0);else if(e.Reason is Microsoft.Win32.SessionSwitchReason.SessionUnlock or Microsoft.Win32.SessionSwitchReason.SessionLogon)PostMessage(window,0x8002,0,0);}
    private void PowerChanged(object sender,Microsoft.Win32.PowerModeChangedEventArgs e){if(e.Mode==Microsoft.Win32.PowerModes.Suspend)PostMessage(window,0x8002,1,0);else if(e.Mode==Microsoft.Win32.PowerModes.Resume)PostMessage(window,0x8002,0,0);}
    private void Run()
    {
        try{
            var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName="TouchAssistant.GlobalTouchRelay"};Win32.RegisterClass(ref cls);
            window=Win32.CreateWindowEx(0x08000000,cls.lpszClassName,"Touch relay",0,0,0,0,0,(nint)(-3),0,cls.hInstance,0);
            if(window==0)throw new InvalidOperationException("无法创建触摸消息窗口");
            if(disposed)return;Configure();int result;while((result=GetMessage(out var message,0,0,0))>0)DispatchMessage(ref message);if(result<0)releaseUnconfirmed=true;
        }catch(Exception e){releaseUnconfirmed=true;Fail(e.Message);}finally{
            try{Stop();if(window!=0){KillTimer(window,9);KillTimer(window,10);if(!Win32.DestroyWindow(window))releaseUnconfirmed=true;}relayFinalized=true;}
            catch(Exception e){releaseUnconfirmed=true;Diagnostics.Error(e,"TouchRelay.Exit");}
            finally{window=0;}
        }
    }
    private static bool Packaged{get{try{return Windows.ApplicationModel.Package.Current!=null;}catch{return false;}}}
    internal static bool CompatibilityRequested(MultiTouchSettings options)=>options.Enabled&&(options.GlobalCompatibilityMode||!HasAccess());
    private static readonly Lazy<bool> accessToken=new(ReadAccessToken);
    internal static bool HasAccess()=>accessToken.Value;
    private static bool ReadAccessToken(){if(!OpenProcessToken(GetCurrentProcess(),8,out var token))return false;try{return GetTokenInformation(token,26,out int access,4,out _)&&access!=0;}finally{CloseHandle(token);}}
    private void Configure()
    {
        CancelBottom();
        MultiTouchSettings next;lock(gate)next=pending;
        options=next;customShapes=options.Enabled&&options.Bindings.Any(b=>b.Gesture=="Custom"&&b.Action.Enabled&&b.Action.Kind!=ActionKind.None);recognizer.Reset();shapes.Reset();tapSequence.Reset();sequenceInvalid=physical.Count>0;
        desktopPaused=DesktopVisibility.Locked||!InputDesktopState.CanInteract();posturePaused=TabletRuntime.Paused;
        if(TabletRuntime.Paused||!(options.Enabled||options.EdgeEnabled))KillTimer(window,10);
        else SetTimer(window,10,100,0);
        if(disposed||suspended||desktopPaused||posturePaused||!(options.Enabled||options.EdgeEnabled)){recovering=false;KillTimer(window,9);Stop();return;}
        if(recovering)return;
        if(registered)return;
        // Never start another heartbeat while the previous worker still owns its signal.
        if(heartbeatThread!=null&&!StopHeartbeat())return;
        if(!HasAccess()){Fail(Packaged?"全局触摸手势当前不可用。":"全局手势需要签名安装的 UIAccess 版本；管理员权限不能替代 UIAccess。");return;}

        if(!InitializeTouchInjection(256,3)||!RegisterPointerInputTarget(window,2)){int error=Marshal.GetLastWin32Error();Fail(Localization.T("全局触摸注册失败（{0}），请检查是否被其他触摸程序占用。",error),error!=5&&error!=87);return;}
        registered=true;


        // WM_TIMER is low-priority and can starve behind input/paint traffic. Post a bounded
        // normal-priority tick; injection remains serialized on the relay thread.
        var stopSignal=new ManualResetEvent(false);heartbeatStop=stopSignal;
        heartbeatThread=new Thread(()=>{while(!stopSignal.WaitOne(25)){if(disposed||!IsActive)continue;if(Interlocked.Exchange(ref tickQueued,1)==0&&!PostMessage(window,0x8005,0,0))Interlocked.Exchange(ref tickQueued,0);}}){IsBackground=true,Priority=ThreadPriority.AboveNormal,Name="TouchAssistant.TouchHeartbeat"};heartbeatThread.Start();
        Diagnostics.Event("TouchRelay","已启用；专用唤醒线程续报 25ms（不经过线程池），UIAccess=True");
        Status=Localization.T("全局触摸手势已启用");ui.TryEnqueue(()=>{if(!disposed)AvailabilityChanged?.Invoke(true);});
    }
    private bool StopHeartbeat()
    {
        heartbeatStop?.Set();
        if(heartbeatThread!=null&&!heartbeatThread.Join(250)){releaseUnconfirmed=true;return false;}
        heartbeatThread=null;heartbeatStop?.Dispose();heartbeatStop=null;Interlocked.Exchange(ref tickQueued,0);return true;
    }
    private void Stop()
    {
        stopping=true;
        bool wasRegistered=registered;
        try{
        CancelBottom();
        StopHeartbeat();
        if(registered){bool released=UnregisterPointerInputTarget(window,2);if(!released)releaseUnconfirmed=true;Diagnostics.Event("TouchRelay.Stop",$"Unregister={released}; Suspended={suspended}; DesktopPaused={desktopPaused}; Recovering={recovering}");registered=false;}
        if(active.Count>0){
            if(!desktopPaused&&!DesktopVisibility.Locked&&InputDesktopState.CanInteract()){var cancel=active.Values.Select(t=>{t.Info.pointerFlags=0x48000;return t;}).ToArray();injectionStage="cancel";if(!SendTracked(cancel))releaseUnconfirmed=true;}
            else releaseUnconfirmed=true; // no injection on a nonordinary desktop; release cannot be proved
        }
        active.Clear();physical.Clear();edgeContacts.Clear();edgeReserved=false;tapSequence.Reset();lastFrame=null;recognizer.Reset();shapes.Reset();singleCandidate=false;
        

        if(wasRegistered||suspended||desktopPaused)Status=Localization.T(desktopPaused?"系统权限确认期间已暂停输入接管":suspended?"锁屏或休眠期间已暂停全局手势":"全局触摸手势未启用");
        }catch{releaseUnconfirmed=true;throw;}
        finally{try{touchLatency.Exit();}finally{stopping=false;}}
        if(wasRegistered||options.GlobalCompatibilityMode)ui.TryEnqueue(()=>{if(!disposed)AvailabilityChanged?.Invoke(false);});
    }
    private void Fail(string reason,bool retry=false)
    {
        // A desktop transition is not a registration failure: release ownership
        // without retries, synthetic input, or changing the user's switches.
        if(DesktopVisibility.Locked||TabletRuntime.Paused||!InputDesktopState.CanInteract()){desktopPaused=DesktopVisibility.Locked||!InputDesktopState.CanInteract();posturePaused=TabletRuntime.Paused;recovering=false;KillTimer(window,9);Stop();return;}
        string history=string.Join("\n",recentFrames.Select(f=>$"{f.At:O} stage={f.Stage} contacts={f.Contacts} flags={f.Flags:X} active={f.Active} gapMs={f.Gap:F2} apiMs={f.Api:F2} error={f.Error} gc0={f.GC0} gc2={f.GC2}"));string context=$"Enabled={options.Enabled}, Edges={options.EdgeEnabled}, physical={physical.Count}, injected={active.Count}, UIAccess={HasAccess()}, DPI={scale:F2}";
        if(retry){recoveryContacts.Clear();recoveryFrames.Clear();recoveryStarted=Environment.TickCount64;foreach(var id in physical)recoveryContacts.Add(id);}
        Stop();Status=Localization.T(reason);Diagnostics.Relay(reason+"\n"+context+"\n"+history);App.Log(new InvalidOperationException("GlobalTouch: "+reason));
        if(retry&&!disposed&&!suspended&&recoveryAttempt<6){
            recovering=true;recoveryAttempt=Math.Min(recoveryAttempt+1,6);uint delay=RelayRecovery.RetryDelay(recoveryAttempt);Status=Localization.T(reason)+Localization.T(" 松手后将自动重新开启。");SetTimer(window,9,delay,0);
            if(recoveryAttempt==1)ui.TryEnqueue(()=>{if(!disposed)App.CurrentApp.Report("触摸接管已暂停，松手后自动恢复。");});
            return;
        }
        recovering=false;KillTimer(window,9);
        ui.TryEnqueue(()=>{if(disposed)return;store.Value.MultiTouch.Enabled=false;store.Value.MultiTouch.TransparentEdgeMode=true;store.Save();App.CurrentApp.Report(Localization.T(reason)+Localization.T(" 可在基础设置 → 诊断与反馈导出日志。"));});
    }
    private static bool Send(Touch[] touches)
    {
        lastInjectionError=0;if(touches.Length==0)return true;
        for(int attempt=0;attempt<4;attempt++){if(InjectTouchInput((uint)touches.Length,touches))return true;lastInjectionError=Marshal.GetLastWin32Error();if(lastInjectionError!=21)return false;Thread.Sleep(1);}return false;
    }
    private bool Forward(uint id,out Touch[] frame)
    {
        forwardFailure="";frame=Array.Empty<Touch>();
        if(!Win32.GetPointerInfo(id,out var info)){forwardFailure=$"GetPointerInfo，错误 {Marshal.GetLastWin32Error()}";return false;}
        if(lastFrame==info.frameId)return true;
        // A single preallocated read avoids a size-query/read transition on touch drivers.
        uint count=256;
        if(!GetPointerFrameTouchInfo(id,ref count,frameBuffer)){forwardFailure=$"GetPointerFrameTouchInfo，错误 {Marshal.GetLastWin32Error()}";return false;}
        if(count==0||count>256){forwardFailure=$"无效帧触点数 {count}";return false;}
        frame=frameCache[count]??=new Touch[count];Array.Copy(frameBuffer,frame,(int)count);
        if(active.Count!=0||physical.Count!=0||Array.Exists(frame,static t=>(t.Info.pointerFlags&0x10000)!=0))
            touchLatency.Enter();
        RelayDiagnostic?.Invoke(string.Join(";",frame.Select(t=>$"{t.Info.pointerId}:{t.Info.pointerFlags:X}")));
        injectionAttempted=false;injectionStage="forward";if(!ForwardFrame(active,FilterEdgeFrame(frame),trackedSender,nextFrame,packetCache)){forwardFailure=injectionAttempted?$"InjectTouchInput，{InjectionError}，触点数 {frame.Length}":"触点 ID 映射容量已用尽";return false;}
        lastFrame=info.frameId;return true;
    }
    private Touch[] FilterEdgeFrame(Touch[] frame)
    {
        // Reserve the configured bottom activation range from DOWN: forwarding even its first
        // frames lets Windows consume the same swipe as Start/taskbar navigation.
        if(!edgeReserved&&physical.Count==0&&active.Count==0&&options.EdgeEnabled){
            var downs=frame.Where(t=>(t.Info.pointerFlags&0x10000)!=0).ToArray();
            if(downs.Length==1){var point=downs[0].Info.ptPixelLocation;var area=Win32.Monitor(point).rcMonitor;double dpi=Win32.Scale(point),side=Core.EdgeTolerance.Pixels(dpi,area.Width,area.Height);edgeReserved=bottomBound&&area.Bottom-point.Y<=Core.EdgeTolerance.BottomPixels(dpi,area.Width,area.Height)||store.Value.EdgeGestures[0].Enabled&&point.X-area.Left<=side||store.Value.EdgeGestures[3].Enabled&&area.Right-point.X<=side;}
        }
        if(edgeReserved)foreach(var touch in frame)if((touch.Info.pointerFlags&0x10000)!=0)edgeContacts.Add(touch.Info.pointerId);
        if(!edgeReserved)return frame;
        foreach(var touch in frame)if((touch.Info.pointerFlags&(0x40000|0x8000))!=0)edgeContacts.Remove(touch.Info.pointerId);
        if(edgeContacts.Count==0)edgeReserved=false;
        return Array.Empty<Touch>();
    }
    private void CheckHeld()
    {
        if(!options.Enabled||options.HoldOnRelease||sequenceInvalid||guardEdgeSequence||
           panelConsumed||bottomStarted||topStarted||sideStarted||physical.Count==0)return;
        var held=recognizer.Held(Environment.TickCount64,options.HoldSeconds*1000,options.MatchStrictness);
        if(held is not {} match||!options.Bindings.Any(b=>b.Fingers==match.Fingers&&b.Gesture=="Hold"&&b.Action.Enabled&&b.Action.Kind!=ActionKind.None))return;
        sequenceInvalid=true;
        tapSequence.Reset();
        DispatchMatch(match,scale);
    }
    private void DispatchMatch(MultiTouchRecognizer.Match? result,double dpi)
    {
        if(result is not {} match)return;
        var binding=options.Bindings.FirstOrDefault(b=>b.Action.Enabled&&b.Fingers==match.Fingers&&b.Gesture==match.Gesture);
        if(binding==null||binding.Action.Kind==ActionKind.None)return;
        var location=new Win32.POINT((int)Math.Round(match.X*dpi),(int)Math.Round(match.Y*dpi));
        ui.TryEnqueue(()=>{if(!disposed&&store.Value.MultiTouch.Enabled&&!CompatibilityRequested(store.Value.MultiTouch))Trigger?.Invoke(binding.Action,location);});
    }
    private static bool ForwardFrame(Dictionary<uint,Touch> state,Touch[] frame,Func<Touch[],bool> send,Dictionary<uint,Touch>? scratch=null,Touch[][]? packets=null)
    {
        var next=scratch??new Dictionary<uint,Touch>(256);next.Clear();foreach(var pair in state){var t=pair.Value;t.Info.pointerFlags=0x20006;next.Add(pair.Key,t);}
        foreach(var raw in frame){
            var p=raw.Info;bool down=(p.pointerFlags&0x10000)!=0,up=(p.pointerFlags&(0x40000|0x8000))!=0;
            if(!next.TryGetValue(p.pointerId,out var old)&&!down)continue;
            uint mapped=old.Info.pointerId;
            if(down&&next.ContainsKey(p.pointerId))down=false;
            if(down){mapped=0;for(uint candidate=1;candidate<=256;candidate++){bool used=false;foreach(var v in next.Values)if(v.Info.pointerId==candidate){used=true;break;}if(!used){mapped=candidate;break;}}if(mapped==0)return false;}
            // Physical driver pressure/orientation/contact metadata is not guaranteed to be
            // valid for synthetic input. Match the reference relay's normalized contact packet.
            var location=up?old.Info.ptPixelLocation:p.ptPixelLocation;
            var touch=new Touch{Info=new Win32.POINTER_INFO{pointerType=2,pointerId=mapped,ptPixelLocation=location,pointerFlags=up?0x40000u|((p.pointerFlags&0x8000)!=0?0x8000u:0):down?0x10006u:0x20006u},Mask=1,
                Contact=new Win32.RECT{Left=location.X-2,Right=location.X+2,Top=location.Y-2,Bottom=location.Y+2}};
            if(up)touch.Contact=old.Contact;
            next[p.pointerId]=touch;
        }
        var output=packets==null?new Touch[next.Count]:packets[next.Count]??=new Touch[next.Count];int offset=0;foreach(var t in next.Values)output[offset++]=t;
        if(!send(output))return false;
        state.Clear();foreach(var pair in next)if((pair.Value.Info.pointerFlags&0x40000)==0)state.Add(pair.Key,pair.Value);
        return true;
    }
    internal async System.Threading.Tasks.Task CheckAccessGuardAsync()
    {
        if(HasAccess())return; // Never start desktop redirection in smoke tests.
        var enabled=store.Value.MultiTouch.Enabled;
        try{
            store.Value.MultiTouch.Enabled=true;store.Save();
            await System.Threading.Tasks.Task.Delay(100);
            var route=Snapshot();
            if(!store.Value.MultiTouch.Enabled||!route.GlobalCompatibilityMode||route.Enabled||route.EdgeEnabled||IsActive)
                throw new InvalidOperationException("UIAccess 不可用时应保留全局手势设置，只选择兼容模式。");
        }finally{store.Value.MultiTouch.Enabled=enabled;store.Save();}
    }
    internal static void CheckRelay()
    {
        if(Marshal.SizeOf<Win32.POINTER_INFO>()!=96||Marshal.SizeOf<Touch>()!=144)throw new InvalidOperationException("触摸结构布局错误。");
        var state=new Dictionary<uint,Touch>();Touch[] sent=Array.Empty<Touch>();
        bool SendFake(Touch[] frame){sent=frame;return true;}
        Touch Point(uint id,uint flags,int x)=>new(){Info=new(){pointerType=2,pointerId=id,pointerFlags=flags,ptPixelLocation=new(x,100)},Mask=7,Contact=new(){Left=x-3,Right=x+3,Top=97,Bottom=103},Pressure=400,Orientation=90};
        if(!ForwardFrame(state,new[]{Point(800,0x10006,50),Point(900,0x10006,80)},SendFake)||state.Count!=2||sent[0].Info.pointerId==sent[1].Info.pointerId||sent[0].Mask!=1||sent[0].Pressure!=0||sent[0].Orientation!=0)throw new InvalidOperationException("触摸帧映射失败。");
        if(!ForwardFrame(state,new[]{Point(800,0x10006,55)},SendFake)||state.Count!=2||sent.Any(t=>(t.Info.pointerFlags&0x10000)!=0))throw new InvalidOperationException("活动触点重复 DOWN 未转成 UPDATE。");
        if(!ForwardFrame(state,new[]{Point(800,0x20006,60)},SendFake)||sent.Length!=2||sent.Any(t=>t.Info.pointerFlags!=0x20006))throw new InvalidOperationException("触摸整帧续报失败。");
        if(ForwardFrame(state,new[]{Point(800,0x20006,70)},_=>false)||state[800].Info.ptPixelLocation.X!=60)throw new InvalidOperationException("失败注入提交了状态。");
        if(!ForwardFrame(state,new[]{Point(800,0x40000,999)},SendFake)||state.ContainsKey(800)||sent.First(t=>(t.Info.pointerFlags&0x40000)!=0).Info.ptPixelLocation.X!=60)throw new InvalidOperationException("结束帧未保持已注入坐标。");
        if(!ForwardFrame(state,new[]{Point(900,0x48000,80)},SendFake)||state.Count!=0||sent[0].Info.pointerFlags!=0x48000)throw new InvalidOperationException("取消触点失败。");
        if(!ForwardFrame(state,new[]{Point(123,0x20006,10)},SendFake)||state.Count!=0||sent.Length!=0)throw new InvalidOperationException("未收到 DOWN 的触点被补造。");
    }
    internal static long CheckRelayAllocation()
    {
        var state=new Dictionary<uint,Touch>(256);var scratch=new Dictionary<uint,Touch>(256);var packets=new Touch[257][];
        var frame=new[]{new Touch{Info=new(){pointerType=2,pointerId=42,pointerFlags=0x10006,ptPixelLocation=new(100,100)}}};Func<Touch[],bool> sender=static _=>true;
        ForwardFrame(state,frame,sender,scratch,packets);frame[0].Info.pointerFlags=0x20006;
        for(int i=0;i<1000;i++)ForwardFrame(state,frame,sender,scratch,packets);
        long before=GC.GetAllocatedBytesForCurrentThread();
        for(int i=0;i<10000;i++){frame[0].Info.ptPixelLocation.X=i;ForwardFrame(state,frame,sender,scratch,packets);}
        long allocated=GC.GetAllocatedBytesForCurrentThread()-before;
        if(allocated>1024)throw new InvalidOperationException($"转发映射循环仍分配 {allocated} 字节。");
        if(RelayRecovery.RetryDelay(1)!=1500||RelayRecovery.RetryDelay(2)!=3000||RelayRecovery.RetryDelay(20)!=30000)throw new InvalidOperationException("自动恢复退避异常。");
        return allocated;
    }
    private void Recognize(Touch[] frame,bool hardwareSource=false)
    {
        // All DOWNs before UPs avoids prematurely completing a same-frame finger substitution.
        for(int pass=0;pass<2;pass++)foreach(var touch in frame){
            if(((touch.Info.pointerFlags&0x10000)!=0)!=(pass==0))continue;
            var p=touch.Info;var point=p.ptPixelLocation;bool down=(p.pointerFlags&0x10000)!=0&&!physical.Contains(p.pointerId),up=(p.pointerFlags&0x40000)!=0,cancel=(p.pointerFlags&0x8000)!=0;
            long now=Environment.TickCount64;
            if(down){
                if(compatibilityTopWatch is {} prior&&prior.Id!=p.pointerId)CancelCompatibilityTopWatch();
                if(physical.Count==0){sequenceNumber++;monitor=Win32.Monitor(point).rcMonitor;scale=Win32.Scale(point);sequenceInvalid=false;guardEdgeSequence=false;singleStart=singleLast=point;singleTime=now;singleCandidate=true;bottomStarted=false;panelConsumed=false;}
                physical.Add(p.pointerId);if(physical.Count>1)singleCandidate=false;
                var screen=Win32.Monitor(point).rcMonitor;if(screen.Left!=monitor.Left||screen.Top!=monitor.Top)sequenceInvalid=true;
                var hit=OriginWindow(point);Win32.GetWindowThreadProcessId(hit,out uint pid);
                Diagnostics.Edge($"Start seq={sequenceNumber} contacts={physical.Count} topDip={(point.Y-monitor.Top)/scale:F1} leftDip={(point.X-monitor.Left)/scale:F1} rightDip={(monitor.Right-point.X)/scale:F1} dpi={scale:F2} ownWindow={pid==Environment.ProcessId} guard={CaptionTouchGuard.IsInputWindow(hit)} edges={options.EdgeEnabled}");
                if(hardwareSource&&p.sourceDevice!=0&&p.pointerType==2&&Core.GestureGeometry.IsCompatibilityRelayTopDown(
                    store.Value.MultiTouch.TransparentEdgeMode,!options.EdgeEnabled,physical.Count,frame.Length,p.pointerFlags,
                    point.Y-monitor.Top,Math.Max(1,(int)Math.Round(store.Value.CompatibilityTopHeight*scale))))
                {
                    compatibilityTopWatch=(p.pointerId,p.sourceDevice);
                    EmitCompatibilityTopPoint(p.pointerId,0x246,point);
                }
                if(pid==Environment.ProcessId){
                    double depth=Core.EdgeTolerance.VerticalPixels(options.EdgeCompatibilityMode,scale,monitor.Width,monitor.Height);
                    bool settingsHit=WindowCatalog.SettingsHandle!=0&&Win32.GetAncestor(hit,2)==WindowCatalog.SettingsHandle;
                    if(options.EdgeEnabled&&EdgeGesture.IsInputWindow(hit)||options.EdgeEnabled&&physical.Count==1&&(point.X-monitor.Left<=Core.EdgeTolerance.Pixels(scale,monitor.Width,monitor.Height)||monitor.Right-point.X<=Core.EdgeTolerance.Pixels(scale,monitor.Width,monitor.Height))||CloseGuardEdgePolicy.CanStart(options.EdgeEnabled,physical.Count==1,CaptionTouchGuard.IsInputWindow(hit),point.X,point.Y,monitor.Left,monitor.Top,monitor.Right,scale,depth)||
                       Core.SettingsEdgePolicy.CanStart(options.EdgeEnabled,physical.Count==1,settingsHit,point.X,point.Y,monitor.Left,monitor.Top,monitor.Right,depth))guardEdgeSequence=true;
                    else sequenceInvalid=true;
                }
            }
            if(!down&&compatibilityTopWatch is {} watched&&watched.Id==p.pointerId){
                if(cancel||p.sourceDevice!=watched.Device||point.X<monitor.Left||point.X>=monitor.Right||point.Y<monitor.Top||point.Y>=monitor.Bottom)
                    CancelCompatibilityTopWatch();
                else{
                    EmitCompatibilityTopPoint(p.pointerId,up?0x247u:0x245u,point);
                    if(up)compatibilityTopWatch=null;
                }
            }
            if(physical.Count>0&&(point.X<monitor.Left||point.X>=monitor.Right||point.Y<monitor.Top||point.Y>=monitor.Bottom))sequenceInvalid=true;
            if(physical.Count==1)singleLast=point;
            var custom=customShapes?shapes.Feed(p.pointerId,point.X/scale,point.Y/scale,down,up,cancel,now,options):null;
            var result=options.Enabled?recognizer.Feed(p.pointerId,point.X/scale,point.Y/scale,down,up,cancel,now,options.MaxSpacing,options.HoldSeconds*1000,options.MatchStrictness):null;
            if(cancel)sequenceInvalid=true;
            if(up||cancel){physical.Remove(p.pointerId);Diagnostics.Edge($"Finish seq={sequenceNumber} cancel={cancel} excluded={sequenceInvalid} single={singleCandidate} topStarted={topStarted} remaining={physical.Count} dyDip={(singleLast.Y-singleStart.Y)/scale:F1} dxDip={(singleLast.X-singleStart.X)/scale:F1}");}
            if(custom!=null&&panelSwipe is {} interrupted){EmitPanel(interrupted with{Phase=EdgePhase.Cancel});panelSwipe=null;panelConsumed=false;}
            if(options.Enabled&&!guardEdgeSequence&&!sequenceInvalid&&!panelConsumed&&recognizer.CurrentDrag(options.MatchStrictness) is {} drag&&options.Bindings.Any(b=>b.Action.Enabled&&b.Fingers==drag.Fingers&&b.Gesture==drag.Gesture&&b.Action.Kind==ActionKind.BuiltIn&&b.Action.Command=="ControlCenter")){
                var entry=drag.Gesture switch{"Up"=>EdgeKind.Bottom,"Down"=>EdgeKind.TopRight,"Left"=>EdgeKind.Right,_=>EdgeKind.Left};
                panelFingers=drag.Fingers;panelConsumed=true;panelSwipe=new(entry,EdgePhase.Begin,new((int)(drag.X*scale),(int)(drag.Y*scale)),0,0);EmitPanel(panelSwipe.Value);
            }
            if(panelSwipe is {} current){
                bool cancelled=sequenceInvalid||recognizer.Invalid||cancel||(down&&physical.Count!=panelFingers);
                if(!cancelled&&physical.Count>0){var direction=current.Kind switch{EdgeKind.Bottom=>"Up",EdgeKind.TopRight=>"Down",EdgeKind.Right=>"Left",_=>"Right"};current=current with{Phase=EdgePhase.Update,Distance=recognizer.DragDistance(direction)};panelSwipe=current;EmitPanel(current);}
                if(cancelled||physical.Count==0){EmitPanel(current with{Phase=cancelled?EdgePhase.Cancel:EdgePhase.End});panelSwipe=null;}
            }
            if(options.Enabled&&!guardEdgeSequence&&!sequenceInvalid&&!bottomStarted&&!topStarted&&!panelConsumed){
                if(custom!=null&&now>=cooldown){tapSequence.Reset();cooldown=now+650;var location=new Win32.POINT((int)Math.Round(shapes.EndCenter.X*scale),(int)Math.Round(shapes.EndCenter.Y*scale));ui.TryEnqueue(()=>{if(!disposed&&store.Value.MultiTouch.Enabled&&!CompatibilityRequested(store.Value.MultiTouch))Trigger?.Invoke(custom.Action,location);});}
                else if(result is {} match){DispatchMatch(tapSequence.Displaced(match,now),tapScale);tapScale=scale;int maximum=options.Bindings.Any(b=>b.Action.Enabled&&b.Fingers==match.Fingers&&b.Gesture=="TripleTap"&&b.Action.Kind!=ActionKind.None)?3:options.Bindings.Any(b=>b.Action.Enabled&&b.Fingers==match.Fingers&&b.Gesture=="DoubleTap"&&b.Action.Kind!=ActionKind.None)?2:1;DispatchMatch(tapSequence.Feed(match,now,maximum),scale);}
            }
            else if(guardEdgeSequence||sequenceInvalid||panelConsumed||bottomStarted||topStarted)tapSequence.Reset();
            double distance=(singleStart.Y-singleLast.Y)/scale;
            if(!sideStarted&&!topStarted&&options.EdgeEnabled&&store.Value.MultiTouch.EdgeEnabled&&store.Value.EdgeGestures[2].Enabled&&singleCandidate&&!sequenceInvalid&&!cancel&&monitor.Bottom-singleStart.Y<=Core.EdgeTolerance.BottomPixels(scale,monitor.Width,monitor.Height)&&distance>=12&&distance>1.5*Math.Abs(singleLast.X-singleStart.X)/scale){
                if(!bottomStarted){bottomStarted=true;EmitBottom(EdgePhase.Begin,0);}
            }
            if(bottomStarted)EmitBottom(EdgePhase.Update,Math.Max(0,distance));
            if(bottomStarted&&(physical.Count==0||!singleCandidate||sequenceInvalid||cancel)){EmitBottom(!singleCandidate||sequenceInvalid||cancel?EdgePhase.Cancel:EdgePhase.End,distance);bottomStarted=false;}
            double sideDx=(singleLast.X-singleStart.X)/scale;
            bool fromLeft=singleStart.X-monitor.Left<=Core.EdgeTolerance.Pixels(scale,monitor.Width,monitor.Height);
            bool fromRight=monitor.Right-singleStart.X<=Core.EdgeTolerance.Pixels(scale,monitor.Width,monitor.Height);
            if(options.EdgeEnabled&&!bottomStarted&&!topStarted&&singleCandidate&&!sequenceInvalid&&!cancel&&(fromLeft||fromRight)&&Math.Abs(sideDx)>=12&&Math.Abs(sideDx)>1.5*Math.Abs(distance)){
                var candidate=fromLeft?EdgeKind.Left:EdgeKind.Right;double inward=fromLeft?sideDx:-sideDx;
                if(!sideStarted&&inward>0&&store.Value.EdgeGestures[(int)candidate].Enabled){sideKind=candidate;sideStarted=true;EmitSide(EdgePhase.Begin,0);}
            }
            if(sideStarted)EmitSide(EdgePhase.Update,Math.Max(0,sideKind==EdgeKind.Left?sideDx:-sideDx));
            if(sideStarted&&(physical.Count==0||!singleCandidate||sequenceInvalid||cancel)){EmitSide(!singleCandidate||sequenceInvalid||cancel?EdgePhase.Cancel:EdgePhase.End,Math.Max(0,sideKind==EdgeKind.Left?sideDx:-sideDx));sideStarted=false;}
            double topDistance=(singleLast.Y-singleStart.Y)/scale;
            if(!sideStarted&&options.EdgeEnabled&&store.Value.MultiTouch.EdgeEnabled&&store.Value.EdgeGestures[singleStart.X<monitor.Left+monitor.Width/3?4:1].Enabled&&singleCandidate&&!sequenceInvalid&&!cancel&&singleStart.Y-monitor.Top<=Core.EdgeTolerance.VerticalPixels(options.EdgeCompatibilityMode,scale,monitor.Width,monitor.Height)&&(singleStart.X<monitor.Left+monitor.Width/3||singleStart.X>=monitor.Right-monitor.Width/3)&&topDistance>=12&&topDistance>1.5*Math.Abs(singleLast.X-singleStart.X)/scale){
                if(!topStarted){topKind=singleStart.X<monitor.Left+monitor.Width/3?EdgeKind.TopLeft:EdgeKind.TopRight;topStarted=true;EmitTop(EdgePhase.Begin,0);}
            }
            if(topStarted)EmitTop(EdgePhase.Update,Math.Max(0,topDistance));
            if(topStarted&&(physical.Count==0||!singleCandidate||sequenceInvalid||cancel)){EmitTop(!singleCandidate||sequenceInvalid||cancel?EdgePhase.Cancel:EdgePhase.End,topDistance);topStarted=false;}
        }
    }
    private nint OriginWindow(Win32.POINT point){
#if HINT_LIFECYCLE_CHECKS
        if(checkOriginWindow!=0)return checkOriginWindow;
#endif
        return WindowFromPoint(point);
    }
    private void EmitBottom(EdgePhase phase,double distance){var swipe=new EdgeSwipe(EdgeKind.Bottom,phase,singleStart,distance,0);ui.TryEnqueue(()=>{if(!disposed)BottomSwipe?.Invoke(swipe);});}
    private void EmitPanel(EdgeSwipe swipe)=>ui.TryEnqueue(()=>{if(!disposed&&(swipe.Phase==EdgePhase.Cancel||store.Value.MultiTouch.Enabled))PanelGesture?.Invoke(swipe);});
    private void EmitTop(EdgePhase phase,double distance){if(phase!=EdgePhase.Update)Diagnostics.Edge($"Top seq={sequenceNumber} edge={topKind} phase={phase} distance={distance:F1}");var swipe=new EdgeSwipe(topKind,phase,singleStart,distance,0);ui.TryEnqueue(()=>{if(!disposed&&(phase==EdgePhase.Cancel||store.Value.EdgeGestures[(int)topKind].Enabled))TopGesture?.Invoke(swipe);});}
    private void EmitSide(EdgePhase phase,double distance){var swipe=new EdgeSwipe(sideKind,phase,singleStart,distance,0);ui.TryEnqueue(()=>{if(!disposed)TopGesture?.Invoke(swipe);});}
    private void EmitCompatibilityTopPoint(uint id,uint message,Win32.POINT point)
        =>ui.TryEnqueue(()=>{if(!disposed&&(message==0x24c||registered&&store.Value.MultiTouch.Enabled&&store.Value.MultiTouch.TransparentEdgeMode))
            CompatibilityTopPhysicalPoint?.Invoke(id,message,point);});
    private void CancelCompatibilityTopWatch(){
        if(compatibilityTopWatch is not {} c)return;
        compatibilityTopWatch=null;
        EmitCompatibilityTopPoint(c.Id,0x24c,default);
    }
    private void CancelBottom(){CancelCompatibilityTopWatch();if(sideStarted)EmitSide(EdgePhase.Cancel,0);sideStarted=false;if(panelSwipe is {} panel){EmitPanel(panel with{Phase=EdgePhase.Cancel});panelSwipe=null;}if(topStarted)EmitTop(EdgePhase.Cancel,0);topStarted=false;if(bottomStarted)EmitBottom(EdgePhase.Cancel,0);bottomStarted=false;}
    private nint Procedure(nint h,uint message,nuint w,nint l)
    {
        try{
            if(message==0x8006||(message==0x113&&w==10)){RefreshInputDesktop();return 0;}
            if(message==0x8005||message is 0x245 or 0x246 or 0x247 or 0x24c){
                if(DesktopVisibility.Locked||TabletRuntime.Paused||!InputDesktopState.CanInteract()){desktopPaused=DesktopVisibility.Locked||!InputDesktopState.CanInteract();posturePaused=TabletRuntime.Paused;recovering=false;KillTimer(window,9);Stop();return 0;}
            }
            if(message==0x113&&w==9){
                KillTimer(window,9);if(!recovering||disposed||suspended||desktopPaused||posturePaused||TabletRuntime.Paused)return 0;
                lock(gate)options=pending;if(!(options.Enabled||options.EdgeEnabled)){recovering=false;Stop();return 0;}
                bool waiting=false;
                foreach(var id in recoveryContacts){
                    bool found=Win32.GetPointerInfo(id,out var p);
                    bool contact=found&&(p.pointerFlags&4)!=0&&(p.pointerFlags&(0x40000|0x8000))==0;
                    bool fresh=contact&&recoveryFrames.Wait(id,p.frameId,Environment.TickCount64);
                    waiting|=fresh;
                    Diagnostics.Edge($"Recovery contact={id} found={found} flags={p.pointerFlags:X} frame={p.frameId} wait={fresh} elapsedMs={Environment.TickCount64-recoveryStarted}");
                }
                if(waiting){SetTimer(window,9,500,0);return 0;}
                Diagnostics.Event("TouchRelay.Recovery",$"重新注册；等待 {Environment.TickCount64-recoveryStarted}ms；旧触点后续非 DOWN 帧不会转发为新按下");
                recovering=false;Configure();if(registered)ui.TryEnqueue(()=>Diagnostics.Event("TouchRelay.Recovery","触摸接管已自动恢复"));return 0;
            }
            if(message==0x8001){Configure();return 0;}
            if(message==0x8002){suspended=w!=0;Configure();return 0;}
            if(message==0x8004){Stop();Configure();return 0;}
            if(message==0x8003){PostQuitMessage(0);return 0;}

            if(message==0x8005){Interlocked.Exchange(ref tickQueued,0);if(!registered)return 0;CheckHeld();DispatchMatch(tapSequence.Flush(Environment.TickCount64),tapScale);if(active.Count==0)return 0;if(lastSend!=0&&System.Diagnostics.Stopwatch.GetElapsedTime(lastSend).TotalMilliseconds<30)return 0;injectionStage="heartbeat";if(!SendTracked(HeartbeatPacket()))Fail(Localization.T("触摸续报失败（InjectTouchInput，{0}），已暂停接管。",InjectionError),true);return 0;}
            if(message is 0x245 or 0x246 or 0x247 && registered){
                bool hardware=message==0x246&&GetCurrentInputMessageSource(out var origin)&&origin.Device==4&&origin.Origin==1;
                if(!Forward((uint)w&0xffff,out var frame)){
                // Forward failure precedes Recognize: still consume terminal IDs,
                // otherwise a canceled contact remains in the recovery wait set.
                foreach(var touch in frame)if((touch.Info.pointerFlags&(0x40000|0x8000))!=0)physical.Remove(touch.Info.pointerId);
                Fail(Localization.T("触摸转发失败（{0}），已暂停接管。",forwardFailure),true);return 0;
            }if(frame.Length>0&&active.Count==0)recoveryAttempt=0;Recognize(frame,hardware);if(active.Count==0&&physical.Count==0)touchLatency.Exit();return 0;}
            if(message==0x24c&&registered){Fail("触摸接管丢失，已暂停全局手势。",true);return 0;}
        }catch(Exception e){Fail(Localization.T("触摸处理异常：")+e.Message);}
        return Win32.DefWindowProc(h,message,w,l);
    }
    public bool StopForHostExit(){
        if(!disposed){disposed=true;store.Changed-=StoreSettingsChanged;OverlayOrder.ForegroundChanged-=ForegroundBindings;DesktopVisibility.Changed-=InputDesktopChanged;TabletRuntime.Changed-=InputDesktopChanged;Microsoft.Win32.SystemEvents.SessionSwitch-=SessionChanged;Microsoft.Win32.SystemEvents.PowerModeChanged-=PowerChanged;Microsoft.Win32.SystemEvents.DisplaySettingsChanged-=DisplayChanged;}
        var target=window;if(target!=0)PostMessage(target,0x8003,0,0);
        // Join is the publication barrier for owner-thread cleanup evidence.
        bool joined=thread.Join(2000);if(!joined)releaseUnconfirmed=true;bool clean=joined&&relayFinalized&&!releaseUnconfirmed&&heartbeatThread==null&&!registered&&active.Count==0;
        Diagnostics.State("OriginalHost.RelayExit",clean?"Confirmed":"Unconfirmed");return clean;
    }
    public void Dispose()=>StopForHostExit();
}
