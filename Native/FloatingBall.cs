using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
using TouchAssistant.Core;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

internal sealed class FloatingBall : IDisposable
{
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    private static void StartupProbe(string stage)=>DebugMemorySample?.Invoke("ball: "+stage);
#endif
    private readonly SettingsStore store;
#if HYBRID_ACCEPTANCE_ONLY
    // Presentation-only mode shares the original pixel renderer and animation.
    // It never acquires global input ownership or writes configuration.
    private readonly bool presentationOnly;
    private readonly PresentationTouchWindow? presentationTouch;
#endif
    private readonly string windowClass;
#if HYBRID_ACCEPTANCE_ONLY
    private readonly Action? presentationAbort;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    // Leased role glass is only compiled for the isolated test host.
    private OriginalGlassBridge? glass;
    private nint glassOriginalStyle,glassMonitor;
    private int glassSize;
    private bool glassWheelCanvas;
    private byte[]? glassForeground;
    private (int Size,double Scale,double Progress,int Selected,bool Outline,double PressScale)? glassForegroundKey;
    private void ClearGlassForeground(){glassForeground=null;glassForegroundKey=null;}
    private bool glassReady,glassFailed,glassChanging;
    private bool glassDisabled,sharedPrepared,sharedAccepted;
    private BallPresentationSession? glassLease;
    private BallGlassStyle glassStyle;
    private OverlayTimer? glassFirstFrame;
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="GetWindowLongPtrW",SetLastError=true)]
    private static extern nint ReadStyle(nint hwnd,int index);
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="SetWindowLongPtrW",SetLastError=true)]
    private static extern nint WriteStyle(nint hwnd,int index,nint value);
    [System.Runtime.InteropServices.DllImport("gdi32")]
    private static extern nint CreateEllipticRgn(int l,int t,int r,int b);
    [System.Runtime.InteropServices.DllImport("user32")]
    private static extern int SetWindowRgn(nint hwnd,nint region,bool redraw);
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private bool RoleGlassTouchReady
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return !glassFailed&&!glassChanging&&(glass==null||glassReady);
#else
            return true;
#endif
        }
    }
    [System.Runtime.InteropServices.DllImport("user32",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
    private static extern bool UnregisterClass(string name,nint module);
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private System.Collections.Generic.List<GestureAction> VisualGestures=>presentationOnly?store.Value.Gestures:ApplicationBindings.BallGestures(store.Value);
#else
    private System.Collections.Generic.List<GestureAction> VisualGestures=>ApplicationBindings.BallGestures(store.Value);
#endif
    private readonly SummonAnimation summon;
    internal void PlaySummon()=>summon.Start();
    private readonly Win32.WndProc wndProc;
    private readonly OverlayTimer hold, tap, idle, animation, displayChange;
    private Win32.RECT lastArea;
    private nint lastMonitor;
    private double lastScale;
    private TaskCompletionSource? visibilityCompletion;
    private OutsideTouchShield? wheelShield;
    private WheelBackdrop? wheelBackdrop;
    private CenterHint? centerHint;
    private readonly ShakeDetector shake=new();
    private nint hwnd; private bool disposed;
    internal bool IsPresented=>!disposed&&Win32.IsWindowVisible(hwnd);
    private readonly MousePassthrough? mousePassthrough;
    private Win32.POINT center, start, last, directionOrigin;
    private Win32.POINT? wheelAnchor;
    private double scale = 1, vx, vy;
    private long lastTime;
    private readonly TwoFingerDrag twoFinger=new();
    private uint pointerId;
    private bool pressed, moving, wheel, isIdle, hidden, armedMove, mousePointer;
    private bool gestureConsumed, heldWheel;
    private readonly string[] customIconPaths=new string[8];
    private readonly Bitmap?[] customIcons = new Bitmap?[8];
    private int selected = -1, taps;
    private int grabOffsetX, grabOffsetY;
    private double visibility = 1, visibilityTarget = 1, fadeOffset, wheelProgress;
    private double pressScale = 1, ballOpacity = 1;
    private string? settingsStamp;
    private BallAppearance appearance=null!;
    private BallAppearance ResolveAppearance()
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly)return store.Value.AppearanceForBall(null);
#endif
        return store.Value.AppearanceForBall(ApplicationBindings.BallProfile(store.Value));
    }
#if HYBRID_ACCEPTANCE_ONLY
    private string? lastVisual;
#else
    private VisualFrameGate<BallRasterKey> frame;
#endif
    private void InvalidateVisual(){
#if HYBRID_ACCEPTANCE_ONLY
        lastVisual=null;
#else
        frame.Invalidate();
#endif
    }
    private const int Extent = 168;
    internal event Action<BallActionId>? Trigger;
    internal event Action<BallActionId>? GamepadTrigger;
    public event Action? WheelVisibilityChanged;
    readonly GamepadMenuSelection gamepadMenu=new();
    readonly GamepadCenterTaps centerTaps=new();
    readonly OverlayTimer gamepadCenterTimer;
    bool gamepadCenterEnabled;
    bool reportedWheel,externalWheel,externalWasHidden;
    internal bool? ExternalConfirmWithA {get;set;}
    public long WheelSession {get;private set;}
    public bool IsWheelOpen=>wheel&&!hidden;
    internal bool CapturesUnselectedXboxWheelA=>gamepadCenterEnabled&&IsWheelOpen&&selected<0;
    public void NavigateGamepad(int direction,uint pressed,uint held=0){
#if HYBRID_ACCEPTANCE_ONLY
        if(disposed||presentationOnly||!IsWheelOpen)return;
#else
        if(disposed||!IsWheelOpen)return;
#endif
        if(GamepadCenterTaps.MapsToCenter(gamepadCenterEnabled,direction,selected,pressed)){
            bool wasHeld=centerTaps.IsHeld;
            var centerAction=centerTaps.Press(Environment.TickCount64,(int)Math.Max(1,appearance.HoldSeconds*1000));
            if(centerAction!=BallActionId.None){CommitGamepadCenterAction(centerAction);return;}
            if(!wasHeld&&centerTaps.IsHeld){
                // Start with the same one-frame easing step as a real press,
                // so very quick A taps still have visible feedback.
                pressScale=GestureGeometry.Ease(pressScale,1.08,.24,.001);
                animation.Start();Render();
            }
            ArmGamepadCenterTimer();return;
        }
        if(direction>=0||(pressed&0x2000)!=0)ClearGamepadCenterTaps();
        else if(centerTaps.IsHeld&&(held&0x1000)==0){
            var centerAction=centerTaps.Release(Environment.TickCount64,(int)Win32.GetDoubleClickTime());
            animation.Start();
            if(centerAction!=BallActionId.None)CommitGamepadCenterAction(centerAction);
            else ArmGamepadCenterTimer();
            return;
        }
        int action=gamepadMenu.Feed(direction,pressed,ExternalConfirmWithA??store.Value.WheelConfirmWithA);
        if(action==-2){CloseWheel();return;}
        if(direction>=0){Select(direction);Render();}
        if(BallActions.FromDirection(action) is var directionAction&&directionAction!=BallActionId.None){CloseWheel();GamepadTrigger?.Invoke(directionAction);}
    }
    private void ClearGamepadCenterTaps(){
        bool wasHeld=centerTaps.IsHeld;centerTaps.Reset();gamepadCenterTimer.Stop();
        if(wasHeld&&!disposed)animation.Start();
    }
    internal void CancelGamepadCenterInput(){if(!disposed)ClearGamepadCenterTaps();}
    private void DisableGamepadCenter(){gamepadCenterEnabled=false;ClearGamepadCenterTaps();}
    private void ArmGamepadCenterTimer(){
        if(centerTaps.Deadline is not long due)return;
        gamepadCenterTimer.Stop();
        gamepadCenterTimer.Interval=TimeSpan.FromMilliseconds(Math.Max(1,due-Environment.TickCount64));
        gamepadCenterTimer.Start();
    }
    private void GamepadCenterTimerTick(){
        var action=centerTaps.TakeDue(Environment.TickCount64);
        if(action!=BallActionId.None)CommitGamepadCenterAction(action);
        else ArmGamepadCenterTimer();
    }
    private void CommitGamepadCenterAction(BallActionId action){
        if(disposed)return;
        animation.Start();
        if(!gamepadCenterEnabled||!IsWheelOpen||selected>=0||DesktopVisibility.Locked||TabletRuntime.Paused){
            ClearGamepadCenterTaps();return;
        }
        CloseWheel();
        GamepadTrigger?.Invoke(action);
    }
    public Win32.POINT Center => center;
