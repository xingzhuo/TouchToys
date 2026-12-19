using System;
using System.Linq;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Core;
using TouchAssistant.Native;
using TouchAssistant.Services;
using TouchAssistant.Models;
namespace TouchAssistant.UI;

internal sealed class StageSwitcherWindow : Window
{
    internal void CheckWallpaper()=>wallpaper?.Check();
    private readonly Grid root = new() { Padding = new Thickness(24), Background=Ui.Brush(0,0,0,0) };
    private Border? accentOutline;
    private readonly Grid cards = new() { ColumnSpacing=26, RowSpacing=30, VerticalAlignment=VerticalAlignment.Center };
    private readonly List<Border> ordered = new();
    private readonly HashSet<Border> previewFallbacks=new();
    private readonly Dictionary<Border,(RunningWindow Item,Image Image,StackPanel Placeholder,Border Caption)> previewTargets=new();
    private readonly OverlayTimer previewTimer;
    // A single short-lived off-screen capture host only produces bitmap snapshots for XAML Images.
    // It is never attached to a task card, never follows card geometry and never moves with scrolling.
    private DwmThumbnail? captureHost;
    private readonly Dictionary<Border,WindowPreviewIdentity> previewIdentities=new();
    private readonly HashSet<nint> previewSources=new();
    private readonly HashSet<nint> retiredSources=new();
    private readonly Dictionary<Border,(Image Icon,Image Fallback)> pendingIcons=new();
    private readonly Dictionary<Border,List<(WindowPreviewIdentity Identity,Image Image)>> pendingStacks=new();
    private IDisposable? sourceChanges;
    private int previewGeneration;
    private bool captureBusy,previewRequested,previewClosing;
    private Task? panelWarm;
    private bool CanSyncPreviews=>open&&!closed&&!previewClosing&&!readOnlyAcceptance&&!WindowPreview.HostExitStarted;
    private bool StaticPreviewMayRun=>motion.Progress>=.999&&!scrollDragging&&!momentum.Running&&!bounce.IsRunning&&dragged==null;

