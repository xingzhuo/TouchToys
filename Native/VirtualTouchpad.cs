using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using Microsoft.UI.Dispatching;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal sealed class VirtualTouchpad:IDisposable
{
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
#if HYBRID_ACCEPTANCE_ONLY
    private readonly PresentationTouchWindow? presentationTouch;
    private readonly Action? presentationAbort;
    private NativeSettingsClient.PadVisual? nativeVisual;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    // Leased glass state is not part of the ordinary touchpad.
    private BallPresentationSession? glassLease;
    private BallGlassStyle glassStyle;
    private OriginalGlassBridge? glass;
    private OverlayTimer? glassTimeout;
    private bool glassReady,glassFailed,glassChanging,sharedPrepared;
    private nint glassMonitor,layeredStyle;
    private int glassWidth,glassHeight;
    private byte[]? glassForeground;
    [DllImport("user32",EntryPoint="GetWindowLongPtrW",SetLastError=true)]private static extern nint ReadStyle(nint h,int index);
    [DllImport("user32",EntryPoint="SetWindowLongPtrW",SetLastError=true)]private static extern nint WriteStyle(nint h,int index,nint value);
    [DllImport("gdi32")]private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int ellipseWidth,int ellipseHeight);
    [DllImport("user32")]private static extern int SetWindowRgn(nint h,nint region,bool redraw);
    internal async System.Threading.Tasks.Task<bool> TryPrepareSharedGlassAsync(BallPresentationSession lease){
        if(!presentationOnly||disposed||shown||Win32.IsWindowVisible(handle)||glassLease!=null||!lease.Live)return lease.SharedUnavailable("hidden HWND or lease precondition");
        var grant=lease.PadGrant.Geometry;
        position=new(grant.X,grant.Y);nativeVisual=new(grant,0,false,false,false,false);
        int w=Width,h=Height;
        var monitor=Win32.MonitorFromPoint(new(position.X+w/2,position.Y+h/2),2);var bounds=Win32.Monitor(position).rcMonitor;
        if(monitor==0||!PadGlassGeometry.TryCreate(position.X,position.Y,w,h,Scale,bounds.Left,bounds.Top,bounds.Right,bounds.Bottom,out var geometry))return lease.SharedUnavailable("initial monitor geometry");
        glassLease=lease;glassChanging=true;
        try{
            RenderSurface();
            var pixels=glassForeground??throw new InvalidOperationException("Pad shared foreground unavailable.");
            var shape=new OriginalGlassBridge.Shape{Left=geometry.Inset,Top=geometry.Inset,Right=geometry.Right,Bottom=geometry.Bottom,
                Radius=geometry.Radius,Opacity=(float)Math.Clamp(fade.Value,0,1)};
            layeredStyle=ReadStyle(handle,-20);
            if((layeredStyle&0x80000)==0||!SetStyle(layeredStyle&~(nint)0x80000)||
                !Win32.SetWindowPos(handle,-1,position.X,position.Y,w,h,0x10)||!GlassRegion(w,h,geometry))
                throw new InvalidOperationException("Pad shared hidden conversion failed.");
            int prepared=OriginalGlassBridge.PrepareSharedWindow(handle);
            if(prepared<0)throw new InvalidOperationException("Pad shared preparation uncertain.");
            sharedPrepared=prepared==1;
            var offer=sharedPrepared?await lease.AcquireSharedBackdropAsync():null;
            if(disposed||glassFailed||!lease.Live){
                if(offer!=null)OriginalGlassBridge.DiscardSharedOffer(offer);
                if(!disposed)GlassFailure();return false;
            }
            if(offer==null){
                if(sharedPrepared&&!OriginalGlassBridge.UnprepareSharedWindow(handle))throw new InvalidOperationException("Pad shared exclusion rollback failed.");
                sharedPrepared=false;
                if(SetWindowRgn(handle,0,true)==0||!SetStyle(layeredStyle))throw new InvalidOperationException("Pad shared style rollback failed.");
                glassLease=null;ReleaseSurface();return lease.SharedUnavailable(prepared==0?"bridge preparation: "+OriginalGlassBridge.SharedPreparationDetail:"native broker refused shared offer");
            }
            glassStyle=offer.Style;
            glass=new OriginalGlassBridge(queue,()=>lease.Live,GlassFailure,()=>{glassReady=true;glassTimeout?.Stop();});
            if(glass.AttachShared(handle,lease.PadGrant.Token,lease.BackendPid,offer,shape,w,h,pixels)!=1)
                throw new InvalidOperationException("Pad shared attachment failed.");
            glassMonitor=monitor;glassWidth=w;glassHeight=h;
            glassTimeout?.Dispose();glassTimeout=new OverlayTimer(queue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
            glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
            return true;
        }catch{GlassFailure();throw;}
        finally{glassChanging=false;}
    }
    internal void PrepareGlass(BallPresentationSession lease,BallGlassStyle style){
        if(!presentationOnly||disposed||shown||Win32.IsWindowVisible(handle)||!lease.Live||glassLease!=null)throw new InvalidOperationException("Pad glass requires hidden live presentation.");
        glassLease=lease;glassStyle=style;ReleaseSurface();
    }
    private void GlassFailure(){
        if(glassFailed||disposed)return;
        glassFailed=true;glassReady=false;glassTimeout?.Stop();Win32.ShowWindow(handle,0);presentationAbort?.Invoke();
    }
    private bool SetStyle(nint style){
        Marshal.SetLastPInvokeError(0);var before=WriteStyle(handle,-20,style);
        return (before!=0||Marshal.GetLastPInvokeError()==0)&&ReadStyle(handle,-20)==style&&Win32.SetWindowPos(handle,0,0,0,0,0,0x37);
    }
    private bool GlassRegion(int width,int height,PadGlassGeometry geometry){
        int inset=geometry.RegionInset,diameter=geometry.RegionDiameter;
        var region=CreateRoundRectRgn(inset,inset,width-inset+1,height-inset+1,diameter,diameter);
        if(region==0)return false;
        if(SetWindowRgn(handle,region,true)!=0)return true;
        Win32.DeleteObject(region);return false;
    }
    private void CleanLayeredFallback(){
        glass=null;glassLease=null;glassReady=false;glassTimeout?.Stop();ReleaseSurface();Draw();
    }
    private void PresentGlass(){
        var lease=glassLease;
        if(lease==null||!lease.Live||glassForeground==null){GlassFailure();return;}
        int w=surfaceWidth,h=surfaceHeight;
        var monitor=Win32.MonitorFromPoint(new(position.X+w/2,position.Y+h/2),2);
        var bounds=Win32.Monitor(position).rcMonitor;
        bool fits=PadGlassGeometry.TryCreate(position.X,position.Y,w,h,surfaceScale,bounds.Left,bounds.Top,bounds.Right,bounds.Bottom,out var geometry)&&monitor!=0;
        if(!fits||(glass!=null&&monitor!=glassMonitor)){
            if(glass!=null)GlassFailure();else CleanLayeredFallback();
            return;
        }
        var shape=new OriginalGlassBridge.Shape{Left=geometry.Inset,Top=geometry.Inset,Right=geometry.Right,Bottom=geometry.Bottom,
            Radius=geometry.Radius,Opacity=(float)Math.Clamp(fade.Value,0,1)};
        if(glass==null){
            if(Win32.IsWindowVisible(handle)){GlassFailure();return;}
            layeredStyle=ReadStyle(handle,-20);
            if((layeredStyle&0x80000)==0){GlassFailure();return;}
            glassChanging=true;bool refused=false;
            try{
                if(!SetStyle(layeredStyle&~(nint)0x80000)||!Win32.SetWindowPos(handle,-1,position.X,position.Y,w,h,0x10)||!GlassRegion(w,h,geometry)){GlassFailure();return;}
                glass=new OriginalGlassBridge(queue,()=>lease.Live,GlassFailure,()=>{glassReady=true;glassTimeout?.Stop();});
                int result=glass.Attach(handle,lease.PadGrant.Token,lease.BackendPid,glassStyle,shape,w,h,glassForeground);
                if(result==0){
                    if(!glass.Close()||SetWindowRgn(handle,0,true)==0||!SetStyle(layeredStyle)){GlassFailure();return;}
                    refused=true;
                }else if(result!=1){GlassFailure();return;}
                else{
                    glassMonitor=monitor;glassWidth=w;glassHeight=h;
                    glassTimeout?.Dispose();glassTimeout=new OverlayTimer(queue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
                    glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
                }
            }finally{glassChanging=false;}
            if(refused)CleanLayeredFallback();
            return;
        }
        bool resized=w!=glassWidth||h!=glassHeight;
        if(!Win32.SetWindowPos(handle,-1,position.X,position.Y,w,h,0x10)||(resized&&!GlassRegion(w,h,geometry))||
            !glass.Update(shape,w,h,glassForeground)){GlassFailure();return;}
        if(resized){glassWidth=w;glassHeight=h;if(shown)glassTimeout?.Start();}
    }
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private bool RoleGlassTouchReady
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return !glassFailed&&!glassChanging&&(glassLease==null||glassReady);
#else
            return true;
#endif
        }
    }
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private readonly bool presentationOnly;private readonly MousePassthrough? mousePass;private readonly SettingsStore store;private readonly Win32.WndProc callback;private readonly nint handle;private readonly string cls;
#else
    private readonly MousePassthrough? mousePass;private readonly SettingsStore store;private readonly Win32.WndProc callback;private readonly nint handle;private readonly string cls;
