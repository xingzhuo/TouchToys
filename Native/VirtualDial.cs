using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
using TouchAssistant.Services;
using TouchAssistant.UI;
using TouchAssistant.Core;

namespace TouchAssistant.Native;

// Software wheel, deliberately separate from a virtual HID device.
internal sealed class VirtualDial : IDisposable
{
    private readonly SettingsStore store;
#if !HYBRID_ACCEPTANCE_ONLY
    private VisualFrameGate<DialRasterKey> frame;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private readonly bool presentationOnly;
    private readonly PresentationTouchWindow? presentationTouch;
    private readonly Action? presentationAbort;
    private bool nativeVisualState;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    // Leased role rendering is isolated from the ordinary software wheel.
    private BallPresentationSession? glassLease;
    private BallGlassStyle glassStyle;
    private OriginalGlassBridge? glass;
    private OverlayTimer? glassTimeout;
    private bool glassReady,glassFailed,glassChanging,sharedStaging,sharedPrepared;
    private (OriginalGlassBridge.Shape Shape,Win32.POINT Point,float Center,float Hit,int Side,nint Monitor,byte[] Pixels)? sharedInitial;
    private nint glassMonitor,layeredStyle;
    private int glassSide;
    [DllImport("user32",EntryPoint="GetWindowLongPtrW",SetLastError=true)]private static extern nint ReadStyle(nint h,int index);
    [DllImport("user32",EntryPoint="SetWindowLongPtrW",SetLastError=true)]private static extern nint WriteStyle(nint h,int index,nint style);
    [DllImport("gdi32")]private static extern nint CreateEllipticRgn(int l,int t,int r,int b);
    [DllImport("user32")]private static extern int SetWindowRgn(nint h,nint region,bool redraw);
    internal async System.Threading.Tasks.Task<bool> TryPrepareSharedGlassAsync(BallPresentationSession lease){
        if(!presentationOnly||disposed||visible||Win32.IsWindowVisible(handle)||glassLease!=null||!lease.Live)return lease.SharedUnavailable("hidden HWND or lease precondition");
        glassLease=lease;sharedStaging=true;
        try{Draw();}finally{sharedStaging=false;}
        var initial=sharedInitial;sharedInitial=null;
        if(glassFailed)throw new InvalidOperationException("Dial shared foreground failed.");
        if(initial==null){glassLease=null;return lease.SharedUnavailable("initial foreground or geometry");}
        var f=initial.Value;
        layeredStyle=ReadStyle(handle,-20);glassChanging=true;
        try{
            if((layeredStyle&0x80000)==0||!SetStyle(layeredStyle&~(nint)0x80000)||
                !Win32.SetWindowPos(handle,-1,f.Point.X,f.Point.Y,f.Side,f.Side,0x10)||!GlassRegion(f.Center,f.Hit))
                throw new InvalidOperationException("Dial shared hidden conversion failed.");
            int prepared=OriginalGlassBridge.PrepareSharedWindow(handle);
            if(prepared<0)throw new InvalidOperationException("Dial shared preparation uncertain.");
            sharedPrepared=prepared==1;
            var offer=sharedPrepared?await lease.AcquireSharedBackdropAsync():null;
            if(disposed||glassFailed||!lease.Live){
                if(offer!=null)OriginalGlassBridge.DiscardSharedOffer(offer);
                if(!disposed)GlassFailure();return false;
            }
            if(offer==null){
                if(sharedPrepared&&!OriginalGlassBridge.UnprepareSharedWindow(handle))throw new InvalidOperationException("Dial shared exclusion rollback failed.");
                sharedPrepared=false;
                if(SetWindowRgn(handle,0,true)==0||!SetStyle(layeredStyle))throw new InvalidOperationException("Dial shared style rollback failed.");
                glassLease=null;return lease.SharedUnavailable(prepared==0?"bridge preparation: "+OriginalGlassBridge.SharedPreparationDetail:"native broker refused shared offer");
            }
            glassStyle=offer.Style;
            glass=new OriginalGlassBridge(DispatcherQueue.GetForCurrentThread(),()=>lease.Live,GlassFailure,()=>{glassReady=true;glassTimeout?.Stop();});
            if(glass.AttachShared(handle,lease.DialGrant.Token,lease.BackendPid,offer,f.Shape,f.Side,f.Side,f.Pixels)!=1)
                throw new InvalidOperationException("Dial shared attachment failed.");
            glassMonitor=f.Monitor;glassSide=f.Side;
            glassTimeout=new OverlayTimer(DispatcherQueue.GetForCurrentThread());glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
            glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
            return true;
        }catch{GlassFailure();throw;}
        finally{glassChanging=false;}
    }
    internal void PrepareGlass(BallPresentationSession lease,BallGlassStyle style){
        if(!presentationOnly||visible||disposed||!lease.Live||glassLease!=null)throw new InvalidOperationException("Dial glass requires hidden live presentation.");
        glassLease=lease;glassStyle=style;
    }
    private void GlassFailure(){
        if(disposed||glassFailed)return;
        glassFailed=true;glassReady=false;glassTimeout?.Stop();Win32.ShowWindow(handle,0);presentationAbort?.Invoke();
    }
    private bool SetStyle(nint style){
        Marshal.SetLastPInvokeError(0);var before=WriteStyle(handle,-20,style);
        return (before!=0||Marshal.GetLastPInvokeError()==0)&&ReadStyle(handle,-20)==style&&Win32.SetWindowPos(handle,0,0,0,0,0,0x37);
    }
    private bool GlassRegion(float cx,float radius){
        int left=(int)Math.Floor(cx-radius),right=(int)Math.Ceiling(cx+radius);
        var region=CreateEllipticRgn(left,left,right,right);
        if(region==0)return false;
        if(SetWindowRgn(handle,region,true)!=0)return true;
        Win32.DeleteObject(region);return false;
    }
    private void DrawGlassFrame(Bitmap bitmap,Win32.POINT point,float cx,float outer,float inner,bool outline){
        var lease=glassLease;
        if(lease==null||!lease.Live){GlassFailure();return;}
        int side=bitmap.Width;
        var middle=new Win32.POINT(point.X+side/2,point.Y+side/2);
        var monitor=Win32.MonitorFromPoint(middle,2);var bounds=Win32.Monitor(middle).rcMonitor;
        bool fits=side<=2048&&monitor!=0&&point.X>=bounds.Left&&point.Y>=bounds.Top&&(long)point.X+side<=bounds.Right&&(long)point.Y+side<=bounds.Bottom;
        if(!fits||(glass!=null&&monitor!=glassMonitor)){
            // Do not convert a visible window with active physical contacts.
            if(glass!=null){GlassFailure();return;}
            if(sharedStaging)return;
            glassLease=null;Draw();return;
        }
        float radius=Math.Max(.05f,outer),lo=cx-radius,hi=cx+radius;
        var shape=new OriginalGlassBridge.Shape{Left=lo,Top=lo,Right=hi,Bottom=hi,Radius=Math.Min(radius,(hi-lo)*.5f),Opacity=(float)Math.Clamp(opacity,0,1)};
        float hit=Math.Max(1f,Math.Max(radius,inner));
        if(outline)hit=Math.Max(hit,(float)(88*Scale*pressScale*pulseScale));
        byte[] bytes=new byte[checked(side*side*4)];
        var data=bitmap.LockBits(new Rectangle(0,0,side,side),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
        try{for(int y=0;y<side;y++)Marshal.Copy(data.Scan0+y*data.Stride,bytes,y*side*4,side*4);}finally{bitmap.UnlockBits(data);}
        if(sharedStaging){sharedInitial=(shape,point,cx,hit,side,monitor,bytes);return;}
        if(glass==null){
            if(Win32.IsWindowVisible(handle)){GlassFailure();return;}
            layeredStyle=ReadStyle(handle,-20);
            if((layeredStyle&0x80000)==0){GlassFailure();return;}
            glassChanging=true;
            bool refused=false;
            try{
                if(!SetStyle(layeredStyle&~(nint)0x80000)||!Win32.SetWindowPos(handle,-1,point.X,point.Y,side,side,0x10)||!GlassRegion(cx,hit)){GlassFailure();return;}
                glass=new OriginalGlassBridge(DispatcherQueue.GetForCurrentThread(),()=>lease.Live,GlassFailure,()=>{glassReady=true;glassTimeout?.Stop();});
                int result=glass.Attach(handle,lease.DialGrant.Token,lease.BackendPid,glassStyle,shape,side,side,bytes);
                if(result==0){
                    if(!glass.Close()||SetWindowRgn(handle,0,true)==0||!SetStyle(layeredStyle)){GlassFailure();return;}
                    glass=null;glassLease=null;refused=true;
                }else if(result!=1){GlassFailure();return;}
                else{
                    glassMonitor=monitor;glassSide=side;
                    glassTimeout=new OverlayTimer(DispatcherQueue.GetForCurrentThread());glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
                    glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
                    Win32.ShowWindow(handle,4);glassTimeout.Start();if(!glass.Start())GlassFailure();
                }
            }finally{glassChanging=false;}
            if(refused)Draw();
            return;
        }
        if(!Win32.SetWindowPos(handle,-1,point.X,point.Y,side,side,0x10)||!GlassRegion(cx,hit)||!glass.Update(shape,side,side,bytes)){GlassFailure();return;}
        if(glassSide!=side){glassSide=side;glassTimeout?.Start();}
    }
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private bool RoleGlassTouchReady
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return !glassChanging&&!glassFailed&&(glass==null||glassReady);
#else
            return true;
#endif
        }
    }
    private Win32.POINT nativeCenter;
