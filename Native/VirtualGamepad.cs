using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using TouchAssistant.Models;
using TouchAssistant.Core;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal sealed class VirtualGamepad:IDisposable
{
    private static void RoundedPolygon(GraphicsPath path,PointF[] points,float radius,bool sharpJunctions=false){
        if(radius<=0){path.AddPolygon(points);return;}
        PointF last=default,first=default;
        for(int i=0;i<points.Length;i++){var p=points[i];var before=points[(i+points.Length-1)%points.Length];var after=points[(i+1)%points.Length];float ax=before.X-p.X,ay=before.Y-p.Y,bx=after.X-p.X,by=after.Y-p.Y;float al=MathF.Sqrt(ax*ax+ay*ay),bl=MathF.Sqrt(bx*bx+by*by),cut=Math.Min(radius,Math.Min(al,bl)*.45f);if(sharpJunctions&&ax*by-ay*bx>0)cut=0;var start=new PointF(p.X+ax/al*cut,p.Y+ay/al*cut);var end=new PointF(p.X+bx/bl*cut,p.Y+by/bl*cut);if(i==0){first=start;path.StartFigure();}else path.AddLine(last,start);path.AddBezier(start,new PointF(start.X+(p.X-start.X)*2/3,start.Y+(p.Y-start.Y)*2/3),new PointF(end.X+(p.X-end.X)*2/3,end.Y+(p.Y-end.Y)*2/3),end);last=end;}path.AddLine(last,first);path.CloseFigure();
    }
    // The same original path is used for the foreground and can be reused
    // as the exact non-layered HWND region by the scoped glass host.
    private static GraphicsPath BodyPath(GamepadControl option,float width,float height){
        var outline=new GraphicsPath();
        if(option.DPad){
            float a=width/3,b=width*2/3;
            RoundedPolygon(outline,new[]{new PointF(a,2),new PointF(b,2),new PointF(b,a),new PointF(width-2,a),
                new PointF(width-2,b),new PointF(b,b),new PointF(b,height-2),new PointF(a,height-2),
                new PointF(a,b),new PointF(2,b),new PointF(2,a),new PointF(a,a)},(float)option.CornerRadius,true);
        }else if(option.Joystick||option.Style=="Circle")outline.AddEllipse(2,2,width-4,height-4);
        else{
            float r=(float)Math.Clamp(option.CornerRadius,0,Math.Min(width,height)/2-2);
            if(r<1)outline.AddRectangle(new RectangleF(2,2,width-4,height-4));
            else{
                float d=r*2;outline.AddArc(2,2,d,d,180,90);outline.AddArc(width-2-d,2,d,d,270,90);
                outline.AddArc(width-2-d,height-2-d,d,d,0,90);outline.AddArc(2,height-2-d,d,d,90,90);outline.CloseFigure();
            }
        }
        return outline;
    }
#if HYBRID_ACCEPTANCE_ONLY
    private readonly bool recording,presentationOnly;private readonly PresentationSlottedContacts? presentationContacts;private readonly NativeSettingsClient.GamepadHeader? presentationHeader;private readonly Action? presentationAbort;private readonly NativeSettingsClient.GamepadNodeInventory? presentationInventory;private readonly Func<bool>? presentationLive;private bool presentationReady;private int? manualLayout;private readonly SettingsStore store;private readonly List<Control> controls=new();private readonly GamepadKeys keys;private string stamp="";private bool suppressed,disposed;private OverlayActionEpoch layoutEpoch;private readonly List<GamepadShield> shields=new();private readonly GamepadKeyboard keyboard=new();
#else
    private readonly bool recording;private int? manualLayout;private readonly SettingsStore store;private readonly List<Control> controls=new();private readonly GamepadKeys keys;private string stamp="";private bool suppressed,disposed;private OverlayActionEpoch layoutEpoch;private readonly List<GamepadShield> shields=new();private readonly GamepadKeyboard keyboard=new();
#endif
#if HYBRID_ACCEPTANCE_ONLY
    // Leased role rendering and shared layout transitions belong to Hybrid.
    private OriginalGlassBridge? glass;
    private OverlayTimer? glassTimeout;
    private bool glassReady,glassFailed,glassClosing,sharedAccepted,sharedRunning,sharedStaging;

    internal void SharedFirstPresented(){if(disposed||glassFailed||glassClosing)return;glassReady=true;glassTimeout?.Stop();}
    private void GlassFailure(){
        if(glassFailed||disposed)return;
        glassFailed=true;glassReady=false;glassTimeout?.Stop();
        foreach(var c in controls)Win32.ShowWindow(c.handle,0);
        foreach(var s in shields)s.SetVisible(false);
        presentationAbort?.Invoke();
    }
    internal async System.Threading.Tasks.Task<bool> TryPrepareSharedGlassAsync(BallPresentationSession lease,OriginalGlassBridge? retained,
        Func<OriginalGlassBridge> create,Action<OriginalGlassBridge> accept){
        if(disposed||!presentationOnly||presentationReady||glass!=null||!lease.Live)
            throw new InvalidOperationException("Shared Gamepad requires registered hidden windows.");
        if(!GamepadGlassGeometry.Eligible(presentationHeader!.Count,controls.Count>presentationHeader.Count)||
            controls.Any(c=>!c.GlassGeometry(out _,out _)||Win32.IsWindowVisible(c.handle))){
            if(retained!=null)throw new InvalidOperationException("Shared Gamepad next layout unsupported.");
            return lease.SharedUnavailable("initial Gamepad layout or geometry");
        }
        sharedStaging=true;
        try{
            foreach(var c in controls){
                if(c.PrepareSharedWindow())continue;
                if(retained!=null||!RollbackSharedWindows())throw new InvalidOperationException("Gamepad shared preparation refused or uncertain.");
                return lease.SharedUnavailable("bridge Gamepad window preparation");
            }
            if(retained!=null){
                glass=retained;sharedAccepted=true;sharedRunning=true;
                if(!retained.RebindGamepadShared(lease.GamepadGeneration))throw new InvalidOperationException("Gamepad shared rebind failed.");
            }else{
                var offer=await lease.AcquireSharedBackdropAsync();
                if(disposed||glassFailed||!lease.Live){
                    if(offer!=null)OriginalGlassBridge.DiscardSharedOffer(offer);
                    throw new InvalidOperationException("Gamepad shared presentation closed.");
                }
                if(offer==null){
                    if(!RollbackSharedWindows())throw new InvalidOperationException("Gamepad shared rollback failed.");
                    return lease.SharedUnavailable("native broker refused shared offer");
                }
                sharedAccepted=true;
                var bridge=create();glass=bridge;accept(bridge);
                if(bridge.BeginGamepadShared(lease.GamepadGrant.Token,lease.BackendPid,lease.GamepadGeneration,offer)!=1)
                    throw new InvalidOperationException("Gamepad shared attachment failed.");
            }
            glassTimeout?.Dispose();glassTimeout=new OverlayTimer(displayQueue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
            glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
            sharedStaging=false;
            foreach(var c in controls){c.Draw();if(glassFailed)throw new InvalidOperationException("Gamepad shared visual attach failed.");}
            if(retained!=null)await lease.ResumeGamepadSharedAsync();
            return true;
        }catch{GlassFailure();throw;}
        finally{sharedStaging=false;}
    }
    private bool RollbackSharedWindows(){
        bool ok=true;
        foreach(var c in controls)ok=c.RestoreSharedWindow()&&ok;
        if(ok){sharedStaging=false;foreach(var c in controls)c.Draw();}
        return ok;
    }
    internal bool SuspendSharedForLayout(uint generation){
        if(!sharedAccepted||glass==null||glassFailed||disposed)return false;
        glassClosing=true;glassTimeout?.Stop();glassReady=false;
        foreach(var c in controls)Win32.ShowWindow(c.handle,0);
        foreach(var s in shields)s.SetVisible(false);
        if(!glass.SuspendGamepadShared(generation)){GlassFailure();return false;}
        // The controller retains the bridge. The old HWNDs are destroyed by Dispose.
        glass=null;foreach(var c in controls)c.ReleaseGlassForeground();
        return true;
    }
    internal void PrepareGlass(BallPresentationSession lease,BallGlassStyle style){
        if(disposed||!presentationOnly||presentationReady||glass!=null||!lease.Live)
            throw new InvalidOperationException("Gamepad glass requires hidden registered windows.");
        if(!GamepadGlassGeometry.Eligible(presentationHeader!.Count,controls.Count>presentationHeader.Count)||
            controls.Any(c=>!c.GlassGeometry(out _,out _)||Win32.IsWindowVisible(c.handle)))return;
        var bridge=new OriginalGlassBridge(displayQueue,()=>lease.Live,GlassFailure,()=>{glassReady=true;glassTimeout?.Stop();});
        int result=bridge.BeginGamepad(lease.GamepadGrant.Token,lease.BackendPid,lease.GamepadGeneration,style);
        if(result==0){bridge.Close();return;}
        glass=bridge;
        if(result!=1){GlassFailure();throw new InvalidOperationException("Gamepad glass begin failed.");}
        glassTimeout?.Dispose();glassTimeout=new OverlayTimer(displayQueue);glassTimeout.IsRepeating=false;glassTimeout.Interval=TimeSpan.FromSeconds(2);
        glassTimeout.Tick+=(_,_)=>{if(glass?.AwaitingPresent==true)GlassFailure();};
        foreach(var c in controls){c.Draw();if(glassFailed)throw new InvalidOperationException("Gamepad glass attach failed.");}
    }
    internal bool CloseGlassForLayout(){
        if(glass==null)return !glassFailed;
        glassClosing=true;glassTimeout?.Stop();glassReady=false;
        foreach(var c in controls)Win32.ShowWindow(c.handle,0);
        foreach(var s in shields)s.SetVisible(false);
        if(!glass.Close()){GlassFailure();return false;}
        glass=null;foreach(var c in controls)c.ReleaseGlassForeground();
        if(sharedAccepted){foreach(var c in controls)if(!c.RestoreSharedWindow(false)){GlassFailure();return false;}}
        return true;
    }
#endif
#if HYBRID_ACCEPTANCE_ONLY
    private bool SharedInputBlocked()
    {
#if HYBRID_ACCEPTANCE_ONLY
        return sharedAccepted&&!glassReady&&presentationReady&&!disposed&&!glassFailed&&!glassClosing;
#else
        return false;
#endif
    }
    private bool RoleGlassSharedReady
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return !sharedAccepted||glassReady;
#else
            return true;
#endif
        }
    }
    private bool RoleGlassTouchReady
    {
        get
        {
#if HYBRID_ACCEPTANCE_ONLY
            return !glassFailed&&!glassClosing&&(glass==null||glassReady);
#else
            return true;
#endif
        }
    }