#endif
    private readonly IdleOpacity fade;private readonly Action<PadEvent> dispatch;private readonly TouchpadGesture gesture;private readonly Dictionary<uint,int> buttons=new();private Win32.POINT position,handleStart,positionStart;private uint? handlePointer;private bool shown;private double wheelRemainder;private string stamp="";private nint surfaceBitmap;private int surfaceWidth,surfaceHeight;private PadRasterKey surfaceStamp;
#if HYBRID_ACCEPTANCE_ONLY
    private double surfaceScale;
#endif
    public event Action<GestureAction>? Trigger;
    private readonly DispatcherQueue queue;private readonly OverlayTimer gestureTimer;
    private readonly TouchpadMiddleGesture middle;private uint? middlePointer;private double middleSteps;private string middleDirection="";
    private double moveX,moveY,horizontalWheel;
    private bool Bound(int count,string kind)=>Options.Gestures.Any(b=>b.Fingers==count&&b.Gesture==kind&&b.Action.Enabled&&b.Action.Kind!=ActionKind.None);
    private bool MiddleBound(string kind)=>Options.MiddleActions.TryGetValue(kind,out var action)&&action.Enabled&&action.Kind!=ActionKind.None;
#if HYBRID_ACCEPTANCE_ONLY
    private void Run(GestureAction action){if(disposed||!shown||presentationOnly||!action.Enabled||action.Kind==ActionKind.None)return;long epoch=actionEpoch.Current;queue.TryEnqueue(()=>{if(!disposed&&shown&&!DesktopVisibility.Locked&&actionEpoch.Allows(epoch)&&(cursorOverlay==null||InputDesktopState.CanInteract()))Trigger?.Invoke(action);});}
#else
    private void Run(GestureAction action){if(disposed||!shown||!action.Enabled||action.Kind==ActionKind.None)return;long epoch=actionEpoch.Current;queue.TryEnqueue(()=>{if(!disposed&&shown&&!DesktopVisibility.Locked&&actionEpoch.Allows(epoch)&&(cursorOverlay==null||InputDesktopState.CanInteract()))Trigger?.Invoke(action);});}