#if HYBRID_ACCEPTANCE_ONLY
    public FloatingBall(SettingsStore settings,bool presentationOnly=false,Action<uint,int,int>? presentationPointer=null,Action? presentationAbort=null)
#else
    public FloatingBall(SettingsStore settings)
#endif
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationPointer!=null&&(!presentationOnly||presentationAbort==null))throw new ArgumentException("Interactive presentation requires isolated callbacks.");
        this.presentationAbort=presentationAbort;
        if(presentationPointer!=null)presentationTouch=new(presentationPointer,presentationAbort!,()=>!hidden&&RoleGlassTouchReady,PresentationHit);
        this.presentationOnly=presentationOnly;windowClass=presentationOnly?"TouchToys.Ball.Presentation."+Guid.NewGuid().ToString("N"):"TouchAssistant.Ball";
#else
        windowClass="TouchAssistant.Ball";
#endif
        summon=new(Render,true);store = settings; appearance=ResolveAppearance(); wndProc = WindowProc;
#if DEBUG
        StartupProbe("state and summon timer");
#endif
        var wc = new Win32.WNDCLASS { lpfnWndProc = wndProc, hInstance = Win32.GetModuleHandle(null), hCursor = Win32.ArrowCursor, lpszClassName = windowClass };
        Win32.RegisterClass(ref wc);
#if DEBUG
        StartupProbe("window class");
#endif
#if HYBRID_ACCEPTANCE_ONLY
        hwnd = Win32.CreateWindowEx(presentationOnly&&presentationPointer==null?0x080800A8u:0x08080088u, wc.lpszClassName, presentationOnly?"TouchToys Native TEST - Ball presentation":"TouchToys", 0x80000000, 0, 0, 1, 1, 0, 0, wc.hInstance, 0);
#else
        hwnd = Win32.CreateWindowEx(0x08080088u, wc.lpszClassName, "TouchToys", 0x80000000, 0, 0, 1, 1, 0, 0, wc.hInstance, 0);
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(hwnd==0){if(presentationOnly)UnregisterClass(windowClass,wc.hInstance);summon.Dispose();throw new InvalidOperationException("Floating ball window creation failed.");}
#else
        if(hwnd==0){summon.Dispose();throw new InvalidOperationException("Floating ball window creation failed.");}
#endif
        Win32.SuppressFeedback(hwnd);
#if DEBUG
        StartupProbe("native window");
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly){OverlayOrder.Register(hwnd);mousePassthrough = new MousePassthrough(hwnd, () => !appearance.MouseEnabled && !pressed);}
#else
        OverlayOrder.Register(hwnd);mousePassthrough = new MousePassthrough(hwnd, () => !appearance.MouseEnabled && !pressed);
#endif
        UI.AccentTheme.Changed += AccentChanged;
#if DEBUG
        StartupProbe("overlay registration and theme subscription");
#endif
        var queue = DispatcherQueue.GetForCurrentThread();
        hold = new OverlayTimer(queue); hold.IsRepeating = false; hold.Tick += (_, _) => { if (pressed && !wheel && !gestureConsumed) { gestureConsumed = true; taps = 0; tap?.Stop(); Trigger?.Invoke(BallActionId.Hold); heldWheel = wheel; Render(); } };
        tap = new OverlayTimer(queue); tap.IsRepeating = false; tap.Tick += (_, _) => { int n = taps; taps = 0; if (n > 0) Trigger?.Invoke(BallActions.FromTapCount(n)); };
        gamepadCenterTimer=new OverlayTimer(queue);gamepadCenterTimer.IsRepeating=false;gamepadCenterTimer.Tick+=(_,_)=>GamepadCenterTimerTick();
        idle = new OverlayTimer(queue); idle.IsRepeating = false; idle.Tick += (_, _) => { if (!pressed && !wheel) { isIdle = true; animation?.Start(); } };
        animation = new OverlayTimer(queue); animation.Interval = TimeSpan.FromMilliseconds(16); animation.Tick += Animate;
        displayChange = new OverlayTimer(queue); displayChange.IsRepeating = false; displayChange.Interval = TimeSpan.FromMilliseconds(180); displayChange.Tick += (_, _) => RemapDisplay();
#if DEBUG
        StartupProbe("five timers created");
#endif
        center = store.Value.BallX is int x && store.Value.BallY is int y ? new(x, y) : DefaultPosition();
                try{
            Constrain(); ballOpacity=appearance.Opacity;
#if DEBUG
            StartupProbe("geometry initialized");
#endif
            store.Changed+=StoreSettingsChanged;
#if HYBRID_ACCEPTANCE_ONLY
            if(!presentationOnly)OverlayOrder.ForegroundChanged+=OnForegroundChanged;
#else
            OverlayOrder.ForegroundChanged+=OnForegroundChanged;
#endif
#if HYBRID_ACCEPTANCE_ONLY
            OnSettings();Render();
            if(!presentationOnly){Win32.ShowWindow(hwnd,4);Wake();}
            else{hidden=true;visibility=visibilityTarget=0;idle.Stop();animation.Stop();}
#else
            // Do not paint/show a disabled ball just to hide it in App startup.
            // Keep geometry, binding icons and external wheel behavior ready.
            hidden=!TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled)||TabletRuntime.Paused;
            visibility=visibilityTarget=hidden?0:1;
#if DEBUG
            StartupProbe("before settings preparation");
#endif
            OnSettings(prepareOnly:hidden);
#if DEBUG
            StartupProbe("settings prepared");
#endif
            if(!hidden){Win32.ShowWindow(hwnd,4);Wake();}
#if DEBUG
            StartupProbe("constructor complete");
#endif
#endif
        }catch{Dispose();throw;}
    }
    private Win32.POINT DefaultPosition()
    {
        var origin = new Win32.POINT(0, 0); var area = Win32.Monitor(origin).rcMonitor; double dpi = Win32.Scale(origin) * appearance.Size / 58;
        return new((area.Left + area.Right) / 2, (area.Top + area.Bottom) / 2);
    }