#endif
    private readonly SummonAnimation summon;
    internal void PlaySummon()=>summon.Start();
#if HYBRID_ACCEPTANCE_ONLY
    private DialSettings Options=>presentationOnly?store.Value.Dial:ApplicationBindings.Dial(store.Value);private DialSettings? lastOptions;
#else
    private DialSettings Options=>ApplicationBindings.Dial(store.Value);private DialSettings? lastOptions;
#endif
    private void ForegroundChanged(nint h){if(disposed)return;if(!ReferenceEquals(lastOptions,Options)){CancelInput();lastOptions=Options;SettingsChanged();Wake();}}
    private readonly Win32.WndProc callback;
    private readonly nint handle;
    private readonly string windowClass="TouchToys.VirtualDial."+Guid.NewGuid().ToString("N");
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    private readonly MousePassthrough? mousePass;
    private readonly OverlayTimer hold,labelTimer,animation,idle,click,rotationOutput;
    private double pendingAngle,scrollRemainder;
    private readonly DialSound? sound;
    private readonly ShakeDetector shake=new();
    private CenterHint? hint;
    private Win32.POINT position,origin,initial,lastPoint;
    private bool visible,suppressed,pressed,mousePressed,center,moving,menu,held,isIdle,momentum,disposed,closing;
    private bool showLabel=true;
    private uint pointer;
    private readonly System.Collections.Generic.Dictionary<uint,Win32.POINT> contacts=new();
    private bool twoFinger;
    private Win32.POINT Centroid(){long x=0,y=0;foreach(var p in contacts.Values){x+=p.X;y+=p.Y;}return new((int)(x/contacts.Count),(int)(y/contacts.Count));}
    private int tool,taps;
    private bool outerTap;
    private double angle,remainder,vx,vy,fx,fy,pressScale=1,opacity=1;
    private long lastMoved,pulseStarted;
    private double pulseAmplitude,pulseScale=1,outerScale=1,menuFrom=1;
    private long menuStarted;
    private bool PointerVisible=>pressed&&!center&&!twoFinger&&!menu;
#if HYBRID_ACCEPTANCE_ONLY
    private void SetMenu(bool value){if(menu==value)return;menuFrom=outerScale;menuStarted=Environment.TickCount64;menu=value;if(value&&!presentationOnly)ShowSelectionHint();else hint?.Hide();animation.Start();}
#else
    private void SetMenu(bool value){if(menu==value)return;menuFrom=outerScale;menuStarted=Environment.TickCount64;menu=value;if(value)ShowSelectionHint();else hint?.Hide();animation.Start();}