#endif
    private void RunGesture(int count,string kind){var binding=Options.Gestures.FirstOrDefault(b=>b.Fingers==count&&b.Gesture==kind);if(binding!=null)Run(binding.Action);}
    private void MiddleEvent(string kind,double distance){
        if(!Options.MiddleActions.TryGetValue(kind,out var action)||!action.Enabled||action.Kind==ActionKind.None)return;
        if(kind is "Up" or "Down"){
            int key=kind=="Up"?0x204:0x205;
            if(action.Kind==ActionKind.Keys&&action.Keys.Count==1&&action.Keys[0]==key){dispatch(new("Wheel",Y:distance*(kind=="Up"?3:-3)));return;}
            if(middleDirection!=kind){middleDirection=kind;middleSteps=0;}middleSteps+=distance;
            while(middleSteps>=18){middleSteps-=18;Run(action);}
        }else Run(action);
    }
    private void UpdateGestureTimer(){if(disposed||!shown||DesktopVisibility.Locked){gestureTimer.Stop();return;}if(gesture.NeedsTick||middle.NeedsTick){if(!gestureTimer.IsRunning)gestureTimer.Start();}else gestureTimer.Stop();}
    private TouchpadLayout Layout=>new(VisualWidth,VisualHeight,Options.EffectiveButtonPlacement,Options.MiddleWidth,Options.MiddleHeight);
    private double ButtonTop=>Layout.LeftButton.Top;
    private const int ButtonHeight=64;private readonly ShakeDetector shake=new();private readonly HashSet<uint> touches=new();private readonly TouchpadCursor? cursorOverlay;private bool resizing,cursorSaved;private static bool cursorFault;internal static bool CursorReleaseConfirmed=>!cursorFault;private Win32.POINT cursorBeforeTouch;private double initialWidth,initialHeight;
    private VirtualTouchpadSettings Options=>store.Value.VirtualTouchpad;
#if HYBRID_ACCEPTANCE_ONLY
    private double VisualWidth=>nativeVisual?.Geometry.Width??Options.Width;
#else
    private double VisualWidth=>Options.Width;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private double VisualHeight=>nativeVisual?.Geometry.Height??Options.Height;
#else
    private double VisualHeight=>Options.Height;
#endif
    private double Scale=>Win32.Scale(position);private int Width=>(int)Math.Round(VisualWidth*Scale);private int Height=>(int)Math.Round(VisualHeight*Scale);
#if HYBRID_ACCEPTANCE_ONLY
    public VirtualTouchpad(SettingsStore store,Action<PadEvent>? testOutput=null,bool presentationOnly=false,Func<PresentationRawContacts.Sample,bool>? presentationPointer=null,Action? presentationAbort=null){this.presentationOnly=presentationOnly;this.presentationAbort=presentationAbort;this.store=store;
#else
    public VirtualTouchpad(SettingsStore store,Action<PadEvent>? testOutput=null){this.store=store;
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly&&presentationPointer!=null&&presentationAbort!=null)presentationTouch=new(new PresentationRawContacts(presentationPointer,presentationAbort),presentationAbort,()=>shown&&!disposed&&RoleGlassTouchReady&&nativeVisual!=null,InsidePad);fade=new(()=>Options.Opacity,()=>Options.IdleOpacity,()=>Draw());Win32.GetCursorPos(out var cursor);var area=Win32.Monitor(cursor).rcWork;position=new(Options.X??area.Right-(int)(Options.Width*Win32.Scale(cursor))-24,Options.Y??area.Bottom-(int)(Options.Height*Win32.Scale(cursor))-24);callback=Procedure;cls="TouchToys.Touchpad."+Guid.NewGuid().ToString("N");var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};Win32.RegisterClass(ref wc);handle=Win32.CreateWindowEx(presentationOnly&&presentationTouch==null?0x080800A8u:0x08080088u,cls,presentationOnly?"TouchToys Native TEST - Touchpad presentation":"TT触摸板",0x80000000,position.X,position.Y,Width,Height,0,0,wc.hInstance,0);if(handle==0){fade.Dispose();UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Touchpad window creation failed.");}
#else
        fade=new(()=>Options.Opacity,()=>Options.IdleOpacity,()=>Draw());Win32.GetCursorPos(out var cursor);var area=Win32.Monitor(cursor).rcWork;position=new(Options.X??area.Right-(int)(Options.Width*Win32.Scale(cursor))-24,Options.Y??area.Bottom-(int)(Options.Height*Win32.Scale(cursor))-24);callback=Procedure;cls="TouchToys.Touchpad."+Guid.NewGuid().ToString("N");var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};Win32.RegisterClass(ref wc);handle=Win32.CreateWindowEx(0x08080088u,cls,"TT触摸板",0x80000000,position.X,position.Y,Width,Height,0,0,wc.hInstance,0);if(handle==0){fade.Dispose();UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Touchpad window creation failed.");}
#endif
        Win32.SuppressFeedback(handle);
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly){TouchMessages.Register(handle);OverlayOrder.Register(handle,-5);mousePass=new(handle,()=>shown&&!mouseDragging&&(!Win32.GetCursorPos(out var mouse)||!InMouseHandle(mouse)),()=>shown&&touches.Count>0,suppressFirstTouch:true,retainWhileMouseInside:true);}
#else
        TouchMessages.Register(handle);OverlayOrder.Register(handle,-5);mousePass=new(handle,()=>shown&&!mouseDragging&&(!Win32.GetCursorPos(out var mouse)||!InMouseHandle(mouse)),()=>shown&&touches.Count>0,suppressFirstTouch:true,retainWhileMouseInside:true);
