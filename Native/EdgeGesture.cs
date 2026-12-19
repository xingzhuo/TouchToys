using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using System.Runtime.InteropServices;
using TouchAssistant.Models;

namespace TouchAssistant.Native;
internal enum EdgeKind { Left, TopRight, Bottom, Right, TopLeft }
internal enum EdgePhase { Begin, Update, End, Cancel, Previous, Next, ActivateTop }
internal readonly record struct EdgeSwipe(EdgeKind Kind, EdgePhase Phase, Win32.POINT Origin, double Distance, double Velocity)
{
    public bool CompatibilityTopRight {get;init;}
    public bool CompatibilityTopPanel {get;init;}
    public bool CommitTopPanel {get;init;}
}

// Small, visible touch targets. Input is event driven; no desktop polling.
internal sealed partial class EdgeGesture : IDisposable
{
    [DllImport("user32")] private static extern bool EnumDisplayMonitors(nint dc, nint clip, MonitorCallback callback, nint data);
    private delegate bool MonitorCallback(nint monitor, nint dc, ref Win32.RECT rect, nint data);
    [DllImport("user32")] private static extern bool SetLayeredWindowAttributes(nint hwnd, uint key, byte alpha, uint flags);
    [DllImport("user32")] private static extern bool GetLayeredWindowAttributes(nint hwnd,out uint key,out byte alpha,out uint flags);
    [StructLayout(LayoutKind.Sequential)] private struct InputSource { public int Device, Origin; }
    [DllImport("user32")] private static extern bool GetCurrentInputMessageSource(out InputSource source);
    [DllImport("gdi32")] private static extern nint GetStockObject(int index);
    [DllImport("user32")] private static extern nint WindowFromPoint(Win32.POINT point);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] private delegate void RawTopContact(int phase,int x,int y,uint id);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopStartV1(nint target);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopStartV2(nint target);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopStopV1(nint target);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern void TT_RawTopResetV1(nint target);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopConsumeV1(nint target,nint input,RawTopContact receive);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopMappingV1(nint target,out int orientation,out int sameDisplay);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] private delegate void RawPassiveFrame(nuint source,nint points,int count,long now);
    [DllImport("TouchToysWinUIBridge.dll",ExactSpelling=true)] private static extern int TT_RawTopConsumeV2(nint target,nint input,RawTopContact? top,RawPassiveFrame passive);
    private RawTopContact? rawTopCallback;
    private RawPassiveFrame? passiveCallback;
    private PassiveGlobalTouch? passiveGlobal;
    private Func<bool>? relayStopped;
    private bool passiveDecoderMissing,passiveSawFrame,rawTopWanted;
    internal string? PassiveTouchStatus=>!GlobalTouchGestures.CompatibilityRequested(store.Value.MultiTouch)?null:
        rawTopUnavailable||passiveDecoderMissing?Services.Localization.T("全局手势兼容模式不可用：未找到支持的触摸屏输入。"):
        !PassiveRawLive||rawTopWindow==0||!passiveSawFrame?Services.Localization.T("全局手势兼容模式已选用，等待有效的触摸屏输入。"):
        Services.Localization.T("全局手势兼容模式：识别手势，不拦截触摸。");
    internal void AttachPassiveGlobalTouch(Func<bool> relayStopped,Action<GestureAction,Win32.POINT> trigger)
    {
        if(disposed||passiveGlobal!=null)return;
        this.relayStopped=relayStopped;
        passiveGlobal=new(store,dispatch,()=>PassiveRawLive&&rawTopWindow!=0&&!passiveDecoderMissing,PassiveReserved);
        passiveGlobal.Trigger+=trigger;
        passiveCallback=OnPassiveFrame;
        SyncRawTop();
    }
    private bool PassiveRequested=>passiveGlobal!=null&&GlobalTouchGestures.CompatibilityRequested(store.Value.MultiTouch);
    private bool PassiveRawLive=>PassiveRequested&&!disposed&&!appearanceWork.Closed&&!TabletRuntime.Paused&&!DesktopVisibility.Locked&&!globalTop&&relayStopped?.Invoke()==true;
    private bool PassiveReserved(Win32.POINT p)
    {
        var hit=WindowFromPoint(p);
        Win32.GetWindowThreadProcessId(hit,out uint owner);
        if(owner==Environment.ProcessId)return true;
        foreach(var (h,edge) in windows){
            if(edge is not (EdgeKind.TopLeft or EdgeKind.TopRight)||!Enabled(edge)||!Win32.GetWindowRect(h,out var r))continue;
            if(Core.GestureGeometry.TopSwipeNear(p.X,p.Y,r.Left,r.Top,r.Right,r.Bottom))return true;
        }
        return false;
    }
    private unsafe void OnPassiveFrame(nuint source,nint points,int count,long now)
    {
        if(passiveGlobal==null)return;
        try{
            if(count<0||count>Core.GestureSettingsDefaults.MaxTouchContacts||(count!=0&&points==0)){passiveGlobal.Reject(source);return;}
            if(count>0)passiveSawFrame=true;
            passiveGlobal.Consume(source,new ReadOnlySpan<Core.PassiveTouchContact>(points.ToPointer(),count),now);
        }catch(Exception error){passiveGlobal.Reset();Services.Diagnostics.Error(error,"GlobalTouch.Compatibility");}
    }
    private (int Band,int Column,int Samples,long At)? rawTopPosition;
    private long rawTopLastPositionLog;
    private readonly Core.RawTopCalibration rawTopCalibration=new();
    private int rawTopContactRotation;
    private Win32.RECT rawTopCalibrationBounds;
    private nint rawTopWindow,rawTopSink;
    private bool rawPassiveOnlyTopology,rawTopNeedsPassive;
    private uint rawTopReportStages;
    private bool rawTopUnavailable,rawTopSeen;
    private (EdgeKind Edge,bool Raw,long At)? lastTopActivation;
    private int rawTopEpoch;
    private (EdgeKind Edge,Win32.RECT Bounds,Win32.POINT Point,long At)? rawTopSwipe;
    private bool rawTopActivated,rawTopNearLogged;
    private static nint WindowStyle(nint h,int index) => TouchAssistant.Native.WindowLong.Get(h, index);
    [DllImport("user32",CharSet=CharSet.Unicode)] private static extern int GetClassName(nint h,System.Text.StringBuilder name,int size);
    private static string HitDescription(Win32.POINT point){var hit=WindowFromPoint(point);var name=new System.Text.StringBuilder(256);GetClassName(hit,name,256);Win32.GetWindowThreadProcessId(hit,out uint pid);return $"{hit}/{pid}/{name}";}
    private readonly Win32.WndProc procedure;
    private readonly SettingsStore store;
    private readonly Dictionary<nint, EdgeKind> windows = new();
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<nint,byte> inputWindows=new();
    internal static bool IsInputWindow(nint h)=>inputWindows.ContainsKey(h);
    private readonly Dictionary<nint,nint> bottomInputs = new();
    private readonly HashSet<nint> visualWindows = new();
    private readonly List<MousePassthrough> mousePass = new();
    private readonly Dictionary<nint, SideEdgeMouseRelay> sideMouse = new();
    private readonly Dictionary<nint, (Win32.RECT Screen, int Width, int Height)> bars = new();
    private readonly Dictionary<nint, (int Y, bool Light)> appearance = new();
    private readonly Dictionary<nint,(Win32.RECT Screen,double Scale)> topInputs=new();
    private readonly Microsoft.UI.Dispatching.DispatcherQueue dispatch=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
    private static readonly Core.AsyncWorkLifetime appearanceWork=new();
    private static bool appearanceFault;
    internal static void BeginHostExit()=>appearanceWork.Close();
    internal static async Task<bool> ConfirmHostExitAsync(){try{await appearanceWork.Close().WaitAsync(TimeSpan.FromSeconds(3));return !appearanceFault;}catch(TimeoutException){return false;}}
    private Core.OverlayActionEpoch indicatorEpoch;
    private bool mouseHideQueued,rebuildQueued;
    private readonly OverlayTimer refreshBars; private IDisposable? barGeometrySubscription;
    private readonly OverlayTimer indicatorHide;
    [DllImport("user32")]private static extern uint GetDoubleClickTime();
    [DllImport("user32")]private static extern int GetSystemMetrics(int index);
    private readonly OverlayTimer tapTimer;
    private readonly Core.IndicatorTaps taps=new();
    private Win32.POINT tapOrigin;
    private long downTime;
    private double travel;
    public event Action<string,Win32.POINT>? IndicatorAction;

    private uint pointer;
    private Win32.POINT start;
    private long lastTime;
    private double lastDistance, velocity;
    private bool tracking, revealing, rebuilding, horizontal, bottomIndicatorUp;
    private nint gestureWindow;
    private bool globalTop;
    private bool indicatorVisible, indicatorSuppressed, bottomEnabled;
    internal bool IsRefreshActive=>refreshBars.IsRunning;
    internal bool IsIndicatorPresented=>visualWindows.Any(Win32.IsWindowVisible)||bottomInputs.Values.Any(Win32.IsWindowVisible);
    public void SuppressIndicator(bool value) { if(disposed||appearanceWork.Closed||indicatorSuppressed==value)return;indicatorEpoch.Invalidate();indicatorSuppressed=value;if(value){indicatorVisible=false;indicatorHide.Stop();StopBarGeometry();tapTimer.Stop();taps.Reset();foreach(var h in visualWindows)Win32.ShowWindow(h,0);foreach(var h in bottomInputs.Values)Win32.ShowWindow(h,0);}else{Update();if(Enabled(EdgeKind.Bottom))ShowBottomIndicator();} }

    public void SetGlobalTop(bool value){if(disposed)return;globalTop=value;Update();}
    private bool refreshing, disposed;
    private readonly bool observe=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--observe-edge-input");
    private OverlayTimer? observeTimer;
    private readonly List<nint> compatHints=new();
    private readonly List<Win32.RECT> compatHintBounds=new();
    private readonly Dictionary<EdgeKind,long> hintStarted=new();
    private int enabledHintMask;
    private readonly OverlayTimer compatBlink;
    private readonly Win32.WndProc hintProcedure;
    private void Observe(string text){if(observe)TouchAssistant.Services.Diagnostics.Event("EdgeObserve",text);}
    private void ObserveWindows(){if(disposed||appearanceWork.Closed)return;foreach(var (h,edge) in windows){if(!Win32.GetWindowRect(h,out var r))continue;GetLayeredWindowAttributes(h,out _,out byte alpha,out _);var p=new Win32.POINT((r.Left+r.Right)/2,(r.Top+r.Bottom)/2);TouchAssistant.Services.Diagnostics.State("EdgeObserve.Window."+h,$"Edge={edge}; Visible={Win32.IsWindowVisible(h)}; Enabled={Enabled(edge)}; Compat={Compatibility}; Global={globalTop}; MultiTouch={store.Value.MultiTouch.Enabled}; Master={store.Value.MultiTouch.EdgeEnabled}; Style={WindowStyle(h,-20):X}; Alpha={alpha}; Bounds={r.Left},{r.Top},{r.Width},{r.Height}; Hit={HitDescription(p)}");}}

    private bool lastGuard;private bool rangeMode;private bool lastCompatibility;
    private EdgeKind kind;
    public event Action<EdgeSwipe>? Swipe;
    private static readonly bool traceEnabled=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--touch-smoke");
    private static void Trace(string message){if(traceEnabled)System.IO.File.AppendAllText(System.IO.Path.Combine(AppContext.BaseDirectory,"edge-touch-trace.txt"),$"{DateTime.Now:HH:mm:ss.fff} {message}\n");}
    public EdgeGesture(SettingsStore settings)
    {
        store = settings; procedure = Procedure;hintProcedure=HintProcedure;
        var cls = new Win32.WNDCLASS { lpfnWndProc = procedure, hCursor = Win32.ArrowCursor, hInstance = Win32.GetModuleHandle(null), lpszClassName = "TouchAssistant.Edge", hbrBackground = GetStockObject(2) };
        Win32.RegisterClass(ref cls);
        var hintClass=new Win32.WNDCLASS{lpfnWndProc=hintProcedure,hCursor=Win32.ArrowCursor,hInstance=Win32.GetModuleHandle(null),lpszClassName="TouchAssistant.CompatHint",hbrBackground=GetStockObject(2)};
        Win32.RegisterClass(ref hintClass);
        compatBlink=new OverlayTimer(dispatch);compatBlink.Interval=TimeSpan.FromMilliseconds(33);compatBlink.Tick+=(_,_)=>BlinkCompatibilityHints();
        refreshBars = new OverlayTimer(dispatch); refreshBars.IsRepeating=false; refreshBars.Interval = TimeSpan.FromMilliseconds(33); refreshBars.Tick += (_, _) => RefreshBars();

        indicatorHide = new OverlayTimer(dispatch); indicatorHide.Interval = TimeSpan.FromSeconds(3); indicatorHide.IsRepeating = false;
        indicatorHide.Tick += (_, _) => {if(disposed||appearanceWork.Closed)return;if(tracking){indicatorHide.Start();return;}HideBottomIndicator();};
        tapTimer=new OverlayTimer(dispatch);tapTimer.IsRepeating=false;tapTimer.Interval=TimeSpan.FromMilliseconds(GetDoubleClickTime());
        tapTimer.Tick+=(_,_)=>{if(!disposed&&!appearanceWork.Closed&&!DesktopVisibility.Locked&&taps.Flush(Environment.TickCount64) is {} gesture&&Enabled(EdgeKind.Bottom)&&!indicatorSuppressed&&InputDesktopState.CanInteract())IndicatorAction?.Invoke(gesture,tapOrigin);};

        lastGuard = store.Value.CloseGuardEnabled; lastCompatibility=Compatibility; enabledHintMask=CurrentHintMask();MousePassthrough.RealMouseActivity+=MouseActivity; Rebuild(); store.Changed += Update;TabletRuntime.Changed+=PostureChanged;DesktopVisibility.Changed+=DesktopChanged;
        if(observe){observeTimer=new OverlayTimer(dispatch);observeTimer.Interval=TimeSpan.FromSeconds(1);observeTimer.Tick+=(_,_)=>ObserveWindows();observeTimer.Start();Observe("Manual capture started; no synthetic input");}
        OverlayOrder.ForegroundChanged += ForegroundChanged;
        if (Enabled(EdgeKind.Bottom)) ShowBottomIndicator();
    }
    public void ShowTopHint()=>SyncEdgeHints();
    [DllImport("gdi32")] private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int width,int height);
    private static bool DeleteObject(nint obj)=>Win32.DeleteObject(obj);
    [DllImport("user32")] private static extern int SetWindowRgn(nint hwnd,nint region,bool redraw);
    private readonly Dictionary<nint,(int W,int H)> roundedSizes=new();
    private readonly Dictionary<nint,byte> appliedAlpha=new();
    private readonly Dictionary<nint,nint> hintTargets=new();
    private void RoundRegion(nint h,int w,int height,double scale)
    {
        if(w<=0||height<=0||roundedSizes.TryGetValue(h,out var previous)&&previous==(w,height))return;
        int diameter=Math.Max(1,Math.Min(Math.Min(w,height),(int)Math.Round(12*scale)));
        var region=CreateRoundRectRgn(0,0,w+1,height+1,diameter,diameter);
        if(region==0)return;
        if(SetWindowRgn(h,region,true)==0)DeleteObject(region);else roundedSizes[h]=(w,height);
    }
    private int TopWidth(EdgeKind edge,int screenWidth)=>Math.Max(1,(int)Math.Round(screenWidth*(edge==EdgeKind.TopLeft?store.Value.CompatibilityLeftWidth:store.Value.CompatibilityRightWidth)/100));
    private byte RegionAlpha(EdgeKind edge)=>Compatibility?(byte)Math.Clamp(Math.Round(255*store.Value.RegionOpacity((int)edge)),1,255):(byte)1;
    private byte TopAlpha => 1;
    private bool Compatibility=>store.Value.MultiTouch.TransparentEdgeMode||!GlobalTouchGestures.HasAccess()||GlobalTouchGestures.CompatibilityRequested(store.Value.MultiTouch);
    internal bool CompatibilityActive=>Compatibility;
    private bool Bound(EdgeKind edge){var action=edge==EdgeKind.Bottom?TouchAssistant.Services.ApplicationBindings.Bottom(store.Value):store.Value.EdgeGestures[(int)edge];return action.Enabled&&action.Kind!=ActionKind.None&&(edge is EdgeKind.Left or EdgeKind.Right||store.Value.MultiTouch.EdgeEnabled);}
    private bool IndicatorCanRun(string key)=>store.Value.ShowBottomIndicator&&!indicatorSuppressed&&store.Value.IndicatorActions.TryGetValue(key,out var action)&&action.Enabled&&action.Kind!=ActionKind.None;
    private bool IndicatorEnabled=>store.Value.ShowBottomIndicator&&!indicatorSuppressed&&store.Value.IndicatorActions.Values.Any(action=>action.Enabled&&action.Kind!=ActionKind.None);
    private bool Enabled(EdgeKind edge)=>!TabletRuntime.Paused&&(edge==EdgeKind.Bottom?(Bound(edge)||IndicatorEnabled):(Bound(edge)&&Compatibility));


    private void ForegroundChanged(nint handle) { if(disposed||appearanceWork.Closed)return;Update(); Win32.GetWindowThreadProcessId(handle,out uint pid); if (pid != Environment.ProcessId && Enabled(EdgeKind.Bottom)) ShowBottomIndicator(); }
    private void MouseActivity(){if(!indicatorVisible||disposed||mouseHideQueued||appearanceWork.Closed)return;mouseHideQueued=true;long epoch=indicatorEpoch.Current;if(!dispatch.TryEnqueue(()=>{mouseHideQueued=false;if(!disposed&&!appearanceWork.Closed&&indicatorEpoch.Allows(epoch))HideBottomIndicator();}))mouseHideQueued=false;}
    private void WatchBarGeometry(){
        barGeometrySubscription??=WindowChangeEvents.Subscribe(WindowChangeEvents.Change.Geometry,()=>{if(indicatorVisible&&!disposed&&!appearanceWork.Closed&&!refreshBars.IsRunning)refreshBars.Start();});
    }
    private void StopBarGeometry(){barGeometrySubscription?.Dispose();barGeometrySubscription=null;refreshBars.Stop();}
    private void HideBottomIndicator(){if(disposed||tracking||!indicatorVisible)return;indicatorEpoch.Invalidate();indicatorVisible=false;StopBarGeometry();indicatorHide.Stop();foreach(var h in visualWindows)Win32.ShowWindow(h,0);if(!Compatibility)foreach(var h in bottomInputs.Values)Win32.ShowWindow(h,0);}
    private void ShowBottomIndicatorForTouch(){if(disposed||appearanceWork.Closed||DesktopVisibility.Locked||indicatorSuppressed||!store.Value.ShowBottomIndicator||!Enabled(EdgeKind.Bottom))return;if(!indicatorVisible)indicatorEpoch.Invalidate();indicatorVisible=true;RefreshBars();WatchBarGeometry();foreach(var h in visualWindows)Win32.ShowWindow(h,4);foreach(var h in bottomInputs.Values)Win32.ShowWindow(h,4);indicatorHide.Stop();indicatorHide.Start();}
    public void ShowBottomIndicator() { if(disposed||appearanceWork.Closed||DesktopVisibility.Locked||indicatorSuppressed||!store.Value.ShowBottomIndicator)return;if(Environment.TickCount64-MousePassthrough.LastRealMouseAt<500){HideBottomIndicator();return;} if(!Enabled(EdgeKind.Bottom))return; if(!indicatorVisible)indicatorEpoch.Invalidate();indicatorVisible=true;RefreshBars();WatchBarGeometry();foreach (var h in visualWindows) Win32.ShowWindow(h, 4);foreach(var h in bottomInputs.Values)Win32.ShowWindow(h,4); indicatorHide.Stop(); indicatorHide.Start(); }
    private void DesktopChanged(){if(disposed||appearanceWork.Closed)return;Update();}
    private void PostureChanged(){
        if(disposed||appearanceWork.Closed)return;Update();
    }
    private bool RawTopLive=>!disposed&&!appearanceWork.Closed&&!TabletRuntime.Paused&&!DesktopVisibility.Locked&&lastCompatibility;
    private void StopRawTop(){
        rawTopWanted=passiveSawFrame=false;
        passiveGlobal?.Reset();
        StopTopPanel();
        lastTopActivation=null;rawTopSwipe=null;rawTopPosition=null;rawTopLastPositionLog=0;rawTopCalibration.Reset();rawTopContactRotation=0;rawTopEpoch++;rawTopSeen=rawTopActivated=rawTopNearLogged=false;rawTopReportStages=0;var h=rawTopWindow;
        if(h==0)return;
        try{if(TT_RawTopStopV1(h)==1){rawTopWindow=0;rawPassiveOnlyTopology=false;}else appearanceFault=true;}
        catch(Exception error){appearanceFault=true;TouchAssistant.Services.Diagnostics.Error(error,"EdgeTop.RawStop");}
    }
    private void SyncRawTop(){
        rawTopWanted=RawTopLive&&windows.Any(x=>(x.Value is EdgeKind.TopLeft or EdgeKind.TopRight)&&Enabled(x.Value));
        bool passive=PassiveRawLive;
        if(!rawTopWanted&&!passive){StopRawTop();return;}
        if(rawTopNeedsPassive!=passive){rawTopUnavailable=false;rawTopNeedsPassive=passive;}
        if(rawPassiveOnlyTopology&&!passive&&rawTopWindow!=0){StopRawTop();rawTopWanted=true;}
        if(rawTopWindow!=0||rawTopUnavailable)return;
        // The Raw Input target is never a hit-test strip and survives strip replacement.
        if(rawTopSink==0)
            rawTopSink=Win32.CreateWindowEx(0,"TouchAssistant.Edge","",0,0,0,0,0,new nint(-3),0,Win32.GetModuleHandle(null),0);
        int status=0;
        try{
            if(rawTopSink!=0){
                if(passive){try{status=TT_RawTopStartV2(rawTopSink);}catch(EntryPointNotFoundException){status=TT_RawTopStartV1(rawTopSink);}}
                else status=TT_RawTopStartV1(rawTopSink);
            }
            if(status is 1 or 2){rawTopWindow=rawTopSink;rawPassiveOnlyTopology=status==2;rawTopCallback??=OnRawTopContact;}
            else rawTopUnavailable=true;
        }catch(Exception error) when(error is EntryPointNotFoundException or DllNotFoundException){
            rawTopUnavailable=true;
        }
        TouchAssistant.Services.Diagnostics.Event("EdgeTop.RawRegistration",rawTopWindow!=0?"Registered independent passive touchscreen sink":$"Legacy top fallback; Raw registration stage={status}");
    }
    private void OnRawTopContact(int phase,int x,int y,uint id){
        if(!RawTopLive){StopTopPanel(TopInput.Raw);rawTopPosition=null;rawTopSwipe=null;rawTopActivated=false;return;}
        if(phase==4){
            TouchAssistant.Services.Diagnostics.Edge($"Top Raw source discovered slot={x} reportBytes={y}");
            return;
        }
        if(phase==3){
            // Rotation and touch evidence must never carry across devices.
            StopTopPanel(TopInput.Raw);
            rawTopCalibration.Reset();rawTopContactRotation=0;rawTopSeen=rawTopNearLogged=false;
            rawTopPosition=null;rawTopSwipe=null;rawTopActivated=false;
            TouchAssistant.Services.Diagnostics.Edge($"Top Raw source active slot={x} reportBytes={y}");
            return;
        }
        if(phase==0){
            rawTopContactRotation=rawTopCalibration.Orientation;
            rawTopCalibrationBounds=Win32.Monitor(new(0,0)).rcMonitor;
            ObserveRawTopCalibration(true,x,y);
        }
        if(phase!=2&&rawTopContactRotation!=0){
            var rect=rawTopCalibrationBounds;
            var corrected=Core.RawTopCalibration.Map(x-rect.Left,y-rect.Top,rect.Width,rect.Height,rawTopContactRotation);
            x=corrected.X+rect.Left;y=corrected.Y+rect.Top;
        }
        ObserveRawTopPosition(phase,x,y);
        if(phase==2){EndTopPanel(TopInput.Raw,id,false);rawTopSwipe=null;rawTopActivated=false;return;}
        if(phase==0){rawTopSwipe=null;rawTopActivated=false;}
        if(phase==1&&TopContactMatches(TopInput.Raw,id)){MoveTopPanel(TopInput.Raw,id,new(x,y));return;}
        if(rawTopActivated)return;
        if(!rawTopSeen){
            rawTopSeen=true;TouchAssistant.Services.Diagnostics.Edge("Top Raw physical contact decoded");
            try{
                int match=TT_RawTopMappingV1(rawTopWindow,out int orientation,out int sameDisplay);
                TouchAssistant.Services.Diagnostics.Edge($"Top Raw mapping association={match} orientation={orientation} sameDisplay={sameDisplay}");
            }catch(EntryPointNotFoundException){}
        }
        var point=new Win32.POINT(x,y);
        long now=Environment.TickCount64;
        if(phase==1&&rawTopSwipe is {} start){
            var b=start.Bounds;
            if(Core.GestureGeometry.TopSwipeContinuesDown(now-start.At,start.Point.X,start.Point.Y,x,y,b.Left,b.Right,b.Bottom)){
                rawTopSwipe=null;rawTopActivated=true;
                if(StartTopPanel(start.Edge,start.Point,TopInput.Raw,id,false))
                    MoveTopPanel(TopInput.Raw,id,point,qualified:true);
                else QueueTopContact(start.Edge,start.Point,true,quickSwipe:true);
                return;
            }
            if(now-start.At>300||!Enabled(start.Edge))rawTopSwipe=null;
        }
        foreach(var (h,edge) in windows){
            if(edge is not (EdgeKind.TopLeft or EdgeKind.TopRight)||!Enabled(edge)||!Win32.GetWindowRect(h,out var r))continue;
            if(phase==0&&Core.GestureGeometry.TopContactStartsInside(x,y,r.Left,r.Top,r.Right,r.Bottom)){
                rawTopActivated=true;
                if(!StartTopPanel(edge,point,TopInput.Raw,id,true))QueueTopContact(edge,point,true);
                return;
            }
            if(rawTopSwipe==null&&Core.GestureGeometry.TopSwipeNear(x,y,r.Left,r.Top,r.Right,r.Bottom)){
                rawTopSwipe=(edge,r,point,now);
                if(!rawTopNearLogged){rawTopNearLogged=true;TouchAssistant.Services.Diagnostics.Edge($"Top Raw swipe near edge={edge}");}
                return;
            }
        }
    }
    private void ObserveRawTopPosition(int phase,int x,int y){
        long now=Environment.TickCount64;
        if(phase==2){
            if(rawTopPosition is {} p&&(rawTopLastPositionLog==0||now-rawTopLastPositionLog>=200)){
                rawTopLastPositionLog=now;
                TouchAssistant.Services.Diagnostics.Edge($"Top Raw position nearestBand={p.Band} column={p.Column} samples={Math.Min(16,p.Samples)} elapsedMs={Math.Min(1000,now-p.At)}");
            }
            rawTopPosition=null;
            return;
        }
        // Keep only the closest coarse band for this contact; never store a trajectory.
        if(phase==0||rawTopPosition==null){
            var bounds=Win32.Monitor(new(0,0)).rcMonitor;
            rawTopDiagnosticBounds=bounds;
            rawTopPosition=(4,1,0,now);
        }
        if(rawTopPosition is not {} previous)return;
        var area=rawTopDiagnosticBounds;
        int dy=y-area.Top;
        int band=Core.GestureGeometry.RawTopDiagnosticBand(dy,area.Height);
        int col=area.Width>0?Math.Clamp((int)((long)(x-area.Left)*3/area.Width),0,2):1;
        rawTopPosition=band<previous.Band?(band,col,Math.Min(16,previous.Samples+1),previous.At):
            (previous.Band,previous.Column,Math.Min(16,previous.Samples+1),previous.At);
    }
    private Win32.RECT rawTopDiagnosticBounds;
    private void QueueTopContact(EdgeKind edge,Win32.POINT point,bool raw,bool quickSwipe=false,bool relay=false){
        if(!RawTopLive||!Enabled(edge)||!InputDesktopState.CanInteract())return;
        var epoch=rawTopEpoch;
        long now=Environment.TickCount64;
        dispatch.TryEnqueue(()=>{
            if(epoch!=rawTopEpoch||!RawTopLive||!Enabled(edge)||!InputDesktopState.CanInteract()||raw&&rawTopWindow==0||relay&&(!globalTop||!store.Value.MultiTouch.TransparentEdgeMode))return;
            if(lastTopActivation is {} previous&&previous.Edge==edge&&Core.GestureGeometry.DuplicateTopContact(now-previous.At,previous.Raw,raw)){
                if(raw)TouchAssistant.Services.Diagnostics.Edge(quickSwipe?$"Top Raw swipe coalesced edge={edge}":$"Top Raw contact coalesced edge={edge}");
                return;
            }
            lastTopActivation=(edge,raw,now);
            if(tracking)Cancel();
            TouchAssistant.Services.Diagnostics.Edge(quickSwipe?$"Top Raw swipe commit edge={edge}":raw?$"Top Raw contact commit edge={edge}":relay?$"Top Relay physical contact commit edge={edge}":$"Top Pointer contact commit edge={edge}");
            Swipe?.Invoke(new(edge,EdgePhase.ActivateTop,point,0,0));
        });
    }
    internal void HandleCompatibilityRelayTopPoint(uint id,uint msg,Win32.POINT point){
        if(msg==0x24c){EndTopPanel(TopInput.Relay,id,true);return;}
        if(!RawTopLive||!globalTop||!store.Value.MultiTouch.TransparentEdgeMode){EndTopPanel(TopInput.Relay,id,true);return;}
        if(msg==0x245){MoveTopPanel(TopInput.Relay,id,point);return;}
        if(msg==0x247){MoveTopPanel(TopInput.Relay,id,point);EndTopPanel(TopInput.Relay,id,false);return;}
        if(msg!=0x246)return;
        foreach(var (h,edge) in windows){
            if(edge is not (EdgeKind.TopLeft or EdgeKind.TopRight)||!Enabled(edge)||!Win32.IsWindowVisible(h)||
               !Win32.GetWindowRect(h,out var r)||!Core.GestureGeometry.TopContactStartsInside(point.X,point.Y,r.Left,r.Top,r.Right,r.Bottom))continue;
            if(!StartTopPanel(edge,point,TopInput.Relay,id,true))QueueTopContact(edge,point,false,relay:true);
            return;
        }
    }
    private void HandleTopPointer(EdgeKind edge,uint msg,uint id,Win32.POINT? point,uint flags){
        if(msg==0x246){
            if(point is not {} start||!GetCurrentInputMessageSource(out var src)||
               !Core.GestureGeometry.HardwareTopTouchDown(src.Device,src.Origin,flags))return;
            ObserveRawTopCalibration(false,start.X,start.Y);
            if(!StartTopPanel(edge,start,TopInput.Pointer,id,true))QueueTopContact(edge,start,false);
            return;
        }
        if(!TopContactMatches(TopInput.Pointer,id))return;
        if((flags&0x8000)!=0){EndTopPanel(TopInput.Pointer,id,true);return;}
        if(point is {} sample)MoveTopPanel(TopInput.Pointer,id,sample);
        if(msg==0x247)EndTopPanel(TopInput.Pointer,id,false);
    }

    private void ObserveRawTopCalibration(bool raw,int x,int y){
        if(rawTopWindow==0||!RawTopLive||!InputDesktopState.CanInteract()||rawTopCalibration.Confirmed)return;
        var b=raw?rawTopCalibrationBounds:Win32.Monitor(new(0,0)).rcMonitor;
        if(rawTopCalibration.Observe(raw,x-b.Left,y-b.Top,Environment.TickCount64,b.Width,b.Height))
            TouchAssistant.Services.Diagnostics.Edge($"Top Raw calibration confirmed rotation={rawTopCalibration.Orientation*90}");
    }
    private void Update()
    {
        if(disposed||appearanceWork.Closed)return;
        if(TabletRuntime.Paused||DesktopVisibility.Locked){
            StopRawTop();Cancel();indicatorEpoch.Invalidate();
            compatBlink.Stop();hintStarted.Clear();enabledHintMask=CurrentHintMask();StopBarGeometry();indicatorHide.Stop();tapTimer.Stop();indicatorVisible=false;bottomEnabled=false;
            foreach(var h in windows.Keys.Concat(visualWindows).Concat(compatHints)){DesktopVisibility.ForgetWindow(h);Win32.ShowWindow(h,0);}
            return;
        }
        bool compatibility=Compatibility;
        if(rangeMode!=store.Value.MultiTouch.EdgeCompatibilityMode||compatibility!=lastCompatibility){rangeMode=store.Value.MultiTouch.EdgeCompatibilityMode;lastCompatibility=compatibility;Rebuild();return;}
        SyncRawTop();
        if (tracking && !Enabled(kind)) Cancel();
        bool enabledNow=Enabled(EdgeKind.Bottom)&&store.Value.ShowBottomIndicator;if(enabledNow&&!bottomEnabled)ShowBottomIndicator();if(!enabledNow){if(indicatorVisible)indicatorEpoch.Invalidate();indicatorVisible=false;}bottomEnabled=enabledNow;
        if (Enabled(EdgeKind.Bottom)&&store.Value.ShowBottomIndicator&&indicatorVisible&&!indicatorSuppressed) { WatchBarGeometry(); RefreshBars(); } else { StopBarGeometry(); indicatorHide.Stop();tapTimer.Stop();taps.Reset(); foreach(var h in visualWindows) Win32.ShowWindow(h,0); }
        foreach (var (h, edge) in windows) {
            if(compatibility){
                byte alpha=RegionAlpha(edge);
                if(!appliedAlpha.TryGetValue(h,out byte oldAlpha)||oldAlpha!=alpha){if(SetLayeredWindowAttributes(h,0,alpha,2))appliedAlpha[h]=alpha;}
                if(!tracking&&edge==EdgeKind.Bottom)SyncCompatibilityBottomTarget(h);
                if(!tracking&&(edge is EdgeKind.TopLeft or EdgeKind.TopRight)&&Win32.GetWindowRect(h,out var current)){
                    var screen=Win32.Monitor(new(current.Left+current.Width/2,current.Top)).rcMonitor;
                    int width=TopWidth(edge,screen.Width),x=edge==EdgeKind.TopLeft?screen.Left:screen.Right-width;
                    int height=Math.Clamp((int)Math.Round(store.Value.CompatibilityTopHeight*Win32.Scale(new(x,screen.Top))),1,screen.Height);if(current.Left!=x||current.Top!=screen.Top||current.Width!=width||current.Height!=height){Win32.SetWindowPos(h,0,x,screen.Top,width,height,0x14);RoundRegion(h,width,height,Win32.Scale(new(x,screen.Top)));}
                }
            }
            bool isIndicator=bottomInputs.Values.Contains(h);bool visible=Enabled(edge)&&(isIndicator?!indicatorSuppressed&&(compatibility||indicatorVisible):compatibility); Win32.ShowWindow(h,visible?4:0); Win32.GetWindowRect(h,out var rect); TouchAssistant.Services.Diagnostics.State($"EdgeWindow.{h}",$"Edge={edge}; Visible={Win32.IsWindowVisible(h)}; Enabled={Enabled(edge)}; Bounds={rect.Left},{rect.Top},{rect.Width},{rect.Height}"); }
        ReportCompatibilityTopHits();
        SyncEdgeHints();
    }
    // A bounds/visibility line does not tell us what Windows would hit.
    // Sample after updating our windows; record only broad owner categories.
    private void ReportCompatibilityTopHits(){
        if(!Compatibility||DesktopVisibility.Locked||TabletRuntime.Paused)return;
        foreach(var (h,edge) in windows){
            if(edge is not (EdgeKind.TopLeft or EdgeKind.TopRight)||!Enabled(edge)||!Win32.IsWindowVisible(h)||
               !Win32.GetWindowRect(h,out var rect)||rect.Width<1||rect.Height<1)continue;
            int y=rect.Top+rect.Height/2;
            int corner=edge==EdgeKind.TopRight?rect.Right-Math.Min(2,rect.Width):rect.Left+Math.Min(1,rect.Width-1);
            string Owner(int x){
                var hit=WindowFromPoint(new(x,y));
                if(hit==h)return "TopTarget";
                if(hit==0)return "None";
                if(windows.TryGetValue(hit,out var other))return "TouchToys."+other;
                if(hintTargets.ContainsKey(hit))return "TouchToys.Hint";
                if(CaptionTouchGuard.IsInputWindow(hit))return "TouchToys.CaptionGuard";
                Win32.GetWindowThreadProcessId(hit,out uint pid);
                return pid==Environment.ProcessId?"TouchToys.Other":"OtherApp";
            }
            bool mouseTransparent=(WindowStyle(h,-20).ToInt64()&0x20)!=0;
            TouchAssistant.Services.Diagnostics.State("EdgeTop.Hit."+h,$"Edge={edge}; Route=TopContact; MouseTransparent={mouseTransparent}; Mid={Owner(rect.Left+rect.Width/2)}; Corner={Owner(corner)}");
        }
    }

    private (int X,int Y,int Width,int Height) CompatibilityBottomBounds((Win32.RECT Screen,int Width,int Height) bar)
    {
        var s=bar.Screen; double scale=Win32.Scale(new(s.Left,s.Top));
        return Core.GestureGeometry.CompatibilityBottomTarget(s.Left,s.Top,s.Width,s.Height,
            Core.GestureGeometry.BarTop(s.Top,GestureBarAppearance.Bottom(s),bar.Height),bar.Width,bar.Height,scale,store.Value.CompatibilityBottomHeight);
    }

    private void SyncCompatibilityBottomTarget(nint input)
    {
        foreach(var (visual,target) in bottomInputs){
            if(target!=input||!bars.TryGetValue(visual,out var bar)||!Win32.GetWindowRect(input,out var actual))continue;
            var next=CompatibilityBottomBounds(bar);
            if((actual.Left,actual.Top,actual.Width,actual.Height)!=next){
                Win32.SetWindowPos(input,0,next.X,next.Y,next.Width,next.Height,0x14);
                RoundRegion(input,next.Width,next.Height,Win32.Scale(new(bar.Screen.Left,bar.Screen.Top)));
            }
            break;
        }
    }

    private bool NearBottomIndicator(nint input,Win32.POINT point)
    {
        foreach(var (visual,target) in bottomInputs){
            if(target!=input||!Win32.IsWindowVisible(visual)||!Win32.GetWindowRect(visual,out var b))continue;
            int slop=(int)Math.Ceiling(4*Win32.Scale(point));
            return point.X>=b.Left&&point.X<b.Right&&point.Y>=b.Top-slop&&point.Y<b.Bottom+slop;
        }
        return false;
    }

    private async void RefreshBars()
    {
        if (tracking || disposed || appearanceWork.Closed || DesktopVisibility.Locked || !indicatorVisible || indicatorSuppressed || !Enabled(EdgeKind.Bottom)) return;
        // Position updates must not wait for a slow screen read or graphics driver.
        foreach (var (handle, bar) in bars) {
            int x = bar.Screen.Left + (bar.Screen.Width - bar.Width) / 2;
            int y = Core.GestureGeometry.BarTop(bar.Screen.Top, GestureBarAppearance.Bottom(bar.Screen), bar.Height);
            if (bottomInputs.TryGetValue(handle,out var input)) {
                if(Compatibility)SyncCompatibilityBottomTarget(input);
                else{
                    int inputHeight=(int)(32*Win32.Scale(new(bar.Screen.Left,bar.Screen.Top)));
                    int inputTop=Core.GestureGeometry.BottomInputTop(y,bar.Height,inputHeight,bar.Screen.Top,bar.Screen.Bottom);
                    Win32.SetWindowPos(input,-1,x-12,inputTop,bar.Width+24,inputHeight,0x10);
                }
            }
            bool known = appearance.TryGetValue(handle, out var prior);
            if (!known || prior.Y != y) { bool light = !known || prior.Light; GestureBarAppearance.Draw(handle, x, y, bar.Width, bar.Height, light); appearance[handle] = (y, light); }
        }
        if (refreshing) return;
        using var lease=appearanceWork.Enter();if(lease==null)return;
        long epoch=indicatorEpoch.Current;refreshing = true;
        try { foreach (var (handle, bar) in bars.ToArray()) {
            int x = bar.Screen.Left + (bar.Screen.Width - bar.Width) / 2;
            int y = appearance[handle].Y;
            bool? previousLight = appearance.TryGetValue(handle, out var old) ? old.Light : null;
            bool? sampled = await Task.Run(()=>!appearanceWork.Closed&&InputDesktopState.CanInteract()?(bool?)GestureBarAppearance.Light(x,y,bar.Width,previousLight):null);
            if (disposed || appearanceWork.Closed || !indicatorEpoch.Allows(epoch) || tracking || DesktopVisibility.Locked || !indicatorVisible || indicatorSuppressed || !bars.ContainsKey(handle) || !Enabled(EdgeKind.Bottom)) return;
            if (!sampled.HasValue||!appearance.TryGetValue(handle,out var previous)||previous.Y!=y||!InputDesktopState.CanInteract())continue;
            bool light=sampled.Value;
            if(previous.Light==light)continue;
            GestureBarAppearance.Draw(handle,x,y,bar.Width,bar.Height,light);appearance[handle]=(y,light);
        } } catch (Exception error) { appearanceFault=true;App.Log(error); } finally { refreshing = false; }
    }
    private void Rebuild()
    {
        if (disposed||appearanceWork.Closed||rebuilding) return; rebuilding = true;indicatorEpoch.Invalidate();compatBlink.Stop();hintStarted.Clear();
        try
        {
            StopRawTop();rawTopUnavailable=false;
            Cancel(); foreach(var relay in sideMouse.Values)relay.Dispose();sideMouse.Clear();foreach(var pass in mousePass)pass.Dispose();mousePass.Clear();foreach(var hint in compatHints){DesktopVisibility.ForgetWindow(hint);Win32.DestroyWindow(hint);}compatHints.Clear();compatHintBounds.Clear(); foreach (var h in windows.Keys.Concat(visualWindows).ToArray()) { inputWindows.TryRemove(h,out _);OverlayOrder.Remove(h); Win32.DestroyWindow(h); } windows.Clear(); visualWindows.Clear(); bars.Clear(); bottomInputs.Clear(); appearance.Clear(); topInputs.Clear(); roundedSizes.Clear(); appliedAlpha.Clear(); hintTargets.Clear();
            EnumDisplayMonitors(0, 0, (nint monitor, nint dc, ref Win32.RECT rect, nint data) =>
            {
                double scale = Win32.Scale(new(rect.Left, rect.Top));
                nint Add(EdgeKind edge, int x, int y, int w, int h)
                {
                    // Compatibility strips are touch hit-test targets; only real mouse is
                    // passed through. A non-UIAccess window cannot also forward touch to
                    // the app below, so making this fully click-through would disable the
                    // edge gesture it exists for.
                    var handle = Win32.CreateWindowEx(0x08080088, "TouchAssistant.Edge", "TouchToys Gesture Bar", 0x80000000, x, y, w, h, 0, 0, Win32.GetModuleHandle(null), 0);
                    windows[handle] = edge;inputWindows[handle]=0;
                    mousePass.Add(new MousePassthrough(handle,()=>!tracking,retainWhileMouseInside:edge!=EdgeKind.Bottom));
                    byte inputAlpha=RegionAlpha(edge);
                    SetLayeredWindowAttributes(handle, 0, inputAlpha, 2);
                    if(Compatibility)RoundRegion(handle,w,h,scale);
                    Win32.SuppressFeedback(handle);
                    // Do not register legacy WM_TOUCH on compatibility top windows.
                    // The fallback consumes the physical pointer-down without mouse promotion.
                    bool pointerOnly=Compatibility&&(edge is EdgeKind.TopLeft or EdgeKind.TopRight);
                    bool registered=!pointerOnly&&TouchMessages.Register(handle);
                    Observe($"Create edge={edge}; handle={handle}; Route={(pointerOnly?"TopContact":"Touch/Pointer")}; TouchRegistered={registered}; Error={(!pointerOnly&&!registered?Marshal.GetLastWin32Error():0)}");
                    OverlayOrder.Register(handle,pointerOnly?1:0); return handle;
                }
                void AddHint(nint target,int x,int y,int w,int h){
                    if(w<=0||h<=0)return;
                    var hint=Win32.CreateWindowEx(0x080800A8,"TouchAssistant.CompatHint","TouchToys compatibility hint",0x80000000,x,y,w,h,0,0,Win32.GetModuleHandle(null),0);
                    if(hint==0)return;
                    RoundRegion(hint,w,h,scale);SetLayeredWindowAttributes(hint,0,1,2);compatHints.Add(hint);compatHintBounds.Add(new Win32.RECT{Left=x,Top=y,Right=x+w,Bottom=y+h});hintTargets[hint]=target;
                }
                int depth=(int)Math.Ceiling(Core.EdgeTolerance.VerticalPixels(store.Value.MultiTouch.EdgeCompatibilityMode,scale,rect.Width,rect.Height));
                // Top compatibility strips start at the physical monitor top; no
                // TopEdgeInset is applied to the input window or its hit region.
                int topEdgeY=rect.Top;
                bool compatibility=Compatibility;
                if(compatibility){
                    int caption=Math.Clamp((int)Math.Round(store.Value.CompatibilityTopHeight*scale),1,rect.Height);
                    int leftWidth=TopWidth(EdgeKind.TopLeft,rect.Width);
                    int rightWidth=TopWidth(EdgeKind.TopRight,rect.Width);
                    // Large title-bar corner targets are intentional: the tiny
                    // button-sized strips were too hard to acquire with a finger.
                    Add(EdgeKind.TopLeft,rect.Left,topEdgeY,leftWidth,caption);
                    Add(EdgeKind.TopRight,rect.Right-rightWidth,topEdgeY,rightWidth,caption);
                }else{
                    Add(EdgeKind.TopLeft,rect.Left,topEdgeY,rect.Width/3,depth);Add(EdgeKind.TopRight,rect.Right-rect.Width/3,topEdgeY,rect.Width/3,depth);
                    int bottomDepth=(int)Math.Ceiling(Core.EdgeTolerance.BottomPixels(scale,rect.Width,rect.Height));Add(EdgeKind.Bottom,rect.Left,rect.Bottom-bottomDepth,rect.Width,bottomDepth);
                }
                int sideWidth=(int)Math.Ceiling(Core.EdgeTolerance.Pixels(scale,rect.Width,rect.Height));
                Add(EdgeKind.Left,rect.Left,rect.Top,sideWidth,rect.Height);
                Add(EdgeKind.Right,rect.Right-sideWidth,rect.Top,sideWidth,rect.Height);
                // Both the indicator and its compatibility touch target follow the taskbar-aware anchor.
                int barWidth=(int)(144*scale),barHeight=Math.Max(4,(int)(5*scale));
                int bx=rect.Left+(rect.Width-barWidth)/2,by=Core.GestureGeometry.BarTop(rect.Top,GestureBarAppearance.Bottom(rect),barHeight);
                var visual=Win32.CreateWindowEx(0x080800A8,"TouchAssistant.Edge","全面屏指示器",0x80000000,bx,by,barWidth,barHeight,0,0,Win32.GetModuleHandle(null),0);
                visualWindows.Add(visual);OverlayOrder.Register(visual);bars[visual]=(rect,barWidth,barHeight);
                var bottomTarget=CompatibilityBottomBounds(bars[visual]);
                bottomInputs[visual]=compatibility?Add(EdgeKind.Bottom,bottomTarget.X,bottomTarget.Y,bottomTarget.Width,bottomTarget.Height):Add(EdgeKind.Bottom,bx-12,by-12,barWidth+24,(int)(32*scale));
                var monitorRect=rect;
                foreach(var (target,edge) in windows){
                    if(edge is not (EdgeKind.TopLeft or EdgeKind.TopRight)||!Win32.GetWindowRect(target,out var bounds))continue;
                    if(bounds.Left<monitorRect.Left||bounds.Right>monitorRect.Right||bounds.Top!=monitorRect.Top||bounds.Bottom>monitorRect.Bottom)continue;
                    AddHint(target,bounds.Left,bounds.Top,bounds.Width,Math.Min(bounds.Height,barHeight));
                }
                AddHint(bottomInputs[visual],bx,by,barWidth,barHeight);
                GestureBarAppearance.Draw(visual,bx,by,barWidth,barHeight,true);
                return true;
            }, 0); Update();
        }
        finally { rebuilding = false; }
    }
    private nint HintProcedure(nint h,uint msg,nuint wp,nint lp){
        // The visual compatibility hint must never become the touch target.
        if(msg==0x84)return -1;
        return Win32.DefWindowProc(h,msg,wp,lp);
    }
    private int CurrentHintMask()=>Core.GestureGeometry.EdgeHintMask(Bound(EdgeKind.TopLeft),Bound(EdgeKind.TopRight),Bound(EdgeKind.Bottom));
    private void SyncEdgeHints(){
        int active=CurrentHintMask(),newlyEnabled=active&~enabledHintMask;
        enabledHintMask=active;
        if(disposed||appearanceWork.Closed||DesktopVisibility.Locked||TabletRuntime.Paused)return;
        foreach(var edge in new[]{EdgeKind.TopLeft,EdgeKind.TopRight,EdgeKind.Bottom}){
            int bit=1<<(int)edge;
            if((newlyEnabled&bit)!=0)hintStarted[edge]=Environment.TickCount64;
            else if((active&bit)==0)hintStarted.Remove(edge);
        }
        if(hintStarted.Count>0&&!compatBlink.IsRunning){BlinkCompatibilityHints();if(hintStarted.Count>0)compatBlink.Start();}
    }
    private void BlinkCompatibilityHints(){
        if(disposed||appearanceWork.Closed||DesktopVisibility.Locked||TabletRuntime.Paused||!InputDesktopState.CanInteract()){
            hintStarted.Clear();compatBlink.Stop();foreach(var h in compatHints)Win32.ShowWindow(h,0);return;
        }
        long now=Environment.TickCount64;
        foreach(var edge in hintStarted.Keys.ToArray())
            if(Core.GestureGeometry.EdgeHintPulse(now-hintStarted[edge]).Complete)hintStarted.Remove(edge);
        if(hintStarted.Count==0)compatBlink.Stop();
        for(int i=0;i<compatHints.Count;i++){
            nint hint=compatHints[i];
            if(!hintTargets.TryGetValue(hint,out var target)||!windows.TryGetValue(target,out var edge)||
                !hintStarted.TryGetValue(edge,out long started)||!Win32.GetWindowRect(target,out var bounds)){
                if(Win32.IsWindowVisible(hint))Win32.ShowWindow(hint,0);continue;
            }
            var pulse=Core.GestureGeometry.EdgeHintPulse(now-started);
            if(pulse.Opacity<=0){if(Win32.IsWindowVisible(hint))Win32.ShowWindow(hint,0);continue;}
            if(edge==EdgeKind.Bottom){
                foreach(var (bar,input) in bottomInputs){
                    if(input==target&&Win32.GetWindowRect(bar,out var indicator)){bounds=indicator;break;}
                }
            }else bounds.Bottom=bounds.Top+Math.Max(1,Math.Min(bounds.Height,(int)Math.Round(5*Win32.Scale(new(bounds.Left,bounds.Top)))));
            double scale=Win32.Scale(new(bounds.Left,bounds.Top));
            var (dx,dy)=Core.GestureGeometry.EdgeHintInward((int)edge,(int)Math.Round(14*scale),pulse.Motion);
            var visual=new Win32.RECT{Left=bounds.Left+dx,Top=bounds.Top+dy,Right=bounds.Right+dx,Bottom=bounds.Bottom+dy};
            if(compatHintBounds[i].Left!=visual.Left||compatHintBounds[i].Top!=visual.Top||compatHintBounds[i].Width!=visual.Width||compatHintBounds[i].Height!=visual.Height){
                Win32.SetWindowPos(hint,0,visual.Left,visual.Top,visual.Width,visual.Height,0x14);
                RoundRegion(hint,visual.Width,visual.Height,scale);compatHintBounds[i]=visual;
            }
            SetLayeredWindowAttributes(hint,0,(byte)Math.Clamp(Math.Round(128*pulse.Opacity),1,128),2);
            if(!Win32.IsWindowVisible(hint))Win32.ShowWindow(hint,4);
        }
    }
    private void Cancel() { indicatorEpoch.Invalidate();tapTimer.Stop();taps.Reset();bool notify=revealing&&!(kind==EdgeKind.Bottom&&bottomIndicatorUp);tracking=revealing=horizontal=bottomIndicatorUp=false;gestureWindow=0;if(notify)Swipe?.Invoke(new(kind,EdgePhase.Cancel,start,lastDistance,0)); }
    internal void ForwardTopRight(uint message,nuint w,nint l)
    {
        if(disposed||appearanceWork.Closed||DesktopVisibility.Locked){if(tracking)Cancel();return;}
        uint id=(uint)w&0xffff;
        if(message==0x24c){EndTopPanel(TopInput.Pointer,id,true);if(kind==EdgeKind.TopRight&&Core.GestureGeometry.IsTrackedPointer(tracking,pointer,id))Cancel();return;}
        bool hasPointer=Win32.GetPointerInfo(id,out var info);
        if(TopContactMatches(TopInput.Pointer,id)){
            HandleTopPointer(EdgeKind.TopRight,message,id,hasPointer?info.ptPixelLocation:null,hasPointer?info.pointerFlags:0);return;
        }
        if(!Enabled(EdgeKind.TopRight)||!hasPointer)return;
        foreach(var (h,edge) in windows)if(edge==EdgeKind.TopRight&&Win32.GetWindowRect(h,out var rect)&&info.ptPixelLocation.X>=rect.Left&&info.ptPixelLocation.X<rect.Right&&info.ptPixelLocation.Y>=rect.Top&&info.ptPixelLocation.Y<rect.Bottom){
            if(Compatibility&&info.pointerType==2)HandleTopPointer(edge,message,id,info.ptPixelLocation,info.pointerFlags);
            else ProcessPoint(h,message,(uint)w&0xffff,info.ptPixelLocation,info.pointerFlags);
            return;
        }
        if(tracking&&kind==EdgeKind.TopRight)foreach(var (h,edge) in windows)if(edge==EdgeKind.TopRight){ProcessPoint(h,message,(uint)w&0xffff,info.ptPixelLocation,info.pointerFlags);return;}
    }
    internal async Task CheckBottomIndicatorAsync()
    {
        ShowBottomIndicator();CheckHitAreas();if(visualWindows.Count==0||visualWindows.Any(h=>(WindowStyle(h,-16).ToInt64()&0x10000000)==0))throw new InvalidOperationException("指示器没有显示。");await Task.Delay(3300);if(visualWindows.Any(h=>(WindowStyle(h,-16).ToInt64()&0x10000000)!=0)||(!Compatibility&&bottomInputs.Values.Any(h=>(WindowStyle(h,-16).ToInt64()&0x10000000)!=0)))throw new InvalidOperationException("指示器或触摸范围未在 3 秒后隐藏。");
    }
    internal void CheckHitAreas()
    {
        if(Compatibility){
            foreach(var (h,edge) in windows){
                if(edge is not (EdgeKind.Left or EdgeKind.Right))continue;
                if(!Win32.GetWindowRect(h,out var actual))throw new InvalidOperationException("找不到兼容模式触发条。");
                var screen=Win32.Monitor(new(actual.Left+actual.Width/2,actual.Top+actual.Height/2)).rcMonitor;
                double scale=Win32.Scale(new(screen.Left,screen.Top));
                int depth=(int)Math.Ceiling(Core.EdgeTolerance.Pixels(scale,screen.Width,screen.Height));
                var expect=(edge==EdgeKind.Left?screen.Left:screen.Right-depth,screen.Top,depth,screen.Height);
                if((actual.Left,actual.Top,actual.Width,actual.Height)!=expect)throw new InvalidOperationException($"{edge}: 兼容模式触发条没有紧贴屏幕边缘。");
            }
            foreach(var (visual,input) in bottomInputs){
                if(!bars.TryGetValue(visual,out var data)||!Win32.GetWindowRect(input,out var target)||
                    (target.Left,target.Top,target.Width,target.Height)!=CompatibilityBottomBounds(data))
                    throw new InvalidOperationException("兼容模式底部触发区没有贴合指示器。");
            }
            return;
        }
        foreach(var (visual,input) in bottomInputs){Win32.GetWindowRect(visual,out var bar);Win32.GetWindowRect(input,out var target);if(target.Top>bar.Top||target.Bottom<bar.Bottom)throw new InvalidOperationException("底部手势范围没有覆盖指示器。");}
    }
    internal void CheckTopConfiguration()
    {
        foreach(var (h,area) in topInputs){
            Win32.GetWindowRect(h,out var rect);
            if(rect.Top!=area.Screen.Top+(int)Math.Round(24*area.Scale)||rect.Height!=Math.Max(8,(int)Math.Ceiling(12*area.Scale))||rect.Width!=Math.Max(1,area.Screen.Width/3)||!GetLayeredWindowAttributes(h,out _,out byte alpha,out _)||alpha!=TopAlpha)
                throw new InvalidOperationException("Top strip dimensions or opacity did not update.");
        }
    }
    internal void ConfigureDiagnostic(EdgeKind edge,int inset,int height,byte alpha)
    {
        if(!Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--edge-diagnostics"))throw new InvalidOperationException();
        foreach(var (h,k) in windows)if(k==edge){Win32.GetWindowRect(h,out var r);var screen=Win32.Monitor(new(r.Left,r.Top)).rcMonitor;Win32.SetWindowPos(h,-1,r.Left,screen.Top+inset,r.Width,height,0x10);SetLayeredWindowAttributes(h,0,alpha,2);}
    }
    internal Win32.POINT TestPoint(EdgeKind edge,Win32.POINT monitorPoint)
    {
        var screen=Win32.Monitor(monitorPoint).rcMonitor;
        if(edge==EdgeKind.Bottom&&!Compatibility)foreach(var (visual,_) in bottomInputs){Win32.GetWindowRect(visual,out var r);if(r.Left>=screen.Left&&r.Right<=screen.Right)return new((r.Left+r.Right)/2,(r.Top+r.Bottom)/2);}
        foreach(var (h,kind) in windows)if(kind==edge){Win32.GetWindowRect(h,out var r);if(r.Left>=screen.Left&&r.Right<=screen.Right&&r.Top>=screen.Top&&r.Bottom<=screen.Bottom){var point=new Win32.POINT((r.Left+r.Right)/2,(r.Top+r.Bottom)/2);Trace($"Test {edge}: h={h},point={point.X},{point.Y},hit={HitDescription(point)},style={WindowStyle(h,-20):X},normal={WindowStyle(h,-16):X},enabled={Enabled(edge)}");return point;}}
        throw new InvalidOperationException("找不到边缘手势测试入口。");
    }
    private nint Procedure(nint h, uint msg, nuint wp, nint lp)
    {
        if(disposed||appearanceWork.Closed)return Win32.DefWindowProc(h,msg,wp,lp);
        if(h==rawTopWindow&&msg==0xff){
            var top=!rawPassiveOnlyTopology&&rawTopWanted&&RawTopLive?rawTopCallback:null;
            int? result=null;
            if(PassiveRawLive&&!passiveDecoderMissing&&passiveCallback!=null){
                try{result=TT_RawTopConsumeV2(h,lp,top,passiveCallback);}
                catch(EntryPointNotFoundException){passiveDecoderMissing=true;passiveGlobal?.Reset();}
            }
            if(top!=null){
                if((rawTopReportStages&1)==0){rawTopReportStages|=1;TouchAssistant.Services.Diagnostics.Edge("Top Raw WM_INPUT received");}
                int code=result??TT_RawTopConsumeV1(h,lp,top);
                uint bit=1u<<Math.Clamp(24+code,1,29);
                if((rawTopReportStages&bit)==0){rawTopReportStages|=bit;TouchAssistant.Services.Diagnostics.Edge($"Top Raw report stage={code}");}
            }
            return Win32.DefWindowProc(h,msg,wp,lp);
        }
        if(h==rawTopWindow&&msg==0xfe){
            passiveSawFrame=false;passiveGlobal?.Reset();StopTopPanel(TopInput.Raw);TT_RawTopResetV1(h);lastTopActivation=null;rawTopSwipe=null;rawTopPosition=null;rawTopLastPositionLog=0;rawTopCalibration.Reset();rawTopContactRotation=0;rawTopEpoch++;rawTopSeen=rawTopActivated=rawTopNearLogged=false;rawTopReportStages=0;dispatch.TryEnqueue(Update);
            return 0;
        }
        // The decorative indicator/hint windows must never take touch input away
        // from the actual small input window underneath them.
        if(msg==0x84&&!windows.ContainsKey(h))return -1;
        if(traceEnabled&&msg==0x84){var hit=Win32.DefWindowProc(h,msg,wp,lp);Trace($"HitTest {windows.GetValueOrDefault(h)} result={hit} point={lp:X}");return hit;}
        if(traceEnabled && (msg is >=0x240 and <=0x24f || msg is 0x201 or 0x202 or 0xa1 or 0xa2)){GetCurrentInputMessageSource(out var source);Trace($"Message {msg:X} edge={windows.GetValueOrDefault(h)} source={source.Device}/{source.Origin} wp={wp:X}");}
        if(msg is 0x246 or 0x247 or 0x24c or 0x119)Observe($"Message={msg:X}; Edge={windows.GetValueOrDefault(h)}; Pointer={(uint)wp&0xffff}");
        if (msg is 0x21 or 0x24B) return 3;
        if (msg == 0x20) { Win32.SetCursor(Win32.ArrowCursor); return 1; }
        // Side gesture overlays must not eat mouse hit-tests: games and remote
        // desktop windows need the pointer at the screen edge. Touch/pen still
        // go through the WM_POINTER path below.
        // An unavailable input source is not proof of mouse input. Let the native
        // hit test accept touch; real mouse passthrough is handled by MousePassthrough.
        if (sideMouse.TryGetValue(h, out var mouseRelay) && mouseRelay.Handle(msg, wp, lp)) return 0;
        // Side windows relay real mouse messages; the bottom uses MousePassthrough. Returning
        // HTTRANSPARENT here also rejects compatibility hit tests for touch.
        if(msg is 0x7e or 0x2e0){passiveGlobal?.CancelForDisplayChange();if(!rebuilding&&!rebuildQueued){rebuildQueued=true;if(!dispatch.TryEnqueue(()=>{rebuildQueued=false;Rebuild();}))rebuildQueued=false;}}
        bool compatibilityTop=Compatibility&&(windows.GetValueOrDefault(h) is EdgeKind.TopLeft or EdgeKind.TopRight);
        if (msg==0x240){
            bool pointerOnly=compatibilityTop;
            if(pointerOnly)Observe("Unexpected WM_TOUCH ignored on compatibility top pointer route");
            TouchMessages.Read(wp,lp,(id,flags,p)=>{
                if(!pointerOnly)ProcessPoint(h,(flags&2)!=0?0x246u:(flags&4)!=0?0x247u:0x245u,id,p,0);
            });
            return 0;
        }
        if (msg is 0x245 or 0x246 or 0x247)
        {
            uint id = (uint)wp & 0xffff;
            bool hasPointer=Win32.GetPointerInfo(id,out var info);
            if(msg==0x246&&Compatibility&&(windows.GetValueOrDefault(h) is EdgeKind.TopLeft or EdgeKind.TopRight))
                TouchAssistant.Services.Diagnostics.Edge($"Top InputDown edge={windows[h]} pointerInfo={hasPointer} acceptedType={hasPointer&&(info.pointerType is 2 or 3)}");
            // The owned strip can receive the real pointer-down immediately.
            // This is independent of Windows touch-to-mouse promotion.
            if(compatibilityTop&&(hasPointer&&info.pointerType==2||TopContactMatches(TopInput.Pointer,id))){
                HandleTopPointer(windows[h],msg,id,hasPointer?info.ptPixelLocation:null,hasPointer?info.pointerFlags:0);
                return 0;
            }
            if (hasPointer && info.pointerType is 2 or 3)
            {
                ProcessPoint(h,msg,id,info.ptPixelLocation,info.pointerFlags);
                return 0;
            }
        }
        if(msg==0x24c&&compatibilityTop)EndTopPanel(TopInput.Pointer,(uint)wp&0xffff,true);
        if (msg == 0x24c && tracking){
            bool topPointer=Compatibility&&(kind is EdgeKind.TopLeft or EdgeKind.TopRight);
            if(!topPointer||Core.GestureGeometry.IsTrackedPointer(tracking,pointer,(uint)wp&0xffff)){
                Trace($"CaptureLost {kind}");
                TouchAssistant.Services.Diagnostics.Edge($"Side Cancel edge={kind} captureLost=true");
                Cancel();
            }
        }
        return Win32.DefWindowProc(h, msg, wp, lp);
    }
    private void ProcessPoint(nint h,uint msg,uint id,Win32.POINT point,uint flags)
    {
        if(disposed||appearanceWork.Closed||!windows.ContainsKey(h))return;
        if(DesktopVisibility.Locked||TabletRuntime.Paused||((msg is 0x246 or 0x247)&&!InputDesktopState.CanInteract())){Cancel();return;}
        if(msg is 0x246 or 0x247)Observe($"Contact={msg:X}; Edge={windows.GetValueOrDefault(h)}; Id={id}; Point={point.X},{point.Y}; Tracking={tracking}; Compatibility={Compatibility}; Global={globalTop}; Enabled={Enabled(windows.GetValueOrDefault(h))}");
        if(msg==0x246&&Compatibility&&windows.GetValueOrDefault(h) is EdgeKind.Left or EdgeKind.Right){
            var side=windows[h];
            var top=side==EdgeKind.Right?EdgeKind.TopRight:EdgeKind.TopLeft;
            bool shared=windows.Any(pair=>pair.Value==top&&Enabled(top)&&Win32.IsWindowVisible(pair.Key)&&Win32.GetWindowRect(pair.Key,out var r)&&
                point.X>=r.Left&&point.X<r.Right&&point.Y>=r.Top&&point.Y<r.Bottom);
            if(shared)TouchAssistant.Services.Diagnostics.Edge($"Top overlap-down routed to {side}");
        }
        if(globalTop&&!Compatibility&&!bottomInputs.Values.Contains(h)){if(msg==0x246)Observe("Ignored: global path owns edge");return;}
                if (msg == 0x246 && !tracking && windows.TryGetValue(h, out kind) && Enabled(kind))
                {
                    indicatorEpoch.Invalidate();pointer=id;gestureWindow=h;start=point;downTime=lastTime=Environment.TickCount64;travel=0;tapTimer.Stop();lastDistance=velocity=0;tracking=true;
                    if(kind==EdgeKind.Bottom){
                        bool bound=Bound(EdgeKind.Bottom);
                        bottomIndicatorUp=!bound||(Compatibility&&Core.GestureGeometry.BottomIndicatorOwnsUp(bound,IndicatorCanRun("Up"),NearBottomIndicator(h,point)));
                        indicatorHide.Stop();ShowBottomIndicatorForTouch();
                    }else bottomIndicatorUp=false;
                    revealing=horizontal=false;Trace($"Down {kind} {start.X},{start.Y}");TouchAssistant.Services.Diagnostics.Edge($"Side Down edge={kind} enabled={Enabled(kind)} dpi={Win32.Scale(point):F2}");
                }
                else if (tracking && id == pointer && (kind!=EdgeKind.Bottom||gestureWindow==h))
                {
                    if ((flags & 0x8000) != 0) { Cancel(); return; }
                    double scale = Win32.Scale(start), dx = (point.X - start.X) / scale, dy = (point.Y - start.Y) / scale;
                    travel=Math.Max(travel,Math.Max(Math.Abs(dx),Math.Abs(dy)));
                    if(travel>10){tapTimer.Stop();taps.Reset();}
                    double distance = Core.GestureGeometry.EdgeDistance((int)kind,dx,dy);
                    if (!revealing && !horizontal && kind == EdgeKind.Bottom && Math.Abs(dx) > 14 && Math.Abs(dx) > Math.Abs(dy) * 1.3) horizontal = true;
                    bool directed = kind is EdgeKind.Left or EdgeKind.Right ? distance > Math.Abs(dy) : distance > Math.Abs(dx);
                    bool indicatorOnly=kind==EdgeKind.Bottom&&bottomIndicatorUp;
                    if (!horizontal && !revealing && distance > (Compatibility&&(kind is EdgeKind.TopLeft or EdgeKind.TopRight)?3:6) && directed)
                    { if(!InputDesktopState.CanInteract()){Cancel();return;}revealing = true;Trace($"Begin {kind}");TouchAssistant.Services.Diagnostics.Edge($"Side Begin edge={kind}"); if(!indicatorOnly)Swipe?.Invoke(new(kind, EdgePhase.Begin, start, 0, 0)); }
                    if(!tracking||disposed||appearanceWork.Closed)return;
                    long now = Environment.TickCount64; long dt = now - lastTime;
                    if (dt > 0 && (msg != 0x247 || Math.Abs(distance - lastDistance) > .5 || dt > 120)) velocity = (distance - lastDistance) / dt;
                    lastTime = now; lastDistance = distance;
                    if (revealing&&!indicatorOnly) Swipe?.Invoke(new(kind, EdgePhase.Update, start, distance, velocity));
                    if(!tracking||disposed||appearanceWork.Closed)return;
                    if (msg == 0x247)
                    {
                        Trace($"Up {kind} distance={distance} revealing={revealing} velocity={velocity}");TouchAssistant.Services.Diagnostics.Edge($"Side End edge={kind} distance={distance:F1} revealing={revealing}");
                        if (horizontal && Math.Abs(dx) >= 54){string key=dx>0?"Right":"Left";if(IndicatorCanRun(key))IndicatorAction?.Invoke(key,start);}
                        else if (indicatorOnly&&revealing){if(distance>=12&&IndicatorCanRun("Up"))IndicatorAction?.Invoke("Up",start);}
                        else if (revealing) Swipe?.Invoke(new(kind, EdgePhase.End, start, distance, velocity){CompatibilityTopRight=Compatibility&&kind==EdgeKind.TopRight});
                        else if(kind==EdgeKind.Bottom&&!horizontal&&dy>=12&&dy>Math.Abs(dx)*1.3){if(IndicatorCanRun("Down"))IndicatorAction?.Invoke("Down",start);}
                        else if(kind==EdgeKind.Bottom&&IndicatorEnabled&&travel<=10&&now-downTime<=500){
                            double dpi=Win32.Scale(start);
                            if(taps.Pending&&!taps.CanCombine(now,start.X/dpi,start.Y/dpi)){
                                taps.Reset();IndicatorAction?.Invoke("Tap",tapOrigin);
                            }
                            tapOrigin=start;
                            if(taps.Tap(now,start.X/dpi,start.Y/dpi,(int)GetDoubleClickTime()) is {} gesture)IndicatorAction?.Invoke(gesture,start);
                            else tapTimer.Start();
                        }else {taps.Reset();tapTimer.Stop();}

                        tracking = revealing = horizontal = bottomIndicatorUp = false;gestureWindow=0;
                        if(indicatorVisible&&!indicatorSuppressed&&!disposed){refreshBars.Stop();refreshBars.Start();}
                    }
                }
    }
    public void Dispose() { if(disposed)return;StopRawTop();passiveGlobal?.Dispose();passiveGlobal=null;if(rawTopSink!=0){Win32.DestroyWindow(rawTopSink);rawTopSink=0;}disposed=true;indicatorEpoch.Close();DesktopVisibility.Changed-=DesktopChanged;MousePassthrough.RealMouseActivity-=MouseActivity;compatBlink.Dispose();StopBarGeometry();refreshBars.Dispose();indicatorHide.Dispose();tapTimer.Dispose();foreach(var h in compatHints){DesktopVisibility.ForgetWindow(h);Win32.DestroyWindow(h);}compatHints.Clear();compatHintBounds.Clear();observeTimer?.Dispose(); OverlayOrder.ForegroundChanged-=ForegroundChanged;foreach(var relay in sideMouse.Values)relay.Dispose();sideMouse.Clear();foreach(var pass in mousePass)pass.Dispose();mousePass.Clear(); store.Changed -= Update;TabletRuntime.Changed-=PostureChanged; Cancel();IndicatorAction=null;Swipe=null; foreach (var h in windows.Keys.Concat(visualWindows).ToArray()) { inputWindows.TryRemove(h,out _);OverlayOrder.Remove(h); Win32.DestroyWindow(h); } windows.Clear(); visualWindows.Clear(); bars.Clear(); bottomInputs.Clear(); appearance.Clear(); topInputs.Clear(); }
}