#endif
    private int? savedX,savedY;
    public event Action? VisibilityChanged;
    public event Action<GestureAction>? Trigger;
    internal bool IsVisible=>visible;
    internal bool IsOpen=>visible&&!closing;
    internal int SelectedTool {get=>tool;set=>tool=Math.Clamp(value,0,Math.Max(0,Options.Tools.Count-1));}
    internal bool IsPresented=>Win32.IsWindowVisible(handle);
    internal Win32.POINT Center=>new(position.X+(int)(82*Scale),position.Y+(int)(82*Scale));
    private double CenterRadius=>Math.Min(70,32*Win32.Scale(position)/Scale);
    private void Pulse(double amount){pulseAmplitude=amount;pulseStarted=Environment.TickCount64;animation.Start();}
#if HYBRID_ACCEPTANCE_ONLY
    public VirtualDial(SettingsStore settings,bool presentationOnly=false,Action<uint,int,int>? presentationPointer=null,Action? presentationAbort=null)
#else
    public VirtualDial(SettingsStore settings)
#endif
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationPointer!=null&&(!presentationOnly||presentationAbort==null))throw new ArgumentException("Interactive presentation requires isolated callbacks.");
        this.presentationAbort=presentationAbort;
        if(presentationPointer!=null)presentationTouch=new(presentationPointer,presentationAbort!,()=>visible&&!closing&&nativeVisualState&&RoleGlassTouchReady,PresentationHit);
        this.presentationOnly=presentationOnly;if(!presentationOnly)sound=new DialSound();
#else
        sound=new DialSound();
#endif
        summon=new(Draw);summon.Finished+=CloseFinished;store=settings;callback=Procedure;
        var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=windowClass};
#if HYBRID_ACCEPTANCE_ONLY
        Win32.RegisterClass(ref cls);handle=Win32.CreateWindowEx(presentationOnly&&presentationPointer==null?0x080800A8u:0x08080088u,cls.lpszClassName,presentationOnly?"TouchToys Native TEST - Dial presentation":"虚拟 Dial · 软件模式",0x80000000,0,0,1,1,0,0,cls.hInstance,0);
#else
        Win32.RegisterClass(ref cls);handle=Win32.CreateWindowEx(0x08080088u,cls.lpszClassName,"虚拟 Dial · 软件模式",0x80000000,0,0,1,1,0,0,cls.hInstance,0);
#endif
        if(handle==0){summon.Dispose();sound?.Dispose();UnregisterClass(windowClass,cls.hInstance);throw new InvalidOperationException("Dial window creation failed.");}
#if HYBRID_ACCEPTANCE_ONLY
        Win32.SuppressFeedback(handle);if(!presentationOnly){OverlayOrder.Register(handle);mousePass=new(handle,()=>!Options.MouseEnabled);}
#else
        Win32.SuppressFeedback(handle);OverlayOrder.Register(handle);mousePass=new(handle,()=>!Options.MouseEnabled);
#endif
        position=DefaultPosition();savedX=Options.X;savedY=Options.Y;if(savedX.HasValue&&savedY.HasValue)position=new(savedX.Value,savedY.Value);fx=position.X;fy=position.Y;
        var queue=DispatcherQueue.GetForCurrentThread();
        rotationOutput=new OverlayTimer(queue);rotationOutput.Interval=TimeSpan.FromMilliseconds(16);rotationOutput.IsRepeating=false;rotationOutput.Tick+=(_,_)=>FlushRotation();
        hold=new OverlayTimer(queue);hold.IsRepeating=false;hold.Tick+=(_,_)=>{if(pressed&&center&&!moving){click?.Stop();taps=0;SetMenu(true);held=true;Pulse(.045);Draw();}};
        labelTimer=new OverlayTimer(queue);labelTimer.Interval=TimeSpan.FromSeconds(3);labelTimer.IsRepeating=false;labelTimer.Tick+=(_,_)=>{if(!pressed){showLabel=false;Draw();}};
        idle=new OverlayTimer(queue);idle.IsRepeating=false;idle.Tick+=(_,_)=>{if(!pressed&&!menu){isIdle=true;animation?.Start();}};
        click=new OverlayTimer(queue);click.IsRepeating=false;click.Interval=TimeSpan.FromMilliseconds(DoubleClickTime());click.Tick+=(_,_)=>FlushClick();
        animation=new OverlayTimer(queue);animation.Interval=TimeSpan.FromMilliseconds(16);animation.Tick+=(_,_)=>Animate();
#if HYBRID_ACCEPTANCE_ONLY
        store.Changed+=StoreSettingsChanged;AccentTheme.Changed+=Draw;if(!presentationOnly)OverlayOrder.ForegroundChanged+=ForegroundChanged;
#else
        store.Changed+=StoreSettingsChanged;AccentTheme.Changed+=Draw;OverlayOrder.ForegroundChanged+=ForegroundChanged;
#endif
    }
    [DllImport("user32",EntryPoint="GetDoubleClickTime")] private static extern uint DoubleClickTime();
    private Win32.POINT DefaultPosition(){Win32.GetCursorPos(out var cursor);var work=Win32.Monitor(cursor).rcWork;return new(work.Left+(work.Width-(int)(Options.Size*Win32.Scale(cursor)))/2,work.Top+(work.Height-(int)(Options.Size*Win32.Scale(cursor)))/2);}
#if HYBRID_ACCEPTANCE_ONLY
    private double Scale=>Win32.Scale(nativeVisualState?nativeCenter:position)*Options.Size/164;
#else
    private double Scale=>Win32.Scale(position)*Options.Size/164;
#endif
    private string ToolName(DialSettings options)=>options.Tools.Count==0?"未设置工具":options.Tools[Math.Clamp(tool,0,options.Tools.Count-1)].Name;
    private void StoreSettingsChanged()
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly){SettingsChanged();return;}
#endif
        if(store.ChangesInclude(SettingsChangeScope.Dial))SettingsChanged();
    }