#endif
#if HYBRID_ACCEPTANCE_ONLY
        dispatch=presentationOnly?static _=>{}:testOutput??Output;if(!presentationOnly&&testOutput==null)cursorOverlay=new TouchpadCursor();queue=DispatcherQueue.GetForCurrentThread();gesture=new(dispatch,Bound,RunGesture);middle=new(MiddleBound,MiddleEvent,()=>Options.GestureHoldSeconds*1000);gestureTimer=new OverlayTimer(queue);gestureTimer.Interval=TimeSpan.FromMilliseconds(16);gestureTimer.Tick+=(_,_)=>{if(disposed)return;if(!shown||DesktopVisibility.Locked){Cancel();return;}long epoch=actionEpoch.Current,now=Environment.TickCount64;gesture.Tick(now,Options.GestureHoldSeconds*1000);if(!actionEpoch.Allows(epoch))return;middle.Tick(now);UpdateGestureTimer();};store.Changed+=SettingsChanged;Sync();}
#else
        dispatch=testOutput??Output;if(testOutput==null)cursorOverlay=new TouchpadCursor();queue=DispatcherQueue.GetForCurrentThread();gesture=new(dispatch,Bound,RunGesture);middle=new(MiddleBound,MiddleEvent,()=>Options.GestureHoldSeconds*1000);gestureTimer=new OverlayTimer(queue);gestureTimer.Interval=TimeSpan.FromMilliseconds(16);gestureTimer.Tick+=(_,_)=>{if(disposed)return;if(!shown||DesktopVisibility.Locked){Cancel();return;}long epoch=actionEpoch.Current,now=Environment.TickCount64;gesture.Tick(now,Options.GestureHoldSeconds*1000);if(!actionEpoch.Allows(epoch))return;middle.Tick(now);UpdateGestureTimer();};store.Changed+=SettingsChanged;Sync();}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private void Output(PadEvent e){if(presentationOnly)return;if(e.Kind=="Move"){moveX+=e.X*Scale;moveY+=e.Y*Scale;int x=(int)moveX,y=(int)moveY;moveX-=x;moveY-=y;KeyboardInput.Move(x,y);}else if(e.Kind=="Wheel"){wheelRemainder+=e.Y;horizontalWheel+=e.X;int amount=(int)wheelRemainder,horizontal=(int)horizontalWheel;if(amount!=0){KeyboardInput.Wheel(amount);wheelRemainder-=amount;}if(horizontal!=0){KeyboardInput.Wheel(horizontal,true);horizontalWheel-=horizontal;}}else if(e.Kind=="Click")KeyboardInput.Tap(new[]{e.Button});else KeyboardInput.Held(new[]{e.Button},e.Kind=="Down");}
#else
    private void Output(PadEvent e){if(e.Kind=="Move"){moveX+=e.X*Scale;moveY+=e.Y*Scale;int x=(int)moveX,y=(int)moveY;moveX-=x;moveY-=y;KeyboardInput.Move(x,y);}else if(e.Kind=="Wheel"){wheelRemainder+=e.Y;horizontalWheel+=e.X;int amount=(int)wheelRemainder,horizontal=(int)horizontalWheel;if(amount!=0){KeyboardInput.Wheel(amount);wheelRemainder-=amount;}if(horizontal!=0){KeyboardInput.Wheel(horizontal,true);horizontalWheel-=horizontal;}}else if(e.Kind=="Click")KeyboardInput.Tap(new[]{e.Button});else KeyboardInput.Held(new[]{e.Button},e.Kind=="Down");}
#endif
    public void SetVisible(bool visible){
        if(disposed)return;if(shown==visible){if(!visible)DesktopVisibility.HideFeatureWindow(handle);return;}
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed)return;
#endif
        shown=visible;
        if(!visible){Cancel();fade.Pause();DesktopVisibility.HideFeatureWindow(handle);
#if HYBRID_ACCEPTANCE_ONLY
            if(glass!=null){if(!glass.Close()){GlassFailure();return;}glass=null;glassLease=null;glassTimeout?.Stop();glassReady=false;presentationAbort?.Invoke();}
#endif
            return;
        }
        fade.Active(false);
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed)return;
#endif
        Win32.ShowWindow(handle,4);
#if HYBRID_ACCEPTANCE_ONLY
        if(glass!=null){glassTimeout?.Start();if(!glass.Start())GlassFailure();}
#endif
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly)OverlayOrder.Raise(handle);
#else
        OverlayOrder.Raise(handle);
#endif
    }
    private bool disposed,mouseDragging;private OverlayActionEpoch actionEpoch;private Win32.POINT mouseStart,mousePositionStart;
    private bool InMouseHandle(Win32.POINT p)=>p.X>=position.X&&p.X<position.X+Width&&p.Y>=position.Y&&p.Y<position.Y+30*Scale;
    private void EndMouseDrag(){if(!mouseDragging)return;mouseDragging=false;Win32.ReleaseOwnedCapture(handle);fade.Active(false);store.Save();}
    private bool MouseDrag(uint message){
        if(message is not (0x201 or 0x200 or 0x202))return false;
        if(((ulong)Win32.GetMessageExtraInfo()&0xffffff00)==0xff515700)return true;
        if(!shown||DesktopVisibility.Locked){EndMouseDrag();return true;}
        if(!Win32.GetCursorPos(out var p))return false;
        if(message==0x201&&touches.Count==0&&InMouseHandle(p)){if(!Win32.TryCapture(handle))return true;mouseDragging=true;mouseStart=p;mousePositionStart=position;fade.Active(true);return true;}
        if(!mouseDragging)return false;
        position=new(mousePositionStart.X+p.X-mouseStart.X,mousePositionStart.Y+p.Y-mouseStart.Y);Constrain();Draw();
        if(message==0x202)EndMouseDrag();return true;
    }
    private void SettingsChanged(){if(store.ChangesInclude(SettingsChangeScope.Touchpad))Sync();}
