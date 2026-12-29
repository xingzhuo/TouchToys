using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
using TouchAssistant.Services;
using TouchAssistant.UI;
namespace TouchAssistant.Native;

// Separate small layered windows keep the spaces between bubbles click-through.
internal sealed class ShortcutArk : IDisposable
{
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    private static void StartupProbe(string stage)=>DebugMemorySample?.Invoke("ark: "+stage);
#endif
    private readonly SettingsStore store;
#if HYBRID_ACCEPTANCE_ONLY
    private readonly bool presentationOnly;
    private readonly Action<int,uint,int,int>? presentationPointer;
    private readonly Action? presentationAbort;
    private NativeSettingsClient.ArkVisual? nativeVisual;
#endif
#if HYBRID_ACCEPTANCE_ONLY
    // Leased role rendering belongs exclusively to the isolated test host.
    private OriginalGlassBridge? glass;
    private OverlayTimer? glassTimeout;
    private bool glassFailed,sharedStaging,sharedAccepted;
    private nint sharedMonitor;
    private readonly Dictionary<nint,nint> sharedStyles=new();
    private readonly HashSet<nint> sharedPrepared=new();
    [System.Runtime.InteropServices.DllImport("gdi32")]private static extern nint CreateRectRgn(int left,int top,int right,int bottom);
    private readonly Dictionary<nint,(int Width,int Height,nint Monitor)> glassNodes=new();
    private readonly HashSet<nint> glassConverted=new(),glassReady=new();
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="GetWindowLongPtrW",SetLastError=true)]private static extern nint ReadStyle(nint h,int index);
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="SetWindowLongPtrW",SetLastError=true)]private static extern nint WriteStyle(nint h,int index,nint style);
    [System.Runtime.InteropServices.DllImport("user32")]private static extern int SetWindowRgn(nint h,nint region,bool redraw);
    private void GlassFailure(){
        if(disposed||glassFailed)return;
        glassFailed=true;glassTimeout?.Stop();glassReady.Clear();
        foreach(var h in windows.Keys)Win32.ShowWindow(h,0);
        presentationAbort?.Invoke();
    }
    private bool RestoreSharedPreparation(bool restoreLayered){
        bool ok=true;
        foreach(var h in sharedPrepared)ok=OriginalGlassBridge.UnprepareArkSharedWindow(h)&&ok;
        if(!ok)return false;
        sharedPrepared.Clear();
        if(restoreLayered){
            foreach(var (h,style) in sharedStyles){
                if(SetWindowRgn(h,0,true)==0){ok=false;continue;}
                System.Runtime.InteropServices.Marshal.SetLastPInvokeError(0);
                var before=WriteStyle(h,-20,style);
                if((before==0&&System.Runtime.InteropServices.Marshal.GetLastPInvokeError()!=0)||ReadStyle(h,-20)!=style||!Win32.SetWindowPos(h,0,0,0,0,0,0x37))ok=false;
            }
        }
        sharedStyles.Clear();glassConverted.Clear();rendered.Clear();return ok;
    }
    internal async System.Threading.Tasks.Task<bool> TryPrepareSharedGlassAsync(BallPresentationSession lease){
        if(!presentationOnly||disposed||glass!=null||!lease.Live||windows.Count!=lease.ArkGrant.Header.Count+1||
            System.Linq.Enumerable.Any(windows.Keys,Win32.IsWindowVisible))return lease.SharedUnavailable("hidden window inventory or lease precondition");
        var point=new Win32.POINT(lease.ArkGrant.Header.X,lease.ArkGrant.Header.Y);
        sharedMonitor=Win32.MonitorFromPoint(point,0);
        if(sharedMonitor==0)return lease.SharedUnavailable("initial monitor geometry");
        // Keep every HWND in the independently authorized monitor until its
        // actual geometry is needed. No foreground bitmap or GPU surface yet.
        sharedStaging=true;
        try{
            foreach(var h in windows.Keys){
                sharedStyles.Add(h,ReadStyle(h,-20));
                if(!ConvertGlass(h)||!Win32.SetWindowPos(h,0,point.X,point.Y,1,1,0x14))throw new InvalidOperationException("Ark shared parking failed.");
                var region=CreateRectRgn(0,0,1,1);
                if(region==0)throw new InvalidOperationException("Ark shared parking region failed.");
                if(SetWindowRgn(h,region,false)==0){Win32.DeleteObject(region);throw new InvalidOperationException("Ark shared parking region failed.");}
                int result=OriginalGlassBridge.PrepareArkSharedWindow(h);
                if(result<0)throw new InvalidOperationException("Ark shared exclusion uncertain.");
                if(result==0){
                    if(!RestoreSharedPreparation(true))throw new InvalidOperationException("Ark shared rollback failed.");
                    return lease.SharedUnavailable("bridge Ark exclusion preparation");
                }
                sharedPrepared.Add(h);
            }
            var offer=await lease.AcquireSharedBackdropAsync();
            if(offer!=null)sharedAccepted=true;
            if(disposed||glassFailed||!lease.Live){
                if(offer!=null)OriginalGlassBridge.DiscardSharedOffer(offer);
                if(!disposed)GlassFailure();return false;
            }
            if(offer==null){
                if(!RestoreSharedPreparation(true))throw new InvalidOperationException("Ark shared rollback failed.");
                return lease.SharedUnavailable("native broker refused shared offer");
            }
            glass=new OriginalGlassBridge(queue,()=>lease.Live,GlassFailure,()=>{
                foreach(var h in glassNodes.Keys)if(Win32.IsWindowVisible(h))glassReady.Add(h);
                glassTimeout?.Stop();
            });
            if(glass.BeginArkShared(lease.ArkGrant.Token,lease.BackendPid,lease.ArkGrant.Header.Count,offer)!=1)
                throw new InvalidOperationException("Ark shared attachment failed.");
            glassTimeout=new OverlayTimer(queue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
            glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
            if(!glass.Start())throw new InvalidOperationException("Ark shared frame pump failed.");
            return true;
        }catch{GlassFailure();throw;}
        finally{sharedStaging=false;}
    }
    internal void PrepareGlass(BallPresentationSession lease,BallGlassStyle style){
        if(!presentationOnly||disposed||glass!=null||!lease.Live||windows.Count!=lease.ArkGrant.Header.Count+1||
            System.Linq.Enumerable.Any(windows.Keys,Win32.IsWindowVisible))throw new InvalidOperationException("Ark glass requires exact hidden window set.");
        var bridge=new OriginalGlassBridge(queue,()=>lease.Live,GlassFailure,()=>{
            foreach(var h in glassNodes.Keys)if(Win32.IsWindowVisible(h))glassReady.Add(h);
            glassTimeout?.Stop();
        });
        int result=bridge.BeginArk(lease.ArkGrant.Token,lease.BackendPid,lease.ArkGrant.Header.Count,style);
        if(result==0){bridge.Close();return;}
        glass=bridge;
        if(result!=1){GlassFailure();return;}
        glassTimeout=new OverlayTimer(queue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
        glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
        if(!glass.Start())GlassFailure();
    }
    private uint GlassIndex(ArkBubble? bubble)=>bubble==null?0u:checked((uint)(profile.Buttons.IndexOf(bubble)+1));
    private bool ConvertGlass(nint h){
        if(glassConverted.Contains(h))return true;
        if(Win32.IsWindowVisible(h))return false;
        var style=ReadStyle(h,-20);
        if((style&0x80000)==0)return false;
        System.Runtime.InteropServices.Marshal.SetLastPInvokeError(0);
        var before=WriteStyle(h,-20,style&~(nint)0x80000);
        if((before==0&&System.Runtime.InteropServices.Marshal.GetLastPInvokeError()!=0)||ReadStyle(h,-20)!=(style&~(nint)0x80000)||!Win32.SetWindowPos(h,0,0,0,0,0,0x37))return false;
        glassConverted.Add(h);return true;
    }
    private bool SetGlassRegion(nint h,int width,int height,int padding,float reveal,bool outline,double dpi,ArkBubble? bubble){
        using var body=Rounded(width,height,Math.Min(width,height)*(bubble==null?.36f:.25f));
        using var transform=new Matrix();transform.Translate(padding+width/2f,padding+height/2f);
        transform.Scale(Math.Max(.01f,reveal),Math.Max(.01f,reveal));transform.Translate(-width/2f,-height/2f);
        body.Transform(transform);
        using var region=new System.Drawing.Region(body);
        if(outline){float gap=(float)(6*dpi);using var path=Rounded(width+2*gap,height+2*gap,Math.Min(width,height)*(bubble==null?.36f:.25f)+gap);using var translation=new Matrix();translation.Translate(padding-gap,padding-gap);path.Transform(translation);region.Union(path);}
        using var scratch=new Bitmap(1,1);using var graphics=Graphics.FromImage(scratch);
        var hrgn=region.GetHrgn(graphics);
        if(hrgn==0)return false;
        if(SetWindowRgn(h,hrgn,true)!=0)return true;
        Win32.DeleteObject(hrgn);return false;
    }
    private void GlassDraw(nint h,ArkBubble? bubble,Bitmap bitmap,Win32.POINT drawPoint,int width,int height,int padding,double dpi,double progress){
        if(glass==null||glassFailed)return;
        try{
            int w=bitmap.Width,hh=bitmap.Height;
            var center=new Win32.POINT(drawPoint.X+w/2,drawPoint.Y+hh/2);
            var monitor=Win32.MonitorFromPoint(center,2);var bounds=Win32.Monitor(center).rcMonitor;
            bool add=!glassNodes.TryGetValue(h,out var prior);
            if(w<1||hh<1||w>2048||hh>2048||monitor==0||(sharedAccepted&&monitor!=sharedMonitor)||drawPoint.X<bounds.Left||drawPoint.Y<bounds.Top||
                (long)drawPoint.X+w>bounds.Right||(long)drawPoint.Y+hh>bounds.Bottom||(!add&&prior.Monitor!=monitor)){
                if(glassConverted.Count==0&&glass.Close()){glass=null;glassTimeout?.Stop();rendered.Remove(h);Draw(h,bubble);return;}
                GlassFailure();return;
            }
            if(!ConvertGlass(h)||!Win32.SetWindowPos(h,-1,drawPoint.X,drawPoint.Y,w,hh,0x10)){GlassFailure();return;}
            var sample=summon.Sample(50d/58);
            float reveal=bubble==null?Math.Max(.01f,(float)sample.Outer):1;
            float hit=bubble==null?Math.Min(1,Math.Max(2f/Math.Min(width,height),Math.Max(reveal,(float)sample.Inner))):1;
            bool outline=dragging&&h==pressed&&(bubble!=null||Options.ArkMoveOutline);
            if(!SetGlassRegion(h,width,height,padding,hit,outline,dpi,bubble)){GlassFailure();return;}
            float cx=padding+width/2f,cy=padding+height/2f,rx=Math.Max(.05f,(width/2f-1)*reveal),ry=Math.Max(.05f,(height/2f-1)*reveal);
            var shape=new OriginalGlassBridge.Shape{Left=cx-rx,Top=cy-ry,Right=cx+rx,Bottom=cy+ry,
                Radius=Math.Min(Math.Min(rx,ry),Math.Min(width,height)*(bubble==null?.36f:.25f)*reveal),
                Opacity=(float)Math.Clamp(bubble==null?opacity*profile.Opacity:progress*profile.BubbleOpacity,0,1)};
            byte[] bytes=new byte[checked(w*hh*4)];
            var data=bitmap.LockBits(new Rectangle(0,0,w,hh),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
            try{for(int y=0;y<hh;y++)System.Runtime.InteropServices.Marshal.Copy(data.Scan0+y*data.Stride,bytes,y*w*4,w*4);}finally{bitmap.UnlockBits(data);}
            bool resized=!add&&(w!=prior.Width||hh!=prior.Height);
            if(!glass.ArkNode((int)GlassIndex(bubble),h,shape,w,hh,bytes,add,resized)){GlassFailure();return;}
            glassNodes[h]=(w,hh,monitor);
            if(add||resized)glassTimeout?.Start();
        }catch{GlassFailure();}
    }
    private void GlassHide(nint h,ArkBubble? bubble){
        Win32.ShowWindow(h,0);glassReady.Remove(h);
        if(glass!=null&&glassNodes.Remove(h)){
            rendered.Remove(h);
            if(!glass.ArkDetach((int)GlassIndex(bubble),h))GlassFailure();
        }
    }
#endif
    private bool HasRoleGlass
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return glass!=null;
#else
            return false;
#endif
        }
    }
#if HYBRID_ACCEPTANCE_ONLY
    private bool RoleGlassTouchReady(nint h)
    {
#if HYBRID_ACCEPTANCE_ONLY
        return !glassFailed&&(glass==null||glassReady.Contains(h));
#else
        return true;
#endif
    }
    private readonly Dictionary<nint,PresentationTouchWindow> presentationWindows=new();
#endif
    private readonly string windowClass;
#if HYBRID_ACCEPTANCE_ONLY
    [System.Runtime.InteropServices.DllImport("user32",CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
    private static extern bool UnregisterClass(string name,nint module);
#endif
    private readonly SummonAnimation summon;
    internal void PlaySummon()=>summon.Start();
    private readonly Win32.WndProc callback;
    private readonly Dictionary<nint,ArkBubble?> windows=new();
    private readonly Dictionary<string,Bitmap> images=new();
    private readonly DispatcherQueue queue;
    private readonly OverlayTimer hold,idle,animation,click;
    private ArkProfile profile;
    private readonly Core.ShakeDetector shake=new();
    private nint main,pressed;
    private readonly Dictionary<nint, MousePassthrough> passes = new();
    private readonly Dictionary<nint,(string Key,int X,int Y)> rendered=new();
    private readonly Dictionary<ArkBubble,(string Key,double Width)> measured=new();
    private readonly Dictionary<ArkBubble,double> bubbleProgress = new();
    private ArkBubble? pendingBubble;
    private ArkBubble? heldBubble;
    private bool captureHeldFixture;
    private readonly HeldKeys heldKeys;
    private void ReleaseHeld(){try{heldKeys.Release();heldBubble=null;}catch(Exception error){Diagnostics.Error(error,"Ark.ReleaseHeld");App.CurrentApp.Report("持续按键释放失败，请检查目标应用权限。");}}
    private ArkProfile? pendingProfile;
    private int taps;
    private bool suppressed, preview, mousePressed;
    private double followX, followY, followVx, followVy;
    private ArkProfile Gestures => profile;
    private ArkOptions Options=>profile.Options!;
    private Win32.POINT origin,initial,position;
    private readonly Core.TwoFingerDrag twoFinger=new();
    private uint pointer;
    private bool dragging,consumed,expanded,disposed,queued,isIdle,armed;
    private double opacity=1,menuProgress,pressScale=1,vx,vy;
    private bool momentum;
    private Win32.POINT lastPoint;
    private long lastMoved;
    private nint foregroundWindow;
    private string settingsStamp="";
    internal Win32.POINT TriggerOrigin { get; private set; }
    public event Action<GestureAction>? Trigger;
    internal async System.Threading.Tasks.Task CheckAsync()
    {
        bool enabled=Options.ArkEnabled,follow=Options.ArkFollow;
        try{
            Options.ArkEnabled=true;store.Save();await System.Threading.Tasks.Task.Delay(80);ToggleMenu();await System.Threading.Tasks.Task.Delay(300);
            if(windows.Count!=profile.Buttons.Count+1||!expanded)throw new InvalidOperationException("快捷方舟默认气泡创建失败。");
            if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--capture-ui")&&Win32.GetWindowRect(main,out var shot)){
                using var capture=new Bitmap(shot.Width,shot.Height);using(var graphics=Graphics.FromImage(capture))graphics.CopyFromScreen(shot.Left,shot.Top,0,0,new Size(shot.Width,shot.Height));capture.Save(Path.Combine(AppContext.BaseDirectory,"ark-style-v082.png"));
            }
            var handles=new HashSet<nint>(windows.Keys);position.X+=16;SavePosition();await System.Threading.Tasks.Task.Delay(80);
            if(!handles.SetEquals(windows.Keys))throw new InvalidOperationException("移动保存重建了气泡窗口。");
            var bubble=profile.Buttons[0];pressed=System.Linq.Enumerable.First(windows,p=>p.Value==bubble).Key;Hold();pressed=0;await System.Threading.Tasks.Task.Delay(80);
            if(!bubble.Pinned)throw new InvalidOperationException("长按未固定气泡。");
            expanded=false;Wake();await System.Threading.Tasks.Task.Delay(400);
            if(bubbleProgress[bubble]!=1)throw new InvalidOperationException("关闭菜单后固定气泡消失。");
            SetSuppressed(true);if(IsVisible(main))throw new InvalidOperationException("面板未隐藏方舟。");SetSuppressed(false);
            pressed=System.Linq.Enumerable.First(windows,p=>p.Value==bubble).Key;Hold();pressed=0;
            for(int wait=0;wait<30&&(bubble.Pinned||bubbleProgress[bubble]!=0);wait++)await System.Threading.Tasks.Task.Delay(100);
            if(bubble.Pinned||bubbleProgress[bubble]!=0)throw new InvalidOperationException($"取消固定后气泡未收起：Pinned={bubble.Pinned},Progress={bubbleProgress[bubble]},Expanded={expanded},Timer={animation.IsRunning}。");
            Options.ArkFollow=false;expanded=false;ToggleMenu();await System.Threading.Tasks.Task.Delay(80);
            if(profile.Buttons.Exists(b=>b.FixedX==null||b.FixedY==null))throw new InvalidOperationException("固定气泡未记录屏幕坐标。");
            var removed=profile.Buttons[^1];profile.Buttons.Remove(removed);store.Save();await System.Threading.Tasks.Task.Delay(80);
            if(windows.ContainsValue(removed))throw new InvalidOperationException("删除气泡后仍保留窗口。");profile.Buttons.Add(removed);store.Save();
            bool oldShake=Options.ArkShakeToClose;
            try{Options.ArkShakeToClose=true;var anchor=position;Down(main,anchor);double dpi=Win32.Scale(anchor);foreach(int offset in new[]{40,-40,40,-40})Move(new(anchor.X+(int)(offset*dpi),anchor.Y));if(Options.ArkEnabled)throw new InvalidOperationException("快捷方舟晃动未关闭。");}
            finally{Options.ArkShakeToClose=oldShake;}

        }
        finally{expanded=false;menuProgress=0;Options.ArkEnabled=enabled;Options.ArkFollow=follow;store.Save();}
    }
#if HYBRID_ACCEPTANCE_ONLY
    public ShortcutArk(SettingsStore settings,HeldKeys? keys=null,bool presentationOnly=false,Action<int,uint,int,int>? presentationPointer=null,Action? presentationAbort=null)
#else
    public ShortcutArk(SettingsStore settings,HeldKeys? keys=null)
#endif
    {
#if HYBRID_ACCEPTANCE_ONLY
        this.presentationOnly=presentationOnly;this.presentationPointer=presentationPointer;this.presentationAbort=presentationAbort;suppressed=presentationPointer!=null;windowClass=presentationOnly?"TouchToys.Ark.Presentation."+Guid.NewGuid().ToString("N"):"TouchAssistant.Ark";
#else
        windowClass="TouchAssistant.Ark";
#endif
#if HYBRID_ACCEPTANCE_ONLY
        heldKeys=presentationOnly?new HeldKeys(static (_,_)=>{}):keys??new();summon=new(DrawAll,true);store=settings;profile=store.Value.ArkProfiles[0];callback=Procedure;queue=DispatcherQueue.GetForCurrentThread();
#else
        heldKeys=keys??new();summon=new(DrawAll,true);store=settings;profile=store.Value.ArkProfiles[0];callback=Procedure;queue=DispatcherQueue.GetForCurrentThread();
#endif
        var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=windowClass};Win32.RegisterClass(ref cls);
#if DEBUG
        StartupProbe("window class");
#endif
        hold=new OverlayTimer(queue);hold.IsRepeating=false;hold.Tick+=(_,_)=>Hold();
        idle=new OverlayTimer(queue);idle.IsRepeating=false;idle.Tick+=(_,_)=>{if(pressed==0&&!expanded){isIdle=true;animation?.Start();}};
        click=new OverlayTimer(queue);click.IsRepeating=false;click.Interval=TimeSpan.FromMilliseconds(Win32DoubleClick());click.Tick+=(_,_)=>FlushClick();
        animation=new OverlayTimer(queue);animation.Interval=TimeSpan.FromMilliseconds(16);animation.Tick+=(_,_)=>Animate();
#if DEBUG
        StartupProbe("four timers created");
#endif
#if HYBRID_ACCEPTANCE_ONLY
        store.Changed+=StoreSettingsChanged;store.Replaced+=SettingsReplaced;AccentTheme.Changed+=DrawAll;if(!presentationOnly)OverlayOrder.ForegroundChanged+=ForegroundChanged;
#else
        store.Changed+=StoreSettingsChanged;store.Replaced+=SettingsReplaced;AccentTheme.Changed+=DrawAll;OverlayOrder.ForegroundChanged+=ForegroundChanged;
#endif
#if DEBUG
        StartupProbe("event subscriptions");
#endif
        try{
#if HYBRID_ACCEPTANCE_ONLY
            Rebuild();if(!presentationOnly){ForegroundChanged(Win32.GetForegroundWindow());if(store.Value.ArkProfiles.Count>1)ResolveProfilesAsync();}
#else
            Rebuild();{ForegroundChanged(Win32.GetForegroundWindow());if(store.Value.ArkProfiles.Count>1)ResolveProfilesAsync();}
#endif
#if DEBUG
            StartupProbe("constructor complete; windows="+windows.Count);
#endif
        }catch{Dispose();throw;}
    }
    private async void ResolveProfilesAsync()
    {
        if(disposed)return;
        try {
            await InstalledApps.EnsureAliasesAsync();
            if(!disposed&&!preview){ChooseProfile();DrawAll();}
        } catch(Exception error) { App.Log(error); }
    }
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="GetDoubleClickTime")] private static extern uint Win32DoubleClick();
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="IsWindowVisible")] private static extern bool IsVisible(nint h);
#if HYBRID_ACCEPTANCE_ONLY
    public void SetSuppressed(bool value) { if(disposed||suppressed==value)return;suppressed=value; if(value){preview=false;CancelInput();summon.Stop();idle.Stop();animation.Stop();}else if(!presentationOnly&&Options.ArkEnabled)Wake();DrawAll(); }