#if HYBRID_ACCEPTANCE_ONLY
    private bool nativeVisualState;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private void FailGlass(){
        if(disposed||glassFailed)return;
        glassFailed=true;glassReady=false;glassFirstFrame?.Stop();
        if(hwnd!=0)Win32.ShowWindow(hwnd,0);
        presentationAbort?.Invoke();
    }
    private bool SetGlassStyle(nint style){
        System.Runtime.InteropServices.Marshal.SetLastPInvokeError(0);
        nint before=WriteStyle(hwnd,-20,style);
        return (before!=0||System.Runtime.InteropServices.Marshal.GetLastPInvokeError()==0)&&ReadStyle(hwnd,-20)==style&&Win32.SetWindowPos(hwnd,0,0,0,0,0,0x37);
    }
    private bool Region(float radius){
        int mid=glassSize/2,extent=Math.Max(1,(int)Math.Ceiling(radius));
        nint region;
        if(glassWheelCanvas&&wheelProgress>0){
            using var body=new GraphicsPath();body.AddEllipse(mid-extent,mid-extent,extent*2,extent*2);
            using var combined=new System.Drawing.Region(body);
            using var transform=new Matrix();transform.Translate(glassSize/2f,glassSize/2f);
            float grow=(float)(scale*(.62+.38*wheelProgress));transform.Scale(grow,grow);
            for(int i=0;i<8;i++){using var sector=WheelDrawing.SectorPath(i);sector.Transform(transform);combined.Union(sector);}
            using var scratch=new Bitmap(1,1);using var graphics=Graphics.FromImage(scratch);
            region=combined.GetHrgn(graphics);
        }else region=CreateEllipticRgn(mid-extent,mid-extent,mid+extent,mid+extent);
        if(region==0)return false;
        if(SetWindowRgn(hwnd,region,true)!=0)return true;
        Win32.DeleteObject(region);return false;
    }
    private bool GlassGeometry(out int size,out nint monitor,bool preferWheel=true){
        monitor=Win32.MonitorFromPoint(center,2);size=0;
        if(monitor==0)return false;
        var work=Win32.Monitor(center).rcMonitor;
        bool Fits(int n){
            if(n<1||n>2048)return false;
            int x=center.X-n/2,y=center.Y-n/2+(int)fadeOffset;
            return x>=work.Left&&y>=work.Top&&(long)x+n<=work.Right&&(long)y+n<=work.Bottom;
        }
        int full=(int)Math.Ceiling(232*scale),compact=(int)Math.Ceiling(80*scale);
        size=preferWheel&&Fits(full)?full:compact;
        return Fits(size);
    }
    private bool GlassPosition(){
        // Keep the expanded canvas until all physical contacts and closing
        // animation settle. Resize the same visible HWND, never change its
        // capture affinity or layered style for a supported same-monitor wheel.
        bool wantsWheel=wheel||wheelProgress>0;
        bool retain=glassWheelCanvas&&presentationTouch?.MidpointIdle!=true;
        if(!GlassGeometry(out int size,out nint monitor,wantsWheel||retain)||monitor!=glassMonitor)return false;
        bool full=size==(int)Math.Ceiling(232*scale);
        if((wantsWheel||retain)&&!full)return false;
        if(!Win32.SetWindowPos(hwnd,-1,center.X-size/2,center.Y-size/2+(int)fadeOffset,size,size,0x10))return false;
        glassSize=size;glassWheelCanvas=full;return true;
    }
    private (OriginalGlassBridge.Shape Shape,byte[]? Pixels,float HitRadius) GlassFrame(){
        float mid=glassSize/2f;
        var reveal=summon.Sample(25d/29);
        float radius=Math.Max(.05f,(float)(29*scale*pressScale*reveal.Outer));
        float opacity=(float)Math.Clamp(visibility*ballOpacity,0,1);
        float lo=mid-radius,hi=mid+radius;
        var shape=new OriginalGlassBridge.Shape{Left=lo,Top=lo,Right=hi,Bottom=hi,Radius=Math.Min(radius,(hi-lo)*.5f),Opacity=opacity};
        bool outline=appearance.MoveOutline&&(moving||armedMove);
        if(!outline&&wheelProgress<=0)ClearGlassForeground();
        else{
            var key=(glassSize,scale,wheelProgress,wheelProgress>0?selected:-1,outline,outline?pressScale:1);
            if(glassForegroundKey==key&&glassForeground!=null)
                return(shape,glassForeground,outline?Math.Max(radius,(float)(35*scale*pressScale)):radius);
            var bytes=new byte[checked(glassSize*glassSize*4)];
            using var bmp=new Bitmap(glassSize,glassSize,PixelFormat.Format32bppPArgb);
            using(var g=Graphics.FromImage(bmp)){
                g.SmoothingMode=SmoothingMode.AntiAlias;g.TranslateTransform(mid,mid);
                if(wheelProgress>0){
                    var saved=g.Save();float grow=(float)(scale*(.62+.38*wheelProgress));g.ScaleTransform(grow,grow);
                    WheelDrawing.Draw(g,VisualGestures,customIcons,selected,wheelProgress,store.Value,glassForeground:true);
                    g.Restore(saved);
                }
                if(outline){g.ScaleTransform((float)(scale*pressScale),(float)(scale*pressScale));DrawMoveOutline(g);}
            }
            var data=bmp.LockBits(new Rectangle(0,0,glassSize,glassSize),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
            try{
                for(int y=0;y<glassSize;y++)System.Runtime.InteropServices.Marshal.Copy(data.Scan0+y*data.Stride,bytes,y*glassSize*4,glassSize*4);
            }finally{bmp.UnlockBits(data);}
            glassForeground=bytes;glassForegroundKey=key;
        }
        return(shape,glassForeground,outline?Math.Max(radius,(float)(35*scale*pressScale)):radius);
    }
    // The reservation survives clean bridge shutdowns, but each attachment
    // requires a fresh native permit/ownership check in the same live lease.
    internal async Task<bool> TryPrepareSharedGlassAsync(BallPresentationSession lease){
        if(disposed||!presentationOnly||!hidden||hwnd==0||Win32.IsWindowVisible(hwnd)||glassLease!=null||!lease.Live)return lease.SharedUnavailable("hidden HWND or lease precondition");
        if(!GlassGeometry(out glassSize,out glassMonitor,false))return lease.SharedUnavailable("initial monitor geometry");
        glassOriginalStyle=ReadStyle(hwnd,-20);
        if((glassOriginalStyle&0x80000)==0){FailGlass();throw new InvalidOperationException("Shared Ball layered style missing.");}
        glassChanging=true;glassLease=lease;
        try{
            if(!SetGlassStyle(glassOriginalStyle&~(nint)0x80000)||!GlassPosition())throw new InvalidOperationException("Shared Ball HWND conversion failed.");
            var initial=GlassFrame();
            if(!Region(initial.HitRadius))throw new InvalidOperationException("Shared Ball region unavailable.");
            int prepared=OriginalGlassBridge.PrepareSharedWindow(hwnd);
            if(prepared<0)throw new InvalidOperationException("Shared Ball preparation uncertain.");
            if(prepared==0){if(!RestoreLayered())throw new InvalidOperationException("Shared Ball rollback failed.");glassLease=null;return lease.SharedUnavailable("bridge preparation: "+OriginalGlassBridge.SharedPreparationDetail);}
            sharedPrepared=true;
            var offer=await lease.AcquireSharedBackdropAsync();
            if(offer!=null)sharedAccepted=true;
            if(disposed||hwnd==0||glassFailed||!lease.Live){
                if(offer!=null)OriginalGlassBridge.DiscardSharedOffer(offer);
                if(!disposed&&hwnd!=0)FailGlass();
                return false;
            }
            if(offer==null){
                if(!RestoreLayered())throw new InvalidOperationException("Shared Ball rollback failed.");
                glassLease=null;return lease.SharedUnavailable("native broker refused shared offer");
            }
            glassStyle=offer.Style;
            var bridge=new OriginalGlassBridge(DispatcherQueue.GetForCurrentThread(),()=>lease.Live,FailGlass,()=>{glassReady=true;glassFirstFrame?.Stop();});
            glass=bridge;
            if(bridge.AttachShared(hwnd,lease.Grant.Token,lease.BackendPid,offer,initial.Shape,glassSize,glassSize,initial.Pixels)!=1)
                throw new InvalidOperationException("Shared Ball attachment failed.");
            EnsureGlassTimer();
            return true;
        }catch{FailGlass();throw;}
        finally{glassChanging=false;}
    }
    private void EnsureGlassTimer(){
        if(glassFirstFrame!=null)return;
        glassFirstFrame=new OverlayTimer(DispatcherQueue.GetForCurrentThread());
        glassFirstFrame.IsRepeating=false;glassFirstFrame.Interval=TimeSpan.FromSeconds(2);
        glassFirstFrame.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)FailGlass();};
    }
    internal bool TryPrepareGlass(BallPresentationSession lease,BallGlassStyle style){
        if(disposed||!presentationOnly||!hidden||hwnd==0||Win32.IsWindowVisible(hwnd)||glassLease!=null||!lease.Live)return false;
        glassLease=lease;glassStyle=style;
        return AttachHiddenGlass();
    }
    private bool AttachHiddenGlass(){
        var lease=glassLease;
        if(lease==null||!lease.Live||glassDisabled||glassFailed||glass!=null||hwnd==0||
            Win32.IsWindowVisible(hwnd)||!GlassGeometry(out glassSize,out glassMonitor,false))return false;
        glassWheelCanvas=glassSize==(int)Math.Ceiling(232*scale);
        glassOriginalStyle=ReadStyle(hwnd,-20);
        if((glassOriginalStyle&0x80000)==0){FailGlass();return false;}
        glassChanging=true;
        try{
            if(!SetGlassStyle(glassOriginalStyle&~(nint)0x80000)||!GlassPosition())throw new InvalidOperationException("Glass HWND conversion failed.");
            var frame=GlassFrame();
            if(!Region(frame.HitRadius))throw new InvalidOperationException("Glass region unavailable.");
            var bridge=new OriginalGlassBridge(DispatcherQueue.GetForCurrentThread(),()=>lease.Live,FailGlass,()=>{
                glassReady=true;glassFirstFrame?.Stop();
            });
            glass=bridge;
            int result=bridge.Attach(hwnd,lease.Grant.Token,lease.BackendPid,glassStyle,frame.Shape,glassSize,glassSize,frame.Pixels);
            if(result==1){
                EnsureGlassTimer();
                return true;
            }
            if(result<0){FailGlass();throw new InvalidOperationException("Uncertain glass attachment.");}
            glassDisabled=true;
            if(!RestoreLayered())throw new InvalidOperationException("Glass rollback failed.");
            return false;
        }catch{
            if(!glassFailed&&!RestoreLayered())FailGlass();
            throw;
        }finally{glassChanging=false;}
    }
    private bool RestoreLayered(){
        // An accepted broker channel is quarantined until actual host exit.
        // Never restore the layered/local capture path in that same process.
        if(sharedAccepted){FailGlass();return false;}
        glassChanging=true;
        try{
            glassFirstFrame?.Stop();glassReady=false;Win32.ShowWindow(hwnd,0);
            if(glass!=null&&!glass.Close()){FailGlass();return false;}
            glass=null;ClearGlassForeground();
            if(sharedPrepared){if(!OriginalGlassBridge.UnprepareSharedWindow(hwnd)){FailGlass();return false;}sharedPrepared=false;}
            if(SetWindowRgn(hwnd,0,true)==0||!SetGlassStyle(glassOriginalStyle)){FailGlass();return false;}
            InvalidateVisual();return true;
        }finally{glassChanging=false;}
    }
    private void StartGlass(){
        if(disposed||glass==null)return;
        if(glassLease?.Live!=true||!Win32.IsWindowVisible(hwnd)){FailGlass();return;}
        glassFirstFrame?.Start();if(!glass.Start())FailGlass();
    }
    private bool TryResumeGlass(){
        if(glassLease==null||glass!=null||hwnd==0||!BallGlassReentry.CanResume(true,glassLease.Live,glassDisabled,
            glassFailed,glassChanging,hidden,pressed,moving||armedMove,wheel,wheelProgress,visibility,summon.Progress,
            presentationTouch?.MidpointIdle==true,GlassGeometry(out _,out _)))return false;
        // No physical contacts or animation remain. Only this hidden interval
        // may change HWND styles; the original layered draw stops first.
        glassChanging=true;
        try{
            Win32.ShowWindow(hwnd,0);
            if(Win32.IsWindowVisible(hwnd)){FailGlass();return true;}
        }finally{glassChanging=false;}
        try{
            if(AttachHiddenGlass()){
                Win32.ShowWindow(hwnd,4);StartGlass();return true;
            }
            if(glassFailed)return true;
            // A clean denial is not retried on every animation frame.
            glassDisabled=true;InvalidateVisual();Render();
            if(!glassFailed)Win32.ShowWindow(hwnd,4);
        }catch{FailGlass();}
        return true;
    }