#if HYBRID_ACCEPTANCE_ONLY
    private void Sync(){if(disposed)return;actionEpoch.Invalidate();if(presentationTouch!=null&&nativeVisual!=null){presentationAbort?.Invoke();return;}var next=$"{Options.Width}:{Options.Height}:{Options.Opacity}:{Options.IdleOpacity}:{Options.X}:{Options.Y}:{Options.EffectiveButtonPlacement}:{Options.MiddleWidth}:{Options.MiddleHeight}";if(next==stamp)return;stamp=next;Cancel();position=new(Options.X??position.X,Options.Y??position.Y);Constrain();fade.Active(false);if(!shown)fade.Pause();Draw();}
#else
    private void Sync(){if(disposed)return;actionEpoch.Invalidate();var next=$"{Options.Width}:{Options.Height}:{Options.Opacity}:{Options.IdleOpacity}:{Options.X}:{Options.Y}:{Options.EffectiveButtonPlacement}:{Options.MiddleWidth}:{Options.MiddleHeight}";if(next==stamp)return;stamp=next;Cancel();position=new(Options.X??position.X,Options.Y??position.Y);Constrain();fade.Active(false);if(!shown)fade.Pause();Draw();}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private void Constrain(){var area=Win32.Monitor(position).rcWork;position=new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-Width)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-Height)));if(!presentationOnly){Options.X=position.X;Options.Y=position.Y;}}
#else
    private void Constrain(){var area=Win32.Monitor(position).rcWork;position=new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-Width)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-Height)));Options.X=position.X;Options.Y=position.Y;}
#endif
    private void Cancel(){actionEpoch.Invalidate();if(mouseDragging){mouseDragging=false;Win32.ReleaseOwnedCapture(handle);if(!disposed&&shown)fade.Active(false);}gestureTimer.Stop();middle.Reset();middlePointer=null;middleSteps=0;middleDirection="";gesture.Reset();moveX=moveY=horizontalWheel=0;foreach(int button in buttons.Values)dispatch(new("Up",Button:button));buttons.Clear();handlePointer=null;resizing=false;shake.Reset(0,0,0);touches.Clear();cursorOverlay?.SetActive(false);RestoreCursorAfterTouch();wheelRemainder=0;}