#else
    public void SetSuppressed(bool value) { if(disposed||suppressed==value)return;suppressed=value; if(value){preview=false;CancelInput();summon.Stop();idle.Stop();animation.Stop();}else if(Options.ArkEnabled)Wake();DrawAll(); }
#endif
    public void Preview(ArkProfile selected) {if(disposed)return; ReleaseHeld();preview=true;profile=selected;expanded=true;Rebuild();Wake(); }
    private void CancelInput(bool resetTouches=true){if(resetTouches)twoFinger.Reset();ReleaseHeld();var capture=pressed;pressed=0;mousePressed=false;Win32.ReleaseOwnedCapture(capture);hold.Stop();click.Stop();taps=0;pendingBubble=null;momentum=false;}
    private void Animate()
    {
        if(disposed)return;long generation=animation.Generation;
        if(momentum){var bounded=BoundedPosition();vx=(vx+(bounded.X-position.X)*.018)*.8;vy=(vy+(bounded.Y-position.Y)*.018)*.8;position.X+=(int)Math.Round(vx*16);position.Y+=(int)Math.Round(vy*16);if(Math.Abs(vx)+Math.Abs(vy)<.08){ConstrainMain();momentum=false;SavePosition();}}
        followVx=(followVx+(position.X-followX)*.24)*.64;followVy=(followVy+(position.Y-followY)*.24)*.64;followX+=followVx;followY+=followVy;
        bool settled=Math.Abs(position.X-followX)+Math.Abs(position.Y-followY)+Math.Abs(followVx)+Math.Abs(followVy)<.5;
        if(settled){followX=position.X;followY=position.Y;followVx=followVy=0;}
        double target=isIdle?Options.ArkIdleOpacity:Options.ArkOpacity;
        opacity=Core.GestureGeometry.Ease(opacity,target,.2,.003);menuProgress=Core.GestureGeometry.Ease(menuProgress,expanded?1:0,.25,.01);
        double size=pressed==main?1.045:1;pressScale=Core.GestureGeometry.Ease(pressScale,size,.25,.001);
#if HYBRID_ACCEPTANCE_ONLY
        bool bubblesDone=true;foreach(var bubble in profile.Buttons){double goal=(nativeVisual!=null?nativeVisual.Bubbles[profile.Buttons.IndexOf(bubble)].Visible:expanded||profile.AllPinned||bubble.Pinned)?1:0;double value=Core.GestureGeometry.Ease(bubbleProgress.GetValueOrDefault(bubble),goal,goal==0?.22:.25,.01);bubbleProgress[bubble]=value;bubblesDone&=value==goal;}
#else
        bool bubblesDone=true;foreach(var bubble in profile.Buttons){double goal=(expanded||profile.AllPinned||bubble.Pinned)?1:0;double value=Core.GestureGeometry.Ease(bubbleProgress.GetValueOrDefault(bubble),goal,goal==0?.22:.25,.01);bubbleProgress[bubble]=value;bubblesDone&=value==goal;}
#endif
        DrawAll();if(disposed||generation!=animation.Generation)return;if(!momentum&&settled&&bubblesDone&&opacity==target&&menuProgress==(expanded?1:0)&&pressScale==size)animation.Stop();
    }
    internal Win32.POINT Center=>new(position.X+(int)(Options.ArkSize*Win32.Scale(position)/2),position.Y+(int)(Options.ArkSize*Win32.Scale(position)/2));
    internal void PositionAt(Win32.POINT point){if(disposed)return;CancelInput();dragging=armed=false;int size=(int)(Options.ArkSize*Win32.Scale(point));var screen=Win32.Monitor(point).rcMonitor;var placed=Core.GestureGeometry.CenteredOverlay(point.X,point.Y,size,size,screen.Left,screen.Top,screen.Width,screen.Height);position=new(placed.X,placed.Y);followX=position.X;followY=position.Y;followVx=followVy=0;SavePosition();Wake();DrawAll();}