#endif
    private void DrawMoveOutline(Graphics g){
        var accent=UI.AccentTheme.Color;using var outline=new Pen(Color.FromArgb(255,accent.R,accent.G,accent.B),4);
        g.DrawEllipse(outline,-33,-33,66,66);
    }
#if HYBRID_ACCEPTANCE_ONLY
    internal void ApplyPresentationVisual(NativeSettingsClient.BallVisual state){
        if(disposed||!presentationOnly||hwnd==0||hidden)return;
        nativeVisualState=true;
        center=new Win32.POINT(state.X,state.Y);
        scale=Win32.Scale(center)*appearance.Size/58;
        pressed=state.Pressed;moving=state.Moving;wheel=state.Wheel;selected=state.Selected;armedMove=false;
        vx=vy=0;wheelAnchor=null;InvalidateVisual();
        hold.Stop();tap.Stop();taps=0;
        Wake();animation.Start();Render();
    }
#endif
    internal void PositionAt(Win32.POINT point){if(disposed)return;Cancel();tap.Stop();taps=0;center=point;Constrain();SavePosition();InvalidateVisual();Wake();Render();}
    public void ResetPosition() {if(disposed)return; center = DefaultPosition(); Constrain(); SavePosition(); Render(); }
#if HYBRID_ACCEPTANCE_ONLY
    public void ShowWheel() {if(disposed)return; DisableGamepadCenter();WheelSession++;gamepadMenu.Reset();FitWheel(); wheel = true; selected = -1; Wake(); animation.Start(); Render();if(disposed)return; wheelShield?.Dispose(); if(!presentationOnly)wheelShield = new OutsideTouchShield(hwnd, CloseWheel); }
#else
    public void ShowWheel() {if(disposed)return; DisableGamepadCenter();WheelSession++;gamepadMenu.Reset();FitWheel(); wheel = true; selected = -1; Wake(); animation.Start(); Render();if(disposed)return; wheelShield?.Dispose(); wheelShield = new OutsideTouchShield(hwnd, CloseWheel); }
#endif
    public void ToggleExternalWheel(bool fromGamepad=false){if(disposed||DesktopVisibility.Locked)return;if(wheel){CloseWheel();return;}if(externalWheel)RestoreWheelAnchor();externalWasHidden=hidden;externalWheel=true;wheelAnchor=center;var area=Win32.Monitor(center).rcMonitor;center=new Win32.POINT(area.Left+area.Width/2,area.Top+area.Height/2);hidden=false;visibility=visibilityTarget=1;fadeOffset=0;wheelProgress=0;InvalidateVisual();summon.Start();ShowWheel();if(!disposed){gamepadCenterEnabled=fromGamepad&&IsWheelOpen;Win32.ShowWindow(hwnd,4);}}
    public void ToggleWheel(){if(wheel)CloseWheel();else ShowWheel();}
    public void CloseWheel()
    {
        if(disposed)return;
        DisableGamepadCenter();
        // The persistent selection hint has its own window. Retire it before
        // render/focus callbacks or wheel animations can interrupt cleanup.
        centerHint?.Hide();
        if(!wheel)return;
        wheel=false;gamepadMenu.Reset();pressed=mousePointer=false;Win32.ReleaseOwnedCapture(hwnd);selected=-1;
        wheelShield?.Dispose();wheelShield=null;if(!externalWheel)RestoreWheelAnchor();animation.Start();Render();
    }
    internal void CheckGamepadWheelHintCleanup()
    {
        bool configured=store.Value.WheelCenterHint;
        bool? previousConfirm=ExternalConfirmWithA;
        try{
            store.Value.WheelCenterHint=true;ExternalConfirmWithA=true;
            ToggleExternalWheel(fromGamepad:true);NavigateGamepad(-1,0x1000,0x1000);
            if(!centerTaps.IsHeld||pressScale<=1)throw new InvalidOperationException("A down did not enlarge the center dot.");
            NavigateGamepad(-1,0x2000,0x1000);
            if(IsWheelOpen||centerTaps.IsHeld)throw new InvalidOperationException("B did not clear the gamepad press.");
            ToggleExternalWheel();NavigateGamepad(0,0);
            if(centerHint?.IsVisible!=true)throw new InvalidOperationException("Gamepad selection hint was not presented.");
            NavigateGamepad(-1,0x2000);
            if(IsWheelOpen||centerHint.IsVisible)throw new InvalidOperationException("Gamepad cancel left the selection hint on screen.");
            ToggleExternalWheel();NavigateGamepad(0,0);
            if(centerHint?.IsVisible!=true)throw new InvalidOperationException("Reopened gamepad wheel did not show the hint.");
            SetVisible(false);
            if(IsWheelOpen||centerHint.IsVisible)throw new InvalidOperationException("Hiding the wheel left the selection hint on screen.");
        }finally{
            CloseWheel();store.Value.WheelCenterHint=configured;ExternalConfirmWithA=previousConfirm;
        }
    }
    public void EnterMoveMode() {if(disposed)return;DisableGamepadCenter(); moving = pressed; armedMove = !pressed; wheel = false; Wake(); animation.Start(); Render(); }
    public void SetVisible(bool visible)
    {
        if(disposed)return;DisableGamepadCenter();animation.Stop();centerHint?.Hide();
#if HYBRID_ACCEPTANCE_ONLY
        visible &= presentationOnly||(TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled)&&!TabletRuntime.Paused&&!DesktopVisibility.Locked);