#if HYBRID_ACCEPTANCE_ONLY
    private void Point(uint message,uint id,Win32.POINT point,bool cancel=false){if(disposed||presentationOnly)return;if(cancel||!shown||DesktopVisibility.Locked){Cancel();return;}if(handlePointer.HasValue&&handlePointer!=id)return;if(message==0x246){if(touches.Count==0){MousePassthrough.RestoreMousePosition();SaveCursorBeforeTouch();EnsureCursorOutsidePad();cursorOverlay?.SetActive(true);}touches.Add(id);fade.Active(true);}else if(message==0x247){touches.Remove(id);if(touches.Count==0){fade.Active(false);RestoreCursorAfterTouch();cursorOverlay?.Linger(1200);}}if(message==0x246){double x=(point.X-position.X)/Scale;double y=(point.Y-position.Y)/Scale;if((y<30||(x>=Options.Width-28&&y>=Options.Height-28))&&handlePointer==null){Cancel();touches.Add(id);SaveCursorBeforeTouch();EnsureCursorOutsidePad();cursorOverlay?.SetActive(true);fade.Active(true);handlePointer=id;handleStart=point;positionStart=position;resizing=y>=30;initialWidth=Options.Width;initialHeight=Options.Height;shake.Reset(point.X/Scale,point.Y/Scale,Environment.TickCount64);return;}int button=Layout.Hit(x,y);if(button==0x203){if(!middlePointer.HasValue){middlePointer=id;middleSteps=0;middleDirection="";middle.Down(x,y,Environment.TickCount64);UpdateGestureTimer();}return;}if(button!=0){if(buttons.TryGetValue(id,out var previous)){if(previous==button)return;dispatch(new("Up",Button:previous));}buttons[id]=button;dispatch(new("Down",Button:button));return;}}
#else
    private void Point(uint message,uint id,Win32.POINT point,bool cancel=false){if(disposed)return;if(cancel||!shown||DesktopVisibility.Locked){Cancel();return;}if(handlePointer.HasValue&&handlePointer!=id)return;if(message==0x246){if(touches.Count==0){MousePassthrough.RestoreMousePosition();SaveCursorBeforeTouch();EnsureCursorOutsidePad();cursorOverlay?.SetActive(true);}touches.Add(id);fade.Active(true);}else if(message==0x247){touches.Remove(id);if(touches.Count==0){fade.Active(false);RestoreCursorAfterTouch();cursorOverlay?.Linger(1200);}}if(message==0x246){double x=(point.X-position.X)/Scale;double y=(point.Y-position.Y)/Scale;if((y<30||(x>=Options.Width-28&&y>=Options.Height-28))&&handlePointer==null){Cancel();touches.Add(id);SaveCursorBeforeTouch();EnsureCursorOutsidePad();cursorOverlay?.SetActive(true);fade.Active(true);handlePointer=id;handleStart=point;positionStart=position;resizing=y>=30;initialWidth=Options.Width;initialHeight=Options.Height;shake.Reset(point.X/Scale,point.Y/Scale,Environment.TickCount64);return;}int button=Layout.Hit(x,y);if(button==0x203){if(!middlePointer.HasValue){middlePointer=id;middleSteps=0;middleDirection="";middle.Down(x,y,Environment.TickCount64);UpdateGestureTimer();}return;}if(button!=0){if(buttons.TryGetValue(id,out var previous)){if(previous==button)return;dispatch(new("Up",Button:previous));}buttons[id]=button;dispatch(new("Down",Button:button));return;}}
#endif
        if(handlePointer==id){if(resizing){Options.Width=Math.Clamp(initialWidth+(point.X-handleStart.X)/Scale,180,900);Options.Height=Math.Clamp(initialHeight+(point.Y-handleStart.Y)/Scale,140,700);Constrain();Draw();if(message==0x247){handlePointer=null;resizing=false;store.Save();}return;}if(Options.ShakeToClose&&message==0x245&&shake.Add(point.X/Scale,point.Y/Scale,Environment.TickCount64)){if(TabletRuntime.CloseDemandOverlay("Touchpad")){SetVisible(false);return;}Options.Enabled=false;SetVisible(false);store.Save();return;}position=new(positionStart.X+point.X-handleStart.X,positionStart.Y+point.Y-handleStart.Y);Constrain();Win32.SetWindowPos(handle,0,position.X,position.Y,0,0,0x15);if(message==0x247){handlePointer=null;store.Save();}return;}
        if(middlePointer==id){double x=(point.X-position.X)/Scale,y=(point.Y-position.Y)/Scale;if(message==0x247){middle.Up(x,y,Environment.TickCount64);middlePointer=null;}else middle.Move(x,y);UpdateGestureTimer();return;}
        if(buttons.TryGetValue(id,out int key)){if(message==0x247){dispatch(new("Up",Button:key));buttons.Remove(id);}return;}
        gesture.Feed(message,id,point.X/Scale,point.Y/Scale,Environment.TickCount64);UpdateGestureTimer();
    }
    [DllImport("user32")]private static extern nint SetCursor(nint cursor);
    [DllImport("user32")]private static extern nint GetCursor();
    [DllImport("user32")]private static extern bool SetCursorPos(int x,int y);
    private static bool CursorSafe()=>!DesktopVisibility.Locked&&InputDesktopState.CanInteract();
    private void SaveCursorBeforeTouch(){if(cursorSaved)return;cursorSaved=CursorSafe()&&Win32.GetCursorPos(out cursorBeforeTouch);if(!cursorSaved)cursorFault=true;}
    private void EnsureCursorOutsidePad(){if(cursorSaved)RelocateCursor(null);}
    private void RelocateCursor(Win32.POINT? preferred){
        (int X,int Y)? Read()=>Win32.GetCursorPos(out var p)?(p.X,p.Y):null;
        bool Inside((int X,int Y) p)=>InsidePad(new(p.X,p.Y));
        (int X,int Y)? Target((int X,int Y) p){var q=OutsidePad(preferred??new(p.X,p.Y));return (q.X,q.Y);}
        bool Write((int X,int Y) p){
            // SetCursor returns the previous cursor (null is valid); read back
            // only our current-thread cursor before moving out of the pad.
            var arrow=Win32.ArrowCursor;if(arrow==0)return false;
            SetCursor(arrow);bool cursorSet=GetCursor()==arrow;
            return CursorSafe()&&SetCursorPos(p.X,p.Y)&&cursorSet;
        }
        if(!Core.CursorPositionRestore.TryRelocate<(int X,int Y)>(CursorSafe,Read,Inside,Target,Write))cursorFault=true;
    }
    private bool InsidePad(Win32.POINT p)=>p.X>=position.X&&p.X<position.X+Width&&p.Y>=position.Y&&p.Y<position.Y+Height;
    private Win32.POINT OutsidePad(Win32.POINT preferred){
        if(!InsidePad(preferred))return preferred;
        var area=Win32.Monitor(position).rcWork;
        Win32.POINT Clamp(int x,int y)=>new(Math.Clamp(x,area.Left,area.Right-1),Math.Clamp(y,area.Top,area.Bottom-1));
        Win32.POINT[] candidates={Clamp(position.X-24,position.Y-24),Clamp(position.X+Width+24,position.Y-24),Clamp(position.X+Width+24,position.Y+Height+24),Clamp(position.X-24,position.Y+Height+24)};
        foreach(var candidate in candidates)if(!InsidePad(candidate))return candidate;
        return preferred;
    }
    // Windows promotes the final touch point to the mouse cursor. If that point
    // is on the pad, lifting the last finger leaves the arrow parked on top of
    // the pad. Put it back at the pre-touch point (or just outside the pad) and
    // restore the normal arrow; the pad's class cursor stays transparent.
    private void RestoreCursorAfterTouch(){
        if(!cursorSaved)return;cursorSaved=false;
        RelocateCursor(cursorBeforeTouch);
    }
    private nint Procedure(nint h,uint message,nuint w,nint l){
        if(disposed)return Win32.DefWindowProc(h,message,w,l);
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationTouch!=null)return presentationTouch.Procedure(h,message,w,l);
        if(presentationOnly){if(message==0x84)return -1;if(message is 0x21 or 0x24b)return 3;if(message==0x10){SetVisible(false);return 0;}return Win32.DefWindowProc(h,message,w,l);}
#endif
        try{if(MouseDrag(message))return 0;if(message is 0x21 or 0x24b)return 3;if(message==0x240){TouchMessages.Read(w,l,(id,flags,p)=>Point((flags&2)!=0?0x246u:(flags&4)!=0?0x247u:0x245u,id,p));return 0;}if(message is 0x245 or 0x246 or 0x247){if(Win32.GetPointerInfo((uint)w&0xffff,out var p)&&p.pointerType is 2 or 3)Point(message,p.pointerId,p.ptPixelLocation,(p.pointerFlags&0x8000)!=0);return 0;}if(message==0x24c||(message==0x215&&mouseDragging))Cancel();}catch(Exception error){Diagnostics.Error(error,"Touchpad.Input");try{Cancel();}catch(Exception releaseError){Diagnostics.Error(releaseError,"Touchpad.Release");}}return Win32.DefWindowProc(h,message,w,l);}
#if HYBRID_ACCEPTANCE_ONLY
    internal void PositionPresentationAt(Win32.POINT point){
        if(!presentationOnly||disposed)return;
        var scale=Win32.Scale(point);
        position=new(point.X-(int)(Options.Width*scale/2),point.Y-(int)(Options.Height*scale/2));Constrain();Draw();
    }
    internal void ApplyPresentationVisual(NativeSettingsClient.PadVisual visual){
        if(disposed||presentationTouch==null)return;
        bool wasActive=nativeVisual?.Contacts>0;
        nativeVisual=visual;position=new(visual.Geometry.X,visual.Geometry.Y);
        if(wasActive!=(visual.Contacts>0))fade.Active(visual.Contacts>0);
        Draw();if(!shown)SetVisible(true);
    }