#if HYBRID_ACCEPTANCE_ONLY
    private void SavePosition(){if(disposed||presentationOnly)return;Options.ArkX=position.X;Options.ArkY=position.Y;settingsStamp=Stamp();store.Save();}
#else
    private void SavePosition(){if(disposed)return;Options.ArkX=position.X;Options.ArkY=position.Y;settingsStamp=Stamp();store.Save();}
#endif
    public void ToggleMenu(){if(disposed)return;expanded=!expanded;InitializeFixed();Wake();}
#if HYBRID_ACCEPTANCE_ONLY
    internal bool TogglePresentationMenu(){if(!presentationOnly||disposed)return false;ToggleMenu();return expanded;}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private void InitializeFixed(){if(presentationOnly)return;if(profile.Follow??true)return;bool changed=false;double dpi=Win32.Scale(position);foreach(var bubble in profile.Buttons){if(bubble.FixedX==null||bubble.FixedY==null){bubble.FixedX=position.X+(int)(bubble.X*dpi);bubble.FixedY=position.Y+(int)(bubble.Y*dpi);changed=true;}}if(changed){settingsStamp=Stamp();store.Save();}}
#else
    private void InitializeFixed(){if(profile.Follow??true)return;bool changed=false;double dpi=Win32.Scale(position);foreach(var bubble in profile.Buttons){if(bubble.FixedX==null||bubble.FixedY==null){bubble.FixedX=position.X+(int)(bubble.X*dpi);bubble.FixedY=position.Y+(int)(bubble.Y*dpi);changed=true;}}if(changed){settingsStamp=Stamp();store.Save();}}