#else
        visible &= (TabletRuntime.FeatureEnabled("BallToggle",store.Value.BallEnabled)&&!TabletRuntime.Paused&&!DesktopVisibility.Locked);
#endif
         visibilityCompletion?.TrySetCanceled(); visibilityCompletion = null;
        RestoreWheelAnchor();bool entering=visible&&hidden;visibilityTarget = visible ? 1 : 0; hidden = !visible;
        wheel = false; selected = -1; pressed = mousePointer = false;Win32.ReleaseOwnedCapture(hwnd); moving = false; armedMove = false; hold.Stop(); idle.Stop(); tap.Stop(); taps = 0;
        wheelShield?.Dispose(); wheelShield = null;
        if(!visible)DesktopVisibility.ForgetWindow(hwnd);
        if(!visible&&DesktopVisibility.Locked){
            twoFinger.Reset();summon.Stop();visibility=wheelProgress=0;vx=vy=0;
            DesktopVisibility.HideFeatureWindow(hwnd);InvalidateVisual();Render();return;
        }
        if (visible) { Win32.ShowWindow(hwnd, 4); Wake();if(entering)summon.Start();
#if HYBRID_ACCEPTANCE_ONLY
            if(!disposed&&glass!=null)StartGlass();
#endif
        }
        animation.Start();
    }
    internal void ReconcileDesktopVisibility(bool visible){
        if(disposed)return;
        InvalidateVisual();
        SetVisible(visible);
        if(visible&&!DesktopVisibility.Locked)Render();
    }
    internal bool DebugDesktopVisible=>!disposed&&hwnd!=0&&Win32.IsWindowVisible(hwnd);
    internal void HideForCapture(){if(disposed)return;SetVisible(false);if(disposed)return;visibility=0;Win32.ShowWindow(hwnd,0);}
    public Task HideAsync()
    {
        if(disposed)return Task.FromCanceled(new CancellationToken(true));
        SetVisible(false);if(disposed)return Task.FromCanceled(new CancellationToken(true));
        visibilityCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        return visibilityCompletion.Task;
    }
    private void StoreSettingsChanged()
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly){OnSettings();return;}
#endif
        if(store.ChangesInclude(SettingsChangeScope.Ball))OnSettings();
    }
    private void OnForegroundChanged(nint window)=>OnSettings();
    private void OnSettings(bool prepareOnly=false)
    {
        if(disposed)return;
        appearance=ResolveAppearance();
        string stamp = $"{appearance.Size}:{appearance.Color}:{appearance.Opacity}:{appearance.IdleOpacity}:{appearance.IdleSeconds}:{appearance.HoldSeconds}:{appearance.MouseEnabled}:{appearance.MoveOutline}:{store.Value.WheelMask}:{store.Value.WheelMaskClock}";
        stamp += string.Join("|", VisualGestures.ConvertAll(x => $"{x.Kind}:{x.Command}:{x.Enabled}:{x.Icon}:{x.IconPath}:{x.IconFont}:{x.Label}:{x.TextColor}:{x.TextOpacity}:{x.AppearanceDestination}"));
        stamp += ":"+store.Value.MaterialFor("Touch")+":"+store.Value.AppearanceColorMode;
        if (stamp == settingsStamp) return; settingsStamp = stamp;
#if HYBRID_ACCEPTANCE_ONLY
        ClearGlassForeground();
#endif
        for (int i = 0; i < 8; i++)
        {
            var nextPath=VisualGestures[i].IconPath;if(customIconPaths[i]==nextPath)continue;customIconPaths[i]=nextPath;
            customIcons[i]?.Dispose(); customIcons[i] = null;
            try { var path = VisualGestures[i].IconPath; if (System.IO.File.Exists(path)) { using var image = Image.FromFile(path); if (image.Width <= 512 && image.Height <= 512) customIcons[i] = new Bitmap(image); } } catch { }
        }
        if (Math.Abs(scale - Win32.Scale(center) * appearance.Size / 58) > .001) Constrain(); InvalidateVisual(); if(!prepareOnly){Wake(); Render();}
    }
    private void Wake() { if(disposed)return;isIdle = false; animation.Start(); idle.Stop(); if (!hidden) { idle.Interval = TimeSpan.FromMilliseconds(Math.Max(1, appearance.IdleSeconds * 1000)); idle.Start(); } }
#if HYBRID_ACCEPTANCE_ONLY
    private void SavePosition() { if(disposed||presentationOnly)return; if (!wheel && !pressed) Constrain(); if (store.Value.BallX == center.X && store.Value.BallY == center.Y) return; store.Value.BallX = center.X; store.Value.BallY = center.Y; store.Save(); }
#else
    private void SavePosition() { if(disposed)return; if (!wheel && !pressed) Constrain(); if (store.Value.BallX == center.X && store.Value.BallY == center.Y) return; store.Value.BallX = center.X; store.Value.BallY = center.Y; store.Save(); }