#endif
    private PadRasterKey SurfaceKey(){
        double dpi=Scale,width=VisualWidth,height=VisualHeight;
        return new((int)Math.Round(width*dpi),(int)Math.Round(height*dpi),width,height,dpi,
            Options.EffectiveButtonPlacement,Options.MiddleWidth,Options.MiddleHeight,
#if HYBRID_ACCEPTANCE_ONLY
            nativeVisual?.Left,nativeVisual?.Right,nativeVisual?.Middle);
#else
            null,null,null);
#endif
    }
    private void Draw()
    {
        if(disposed)return;
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed||glassChanging)return;
#endif
        // The idle fade only changes the layered-window alpha. Re-rendering the
        // pad bitmap (and allocating a GDI bitmap) on every fade tick wasted both
        // CPU and memory, so keep the surface until a visual input changes.
        var raster=SurfaceKey();
#if HYBRID_ACCEPTANCE_ONLY
        bool ready=glassLease!=null?glassForeground!=null:surfaceBitmap!=0;
#else
        bool ready=surfaceBitmap!=0;
#endif
        if(!ready||surfaceStamp!=raster)RenderSurface(raster);
#if HYBRID_ACCEPTANCE_ONLY
        if(glassLease!=null){try{PresentGlass();}catch{GlassFailure();}return;}