#endif
    public void EnterMove(){if(disposed)return;armed=pressed==0;dragging=pressed==main;Wake();}
#if HYBRID_ACCEPTANCE_ONLY
    private void Run(GestureAction action,ArkBubble? source=null){if(presentationOnly||!action.Enabled)return;var location=source==null?position:BubblePosition(source);TriggerOrigin=new(location.X+(int)((source==null?Options.ArkSize:BubbleWidth(source))*Win32.Scale(location)/2),location.Y+(int)((source==null?Options.ArkSize:48)*Win32.Scale(location)/2));if(action.Kind==ActionKind.BuiltIn&&action.Command=="ArkMenu")ToggleMenu();else if(action.Kind==ActionKind.BuiltIn&&action.Command=="ArkMove")EnterMove();else Trigger?.Invoke(action);}
#else
    private void Run(GestureAction action,ArkBubble? source=null){if(!action.Enabled)return;var location=source==null?position:BubblePosition(source);TriggerOrigin=new(location.X+(int)((source==null?Options.ArkSize:BubbleWidth(source))*Win32.Scale(location)/2),location.Y+(int)((source==null?Options.ArkSize:48)*Win32.Scale(location)/2));if(action.Kind==ActionKind.BuiltIn&&action.Command=="ArkMenu")ToggleMenu();else if(action.Kind==ActionKind.BuiltIn&&action.Command=="ArkMove")EnterMove();else Trigger?.Invoke(action);}
#endif
    private void ForegroundChanged(nint h){if(disposed)return;Win32.GetWindowThreadProcessId(h,out uint pid);if(h!=foregroundWindow&&heldBubble!=null)ReleaseHeld();if(pid==Environment.ProcessId)return;preview=false;foregroundWindow=h;ChooseProfile();DrawAll();}
#if HYBRID_ACCEPTANCE_ONLY
    private void ChooseProfile(){if(presentationOnly){profile=store.Value.ArkProfiles[0];return;}var targets=store.Value.ArkProfiles.Count>1?WindowCatalog.TargetsForWindow(foregroundWindow):new System.Collections.Generic.HashSet<string>();var next=store.Value.ArkProfiles.Find(p=>p.Target.Length>0&&WindowCatalog.MatchesTarget(p.Target,targets))??store.Value.ArkProfiles[0];if(!ReferenceEquals(next,profile)){CancelInput();profile=next;expanded=false;Rebuild();}}
#else
    private void ChooseProfile(){var targets=store.Value.ArkProfiles.Count>1?WindowCatalog.TargetsForWindow(foregroundWindow):new System.Collections.Generic.HashSet<string>();var next=store.Value.ArkProfiles.Find(p=>p.Target.Length>0&&WindowCatalog.MatchesTarget(p.Target,targets))??store.Value.ArkProfiles[0];if(!ReferenceEquals(next,profile)){CancelInput();profile=next;expanded=false;Rebuild();}}
#endif
    private string Stamp()=>System.Text.Json.JsonSerializer.Serialize(new{Material=store.Value.MaterialFor("Ark"),store.Value.AppearanceColorMode,Options.ArkEnabled,Options.ArkSize,Options.ArkOpacity,Options.ArkIdleSeconds,Options.ArkIdleOpacity,Options.ArkHoldSeconds,Options.ArkMouseEnabled,Options.ArkMoveOutline,Options.ArkFollow,Options.ArkX,Options.ArkY,store.Value.ArkProfiles});
#if HYBRID_ACCEPTANCE_ONLY
    private void SettingsReplaced(){if(disposed)return;if(presentationPointer!=null){presentationAbort?.Invoke();return;}preview=false;CancelInput();ChooseProfile();Rebuild();}
#else
    private void SettingsReplaced(){if(disposed)return;preview=false;CancelInput();ChooseProfile();Rebuild();}