#if HYBRID_ACCEPTANCE_ONLY
    private void SettingsChanged(){if(disposed)return;if(presentationTouch!=null){presentationAbort?.Invoke();return;}if(!Options.MouseEnabled&&mousePressed){CancelInput();}tool=Math.Clamp(tool,0,Math.Max(0,Options.Tools.Count-1));if(savedX!=Options.X||savedY!=Options.Y){savedX=Options.X;savedY=Options.Y;position=savedX.HasValue&&savedY.HasValue?new(savedX.Value,savedY.Value):DefaultPosition();fx=position.X;fy=position.Y;}Draw();}
#else
    private void SettingsChanged(){if(disposed)return;if(!Options.MouseEnabled&&mousePressed){CancelInput();}tool=Math.Clamp(tool,0,Math.Max(0,Options.Tools.Count-1));if(savedX!=Options.X||savedY!=Options.Y){savedX=Options.X;savedY=Options.Y;position=savedX.HasValue&&savedY.HasValue?new(savedX.Value,savedY.Value):DefaultPosition();fx=position.X;fy=position.Y;}Draw();}
#endif
    public void SetSuppressed(bool value){if(disposed||suppressed==value)return;suppressed=value;if(value){closing=false;CancelInput();summon.Stop();idle.Stop();labelTimer.Stop();animation.Stop();hint?.Hide();DesktopVisibility.HideFeatureWindow(handle);}else if(visible){Wake();summon.Start();Draw();}}
    private void CancelInput(){rotationOutput.Stop();pendingAngle=scrollRemainder=0;pressed=mousePressed=moving=momentum=false;Win32.ReleaseOwnedCapture(handle);contacts.Clear();twoFinger=false;hold.Stop();click.Stop();taps=0;menu=false;outerScale=menuFrom=1;menuStarted=0;}
    internal void PositionAt(Win32.POINT point){if(disposed)return;CancelInput();double targetScale=Win32.Scale(point)*Options.Size/164;var screen=Win32.Monitor(point).rcMonitor;var placed=GestureGeometry.CenteredOverlay(point.X,point.Y,(int)(164*targetScale),(int)(164*targetScale),screen.Left,screen.Top,screen.Width,screen.Height);position=new(placed.X,placed.Y);fx=position.X;fy=position.Y;SavePosition();}
    public void Toggle()
    {
        if(disposed||closing)return;
        if(!visible){visible=true;Wake();summon.Start();Draw();if(disposed)return;
#if HYBRID_ACCEPTANCE_ONLY
            if(sharedPrepared&&glass!=null&&!glassFailed){Win32.ShowWindow(handle,4);glassTimeout?.Start();if(!glass.Start())GlassFailure();}
#endif
            VisibilityChanged?.Invoke();}
        else{CancelInput();idle.Stop();labelTimer.Stop();hint?.Hide();closing=true;summon.StartReverse(450);}
    }
    private void CloseFinished()
    {
        if(disposed||!closing)return;closing=false;visible=false;animation.Stop();Win32.ShowWindow(handle,0);VisibilityChanged?.Invoke();
    }
    private void Wake(){if(disposed||!visible||suppressed)return;showLabel=true;isIdle=false;labelTimer.Stop();labelTimer.Start();idle.Stop();idle.Interval=TimeSpan.FromMilliseconds(Math.Max(1,Options.IdleSeconds*1000));idle.Start();if(visible&&!suppressed)animation.Start();}
    private Win32.POINT Bound(){var area=Win32.Monitor(position).rcMonitor;int size=(int)Math.Ceiling(164*Scale);return new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-size)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-size)));}
#if HYBRID_ACCEPTANCE_ONLY
    private void SavePosition(){if(disposed||presentationOnly)return;savedX=Options.X=position.X;savedY=Options.Y=position.Y;store.Save();}
#else
    private void SavePosition(){if(disposed)return;savedX=Options.X=position.X;savedY=Options.Y=position.Y;store.Save();}