    // Cards are ordinary XAML visuals. A short one-shot debounce lets scrolling,
    // reveal motion and pointer manipulation settle before a snapshot is captured.
    private void SchedulePreviews()
    {
        if(!CanSyncPreviews)return;
        if(!StaticPreviewMayRun||captureBusy){previewRequested=true;return;}
        if(!previewTimer.IsRunning)previewTimer.Start();
    }
    private void SyncMotionPreviews()=>SchedulePreviews();
    private bool SourceEventMatches(nint handle,uint evt)
    {
        if(!previewSources.Contains(handle))return false;
        if(evt==0x8001)retiredSources.Add(handle);
        return true;
    }
    private void SourceChanged()=>SchedulePreviews();
    private void ApplyPreparedPreview(nint handle)
    {
        if(!CanSyncPreviews||!open||retiredSources.Contains(handle))return;
        foreach(var entry in previewTargets){
            if(entry.Value.Item.Handle!=handle)continue;
            if(!previewIdentities.TryGetValue(entry.Key,out var identity)||identity.Handle!=handle||!identity.Available)return;
            var image=WindowPreview.Cached(handle);if(image==null)return;
            entry.Value.Image.Margin=new Thickness(0,0,0,entry.Value.Caption.ActualHeight);
            entry.Value.Image.Source=image;entry.Value.Placeholder.Visibility=Visibility.Collapsed;return;
        }
    }
    private void PreviewPrepared(nint handle){int stamp=previewGeneration;DispatcherQueue.TryEnqueue(()=>{if(stamp==previewGeneration)ApplyPreparedPreview(handle);});}
    private bool IsCardVisible(Border card)
    {
        if(card.ActualWidth<=0||card.ActualHeight<=0||scroll.ActualWidth<=0||scroll.ActualHeight<=0)return false;
        var point=card.TransformToVisual(scroll).TransformPoint(new Windows.Foundation.Point(0,0));
        return point.X+card.ActualWidth>0&&point.Y+card.ActualHeight>0&&
            point.X<scroll.ActualWidth&&point.Y<scroll.ActualHeight;
    }
    private void DesktopChanged()
    {
        if(!open||!DesktopVisibility.Locked)return;
        DesktopVisibility.ForgetWindow(Ui.Handle(this));FinishHide();
    }    private readonly ScrollViewer scroll;
    private readonly TextBlock hint=Ui.Text("点击切换 · 上滑卡片关闭 · 空白处下滑收起",13);
    private readonly OverviewWallpaper? wallpaper;
    private readonly bool overview;
    private readonly SettingsStore? store;
    private OutsideInteractionMonitor? outside;
    private CancellationTokenSource? loading;
    private readonly RevealMotion motion;
    private readonly OverlayTimer bounce;
    private readonly TranslateTransform elasticity=new();
    private readonly ScrollMomentum momentum=new();private readonly OverlayTimer inertia;private bool scrollDragging,scrollHorizontal;
    private int x,y,width,height,travel;
    private double dpi,dragStart,scrollStart;
    private int axis;
    private EdgeKind revealEdge=EdgeKind.Left;private bool slidePresentation,gentleGestureMotion;
    private Border? dragged;
    private long lastDrag;
    private Border? gamepadSelectedCard;
    private int gamepadSelectedIndex=-1;
    private bool open,closed;
    private readonly Windows.UI.ViewManagement.UISettings themeSettings=new();
    public bool IsOpen=>open;
    internal bool CanReleaseResources=>!open&&!captureBusy&&captureHost==null;
    internal EdgeKind EntryEdge=>revealEdge;
    internal double RevealProgress=>motion.Progress;
    internal double HorizontalOffset=>scroll.HorizontalOffset;
    internal void CheckPreviewOpacity(){if(root.Opacity!=1||ordered.Exists(c=>c.Opacity!=1))throw new InvalidOperationException("任务卡片发生透明度变化。");}
    internal int LivePreviewCount=>System.Linq.Enumerable.Count(previewTargets.Values,p=>p.Image.Source!=null);
    internal void CheckPreviewGeometry()
    {
        foreach(var pair in previewTargets){
            DependencyObject? node=pair.Value.Image;while(node!=null&&!ReferenceEquals(node,pair.Key))node=VisualTreeHelper.GetParent(node);
            if(node==null||Microsoft.UI.Xaml.Hosting.ElementCompositionPreview.GetElementVisual(pair.Key).Clip==null)
                throw new InvalidOperationException("XAML 缩略图未包含在圆角卡片内。");
        }
    }
    internal async Task CheckInertiaAsync()
    {
        EnsureScrollTestCards();await Task.Delay(100);scroll.ChangeView(0,0,null,true);
        scrollStart=0;scrollDragging=false;axis=0;dragged=null;dragStart=1;
        momentum.Reset(0,Environment.TickCount64);
        for(int i=1;i<=5;i++){await Task.Delay(20);Drag(overview?-i*25:0,overview?0:-i*25);}
        double before=overview?scroll.HorizontalOffset:scroll.VerticalOffset;
        EndDrag(overview?-125:0,overview?0:-125,false);await Task.Delay(100);
        double after=overview?scroll.HorizontalOffset:scroll.VerticalOffset;
        if(after<=before+1)throw new InvalidOperationException("松手后任务列表没有惯性滑动。");
        momentum.Stop();inertia.Stop();double stopped=after;await Task.Delay(60);
        if(Math.Abs((overview?scroll.HorizontalOffset:scroll.VerticalOffset)-stopped)>1)throw new InvalidOperationException("中止惯性后仍在滑动。");
        Hide();await Task.Delay(300);if(inertia.IsRunning)throw new InvalidOperationException("关闭后惯性计时器仍运行。");
    }
    internal async Task CheckPreviewScrollAsync()
    {
        EnsureScrollTestCards();await Task.Delay(80);scroll.ChangeView(0,0,null,true);root.UpdateLayout();
        bool horizontal=overview||revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom;
        Border card=ordered[0];
        foreach(var candidate in ordered)if(previewTargets.ContainsKey(candidate)){card=candidate;break;}
        var beforePoint=card.TransformToVisual(scroll).TransformPoint(new Windows.Foundation.Point(0,0));
        double before=horizontal?scroll.HorizontalOffset:scroll.VerticalOffset;
        double maximum=horizontal?scroll.ScrollableWidth:scroll.ScrollableHeight;
        double target=Math.Min(220,maximum);
        if(target<=1)throw new InvalidOperationException("任务列表没有足够的滚动范围。");
        int viewEvents=0;
        void Observe(object? sender,ScrollViewerViewChangedEventArgs args)=>viewEvents++;
        scroll.ViewChanged+=Observe;
        try{
            if(horizontal)scroll.ChangeView(target,null,null,true);else scroll.ChangeView(null,target,null,true);
            await Task.Delay(70);
            var afterPoint=card.TransformToVisual(scroll).TransformPoint(new Windows.Foundation.Point(0,0));
            double after=horizontal?scroll.HorizontalOffset:scroll.VerticalOffset;
            double movement=horizontal?afterPoint.X-beforePoint.X:afterPoint.Y-beforePoint.Y;
            if(viewEvents==0||after<=before+1)throw new InvalidOperationException("滚动测试未触发有效的 ScrollViewer 位移。");
            if(Math.Abs(movement+(after-before))>3)throw new InvalidOperationException("XAML 任务卡片没有与 ScrollViewer 同步移动。");
            CheckPreviewGeometry();CheckPreviewOpacity();
            if(captureHost is {} host&&host.Bounds.Left>-10000)throw new InvalidOperationException("静态取图宿主意外进入可见区域。");
            scroll.ChangeView(0,0,null,true);await WaitForPreviews();CheckPreviewGeometry();
            Diagnostics.Event("Stage.PreviewScroll",$"ViewChanged={viewEvents}; XamlCardDelta={movement:0.0}; DirectDwm=0");
        }finally{scroll.ViewChanged-=Observe;}
    }
    internal async Task WaitForPreviews(){for(int i=0;i<100&&(captureBusy||previewTimer.IsRunning);i++)await Task.Delay(50);if(captureBusy||captureHost!=null)throw new InvalidOperationException("预览缓存未在限定时间内结束。");}
    internal void CheckNoCardInstructions()
    {
        foreach(var value in previewTargets.Values){foreach(var child in value.Placeholder.Children)if(child is TextBlock)throw new InvalidOperationException("卡片仍包含操作说明。");}
        if(captureHost is {} host&&host.Bounds.Left>-10000)throw new InvalidOperationException("取图宿主进入了可见屏幕。");
    }
    internal string PreviewGeometry()=>System.Text.Json.JsonSerializer.Serialize(new{Dpi=dpi,XamlDpi=root.XamlRoot?.RasterizationScale,Cached=LivePreviewCount,Direct=0,TemporaryHost=captureHost!=null});
    internal void EnsureScrollTestCards()
    {
        // Isolated test fixtures guarantee overflow regardless of desktop contents.
        for(int i=ordered.Count;i<24;i++)ordered.Add(new Border{Width=240,Height=160,CornerRadius=new CornerRadius(14),Background=Ui.Brush(80,87,102),Child=Ui.Text("滚动验证卡片",16),Tag=new RunningWindow(0,"滚动验证卡片",""),RenderTransform=new TranslateTransform()});
        Reflow();root.UpdateLayout();
    }
    internal Win32.POINT CardPoint(){var card=ordered.Count>2?ordered[2]:ordered[0];var point=card.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point(card.ActualWidth/2,card.ActualHeight/2));return new(x+(int)(point.X*dpi),y+(int)(point.Y*dpi));}
    public event Action? Dismissed;
    public event Action? Shown;
    public bool IsOverview=>overview;
    internal bool IgnoreExternalDismissal {get;set;}
    [System.Runtime.InteropServices.DllImport("dwmapi")]private static extern int DwmSetWindowAttribute(nint h,uint attribute,ref uint value,uint size);
    private readonly bool readOnlyAcceptance;
    public StageSwitcherWindow(bool overview=false,SettingsStore? settings=null,bool readOnlyAcceptance=false)
    {
        this.overview=overview;this.readOnlyAcceptance=readOnlyAcceptance;store=settings;if(store!=null)store.Changed+=MaterialThemeChanged;
        Title=TouchAssistant.Services.Localization.T(overview?"TouchToys · 后台任务":"TouchToys · 侧边任务列表");
        var viewport=new Grid();if(overview){wallpaper=new OverviewWallpaper();viewport.Children.Add(wallpaper);}viewport.Children.Add(root);Content=viewport;if(!overview){accentOutline=new Border{IsHitTestVisible=false,BorderThickness=new Thickness(1),CornerRadius=new CornerRadius(8),HorizontalAlignment=HorizontalAlignment.Stretch,VerticalAlignment=VerticalAlignment.Stretch};viewport.Children.Add(accentOutline);}SystemBackdrop=new PanelBackdrop(store,"Stage"){PreserveAcrylicOpacity=overview,WallpaperOnly=overview};Ui.ConfigureOverlay(this,clipFrame:!overview);if(overview){uint square=1;DwmSetWindowAttribute(Ui.Handle(this),33,ref square,4);}
        scroll=new ScrollViewer {Content=cards,VerticalScrollBarVisibility=ScrollBarVisibility.Hidden,HorizontalScrollBarVisibility=ScrollBarVisibility.Hidden,HorizontalScrollMode=ScrollMode.Disabled,VerticalScrollMode=ScrollMode.Disabled,ManipulationMode=ManipulationModes.None,RenderTransform=new TranslateTransform()};
        root.Children.Add(scroll);cards.RenderTransform=elasticity;scroll.HorizontalContentAlignment=HorizontalAlignment.Stretch;
        scroll.Loaded+=(_,_)=>AllowOverflow(scroll);
        previewTimer=new OverlayTimer(DispatcherQueue);previewTimer.Interval=TimeSpan.FromMilliseconds(120);previewTimer.IsRepeating=false;previewTimer.Tick+=async(_,_)=>await UpdatePreviews();
        scroll.ViewChanged+=(_,args)=>{if(!args.IsIntermediate)SchedulePreviews();};
        cards.SizeChanged+=(_,_)=>SchedulePreviews();
        bounce=new OverlayTimer(DispatcherQueue);bounce.Interval=TimeSpan.FromMilliseconds(16);bounce.Tick+=(_,_)=>{elasticity.X=GestureGeometry.Ease(elasticity.X,0,.24,.15);elasticity.Y=GestureGeometry.Ease(elasticity.Y,0,.24,.15);if(elasticity.X==0&&elasticity.Y==0)bounce.Stop();SyncMotionPreviews();};
        inertia=new OverlayTimer(DispatcherQueue);inertia.Interval=TimeSpan.FromMilliseconds(16);
        inertia.Tick+=(_,_)=>{if(!open||!momentum.Running){inertia.Stop();SyncMotionPreviews();return;}double before=scrollHorizontal?scroll.HorizontalOffset:scroll.VerticalOffset;double maximum=scrollHorizontal?scroll.ScrollableWidth:scroll.ScrollableHeight;double requested=before+momentum.Step(Environment.TickCount64);double next=Math.Clamp(requested,0,maximum);if(scrollHorizontal)scroll.ChangeView(next,null,null,true);else scroll.ChangeView(null,next,null,true);lastDrag=Environment.TickCount64;if(next!=requested){momentum.Stop();inertia.Stop();SyncMotionPreviews();}else SchedulePreviews();};
        root.AddHandler(UIElement.PointerPressedEvent,new Microsoft.UI.Xaml.Input.PointerEventHandler((_,_)=>{momentum.Stop();inertia.Stop();}),true);
        hint.Opacity=.45;hint.HorizontalAlignment=HorizontalAlignment.Center;hint.VerticalAlignment=VerticalAlignment.Bottom;
        motion=new RevealMotion(DispatcherQueue,ApplyProgress,FinishHide,()=>slidePresentation);
        PanelDrag.Track(root,_=>open,source=>{if(outside!=null)outside.Suspended=true;momentum.Reset(0,Environment.TickCount64);inertia.Stop();scrollDragging=false;bounce.Stop();dragged=FindCard(source);axis=0;dragStart=motion.Progress;scrollStart=overview||revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom?scroll.HorizontalOffset:scroll.VerticalOffset;motion.Set(dragStart);},Drag,EndDrag);
        root.Tapped+=(_,e)=>{if(Environment.TickCount64-lastDrag<400)return;var card=FindCard(e.OriginalSource as DependencyObject);if(card?.Tag is RunningWindow item){if(!readOnlyAcceptance){FinishHide();WindowCatalog.ActivateTask(item,!overview);}}else Hide();e.Handled=true;};
        if(readOnlyAcceptance){
            // Isolated layout acceptance has no global input hook, window
            // capture or task action. The original UI still scrolls/animates.
            Activated+=(_,e)=>{if(open&&e.WindowActivationState==WindowActivationState.Deactivated)Hide();};
            root.KeyDown+=(_,e)=>{if(e.Key==Windows.System.VirtualKey.Escape){e.Handled=true;Hide();}};
        }
        themeSettings.ColorValuesChanged+=ThemeChanged;Microsoft.Win32.SystemEvents.UserPreferenceChanged+=PreferenceChanged;
        Closed+=(_,_)=>{closed=true;if(store!=null)store.Changed-=MaterialThemeChanged;themeSettings.ColorValuesChanged-=ThemeChanged;Microsoft.Win32.SystemEvents.UserPreferenceChanged-=PreferenceChanged;FinishHide();previewTimer.Dispose();bounce.Dispose();inertia.Dispose();motion.Dispose();loading?.Dispose();wallpaper?.Dispose();SystemBackdrop=null;Content=null;};
    }
    private static void AllowOverflow(DependencyObject node){if(node is ScrollContentPresenter presenter)presenter.CanContentRenderOutsideBounds=true;for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)AllowOverflow(VisualTreeHelper.GetChild(node,i));}
    private void ScrollWithResistance(double requested,bool horizontal){scrollDragging=true;scrollHorizontal=horizontal;momentum.Sample(requested-scrollStart,Environment.TickCount64);double maximum=horizontal?scroll.ScrollableWidth:scroll.ScrollableHeight,clamped=Math.Clamp(requested,0,maximum);double pull=GestureGeometry.EdgeResistance(clamped-requested);bool elasticityChanged=(horizontal?elasticity.X:elasticity.Y)!=pull;if(horizontal){elasticity.X=pull;scroll.ChangeView(clamped,null,null,true);}else{elasticity.Y=pull;scroll.ChangeView(null,clamped,null,true);}if(elasticityChanged)SyncMotionPreviews();else SchedulePreviews();}
    private Border? FindCard(DependencyObject? node){while(node!=null&&!ReferenceEquals(node,root)){if(node is Border b&&b.Tag is RunningWindow)return b;node=VisualTreeHelper.GetParent(node);}return null;}
    private void Drag(double dx,double dy)
    {
        lastDrag=Environment.TickCount64;if(axis==0)axis=Math.Abs(dx)>Math.Abs(dy)?1:2;
        if(overview){if(axis==1){ScrollWithResistance(scrollStart-dx,true);return;}if(dragged!=null){((TranslateTransform)dragged.RenderTransform).Y=Math.Min(0,dy);dragged.Opacity=Math.Clamp(1+dy/240,.05,1);SyncMotionPreviews();}else if(dragged==null&&dy>0)motion.Set(Math.Clamp(dragStart-dy/240,0,1));}
        else {bool vertical=revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom;if(axis==(vertical?2:1)&&Outward(dx,dy)>0)motion.Set(Math.Clamp(dragStart-Outward(dx,dy)/200,0,1));else if(vertical)ScrollWithResistance(scrollStart-dx,true);else if(axis==2)ScrollWithResistance(scrollStart-dy,false);}
    }
    private async void EndDrag(double dx,double dy,bool cancelled)
    {
        
        if(outside!=null)outside.Suspended=false;
        lastDrag=Environment.TickCount64;
        bounce.Start();var card=dragged;dragged=null;
        if(scrollDragging&&!cancelled&&elasticity.X==0&&elasticity.Y==0){momentum.Release(Environment.TickCount64);if(momentum.Running)inertia.Start();}
        scrollDragging=false;SyncMotionPreviews();
        if(cancelled){if(card!=null){((TranslateTransform)card.RenderTransform).Y=0;card.Opacity=1;}motion.To(1);return;}
        if(!readOnlyAcceptance&&overview&&axis==2&&card==null&&dragStart>=.99&&dy < -72){Hide();SystemControl.SendKeys(new[]{0x5B});return;}
        if(!readOnlyAcceptance&&overview&&axis==2&&card!=null&&dy < -72 &&card.Tag is RunningWindow item)
        {
            if(WindowCatalog.RequestClose(item.Handle)){
                if(store!=null){store.Value.OverviewHintDismissed=true;store.Save();hint.Visibility=Visibility.Collapsed;}
                var token=loading?.Token??default;double initialOpacity=card.Opacity;for(int frame=1;frame<=10;frame++){await Task.Delay(16);if(closed||token.IsCancellationRequested)return;card.Opacity=initialOpacity*(1-frame/10d);SyncMotionPreviews();}await Task.Delay(190);if(closed||token.IsCancellationRequested)return;
                if(!WindowCatalog.IsWindow(item.Handle)){previewTargets.Remove(card);previewIdentities.Remove(card);previewSources.Remove(item.Handle);pendingIcons.Remove(card);pendingStacks.Remove(card);previewFallbacks.Remove(card);ordered.Remove(card);Reflow();SchedulePreviews();}else {FinishHide();WindowCatalog.Activate(item.Handle);}
            }else App.CurrentApp.Report("无法关闭此窗口，可能需要管理员权限。");
        }
        else if((overview&&card==null&&axis==2&&dy>48)||(!overview&&GestureGeometry.StageDismiss(axis,revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom,dx,dy,Outward(dx,dy)))){Hide();return;}
        if(card!=null){((TranslateTransform)card.RenderTransform).Y=0;card.Opacity=1;SyncMotionPreviews();}if(open)motion.To(1);
    }
    private void Reflow()
    {
        cards.Children.Clear();cards.ColumnDefinitions.Clear();cards.RowDefinitions.Clear();
        bool horizontal=overview||revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom;
        int rows=overview?2:horizontal?1:ordered.Count,columns=overview?(ordered.Count+1)/2:horizontal?ordered.Count:1;
        for(int i=0;i<rows;i++)cards.RowDefinitions.Add(new(){Height=GridLength.Auto});
        for(int i=0;i<columns;i++)cards.ColumnDefinitions.Add(new(){Width=horizontal?new GridLength(Math.Min(300,Math.Max(210,width/dpi*.24))):new GridLength(1,GridUnitType.Star)});
        for(int i=0;i<ordered.Count;i++){var card=ordered[i];Grid.SetRow(card,overview?i%2:horizontal?0:i);Grid.SetColumn(card,overview?i/2:horizontal?i:0);cards.Children.Add(card);}
    }
    private void MaterialThemeChanged()=>DispatcherQueue.TryEnqueue(()=>{if(!closed)ApplyTheme();});
    private void ThemeChanged(Windows.UI.ViewManagement.UISettings sender,object args)=>DispatcherQueue.TryEnqueue(()=>{if(!closed)ApplyTheme();});
    private void PreferenceChanged(object sender,Microsoft.Win32.UserPreferenceChangedEventArgs args)=>DispatcherQueue.TryEnqueue(()=>{if(!closed)ApplyTheme();});
    internal void CheckDarkOverview(){ApplyTheme();var expected=store?.Value.ColorModeFor("Stage")==2?ElementTheme.Light:ElementTheme.Dark;if(!overview||root.RequestedTheme!=expected||((FrameworkElement)Content).RequestedTheme!=expected)throw new InvalidOperationException("后台任务背景未固定深色");}
    private void ApplyTheme(){using var theme=Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");int colorMode=store?.Value.ColorModeFor("Stage")??0;bool dark=colorMode==1||(colorMode!=2&&(overview||Convert.ToInt32(theme?.GetValue(store?.Value.MaterialFor("Stage") is PanelMaterial.Mica or PanelMaterial.Solid?"AppsUseLightTheme":"SystemUsesLightTheme",1))==0));if(store!=null)PanelPalette.Apply(root,store.Value,"Stage");((FrameworkElement)Content).RequestedTheme=root.RequestedTheme=dark?ElementTheme.Dark:ElementTheme.Light;root.Background=store?.Value.MaterialFor("Stage")==PanelMaterial.Solid||Convert.ToInt32(theme?.GetValue("EnableTransparency",1))!=0?Ui.Brush(0,0,0,0):dark?Ui.Brush(32,32,32):Ui.Brush(243,243,243);if(accentOutline!=null){accentOutline.Visibility=Visibility.Visible;accentOutline.BorderBrush=PanelAccentStroke.Brush(dark);}(SystemBackdrop as PanelBackdrop)?.Refresh();}
    public void Show(Win32.POINT edge,bool interactive=false,EdgeKind? direction=null,bool gentleGesture=false)
    {
        if(closed||WindowPreview.HostExitStarted||!DesktopVisibility.CanShow(Ui.Handle(this)))return;
        if(open){if(!interactive)Hide();return;}
        slidePresentation=!overview&&store?.Value.TransitionFor("Stage")!="Fade";gentleGestureMotion=gentleGesture;previewClosing=false;if(!readOnlyAcceptance)WindowPreview.BeginPanel();loading?.Cancel();loading?.Dispose();loading=new();ordered.Clear();ApplyTheme();
        var monitor=Win32.Monitor(edge);var area=overview?monitor.rcMonitor:monitor.rcWork;wallpaper?.Refresh(area);
        dpi=Win32.Scale(edge);width=overview?area.Width:Math.Min(area.Width,(int)(266*dpi));height=area.Height;travel=overview?(int)(area.Height*.65):width;x=area.Left;y=area.Top;
        revealEdge=direction??(EdgeKind)GestureGeometry.NearestEdge(edge.X,edge.Y,area.Left,area.Top,area.Width,area.Height);
        if(!overview&&revealEdge==EdgeKind.Left)x=monitor.rcMonitor.Left;
        if(!overview&&revealEdge==EdgeKind.Right)x=monitor.rcMonitor.Right-width;
        if(!overview&&revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom){width=area.Width;height=Math.Min(area.Height,(int)(320*dpi));travel=height;if(revealEdge==EdgeKind.Bottom)y=area.Bottom-height;}
        hint.Visibility=store?.Value.OverviewHintDismissed==true?Visibility.Collapsed:Visibility.Visible;
        if(overview)PlaceOverviewWindow();else AppWindow.MoveAndResize(new(x-travel,y,width,height));
        var items=(overview?WindowCatalog.Read():WindowCatalog.ReadStageTasks()).ToArray();foreach(var item in items)ordered.Add(MakeCard(item,loading.Token));Reflow();gamepadSelectedCard=null;gamepadSelectedIndex=-1;
        open=true;if(!readOnlyAcceptance){DesktopVisibility.Changed+=DesktopChanged;WindowPreview.Prepared+=PreviewPrepared;foreach(var target in previewTargets.Values)ApplyPreparedPreview(target.Item.Handle);if(previewSources.Count>0)sourceChanges=WindowChangeEvents.Subscribe(WindowChangeEvents.Change.PreviewSource,SourceChanged,SourceEventMatches);}motion.Set(0);if(!interactive)Activate();(SystemBackdrop as PanelBackdrop)?.PrepareForShow();Ui.Present(this);scroll.ChangeView(0,0,null,true);SchedulePreviews();Shown?.Invoke();OverlayOrder.Register(Ui.Handle(this));if(!readOnlyAcceptance)panelWarm=WindowPreview.Prewarm(overview,ordered.Where(card=>card.Tag is RunningWindow).Select(card=>((RunningWindow)card.Tag,PreviewEdge(card))).ToArray());if(!interactive){InstallOutside();motion.To(1,gentleGestureMotion);}
    }
    [System.Runtime.InteropServices.DllImport("user32")]private static extern bool GetClientRect(nint handle,out Win32.RECT rectangle);
    [System.Runtime.InteropServices.DllImport("user32")]private static extern bool ClientToScreen(nint handle,ref Win32.POINT point);
    private void PlaceOverviewWindow()
    {
        AppWindow.MoveAndResize(new(x,y,width,height));
        var handle=Ui.Handle(this);
        var origin=new Win32.POINT(0,0);
        if(!GetClientRect(handle,out var client)||!ClientToScreen(handle,ref origin)||
           !Win32.GetWindowRect(handle,out var outer))return;
        // Some Windows 11/scale combinations retain a physical top-frame inset even
        // with the DWM border suppressed. Match the monitor to the client, not HWND.
        var correction=GestureGeometry.OverviewTopCoverage(y,height,origin.Y,client.Height);
        if(correction.Y!=0)
            Win32.SetWindowPos(handle,0,outer.Left,outer.Top+correction.Y,outer.Width,outer.Height+correction.Height,0x214);
    }
    private int PreviewEdge(Border card)=>WindowPreview.CaptureEdge(card.Width,card.Height,Math.Max(dpi,root.XamlRoot?.RasterizationScale??dpi));
    private Border MakeCard(RunningWindow item,CancellationToken token)
    {
        double maxWidth=overview?Math.Min(300,Math.Max(210,width/dpi*.24)):218;
        double maxHeight=overview?Math.Min(200,Math.Max(100,(height/dpi-180)/2)):150;
        double aspect=WindowCatalog.Aspect(item.Handle);
        var (w,h)=GestureGeometry.CardSize(aspect,maxWidth,maxHeight);
        var identity=WindowPreviewIdentity.Capture(item.Handle);
        var grid=new Grid();
        List<(WindowPreviewIdentity Identity,Image Image)>? stacks=null;
        if(item.Tiles is {Count:>1})for(int i=Math.Min(3,item.Tiles.Count)-1;i>0;i--){var member=item.Tiles[i].Window;var stacked=new Image{Stretch=Stretch.UniformToFill};var layer=new Border{Child=stacked,Background=Ui.Brush(75,78,85),CornerRadius=new CornerRadius(12),Margin=new Thickness(0,0,6*(3-i),6*(3-i)),RenderTransform=new TranslateTransform{X=i*5,Y=i*5}};grid.Children.Add(layer);if(!readOnlyAcceptance)(stacks??=new()).Add((WindowPreviewIdentity.Capture(member.Handle),stacked));}
        var image=new Image{Stretch=Stretch.UniformToFill,Margin=new Thickness(0,0,0,34)};var fallback=new Image{MaxWidth=48,MaxHeight=48,Stretch=Stretch.None};
        var placeholder=new StackPanel{HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center,Spacing=8};placeholder.Children.Add(fallback);grid.Children.Add(placeholder);grid.Children.Add(image);image.Source=!readOnlyAcceptance&&identity.Available?WindowPreview.Cached(item.Handle):null;if(image.Source!=null)placeholder.Visibility=Visibility.Collapsed;
        var caption=new Border{VerticalAlignment=VerticalAlignment.Bottom,Background=Ui.Brush(20,20,20,160),Padding=new Thickness(8,5,8,5)};var row=new Grid{ColumnSpacing=8};row.ColumnDefinitions.Add(new(){Width=new GridLength(26)});row.ColumnDefinitions.Add(new());var icon=new Image{Width=24,Height=24};row.Children.Add(icon);if(item.Tiles is {Count:>1}){row.ColumnDefinitions[0].Width=new GridLength(44);for(int i=1;i<Math.Min(3,item.Tiles.Count);i++){var badge=new Image{Width=20,Height=20,HorizontalAlignment=HorizontalAlignment.Left,Margin=new Thickness(i*9,5,0,0)};row.Children.Add(badge);_ = LoadStackIcon(item.Tiles[i].Window,badge,token);}}var title=Ui.Text(item.Title,11);title.Foreground=Ui.Brush(255,255,255);title.TextTrimming=TextTrimming.CharacterEllipsis;title.TextWrapping=TextWrapping.NoWrap;title.VerticalAlignment=VerticalAlignment.Center;Grid.SetColumn(title,1);row.Children.Add(title);caption.Child=row;grid.Children.Add(caption);
        var card=new Border{Width=w,Height=h,Child=grid,CornerRadius=new CornerRadius(14),Background=Ui.Brush(80,87,102,210),HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center,Tag=item,RenderTransform=new TranslateTransform(),ManipulationMode=ManipulationModes.None};
        card.SizeChanged+=(_,_)=>{var visual=Microsoft.UI.Xaml.Hosting.ElementCompositionPreview.GetElementVisual(card);var geometry=visual.Compositor.CreateRoundedRectangleGeometry();geometry.Size=new((float)card.ActualWidth,(float)card.ActualHeight);geometry.CornerRadius=new(14);visual.Clip=visual.Compositor.CreateGeometricClip(geometry);};
        previewTargets[card]=(item,image,placeholder,caption);
        if(!readOnlyAcceptance){previewIdentities[card]=identity;previewSources.Add(item.Handle);}
        if(stacks!=null)pendingStacks[card]=stacks;
        if(readOnlyAcceptance)_=Load(card,item,image,icon,fallback,placeholder,token);
        else { pendingIcons[card]=(icon,fallback); _=LoadCardIcon(card,item,icon,fallback,token); }
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(card,item.Title);return card;
    }
    private static async Task LoadStack(WindowPreviewIdentity identity,Image image,CancellationToken token){if(!identity.Available)return;var result=await WindowPreview.LoadAsync(identity.Handle,token);if(!token.IsCancellationRequested&&identity.Available)image.Source=result;}
    private static async Task LoadStackIcon(RunningWindow item,Image image,CancellationToken token){try{var result=await LauncherIcons.LoadWindowAsync(item);if(!token.IsCancellationRequested)image.Source=result;}catch{}}
    private async Task Load(Border card,RunningWindow item,Image preview,Image icon,Image fallback,StackPanel placeholder,CancellationToken token){try{var thumbnail=readOnlyAcceptance||!previewIdentities.TryGetValue(card,out var identity)||!identity.Available?Task.FromResult<Microsoft.UI.Xaml.Media.ImageSource?>(null):WindowPreview.CachedAsync(item.Handle);var source=await LauncherIcons.LoadWindowAsync(item);if(!token.IsCancellationRequested&&source!=null){icon.Source=fallback.Source=source;if(source is Microsoft.UI.Xaml.Media.Imaging.BitmapSource bitmap){double scale=fallback.XamlRoot?.RasterizationScale??1;fallback.Width=Math.Min(48,bitmap.PixelWidth/scale);fallback.Height=Math.Min(48,bitmap.PixelHeight/scale);fallback.Stretch=Stretch.Uniform;}}var image=await thumbnail;if(!token.IsCancellationRequested&&image!=null&&previewIdentities.TryGetValue(card,out var liveIdentity)&&liveIdentity.Available&&!retiredSources.Contains(liveIdentity.Handle)){if(preview.Source==null)preview.Source=image;placeholder.Visibility=Visibility.Collapsed;}
}catch{}}
    // Start artwork acquisition when cards are created, not after preview capture
    // settles. The icon and snapshot lifetimes are independent.
    private async Task LoadCardIcon(Border card,RunningWindow item,Image icon,Image fallback,CancellationToken token)
    {
        try{
            var source=await LauncherIcons.LoadWindowAsync(item);
            if(token.IsCancellationRequested||closed||previewClosing||!pendingIcons.ContainsKey(card)||source==null)return;
            pendingIcons.Remove(card);
            icon.Source=fallback.Source=source;
            if(source is Microsoft.UI.Xaml.Media.Imaging.BitmapSource bitmap){
                double scale=fallback.XamlRoot?.RasterizationScale??1;
                fallback.Width=Math.Min(48,bitmap.PixelWidth/scale);
                fallback.Height=Math.Min(48,bitmap.PixelHeight/scale);
                fallback.Stretch=Stretch.Uniform;
            }
        }catch(Exception error){Diagnostics.Error(error,"Stage.Icon");}
    }
    private async Task UpdatePreviews()
    {
        if(!CanSyncPreviews||captureBusy||
            !DesktopVisibility.CanShow(Ui.Handle(this))||Content is not FrameworkElement {IsLoaded:true})return;
        if(!StaticPreviewMayRun){previewRequested=true;return;}
        captureBusy=true;previewRequested=false;int generation=previewGeneration;var token=loading?.Token??default;
        try{
            foreach(var card in ordered.ToArray()){
                if(token.IsCancellationRequested||generation!=previewGeneration)break;
                if(!previewTargets.TryGetValue(card,out var target)||!IsCardVisible(card))continue;
                if(!previewIdentities.TryGetValue(card,out var identity))continue;
                if(retiredSources.Contains(identity.Handle)){
                    target.Image.Source=null;target.Placeholder.Visibility=Visibility.Visible;continue;
                }
                if(previewFallbacks.Contains(card)||!identity.Available)continue;
                if(!DesktopVisibility.CanShow(Ui.Handle(this)))break;
                if(!StaticPreviewMayRun){previewRequested=true;break;}
                if(identity.Process==(uint)Environment.ProcessId){
                    previewFallbacks.Add(card);await LoadFallback(target,identity,token);continue;
                }
                int edge=PreviewEdge(card);
                if(WindowPreview.IsFresh(target.Item.Handle,edge)){
                    var ready=await WindowPreview.CachedAsync(target.Item.Handle);
                    if(generation!=previewGeneration||token.IsCancellationRequested||retiredSources.Contains(identity.Handle)||!identity.Available)break;
                    if(ready!=null){target.Image.Source=ready;target.Placeholder.Visibility=Visibility.Collapsed;previewFallbacks.Add(card);continue;}
                }
                if(WindowPreview.IsWarming(target.Item.Handle)){
                    bool warmed=await WindowPreview.WaitForWarmAsync(target.Item.Handle,token,edge);
                    if(generation!=previewGeneration||token.IsCancellationRequested)break;
                    if(!StaticPreviewMayRun||!IsCardVisible(card)){previewRequested=true;break;}
                    if(warmed){
                        var ready=await WindowPreview.CachedAsync(target.Item.Handle);
                        if(generation!=previewGeneration||token.IsCancellationRequested||retiredSources.Contains(identity.Handle)||!identity.Available)break;
                        if(ready!=null){target.Image.Source=ready;target.Placeholder.Visibility=Visibility.Collapsed;previewFallbacks.Add(card);continue;}
                    }
                }
                // Capture one settled source into a cached bitmap. The resulting
                // Image remains in the XAML card and scrolls/clips with its parent.
                if(!StaticPreviewMayRun){previewRequested=true;break;}
                previewFallbacks.Add(card);
                var preview=captureHost;
                if(preview==null)captureHost=preview=DwmThumbnail.Create(target.Item.Handle);
                else if(!preview.Retarget(target.Item.Handle)){
                    preview.Dispose();captureHost=null;
                    captureHost=preview=DwmThumbnail.Create(target.Item.Handle);
                }
                if(preview!=null){
                    double aspect=WindowCatalog.Aspect(target.Item.Handle);
                    var size=WindowPreview.CaptureSize(aspect,edge);preview.PrepareOffscreen(size.Width,size.Height);
                    if(generation!=previewGeneration||token.IsCancellationRequested)break;
                    byte[]? png;
                    try{png=await WindowSnapshot.Capture(preview.Handle,token);}
                    catch(OperationCanceledException){throw;}
                    catch(Exception error){Diagnostics.Error(error,"WindowPreview.Capture");png=null;}
                    if(png==null){
                        if(generation!=previewGeneration||token.IsCancellationRequested)break;
                        await LoadFallback(target,identity,token);continue;
                    }
                    if(generation!=previewGeneration||token.IsCancellationRequested||retiredSources.Contains(identity.Handle)||!identity.Available)break;
                    WindowPreview.Store(target.Item.Handle,png,edge);
                    var image=await WindowPreview.CachedAsync(target.Item.Handle);
                    if(generation!=previewGeneration||token.IsCancellationRequested||retiredSources.Contains(identity.Handle)||!identity.Available)break;
                    if(image!=null){target.Image.Margin=new Thickness(0,0,0,target.Caption.ActualHeight);target.Image.Stretch=Stretch.UniformToFill;target.Image.Source=image;target.Placeholder.Visibility=Visibility.Collapsed;}
                    else await LoadFallback(target,identity,token);
                }else await LoadFallback(target,identity,token);

            }
            captureHost?.Dispose();captureHost=null;
            // Group members use the same static XAML image path; only visible
            // cards are decoded, and never while the list is moving.
            foreach(var card in ordered.ToArray()){
                if(token.IsCancellationRequested||generation!=previewGeneration)break;
                if(!pendingStacks.TryGetValue(card,out var stacks)||!IsCardVisible(card)||
                    !DesktopVisibility.CanShow(Ui.Handle(this)))continue;
                while(stacks.Count>0&&!token.IsCancellationRequested&&generation==previewGeneration&&
                    StaticPreviewMayRun&&DesktopVisibility.CanShow(Ui.Handle(this))&&IsCardVisible(card)){
                    var stack=stacks[0];stacks.RemoveAt(0);
                    await LoadStack(stack.Identity,stack.Image,token);
                }
                if(stacks.Count==0)pendingStacks.Remove(card);
                if(!StaticPreviewMayRun){previewRequested=true;break;}
            }
        }catch(OperationCanceledException){}
        catch(Exception error){Diagnostics.Error(error,"WindowPreview.Snapshot");}
        finally{
            captureHost?.Dispose();captureHost=null;captureBusy=false;
            if(!closed&&open&&(generation!=previewGeneration||previewRequested)){
                previewRequested=false;SchedulePreviews();
            }
        }
    }
    private async Task LoadFallback((RunningWindow Item,Image Image,StackPanel Placeholder,Border Caption) target,WindowPreviewIdentity identity,CancellationToken token)
    {
        if(!identity.Available||retiredSources.Contains(identity.Handle))return;
        var image=await WindowPreview.LoadAsync(target.Item.Handle,token);
        if(!token.IsCancellationRequested&&image!=null&&identity.Available&&!retiredSources.Contains(identity.Handle)){
            target.Image.Source=image;target.Placeholder.Visibility=Visibility.Collapsed;
        }
    }
    private double Outward(double dx,double dy)=>revealEdge switch {EdgeKind.Right=>dx,EdgeKind.TopLeft or EdgeKind.TopRight=>-dy,EdgeKind.Bottom=>dy,_=>-dx};
    [System.Runtime.InteropServices.DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint hwnd,uint color,byte alpha,uint flags);
    private void ApplyWindowOpacity(double progress){var handle=Ui.Handle(this);long style=Native.WindowLong.Get(handle,-20).ToInt64();if((style&0x80000)==0)Native.WindowLong.Set(handle,-20,(nint)(style|0x80000));SetLayeredWindowAttributes(handle,0,(byte)Math.Round(Math.Clamp(progress,0,1)*255),2);}
    private void ApplyProgress(double progress){wallpaper?.SetProgress(progress);int ox=0,oy=0;if(slidePresentation){int distance=(int)(travel*(1-progress));switch(revealEdge){case EdgeKind.Right:ox=distance;break;case EdgeKind.TopLeft:case EdgeKind.TopRight:oy=-distance;break;case EdgeKind.Bottom:oy=distance;break;default:ox=-distance;break;}}if(!overview)AppWindow.Move(new(x+ox,y+oy));if(!overview){(SystemBackdrop as PanelBackdrop)?.PanelGeometryChanged();((FrameworkElement)Content).Opacity=1;(SystemBackdrop as PanelBackdrop)?.SetOpacity(1);ApplyWindowOpacity(slidePresentation?1:progress);}if(overview){(SystemBackdrop as PanelBackdrop)?.SetOpacity(progress);for(int i=0;i<ordered.Count;i++){double delay=Math.Min(.24,i*.025);double itemProgress=Math.Clamp((progress-delay)/(1-delay),0,1);((TranslateTransform)ordered[i].RenderTransform).X=-width/dpi*(1-itemProgress);}}if(overview)SyncMotionPreviews();else SchedulePreviews();if(progress>=.999){if(open&&!overview)(SystemBackdrop as PanelBackdrop)?.PanelShown(Ui.Handle(this));}outside?.RefreshBounds();}

    private void InstallOutside(){if(!readOnlyAcceptance&&!IgnoreExternalDismissal)outside??=new OutsideInteractionMonitor(Ui.Handle(this),focus=>DispatcherQueue.TryEnqueue(()=>{Diagnostics.Event("Stage.Dismiss",focus?"Foreground changed":"Outside pointer");Hide();}));}
    public void UpdateBottomGesture(double blurProgress){if(open)motion.Set(blurProgress);}
    public void CompleteBottomGesture(bool keep){if(!open)return;if(keep)InstallOutside();else StopPreviewWork();motion.To(keep?1:0);}
    public void UpdateGesture(double distance){if(open)motion.Set(GestureGeometry.Reveal(distance*dpi,travel));}
    public void EndGesture(double velocity,bool cancelled=false,bool shortSwipeCompleted=false){if(!open)return;bool commit=!cancelled&&(shortSwipeCompleted||(overview?motion.Progress>=.25:GestureGeometry.CommitReveal(motion.Progress,velocity)));if(commit)InstallOutside();else StopPreviewWork();motion.To(commit?1:0,gentleGestureMotion);}
    // Gamepad selection is local to this window: A confirms the highlighted task,
    // B dismisses, and directions move within the current grid/list layout.
    internal void NavigateGamepad(int direction,uint pressed,bool move,uint triggers){
        if(!open||ordered.Count==0)return;
        if((pressed&0x2000)!=0){Hide();return;}
        if((pressed&0x1000)!=0){
            if(gamepadSelectedIndex<0)gamepadSelectedIndex=0;
            if(!readOnlyAcceptance&&gamepadSelectedIndex<ordered.Count&&ordered[gamepadSelectedIndex].Tag is RunningWindow item){FinishHide();WindowCatalog.ActivateTask(item,!overview);}
            return;
        }
        if(!move||direction<0)return;
        int cardinal=direction switch{0=>0,1 or 2 or 3=>2,4=>4,5 or 6 or 7=>6,_=>-1};
        if(cardinal<0)return;
        if(gamepadSelectedIndex<0){gamepadSelectedIndex=0;}
        else{
            bool horizontal=overview||revealEdge is EdgeKind.TopLeft or EdgeKind.TopRight or EdgeKind.Bottom;
            int rows=overview?2:horizontal?1:ordered.Count,columns=overview?(ordered.Count+1)/2:horizontal?ordered.Count:1;
            int row=overview?gamepadSelectedIndex%2:horizontal?0:gamepadSelectedIndex;
            int column=overview?gamepadSelectedIndex/2:horizontal?gamepadSelectedIndex:0;
            if(cardinal is 2 or 6)column=Math.Clamp(column+(cardinal==2?1:-1),0,columns-1);
            else row=Math.Clamp(row+(cardinal==4?1:-1),0,rows-1);
            int next=overview?row+column*2:horizontal?column:row;
            if(next<ordered.Count)gamepadSelectedIndex=next;
        }
        if(gamepadSelectedCard!=null){gamepadSelectedCard.BorderThickness=new Thickness(0);gamepadSelectedCard.BorderBrush=null;}
        gamepadSelectedCard=ordered[gamepadSelectedIndex];
        gamepadSelectedCard.BorderBrush=AccentTheme.Brush;gamepadSelectedCard.BorderThickness=new Thickness(2);
        gamepadSelectedCard.StartBringIntoView();SchedulePreviews();
    }
    private void StopPreviewWork(){previewClosing=true;previewTimer.Stop();loading?.Cancel();WindowPreview.CancelPrewarm(panelWarm);panelWarm=null;}
    public void Hide(){momentum.Stop();inertia.Stop();if(!open)return;StopPreviewWork();(SystemBackdrop as PanelBackdrop)?.PanelHidden();outside?.Dispose();outside=null;motion.To(0,gentleGestureMotion);}
    private void FinishHide(){bool wasOpen=open;open=false;wallpaper?.ReleaseHidden();DesktopVisibility.Changed-=DesktopChanged;WindowPreview.Prepared-=PreviewPrepared;sourceChanges?.Dispose();sourceChanges=null;scrollDragging=false;dragged=null;axis=0;previewSources.Clear();retiredSources.Clear();previewIdentities.Clear();pendingIcons.Clear();pendingStacks.Clear();DesktopVisibility.ForgetWindow(Ui.Handle(this));momentum.Stop();inertia.Stop();if(wasOpen){StopPreviewWork();if(!readOnlyAcceptance)WindowPreview.TrimWhenIdle();}previewTimer.Stop();previewGeneration++;previewRequested=false;loading?.Cancel();captureHost?.Dispose();captureHost=null;bounce.Stop();elasticity.X=elasticity.Y=0;motion.Stop();outside?.Dispose();outside=null;previewTargets.Clear();previewFallbacks.Clear();cards.Children.Clear();ordered.Clear();OverlayOrder.Remove(Ui.Handle(this));(SystemBackdrop as PanelBackdrop)?.PanelHidden();if(!closed)AppWindow.Hide();if(wasOpen)Dismissed?.Invoke();gamepadSelectedCard=null;gamepadSelectedIndex=-1;}
}