#endif
    internal void CheckImportedProfile(){if(preview||!ReferenceEquals(profile,store.Value.ArkProfiles[0]))throw new InvalidOperationException("导入后方舟仍引用旧预览配置。");}
    private string profileTargets="";
    private void StoreSettingsChanged()
    {
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationOnly){SettingsChanged();return;}
#endif
        if(store.ChangesInclude(SettingsChangeScope.Ark))SettingsChanged();
    }
#if HYBRID_ACCEPTANCE_ONLY
    private void SettingsChanged(){if(disposed)return;if(presentationPointer!=null){presentationAbort?.Invoke();return;}if(presentationOnly){if(disposed)return;profile=store.Value.ArkProfiles[0];Rebuild();return;}string targets=string.Join("|",System.Linq.Enumerable.Select(store.Value.ArkProfiles,p=>p.Target));if(targets!=profileTargets){profileTargets=targets;preview=false;ResolveProfilesAsync();}if(queued||disposed||Stamp()==settingsStamp)return;queued=true;if(!queue.TryEnqueue(()=>{queued=false;if(disposed)return;if(!preview)ChooseProfile();Rebuild();}))queued=false;}
#else
    private void SettingsChanged(){if(disposed)return;string targets=string.Join("|",System.Linq.Enumerable.Select(store.Value.ArkProfiles,p=>p.Target));if(targets!=profileTargets){profileTargets=targets;preview=false;ResolveProfilesAsync();}if(queued||disposed||Stamp()==settingsStamp)return;queued=true;if(!queue.TryEnqueue(()=>{queued=false;if(disposed)return;if(!preview)ChooseProfile();Rebuild();}))queued=false;}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private void RemoveWindow(nint h){if(presentationWindows.Remove(h,out var touch))touch.Reset();rendered.Remove(h);if(passes.Remove(h,out var pass))pass.Dispose();if(!presentationOnly)OverlayOrder.Remove(h);Win32.DestroyWindow(h);windows.Remove(h);}
#else
    private void RemoveWindow(nint h){rendered.Remove(h);if(passes.Remove(h,out var pass))pass.Dispose();OverlayOrder.Remove(h);Win32.DestroyWindow(h);windows.Remove(h);}
#endif
    private void ClearWindows(){foreach(var h in new List<nint>(windows.Keys))RemoveWindow(h);}
    internal void RefreshDemandMode(){if(!disposed)Rebuild();} private void Rebuild()
    {
        if(disposed)return;ReleaseHeld();rendered.Clear();measured.Clear();
#if HYBRID_ACCEPTANCE_ONLY
        if(!presentationOnly&&!TabletRuntime.FeatureEnabled("ArkToggle",Options.ArkEnabled)&&!preview){CancelInput();ClearWindows();main=0;foreach(var image in images.Values)image.Dispose();images.Clear();bubbleProgress.Clear();idle.Stop();animation.Stop();settingsStamp=Stamp();return;}
#else
        if(!TabletRuntime.FeatureEnabled("ArkToggle",Options.ArkEnabled)&&!preview){CancelInput();ClearWindows();main=0;foreach(var image in images.Values)image.Dispose();images.Clear();bubbleProgress.Clear();idle.Stop();animation.Stop();settingsStamp=Stamp();return;}
#endif
        var work=Win32.Monitor(default).rcWork;double defaultScale=Win32.Scale(new(work.Left,work.Top));
        var next=new Win32.POINT(Options.ArkX??work.Left+(int)(200*defaultScale),Options.ArkY??work.Top+(int)(300*defaultScale));
        if(main==0||(!dragging&&!momentum)){position=next;followX=position.X;followY=position.Y;}
#if HYBRID_ACCEPTANCE_ONLY
        nint Add(ArkBubble? bubble){var h=Win32.CreateWindowEx(presentationOnly&&presentationPointer==null?0x080800A8u:0x08080088u,windowClass,presentationOnly?(bubble==null?"TouchToys Native TEST - Ark main":"TouchToys Native TEST - Ark bubble "+profile.Buttons.IndexOf(bubble).ToString(System.Globalization.CultureInfo.InvariantCulture)):"TouchToys 快捷方舟",0x80000000,0,0,1,1,0,0,Win32.GetModuleHandle(null),0);if(h==0)throw new InvalidOperationException("Ark window creation failed.");windows.Add(h,bubble);Win32.SuppressFeedback(h);if(presentationPointer!=null&&presentationAbort!=null){int slot=bubble==null?-1:profile.Buttons.IndexOf(bubble);presentationWindows.Add(h,new PresentationTouchWindow((phase,x,y)=>presentationPointer(slot,phase,x,y),presentationAbort,()=>!disposed&&!suppressed&&RoleGlassTouchReady(h)&&nativeVisual!=null&&(slot<0||nativeVisual.Bubbles[slot].Visible),p=>PresentationHit(h,p)));}if(!presentationOnly){passes.Add(h,new MousePassthrough(h,()=>!Options.ArkMouseEnabled&&pressed==0));OverlayOrder.Register(h);}return h;}
#else
        nint Add(ArkBubble? bubble){var h=Win32.CreateWindowEx(0x08080088u,windowClass,"TouchToys 快捷方舟",0x80000000,0,0,1,1,0,0,Win32.GetModuleHandle(null),0);if(h==0)throw new InvalidOperationException("Ark window creation failed.");windows.Add(h,bubble);Win32.SuppressFeedback(h);passes.Add(h,new MousePassthrough(h,()=>!Options.ArkMouseEnabled&&pressed==0));OverlayOrder.Register(h);return h;}
#endif
        if(main==0)main=Add(null);
        foreach(var pair in new List<KeyValuePair<nint,ArkBubble?>>(windows))if(pair.Value!=null&&!profile.Buttons.Contains(pair.Value)){if(pressed==pair.Key)CancelInput();RemoveWindow(pair.Key);bubbleProgress.Remove(pair.Value);}
        foreach(var bubble in profile.Buttons){if(!windows.ContainsValue(bubble))Add(bubble);if(!string.IsNullOrEmpty(bubble.Action.IconPath)&&File.Exists(bubble.Action.IconPath)&&!images.ContainsKey(bubble.Action.IconPath)){try{using var image=Image.FromFile(bubble.Action.IconPath);if(image.Width<=512&&image.Height<=512)images.Add(bubble.Action.IconPath,new Bitmap(image));}catch{}}}
        foreach(var key in new List<string>(images.Keys))if(!profile.Buttons.Exists(b=>b.Action.IconPath==key)){images[key].Dispose();images.Remove(key);}
        ConstrainMain();InitializeFixed();settingsStamp=Stamp();Wake();DrawAll();
    }
    private void Hold(){if(disposed||pressed==0||dragging)return;consumed=true;if(pressed==main){profile.AllPinned=true;InitializeFixed();store.Save();Wake();}else if(windows.TryGetValue(pressed,out var bubble)&&bubble!=null){bubble.Pinned=!bubble.Pinned;store.Save();Wake();}}
    private void Wake(){if(disposed||(suppressed&&!preview))return;isIdle=false;idle.Stop();idle.Interval=TimeSpan.FromMilliseconds(Math.Max(1,Options.ArkIdleSeconds*1000));idle.Start();animation.Start();}
    private Win32.POINT BoundedPosition(){var area=Win32.Monitor(position).rcMonitor;int size=(int)Math.Ceiling(Options.ArkSize*Win32.Scale(position));return new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-size)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-size)));}
    private void ConstrainMain(){position=BoundedPosition();}
#if HYBRID_ACCEPTANCE_ONLY
    private Win32.POINT BubblePosition(ArkBubble bubble){if(nativeVisual!=null){var b=nativeVisual.Bubbles[profile.Buttons.IndexOf(bubble)];return new(b.X,b.Y);}double scale=Win32.Scale(position);return (profile.Follow??true)?new((int)followX+(int)(bubble.X*scale),(int)followY+(int)(bubble.Y*scale)):new(bubble.FixedX??position.X+(int)(bubble.X*scale),bubble.FixedY??position.Y+(int)(bubble.Y*scale));}