#endif
    private void Animate()
    {
        if(disposed)return;long generation=animation.Generation;
        if(momentum){var target=Bound();vx=(vx+(target.X-fx)*.018)*.8;vy=(vy+(target.Y-fy)*.018)*.8;fx+=vx*16;fy+=vy*16;position=new((int)Math.Round(fx),(int)Math.Round(fy));if(Math.Abs(vx)+Math.Abs(vy)<.06){position=Bound();fx=position.X;fy=position.Y;momentum=false;SavePosition();}}
        double elapsed=(Environment.TickCount64-pulseStarted)/260d;pulseScale=elapsed>=1?1:1+pulseAmplitude*Math.Sin(Math.PI*elapsed);
        double menuTime=(Environment.TickCount64-menuStarted)/450d,menuTarget=menu?1.5:1;outerScale=menuTime>=1?menuTarget:menuTarget+(menuFrom-menuTarget)*Math.Exp(-8*menuTime)*Math.Cos(12*menuTime);
        double size=pressed?1.035:1,alpha=isIdle?Options.IdleOpacity:Options.Opacity;
        pressScale=GestureGeometry.Ease(pressScale,size,.24,.001);opacity=GestureGeometry.Ease(opacity,alpha,.2,.003);Draw();
        if(disposed||generation!=animation.Generation)return;
        if(!momentum&&menuTime>=1&&elapsed>=1&&pressScale==size&&opacity==alpha)animation.Stop();
    }
    private double Angle(Win32.POINT p)=>Math.Atan2(p.Y-position.Y-82*Scale,p.X-position.X-82*Scale)*180/Math.PI;
    private void Down(Win32.POINT p)
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly)return;
#endif
        if(pressed||suppressed||!visible)return;Wake();momentum=false;vx=vy=0;pressed=true;held=moving=false;origin=lastPoint=p;initial=position;lastMoved=Environment.TickCount64;
        double x=(p.X-position.X)/Scale-82,y=(p.Y-position.Y)/Scale-82;center=x*x+y*y<CenterRadius*CenterRadius;
        shake.Reset(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),lastMoved);angle=Angle(p);remainder=0;pendingAngle=scrollRemainder=0;
        hold.Interval=TimeSpan.FromMilliseconds(Options.HoldSeconds*1000);if(center)hold.Start();Draw();
    }
    private void Move(Win32.POINT p)
    {
        if(!pressed)return;
        if(center||twoFinger){if(Math.Max(Math.Abs(p.X-origin.X),Math.Abs(p.Y-origin.Y))<8*Win32.Scale(p)&&!moving)return;moving=true;hold.Stop();click.Stop();taps=0;
            long now=Environment.TickCount64;double dt=Math.Max(8,now-lastMoved);vx=.4*vx+.6*(p.X-lastPoint.X)/dt;vy=.4*vy+.6*(p.Y-lastPoint.Y)/dt;lastMoved=now;lastPoint=p;
            fx=initial.X+p.X-origin.X;fy=initial.Y+p.Y-origin.Y;position=new((int)fx,(int)fy);
            if(Options.ShakeToClose&&shake.Add(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),now)){Toggle();return;}Draw();return;}
        if(!moving&&Math.Max(Math.Abs(p.X-origin.X),Math.Abs(p.Y-origin.Y))<1*Win32.Scale(p))return;
        double next=Angle(p),delta=(next-angle+540)%360-180;angle=next;
        if(menu){if(Math.Abs(delta)<.2)return;moving=true;hold.Stop();int selectedTool=GestureGeometry.DialIndex(next+180,Options.Tools.Count);if(tool!=selectedTool){tool=selectedTool;ShowSelectionHint();}Wake();Draw();return;}
        if(Options.Tools.Count>0&&Options.Tools[tool].Preset is "Scroll" or "Volume"){
            hold.Stop();moving=true;pendingAngle+=delta;if(!rotationOutput.IsRunning)rotationOutput.Start();Wake();Draw();return;
        }
        remainder+=delta*Options.Sensitivity;
        Draw();if(Math.Abs(remainder)<15)return;hold.Stop();moving=true;int steps=Math.Clamp((int)(remainder/15),-8,8);remainder-=steps*15;
        try{for(int i=0;i<Math.Min(8,Math.Abs(steps));i++)Rotate(Math.Sign(steps));}catch(Exception error){Diagnostics.Error(error,"Dial.Rotate");App.CurrentApp.Report(error.Message);}Wake();Draw();
    }
    private void Rotate(int direction)
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly)return;
#endif
        if(Options.Tools.Count==0)return;var selected=Options.Tools[tool];var behavior=direction>0?selected.Clockwise:selected.CounterClockwise;if(!behavior.Enabled)return;Diagnostics.State("Dial",$"旋转工具类型={selected.Preset}");
        switch(selected.Preset){
            case "Volume":SystemControl.SendKeys(new[]{direction>0?0xAF:0xAE});break;
            case "Scroll":KeyboardInput.Wheel(-direction*120);break;
            case "Zoom":SystemControl.SendKeys(new[]{0x11,direction>0?0xBB:0xBD});break;
            case "Undo":SystemControl.SendKeys(new[]{0x11,direction>0?0x59:0x5A});break;
            default:Trigger?.Invoke(direction>0?selected.Clockwise:selected.CounterClockwise);break;
        }
        if(Options.RotationSound)sound?.Tick();ShowBehaviorHint(behavior,selected.RotationHint(direction,ActionNames.Describe(behavior)),selected.Preset);
    }
    private void FlushRotation()
    {
        if(disposed)return;
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly){rotationOutput.Stop();pendingAngle=0;return;}
#endif
        rotationOutput.Stop();double delta=pendingAngle;pendingAngle=0;if(delta==0||Options.Tools.Count==0)return;
        var selected=Options.Tools[tool];var behavior=delta>0?selected.Clockwise:selected.CounterClockwise;if(!behavior.Enabled)return;
        try{
            if(selected.Preset=="Volume"){
                // Send the hardware volume key instead of changing the endpoint
                // directly. This gives the normal Windows volume OSD and keeps the
                // dial acting like a physical volume control.
                int steps=Math.Clamp((int)Math.Round(Math.Abs(DialMotion.VolumeDelta(delta,Options.Sensitivity))/2),1,8);
                for(int i=0;i<steps;i++)SystemControl.SendKeys(new[]{delta>0?0xAF:0xAE});
            }
            else if(selected.Preset=="Scroll"){
                scrollRemainder+=DialMotion.WheelDelta(delta,Options.Sensitivity);int amount=(int)scrollRemainder;scrollRemainder-=amount;if(amount==0)return;
                KeyboardInput.Wheel(amount);
            }else return;
            if(Options.RotationSound)sound?.Tick();ShowBehaviorHint(behavior,selected.RotationHint(Math.Sign(delta),ActionNames.Describe(behavior)),selected.Preset);
        }catch(Exception error){Diagnostics.Error(error,"Dial.Continuous");App.CurrentApp.Report("旋钮操作暂时不可用："+error.Message);}
    }
    private string selectionHint="";
    internal void CheckSelectionHint(){SetMenu(true);if(selectionHint!=Options.Tools[tool].Name)throw new InvalidOperationException("工具选择未显示提示");SetMenu(false);}
    private void ShowSelectionHint(){if(disposed||!Options.CenterToolHint||Options.Tools.Count==0)return;var selected=Options.Tools[tool];selectionHint=selected.Name;hint??=new();hint.Show(new GestureAction{Label=selected.Name,Icon=""},Center,0);}
    private void ShowBehaviorHint(GestureAction action,string fallback,string preset="")
    {
        if(disposed||!Options.CenterToolHint)return;hint??=new CenterHint();
        string defaultIcon="";
        string label=action.Label.Length>0?Localization.T(action.Label):string.IsNullOrWhiteSpace(fallback)?ActionNames.Describe(action):Localization.T(fallback);
        hint.Show(new GestureAction{Label=label,Icon=action.Icon.Length>0?action.Icon:defaultIcon,IconPath=action.IconPath,IconFont=action.IconFont,TextColor=action.TextColor,TextOpacity=action.TextOpacity},Center,1.5,rectangle:true);
    }