#endif
    private void Constrain()
    {
        scale = Win32.Scale(center) * appearance.Size / 58; var r = Win32.Monitor(center).rcMonitor;
        (center.X, center.Y) = GestureGeometry.Constrain(center.X, center.Y, r.Left, r.Top, r.Width, r.Height, scale);
        if (!displayChange.IsRunning) { lastArea = r; lastScale = scale; lastMonitor = Win32.MonitorFromPoint(center, 2); }
    }
    private void RemapDisplay()
    {
        if(disposed)return;
        displayChange.Stop(); Cancel(); animation.Stop(); vx = vy = 0;
        var monitor = new Win32.MONITORINFO { cbSize = System.Runtime.InteropServices.Marshal.SizeOf<Win32.MONITORINFO>() };
        var r = Win32.GetMonitorInfo(lastMonitor, ref monitor) ? monitor.rcMonitor : Win32.Monitor(new((lastArea.Left + lastArea.Right) / 2, (lastArea.Top + lastArea.Bottom) / 2)).rcMonitor;
        double dpi = Win32.Scale(new(r.Left + r.Width / 2, r.Top + r.Height / 2)) * appearance.Size / 58;
        (center.X, center.Y) = GestureGeometry.Remap(center.X, center.Y, lastArea.Left, lastArea.Top, lastArea.Width, lastArea.Height, lastScale, r.Left, r.Top, r.Width, r.Height, dpi);
        lastArea = r; lastScale = dpi; lastMonitor = Win32.MonitorFromPoint(center, 2);
        Constrain(); SavePosition(); InvalidateVisual(); Render();
        if (visibility != visibilityTarget) animation.Start();
    }
    private void FitWheel()
    {
        wheelAnchor ??= center; var r = Win32.Monitor(center).rcMonitor;
        (center.X, center.Y) = GestureGeometry.Constrain(center.X, center.Y, r.Left, r.Top, r.Width, r.Height, scale, 110);
    }
    private void RestoreWheelAnchor() { if (wheelAnchor is Win32.POINT anchor) { center = anchor; wheelAnchor = null; }if(externalWheel){externalWheel=false;wheelProgress=0;hidden=externalWasHidden;visibility=visibilityTarget=hidden?0:1;InvalidateVisual();if(hidden)Win32.ShowWindow(hwnd,0);} }
    private void Select(int next)
    {
        if (selected == next) return;
         selected = next; 
    }
    private double Distance(Win32.POINT a, Win32.POINT b) => Math.Sqrt(Math.Pow(a.X - b.X, 2) + Math.Pow(a.Y - b.Y, 2)) / scale;
    private int Direction(Win32.POINT p) => GestureGeometry.Direction(p.X - directionOrigin.X, p.Y - directionOrigin.Y);
    private void Down(Win32.POINT p)
    {
        ClearGamepadCenterTaps();
#if HYBRID_ACCEPTANCE_ONLY
        if (presentationOnly||hidden || pressed) return;
#else
        if (hidden || pressed) return;
#endif
        if (wheel && Distance(p, center) > 150) { CloseWheel(); return; }
        if (!wheel && Distance(p, center) > 35) return;
        shake.Reset(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),Environment.TickCount64);
        Wake(); tap.Stop(); pressed = true; start = last = p; directionOrigin = center; vx = vy = 0; lastTime = Stopwatch.GetTimestamp();
        grabOffsetX = p.X - center.X; grabOffsetY = p.Y - center.Y;
        moving = armedMove; armedMove = false; gestureConsumed = moving; heldWheel = false;
        if (wheel && Distance(p, center) > 43) Select(Direction(p));
        hold.Interval = TimeSpan.FromMilliseconds(Math.Max(1, appearance.HoldSeconds * 1000));
        if (!wheel && !moving) hold.Start();
        Render();
    }
    private void Move(Win32.POINT p)
    {
        if (!pressed) return;
        if (moving)
        {
            if(appearance.ShakeToClose&&shake.Add(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),Environment.TickCount64)){Cancel();if(TabletRuntime.CloseDemandOverlay("BallToggle")){SetVisible(false);return;}store.Value.BallEnabled=false;store.Save();return;}
            double elapsed = Math.Max(.008, (Stopwatch.GetTimestamp() - lastTime) / (double)Stopwatch.Frequency);
            int dx = p.X - last.X, dy = p.Y - last.Y;
            vx = .45 * vx + .55 * dx / elapsed; vy = .45 * vy + .55 * dy / elapsed;
            center.X = p.X - grabOffsetX; center.Y = p.Y - grabOffsetY;
            var dragArea = Win32.Monitor(p).rcMonitor; scale = Win32.Scale(p) * appearance.Size / 58;
            center.X = Math.Clamp(center.X, dragArea.Left - (int)(20 * scale), dragArea.Right + (int)(20 * scale)); center.Y = Math.Clamp(center.Y, dragArea.Top - (int)(20 * scale), dragArea.Bottom + (int)(20 * scale)); last = p; lastTime = Stopwatch.GetTimestamp();
        }
        else if (!wheel && !gestureConsumed && Distance(p, start) > 12)
        {
            hold.Stop(); tap.Stop(); taps = 0; gestureConsumed = true; Trigger?.Invoke(BallActionId.Drag);
            if (moving) { Move(p); return; }
        }
        else if (wheel)
        {
            hold.Stop(); tap.Stop(); taps = 0; if (!wheel) { FitWheel(); wheel = true; animation.Start(); }
            if (GestureGeometry.CancelWheel(Distance(p, directionOrigin), store.Value.WheelCancelOutside, store.Value.WheelCancelRadius)) { CloseWheel(); return; }
            Select(Distance(p, directionOrigin) > 48 ? Direction(p) : -1);
        }
        if(mousePointer){if(!animation.IsRunning)animation.Start();}else Render();
    }
    private void Up(Win32.POINT p)
    {
        if (!pressed) return;
        pressed = false; hold.Stop(); 
        if (moving)
        {
            moving = false;
            if ((Stopwatch.GetTimestamp() - lastTime) / (double)Stopwatch.Frequency > .1) vx = vy = 0;
            vx = Math.Clamp(vx, -1500 * scale, 1500 * scale); vy = Math.Clamp(vy, -1500 * scale, 1500 * scale);
            animation.Start();
        }
        else if (wheel)
        {
            int action = selected; wheel = false; wheelShield?.Dispose(); wheelShield = null; RestoreWheelAnchor(); selected = -1; animation.Start(); Render();
            var directionAction=BallActions.FromDirection(action);if(directionAction!=BallActionId.None)Trigger?.Invoke(directionAction);
            
        }
        else if (!gestureConsumed)
        {
            taps++;
            if (taps == 3) { int n = taps; taps = 0; tap.Stop(); Trigger?.Invoke(BallActions.FromTapCount(n)); }
            else { tap.Interval = TimeSpan.FromMilliseconds(Win32.GetDoubleClickTime()); tap.Start(); }
        }
        Wake(); Render();
    }
    private void Cancel(bool resetTouches=true) {DisableGamepadCenter();if(resetTouches)twoFinger.Reset();tap.Stop();taps=0;  pressed = moving = wheel = armedMove = mousePointer = false;Win32.ReleaseOwnedCapture(hwnd); wheelProgress = 0; wheelShield?.Dispose(); wheelShield = null; RestoreWheelAnchor(); selected = -1;  vx = vy = 0; hold.Stop(); Render(); }
    internal async Task CheckGestureTransitionsAsync()
    {
        var original = center; var oldHold = store.Value.HoldSeconds;
        try {
            SetVisible(true); store.Value.HoldSeconds = .1; appearance=ResolveAppearance();
            ToggleWheel(); if (!wheel) throw new InvalidOperationException("切换轮盘未打开。");
            ToggleWheel(); if (wheel) throw new InvalidOperationException("再次切换轮盘未关闭。");
            Down(center); await Task.Delay(180);
            if (!wheel || moving) throw new InvalidOperationException("长按未展开轮盘，或误进入拖动。");
            Up(center); if (wheel) throw new InvalidOperationException("长按松手后轮盘未关闭。");
            Cancel(); Down(center); Move(new(center.X + (int)(20 * scale), center.Y));
            if (!moving || wheel) throw new InvalidOperationException("直接拖动未进入移动模式。");
            Up(center); Cancel();
            string oldIcon = VisualGestures[0].Icon, oldLabel = VisualGestures[0].Label;
            try { VisualGestures[0].Icon = "\uE90C"; VisualGestures[0].Label = "测试"; OnSettings(); ShowWheel(); await Task.Delay(120); wheel = false; animation.Start(); await Task.Delay(250); }
            finally { VisualGestures[0].Icon = oldIcon; VisualGestures[0].Label = oldLabel; }
            bool oldShake=store.Value.BallShakeToClose,oldEnabled=store.Value.BallEnabled;
            try{store.Value.BallShakeToClose=true;appearance=ResolveAppearance();var anchor=center;EnterMoveMode();Down(anchor);double dpi=Win32.Scale(anchor);foreach(int offset in new[]{40,-40,40,-40})Move(new(anchor.X+(int)(offset*dpi),anchor.Y));if(store.Value.BallEnabled)throw new InvalidOperationException("触控圆点晃动未关闭。");}
            finally{store.Value.BallShakeToClose=oldShake;store.Value.BallEnabled=oldEnabled;store.Save();SetVisible(oldEnabled);}

        }
        finally { Cancel(); center = original; store.Value.HoldSeconds = oldHold; Constrain(); SavePosition(); OnSettings(); }
    }
    private void Animate(OverlayTimer sender, object args)
    {
        if(disposed)return;long generation=animation.Generation;
        bool momentum = !pressed && Math.Abs(vx) + Math.Abs(vy) > 15;
        if (momentum)
        {
            center.X += (int)(vx * .016); center.Y += (int)(vy * .016); vx *= .72; vy *= .72;
        }
        bool spring = false;
#if HYBRID_ACCEPTANCE_ONLY
        if (!nativeVisualState && !pressed && !wheel && !hidden && !externalWheel)
#else
        if (!pressed && !wheel && !hidden && !externalWheel)
#endif
        {
            var r = Win32.Monitor(center).rcMonitor;
            var bounded = GestureGeometry.Constrain(center.X, center.Y, r.Left, r.Top, r.Width, r.Height, scale);
            int dx = bounded.X - center.X, dy = bounded.Y - center.Y; spring = dx != 0 || dy != 0;
            if (spring) { vx = vy = 0; center.X = GestureGeometry.SpringStep(center.X, bounded.X); center.Y = GestureGeometry.SpringStep(center.Y, bounded.Y); }
        }
        double wheelDelta = (wheel ? 1 : 0) - wheelProgress;
        wheelProgress = Math.Abs(wheelDelta) < .015 ? (wheel ? 1 : 0) : wheelProgress + wheelDelta * .27;
        if(externalWheel&&!wheel&&wheelProgress==0)RestoreWheelAnchor();
        double delta = visibilityTarget - visibility;
        visibility = Math.Abs(delta) < .025 ? visibilityTarget : visibility + delta * .4816;
        fadeOffset = (1 - visibility) * 22 * scale;
        double sizeTarget = pressed||centerTaps.IsHeld ? 1.08 : 1;
        pressScale = GestureGeometry.Ease(pressScale, sizeTarget, .24, .001);
        double opacityTarget = isIdle ? appearance.IdleOpacity : appearance.Opacity;
        ballOpacity = GestureGeometry.Ease(ballOpacity, opacityTarget, .13, .002);
        Render();
        if(disposed||generation!=animation.Generation)return;
        if (hidden && visibility == 0)
        {
            animation.Stop();summon.Stop(); vx = vy = 0; pressScale = 1; wheelProgress = 0;
            Win32.ShowWindow(hwnd, 0); visibilityCompletion?.TrySetResult(); visibilityCompletion = null; return;
        }
        if (!momentum && !spring && visibility == visibilityTarget && wheelProgress == (wheel ? 1 : 0) && pressScale == sizeTarget && ballOpacity == opacityTarget)
        {
            animation.Stop(); vx = vy = 0;
            if (hidden) Win32.ShowWindow(hwnd, 0); else SavePosition();
            visibilityCompletion?.TrySetResult(); visibilityCompletion = null;
        }
    }