#else
    private Win32.POINT BubblePosition(ArkBubble bubble){double scale=Win32.Scale(position);return (profile.Follow??true)?new((int)followX+(int)(bubble.X*scale),(int)followY+(int)(bubble.Y*scale)):new(bubble.FixedX??position.X+(int)(bubble.X*scale),bubble.FixedY??position.Y+(int)(bubble.Y*scale));}
#endif
    private Win32.POINT SnapBubble(ArkBubble moving,Win32.POINT proposed)
    {
        double scale=Win32.Scale(proposed),w=BubbleWidth(moving)*scale,h=48*scale;
        double bestX=8*scale+1,bestY=8*scale+1,offsetX=0,offsetY=0;
        void Align(double x,double y,double width,double height){
            double[] xs={x-proposed.X,x+(width-w)/2-proposed.X,x+width-w-proposed.X};
            double[] ys={y-proposed.Y,y+(height-h)/2-proposed.Y,y+height-h-proposed.Y};
            foreach(double d in xs)if(Math.Abs(d)<bestX){bestX=Math.Abs(d);offsetX=d;}
            foreach(double d in ys)if(Math.Abs(d)<bestY){bestY=Math.Abs(d);offsetY=d;}
        }
        foreach(var other in profile.Buttons){if(ReferenceEquals(other,moving))continue;var point=BubblePosition(other);double dpi=Win32.Scale(point);Align(point.X,point.Y,BubbleWidth(other)*dpi,48*dpi);}
        var area=Win32.Monitor(proposed).rcWork;Align(area.Left,area.Top,area.Width,area.Height);
        return new(proposed.X+(int)Math.Round(offsetX),proposed.Y+(int)Math.Round(offsetY));
    }
#if HYBRID_ACCEPTANCE_ONLY
    private void Down(nint h,Win32.POINT p){if(presentationOnly||pressed!=0)return;momentum=false;vx=vy=0;lastPoint=p;lastMoved=Environment.TickCount64;pressed=h;shake.Reset(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),Environment.TickCount64);origin=p;initial=windows[h] is ArkBubble bubble?BubblePosition(bubble):position;dragging=armed&&h==main;armed=false;consumed=false;Wake();hold.Interval=TimeSpan.FromMilliseconds(h==main?Math.Max(1,Options.ArkHoldSeconds*1000):500);hold.Start();}
#else
    private void Down(nint h,Win32.POINT p){if(pressed!=0)return;momentum=false;vx=vy=0;lastPoint=p;lastMoved=Environment.TickCount64;pressed=h;shake.Reset(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),Environment.TickCount64);origin=p;initial=windows[h] is ArkBubble bubble?BubblePosition(bubble):position;dragging=armed&&h==main;armed=false;consumed=false;Wake();hold.Interval=TimeSpan.FromMilliseconds(h==main?Math.Max(1,Options.ArkHoldSeconds*1000):500);hold.Start();}
#endif
    private void Move(Win32.POINT p)
    {
        if(pressed==0)return;int dx=p.X-origin.X,dy=p.Y-origin.Y;double scale=Win32.Scale(position);
        if(!dragging&&Math.Max(Math.Abs(dx),Math.Abs(dy))<8*scale)return;
        if(!dragging&&pressed==main&&!consumed&&!(Gestures.Drag.Enabled&&Gestures.Drag.Kind==ActionKind.BuiltIn&&Gestures.Drag.Command=="ArkMove")){consumed=true;hold.Stop();Run(Gestures.Drag);return;}
        if(consumed&&!dragging)return;
        dragging=true;consumed=true;hold.Stop();click.Stop();taps=0;
        if(pressed==main){if(Options.ArkShakeToClose&&shake.Add(p.X/Win32.Scale(p),p.Y/Win32.Scale(p),Environment.TickCount64)){CancelInput();if(TabletRuntime.CloseDemandOverlay("ArkToggle")){Rebuild();return;}Options.ArkEnabled=false;store.Save();return;}long now=Environment.TickCount64;double dt=Math.Max(8,now-lastMoved);vx=.4*vx+.6*(p.X-lastPoint.X)/dt;vy=.4*vy+.6*(p.Y-lastPoint.Y)/dt;lastPoint=p;lastMoved=now;position=new(initial.X+dx,initial.Y+dy);animation.Start();}
        else if(windows[pressed] is ArkBubble bubble){var next=SnapBubble(bubble,new Win32.POINT(initial.X+dx,initial.Y+dy));if(profile.Follow??true){bubble.X=(next.X-followX)/scale;bubble.Y=(next.Y-followY)/scale;}else{bubble.FixedX=next.X;bubble.FixedY=next.Y;}}DrawAll();
    }
    private void FlushClick()
    {
        if(disposed)return;
        click.Stop();int count=taps;taps=0;var bubble=pendingBubble;pendingBubble=null;
        if(count==0||pendingProfile!=profile||suppressed&&!preview)return;
        if(bubble==null){if(profile.AllPinned){ReleaseHeld();profile.AllPinned=false;expanded=false;store.Save();Wake();return;}Run(count>=3?Gestures.TripleTap:count==2?Gestures.DoubleTap:Gestures.Tap);return;}
        if(!profile.Buttons.Contains(bubble))return;
        // A settings preview permits arranging/pinning, never running a command
        // intended for another application's dedicated profile.
        if(profile.Target.Length>0&&!WindowCatalog.MatchesTarget(profile.Target,Win32.GetForegroundWindow()))return;
        if(count>=2&&(bubble.Pinned||profile.AllPinned)){
            if(ReferenceEquals(heldBubble,bubble)){ReleaseHeld();Wake();return;}
            ReleaseHeld();
            if(!bubble.Action.Enabled)return;
            try{if(bubble.Action.Kind!=ActionKind.Keys)throw new InvalidOperationException("此功能不支持持续按住，请绑定键盘按键。");heldKeys.Press(bubble.Action.Keys);heldBubble=bubble;}
            catch(Exception error){Diagnostics.Error(error,"Ark.Hold");App.CurrentApp.Report(error.Message);}
            Wake();return;
        }
        if(heldBubble!=null)ReleaseHeld();
        expanded=false;Wake();Run(bubble.Action,bubble);
    }
    internal async System.Threading.Tasks.Task CheckPinnedDoubleClickAsync()
    {
        // Only invoked with a recording key sink by --v0813-smoke.
        Options.ArkEnabled=true;var bubble=profile.Buttons[0];bubble.Pinned=true;store.Save();await System.Threading.Tasks.Task.Delay(120);SetSuppressed(false);
        Click(bubble);if(heldKeys.Active)throw new InvalidOperationException("单击错误地锁住按键。");
        Click(bubble);captureHeldFixture=Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--v0814-smoke")&&Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--capture-ui");rendered.Clear();DrawAll();if(!heldKeys.Active||heldBubble!=bubble)throw new InvalidOperationException("固定气泡双击未持续按住。");
        Click(bubble);Click(bubble);if(heldKeys.Active)throw new InvalidOperationException("再次双击未释放按键。");
        Click(bubble);Click(bubble);SetSuppressed(true);if(heldKeys.Active)throw new InvalidOperationException("隐藏气泡未释放按键。");
        SetSuppressed(false);Click(bubble);Click(bubble);CancelInput();if(heldKeys.Active)throw new InvalidOperationException("切换配置清理未释放按键。");
        SetSuppressed(true);
    }
    internal void CheckAllPinned(){bool[] pins=System.Linq.Enumerable.ToArray(System.Linq.Enumerable.Select(profile.Buttons,b=>b.Pinned));pressed=main;dragging=false;Hold();pressed=0;if(!profile.AllPinned)throw new InvalidOperationException("长按没有永久展开气泡");pendingBubble=null;pendingProfile=profile;taps=1;FlushClick();if(profile.AllPinned)throw new InvalidOperationException("点击没有取消永久展开");if(!System.Linq.Enumerable.SequenceEqual(pins,System.Linq.Enumerable.Select(profile.Buttons,b=>b.Pinned)))throw new InvalidOperationException("批量展开改变了独立固定状态");}
    private void Click(ArkBubble? bubble)
    {
        if(taps>0&&(pendingBubble!=bubble||pendingProfile!=profile))FlushClick();
        pendingBubble=bubble;pendingProfile=profile;taps++;
        if(bubble!=null&&(!(bubble.Pinned||profile.AllPinned)||taps>=2)){FlushClick();return;}
        if(bubble==null&&(taps>=3||(Gestures.DoubleTap.Kind==ActionKind.None&&Gestures.TripleTap.Kind==ActionKind.None))){FlushClick();return;}
        click.Stop();click.Start();
    }
    private void Up()
    {
        if(pressed==0)return;var h=pressed;pressed=0;hold.Stop();
        if(dragging){if(h==main&&Environment.TickCount64-lastMoved<100){vx=Math.Clamp(vx,-1.2,1.2);vy=Math.Clamp(vy,-1.2,1.2);momentum=Math.Abs(vx)+Math.Abs(vy)>.15;}if(h==main){var bounded=BoundedPosition();momentum|=bounded.X!=position.X||bounded.Y!=position.Y;}if(!momentum)SavePosition();}
        else if(!consumed&&windows.TryGetValue(h,out var bubble))Click(bubble);
        dragging=false;Wake();
    }
    private nint Procedure(nint h,uint m,nuint w,nint l)
    {
        if(disposed)return Win32.DefWindowProc(h,m,w,l);
#if HYBRID_ACCEPTANCE_ONLY
        if(presentationWindows.TryGetValue(h,out var presentation))return presentation.Procedure(h,m,w,l);
        if(presentationOnly){if(m==0x84)return -1;if(m==0x21)return 3;if(m==0x10)return 0;return Win32.DefWindowProc(h,m,w,l);}
#endif
        if(m==0x21)return 3;if(m==0x20){Win32.SetCursor(Win32.ArrowCursor);return 1;}
        if(m is 0x246 or 0x245 or 0x247){uint id=(uint)w&0xffff;if(Win32.GetPointerInfo(id,out var info)&&info.pointerType is 2 or 3){if(h==main){if((info.pointerFlags&0x8000)!=0){twoFinger.Reset();CancelInput();return 0;}if(twoFinger.Feed(m,id,info.ptPixelLocation.X,info.ptPixelLocation.Y,()=>{CancelInput(false);Wake();},(x,y)=>{position.X+=x;position.Y+=y;ConstrainMain();animation.Start();DrawAll();},()=>SavePosition()))return 0;}if(m==0x246){pointer=id;Down(h,info.ptPixelLocation);}else if(id==pointer){if((info.pointerFlags&0x8000)!=0){pressed=0;hold.Stop();}else if(m==0x245)Move(info.ptPixelLocation);else Up();}return 0;}}
        if(m is 0x201 or 0x200 or 0x202){if(!Options.ArkMouseEnabled||((ulong)Win32.GetMessageExtraInfo()&0xffffff00)==0xff515700)return 0;Win32.GetCursorPos(out var p);if(m==0x201&&pressed==0){mousePressed=true;Down(h,p);if(pressed!=h||!Win32.TryCapture(h))CancelInput();}else if(m==0x200&&mousePressed)Move(p);else if(m==0x202&&mousePressed){mousePressed=false;Up();Win32.ReleaseOwnedCapture(h);}return 0;}
        if(m==0x24c||(m==0x215&&mousePressed))CancelInput();
        if(m is 0x7e or 0x2e0)SettingsChanged();return Win32.DefWindowProc(h,m,w,l);
    }
    private static GraphicsPath Rounded(float w,float h,float radius){var path=new GraphicsPath();float d=radius*2;path.AddArc(1,1,d,d,180,90);path.AddArc(w-d-1,1,d,d,270,90);path.AddArc(w-d-1,h-d-1,d,d,0,90);path.AddArc(1,h-d-1,d,d,90,90);path.CloseFigure();return path;}
    internal bool IsPresented=>Win32.IsWindowVisible(main);