#if HYBRID_ACCEPTANCE_ONLY
    private void FlushClick(){if(disposed)return;click.Stop();if(presentationOnly){taps=0;return;}int count=taps;taps=0;if(count<=0||!visible||suppressed)return;if(count>1){SetMenu(!menu);Pulse(menu?.045:-.05);Wake();Draw();}else if(!outerTap&&Options.Tools.Count>0&&Options.Tools[tool].Tap is {Enabled:true,Kind:not ActionKind.None} action){Trigger?.Invoke(action);ShowBehaviorHint(action,ActionNames.Describe(action));}}
#else
    private void FlushClick(){if(disposed)return;click.Stop();int count=taps;taps=0;if(count<=0||!visible||suppressed)return;if(count>1){SetMenu(!menu);Pulse(menu?.045:-.05);Wake();Draw();}else if(!outerTap&&Options.Tools.Count>0&&Options.Tools[tool].Tap is {Enabled:true,Kind:not ActionKind.None} action){Trigger?.Invoke(action);ShowBehaviorHint(action,ActionNames.Describe(action));}}
#endif
    private void Up()
    {
        if(!pressed)return;FlushRotation();pressed=false;hold.Stop();
        if(moving&&center){if(Environment.TickCount64-lastMoved>100)vx=vy=0;vx=Math.Clamp(vx,-1.2,1.2);vy=Math.Clamp(vy,-1.2,1.2);momentum=true;}
        else if(!moving&&!held){if(menu){click.Stop();taps=0;SetMenu(false);hint?.Hide();Pulse(-.05);}else{if(taps>0&&outerTap==center){click.Stop();taps=0;}outerTap=!center;taps++;click.Stop();if(taps>1)FlushClick();else click.Start();}}
        moving=false;Wake();Draw();
    }
    private void TouchInput(uint message,uint id,Win32.POINT point,uint flags)
    {
        if((flags&0x8000)!=0){CancelInput();return;}
            if(message==0x246){contacts[id]=point;if(contacts.Count>2){CancelInput();return;}if(contacts.Count==1){pointer=id;Down(point);}else if(contacts.Count==2){twoFinger=true;center=true;held=true;moving=true;hold.Stop();click.Stop();taps=0;origin=lastPoint=Centroid();initial=position;vx=vy=0;}}
            else if(contacts.ContainsKey(id)){contacts[id]=point;if(message==0x245){if(twoFinger&&contacts.Count>=2)Move(Centroid());else if(!twoFinger&&id==pointer)Move(point);}else {contacts.Remove(id);if(contacts.Count==0){Up();twoFinger=false;}else if(twoFinger){vx=vy=0;}}}
    }
#if HYBRID_ACCEPTANCE_ONLY
    private bool PresentationHit(Win32.POINT p){
        var dx=(p.X-(double)nativeCenter.X)/Scale;var dy=(p.Y-(double)nativeCenter.Y)/Scale;
        // Do not submit a contact outside the native state's logical hit radius,
        // even when the legacy menu's close animation is still expanding/shrinking.
        var radius=Math.Min(78*outerScale+4,menu?123:82);
        return dx*dx+dy*dy<=radius*radius;
    }
    private nint PresentationWindowProc(nint h,uint msg,nuint wp,nint lp){
        if(presentationTouch!=null)return presentationTouch.Procedure(h,msg,wp,lp);
        if(msg==0x84)return -1;
        if(msg is 0x21 or 0x24B)return 3;
        if(msg==0x10){if(visible&&!closing)Toggle();return 0;}
        return Win32.DefWindowProc(h,msg,wp,lp);
    }
#endif
    private nint Procedure(nint h,uint message,nuint w,nint l)
    {
        if(disposed)return Win32.DefWindowProc(h,message,w,l);
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly)return PresentationWindowProc(h,message,w,l);
#else
        if(message is 0x47 or 0x18 or 0x7e or 0x2e0 or 0x1a or 0x1d or 0x31a or 0x31e)frame.Invalidate();
#endif
        if(message==0x21)return 3;if(message==0x20){Win32.SetCursor(Win32.ArrowCursor);return 1;}
        if(message is 0x246 or 0x245 or 0x247){uint id=(uint)w&0xffff;if(Win32.GetPointerInfo(id,out var info)&&info.pointerType is 2 or 3){TouchInput(message,id,info.ptPixelLocation,info.pointerFlags);return 0;}}
        if(message is 0x201 or 0x200 or 0x202){if(!Options.MouseEnabled)return 0;if(((ulong)Win32.GetMessageExtraInfo()&0xffffff00)==0xff515700)return 0;Win32.GetCursorPos(out var p);if(message==0x201&&!pressed){mousePressed=true;Down(p);if(!pressed||!Win32.TryCapture(h))CancelInput();}else if(message==0x200&&mousePressed)Move(p);else if(message==0x202&&mousePressed){mousePressed=false;Up();Win32.ReleaseOwnedCapture(h);}return 0;}
        if(message==0x24c)CancelInput();if(message==0x215&&mousePressed)CancelInput();
        return Win32.DefWindowProc(h,message,w,l);
    }
    private void Draw()
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(disposed||(!visible&&!sharedStaging)||suppressed||glassFailed||glassChanging)return;
#else
        if(disposed||!visible||suppressed)return;
#endif
        // Resolve the live profile once for this entire synchronous raster.
        var options=Options;
        double dpi=Win32.Scale(position);
#if HYBRID_ACCEPTANCE_ONLY
        double scale=(nativeVisualState?Win32.Scale(nativeCenter):dpi)*options.Size/164;
#else
        double scale=dpi*options.Size/164;
#endif
        double extent=Math.Max(94,Math.Ceiling(78*outerScale+16));int side=Math.Max(1,(int)Math.Ceiling(2*extent*scale));var drawPosition=new Win32.POINT(position.X-(int)((extent-82)*scale),position.Y-(int)((extent-82)*scale));
        var reveal=summon.Sample(CenterRadius/78);
        float outerRadius=(float)(78*outerScale*reveal.Outer),radius=(float)(78*reveal.Inner);
        bool outlineVisible=moving&&center&&options.MoveOutline,pointerVisible=PointerVisible;
        int menuTools=menu?options.Tools.Count:0;
        var accent=Color.Empty;if(outlineVisible||menuTools>0){var themeColor=AccentTheme.Color;accent=Color.FromArgb(themeColor.R,themeColor.G,themeColor.B);}
        double textReveal=Math.Clamp((summon.Progress-.95)/.05,0,1);
        string? label=(showLabel||menu)&&textReveal>0?ToolName(options):null;
        float fontSize=label!=null?(float)(12*dpi/scale):0;
        float transform=(float)(pressScale*pulseScale);
        byte alpha=(byte)(255*Math.Clamp(opacity,0,1));