#endif
    private readonly Microsoft.UI.Dispatching.DispatcherQueue displayQueue=Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread();
    private void DisplayChanged(object? sender,EventArgs args)=>displayQueue.TryEnqueue(()=>{if(disposed)return;stamp="";Sync();if(!disposed)store.Save();});
    internal bool IsSuppressed=>suppressed;
    internal int ShieldCount=>shields.Count;
#if HYBRID_ACCEPTANCE_ONLY
    public void SetSuppressed(bool value){if(disposed||suppressed==value)return;suppressed=value;layoutEpoch.Invalidate();foreach(var shield in shields)shield.SetVisible(!value);foreach(var c in controls){c.Cancel();if(value)DesktopVisibility.HideFeatureWindow(c.handle);else Win32.ShowWindow(c.handle,4);if(value)c.fade.Pause();else c.fade.Active(false);}if(!value&&!presentationOnly)OverlayOrder.RaiseAll();}
#else
    public void SetSuppressed(bool value){if(disposed||suppressed==value)return;suppressed=value;layoutEpoch.Invalidate();foreach(var shield in shields)shield.SetVisible(!value);foreach(var c in controls){c.Cancel();if(value)DesktopVisibility.HideFeatureWindow(c.handle);else Win32.ShowWindow(c.handle,4);if(value)c.fade.Pause();else c.fade.Active(false);}if(!value)OverlayOrder.RaiseAll();}
#endif
    public bool Editing {get;private set;}
    public event Action<GestureAction,Win32.POINT>? Trigger;
    public event Action<GamepadControl>? Selected;
    public event Action? LayoutChanged;
#if HYBRID_ACCEPTANCE_ONLY
    private void NextLayout(){if(disposed||presentationOnly||suppressed||Editing)return;long epoch=layoutEpoch.Current;displayQueue.TryEnqueue(()=>{if(disposed||suppressed||Editing||DesktopVisibility.Locked||!layoutEpoch.Allows(epoch)||(!recording&&!InputDesktopState.CanInteract()))return;layoutEpoch.Invalidate();var settings=store.Value.Gamepad;manualLayout=((manualLayout??settings.Layouts.IndexOf(ApplicationBindings.Layout(settings)))+1)%settings.Layouts.Count;settings.SelectLayout(manualLayout.Value);store.Save();LayoutChanged?.Invoke();});}
#else
    private void NextLayout(){if(disposed||suppressed||Editing)return;long epoch=layoutEpoch.Current;displayQueue.TryEnqueue(()=>{if(disposed||suppressed||Editing||DesktopVisibility.Locked||!layoutEpoch.Allows(epoch)||(!recording&&!InputDesktopState.CanInteract()))return;layoutEpoch.Invalidate();var settings=store.Value.Gamepad;manualLayout=((manualLayout??settings.Layouts.IndexOf(ApplicationBindings.Layout(settings)))+1)%settings.Layouts.Count;settings.SelectLayout(manualLayout.Value);store.Save();LayoutChanged?.Invoke();});}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    public VirtualGamepad(SettingsStore store,Action<IReadOnlyList<int>,bool>? sender=null,bool presentationOnly=false,NativeSettingsClient.GamepadHeader? presentationHeader=null,Func<PresentationSlottedContacts.Sample,bool>? presentationPointer=null,Action? presentationAbort=null,NativeSettingsClient.GamepadNodeInventory? presentationInventory=null,Func<bool>? presentationLive=null,uint presentationGeneration=1){
#else
    public VirtualGamepad(SettingsStore store,Action<IReadOnlyList<int>,bool>? sender=null){
#endif
#if HYBRID_ACCEPTANCE_ONLY
        this.store=store;this.presentationOnly=presentationOnly;recording=sender!=null||presentationOnly;
        this.presentationHeader=presentationHeader;this.presentationAbort=presentationAbort;this.presentationInventory=presentationInventory;this.presentationLive=presentationLive;
        if(presentationHeader!=null){if(!presentationOnly||presentationPointer==null||presentationAbort==null||presentationInventory==null||presentationLive==null)throw new ArgumentException("Incomplete gamepad presentation grant.");presentationContacts=new(presentationInventory.Nodes.Length,presentationPointer,presentationAbort,presentationGeneration);suppressed=true;}
        keys=new(presentationOnly?static (_,_)=>{}:sender??SystemControl.SetKeysHeld);
        if(!presentationOnly){OverlayOrder.ForegroundChanged+=Foreground;Microsoft.Win32.SystemEvents.DisplaySettingsChanged+=DisplayChanged;}
#else
        this.store=store;recording=sender!=null;
        keys=new(sender??SystemControl.SetKeysHeld);
        OverlayOrder.ForegroundChanged+=Foreground;Microsoft.Win32.SystemEvents.DisplaySettingsChanged+=DisplayChanged;
#endif
        try{Sync();}catch{Dispose();throw;}
    }
    private void Foreground(nint h){if(disposed)return;layoutEpoch.Invalidate();Win32.GetWindowThreadProcessId(h,out uint pid);if(pid!=Environment.ProcessId)manualLayout=null;if(!suppressed){foreach(var shield in shields)shield.SetVisible(true);foreach(var c in controls)OverlayOrder.Raise(c.handle);}foreach(var control in controls)control.Cancel();keys.Clear();if(!recording&&!suppressed&&TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled)&&store.Value.Gamepad.AutoSwitchEnglish)GamepadInputLanguage.EnsureEnglish();Sync();}