#if HYBRID_ACCEPTANCE_ONLY
    private bool PresentationHit(nint h,Win32.POINT p){
        if(!Win32.GetWindowRect(h,out var rect))return false;
        var padding=(int)Math.Ceiling(8*Win32.Scale(new(rect.Left,rect.Top)));
        return p.X>=rect.Left+padding&&p.X<rect.Right-padding&&p.Y>=rect.Top+padding&&p.Y<rect.Bottom-padding;
    }
    private bool BubblePinned(ArkBubble b)=>nativeVisual!=null?nativeVisual.Bubbles[profile.Buttons.IndexOf(b)].Pinned:b.Pinned;
    private bool AllPinned=>nativeVisual?.AllPinned??profile.AllPinned;
    internal void ApplyPresentationVisual(NativeSettingsClient.ArkVisual visual){
        if(disposed||presentationPointer==null)return;
        if(visual.Header.Count!=profile.Buttons.Count){presentationAbort?.Invoke();return;}
        nativeVisual=visual;
        position=new(visual.Header.X,visual.Header.Y);followX=position.X;followY=position.Y;followVx=followVy=0;
        expanded=visual.Expanded;dragging=visual.Moving;
        pressed=visual.Pressed==-1?main:0;heldBubble=visual.Held>=0?profile.Buttons[visual.Held]:null;
        if(visual.Pressed>=0){foreach(var pair in windows)if(ReferenceEquals(pair.Value,profile.Buttons[visual.Pressed])){pressed=pair.Key;break;}}
        suppressed=false;
        if(pressed!=0||dragging||expanded)Wake();else animation.Start();
        DrawAll();
    }
#else
    private bool BubblePinned(ArkBubble b)=>b.Pinned;
    private bool AllPinned=>profile.AllPinned;