#endif
        PresentSurface();
    }
    private void RenderSurface(PadRasterKey? snapshot=null)
    {
        var raster=snapshot??SurfaceKey();
        ReleaseSurface();
        surfaceWidth=raster.Pixels;surfaceHeight=raster.PixelHeight;
#if HYBRID_ACCEPTANCE_ONLY
        surfaceScale=raster.Scale;
#endif
        using var bitmap=new Bitmap(surfaceWidth,surfaceHeight,PixelFormat.Format32bppPArgb);
        using(var g=Graphics.FromImage(bitmap)){
        g.SmoothingMode=SmoothingMode.AntiAlias;g.ScaleTransform((float)raster.Scale,(float)raster.Scale);float width=(float)raster.Width,height=(float)raster.Height;using var path=new GraphicsPath();path.AddArc(1,1,24,24,180,90);path.AddArc(width-25,1,24,24,270,90);path.AddArc(width-25,height-25,24,24,0,90);path.AddArc(1,height-25,24,24,90,90);path.CloseFigure();using var fill=new SolidBrush(Color.FromArgb(35,39,47));
#if HYBRID_ACCEPTANCE_ONLY
        if(glassLease==null)g.FillPath(fill,path);
#else
        g.FillPath(fill,path);
#endif
        using var line=new Pen(Color.FromArgb(130,255,255,255),1);g.DrawPath(line,path);var layout=Layout;
        if(Options.EffectiveButtonPlacement is "Left" or "Right"){
            float edge=Options.EffectiveButtonPlacement=="Left"?layout.MiddleButton.Right:layout.LeftButton.Left;
            g.DrawLine(line,edge,30,edge,height-1);g.DrawLine(line,layout.LeftButton.Left+1,layout.RightButton.Top,layout.LeftButton.Right,layout.RightButton.Top);
            g.DrawLine(line,layout.MiddleButton.Left,30,layout.MiddleButton.Left,height-1);
        }else{
            float buttonTop=layout.LeftButton.Top;g.DrawLine(line,1,buttonTop,width-1,buttonTop);
            g.DrawLine(line,layout.MiddleButton.Left,buttonTop,layout.MiddleButton.Left,layout.MiddleButton.Bottom);
            g.DrawLine(line,layout.MiddleButton.Right,buttonTop,layout.MiddleButton.Right,layout.MiddleButton.Bottom);
            if(Options.EffectiveButtonPlacement=="Top")g.DrawLine(line,1,layout.MiddleButton.Bottom,width-1,layout.MiddleButton.Bottom);
        }
#if HYBRID_ACCEPTANCE_ONLY
        if(nativeVisual is { } state){using var pressedBrush=new SolidBrush(Color.FromArgb(55,255,255,255));if(state.Left)g.FillRectangle(pressedBrush,layout.LeftButton);if(state.Right)g.FillRectangle(pressedBrush,layout.RightButton);if(state.Middle)g.FillRectangle(pressedBrush,layout.MiddleButton);}
#endif
        float mx=layout.MiddleButton.Left+layout.MiddleButton.Width/2,my=layout.MiddleButton.Top+layout.MiddleButton.Height/2;
        for(int offset=-4;offset<=4;offset+=4)g.DrawLine(line,mx-5,my+offset,mx+5,my+offset);
        using var grip=new Pen(Color.FromArgb(200,255,255,255),4){StartCap=LineCap.Round,EndCap=LineCap.Round};g.DrawLine(grip,width/2-24,15,width/2+24,15);g.DrawLine(line,width-20,height-6,width-6,height-20);g.DrawLine(line,width-13,height-6,width-6,height-13);
        }
#if HYBRID_ACCEPTANCE_ONLY
        if(glassLease!=null){
            var pixels=new byte[checked(surfaceWidth*surfaceHeight*4)];
            var data=bitmap.LockBits(new Rectangle(0,0,surfaceWidth,surfaceHeight),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
            try{for(int y=0;y<surfaceHeight;y++)Marshal.Copy(data.Scan0+y*data.Stride,pixels,y*surfaceWidth*4,surfaceWidth*4);}finally{bitmap.UnlockBits(data);}
            glassForeground=pixels;surfaceStamp=raster;
            return;
        }
#endif
        surfaceBitmap=bitmap.GetHbitmap(Color.FromArgb(0));
        if(surfaceBitmap!=0)surfaceStamp=raster;
    }
    private void PresentSurface()
    {
        if(surfaceBitmap==0)return;
        LayeredFrame.PresentBorrowed(handle,surfaceBitmap,surfaceWidth,surfaceHeight,position,(byte)Math.Round(fade.Value*255));
    }
    private void ReleaseSurface()
    {
        if(surfaceBitmap!=0){Win32.DeleteObject(surfaceBitmap);surfaceBitmap=0;}
        surfaceStamp=default;
#if HYBRID_ACCEPTANCE_ONLY
        glassForeground=null;
#endif
    }
    internal void CheckNative(){SetVisible(true);var before=position;Point(0x246,100,new(position.X+Width/2,position.Y+(int)(15*Scale)));Point(0x245,100,new(before.X+Width/2-20,before.Y+(int)(15*Scale)-20));Point(0x247,100,new(before.X+Width/2-20,before.Y+(int)(15*Scale)-20));if(position.X==before.X&&position.Y==before.Y)throw new InvalidOperationException("触摸板手柄不能移动");Point(0x246,101,new(position.X+Width/4,position.Y+Height-10));SetVisible(false);}
    internal void CheckV0823(){SetVisible(true);double oldWidth=Options.Width,oldHeight=Options.Height;var start=new Win32.POINT(position.X+Width-8,position.Y+Height-8);Point(0x246,200,start);Point(0x245,200,new(start.X+30,start.Y+30));Point(0x247,200,new(start.X+30,start.Y+30));if(Options.Width<=oldWidth||Options.Height<=oldHeight)throw new InvalidOperationException("触摸板无法拖动缩放");Options.ShakeToClose=true;Options.Enabled=true;var anchor=new Win32.POINT(position.X+Width/2,position.Y+(int)(15*Scale));Point(0x246,201,anchor);foreach(int offset in new[]{40,-40,40,-40})Point(0x245,201,new(anchor.X+(int)(offset*Scale),anchor.Y));if(shown||Options.Enabled)throw new InvalidOperationException("触摸板晃动未关闭");}
    [DllImport("user32")]private static extern nint WindowFromPoint(Win32.POINT p);
    internal async System.Threading.Tasks.Task CheckTopButtonsAsync(){
        int left=0,right=0;Win32.WndProc proc=(h,m,w,l)=>{if(m==0x201){left++;return 0;}if(m==0x204){right++;return 0;}return Win32.DefWindowProc(h,m,w,l);};
        string name="TT.ClickProbe."+Guid.NewGuid().ToString("N");var wc=new Win32.WNDCLASS{lpfnWndProc=proc,hInstance=Win32.GetModuleHandle(null),lpszClassName=name};Win32.RegisterClass(ref wc);var fixture=Win32.CreateWindowEx(0x08000088,name,"TT click test",0x80000000,position.X,position.Y,Width,Height,0,0,wc.hInstance,0);Win32.GetCursorPos(out var previous);
        try{Options.ButtonsOnTop=true;Options.Opacity=.45;Sync();Win32.ShowWindow(fixture,4);SetVisible(true);OverlayOrder.Raise(handle);for(int i=0;i<2;i++){var point=new Win32.POINT(position.X+Width*(i==0?1:3)/4,position.Y+(int)(55*Scale));SetCursorPos(point.X,point.Y);await System.Threading.Tasks.Task.Delay(60);var hit=WindowFromPoint(point);if(hit!=handle&&hit!=fixture)throw new InvalidOperationException("测试区域被其它窗口覆盖，未发送点击。");Point(0x246,(uint)(500+i),point);await KeyboardInput.DrainAsync();await System.Threading.Tasks.Task.Delay(50);Point(0x247,(uint)(500+i),point);await KeyboardInput.DrainAsync();await System.Threading.Tasks.Task.Delay(50);}if(left!=1||right!=1)throw new InvalidOperationException($"顶部按键未传递到测试窗口: left={left}, right={right}");}
        finally{SetVisible(false);SetCursorPos(previous.X,previous.Y);Win32.DestroyWindow(fixture);UnregisterClass(name,Win32.GetModuleHandle(null));GC.KeepAlive(proc);}
    }
    internal void CheckSideButtons(){foreach(string side in new[]{"Left","Right"}){Options.ButtonPlacement=side;Sync();SetVisible(true);foreach(var rect in new[]{Layout.LeftButton,Layout.RightButton}){var point=new Win32.POINT(position.X+(int)((rect.Left+rect.Width/2)*Scale),position.Y+(int)((rect.Top+rect.Height/2)*Scale));Point(0x246,701,point);Point(0x247,701,point);}SetVisible(false);}}
    public void Dispose(){if(disposed)return;disposed=true;shown=false;actionEpoch.Close();gestureTimer.Dispose();
#if HYBRID_ACCEPTANCE_ONLY
        glassTimeout?.Dispose();glassTimeout=null;if(sharedPrepared)Win32.ShowWindow(handle,0);bool released=glass==null||glass.Close();if(!released)Diagnostics.Error(new InvalidOperationException("Pad glass terminal release unconfirmed."),"PadGlass.Close");glass=null;if(sharedPrepared&&released&&!OriginalGlassBridge.UnprepareSharedWindow(handle))Diagnostics.Error(new InvalidOperationException("Pad shared exclusion release unconfirmed."),"PadGlass.Unprepare");sharedPrepared=false;glassLease=null;
#endif
#if HYBRID_ACCEPTANCE_ONLY
        presentationTouch?.Reset();Cancel();fade.Dispose();mousePass?.Dispose();cursorOverlay?.Dispose();ReleaseSurface();store.Changed-=SettingsChanged;if(!presentationOnly)OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#else
        Cancel();fade.Dispose();mousePass?.Dispose();cursorOverlay?.Dispose();ReleaseSurface();store.Changed-=SettingsChanged;OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#endif
}