#if HYBRID_ACCEPTANCE_ONLY
    public void Sync(){if(disposed)return;if(presentationHeader!=null&&stamp.Length!=0){presentationAbort?.Invoke();return;}var activeLayout=presentationOnly?store.Value.Gamepad.Layouts[presentationHeader?.Layout??store.Value.Gamepad.ActiveLayout]:Editing?store.Value.Gamepad.Layouts[store.Value.Gamepad.ActiveLayout]:manualLayout is int index&&index<store.Value.Gamepad.Layouts.Count?store.Value.Gamepad.Layouts[index]:ApplicationBindings.Layout(store.Value.Gamepad);if(presentationHeader!=null){var plan=GamepadPresentationLayout.Build(store.Value.Gamepad,presentationHeader.Layout);if(plan==null||plan.Count(n=>n.Role==GamepadPresentationNodeRole.Control)!=presentationHeader.Count||!GamepadPresentationLayout.Matches(store.Value.Gamepad,presentationHeader.Layout,presentationInventory!.Nodes.Select(n=>n.Key).ToArray()))throw new InvalidOperationException("Gamepad layout differs from the granted inventory.");}string next=JsonSerializer.Serialize(new{store.Value.Gamepad,Active=store.Value.Gamepad.Layouts.IndexOf(activeLayout)});if(next==stamp)return;layoutEpoch.Invalidate();stamp=next;foreach(var shield in shields)shield.Dispose();shields.Clear();foreach(var c in controls)c.Dispose();controls.Clear();keys.Clear();if(!TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))Editing=false;if(!presentationOnly&&TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled)){var layout=activeLayout;keyboard.ScanCodes=true;foreach(var area in layout.Shields!){if(!area.Enabled)continue;var shield=new GamepadShield(area,shields.Count);shields.Add(shield);shield.SetEditing(Editing);shield.SetVisible(!suppressed);}}if(presentationInventory!=null)for(int slot=0;slot<presentationInventory.Nodes.Length;slot++){var n=presentationInventory.Nodes[slot];if(n.Key.Role==GamepadPresentationNodeRole.Shield)shields.Add(new GamepadShield(n,presentationContacts!.Window(slot),()=>presentationReady&&!disposed&&!suppressed&&presentationLive!(),presentationAbort!,()=>RoleGlassSharedReady,SharedInputBlocked));}if(presentationOnly||TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))for(int i=0;i<activeLayout.Controls.Count;i++){var option=activeLayout.Controls[i];var c=new Control(this,presentationOnly?CloneVisual(option):option,i);controls.Add(c);if(suppressed)Win32.ShowWindow(c.handle,0);}if((presentationOnly||TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))&&store.Value.Gamepad.ShowLayoutSelector){var option=presentationOnly?CloneVisual(store.Value.Gamepad.LayoutSelector):store.Value.Gamepad.LayoutSelector;option.IsLayoutSelector=true;option.Text=activeLayout.Name+"  ›";var c=new Control(this,option,presentationHeader?.Count??0);controls.Add(c);if(suppressed)Win32.ShowWindow(c.handle,0);}if(!presentationOnly)OverlayOrder.RaiseAll();}
#else
    public void Sync(){if(disposed)return;var activeLayout=Editing?store.Value.Gamepad.Layouts[store.Value.Gamepad.ActiveLayout]:manualLayout is int index&&index<store.Value.Gamepad.Layouts.Count?store.Value.Gamepad.Layouts[index]:ApplicationBindings.Layout(store.Value.Gamepad);string next=JsonSerializer.Serialize(new{store.Value.Gamepad,Active=store.Value.Gamepad.Layouts.IndexOf(activeLayout)});if(next==stamp)return;layoutEpoch.Invalidate();stamp=next;foreach(var shield in shields)shield.Dispose();shields.Clear();foreach(var c in controls)c.Dispose();controls.Clear();keys.Clear();if(!TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))Editing=false;if(TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled)){var layout=activeLayout;keyboard.ScanCodes=true;foreach(var area in layout.Shields!){if(!area.Enabled)continue;var shield=new GamepadShield(area,shields.Count);shields.Add(shield);shield.SetEditing(Editing);shield.SetVisible(!suppressed);}}if(TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))for(int i=0;i<activeLayout.Controls.Count;i++){var option=activeLayout.Controls[i];var c=new Control(this,option,i);controls.Add(c);if(suppressed)Win32.ShowWindow(c.handle,0);}if((TabletRuntime.FeatureEnabled("Gamepad",store.Value.Gamepad.Enabled))&&store.Value.Gamepad.ShowLayoutSelector){var option=store.Value.Gamepad.LayoutSelector;option.IsLayoutSelector=true;option.Text=activeLayout.Name+"  ›";var c=new Control(this,option,0);controls.Add(c);if(suppressed)Win32.ShowWindow(c.handle,0);}OverlayOrder.RaiseAll();}
#endif
#if HYBRID_ACCEPTANCE_ONLY
    internal bool PresentationContactsIdle=>presentationContacts?.Idle==true;
    internal void PreparePresentationVisual(NativeSettingsClient.GamepadVisual visual){
        if(disposed||presentationHeader==null||visual.Header!=presentationHeader||visual.Controls.Length!=presentationHeader.Count||controls.Count!=presentationInventory!.Nodes.Count(n=>n.Key.Role!=GamepadPresentationNodeRole.Shield))throw new InvalidOperationException("Gamepad initial visual identity mismatch.");
        for(int i=0;i<visual.Controls.Length;i++)controls[i].ApplyNative(visual.Controls[i]);
        if(!presentationReady)ApplyPresentationSelector(false);
    }
    internal void ApplyPresentationSelector(bool pressed){
        if(disposed||presentationHeader==null)return;
        var node=presentationInventory!.Nodes.SingleOrDefault(n=>n.Key.Role==GamepadPresentationNodeRole.Selector);
        if(node==null){if(pressed)presentationAbort?.Invoke();return;}
        if(controls.Count!=presentationHeader.Count+1||!controls[^1].option.IsLayoutSelector){presentationAbort?.Invoke();return;}
        controls[^1].ApplyNative(new(node.X,node.Y,node.Width,node.Height,-1,pressed,0,0));
    }
    internal void ApplyPresentationVisual(NativeSettingsClient.GamepadVisual visual){
        if(disposed||presentationHeader==null)return;
#if HYBRID_ACCEPTANCE_ONLY
        if(glassFailed||glassClosing)return;
#endif
        try{PreparePresentationVisual(visual);}catch{presentationAbort?.Invoke();return;}
        if(!presentationReady){
            presentationReady=true;suppressed=false;
            if(!presentationLive!()||!InputDesktopState.CanInteract()){presentationAbort?.Invoke();return;}
            try{
                foreach(var s in shields)if(!s.ShowPresentation())throw new InvalidOperationException("Shield show failed.");
                foreach(var c in controls)if(!Win32.SetWindowPos(c.handle,-1,0,0,0,0,0x53)||!Win32.IsWindowVisible(c.handle))throw new InvalidOperationException("Control show failed.");
#if HYBRID_ACCEPTANCE_ONLY
                if(glass!=null){glassTimeout?.Start();if(!sharedRunning&&!glass.Start())throw new InvalidOperationException("Gamepad glass start failed.");if(sharedAccepted)sharedRunning=true;}
#endif
            }catch{
                presentationReady=false;suppressed=true;
                foreach(var s in shields)s.SetVisible(false);foreach(var c in controls)Win32.ShowWindow(c.handle,0);
                presentationAbort?.Invoke();return;
            }
        }
    }
    private static GamepadControl CloneVisual(GamepadControl option)=>JsonSerializer.Deserialize<GamepadControl>(JsonSerializer.Serialize(option))??throw new InvalidOperationException("Cannot clone gamepad control.");
#endif
#if HYBRID_ACCEPTANCE_ONLY
    public void SetEditing(bool value){if(disposed||presentationOnly)return;layoutEpoch.Invalidate();foreach(var c in controls)c.Cancel();keys.Clear();Editing=value;Sync();foreach(var shield in shields)shield.SetEditing(value);foreach(var c in controls)c.Draw();}
#else
    public void SetEditing(bool value){if(disposed)return;layoutEpoch.Invalidate();foreach(var c in controls)c.Cancel();keys.Clear();Editing=value;Sync();foreach(var shield in shields)shield.SetEditing(value);foreach(var c in controls)c.Draw();}