#endif
    private void DrawAll()
    {
        if(disposed)return;
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed||sharedStaging)return;
#endif
        foreach(var (h,bubble) in windows)
        {
#if HYBRID_ACCEPTANCE_ONLY
            if((!presentationOnly&&!TabletRuntime.FeatureEnabled("ArkToggle",Options.ArkEnabled)&&!preview)||(suppressed&&!preview)||(bubble!=null&&bubbleProgress.GetValueOrDefault(bubble)==0))
#else
            if((!TabletRuntime.FeatureEnabled("ArkToggle",Options.ArkEnabled)&&!preview)||(suppressed&&!preview)||(bubble!=null&&bubbleProgress.GetValueOrDefault(bubble)==0))
#endif
            {
#if HYBRID_ACCEPTANCE_ONLY
                DesktopVisibility.ForgetWindow(h);GlassHide(h,bubble);if(glassFailed)return;
#else
                DesktopVisibility.HideFeatureWindow(h);
#endif
                continue;
            }
            Draw(h,bubble);if(disposed)return;
#if HYBRID_ACCEPTANCE_ONLY
            if(glassFailed)return;
#endif
            if(!IsVisible(h))
            {
                Win32.ShowWindow(h,4);
#if HYBRID_ACCEPTANCE_ONLY
                if(glass!=null&&!glass.ArkWake()){GlassFailure();return;}
#endif
            }
        }
    }
    private void Draw(nint h,ArkBubble? bubble)
    {
        var point=bubble==null?position:BubblePosition(bubble);double dpi=Win32.Scale(point);int width=(int)Math.Ceiling((bubble==null?Options.ArkSize*pressScale:BubbleWidth(bubble)*(pressed==h?1.04:1))*dpi),height=(int)Math.Ceiling((bubble==null?Options.ArkSize*pressScale:48*(pressed==h?1.04:1))*dpi);var area=Win32.Monitor(point).rcMonitor;if(bubble!=null){point.X=Math.Clamp(point.X,area.Left,Math.Max(area.Left,area.Right-width));point.Y=Math.Clamp(point.Y,area.Top,Math.Max(area.Top,area.Bottom-height));}
        int padding=(int)Math.Ceiling(8*dpi);var drawPoint=new Win32.POINT(point.X-padding,point.Y-padding);
        double progress=bubble==null?1:bubbleProgress.GetValueOrDefault(bubble);if(bubble!=null&&pressed!=h){double fly=1-Math.Pow(1-progress,2);
            if(expanded||BubblePinned(bubble)){point.X=(int)(position.X+(point.X-position.X)*fly);point.Y=(int)(position.Y+(point.Y-position.Y)*fly);}}
        drawPoint=new(point.X-padding,point.Y-padding);
        string frame=$"{width}:{height}:{progress}:{opacity}:{profile.Opacity}:{profile.BubbleOpacity}:{dragging&&h==pressed}:{(bubble!=null&&BubblePinned(bubble))}:{AllPinned}:{ReferenceEquals(bubble,heldBubble)&&heldBubble!=null}:{AccentTheme.Color}:{(bubble==null?summon.Progress:1):F3}";
        if(rendered.TryGetValue(h,out var last)&&last.Key==frame&&(!HasRoleGlass||last.X==point.X&&last.Y==point.Y)){if(last.X!=point.X||last.Y!=point.Y)Win32.SetWindowPos(h,0,drawPoint.X,drawPoint.Y,0,0,0x15);rendered[h]=(frame,point.X,point.Y);return;}
        rendered[h]=(frame,point.X,point.Y);
        using var bitmap=new Bitmap(width+2*padding,height+2*padding,PixelFormat.Format32bppPArgb);using(var g=Graphics.FromImage(bitmap)){g.SmoothingMode=SmoothingMode.AntiAlias;g.TranslateTransform(padding,padding);using var shape=Rounded(width,height,(float)(Math.Min(width,height)*(bubble == null ? .36 : .25)));var highlight=AccentTheme.Color;bool held=bubble!=null&&ReferenceEquals(bubble,heldBubble);using var fill=held?(Brush)new SolidBrush(Color.FromArgb(highlight.R,highlight.G,highlight.B)):NativeMaterial.Create(store.Value,"Ark",ColorTranslator.FromHtml(bubble==null?profile.Color:profile.BubbleColor),new RectangleF(0,0,width,height));if(bubble!=null){if(!HasRoleGlass||held)g.FillPath(fill,shape);}else if(!HasRoleGlass){var reveal=summon.Sample(50d/58);if(reveal.Outer>.01){var transform=g.Save();g.TranslateTransform(width/2f,height/2f);g.ScaleTransform((float)reveal.Outer,(float)reveal.Outer);g.TranslateTransform(-width/2f,-height/2f);g.FillPath(fill,shape);g.Restore(transform);}}if(dragging&&h==pressed&&(bubble!=null||Options.ArkMoveOutline)){var accent=AccentTheme.Color;using var pen=new Pen(Color.FromArgb(accent.R,accent.G,accent.B),(float)(4*dpi));float gap=(float)(4*dpi);g.TranslateTransform(-gap,-gap);using var outlineShape=Rounded(width+2*gap,height+2*gap,(float)(Math.Min(width,height)*(bubble == null ? .36 : .25))+gap);g.DrawPath(pen,outlineShape);g.TranslateTransform(gap,gap);}if(bubble==null){float ratio=(float)summon.Sample(50d/58).Inner,inset=(1-ratio)/2;if(ratio>.03){g.TranslateTransform(width*inset,height*inset);using var inner=Rounded(width*ratio,height*ratio,width*ratio*.36f);using var ink=new SolidBrush(Color.FromArgb(220,225,225,230));g.FillPath(ink,inner);g.ResetTransform();}}else {var a=bubble.Action;using var ink=new SolidBrush(held?Color.White:Color.FromArgb((int)(255*a.TextOpacity),ColorTranslator.FromHtml(a.TextColor)));float textLeft=12*(float)dpi;if(images.TryGetValue(a.IconPath,out var icon)){g.DrawImage(icon,10*(float)dpi,12*(float)dpi,24*(float)dpi,24*(float)dpi);textLeft=42*(float)dpi;}else if(a.Icon.Length>0){using var font=new Font(SystemIconFont.Resolve(a.IconFont),20*(float)dpi,GraphicsUnit.Pixel);g.DrawString(a.Icon,font,Brushes.White,new PointF(10*(float)dpi,11*(float)dpi));textLeft=42*(float)dpi;}using var labelFont=new Font("Microsoft YaHei UI",12*(float)dpi,GraphicsUnit.Pixel);using var format=new StringFormat{Alignment=StringAlignment.Center,LineAlignment=StringAlignment.Center,Trimming=StringTrimming.EllipsisCharacter};g.DrawString(Caption(a),labelFont,ink,new RectangleF(textLeft,0,width-textLeft-((BubblePinned(bubble)||AllPinned)?24:10)*(float)dpi,height),format);if(BubblePinned(bubble)||AllPinned){var accent=AccentTheme.Color;using var pin=new SolidBrush(Color.FromArgb(accent.R,accent.G,accent.B));g.FillEllipse(pin,width-17*(float)dpi,height/2-3*(float)dpi,6*(float)dpi,6*(float)dpi);}}}
#if HYBRID_ACCEPTANCE_ONLY
        if(glass!=null){GlassDraw(h,bubble,bitmap,drawPoint,width,height,padding,dpi,progress);return;}
#endif
        if(captureHeldFixture&&bubble!=null&&ReferenceEquals(bubble,heldBubble)){bitmap.Save(Path.Combine(AppContext.BaseDirectory,"bubble-held-v0814.png"));captureHeldFixture=false;}
        LayeredFrame.Present(h,bitmap,drawPoint,(byte)(255*(bubble==null?opacity*profile.Opacity:progress*profile.BubbleOpacity)));
    }
    private static string Caption(GestureAction a)=>a.Label.Length>0?a.Label:ActionNames.Describe(a);
    private double BubbleWidth(ArkBubble bubble){string key=$"{Caption(bubble.Action)}:{bubble.Action.Icon}:{bubble.Action.IconPath}:{BubblePinned(bubble)||AllPinned}";if(measured.TryGetValue(bubble,out var cached)&&cached.Key==key)return cached.Width;using var bitmap=new Bitmap(1,1);using var g=Graphics.FromImage(bitmap);using var font=new Font("Microsoft YaHei UI",12,GraphicsUnit.Pixel);double width=Math.Clamp(g.MeasureString(Caption(bubble.Action),font).Width+28+(bubble.Action.Icon.Length>0||bubble.Action.IconPath.Length>0?30:0)+((BubblePinned(bubble)||AllPinned)?14:0),48,Math.Max(48,Win32.Monitor(position).rcWork.Width/Win32.Scale(position)-24));measured[bubble]=(key,width);return width;}
    public void Dispose(){if(disposed)return;disposed=true;
#if HYBRID_ACCEPTANCE_ONLY
        glassTimeout?.Dispose();
#endif
        hold.Dispose();idle.Dispose();animation.Dispose();click.Dispose();summon.Dispose();CancelInput();
#if HYBRID_ACCEPTANCE_ONLY
        if(sharedPrepared.Count!=0)foreach(var h in windows.Keys)Win32.ShowWindow(h,0);bool released=glass==null||glass.Close();if(!released)Diagnostics.Error(new InvalidOperationException("Ark glass terminal release unconfirmed."),"ArkGlass.Close");glass=null;if(released&&sharedPrepared.Count!=0&&!RestoreSharedPreparation(false))Diagnostics.Error(new InvalidOperationException("Ark shared exclusion release unconfirmed."),"ArkGlass.Unprepare");glassNodes.Clear();glassReady.Clear();glassConverted.Clear();
#endif
#if HYBRID_ACCEPTANCE_ONLY
        store.Changed-=StoreSettingsChanged;store.Replaced-=SettingsReplaced;AccentTheme.Changed-=DrawAll;OverlayOrder.ForegroundChanged-=ForegroundChanged;ClearWindows();foreach(var image in images.Values)image.Dispose();images.Clear();if(presentationOnly)UnregisterClass(windowClass,Win32.GetModuleHandle(null));}
#else
        store.Changed-=StoreSettingsChanged;store.Replaced-=SettingsReplaced;AccentTheme.Changed-=DrawAll;OverlayOrder.ForegroundChanged-=ForegroundChanged;ClearWindows();foreach(var image in images.Values)image.Dispose();images.Clear();}
#endif
}