#if HYBRID_ACCEPTANCE_ONLY
    private bool PresentationHit(Win32.POINT p){
        var dx=(p.X-(double)center.X)/scale;var dy=(p.Y-(double)center.Y)/scale;
        var radius=wheel?150:35;
        return dx*dx+dy*dy<=radius*radius;
    }
    private nint PresentationWindowProc(nint h,uint msg,nuint wp,nint lp){
        if(presentationTouch!=null)return presentationTouch.Procedure(h,msg,wp,lp);
        if(msg==0x84)return -1;
        if(msg is 0x21 or 0x24B)return 3;
        if(msg==0x10)return 0;
        if(msg is 0x2E0 or 0x7E or 0x1A){if(displayChange!=null){displayChange.Stop();displayChange.Start();}return 0;}
        return Win32.DefWindowProc(h,msg,wp,lp);
    }
#endif
    private nint WindowProc(nint h, uint msg, nuint wp, nint lp)
    {
        if(disposed)return Win32.DefWindowProc(h,msg,wp,lp);
#if !HYBRID_ACCEPTANCE_ONLY
        if(msg is 0x47 or 0x18 or 0x7e or 0x2e0 or 0x1a or 0x1d or 0x31a or 0x31e)frame.Invalidate();
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly)return PresentationWindowProc(h,msg,wp,lp);
#endif
        if (msg == 0x20) { Win32.SetCursor(Win32.ArrowCursor); return 1; }
        if (msg == 0x21) return 3; // MA_NOACTIVATE: shortcuts target the user's app.
        if (msg == 0x2E0 || msg == 0x7E || msg == 0x1A) { if (displayChange != null) { displayChange.Stop(); displayChange.Start(); } return 0; }
        if (msg is 0x245 or 0x246 or 0x247)
        {
            uint id = (uint)wp & 0xffff;
            if (Win32.GetPointerInfo(id, out var info) && info.pointerType is 2 or 3)
            {
                if((info.pointerFlags&0x8000)!=0){twoFinger.Reset();Cancel();return 0;}
                if(twoFinger.Feed(msg,id,info.ptPixelLocation.X,info.ptPixelLocation.Y,()=>{Cancel(false);CloseWheel();Wake();},(x,y)=>{center.X+=x;center.Y+=y;Constrain();Render();},()=>SavePosition()))return 0;
                if (msg == 0x246 && !pressed) { pointerId = id; mousePointer = false; Down(info.ptPixelLocation); }
                else if (id == pointerId) { if ((info.pointerFlags & 0x8000) != 0) Cancel(); else if (msg == 0x245) Move(info.ptPixelLocation); else if (msg == 0x247) Up(info.ptPixelLocation); }
                return 0;
            }
        }
        if (msg is 0x201 or 0x200 or 0x202)
        {
            bool synthetic = ((ulong)Win32.GetMessageExtraInfo() & 0xffffff00) == 0xff515700;
            if (synthetic || !appearance.MouseEnabled) return 0;
            Win32.GetCursorPos(out var p);
            if (msg == 0x201) { mousePointer = true; Down(p); if(pressed&&!Win32.TryCapture(h))Cancel(); }
            else if (mousePointer && msg == 0x200) Move(p);
            else if (mousePointer && msg == 0x202) { Up(p);mousePointer=false;Win32.ReleaseOwnedCapture(h); }
            return 0;
        }
        if (msg == 0x215 || msg == 0x24C) { if (pressed) Cancel(); }
        return Win32.DefWindowProc(h, msg, wp, lp);
    }
    private void Render()
    {
        if(disposed||hwnd==0)return;
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed||glassChanging)return;
#endif
        if(reportedWheel!=IsWheelOpen){reportedWheel=IsWheelOpen;if(!reportedWheel)DisableGamepadCenter();gamepadMenu.Reset();WheelVisibilityChanged?.Invoke();}if (disposed||hwnd == 0) return;
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly&&store.Value.WheelMask&&wheelProgress>0&&!hidden){wheelBackdrop??=new();wheelBackdrop.Update(hwnd,center,wheelProgress,store.Value.WheelMaskClock);}
#else
        if(store.Value.WheelMask&&wheelProgress>0&&!hidden){wheelBackdrop??=new();wheelBackdrop.Update(hwnd,center,wheelProgress,store.Value.WheelMaskClock);}
#endif
        else{wheelBackdrop?.Dispose();wheelBackdrop=null;}
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly&&wheel&&selected>=0&&store.Value.WheelCenterHint&&!hidden){centerHint??=new CenterHint();var selectedAction=VisualGestures[selected];centerHint.Show(selectedAction,center,custom:(selectedAction.AppearanceDestination&2)!=0);}else centerHint?.Hide();
#else
        if(wheel&&selected>=0&&store.Value.WheelCenterHint&&!hidden){centerHint??=new CenterHint();var selectedAction=VisualGestures[selected];centerHint.Show(selectedAction,center,custom:(selectedAction.AppearanceDestination&2)!=0);}else centerHint?.Hide();
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(glass!=null){
            int previousSize=glassSize;
            if(!GlassPosition()){
                bool show=!hidden;
                if(!RestoreLayered())return;
                Render();
                if(show&&!glassFailed)Win32.ShowWindow(hwnd,4);
                return;
            }
            try{
                string stamp=$"glass:{glassSize}:{center.X}:{center.Y}:{fadeOffset:F2}:{visibility:F4}:{ballOpacity:F4}:{pressScale:F4}:{summon.Progress:F4}:{moving||armedMove}:{wheelProgress:F4}:{selected}";
                if(stamp==lastVisual)return;
                var frame=GlassFrame();
                OriginalGlassBridge.Wheel? ring=wheelProgress>0?new OriginalGlassBridge.Wheel{X=glassSize/2f,Y=glassSize/2f,Scale=(float)scale,Progress=(float)wheelProgress,Visibility=(float)Math.Clamp(visibility,0,1)}:null;
                if(!Region(frame.HitRadius)||!glass.Update(frame.Shape,glassSize,glassSize,frame.Pixels,ring)){FailGlass();return;}
                if(previousSize!=glassSize)glassFirstFrame?.Start();
                lastVisual=stamp;
            }catch{FailGlass();}
            return;
        }
        if(TryResumeGlass())return;