#endif
    public void Dispose(){if(disposed)return;disposed=true;layoutEpoch.Close();
#if HYBRID_ACCEPTANCE_ONLY
        glassTimeout?.Dispose();glassTimeout=null;if(!CloseGlassForLayout())Diagnostics.Error(new InvalidOperationException("Gamepad glass terminal release unconfirmed."),"GamepadGlass.Close");
#endif
#if HYBRID_ACCEPTANCE_ONLY
        presentationContacts?.Reset();foreach(var shield in shields)shield.Dispose();shields.Clear();if(!presentationOnly){OverlayOrder.ForegroundChanged-=Foreground;Microsoft.Win32.SystemEvents.DisplaySettingsChanged-=DisplayChanged;}foreach(var c in controls)c.Dispose();controls.Clear();keys.Dispose();}
#else
        foreach(var shield in shields)shield.Dispose();shields.Clear();OverlayOrder.ForegroundChanged-=Foreground;Microsoft.Win32.SystemEvents.DisplaySettingsChanged-=DisplayChanged;foreach(var c in controls)c.Dispose();controls.Clear();keys.Dispose();}
#endif
    internal void CheckSlideInput()
    {
        var buttons=controls.Where(c=>!c.option.Directional&&!c.option.IsLayoutSelector).Take(2).ToArray();
        if(buttons.Length!=2)throw new InvalidOperationException("Need two buttons");
        var first=buttons[0];var second=buttons[1];var before=second.position;
        try{
            second.position=new(first.position.X+first.Pixels+40,first.position.Y);
            var a=new Win32.POINT(first.position.X+first.Pixels/2,first.position.Y+first.PixelHeight/2);
            var b=new Win32.POINT(second.position.X+second.Pixels/2,second.position.Y+second.PixelHeight/2);
            first.Point(0x246,101,a);if(first.ActiveDirection!=0)throw new InvalidOperationException("Initial press missing");
            first.Point(0x245,101,b);if(first.ActiveDirection!=-1||second.ActiveDirection!=0)throw new InvalidOperationException("Slide did not transfer input");
            first.Point(0x245,101,new(first.position.X-20,first.position.Y-20));if(second.ActiveDirection!=-1)throw new InvalidOperationException("Leaving buttons retained input");
            first.Point(0x245,101,a);if(first.ActiveDirection!=0)throw new InvalidOperationException("Slide reentry missing");
            first.Point(0x247,101,a);if(first.ActiveDirection!=-1||second.ActiveDirection!=-1)throw new InvalidOperationException("Lift retained input");
            first.Point(0x246,102,a);first.Point(0x245,102,b);first.Cancel();if(second.ActiveDirection!=-1)throw new InvalidOperationException("Cancel retained transferred input");
        }finally{first.Cancel();second.Cancel();second.position=before;}
    }
    internal async System.Threading.Tasks.Task CheckCenterClicksAsync()
    {
        var control=controls.First(c=>c.option.Joystick);var received=new List<GestureAction>();void Record(GestureAction action,Win32.POINT point)=>received.Add(action);Trigger+=Record;
        var tap=control.option.CenterTap;var twice=control.option.CenterDoubleTap;
        try{
            control.option.CenterTap=GestureAction.BuiltIn("Desktop");control.option.CenterDoubleTap=GestureAction.BuiltIn("StartMenu");
            var point=new Win32.POINT(control.position.X+control.Pixels/2,control.position.Y+control.PixelHeight/2);
            void Click(){control.Point(0x246,101,point);control.Point(0x247,101,point);}
            Click();await System.Threading.Tasks.Task.Delay(450);if(received.Count!=1||received[0]!=control.option.CenterTap)throw new InvalidOperationException("中心单击失败");
            received.Clear();Click();Click();await System.Threading.Tasks.Task.Delay(450);if(received.Count!=1||received[0]!=control.option.CenterDoubleTap)throw new InvalidOperationException("中心双击重复触发");
            received.Clear();Click();control.Cancel();await System.Threading.Tasks.Task.Delay(450);if(received.Count!=0)throw new InvalidOperationException("取消后延迟单击仍触发");
            control.Point(0x246,101,point);control.Point(0x245,101,new(point.X+40,point.Y));control.Point(0x247,101,point);await System.Threading.Tasks.Task.Delay(450);if(received.Count!=0)throw new InvalidOperationException("拖动被识别成单击");
        }finally{control.Cancel();control.option.CenterTap=tap;control.option.CenterDoubleTap=twice;Trigger-=Record;}
    }
    internal void CheckV0822(){SetEditing(true);foreach(var control in controls){double before=control.Width;var p=new Win32.POINT(control.position.X+control.Pixels-8,control.position.Y+control.PixelHeight-8);control.Point(0x246,0,p);control.Point(0x245,0,new(p.X+20,p.Y+20));control.Point(0x247,0,new(p.X+20,p.Y+20));if(control.Width<=before)throw new InvalidOperationException("控件拖动缩放失败");}SetEditing(false);var first=controls[0];var anchor=first.position;var point=new Win32.POINT(anchor.X+first.Pixels/2,anchor.Y+first.PixelHeight/2);first.Point(0x246,501,point);first.Point(0x246,502,new(point.X+20,point.Y));first.Point(0x245,501,new(point.X+30,point.Y));first.Point(0x245,502,new(point.X+50,point.Y));first.Point(0x247,501,new(point.X+30,point.Y));first.Point(0x247,502,new(point.X+50,point.Y));if(first.position.X<=anchor.X)throw new InvalidOperationException("双指没有移动控件");}
    internal void CheckV0821()
    {
        SetEditing(true);var control=controls.First(c=>!c.option.IsLayoutSelector);GamepadControl? selected=null;Selected+=c=>selected=c;var point=new Win32.POINT(control.position.X+control.Pixels/2,control.position.Y+control.PixelHeight/2);control.Point(0x246,201,point);control.Point(0x247,201,point);if(selected!=control.option)throw new InvalidOperationException("编辑点击没有定位事件");
        var selector=controls.Single(c=>c.option.IsLayoutSelector);double before=selector.option.Width;point=new(selector.position.X+selector.Pixels-4,selector.position.Y+selector.PixelHeight-4);selector.Point(0x246,202,point);selector.Point(0x245,202,new(point.X+24,point.Y+12));selector.Point(0x247,202,new(point.X+24,point.Y+12));if(selector.option.Width<=before)throw new InvalidOperationException("布局选择按钮无法调整大小");SetEditing(false);
    }
    internal void CheckControls(string directory)
    {
        if(controls.Count<2)throw new InvalidOperationException("缺少默认控件。");
        foreach(var control in controls)control.Draw(System.IO.Path.Combine(directory,control.option.Joystick?"gamepad-stick-v0818.png":"gamepad-button-v0818.png"));
        SetEditing(true);var first=controls[0];var before=first.position;var point=new Win32.POINT(before.X+first.Pixels/2,before.Y+first.Pixels/2);first.Point(0x246,99,point);first.Point(0x245,99,new(point.X+20,point.Y-20));first.Point(0x247,99,new(point.X+20,point.Y-20));if(first.option.X==before.X&&first.option.Y==before.Y)throw new InvalidOperationException("编辑模式不能移动控件。");SetEditing(false);
        var button=controls.First(c=>!c.option.Joystick);point=new(button.position.X+button.Pixels/2,button.position.Y+button.Pixels/2);button.Point(0x246,98,point);button.Point(0x247,98,point);
    }
    internal void CheckStyles(string directory){
        if(shields.Count==0)throw new InvalidOperationException("防误触区域未创建");var shield=shields[0];var foreground=Win32.GetForegroundWindow();SetEditing(true);shield.Point(0x246,501,new(400,400));shield.Point(0x245,501,new(420,380));shield.Point(0x247,501,new(420,380));SetEditing(false);if(Win32.GetForegroundWindow()!=foreground)throw new InvalidOperationException("防误触区域改变了焦点");
        var stick=controls.First(c=>c.option.Joystick);var point=new Win32.POINT(stick.position.X+stick.Pixels/2,stick.position.Y+stick.Pixels/8);stick.Point(0x246,301,point);stick.Draw(System.IO.Path.Combine(directory,"joystick-direction-v0819.png"));stick.Point(0x247,301,point);
        foreach(var c in controls.Where(c=>!c.option.Joystick))c.Draw(System.IO.Path.Combine(directory,"button-"+c.option.Style+"-v0819.png"));
        SetSuppressed(true);if(!IsSuppressed)throw new InvalidOperationException("面板未隐藏控件");SetSuppressed(false);
    }
    private sealed class Control:IDisposable
    {
        [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
#if HYBRID_ACCEPTANCE_ONLY
        private Bitmap? iconImage;internal readonly IdleOpacity fade;private readonly PresentationTouchWindow? presentationTouch;private NativeSettingsClient.GamepadControlVisual? nativeVisual;
#else
        private Bitmap? iconImage;internal readonly IdleOpacity fade;
#endif
        private readonly VirtualGamepad parent;internal readonly GamepadControl option;private readonly string caption;private readonly Win32.WndProc callback;internal readonly nint handle;private readonly string cls;
        internal Win32.POINT position;private Win32.POINT start,initial,twoFingerPosition;private uint pointer;private readonly TwoFingerDrag twoFinger=new();private bool pressed,mouse,resizing;private double initialWidth,initialHeight;private int direction=-1;internal int ActiveDirection=>direction;private double dx,dy;
#if HYBRID_ACCEPTANCE_ONLY
        private double Grip=>Math.Min(32,Math.Min(Width,Height)*.35);private double Scale=>Win32.Scale(position);internal double Width=>option.Directional?option.Size:option.Width;private double Height=>option.Directional?option.Size:option.Style is "Circle" or "Square"?option.Width:option.Height;internal int Pixels=>nativeVisual?.Width??(int)Math.Ceiling(Width*Scale);internal int PixelHeight=>nativeVisual?.Height??(int)Math.Ceiling(Height*Scale);
#else
        private double Grip=>Math.Min(32,Math.Min(Width,Height)*.35);private double Scale=>Win32.Scale(position);internal double Width=>option.Directional?option.Size:option.Width;private double Height=>option.Directional?option.Size:option.Style is "Circle" or "Square"?option.Width:option.Height;internal int Pixels=>(int)Math.Ceiling(Width*Scale);internal int PixelHeight=>(int)Math.Ceiling(Height*Scale);
#endif
        public Control(VirtualGamepad parent,GamepadControl option,int index)
        {
            this.parent=parent;this.option=option;
            caption=GamepadLabelPolicy.Resolve(option.IsLayoutSelector,option.Directional,option.Text,option.Appearance?.Label,option.Name,()=>{
                var binding=option.Action;
                return binding.Enabled && (binding.Kind switch {
                    ActionKind.Keys => binding.Keys.Count != 0,
                    ActionKind.BuiltIn or ActionKind.Launch => !string.IsNullOrWhiteSpace(binding.Command),
                    _ => false
                }) ? ActionNames.Describe(binding) : null;
            });
            if(option.Appearance?.IconPath is string path&&System.IO.File.Exists(path)){try{using var image=Image.FromFile(path);iconImage=new Bitmap(image,new Size(64,64));}catch{}}Win32.GetCursorPos(out var cursor);var area=Win32.Monitor(cursor).rcWork;double scale=Win32.Scale(cursor);int size=(int)(Width*scale);
            position=new(option.X??(option.Joystick?area.Left+(int)((40+(index%4)*88)*scale):area.Right-size-(int)((40+(index%4)*88)*scale)),option.Y??(area.Bottom-size-(int)((40+(index/4)*100)*scale)));if(option.IsLayoutSelector&&option.X==null&&option.Y==null)position=new(area.Left+(area.Width-size)/2,area.Top+(int)(48*scale));if(option.WorkWidth>0&&option.WorkHeight>0){var current=Win32.Monitor(new(option.WorkLeft+option.WorkWidth/2,option.WorkTop+option.WorkHeight/2)).rcWork;position=new((int)Math.Round(GamepadGeometry.Reflow(position.X,option.WorkLeft,option.WorkWidth,current.Left,current.Width,Width*Win32.Scale(position))),(int)Math.Round(GamepadGeometry.Reflow(position.Y,option.WorkTop,option.WorkHeight,current.Top,current.Height,Height*Win32.Scale(position))));}Constrain();option.X=position.X;option.Y=position.Y;
            fade=new(()=>option.Opacity,()=>option.IdleOpacity,()=>Draw());
#if HYBRID_ACCEPTANCE_ONLY
            if(parent.presentationContacts!=null&&parent.presentationAbort!=null)presentationTouch=new(parent.presentationContacts.Window(index),parent.presentationAbort,()=>!parent.disposed&&parent.presentationReady&&!parent.suppressed&&parent.RoleGlassTouchReady&&nativeVisual!=null&&parent.presentationLive!(),PresentationHit,parent.SharedInputBlocked);
#endif
#if HYBRID_ACCEPTANCE_ONLY
            cls="TouchToys.Gamepad."+Guid.NewGuid().ToString("N");callback=Procedure;var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};Win32.RegisterClass(ref wc);handle=Win32.CreateWindowEx(parent.presentationOnly&&presentationTouch==null?0x080800A8u:0x08080088u,cls,parent.presentationOnly?(option.IsLayoutSelector?"TouchToys Native TEST - Gamepad selector":"TouchToys Native TEST - Gamepad overlay"):option.Name,0x80000000,position.X,position.Y,Pixels,PixelHeight,0,0,wc.hInstance,0);if(handle==0){fade.Dispose();iconImage?.Dispose();UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Gamepad control creation failed.");}try{Win32.SuppressFeedback(handle);if(!parent.presentationOnly)TouchMessages.Register(handle);Draw();if(!parent.suppressed)Win32.ShowWindow(handle,4);if(!parent.presentationOnly)OverlayOrder.Register(handle,-10);fade.Active(false);}catch{Dispose();throw;}
#else
            cls="TouchToys.Gamepad."+Guid.NewGuid().ToString("N");callback=Procedure;var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hCursor=Win32.ArrowCursor,lpszClassName=cls};Win32.RegisterClass(ref wc);handle=Win32.CreateWindowEx(0x08080088u,cls,option.Name,0x80000000,position.X,position.Y,Pixels,PixelHeight,0,0,wc.hInstance,0);if(handle==0){fade.Dispose();iconImage?.Dispose();UnregisterClass(cls,wc.hInstance);throw new InvalidOperationException("Gamepad control creation failed.");}try{Win32.SuppressFeedback(handle);TouchMessages.Register(handle);Draw();if(!parent.suppressed)Win32.ShowWindow(handle,4);OverlayOrder.Register(handle,-10);fade.Active(false);}catch{Dispose();throw;}
#endif
        }
        private void Constrain(){var area=Win32.Monitor(position).rcWork;option.WorkLeft=area.Left;option.WorkTop=area.Top;option.WorkWidth=area.Width;option.WorkHeight=area.Height;position=new(Math.Clamp(position.X,area.Left,Math.Max(area.Left,area.Right-Pixels)),Math.Clamp(position.Y,area.Top,Math.Max(area.Top,area.Bottom-PixelHeight)));}
        private void Snap()
        {
            if(option.IsLayoutSelector)return;
            var work=Win32.Monitor(position).rcWork;
            var others=parent.controls.Where(c=>c!=this&&!c.option.IsLayoutSelector).Select(c=>new ControlLayoutGeometry.Rect(c.position.X,c.position.Y,c.Pixels,c.PixelHeight));
            var result=ControlLayoutGeometry.Snap(new(position.X,position.Y,Pixels,PixelHeight),new(work.Left,work.Top,work.Width,work.Height),others,8*Scale);
            position=new((int)Math.Round(result.X),(int)Math.Round(result.Y));
        }
        private Control? slideTarget;
        private bool disposed,centerCandidate,pendingCenter;private long centerAt;private OverlayTimer? centerTimer;
#if !HYBRID_ACCEPTANCE_ONLY
        private VisualFrameGate<GamepadRasterKey> frame;
#endif
        private bool CanCenterAct()=>!disposed&&!parent.disposed&&!parent.suppressed&&!parent.Editing&&!DesktopVisibility.Locked&&(parent.recording||InputDesktopState.CanInteract());
        private void CenterClick(){if(!CanCenterAct())return;if(option.CenterDoubleTap.Enabled&&option.CenterDoubleTap.Kind!=ActionKind.None){if(pendingCenter&&Environment.TickCount64-centerAt<=400){pendingCenter=false;centerTimer?.Stop();parent.Trigger?.Invoke(option.CenterDoubleTap,new(position.X+Pixels/2,position.Y+PixelHeight/2));return;}pendingCenter=true;centerAt=Environment.TickCount64;centerTimer??=MakeCenterTimer();centerTimer.Stop();centerTimer.Start();}else if(option.CenterTap.Enabled&&option.CenterTap.Kind!=ActionKind.None)parent.Trigger?.Invoke(option.CenterTap,new(position.X+Pixels/2,position.Y+PixelHeight/2));}
        private OverlayTimer MakeCenterTimer(){var timer=new OverlayTimer(Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread());timer.IsRepeating=false;timer.Interval=TimeSpan.FromMilliseconds(400);timer.Tick+=(_,_)=>{if(!pendingCenter)return;pendingCenter=false;if(!CanCenterAct())return;if(option.CenterTap.Enabled&&option.CenterTap.Kind!=ActionKind.None)parent.Trigger?.Invoke(option.CenterTap,new(position.X+Pixels/2,position.Y+PixelHeight/2));};return timer;}
        private void Change(int next)
        {
            if(direction==next)return;direction=next;if(next<0){parent.keys.Set(this,Array.Empty<int>());return;}
            var action=option.Directional?option.Directions[next]:option.Action;if(!action.Enabled){parent.keys.Set(this,Array.Empty<int>());return;}
            if(action.Kind==ActionKind.Keys){parent.keys.Set(this,action.Keys);}
            else{parent.keys.Set(this,Array.Empty<int>());if(action.Kind!=ActionKind.None&&!disposed&&!parent.disposed&&!parent.suppressed&&!DesktopVisibility.Locked&&(parent.recording||InputDesktopState.CanInteract()))parent.Trigger?.Invoke(action,new(position.X+Pixels/2,position.Y+Pixels/2));}
        }
        internal void Point(uint msg,uint id,Win32.POINT point,bool cancel=false)
        {
#if HYBRID_ACCEPTANCE_ONLY
            if(disposed||parent.disposed||parent.presentationOnly)return;
#else
            if(disposed||parent.disposed)return;
#endif
            if(cancel||parent.suppressed||DesktopVisibility.Locked||(msg==0x246&&!parent.recording&&!InputDesktopState.CanInteract())){Cancel();return;}if(msg==0x246)fade.Active(true);else if(msg==0x247)fade.Active(false);
            if(id!=0&&twoFinger.Feed(msg,id,point.X,point.Y,()=>{centerTimer?.Stop();pendingCenter=false;centerCandidate=false;twoFingerPosition=position;Release();},(x,y)=>{twoFingerPosition=new(twoFingerPosition.X+x,twoFingerPosition.Y+y);position=twoFingerPosition;Snap();Constrain();option.X=position.X;option.Y=position.Y;Draw();},()=>parent.store.Save()))return;
            if(pressed&&pointer==id&&!parent.Editing&&!option.Directional&&!option.IsLayoutSelector&&parent.store.Value.Gamepad.SlideInput&&msg is 0x245 or 0x247){
                var target=msg==0x247?null:parent.controls.LastOrDefault(c=>!c.option.Directional&&!c.option.IsLayoutSelector&&(!c.pressed||c==this||c==slideTarget)&&point.X>=c.position.X&&point.X<c.position.X+c.Pixels&&point.Y>=c.position.Y&&point.Y<c.position.Y+c.PixelHeight);
                if(!ReferenceEquals(slideTarget,target)){
                    if(slideTarget!=null&&slideTarget!=this)slideTarget.Release();
                    Change(-1);slideTarget=target;
                    if(target!=null){target.pressed=true;target.fade.Active(true);target.Change(0);target.Draw();}
                }
                if(msg==0x247){Release();slideTarget=null;}else Draw();return;
            }
            if(msg==0x246){if(pressed)return;pressed=true;pointer=id;start=point;centerCandidate=option.Joystick&&Math.Pow((point.X-position.X)/Scale-option.Size/2,2)+Math.Pow((point.Y-position.Y)/Scale-option.Size/2,2)<=Math.Pow(option.Size*.18,2);initial=position;resizing=parent.Editing&&point.X-position.X>Pixels-Grip*Scale&&point.Y-position.Y>PixelHeight-Grip*Scale;initialWidth=Width;initialHeight=Height;if(!parent.Editing&&!option.Directional&&!option.IsLayoutSelector){slideTarget=this;Change(0);}}
            if(!pressed||pointer!=id)return;if(Math.Abs(point.X-start.X)+Math.Abs(point.Y-start.Y)>8*Scale)centerCandidate=false;
            if(parent.Editing){if(resizing){if(option.Directional)option.Size=Math.Clamp(initialWidth+Math.Max(point.X-start.X,point.Y-start.Y)/Scale,48,400);else{option.Width=Math.Clamp(initialWidth+(option.Style is "Circle" or "Square"?Math.Max(point.X-start.X,point.Y-start.Y):point.X-start.X)/Scale,20,600);option.Height=Math.Clamp(initialHeight+(point.Y-start.Y)/Scale,20,400);}Constrain();option.X=position.X;option.Y=position.Y;}else{position=new(initial.X+point.X-start.X,initial.Y+point.Y-start.Y);Snap();Constrain();option.X=position.X;option.Y=position.Y;}}
            else if(option.DPad){Change(ControlLayoutGeometry.DPadDirection((point.X-position.X)/Scale,(point.Y-position.Y)/Scale,option.Size));}
            else if(option.Joystick){double radius=option.Size/2;dx=(point.X-position.X)/Scale-radius;dy=(point.Y-position.Y)/Scale-radius;Change(GamepadGeometry.Direction(dx,dy,radius));double distance=Math.Sqrt(dx*dx+dy*dy),limit=radius*.56;if(distance>limit){dx*=limit/distance;dy*=limit/distance;}}
            if(msg==0x247){bool tap=Math.Abs(point.X-start.X)+Math.Abs(point.Y-start.Y)<8*Scale;Release();if(tap&&!disposed&&!parent.disposed&&!parent.suppressed&&!DesktopVisibility.Locked){if(parent.Editing&&!option.IsLayoutSelector)parent.Selected?.Invoke(option);else if(!parent.Editing&&option.IsLayoutSelector)parent.NextLayout();else if(!parent.Editing&&centerCandidate)CenterClick();}}else Draw();
        }
        public void Cancel(){centerTimer?.Stop();pendingCenter=false;twoFinger.Reset();Release();}
        public void Release(){var previous=slideTarget;slideTarget=null;if(previous!=null&&previous!=this)previous.Release();parent.keys.Set(this,Array.Empty<int>());pressed=mouse=false;Win32.ReleaseOwnedCapture(handle);direction=-1;dx=dy=0;if(!disposed&&!parent.disposed){fade.Active(false);Draw();}}
#if HYBRID_ACCEPTANCE_ONLY
        private bool PresentationHit(Win32.POINT p){
            double x=p.X-position.X,y=p.Y-position.Y;
            if(x<0||y<0||x>=Pixels||y>=PixelHeight)return false;
            if(option.Joystick||option.Style=="Circle")return Math.Pow(x-Pixels/2.0,2)+Math.Pow(y-PixelHeight/2.0,2)<=Math.Pow(Pixels/2.0,2);
            if(option.DPad)return (x>=Pixels/3.0&&x<Pixels*2/3.0)||(y>=PixelHeight/3.0&&y<PixelHeight*2/3.0);
            return true;
        }
        internal void ApplyNative(NativeSettingsClient.GamepadControlVisual visual){
            if(nativeVisual==visual)return;
            nativeVisual=visual;position=new(visual.X,visual.Y);
            bool changed=pressed!=visual.Pressed;pressed=visual.Pressed;direction=visual.Direction;dx=visual.Dx;dy=visual.Dy;
            if(changed)fade.Active(pressed);
            Draw();
        }
#endif
        private nint Procedure(nint h,uint msg,nuint w,nint l)
        {
            if(disposed||parent.disposed)return Win32.DefWindowProc(h,msg,w,l);
#if !HYBRID_ACCEPTANCE_ONLY
            if(msg is 0x47 or 0x18 or 0x7e or 0x2e0 or 0x1a or 0x1d or 0x31a or 0x31e)frame.Invalidate();
#endif
#if HYBRID_ACCEPTANCE_ONLY
            if(presentationTouch!=null)return presentationTouch.Procedure(h,msg,w,l);
            if(parent.presentationOnly){if(msg==0x84)return -1;if(msg is 0x21 or 0x24b)return 3;if(msg==0x10)return 0;return Win32.DefWindowProc(h,msg,w,l);}
#endif
            try{
                if(msg is 0x21 or 0x24b)return 3;
                if(msg==0x240){TouchMessages.Read(w,l,(id,flags,p)=>Point((flags&2)!=0?0x246u:(flags&4)!=0?0x247u:0x245u,id,p));return 0;}
                if(msg is 0x245 or 0x246 or 0x247){if(Win32.GetPointerInfo((uint)w&0xffff,out var info)){if(info.pointerType is 2 or 3)Point(msg,info.pointerId,info.ptPixelLocation,(info.pointerFlags&0x8000)!=0);else if(info.pointerType==4&&parent.Editing){if(msg==0x246){mouse=Win32.TryCapture(h);}if(mouse)Point(msg,0,info.ptPixelLocation,(info.pointerFlags&0x8000)!=0);if(msg==0x247)Win32.ReleaseOwnedCapture(h);}}return 0;}
                if(msg is 0x201 or 0x200 or 0x202){if(((ulong)Win32.GetMessageExtraInfo()&0xffffff00)==0xff515700)return 0;Win32.GetCursorPos(out var p);if(msg==0x201){mouse=Win32.TryCapture(h);if(mouse)Point(0x246,0,p);}else if(mouse){Point(msg==0x202?0x247u:0x245u,0,p);if(msg==0x202)Win32.ReleaseOwnedCapture(h);}return 0;}
                if(msg==0x24c||(msg==0x215&&mouse))Cancel();
            }catch(Exception error){parent.keys.Clear();Diagnostics.Error(error,"Gamepad.Input");App.CurrentApp.Report("虚拟按键已释放："+error.Message);}
            return Win32.DefWindowProc(h,msg,w,l);
        }
#if HYBRID_ACCEPTANCE_ONLY
        private bool glassConverted;
        private GamepadGlassForegroundKey? glassForegroundKey;
        private byte[]? glassForeground;
        internal void ReleaseGlassForeground(){glassForegroundKey=null;glassForeground=null;}
        private int glassWidth,glassHeight;
        private double glassScale;
        private nint glassMonitor;
        [DllImport("user32",EntryPoint="GetWindowLongPtrW",SetLastError=true)]private static extern nint ReadStyle(nint hwnd,int index);
        [DllImport("user32",EntryPoint="SetWindowLongPtrW",SetLastError=true)]private static extern nint WriteStyle(nint hwnd,int index,nint style);
        [DllImport("user32")]private static extern int SetWindowRgn(nint hwnd,nint region,bool redraw);
        internal bool GlassGeometry(out GamepadGlassGeometry geometry,out nint monitor){
            int w=Pixels,h=PixelHeight;
            monitor=Win32.MonitorFromPoint(new(position.X+w/2,position.Y+h/2),2);
            var bounds=Win32.Monitor(position).rcMonitor;
            var kind=option.DPad?GamepadGlassGeometry.BodyKind.DPad:option.Joystick||option.Style=="Circle"?GamepadGlassGeometry.BodyKind.Ellipse:GamepadGlassGeometry.BodyKind.Rounded;
            return GamepadGlassGeometry.TryCreate(Width,Height,Scale,w,h,option.CornerRadius,fade.Value,kind,out geometry)&&
                monitor!=0&&position.X>=bounds.Left&&position.Y>=bounds.Top&&(long)position.X+w<=bounds.Right&&(long)position.Y+h<=bounds.Bottom&&
                (!glassConverted||monitor==glassMonitor);
        }
        private bool SetGlassRegion(){
            using var path=BodyPath(option,(float)Width,(float)Height);
            using var transform=new Matrix();transform.Scale((float)Scale,(float)Scale);path.Transform(transform);
            using var region=new System.Drawing.Region(path);
            using var scratch=new Bitmap(1,1);using var g=Graphics.FromImage(scratch);
            var hrgn=region.GetHrgn(g);
            if(hrgn==0)return false;
            if(SetWindowRgn(handle,hrgn,true)!=0)return true;
            Win32.DeleteObject(hrgn);return false;
        }
        private nint? sharedOriginalStyle;
        private bool sharedPrepared;
        internal bool PrepareSharedWindow(){
            if(!GlassGeometry(out _,out var monitor)||Win32.IsWindowVisible(handle))return false;
            var style=ReadStyle(handle,-20);if((style&0x80000)==0)throw new InvalidOperationException("Gamepad layered style missing.");
            sharedOriginalStyle=style;
            Marshal.SetLastPInvokeError(0);var before=WriteStyle(handle,-20,style&~(nint)0x80000);
            if((before==0&&Marshal.GetLastPInvokeError()!=0)||ReadStyle(handle,-20)!=(style&~(nint)0x80000)||
                !Win32.SetWindowPos(handle,-1,position.X,position.Y,Pixels,PixelHeight,0x30)||!SetGlassRegion())
                throw new InvalidOperationException("Gamepad shared hidden conversion failed.");
            int prepared=OriginalGlassBridge.PrepareGamepadSharedWindow(handle);
            if(prepared<0)throw new InvalidOperationException("Gamepad shared exclusion uncertain.");
            sharedPrepared=prepared==1;
            if(!sharedPrepared)return false;
            glassConverted=true;glassWidth=Pixels;glassHeight=PixelHeight;glassScale=Scale;glassMonitor=monitor;
            return true;
        }
        internal bool RestoreSharedWindow(bool restoreLayered=true){
            if(sharedPrepared){if(!OriginalGlassBridge.UnprepareGamepadSharedWindow(handle))return false;sharedPrepared=false;}
            if(sharedOriginalStyle is nint style&&restoreLayered){
                if(SetWindowRgn(handle,0,true)==0)return false;
                Marshal.SetLastPInvokeError(0);var before=WriteStyle(handle,-20,style);
                if((before==0&&Marshal.GetLastPInvokeError()!=0)||ReadStyle(handle,-20)!=style||!Win32.SetWindowPos(handle,0,0,0,0,0,0x37))return false;
            }
            sharedOriginalStyle=null;glassConverted=false;return true;
        }
        private void PresentGlass(byte[] bytes,int w,int h){
            try{
                if(!GlassGeometry(out var shape,out var monitor)){parent.GlassFailure();return;}
                bool changed=!glassConverted||glassWidth!=w||glassHeight!=h||glassScale!=Scale;
                if(!glassConverted){
                    if(Win32.IsWindowVisible(handle)){parent.GlassFailure();return;}
                    var style=ReadStyle(handle,-20);if((style&0x80000)==0){parent.GlassFailure();return;}
                    Marshal.SetLastPInvokeError(0);var before=WriteStyle(handle,-20,style&~(nint)0x80000);
                    if((before==0&&Marshal.GetLastPInvokeError()!=0)||ReadStyle(handle,-20)!=(style&~(nint)0x80000)||!Win32.SetWindowPos(handle,0,0,0,0,0,0x37)){
                        parent.GlassFailure();return;
                    }
                }
                if(!Win32.SetWindowPos(handle,-1,position.X,position.Y,w,h,0x10)||(changed&&!SetGlassRegion())){parent.GlassFailure();return;}
                if(parent.glass==null||!parent.glass.GamepadNode(handle,shape,w,h,bytes,changed)){parent.GlassFailure();return;}
                glassConverted=true;glassWidth=w;glassHeight=h;glassScale=Scale;glassMonitor=monitor;
                if(changed&&parent.presentationReady)parent.glassTimeout?.Start();
            }catch{parent.GlassFailure();}
        }
#endif
        public void Draw(string? capture=null)
        {
            if(disposed||parent.disposed||handle==0)return;
#if HYBRID_ACCEPTANCE_ONLY
            if(parent.presentationOnly&&(parent.glassFailed||parent.glassClosing||parent.sharedStaging))return;
#endif
            double frameScale=Scale;
#if !HYBRID_ACCEPTANCE_ONLY
            double frameWidth=Width,frameHeight=Height;
            int size=(int)Math.Ceiling(frameWidth*frameScale),heightPx=(int)Math.Ceiling(frameHeight*frameScale);
            var style=option.Appearance;
            var raster=new GamepadRasterKey(size,heightPx,frameWidth,frameHeight,frameScale,parent.Editing,pressed,option.Joystick,option.DPad,option.IsLayoutSelector,
                option.DPad?direction:-1,option.Joystick?dx:0,option.Joystick?dy:0,option.CornerRadius,
                option.Style,option.BackgroundColor,option.OutlineColor,option.CenterColor,option.Name,option.Text,option.Icon,
                style?.Label,style?.Icon,style?.IconFont,style?.TextColor,style?.TextOpacity??.9);
            byte opacity=(byte)Math.Round((parent.Editing?Math.Max(.75,option.Opacity):fade.Value)*255);
            var plan=frame.Plan(raster,position.X,position.Y,opacity,capture!=null);
            if(plan==VisualFramePlan.Skip)return;
            frame.Invalidate();
            if(plan==VisualFramePlan.Move&&Win32.SetWindowPos(handle,0,position.X,position.Y,0,0,0x15)){
                frame.Presented(raster,position.X,position.Y,opacity);return;
            }
#else
            int size=Pixels,heightPx=PixelHeight;
#endif
#if HYBRID_ACCEPTANCE_ONLY
            var foregroundKey=new GamepadGlassForegroundKey(size,heightPx,Width,Height,Scale,pressed,direction,dx,dy);
            if(parent.glass!=null&&capture==null&&glassForegroundKey==foregroundKey&&glassForeground!=null){
                PresentGlass(glassForeground,size,heightPx);return;
            }
#endif
            using var bitmap=new Bitmap(size,heightPx,PixelFormat.Format32bppPArgb);
            using(var g=Graphics.FromImage(bitmap)){g.SmoothingMode=SmoothingMode.AntiAlias;g.ScaleTransform((float)frameScale,(float)frameScale);float width=(float)Width,height=(float)Height;
                var background=ColorTranslator.FromHtml(option.BackgroundColor);using var fill=new SolidBrush(Color.FromArgb(pressed&&!parent.Editing?115:65,background));using var outline=BodyPath(option,width,height);if(parent.Editing){using var editFill=new SolidBrush(Color.FromArgb(4,background));g.FillRectangle(editFill,0,0,width,height);}
#if HYBRID_ACCEPTANCE_ONLY
                if(parent.glass==null||pressed&&!option.DPad)g.FillPath(fill,outline);
#else
                g.FillPath(fill,outline);
#endif
                using var line=new Pen(Color.FromArgb(parent.Editing?230:160,ColorTranslator.FromHtml(option.OutlineColor)),parent.Editing?2:1.2f);if(parent.Editing)line.DashStyle=DashStyle.Dash;// A pressed D-pad keeps the highlighted direction fill but drops the outer stroke; the user asked for no border around the trigger highlight.
                if(!option.DPad||!pressed||parent.Editing)g.DrawPath(line,outline);if(parent.Editing){using var gripFill=new SolidBrush(Color.FromArgb(90,90,100,110));float grip=(float)Grip;g.FillRectangle(gripFill,width-grip,height-grip,grip-2,grip-2);g.DrawLine(line,width-grip*.7f,height-4,width-4,height-grip*.7f);g.DrawLine(line,width-grip*.4f,height-4,width-4,height-grip*.4f);}
                if(option.Joystick){float r=width*.18f,cx=width/2+(float)dx,cy=width/2+(float)dy;using var thumb=new SolidBrush(Color.FromArgb(100,ColorTranslator.FromHtml(option.CenterColor)));g.FillEllipse(thumb,cx-r,cy-r,r*2,r*2);g.DrawEllipse(line,cx-r,cy-r,r*2,r*2);}
                if(option.DPad){var clip=g.Save();g.SetClip(outline);using var ink=new SolidBrush(ColorTranslator.FromHtml(option.OutlineColor));int[] cols={1,2,1,0},rows={0,1,2,1};for(int i=0;i<4;i++){var cell=new RectangleF(cols[i]*width/3,rows[i]*height/3,width/3,height/3);if(direction==i*2&&!parent.Editing){var outer=i switch{0=>new PointF(width/2,0),1=>new PointF(width,height/2),2=>new PointF(width/2,height),_=>new PointF(0,height/2)};var inner=i switch{0=>new PointF(width/2,height/3),1=>new PointF(width*2/3,height/2),2=>new PointF(width/2,height*2/3),_=>new PointF(width/3,height/2)};using var active=new LinearGradientBrush(outer,inner,Color.FromArgb(180,ColorTranslator.FromHtml(option.CenterColor)),Color.FromArgb(0,ColorTranslator.FromHtml(option.CenterColor)));g.FillRectangle(active,cell);}var state=g.Save();g.TranslateTransform(width/2,height/2);g.RotateTransform(i*90);using var triangle=new GraphicsPath();float depth=Math.Max(7,height*.08f),tip=-height/3-depth*2/3,half=Math.Max(5,width*.055f);RoundedPolygon(triangle,new[]{new PointF(0,tip),new PointF(half,tip+depth),new PointF(-half,tip+depth)},Math.Max(1.4f,width*.012f));g.FillPath(ink,triangle);g.Restore(state);}g.Restore(clip);}
                else {var appearance=option.Appearance;using var ink=new SolidBrush(Color.FromArgb((int)((appearance?.TextOpacity??.9)*255),ColorTranslator.FromHtml(appearance?.TextColor??"#FFFFFF")));using var format=new StringFormat{Alignment=StringAlignment.Center,LineAlignment=StringAlignment.Center,Trimming=StringTrimming.EllipsisCharacter,FormatFlags=StringFormatFlags.NoWrap};string name=caption;string glyph=appearance?.Icon??option.Icon;if(iconImage!=null)g.DrawImage(iconImage,width/2-12,height/2-20,24,24);else if(glyph.Length>0){using var iconFont=new Font(SystemIconFont.Resolve(appearance?.IconFont),Math.Clamp(height*.3f,16,28),GraphicsUnit.Pixel);g.DrawString(glyph,iconFont,ink,new RectangleF(6,name.Length>0?-height*.17f:0,width-12,height),format);}GamepadButtonCaption.Draw(g,name,ink,width,height,glyph.Length>0||iconImage!=null,format);}}
            if(capture!=null)bitmap.Save(capture,ImageFormat.Png);
#if HYBRID_ACCEPTANCE_ONLY
            if(parent.glass!=null){
                try{
                    int bytes=checked(size*heightPx*4);
                    if(glassForeground==null||glassForeground.Length!=bytes)glassForeground=new byte[bytes];
                    var data=bitmap.LockBits(new Rectangle(0,0,size,heightPx),ImageLockMode.ReadOnly,PixelFormat.Format32bppPArgb);
                    try{for(int y=0;y<heightPx;y++)Marshal.Copy(data.Scan0+y*data.Stride,glassForeground,y*size*4,size*4);}finally{bitmap.UnlockBits(data);}
                    glassForegroundKey=foregroundKey;
                    PresentGlass(glassForeground,size,heightPx);
                }catch{parent.GlassFailure();}
                return;
            }
#endif
#if HYBRID_ACCEPTANCE_ONLY
            if(!LayeredFrame.Present(handle,bitmap,position,(byte)Math.Round((parent.Editing?Math.Max(.75,option.Opacity):fade.Value)*255))&&parent.presentationOnly){Win32.ShowWindow(handle,0);parent.presentationAbort?.Invoke();throw new InvalidOperationException("Gamepad layered draw failed.");}
#else
            if(LayeredFrame.Present(handle,bitmap,position,opacity))frame.Presented(raster,position.X,position.Y,opacity);
#endif
        }
        public void Dispose(){if(disposed)return;disposed=true;centerTimer?.Dispose();
#if HYBRID_ACCEPTANCE_ONLY
            ReleaseGlassForeground();
#endif
#if HYBRID_ACCEPTANCE_ONLY
            presentationTouch?.Reset();Cancel();fade.Dispose();iconImage?.Dispose();if(!parent.presentationOnly)OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#else
            Cancel();fade.Dispose();iconImage?.Dispose();OverlayOrder.Remove(handle);Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));}
#endif
    }
}