#if !HYBRID_ACCEPTANCE_ONLY
        var raster=new DialRasterKey(side,scale,extent,outerScale,transform,outerRadius,radius,options.OuterColor,options.InnerColor,
            outlineVisible,pointerVisible,pointerVisible||menuTools>0?angle:0,menuTools,accent.ToArgb(),label,label!=null?textReveal:0,fontSize);
        var plan=frame.Plan(raster,drawPosition.X,drawPosition.Y,alpha);
        if(plan==VisualFramePlan.Skip)return;
        frame.Invalidate();
        if(plan==VisualFramePlan.Move&&Win32.SetWindowPos(handle,0,drawPosition.X,drawPosition.Y,0,0,0x15)){
            Win32.ShowWindow(handle,4);frame.Presented(raster,drawPosition.X,drawPosition.Y,alpha);return;
        }
#endif
#if HYBRID_ACCEPTANCE_ONLY
        var glassMode=glassLease!=null;
        float glassOuter=0,glassInner=0;
#endif
        using var bitmap=new Bitmap(side,side,PixelFormat.Format32bppPArgb);
        using(var g=Graphics.FromImage(bitmap)){
            g.ScaleTransform((float)scale,(float)scale);g.SmoothingMode=SmoothingMode.AntiAlias;g.TranslateTransform((float)extent,(float)extent);g.ScaleTransform(transform,transform);g.TranslateTransform(-82,-82);
            using var body=NativeMaterial.Create(store.Value,"Dial",ColorTranslator.FromHtml(options.OuterColor),new RectangleF(4,4,156,156));
#if HYBRID_ACCEPTANCE_ONLY
            if(!glassMode&&outerRadius>.1f)g.FillEllipse(body,82-outerRadius,82-outerRadius,2*outerRadius,2*outerRadius);
            glassOuter=(float)(outerRadius*scale*pressScale*pulseScale);
#else
            if(outerRadius>.1f)g.FillEllipse(body,82-outerRadius,82-outerRadius,2*outerRadius,2*outerRadius);
#endif
            using var inner=NativeMaterial.Create(store.Value,"Dial",ColorTranslator.FromHtml(options.InnerColor),new RectangleF(4,4,156,156));g.FillEllipse(inner,82-radius,82-radius,2*radius,2*radius);
#if HYBRID_ACCEPTANCE_ONLY
            glassInner=(float)(radius*scale*pressScale*pulseScale);
#endif
            if(outlineVisible){using var outline=new Pen(Color.FromArgb(accent.R,accent.G,accent.B),4);g.DrawEllipse(outline,-4,-4,172,172);}
            if(pointerVisible){double opposite=(angle+180)*Math.PI/180;using var indicator=new Pen(Color.White,1.8f){StartCap=LineCap.Round,EndCap=LineCap.Round};g.DrawLine(indicator,82+(float)Math.Cos(opposite)*61,82+(float)Math.Sin(opposite)*61,82+(float)Math.Cos(opposite)*73,82+(float)Math.Sin(opposite)*73);}
            if(menuTools>0){using var mark=new Pen(Color.FromArgb(accent.R,accent.G,accent.B),3);float sweep=360f/menuTools,r=(float)(76.5*outerScale);g.DrawArc(mark,82-r,82-r,2*r,2*r,(float)(angle+180-sweep/2),Math.Max(.5f,sweep-2));}
            if(label!=null){using var font=new Font("Microsoft YaHei UI",fontSize,GraphicsUnit.Pixel);using var format=new StringFormat{Alignment=StringAlignment.Center,LineAlignment=StringAlignment.Center,Trimming=StringTrimming.EllipsisCharacter};using var textBrush=new SolidBrush(Color.FromArgb((int)Math.Round(255*textReveal),255,255,255));float textOffset=(float)((1-textReveal)*10);g.DrawString(label,font,textBrush,new RectangleF(86-radius,86-radius+textOffset,2*radius-8,2*radius-8),format);}
        }
#if HYBRID_ACCEPTANCE_ONLY
        if(glassMode){try{DrawGlassFrame(bitmap,drawPosition,(float)(extent*scale),glassOuter,glassInner,outlineVisible);}catch{GlassFailure();}return;}
#endif
        bool presented=LayeredFrame.Present(handle,bitmap,drawPosition,alpha);
        Win32.ShowWindow(handle,4);
#if !HYBRID_ACCEPTANCE_ONLY
        if(presented)frame.Presented(raster,drawPosition.X,drawPosition.Y,alpha);
#endif
    }
#if HYBRID_ACCEPTANCE_ONLY
    internal void ApplyPresentationVisual(NativeSettingsClient.DialVisual state){
        if(!presentationOnly||presentationTouch==null||disposed||!visible)return;
        bool changed=!nativeVisualState||nativeCenter.X!=state.X||nativeCenter.Y!=state.Y||pressed!=state.Pressed||center!=state.Inner||moving!=state.Moving||menu!=state.Menu||tool!=state.Tool||angle!=state.Angle;
        if(!changed)return;
        nativeVisualState=true;nativeCenter=new(state.X,state.Y);
        position=new(state.X-(int)(82*Scale),state.Y-(int)(82*Scale));fx=position.X;fy=position.Y;
        pressed=state.Pressed;center=state.Inner;moving=state.Moving;SelectedTool=state.Tool;angle=state.Angle;
        momentum=false;hold.Stop();click.Stop();rotationOutput.Stop();
        SetMenu(state.Menu);Wake();Draw();
    }