#endif
        int size = (int)Math.Ceiling(Extent * 2 * scale);
        byte alpha = (byte)Math.Clamp(visibility * (wheelProgress>0?1:ballOpacity) * 255, 0, 255);
        int diskAlpha = wheelProgress>0?(int)Math.Clamp(ballOpacity*255,0,255):255;
        if(externalWheel&&!wheel)diskAlpha=(int)Math.Round(diskAlpha*Math.Clamp(wheelProgress,0,1));
        var drawPoint=new Win32.POINT(center.X-size/2,center.Y-size/2+(int)fadeOffset);
#if !HYBRID_ACCEPTANCE_ONLY
        // Preserve the original F3 animation precision without formatting or
        // allocating a string for every pointer/animation frame.
        var raster=new BallRasterKey(size,scale,Math.Round(wheelProgress,3),selected,moving||armedMove,diskAlpha,
            Math.Round(pressScale,3),Math.Round(summon.Progress,3),externalWheel,store.Value.WheelMask);
        var plan=frame.Plan(raster,drawPoint.X,drawPoint.Y,alpha);
        if(plan==VisualFramePlan.Skip)return;
        frame.Invalidate();
        if(plan==VisualFramePlan.Move&&Win32.SetWindowPos(hwnd,-1,drawPoint.X,drawPoint.Y,size,size,0x10)){
            frame.Presented(raster,drawPoint.X,drawPoint.Y,alpha);return;
        }
#else
        string visual = $"{size}:{wheelProgress:F3}:{selected}:{moving || armedMove}:{alpha}:{diskAlpha}:{pressScale:F3}:{summon.Progress:F3}";
        if (visual == lastVisual)
        {
            Win32.SetWindowPos(hwnd, -1, center.X - size / 2, center.Y - size / 2 + (int)fadeOffset, size, size, 0x10);
            return;
        }
        lastVisual = visual;
#endif
        using var bitmap = new Bitmap(size, size, PixelFormat.Format32bppPArgb);
        using (var g = Graphics.FromImage(bitmap))
        {
            g.SmoothingMode = SmoothingMode.AntiAlias; g.ScaleTransform((float)scale, (float)scale); g.TranslateTransform(Extent, Extent);
            if (wheelProgress > 0)
            {
                var state = g.Save();
                float grow = (float)(.62 + .38 * wheelProgress); g.ScaleTransform(grow, grow);
                WheelDrawing.Draw(g,VisualGestures,customIcons,selected,wheelProgress,store.Value);
                g.Restore(state);
            }
            float centerScale=(float)(pressScale*(externalWheel?Math.Max(.001,wheelProgress):1));g.ScaleTransform(centerScale,centerScale);
            {
            var ballColor=ColorTranslator.FromHtml(appearance.Color);
            using var outer = NativeMaterial.Create(store.Value,"Touch",Color.FromArgb(diskAlpha,ballColor.R,ballColor.G,ballColor.B),new RectangleF(-29,-29,58,58));
            using var rim = new GraphicsPath(FillMode.Alternate);
#if HYBRID_ACCEPTANCE_ONLY
            var reveal=summon.Sample(25d/29);float outerRadius=(float)(29*reveal.Outer);if(outerRadius>.1f){if(!(!presentationOnly&&store.Value.WheelMask&&wheelProgress>0))g.FillEllipse(outer,-outerRadius,-outerRadius,outerRadius*2,outerRadius*2);}
#else
            var reveal=summon.Sample(25d/29);float outerRadius=(float)(29*reveal.Outer);if(outerRadius>.1f){if(!(store.Value.WheelMask&&wheelProgress>0))g.FillEllipse(outer,-outerRadius,-outerRadius,outerRadius*2,outerRadius*2);}
#endif
            using var disk = NativeMaterial.Create(store.Value,"Touch",Color.FromArgb(diskAlpha,205,207,211),new RectangleF(-29,-29,58,58));
            float radius = (float)(29*reveal.Inner);
            g.FillEllipse(disk, -radius, -radius, radius * 2, radius * 2);
            if (appearance.MoveOutline && (moving || armedMove)) DrawMoveOutline(g);
        }
        }
#if HYBRID_ACCEPTANCE_ONLY
        LayeredFrame.Present(hwnd,bitmap,drawPoint,alpha);
#else
        if(LayeredFrame.Present(hwnd,bitmap,drawPoint,alpha))frame.Presented(raster,drawPoint.X,drawPoint.Y,alpha);
#endif
    }
    private void AccentChanged() {
#if HYBRID_ACCEPTANCE_ONLY
        ClearGlassForeground();
#endif
        InvalidateVisual(); Render(); }
    internal async Task CheckMaskAsync()
    {
        bool enabled=store.Value.WheelMask;try{store.Value.WheelMask=true;OnSettings();SetVisible(true);ShowWheel();await Task.Delay(300);
            if(wheelBackdrop?.IsPresented!=true)throw new InvalidOperationException("环形菜单遮罩未显示。");
            store.Value.WheelMask=false;OnSettings();if(wheelBackdrop?.IsPresented==true)throw new InvalidOperationException("遮罩关闭开关未生效。");
            store.Value.WheelMask=true;OnSettings();CloseWheel();for(int wait=0;wait<40&&wheelBackdrop?.IsPresented==true;wait++)await Task.Delay(50);if(wheelBackdrop?.IsPresented==true)throw new InvalidOperationException($"菜单关闭后遮罩未收起。wheel={wheel}; progress={wheelProgress}; running={animation.IsRunning}");
        }finally{store.Value.WheelMask=enabled;CloseWheel();OnSettings();}
    }
    public void Dispose() { if(disposed||hwnd==0)return;disposed=true;
#if HYBRID_ACCEPTANCE_ONLY
        glassFirstFrame?.Dispose();
#endif
        displayChange.Dispose();hold.Dispose();tap.Dispose();gamepadCenterTimer.Dispose();idle.Dispose();animation.Dispose();summon.Dispose();visibilityCompletion?.TrySetCanceled();visibilityCompletion=null;mousePointer=pressed=false;Win32.ReleaseOwnedCapture(hwnd);
#if HYBRID_ACCEPTANCE_ONLY
        glassDisabled=true;glassLease=null;ClearGlassForeground();if(sharedPrepared)Win32.ShowWindow(hwnd,0);bool released=glass==null||glass.Close();if(!released)Diagnostics.Error(new InvalidOperationException("Original glass terminal release unconfirmed."),"BallGlass.Close");glass=null;if(sharedPrepared&&released&&!OriginalGlassBridge.UnprepareSharedWindow(hwnd))Diagnostics.Error(new InvalidOperationException("Shared Ball exclusion release unconfirmed."),"BallGlass.Unprepare");sharedPrepared=false;
#endif
#if HYBRID_ACCEPTANCE_ONLY
        presentationTouch?.Reset();wheelBackdrop?.Dispose(); centerHint?.Dispose(); UI.AccentTheme.Changed -= AccentChanged; wheelShield?.Dispose(); store.Changed -= StoreSettingsChanged; OverlayOrder.ForegroundChanged-=OnForegroundChanged; mousePassthrough?.Dispose(); foreach (var icon in customIcons) icon?.Dispose();   if(!presentationOnly)OverlayOrder.Remove(hwnd); DesktopVisibility.ForgetWindow(hwnd);Win32.DestroyWindow(hwnd); hwnd = 0;if(presentationOnly)UnregisterClass(windowClass,Win32.GetModuleHandle(null)); }
#else
        wheelBackdrop?.Dispose(); centerHint?.Dispose(); UI.AccentTheme.Changed -= AccentChanged; wheelShield?.Dispose(); store.Changed -= StoreSettingsChanged; OverlayOrder.ForegroundChanged-=OnForegroundChanged; mousePassthrough?.Dispose(); foreach (var icon in customIcons) icon?.Dispose();   OverlayOrder.Remove(hwnd); DesktopVisibility.ForgetWindow(hwnd);Win32.DestroyWindow(hwnd); hwnd = 0; }
#endif
}