#endif
    internal async System.Threading.Tasks.Task CheckAsync()
    {
        Toggle();Win32.POINT P(int x,int y)=>new(position.X+(int)(x*Scale),position.Y+(int)(y*Scale));
        Down(P(82,82));for(int i=0;i<25&&!menu;i++)await System.Threading.Tasks.Task.Delay(100);if(!menu)throw new InvalidOperationException("Dial 长按工具菜单未展开。");Up();
        await System.Threading.Tasks.Task.Delay(500);if(Math.Abs(outerScale-1.5)>.005)throw new InvalidOperationException("Dial 选择模式未放大外圈至 1.5 倍。");
        Down(P(150,82));if(PointerVisible)throw new InvalidOperationException("选择模式仍显示旋转指针。");Move(P(82,150));Up();if(tool!=0)throw new InvalidOperationException("Dial 角度选择工具失败。");
        Down(P(82,82));Up();if(menu)throw new InvalidOperationException("Dial 点击未确认工具。");await System.Threading.Tasks.Task.Delay(500);if(Math.Abs(outerScale-1)>.005)throw new InvalidOperationException("Dial 确认后外圈未还原。");
        Down(P(82,82));Up();Down(P(82,82));Up();if(!menu)throw new InvalidOperationException("Dial 双击未进入选择模式。");Down(P(82,82));Up();
        Down(P(150,82));Up();Down(P(150,82));Up();if(!menu)throw new InvalidOperationException("Dial 外圈双击未进入选择模式。");
        var menuPosition=position;Down(P(82,82));Move(P(102,102));Up();if(!menu||(position.X==menuPosition.X&&position.Y==menuPosition.Y))throw new InvalidOperationException("Dial 选择模式拖动失败。");
        await System.Threading.Tasks.Task.Delay(500);Down(P(180,82));Up();if(menu)throw new InvalidOperationException("Dial 外圈单击未确认。");
        await System.Threading.Tasks.Task.Delay(500);
        var before=position;Down(P(82,82));Move(P(102,102));Up();if(position.X==before.X&&position.Y==before.Y)throw new InvalidOperationException("Dial 中心拖动失败。");
        await System.Threading.Tasks.Task.Delay(500);
        var twoStart=position;var first=P(40,82);var second=P(124,82);
        TouchInput(0x246,901,first,0);TouchInput(0x246,902,second,0);
        TouchInput(0x245,901,new(first.X+30,first.Y+20),0);TouchInput(0x245,902,new(second.X+30,second.Y+20),0);
        if(position.X!=twoStart.X+30||position.Y!=twoStart.Y+20)throw new InvalidOperationException("Dial 双指重心拖动失败。");
        TouchInput(0x247,901,new(first.X+30,first.Y+20),0);TouchInput(0x247,902,new(second.X+30,second.Y+20),0);
        if(menu||taps!=0)throw new InvalidOperationException("Dial 双指拖动误触点击。");await System.Threading.Tasks.Task.Delay(500);
        bool oldShake=Options.ShakeToClose;
        try{Options.ShakeToClose=true;var anchor=P(82,82);double dpi=Win32.Scale(anchor);Down(anchor);foreach(int offset in new[]{40,-40,40,-40})Move(new(anchor.X+(int)(offset*dpi),anchor.Y));if(visible)throw new InvalidOperationException("Dial 晃动未关闭。");}
        finally{Options.ShakeToClose=oldShake;if(visible)Toggle();}

    }
    internal void CheckToolBindings()
    {
        var original=Trigger;var tools=Options.Tools;int selected=tool;
        try{
            var a=new DialTool{Name="甲",Tap=new(){Kind=ActionKind.Keys,Keys=new(){65}},Clockwise=new(){Label="顺时针",Icon="\uE7A7"},CounterClockwise=new(){Label="逆时针"}};
            var b=new DialTool{Name="乙",Tap=new(){Kind=ActionKind.Keys,Keys=new(){66}}};Options.Tools=new(){a,b};
            var received=new System.Collections.Generic.List<GestureAction>();Trigger=received.Add;visible=true;suppressed=false;menu=false;outerTap=false;tool=0;taps=1;FlushClick();tool=1;taps=1;FlushClick();
            tool=0;Rotate(1);Rotate(-1);
            if(received.Count!=4||!ReferenceEquals(received[0],a.Tap)||!ReferenceEquals(received[1],b.Tap)||!ReferenceEquals(received[2],a.Clockwise)||!ReferenceEquals(received[3],a.CounterClockwise))throw new InvalidOperationException("Dial 没有按当前工具分发三个独立行为。");
        }finally{Options.Tools=tools;tool=selected;Trigger=original;visible=false;hint?.Hide();}
    }
    public void Dispose(){if(disposed)return;disposed=true;
#if HYBRID_ACCEPTANCE_ONLY
        glassTimeout?.Dispose();
#endif
        rotationOutput.Dispose();hold.Dispose();labelTimer.Dispose();animation.Dispose();idle.Dispose();click.Dispose();summon.Dispose();
#if HYBRID_ACCEPTANCE_ONLY
        if(sharedPrepared)Win32.ShowWindow(handle,0);bool released=glass==null||glass.Close();if(!released)Diagnostics.Error(new InvalidOperationException("Dial glass terminal release unconfirmed."),"DialGlass.Close");glass=null;if(sharedPrepared&&released&&!OriginalGlassBridge.UnprepareSharedWindow(handle))Diagnostics.Error(new InvalidOperationException("Dial shared exclusion release unconfirmed."),"DialGlass.Unprepare");sharedPrepared=false;glassLease=null;
#endif
#if HYBRID_ACCEPTANCE_ONLY
        presentationTouch?.Reset();CancelInput();sound?.Dispose();mousePass?.Dispose();store.Changed-=StoreSettingsChanged;OverlayOrder.ForegroundChanged-=ForegroundChanged;hint?.Dispose();AccentTheme.Changed-=Draw;if(!presentationOnly)OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(windowClass,Win32.GetModuleHandle(null));}
#else
        CancelInput();sound?.Dispose();mousePass?.Dispose();store.Changed-=StoreSettingsChanged;OverlayOrder.ForegroundChanged-=ForegroundChanged;hint?.Dispose();AccentTheme.Changed-=Draw;OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(windowClass,Win32.GetModuleHandle(null));}
#endif
}

