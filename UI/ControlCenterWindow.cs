using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.Globalization;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Markup;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Services;
using TouchAssistant.Core;

namespace TouchAssistant.UI;

internal sealed class ControlCenterWindow : Window
{
#if DEBUG
    internal static Action<string>? DebugMemorySample;
    internal static bool DebugMinimalSliderTemplate;
    private static ControlTemplate? debugMinimalSliderTemplate;
    private static ControlTemplate MinimalSliderTemplate=>debugMinimalSliderTemplate??=(ControlTemplate)XamlReader.Load("<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' TargetType='Slider'><Grid><Border/></Grid></ControlTemplate>");
    private Grid? debugLayoutRoot,debugControlsGrid,debugMediaGrid,debugSwitchesGrid,debugJumpsGrid;
    private StackPanel? debugContentStack,debugAlignedStack,debugFooterStack;
    private Grid? debugLauncherHeader;
#endif
    [System.Diagnostics.Conditional("DEBUG")]
    private static void TraceMemory(string stage){
#if DEBUG
        DebugMemorySample?.Invoke(stage);
#endif
    }
#if DEBUG
    internal void DebugOmitVisualRegion(string region)
    {
        void Remove(Panel? parent,UIElement child,string name){if(parent==null||!parent.Children.Remove(child))throw new InvalidOperationException("Cannot detach Control Center region: "+name);}
        switch(region){
            case "clock": Remove(debugContentStack,time,"clock/time");Remove(debugContentStack,date,"clock/date");break;
            case "media": Remove(debugControlsGrid,debugMediaGrid!,"media");break;
            case "switches": Remove(debugControlsGrid,debugSwitchesGrid!,"switches");break;
            case "sliders": foreach(var tile in debugSwitchesGrid!.Children.OfType<Border>().Where(b=>b.Child is Grid g&&Equals(g.Tag,"RevealSlider")).ToArray())Remove(debugSwitchesGrid,tile,"slider");break;
            case "switch-buttons": foreach(var button in debugSwitchesGrid!.Children.OfType<Button>().ToArray())Remove(debugSwitchesGrid,button,"switch-button");break;
            case "controls": Remove(debugContentStack,debugControlsGrid!,"controls");break;
            case "jumps": Remove(debugContentStack,debugJumpsGrid!,"jumps");break;
            case "extras": Remove(debugContentStack,debugAlignedStack!,"extras");break;
            case "launcher-header": Remove(debugContentStack,debugLauncherHeader!,"launcher-header");break;
            case "launchers": Remove(debugLayoutRoot,apps,"launchers");break;
            case "launcher": Remove(debugContentStack,debugLauncherHeader!,"launcher-header");Remove(debugLayoutRoot,apps,"launchers");break;
            case "footer": Remove(debugLayoutRoot,debugFooterStack!,"footer");break;
            default: throw new ArgumentOutOfRangeException(nameof(region),region,"Unknown DEBUG visual region");
        }
    }
    internal void DebugCheckSliderSemantics()
    {
        bool previousSync=syncing;syncing=true;
        try{
            foreach(var slider in new[]{volume,brightness}){
                slider.ApplyTemplate();
                double original=slider.Value;
                double target=Math.Clamp(original+1,slider.Minimum,slider.Maximum);
                slider.Value=target;
                if(Math.Abs(slider.Value-target)>.001)throw new InvalidOperationException("Slider Value setter failed with minimal template");
                var peer=Microsoft.UI.Xaml.Automation.Peers.FrameworkElementAutomationPeer.CreatePeerForElement(slider);
                var range=peer?.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.RangeValue) as Microsoft.UI.Xaml.Automation.Provider.IRangeValueProvider;
                if(range==null)throw new InvalidOperationException("Slider RangeValue automation pattern missing with minimal template");
                if(Math.Abs(range.Value-slider.Value)>.001)throw new InvalidOperationException("Slider RangeValue peer value mismatch with minimal template");
                if(slider.ActualWidth<=0||slider.ActualHeight<=0)throw new InvalidOperationException("Slider layout collapsed with minimal template");
                if(slider.IsEnabled&&!NavigationTargets(root).Contains(slider))throw new InvalidOperationException("Enabled slider missing from gamepad navigation with minimal template");
            }
        }finally{syncing=previousSync;}
    }
    internal object DebugVisualTreeSnapshot(string stage)
    {
        object Describe(string name,params DependencyObject?[] roots){
            var types=new SortedDictionary<string,int>(StringComparer.Ordinal);
            var imageSources=new SortedDictionary<string,int>(StringComparer.Ordinal);
            var fontFamilies=new HashSet<FontFamily>(System.Collections.Generic.ReferenceEqualityComparer.Instance);
            int total=0,framework=0,visible=0,controls=0,buttons=0,gridItems=0,images=0,imagesWithSource=0,fontIcons=0,textBlocks=0;
            var seen=new HashSet<DependencyObject>();
            void Visit(DependencyObject? node){
                if(node==null||!seen.Add(node))return;
                total++;string type=node.GetType().Name;types[type]=types.GetValueOrDefault(type)+1;
                if(node is Control)controls++;
                if(node is ButtonBase)buttons++;
                if(node is GridViewItem)gridItems++;
                if(node is FrameworkElement element){framework++;if(element.Visibility==Visibility.Visible)visible++;}
                if(node is TextBlock)textBlocks++;
                if(node is FontIcon fontIcon){fontIcons++;if(fontIcon.FontFamily!=null)fontFamilies.Add(fontIcon.FontFamily);}
                if(node is Image image){
                    images++;
                    if(image.Source!=null){imagesWithSource++;string sourceType=image.Source.GetType().Name;imageSources[sourceType]=imageSources.GetValueOrDefault(sourceType)+1;}
                }
                for(int i=0,n=VisualTreeHelper.GetChildrenCount(node);i<n;i++)Visit(VisualTreeHelper.GetChild(node,i));
            }
            foreach(var item in roots)Visit(item);
            return new{Name=name,DependencyObjects=total,FrameworkElements=framework,VisibleFrameworkElements=visible,Controls=controls,Buttons=buttons,GridViewItems=gridItems,Images=images,ImagesWithSource=imagesWithSource,ImageSources=imageSources,FontIcons=fontIcons,FontFamilyInstances=fontFamilies.Count,FontFamilyNames=fontFamilies.Select(f=>f.Source).Distinct().ToArray(),TextBlocks=textBlocks,Types=types};
        }
        int realized=0;
        for(int i=0;i<apps.Items.Count;i++)if(apps.ContainerFromIndex(i)!=null)realized++;
        var resources=Application.Current?.Resources;
        return new{
            Stage=stage,RootWidth=root.ActualWidth,RootHeight=root.ActualHeight,RootPanelChildren=root.Children.Count,LayoutWidth=debugLayoutRoot?.ActualWidth??0,LayoutHeight=debugLayoutRoot?.ActualHeight??0,LayoutPanelChildren=debugLayoutRoot?.Children.Count??0,ContentPanelChildren=debugContentStack?.Children.Count??0,ControlsPanelChildren=debugControlsGrid?.Children.Count??0,AppsLoaded=apps.IsLoaded,AppsVisibility=apps.Visibility.ToString(),AppsWidth=apps.ActualWidth,AppsHeight=apps.ActualHeight,
            LauncherItems=apps.Items.Count,RealizedLauncherItems=realized,ApplicationResourceCount=resources?.Count??0,MergedResourceDictionaries=resources?.MergedDictionaries.Count??0,
            Regions=new[]{
                Describe("WindowViewport",viewport),
                Describe("FittedContent",fittedContent),
                Describe("WholeRoot",root),
                Describe("LayoutRoot",debugLayoutRoot),
                Describe("ContentStack",debugContentStack),
                Describe("ControlsGrid",debugControlsGrid),
                Describe("Clock",time,date),
                Describe("Media",debugMediaGrid),
                Describe("QuickSwitchesAndSliders",debugSwitchesGrid),
                Describe("QuickActions",debugJumpsGrid),
                Describe("FeatureToggles",debugAlignedStack),
                Describe("LauncherHeader",debugLauncherHeader),
                Describe("LauncherGrid",apps),
                Describe("Footer",debugFooterStack)
            }
        };
    }
#endif
    internal void CheckIdleTimers()
    {
        if(IsOpen||poll.IsRunning||slide.IsRunning||brightnessDelay.IsRunning||volumeDelay.IsRunning||foregroundDelay.IsRunning)
            throw new InvalidOperationException("控制中心隐藏后仍保留活动计时器");
    }
    private readonly SettingsStore store;
    private readonly IControlCenterBackend backend;
    private readonly SystemControl system;
    // Only the first opening of a newly initialized service may join its
    // just-admitted full snapshot. Reopens and existing service owners refresh normally.
    private Task? firstOpeningSnapshot;
    private readonly long firstOpeningSnapshotAt;
    private readonly DispatcherQueue dispatcher;
    private readonly OverlayTimer poll, slide, brightnessDelay, volumeDelay, foregroundDelay;
    private readonly Grid root = new() { HorizontalAlignment=HorizontalAlignment.Stretch,VerticalAlignment=VerticalAlignment.Stretch,Background = Ui.Brush(0, 0, 0, 0) };
    private readonly Grid viewport=new();
    private readonly Border panelOutline=new(){IsHitTestVisible=false};
    private readonly Viewbox fittedContent=new(){Stretch=Stretch.Uniform,HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center};
    private Core.ControlCenterLayout layout;
    private PanelShadow? shadow;
    private readonly TextBlock time = Ui.Text("", 58), date = Ui.Text("", 17), mediaTitle = Ui.Text("暂无媒体", 15), status = Ui.Text("", 12);
    private readonly Button wifi, bluetooth, energy, flight, hotspot, single, play, rotation, stage, topEdge, upperEdge, bottomEdge, guardToggle, arkToggle, ballToggle, mute, dialToggle, globalGestureToggle;
    private readonly Slider volume, brightness;
    private readonly FontIcon volumeIcon = Ui.Icon("\uE767"), brightnessIcon = Ui.Icon("\uE706");
    private readonly Image mediaArtwork=new(){Stretch=Stretch.UniformToFill,IsHitTestVisible=false};
    private string artworkKey="";
    private readonly Border mediaScrim=new(){Tag="MediaScrim",Background=Ui.Brush(10,10,14,175),Margin=new Thickness(-8),IsHitTestVisible=false,Visibility=Visibility.Collapsed};
    private readonly GridView apps = new();
    private readonly ObservableCollection<LauncherItem> launchers;
    private readonly Windows.UI.ViewManagement.UISettings themeSettings = new();
    private readonly TextBlock editHint = Ui.Text("长按应用可排序或删除", 12);
    private OutsideInteractionMonitor? outsideMonitor;
    private nint previousForeground;
    private bool mediaBusy;
    private Button previousMedia=null!,nextMedia=null!;
    private MenuFlyout? powerOptions;private readonly Button powerButton;private bool powerMenuVisible;private OutsideInteractionMonitor? powerOutside;
    private bool shown, closing, syncing, refreshBusy, editing, modal, disposed;
    private int width, height;
    private double startProgress, dragStart, panelDpi;
    private bool interactiveOpening, needsPresent, slidePresentation, gentleGestureMotion;
    private OverlayTimer? warmupTimeout;
    private long warmupEpoch,panelEpoch;
    private Core.LatestSliderWrite volumeWrites,brightnessWrites;private bool volumeDragging,brightnessDragging,brightnessConfirmPending,brightnessConfirmBusy;private Action? resetVolumeGesture,resetBrightnessGesture;
    private EventHandler<object>? warmupRendering;
    private void CancelWarmup(){warmupEpoch++;warmupTimeout?.Dispose();warmupTimeout=null;if(warmupRendering!=null){CompositionTarget.Rendering-=warmupRendering;warmupRendering=null;}}
    private void PrepareFirstFrame()
    {
        CancelWarmup();long epoch=warmupEpoch;int frames=0;
        void PresentReady(){if(disposed||epoch!=warmupEpoch)return;
            CancelWarmup();
            if(!shown||disposed)return;
            needsPresent=false;
            if(!interactiveOpening){startProgress=progress;animationStart=DateTime.UtcNow;}
            PositionPanel();
            if(!interactiveOpening)slide.Start();
        }
        warmupRendering=(_,_)=>{int frame=++frames;if(frame<=2)TraceMemory("center CompositionTarget.Rendering frame "+frame);if(frame>=2){TraceMemory("center before PresentReady");PresentReady();TraceMemory("center after PresentReady");}};
        warmupTimeout=new OverlayTimer(dispatcher);warmupTimeout.IsRepeating=false;warmupTimeout.Interval=TimeSpan.FromMilliseconds(150);
        warmupTimeout.Tick+=WarmupFallback;
        void WarmupFallback(OverlayTimer sender,object args){if(needsPresent)PresentReady();}
        warmupTimeout.Start();
        CompositionTarget.Rendering+=warmupRendering;
        // Let XAML and the backdrop submit their initial surfaces while the entire
        // HWND is transparent. Never reveal the unpainted host on the first drag.
        ApplyWindowAlpha(0);Ui.Present(this);RaiseTopmost();
    }
    private double progress;
    private readonly List<FrameworkElement> revealItems=new();
    private void CollectRevealItems()
    {
        revealItems.Clear();
        void Visit(DependencyObject node){
            if(node is FrameworkElement element && (element is ButtonBase || element is GridViewItem || ReferenceEquals(element,time) || ReferenceEquals(element,date) || element.Tag is string tag && (tag=="MediaCard" || tag=="RevealSlider" || tag=="RevealLabel"))){revealItems.Add(element);return;}
            for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)Visit(VisualTreeHelper.GetChild(node,i));
        }
        Visit(root);
    }
    private void AnimateRevealItems(double amount)
    {
        for(int i=0;i<revealItems.Count;i++){
            var element=revealItems[i];
            double delay=.16*i/Math.Max(1,revealItems.Count-1);
            double t=Math.Clamp((amount-delay)/(1-delay),0,1), eased=t*t*(3-2*t);
            var visual=Microsoft.UI.Xaml.Hosting.ElementCompositionPreview.GetElementVisual(element);
            visual.CenterPoint=new((float)(element.ActualWidth/2),(float)(element.ActualHeight/2),0);
            float scale=(float)(.92+.08*eased);
            visual.Scale=new(scale,scale,1);visual.Opacity=(float)eased;
        }
    }
    private DateTime animationStart;
    private DateTime lastVolumeInput, lastBrightnessInput;
    private DateTime lastMediaInput;
    private uint? launcherPointer;
    private Microsoft.UI.Xaml.Input.Pointer? reorderPointer;
    private LauncherItem? reorderItem;
    private bool reordering;
    private string reorderDebug="";
    private LauncherItem[]? orderBeforeDrag;
    public event Action? Dismissed;
    public event Action? Shown;
    public event Action? Presented;
    public bool IsOpen => shown && !closing;
    static IEnumerable<ContentDialog> OpenDialogs(DependencyObject node){if(node is ContentDialog dialog)yield return dialog;for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)foreach(var child in OpenDialogs(VisualTreeHelper.GetChild(node,i)))yield return child;}
    Control? gamepadTarget;
    readonly Border navigationOutline=new(){IsHitTestVisible=false,BorderThickness=new Thickness(2),CornerRadius=new CornerRadius(12),HorizontalAlignment=HorizontalAlignment.Left,VerticalAlignment=VerticalAlignment.Top,Visibility=Visibility.Collapsed};
    IEnumerable<Control> NavigationTargets(DependencyObject node){
        if(node is UIElement u&&u.Visibility!=Visibility.Visible)yield break;
        if(node is Control c&&(c is ButtonBase or Slider or GridViewItem)&&c.IsEnabled&&c.ActualWidth>0&&c.ActualHeight>0){yield return c;yield break;}
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)foreach(var target in NavigationTargets(VisualTreeHelper.GetChild(node,i)))yield return target;
    }
    internal void NavigateGamepad(int direction,uint pressed,bool move,uint triggers){
        if(!IsOpen||!move&&pressed==0&&triggers==0)return;
        if(modal){if((pressed&0x2000)!=0){powerOptions?.Hide();foreach(var popup in VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot))foreach(var dialog in OpenDialogs(popup.Child))dialog.Hide();}return;}
        if((pressed&0x2000)!=0){if(editing)SetEditMode(false);else HidePanel();return;}
        if((pressed&0x100)!=0)_=Media("Previous");if((pressed&0x200)!=0)_=Media("Next");
        var targets=NavigationTargets(root).ToArray();if(targets.Length==0)return;
        if(gamepadTarget==null||!targets.Contains(gamepadTarget))gamepadTarget=targets[0];
        Windows.Foundation.Point Center(Control c)=>c.TransformToVisual(root).TransformPoint(new(c.ActualWidth/2,c.ActualHeight/2));
        if(move&&direction>=0){var origin=Center(gamepadTarget);double angle=direction*Math.PI/4,dx=Math.Sin(angle),dy=-Math.Cos(angle);
            gamepadTarget=targets.Where(c=>c!=gamepadTarget).Select(c=>{var p=Center(c);double x=p.X-origin.X,y=p.Y-origin.Y,along=x*dx+y*dy,across=Math.Abs(x*dy-y*dx);return(Target:c,Score:along>4&&across<along*2?along+across*3:double.MaxValue);}).Where(p=>p.Score<double.MaxValue).OrderBy(p=>p.Score).Select(p=>p.Target).FirstOrDefault()??gamepadTarget;
        }
        gamepadTarget.Focus(FocusState.Keyboard);gamepadTarget.StartBringIntoView();
        var point=gamepadTarget.TransformToVisual(viewport).TransformPoint(new());var end=gamepadTarget.TransformToVisual(viewport).TransformPoint(new(gamepadTarget.ActualWidth,gamepadTarget.ActualHeight));
        navigationOutline.Margin=new Thickness(point.X,point.Y,0,0);navigationOutline.Width=Math.Max(1,end.X-point.X);navigationOutline.Height=Math.Max(1,end.Y-point.Y);navigationOutline.BorderBrush=(Brush)Application.Current.Resources["AppAccentBrush"];navigationOutline.Visibility=Visibility.Visible;
        if(gamepadTarget is Slider slider&&(ReferenceEquals(slider,volume)||ReferenceEquals(slider,brightness)))slider.Value=Math.Clamp(slider.Value+((triggers&0x20000)!=0?2:0)-((triggers&0x10000)!=0?2:0),slider.Minimum,slider.Maximum);
        if((pressed&0x1000)!=0){
            if(gamepadTarget is GridViewItem item&&item.Content is LauncherItem launcher&&!editing)RunShortcut(()=>{if((launcher.Entry.Keys?.Count??0)>0)KeyboardInput.Tap(launcher.Entry.Keys!);else SystemControl.Launch(launcher.Target);});
            else if(Microsoft.UI.Xaml.Automation.Peers.FrameworkElementAutomationPeer.CreatePeerForElement(gamepadTarget)?.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke) is Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider invoke)invoke.Invoke();
        }
    }
    internal async Task CheckGamepadNavigationAsync(){
        ShowPanel(new Win32.POINT(500,400));await Task.Delay(600);
        NavigateGamepad(2,0,true,0);if(gamepadTarget==null||navigationOutline.Visibility!=Visibility.Visible)throw new InvalidOperationException("No gamepad focus");
        var targets=NavigationTargets(root).ToArray();if(new Control[]{volume,brightness,play}.Any(c=>c.IsEnabled&&!targets.Contains(c)))throw new InvalidOperationException("Missing enabled gamepad targets: "+string.Join(",",new Control[]{volume,brightness,play}.Select(c=>$"{c.GetType().Name}:{c.IsEnabled}/{targets.Contains(c)}")));
        for(int direction=0;direction<8;direction++)NavigateGamepad(direction,0,true,0);
        NavigateGamepad(-1,0x2000,false,0);if(IsOpen)throw new InvalidOperationException("B did not dismiss control center");await Task.Delay(350);
    }
    internal bool CanReleaseResources=>!shown&&!modal&&!refreshBusy&&!mediaBusy&&!volumeWrites.Busy&&!brightnessWrites.Busy&&!volumeWrites.Pending&&!brightnessWrites.Pending&&!nativeAudioBusy&&!nativeBrightnessBusy;
    internal bool IgnoreExternalDismissal { get; set; }
    private double revealOpacity=1;
    internal double ContentOpacity => revealOpacity;
    internal double ShadowOpacity => shadow?.Opacity ?? 0;
#if DEBUG
    internal void CheckCompactShadowPlacement(bool visible)=>shadow?.CheckCompactPlacement(Ui.Handle(this),visible);
#endif
    internal string BackdropDiagnostics => $"{(SystemBackdrop as PanelBackdrop)?.Diagnostics}; Open={IsOpen}; Progress={progress:F2}; Position={AppWindow.Position.X},{AppWindow.Position.Y}; Size={AppWindow.Size.Width},{AppWindow.Size.Height}; Layout={root.ActualWidth:F0},{root.ActualHeight:F0}; Items={WiredLauncherDeleteButtons}; Apps={apps.ActualWidth:F0},{apps.ActualHeight:F0}; Count={apps.Items.Count}; Container={apps.ContainerFromIndex(0)?.GetType().Name}";
    internal async Task CheckLazyPowerMenuAsync()
    {
        if(powerOptions!=null)throw new InvalidOperationException("Power menu created before demand");
        var menu=GetPowerOptions();
        if(menu.Items.Count!=5)throw new InvalidOperationException("Power menu item count");
        menu.ShowAt(powerButton,new FlyoutShowOptions{Placement=FlyoutPlacementMode.BottomEdgeAlignedLeft});
        for(int i=0;i<20&&!powerMenuVisible;i++)await Task.Delay(50);
        if(!powerMenuVisible||!modal||!menu.Items[1].IsEnabled)throw new InvalidOperationException("Power menu opening");
        menu.Hide();
        for(int i=0;i<20&&powerMenuVisible;i++)await Task.Delay(50);
        if(powerMenuVisible||modal)throw new InvalidOperationException("Power menu closing");
    }
    private MenuFlyout GetPowerOptions(){
        if(powerOptions!=null)return powerOptions;
        var menu=new MenuFlyout();
        foreach(string action in new[]{"锁定","睡眠","休眠","关机","重启"}){var item=new MenuFlyoutItem{Text=Localization.T(action)};item.Click+=(_,_)=>{if(!backend.ActionsAvailable)return;menu.Hide();modal=false;HidePanel();SystemPowerActions.Execute(action);};menu.Items.Add(item);}
        // IsPwrSuspendAllowed returns false on some modern-standby devices even
        // though SetSuspendState works. Keep sleep clickable and surface a real
        // error only if the power operation itself fails.
        menu.Opening+=(_,_)=>{menu.Items[1].IsEnabled=true;menu.Items[2].IsEnabled=SystemPowerActions.IsPwrHibernateAllowed();};
        menu.Opened+=(_,_)=>{powerMenuVisible=modal=true;if(outsideMonitor!=null)outsideMonitor.Suspended=true;powerOutside?.Dispose();powerOutside=new OutsideInteractionMonitor(Ui.Handle(this),_=>DispatcherQueue.TryEnqueue(()=>menu.Hide()),true);};
        menu.Closed+=(_,_)=>{powerMenuVisible=modal=false;powerOutside?.Dispose();powerOutside=null;if(outsideMonitor!=null)outsideMonitor.Suspended=false;};
        return powerOptions=menu;
    }
    public ControlCenterWindow(SettingsStore settings, SystemControl service,IControlCenterBackend? runtime=null,Task? openingSnapshot=null)
    {
        TraceMemory("center fields created");store = settings; system = service;firstOpeningSnapshot=openingSnapshot;firstOpeningSnapshotAt=Environment.TickCount64; backend=runtime??new LegacyControlCenterBackend(); dispatcher = DispatcherQueue; Title=TouchAssistant.Services.Localization.T("TouchToys · 控制中心");
        SystemBackdrop = new PanelBackdrop(store);fittedContent.Child=root;viewport.Children.Add(fittedContent);
        Content = viewport; viewport.Children.Add(panelOutline);viewport.Children.Add(navigationOutline); Ui.ConfigureOverlay(this,systemFrame:true);ApplyWindowAlpha(0);
        TraceMemory("center window backdrop and frame");var layout = new Grid { Padding = new Thickness(24, 22, 24, 16), RowSpacing = 8 };
#if DEBUG
        debugLayoutRoot=layout;
#endif
        layout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        layout.RowDefinitions.Add(new RowDefinition());
        layout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        layout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var content = new StackPanel { Spacing = 16 };
#if DEBUG
        debugContentStack=content;
#endif
        layout.Children.Add(content); root.Children.Add(layout);
        ApplyTheme(); themeSettings.ColorValuesChanged += ThemeChanged;
        Microsoft.Win32.SystemEvents.UserPreferenceChanged += PreferenceChanged;
        time.HorizontalAlignment = date.HorizontalAlignment = HorizontalAlignment.Center;
        time.FontFamily = new FontFamily("Segoe UI Variable Display"); time.FontWeight = Microsoft.UI.Text.FontWeights.Bold; time.TextAlignment = TextAlignment.Center;
        content.Children.Add(time); date.Margin = new Thickness(0, -18, 0, 6); content.Children.Add(date);
        var controls = new Grid { ColumnSpacing = 8 };
#if DEBUG
        debugControlsGrid=controls;
#endif
        controls.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) });
        controls.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var media = new Grid { Tag = "MediaCard", Padding = new Thickness(8), Height = 166, Background = Ui.Brush(255,255,255,230), CornerRadius = new CornerRadius(14) };
#if DEBUG
        debugMediaGrid=media;
#endif
        media.RowDefinitions.Add(new RowDefinition()); media.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        Grid.SetRowSpan(mediaArtwork,2);mediaArtwork.Opacity=.9;mediaArtwork.Margin=new Thickness(-8);media.Children.Add(mediaArtwork);var scrim=mediaScrim;Grid.SetRowSpan(scrim,2);media.Children.Add(scrim);
        media.SizeChanged+=(_,_)=>{var visual=Microsoft.UI.Xaml.Hosting.ElementCompositionPreview.GetElementVisual(media);var geometry=visual.Compositor.CreateRoundedRectangleGeometry();geometry.Size=new((float)media.ActualWidth,(float)media.ActualHeight);geometry.CornerRadius=new(14);visual.Clip=visual.Compositor.CreateGeometricClip(geometry);};
        mediaTitle.Foreground=Ui.Brush(255,255,255);mediaTitle.HorizontalAlignment = HorizontalAlignment.Center; mediaTitle.VerticalAlignment = VerticalAlignment.Center; mediaTitle.TextAlignment = TextAlignment.Center; mediaTitle.MaxLines = 3; mediaTitle.TextTrimming = TextTrimming.CharacterEllipsis; media.Children.Add(mediaTitle);
        var transport = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 3, HorizontalAlignment = HorizontalAlignment.Center };
        previousMedia=Ui.IconButton("\uE892", "上一首", () => _ = Media("Previous"), 48, () => _ = OpenSettings("ms-settings:sound"));transport.Children.Add(previousMedia);
        play = Ui.IconButton("\uE768", "播放 / 暂停", () => _ = Media("Toggle"), 48, () => _ = OpenSettings("ms-settings:sound")); transport.Children.Add(play);
        nextMedia=Ui.IconButton("\uE893", "下一首", () => _ = Media("Next"), 48, () => _ = OpenSettings("ms-settings:sound"));transport.Children.Add(nextMedia); Grid.SetRow(transport, 1); media.Children.Add(transport); controls.Children.Add(media);
        var switches = new Grid { ColumnSpacing = 8, RowSpacing = 8 };
#if DEBUG
        debugSwitchesGrid=switches;
#endif
        for (int i = 0; i < 4; i++) switches.ColumnDefinitions.Add(new ColumnDefinition());
        for (int i = 0; i < 3; i++) switches.RowDefinitions.Add(new RowDefinition { Height = new GridLength(50) });
        Grid.SetColumn(switches, 1); controls.Children.Add(switches);
        void Place(FrameworkElement element, int col, int row, int span = 1) { Grid.SetColumn(element, col); Grid.SetRow(element, row); Grid.SetRowSpan(element, span); switches.Children.Add(element); }
        wifi = Toggle(CenterState.Wifi,"\uE701", "Wi-Fi", async () => await system.ToggleRadioAsync(Windows.Devices.Radios.RadioKind.WiFi)); Place(wifi, 0, 0);
        bluetooth = Toggle(CenterState.Bluetooth,"\uE702", "蓝牙", async () => await system.ToggleRadioAsync(Windows.Devices.Radios.RadioKind.Bluetooth)); Place(bluetooth, 1, 0);
        energy = Toggle(CenterState.Energy,"\uE8BE", "始终使用节能模式", async () => { var result = await SystemSwitches.SetEnergySaverAsync(!system.EnergySaver); if (!result) systemNotice("系统未允许直接切换节能模式，请长按打开设置。"); }); Place(energy, 2, 0);
        flight = Toggle(CenterState.Flight,"\uE709", "飞行模式", system.ToggleFlightAsync); Place(flight, 3, 0);
        hotspot = Toggle(CenterState.Hotspot,"\uE88A", "移动热点", system.ToggleHotspotAsync); Place(hotspot, 0, 1);
        single = Toggle(CenterState.Single,"\uE1E3", "单击打开项目", () => { ShellPreferences.SingleClick = !ShellPreferences.SingleClick; return Task.CompletedTask; }); Place(single, 1, 1);
        powerButton=Ui.IconButton("\uE7E8","电源",()=>backend.Run(()=>GetPowerOptions().ShowAt(powerButton!,new Microsoft.UI.Xaml.Controls.Primitives.FlyoutShowOptions{Placement=Microsoft.UI.Xaml.Controls.Primitives.FlyoutPlacementMode.BottomEdgeAlignedLeft})),50,()=>_ = OpenSettings("ms-settings:powersleep"));Place(powerButton,0,2);
        rotation = Toggle(CenterState.Rotation,"\uE755", "旋转锁定", async () => { if (!await SystemSwitches.SetRotationLockAsync(!ShellPreferences.Rotation.Locked)) systemNotice("系统未接受旋转锁定更改，请长按打开显示设置。"); }); Place(rotation, 1, 2);
        volume = new Slider { Orientation = Orientation.Vertical, Minimum = 0, Maximum = 100, StepFrequency = 1, Height = 88, Width = 48, VerticalAlignment = VerticalAlignment.Top };
        brightness = new Slider { Orientation = Orientation.Vertical, Minimum = 0, Maximum = 100, StepFrequency = 1, Height = 88, Width = 48, VerticalAlignment = VerticalAlignment.Top };
        Place(SliderTile(brightness, brightnessIcon, "屏幕亮度"), 2, 1, 2); Place(SliderTile(volume, volumeIcon, "设备音量"), 3, 1, 2);
        content.Children.Add(controls);
        var jumps = new Grid { ColumnSpacing = 8, Margin = new Thickness(0, -8, 0, 0) };
#if DEBUG
        debugJumpsGrid=jumps;
#endif
        jumps.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) }); jumps.ColumnDefinitions.Add(new ColumnDefinition());
        var leftJumps = new Grid(); var rightJumps = new Grid { ColumnSpacing = 8 };
        for (int i = 0; i < 3; i++) leftJumps.ColumnDefinitions.Add(new ColumnDefinition());
        for (int i = 0; i < 4; i++) rightJumps.ColumnDefinitions.Add(new ColumnDefinition());
        jumps.Children.Add(leftJumps); Grid.SetColumn(rightJumps, 1); jumps.Children.Add(rightJumps);
        (string Glyph, string Name, Action Action)[] actions =
        {
            ("\uE8C6", "截图", () => SystemControl.SendKeys(new[] {0x5B,0x10,0x53})),
            ("\uEBC6", "投放", () => SystemControl.SendKeys(new[] {0x5B,0x4B})),
            ("\uE8EF", "计算器", () => SystemControl.Launch("calculator:")),
            ("\uE722", "相机", () => SystemControl.Launch("microsoft.windows.camera:")),
            ("\uE720", "录音", SystemControl.LaunchRecorder),
            ("\uE9D9", "任务管理器", () => SystemControl.Launch("taskmgr.exe")),
            ("\uE713", "系统设置", () => SystemControl.Launch("ms-settings:"))
        };
        stage = EdgeToggle("\uE90C", "左侧向内滑动", 0);
        var extras = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, HorizontalAlignment = HorizontalAlignment.Left };
        (string Glyph, string Name, Action Action)[] extraActions = { ("\uE7F4", "侧边任务列表", () => { }), ("\uE823", "闹钟", () => { _ = ClockLauncher.OpenAsync(); }), ("\uED14", "扫码", () => backend.ShowScanner()) };
        touchpadToggle=RuntimeOverlayToggle(2,"\uEFA5","切换 TT触摸板",()=>{backend.ToggleTouchpad();SyncTouchpadState();return Task.CompletedTask;});extras.Children.Add(touchpadToggle);
        extras.Children.Add(Ui.IconButton("\uE765", "系统触摸键盘", () => RunShortcut(()=>backend.ToggleTouchKeyboard()), 50,()=>OpenFeatureSettings("系统触摸键盘")));
        for (int i = 1; i < extraActions.Length; i++) { var item = extraActions[i]; extras.Children.Add(Ui.IconButton(item.Glyph, item.Name, () => RunShortcut(item.Action), 50,()=>OpenFeatureSettings(item.Name))); }
        for (int index = 0; index < actions.Length - 1; index++)
        {
            var a = actions[index];
            string? uri = a.Name switch { "截图" => "ms-settings:easeofaccess-keyboard", "投放" => "ms-settings:connecteddevices", "相机" => "ms-settings:camera", "录音" => "ms-settings:sound", "系统设置" => "ms-settings:", _ => null };
            var button = Ui.IconButton(a.Glyph, a.Name, () => RunShortcut(a.Action), index < 3 ? 48 : 50, uri == null ? null : () => _ = OpenSettings(uri));
            Grid.SetColumn(button, index < 3 ? index : index - 3);
            if (index < 3) { button.HorizontalAlignment = index == 0 ? HorizontalAlignment.Left : index == 2 ? HorizontalAlignment.Right : HorizontalAlignment.Center; leftJumps.Children.Add(button); } else rightJumps.Children.Add(button);
        }
        mute = Ui.IconButton("\uE74F", "一键静音", async () => { if(volumeDragging||volumeWrites.Busy||volumeWrites.Pending||nativeAudioBusy)return; if(backend.ActionsAvailable){system.ToggleMute(); ApplyCachedStates(CenterState.Audio);}else if(backend.AudioState is {} audio)await SetNativeAudioAsync(null,!audio.Muted); }, 50); Grid.SetColumn(mute, 3); rightJumps.Children.Add(mute);
        var appSettings = Ui.IconButton("\uE9E9", "应用设置", () => OpenAppSettings(), 50,()=>OpenFeatureSettings("应用设置"));
        topEdge = EdgeToggle("\uE90D", "右侧向内滑动", 3);
        upperEdge = EdgeToggle("\uE90E", "顶部向下滑动", 1, 4);
        if(upperEdge.Content is FrameworkElement upperIcon){upperIcon.RenderTransformOrigin=new(.5,.5);upperIcon.RenderTransform=new RotateTransform{Angle=180};}
        bottomEdge = EdgeToggle("\uE90E", "底部向上滑动", 2);
        extras.Children.Add(stage); extras.Children.Add(topEdge); extras.Children.Add(upperEdge); extras.Children.Add(bottomEdge);
        guardToggle=Toggle(CenterState.Guard,"\uF439","仅屏蔽关闭按钮的触摸操作",()=>{store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;store.Save();backend.FunctionState("防误触",store.Value.CloseGuardEnabled,"\uF439");return Task.CompletedTask;});extras.Children.Add(guardToggle);
        arkToggle=RuntimeOverlayToggle(1,"\uECA5","快捷方舟",()=>{ApplicationBindings.ArkOptions(store.Value).ArkEnabled=!ApplicationBindings.ArkOptions(store.Value).ArkEnabled;store.Save();return Task.CompletedTask;});extras.Children.Add(arkToggle);
        ballToggle=RuntimeOverlayToggle(0,"\uEA3A","触控圆点",()=>{store.Value.BallEnabled=!store.Value.BallEnabled;store.Save();return Task.CompletedTask;});extras.Children.Add(ballToggle);
        dialToggle=RuntimeDialToggle("\uE958","虚拟 Dial",async()=>{await backend.ToggleDialAsync();if(!disposed)SyncDialState();});extras.Children.Add(dialToggle);
        globalGestureToggle=Ui.IconButton("\uEBFC","全局手势",()=>{
            try{if(!backend.ActionsAvailable)return;store.Value.MultiTouch.Enabled=!store.Value.MultiTouch.Enabled;store.Save();}
            catch(Exception error){Diagnostics.Error(error,"ControlCenter.GlobalGestures");systemNotice(error.Message);}
            finally{SyncGlobalGestureState();}
        },50,()=>OpenFeatureSettings("全局手势"));extras.Children.Add(globalGestureToggle);
        gamepadToggle=RuntimeOverlayToggle(3,"\uECE9","切换摇杆和按钮",()=>{backend.ToggleGamepad();return Task.CompletedTask;});extras.Children.Add(gamepadToggle);
        if(!backend.ActionsAvailable){foreach(var b in new[]{touchpadToggle,gamepadToggle,arkToggle,ballToggle})b.IsEnabled=false;}
        extras.Children.Add(appSettings);
        extras.Children.Add(Ui.IconButton("\uE713", "系统设置", () => RunShortcut(() => SystemControl.Launch("ms-settings:")), 50));
        var aligned=new StackPanel{Spacing=8,Margin=new Thickness(0,-8,0,0)};
#if DEBUG
        debugAlignedStack=aligned;
#endif
        var items=extras.Children.Cast<FrameworkElement>().ToArray();extras.Children.Clear();
        for(int row=0;row<(items.Length+6)/7;row++){
            var line=new Grid{ColumnSpacing=8};line.ColumnDefinitions.Add(new(){Width=new GridLength(166)});line.ColumnDefinitions.Add(new());var left=new Grid();var right=new Grid{ColumnSpacing=8};for(int c=0;c<3;c++)left.ColumnDefinitions.Add(new());for(int c=0;c<4;c++)right.ColumnDefinitions.Add(new());line.Children.Add(left);Grid.SetColumn(right,1);line.Children.Add(right);
            for(int c=0;c<7&&row*7+c<items.Length;c++){int index=row*7+c;int col=c;var button=items[index];Grid.SetColumn(button,col<3?col:col-3);if(button is FrameworkElement element)element.HorizontalAlignment=col<3?(col==0?HorizontalAlignment.Left:col==2?HorizontalAlignment.Right:HorizontalAlignment.Center):HorizontalAlignment.Center;(col<3?left:right).Children.Add(button);}aligned.Children.Add(line);
        }
        content.Children.Add(jumps); content.Children.Add(aligned);
        var header = new Grid();
#if DEBUG
        debugLauncherHeader=header;
#endif
        header.ColumnDefinitions.Add(new ColumnDefinition()); header.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var launcherTitle = Ui.Text("快捷启动", 16); launcherTitle.Tag="RevealLabel"; launcherTitle.VerticalAlignment = VerticalAlignment.Center; header.Children.Add(launcherTitle); var add = Ui.IconButton("\uE109", "添加应用", async () => await AddApp(), 32); ((FontIcon)add.Content).FontSize = 16; add.Tag = "TransparentButton"; add.Background = Ui.Brush(0,0,0,0); Grid.SetColumn(add, 1); header.Children.Add(add); content.Children.Add(header);
        TraceMemory("center controls and buttons");launchers = new ObservableCollection<LauncherItem>(store.Value.Launchers.Select(x => new LauncherItem(x)));
        apps.ItemsSource = launchers; apps.IsItemClickEnabled = true; apps.IsSwipeEnabled=false; apps.SelectionMode = ListViewSelectionMode.None; apps.CanDragItems = false; apps.CanReorderItems = false; apps.AllowDrop = true;
        TraceMemory("center before launcher templates");apps.ItemsPanel = (ItemsPanelTemplate)XamlReader.Load("<ItemsPanelTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><ItemsWrapGrid Orientation='Horizontal' MaximumRowsOrColumns='5'/></ItemsPanelTemplate>");
        Ui.EnsureIconFontResource();
        apps.ItemTemplate = (DataTemplate)XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml'><Grid Width='68' Height='68' Background='Transparent' CornerRadius='13'><StackPanel VerticalAlignment='Center' Spacing='5'><Grid Height='30'><FontIcon Visibility='{Binding FallbackVisibility}' FontFamily='{StaticResource TouchToysIconFontFamily}' Glyph='{Binding FallbackGlyph}' FontSize='26'/><Image Source='{Binding Icon}' Width='30' Height='30'/></Grid><TextBlock Text='{Binding Name}' FontSize='10' TextAlignment='Center' TextTrimming='CharacterEllipsis' Margin='4,0'/></StackPanel><Border BorderBrush='{StaticResource AppAccentBrush}' BorderThickness='2' CornerRadius='13' IsHitTestVisible='False' Visibility='{Binding SelectionVisibility}'/><Button x:Name='DeleteLauncher' Visibility='{Binding DeleteVisibility}' HorizontalAlignment='Right' VerticalAlignment='Top' Width='32' Height='32' MinWidth='32' MinHeight='32' Padding='0' CornerRadius='16' Background='#E04848' Foreground='White' BorderThickness='0' AutomationProperties.Name='删除应用'><FontIcon FontFamily='{StaticResource TouchToysIconFontFamily}' Glyph='&#xE711;' FontSize='12'/></Button></Grid></DataTemplate>");
        TraceMemory("center after launcher templates");apps.ContainerContentChanging += (sender, e) =>
        {
            if (e.InRecycleQueue || e.Phase != 0) return;
            if (e.Item is LauncherItem item) _ = item.LoadIconAsync();
            WireLauncher(e.ItemContainer, e.Item as LauncherItem);
            e.RegisterUpdateCallback((_, updated) =>
            {
                WireLauncher(updated.ItemContainer, updated.Item as LauncherItem);
            });
        };
        apps.Loaded += (_, _) => WireVisibleLaunchers();
        ApplyLauncherSpacing();
        apps.SelectionChanged += (_, _) => UpdateSelection();
        apps.ItemClick += (_, e) => { if (!editing && shown && !closing) RunShortcut(() => { var item=(LauncherItem)e.ClickedItem; if((item.Entry.Keys?.Count??0)>0)KeyboardInput.Tap(item.Entry.Keys!); else SystemControl.Launch(item.Target); }); };
        apps.Holding += (_, e) => { if (backend.ActionsAvailable&&e.HoldingState == Microsoft.UI.Input.HoldingState.Started) { SetEditMode(true); SelectFromSource(e.OriginalSource);if(reorderPointer!=null&&reorderItem!=null){apps.CancelDirectManipulations();reordering=apps.CapturePointer(reorderPointer);reorderDebug+=$" hold capture={reordering} item={reorderItem?.Name};";} e.Handled = true; } };
        apps.AddHandler(UIElement.PointerMovedEvent,new PointerEventHandler((_,e)=>{
            if(!backend.ActionsAvailable||!reordering||reorderItem==null||reorderPointer?.PointerId!=e.Pointer.PointerId)return;
            var point=e.GetCurrentPoint(apps).Position;if(reorderDebug.Length<2500)reorderDebug+=$" move={point.X:F0},{point.Y:F0};";
            for(int i=0;i<launchers.Count;i++)if(apps.ContainerFromIndex(i) is FrameworkElement container){var p=container.TransformToVisual(apps).TransformPoint(new());if(point.X>=p.X&&point.X<p.X+container.ActualWidth&&point.Y>=p.Y&&point.Y<p.Y+container.ActualHeight){int from=launchers.IndexOf(reorderItem);if(from>=0&&from!=i){launchers.Move(from,i);apps.SelectedItem=reorderItem;}break;}}
            e.Handled=true;
        }),true);
        void FinishReorder(object sender,PointerRoutedEventArgs e){if(reorderPointer?.PointerId!=e.Pointer.PointerId)return;bool moved=reordering;reordering=false;reorderItem=null;reorderPointer=null;launcherPointer=null;apps.ReleasePointerCapture(e.Pointer);if(moved){DismissLauncherHint();SaveApps();e.Handled=true;}UpdateSelection();}
        apps.AddHandler(UIElement.PointerReleasedEvent,new PointerEventHandler(FinishReorder),true);
        apps.PointerCanceled+=FinishReorder;
        apps.PointerCaptureLost+=(_,e)=>{if(reordering){reorderDebug+=" lost;";FinishReorder(apps,e);}};
        apps.RightTapped += (_, e) => { if(!backend.ActionsAvailable)return;SetEditMode(true); SelectFromSource(e.OriginalSource); e.Handled = true; };
        apps.DragItemsStarting += (_, _) => orderBeforeDrag = launchers.ToArray();
        apps.DragItemsCompleted += (_, _) => { if (orderBeforeDrag != null && !orderBeforeDrag.SequenceEqual(launchers)) DismissLauncherHint(); orderBeforeDrag = null; SaveApps(); };
        launchers.CollectionChanged += (_, _) => {if(!reordering)SaveApps();};
        Grid.SetRow(apps, 1); layout.Children.Add(apps);
        ScrollViewer.SetVerticalScrollMode(apps, ScrollMode.Enabled); ScrollViewer.SetVerticalScrollBarVisibility(apps, ScrollBarVisibility.Auto);
        ScrollViewer.SetHorizontalScrollMode(apps, ScrollMode.Disabled);
        var footer = new StackPanel { Spacing = 4, Visibility=Visibility.Collapsed };
#if DEBUG
        debugFooterStack=footer;
#endif
        editHint.Opacity = .21; editHint.Visibility = store.Value.LauncherHintDismissed ? Visibility.Collapsed : Visibility.Visible; footer.Children.Add(editHint); status.Opacity = .6; footer.Children.Add(status); Grid.SetRow(footer, 3); layout.Children.Add(footer);
        root.Tapped += (_, e) =>
        {
            if (e.OriginalSource is Grid or StackPanel or ScrollViewer or Border)
            {
                if (AncestorIsInteractive(e.OriginalSource as DependencyObject)) return;
                if (editing) SetEditMode(false); else HidePanel();
            }
        };
        PanelDrag.Attach(root,()=>this.layout.Vertical,()=>this.layout.Vertical?Math.Sign(this.layout.OffY-this.layout.TargetY):Math.Sign(this.layout.OffX-this.layout.TargetX),()=>!editing&&!modal,
            ()=>{slide?.Stop();dragStart=progress;if(outsideMonitor!=null)outsideMonitor.Suspended=true;},
            distance=>{double span=this.layout.Vertical?Math.Abs(this.layout.OffY-this.layout.TargetY):Math.Abs(this.layout.OffX-this.layout.TargetX);progress=Math.Clamp(dragStart-Math.Max(0,distance)*panelDpi/Math.Max(1,span),0,1);PositionPanel();},
            (velocity,cancelled)=>{if(outsideMonitor!=null)outsideMonitor.Suspended=false;if(cancelled)EndGesture(1);else if(progress<.92)HidePanel();else EndGesture(1);});
        var queue = DispatcherQueue;
        poll = new OverlayTimer(queue); poll.IsRepeating=false; poll.Tick += (_, _) => { if(shown&&!closing&&!disposed){ApplyClock();ArmClock();} };
        slide = new OverlayTimer(queue); slide.Interval = TimeSpan.FromMilliseconds(16); slide.Tick += Animate;
        brightnessDelay = new OverlayTimer(queue);brightnessDelay.IsRepeating=false;brightnessDelay.Tick+=(_,_)=>ScheduleSlider(false);
        foregroundDelay = new OverlayTimer(queue); foregroundDelay.IsRepeating = false; foregroundDelay.Interval = TimeSpan.FromMilliseconds(150);
        foregroundDelay.Tick += (_, _) =>
        {
            var foreground = Win32.GetForegroundWindow(); Win32.GetWindowThreadProcessId(foreground, out uint pid);
            if (!IgnoreExternalDismissal && shown && !modal && foreground != 0 && pid != Environment.ProcessId){Diagnostics.Event("ControlCenter.Dismiss","Foreground changed");HidePanel();}
        };
        volumeDelay=new OverlayTimer(queue);volumeDelay.IsRepeating=false;volumeDelay.Tick+=(_,_)=>ScheduleSlider(true);
        volume.ValueChanged+=(_,e)=>{
            if((backend.ActionsAvailable||backend.AudioState!=null)&&shown&&!closing&&!disposed&&!syncing)QueueSlider(true,e.NewValue);
            string glyph=e.NewValue==0?"\uE74F":e.NewValue<50?"\uE993":"\uE767";if(volumeIcon.Glyph!=glyph)volumeIcon.Glyph=glyph;
        };
        brightness.ValueChanged+=(_,e)=>{
            string glyph=e.NewValue<34?"\uEC8A":e.NewValue<67?"\uE793":"\uE706";double size=e.NewValue<34?16:e.NewValue<67?19:22;
            if(brightnessIcon.Glyph!=glyph)brightnessIcon.Glyph=glyph;if(brightnessIcon.FontSize!=size)brightnessIcon.FontSize=size;
            if((backend.ActionsAvailable||backend.Brightness.HasValue)&&shown&&!closing&&!disposed&&!syncing)QueueSlider(false,e.NewValue);
        };
        lastSettingStates=ReadSettingStates();lastAppearance=CenterAppearance.Read(store.Value);
        system.PlaybackChanged += PlaybackUpdated;system.StateChanged+=StateUpdated;store.Replaced+=SettingsReplaced;store.Changed+=GestureSettingChanged;

        if(!backend.ActionsAvailable){play.IsEnabled=false;foreach(var button in transport.Children.OfType<Button>())button.IsEnabled=false;}
        void NativeActivation(object sender,WindowActivatedEventArgs e){
            // A click or an accessibility invoke can briefly transfer focus before
            // its Click handler runs. Reuse the original one-shot foreground check
            // instead of cancelling the native scope immediately on deactivation.
            foregroundDelay.Stop();
            if(e.WindowActivationState==WindowActivationState.Deactivated&&shown&&!closing&&!disposed&&!needsPresent&&!IgnoreExternalDismissal)
                foregroundDelay.Start();
        }
        if(!backend.ActionsAvailable)Activated+=NativeActivation;TraceMemory("center constructor finished");void WindowClosed(object sender,WindowEventArgs args) { Closed-=WindowClosed;if(!backend.ActionsAvailable)Activated-=NativeActivation;disposed = true;firstOpeningSnapshot=null;panelEpoch++;backend.CancelPending();CancelSliderPending();foregroundDelay.Dispose();powerOptions?.Hide();powerOptions=null;powerOutside?.Dispose();powerOutside=null; CancelWarmup(); themeSettings.ColorValuesChanged -= ThemeChanged; Microsoft.Win32.SystemEvents.UserPreferenceChanged -= PreferenceChanged; system.PlaybackChanged -= PlaybackUpdated;system.StateChanged-=StateUpdated;store.Replaced-=SettingsReplaced;store.Changed-=GestureSettingChanged; poll.Dispose(); slide.Dispose(); brightnessDelay.Dispose(); volumeDelay.Dispose(); RemoveHook();mediaArtwork.Source=null;shadow?.Hide();shadow?.Dispose();shadow=null;SystemBackdrop=null;Content=null;apps.ItemsSource=null;apps.ItemTemplate=null;apps.ItemsPanel=null;fittedContent.Child=null;viewport.Children.Clear();root.Children.Clear();Dismissed=null;Shown=null;Presented=null; } Closed+=WindowClosed;
    }
    private void ThemeChanged(Windows.UI.ViewManagement.UISettings sender, object args) => dispatcher.TryEnqueue(() => { if (!disposed){ApplyTheme();ApplyCachedStates();} });
    private void PreferenceChanged(object sender, Microsoft.Win32.UserPreferenceChangedEventArgs args) => dispatcher.TryEnqueue(() => {
        if(disposed)return;
        var category=args.Category;
        if(category is Microsoft.Win32.UserPreferenceCategory.Color or Microsoft.Win32.UserPreferenceCategory.VisualStyle or Microsoft.Win32.UserPreferenceCategory.Accessibility or Microsoft.Win32.UserPreferenceCategory.Window or Microsoft.Win32.UserPreferenceCategory.General){
            if(ApplyTheme(onlyIfChanged:true))ApplyCachedStates();
        }
        if(!shown||closing)return;
        // Shell preferences have no common typed state event. Reconcile only those
        // local controls on the broad settings notification, never WMI/audio/media.
        if(category is Microsoft.Win32.UserPreferenceCategory.General or Microsoft.Win32.UserPreferenceCategory.Mouse or Microsoft.Win32.UserPreferenceCategory.Window)
            ApplyCachedStates(CenterState.Single|CenterState.Rotation);
        if(category==Microsoft.Win32.UserPreferenceCategory.Locale)ApplyClock();
    });
    private (bool Dark,bool Transparent,PanelMaterial Material,Windows.UI.Color Accent,bool HighContrast)? appliedTheme;
    private bool ApplyTheme(bool onlyIfChanged=false)
    {
        using var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
        bool dark = store.Value.ColorModeFor("ControlCenter")==1||(store.Value.ColorModeFor("ControlCenter")!=2&&Convert.ToInt32(key?.GetValue(store.Value.MaterialFor("ControlCenter") is PanelMaterial.Mica or PanelMaterial.Solid?"AppsUseLightTheme":"SystemUsesLightTheme", 1)) == 0);
        bool transparent = Convert.ToInt32(key?.GetValue("EnableTransparency", 1)) != 0;
        var nextTheme=(dark,transparent,store.Value.MaterialFor("ControlCenter"),PanelPalette.Accent(store.Value,"ControlCenter"),new Windows.UI.ViewManagement.AccessibilitySettings().HighContrast);
        if(onlyIfChanged&&appliedTheme==nextTheme)return false;
        appliedTheme=nextTheme;
        PanelPalette.Apply(root,store.Value,"ControlCenter");viewport.RequestedTheme = root.RequestedTheme = dark ? ElementTheme.Dark : ElementTheme.Light;
        viewport.Background = store.Value.MaterialFor("ControlCenter")==PanelMaterial.Solid ? (dark ? Ui.Brush(32,32,32) : Ui.Brush(243,243,243)) : Ui.Brush(0,0,0,0);root.Background = transparent||store.Value.MaterialFor("ControlCenter")==PanelMaterial.Solid ? Ui.Brush(0,0,0,0) : dark ? Ui.Brush(32,32,32) : Ui.Brush(243,243,243);
        var hover=dark?Ui.Brush(255,255,255,38):Ui.Brush(0,0,0,20);
        Application.Current.Resources["ControlCenterHoverBrush"]=hover;root.Resources["ControlCenterHoverBrush"]=hover;root.Resources["GridViewItemBorderBrushPointerOver"]=Ui.Brush(0,0,0,0);
        foreach(var keyName in new[]{"ButtonBackgroundPointerOver","SubtleFillColorSecondaryBrush","ListViewItemBackgroundPointerOver","GridViewItemBackgroundPointerOver"})root.Resources[keyName]=hover;
        if (Content != null) ThemeChildren(root, dark);
        mediaTitle.Foreground=mediaArtwork.Source!=null?Ui.Brush(255,255,255):dark?Ui.Brush(255,255,255):Ui.Brush(30,36,44);
        (SystemBackdrop as PanelBackdrop)?.Refresh();
        return true;
    }
    private static ControlTemplate? unifiedButtonTemplate;
    private static ControlTemplate UnifiedButtonTemplate=>unifiedButtonTemplate??=(ControlTemplate)XamlReader.Load("<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='Button'><Grid><VisualStateManager.VisualStateGroups><VisualStateGroup x:Name='CommonStates'><VisualState x:Name='Normal'/><VisualState x:Name='PointerOver'><VisualState.Setters><Setter Target='Hover.Opacity' Value='1'/></VisualState.Setters></VisualState><VisualState x:Name='Pressed'><VisualState.Setters><Setter Target='Hover.Opacity' Value='0.6'/></VisualState.Setters></VisualState><VisualState x:Name='Disabled'><VisualState.Setters><Setter Target='Body.Opacity' Value='0.4'/></VisualState.Setters></VisualState></VisualStateGroup></VisualStateManager.VisualStateGroups><Border x:Name='Body' Background='{TemplateBinding Background}' BorderBrush='{TemplateBinding BorderBrush}' BorderThickness='{TemplateBinding BorderThickness}' CornerRadius='{TemplateBinding CornerRadius}'><ContentPresenter Content='{TemplateBinding Content}' ContentTemplate='{TemplateBinding ContentTemplate}' Padding='{TemplateBinding Padding}' HorizontalContentAlignment='{TemplateBinding HorizontalContentAlignment}' VerticalContentAlignment='{TemplateBinding VerticalContentAlignment}' Foreground='{TemplateBinding Foreground}'/></Border><Border x:Name='Hover' IsHitTestVisible='False' Opacity='0' CornerRadius='{TemplateBinding CornerRadius}' Background='{ThemeResource ControlCenterHoverBrush}'/></Grid></ControlTemplate>");
    private static void ThemeChildren(DependencyObject parent, bool dark)
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
        {
            var child = VisualTreeHelper.GetChild(parent, i);
            if(child is Border{Tag:"MediaScrim"} scrim)scrim.Background=Ui.Brush(10,10,14,175);
            if (child is Grid { Tag: "MediaCard" } card) card.Background = dark ? Ui.Brush(65,65,65,230) : Ui.Brush(255,255,255,230);
            if(child is Button hoverButton)hoverButton.Template=UnifiedButtonTemplate;
            if (child is Button button && button.Content is FontIcon) { button.Background = Equals(button.Tag, "TransparentButton") ? Ui.Brush(0,0,0,0) : dark ? Ui.Brush(65,65,65,230) : Ui.Brush(255,255,255,230); button.Foreground = dark ? Ui.Brush(255,255,255) : Ui.Brush(30,36,44); }
            ThemeChildren(child, dark);
        }
    }
    private static bool AncestorIsInteractive(DependencyObject? source)
    {
        while (source != null) { if (source is Button or Slider or GridViewItem) return true; source = VisualTreeHelper.GetParent(source); }
        return false;
    }
    private void SelectFromSource(object source)
    {
        if (source is FrameworkElement element && element.DataContext is LauncherItem entry) apps.SelectedItem = entry;
    }
    private double? appliedLauncherSpacing;
    private void ApplyLauncherSpacing(){double spacing=store.Value.LauncherSpacing;if(appliedLauncherSpacing==spacing)return;apps.ItemContainerStyle=(Style)XamlReader.Load(string.Format(CultureInfo.InvariantCulture,"<Style xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' TargetType='GridViewItem'><Setter Property='Margin' Value='0,0,{0},{0}'/><Setter Property='Padding' Value='0'/><Setter Property='CornerRadius' Value='13'/><Setter Property='MinWidth' Value='68'/><Setter Property='MinHeight' Value='68'/></Style>",spacing));appliedLauncherSpacing=spacing;}
    private void SetEditMode(bool value)
    {
        if(value&&!backend.ActionsAvailable)return;
        editing = value; apps.SelectionMode = value ? ListViewSelectionMode.Single : ListViewSelectionMode.None; apps.CanDragItems = apps.CanReorderItems = false;
        void Scrolling(DependencyObject node){if(node is ScrollViewer viewer){viewer.VerticalScrollMode=value?ScrollMode.Disabled:ScrollMode.Enabled;if(value)viewer.CancelDirectManipulations();}for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)Scrolling(VisualTreeHelper.GetChild(node,i));}
        Scrolling(apps);
        foreach (var item in launchers) item.SetEditing(value);
        UpdateSelection();
        editHint.Text = TouchAssistant.Services.Localization.T(value ? "编辑中 · 拖动排序，点击右上角删除；点击空白处完成" : "长按应用可排序或删除"); SaveApps();
    }
    private void UpdateSelection() { foreach (var item in launchers) { item.SetHover(false); item.SetPressed(false); item.SetSelected(editing && ReferenceEquals(apps.SelectedItem, item)); } }
    private void WireVisibleLaunchers()
    {
        foreach (var item in launchers) if (apps.ContainerFromItem(item) is SelectorItem container) WireLauncher(container, item);
    }
    private void WireLauncher(SelectorItem container, LauncherItem? item)
    {
        if (item == null) return;
        bool rebuilt=container.ApplyTemplate();
        if (container.ContentTemplateRoot is not FrameworkElement element || element.FindName("DeleteLauncher") is not Button remove) return;
        if (ReferenceEquals(remove.Tag, item)){if(rebuilt)ConfigureSelectionPresenter(container);return;}
        ConfigureSelectionPresenter(container);
        element.PointerEntered -= LauncherEntered; element.PointerEntered += LauncherEntered;
        element.PointerExited -= LauncherExited; element.PointerExited += LauncherExited;
        element.PointerPressed -= LauncherPressed; element.PointerPressed += LauncherPressed;
        element.PointerReleased -= LauncherReleased; element.PointerReleased += LauncherReleased;
        element.PointerCanceled -= LauncherReleased; element.PointerCanceled += LauncherReleased;
        element.PointerCaptureLost -= LauncherReleased; element.PointerCaptureLost += LauncherReleased;
        remove.Tag = item; remove.Click -= DeleteLauncher; remove.Click += DeleteLauncher;
    }
    private static void ConfigureSelectionPresenter(DependencyObject parent)
    {
        if (parent is Microsoft.UI.Xaml.Controls.Primitives.ListViewItemPresenter presenter)
        {
            presenter.SelectedBorderThickness = new Thickness(0);
            presenter.SelectionCheckMarkVisualEnabled = false;
            presenter.PointerOverBackground = presenter.PressedBackground = Ui.Brush(0, 0, 0, 0);
            presenter.SelectedBackground = presenter.SelectedPointerOverBackground = presenter.SelectedPressedBackground = Ui.Brush(0, 0, 0, 0);
        }
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++) ConfigureSelectionPresenter(VisualTreeHelper.GetChild(parent, i));
    }
    private void HighlightLauncher(LauncherItem active, bool pressed) { foreach (var item in launchers) { item.SetSelected(false); item.SetHover(!pressed && ReferenceEquals(item, active)); item.SetPressed(pressed && ReferenceEquals(item, active)); } }
    private void LauncherEntered(object sender, PointerRoutedEventArgs e) { if (launcherPointer == null && e.Pointer.PointerDeviceType == Microsoft.UI.Input.PointerDeviceType.Mouse && sender is FrameworkElement { DataContext: LauncherItem item }) HighlightLauncher(item, false); }
    private void LauncherExited(object sender, PointerRoutedEventArgs e) { if (sender is FrameworkElement { DataContext: LauncherItem item }) { item.SetHover(false); item.SetPressed(false); } }
    private void LauncherPressed(object sender, PointerRoutedEventArgs e) { if (launcherPointer != null) return; if (sender is FrameworkElement { DataContext: LauncherItem item }) { reorderDebug="pressed;";launcherPointer = e.Pointer.PointerId;reorderPointer=e.Pointer;reorderItem=item; HighlightLauncher(item, true);if(editing){apps.CancelDirectManipulations();reordering=apps.CapturePointer(e.Pointer);e.Handled=true;} } }
    private void LauncherReleased(object sender, PointerRoutedEventArgs e) { if (launcherPointer != e.Pointer.PointerId) return; launcherPointer = null; UpdateSelection(); }
    private void DismissLauncherHint() { if(!backend.ActionsAvailable)return;editHint.Visibility=Visibility.Collapsed;if(store.Value.LauncherHintDismissed)return;store.Value.LauncherHintDismissed=true;SaveApps(force:true); }
    private void DeleteLauncher(object sender, RoutedEventArgs e) { if (editing && sender is FrameworkElement { Tag: LauncherItem item }) { launchers.Remove(item); DismissLauncherHint(); } }
    internal int WiredLauncherDeleteButtons => launchers.Count(item => apps.ContainerFromItem(item) is GridViewItem container && container.ContentTemplateRoot is FrameworkElement element && element.FindName("DeleteLauncher") is Button button && ReferenceEquals(button.Tag, item));
    internal int LoadedLauncherIcons => launchers.Count(item => item.Icon != null);
    internal bool UsesContinuousScrolling => ReferenceEquals(apps.ItemsSource, launchers) && ScrollViewer.GetVerticalScrollMode(apps) == ScrollMode.Enabled;
    internal void CheckLauncherHighlight()
    {
        if (launchers.Count < 2) throw new InvalidOperationException("快捷启动测试项不足。");
        HighlightLauncher(launchers[0], false); HighlightLauncher(launchers[1], true);
        if (launchers.Count(item => item.SelectionVisibility == Visibility.Visible) != 1 || launchers[1].SelectionVisibility != Visibility.Visible) throw new InvalidOperationException("快捷启动出现多个活动描边。");
        UpdateSelection();
        if (launchers.Any(item => item.SelectionVisibility == Visibility.Visible)) throw new InvalidOperationException("触摸结束后残留活动描边。");
    }
    internal async Task CheckBatchPickerAsync()
    {
        System.Collections.Generic.IEnumerable<T> Find<T>(DependencyObject node) where T:DependencyObject{if(node is T item)yield return item;for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)foreach(var child in Find<T>(VisualTreeHelper.GetChild(node,i)))yield return child;}
        var pick=Ui.PickLaunchersAsync(root.XamlRoot,this);ContentDialog? dialog=null;ListView? list=null;
        for(int i=0;i<150;i++){await Task.Delay(100);dialog=VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot).SelectMany(p=>Find<ContentDialog>(p.Child)).FirstOrDefault()??Find<ContentDialog>((DependencyObject)root.XamlRoot.Content).FirstOrDefault();if(dialog!=null){list=Find<ListView>(dialog).FirstOrDefault();if(list?.Items.Count>=2)break;}}
        if(dialog==null||list==null||list.Items.Count<2)throw new InvalidOperationException("多选应用列表没有加载。");
        try{list.SelectedItems.Add(list.Items[0]);list.SelectedItems.Add(list.Items[1]);var search=Find<TextBox>(dialog).Single(t=>t.PlaceholderText=="搜索已安装应用");search.Text="__no_matching_fixture__";search.Text="";if(list.SelectedItems.Count!=2)throw new InvalidOperationException("搜索丢失多选状态。");dialog.UpdateLayout();var button=Find<Button>(dialog).Single(b=>Equals(b.Content,"添加（2）"));var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(button);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();var selected=await pick;if(selected.Count!=2)throw new InvalidOperationException("没有批量返回两个应用。");}
        finally{dialog.Hide();}
    }
    internal async Task CheckV087LaunchersAsync()
    {
        if(launchers.Count<2)throw new InvalidOperationException("需要两个快捷启动测试项。");
        SetEditMode(false);root.UpdateLayout();WireVisibleLaunchers();var original=launchers.ToArray();
        Win32.POINT Point(int i){var item=(FrameworkElement)apps.ContainerFromIndex(i);var p=item.TransformToVisual(viewport).TransformPoint(new(item.ActualWidth/2,item.ActualHeight/2));Win32.GetWindowRect(Ui.Handle(this),out var rect);return new(rect.Left+(int)(p.X*panelDpi),rect.Top+(int)(p.Y*panelDpi));}
        try{await TouchSmoke.Swipe(Point(0),Point(1),900);await Task.Delay(120);if(ReferenceEquals(launchers[0],original[0]))throw new InvalidOperationException($"长按当前手指没有完成排序，Editing={editing},Reordering={reordering},Pointer={launcherPointer},Trace={reorderDebug}");if(store.Value.Launchers[0]!=launchers[0].Entry)throw new InvalidOperationException("排序未保存。");}
        finally{reordering=false;reorderPointer=null;reorderItem=null;launcherPointer=null;SetEditMode(false);launchers.Clear();foreach(var item in original)launchers.Add(item);}
    }
    internal async Task CheckThemeChangesAsync()
    {
        for (int i = 0; i < 8; i++)
        {
            root.RequestedTheme = i % 2 == 0 ? ElementTheme.Light : ElementTheme.Dark;
            await Task.Delay(60);
            (SystemBackdrop as PanelBackdrop)?.Refresh();
        }
        ApplyTheme();
    }
    internal async Task CheckLauncherScrollingAsync()
    {
        var original = launchers.ToArray();
        try
        {
            for (int i = 0; i < 32; i++) launchers.Add(new LauncherItem(new LauncherEntry { Name = "滚动测试 " + i, Target = "notepad.exe" }));
            apps.UpdateLayout(); await Task.Delay(150);
            ScrollViewer? FindScroller(DependencyObject node)
            {
                if (node is ScrollViewer value) return value;
                for (int i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++) { var found = FindScroller(VisualTreeHelper.GetChild(node, i)); if (found != null) return found; }
                return null;
            }
            var scroller = FindScroller(apps) ?? throw new InvalidOperationException("快捷启动滚动容器缺失。");
            double headerY = time.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point()).Y;
            if (scroller.ScrollableHeight <= 0) throw new InvalidOperationException("快捷启动未产生独立滚动范围。");
            scroller.ChangeView(null, scroller.ScrollableHeight, null, true); await Task.Delay(150);
            if (scroller.VerticalOffset <= 0 || Math.Abs(time.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point()).Y - headerY) > .1) throw new InvalidOperationException("快捷启动滚动或固定控制区检查失败。");
            scroller.ChangeView(null, 0, null, true);
        }
        finally { launchers.Clear(); foreach (var item in original) launchers.Add(item); }
    }
    private bool importingLaunchers;
    private Core.OrderedWriteGate launcherWrites;
    private void SettingsReplaced()
    {
        importingLaunchers=true;launcherWrites.Committed();
        try{apps.ReleasePointerCaptures();reordering=false;reorderItem=null;reorderPointer=null;launcherPointer=null;launchers.Clear();foreach(var entry in store.Value.Launchers)launchers.Add(new LauncherItem(entry));SetEditMode(false);ApplyLauncherSpacing();ApplyCachedStates();}
        finally{importingLaunchers=false;}
    }
    private void SaveApps(bool force=false)
    {
        if(importingLaunchers||!backend.ActionsAvailable||!launcherWrites.NeedsWrite(launchers,store.Value.Launchers,static item=>item.Entry,force))return;
        launcherWrites.Begin();
        store.Value.Launchers=launchers.Select(static item=>item.Entry).ToList();
        store.Save();
        launcherWrites.Committed();
    }
    private async Task AddApp()
    {
        if(!backend.ActionsAvailable)return;
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        modal = true; if (outsideMonitor != null) outsideMonitor.Suspended = true;
        try
        {
            var name=new TextBox{Header=Localization.T("名称"),PlaceholderText=Localization.T("例如：截图、返回桌面")};
            var icon=new TextBox{Header=Localization.T("图标字符"),PlaceholderText=Localization.T("可从系统图标字体选择")};
            var iconPair=new StackPanel{Orientation=Orientation.Horizontal,Spacing=12};iconPair.Children.Add(icon);
            var iconFont=new ComboBox{Header=Localization.T("系统图标字体"),ItemsSource=SystemIconFont.Choices,SelectedIndex=0,MinWidth=200};
            var iconCode=new TextBox{Header=Localization.T("Unicode 编码"),PlaceholderText="E90C",Width=150};
            var iconRange=new ComboBox{Header=Localization.T("字符范围"),ItemsSource=Enumerable.Range(0,25).Select(i=>$"{0xE000+i*256:X4}–{0xE0FF+i*256:X4}").ToArray(),SelectedIndex=9,MinWidth=200};
            var iconWrap=new WrapPanel{HorizontalSpacing=2,VerticalSpacing=2,HorizontalAlignment=HorizontalAlignment.Left,Width=600};
            void FillIcons(){iconWrap.Children.Clear();string font=iconFont.SelectedItem as string??SystemIconFont.Default;for(int i=0;i<256;i++){int value=0xE000+Math.Max(0,iconRange.SelectedIndex)*256+i;var tile=new FontIcon{Glyph=char.ConvertFromUtf32(value),FontFamily=new FontFamily(font),FontSize=22,Width=36,Height=36,Tag=value};var button=new Button{Content=tile,Width=38,Height=38,MinWidth=38,MinHeight=38,Padding=new Thickness(0),CornerRadius=new CornerRadius(6)};ToolTipService.SetToolTip(button,$"U+{value:X4}");button.Click+=(_,_)=>{icon.Text=char.ConvertFromUtf32(value);iconCode.Text=value.ToString("X4");};iconWrap.Children.Add(button);}}
            iconFont.SelectionChanged+=(_,_)=>FillIcons();iconRange.SelectionChanged+=(_,_)=>FillIcons();FillIcons();
            iconCode.TextChanged+=(_,_)=>{var text=iconCode.Text.Trim().Replace("U+","",StringComparison.OrdinalIgnoreCase);if(int.TryParse(text,NumberStyles.HexNumber,null,out int value)&&value>=0x20&&value<=0xFFFF&&!(value>=0xD800&&value<=0xDFFF))icon.Text=((char)value).ToString();};
            var iconBody=new StackPanel{Spacing=8};var iconTop=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};iconTop.Children.Add(iconFont);iconTop.Children.Add(iconCode);iconTop.Children.Add(iconRange);iconBody.Children.Add(iconTop);iconBody.Children.Add(new ScrollViewer{Content=iconWrap,MaxHeight=230,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Auto});
            var iconBrowser=new Expander{Header=Localization.T("从系统图标字体选择"),Content=iconBody,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};
            var type=new ComboBox{Header=Localization.T("添加类型"),ItemsSource=new[]{Localization.T("启动应用"),Localization.T("自定义键")},SelectedIndex=0,MinWidth=180};
            var keys=new List<int>();
            var keyBox=new TextBox{Header=Localization.T("快捷键"),IsReadOnly=true,PlaceholderText=Localization.T("点击后按下组合键")};
            void AddKey(int key){key=KeyCatalog.Normalize(key);if(!keys.Contains(key))keys.Add(key);keyBox.Text=KeyCatalog.Format(keys);}
            keyBox.PreviewKeyDown+=(_,e)=>{if(e.Key==Windows.System.VirtualKey.Tab)return;AddKey((int)e.Key);e.Handled=true;};
            var target=new TextBox{Header=Localization.T("应用路径"),PlaceholderText=Localization.T("EXE 路径 / UWP AUMID / URI")};
            var appSearch=new TextBox{PlaceholderText=Localization.T("搜索已安装应用"),MinHeight=40};
            var appList=new ListView{Height=180,SelectionMode=ListViewSelectionMode.Single};
            Ui.EnsureIconFontResource();
            appList.ItemTemplate=(DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><Grid Height='44' ColumnSpacing='10'><Grid.ColumnDefinitions><ColumnDefinition Width='34'/><ColumnDefinition Width='*'/></Grid.ColumnDefinitions><Grid><FontIcon Visibility='{Binding FallbackVisibility}' Glyph='{Binding FallbackGlyph}' FontFamily='{StaticResource TouchToysIconFontFamily}' FontSize='22'/><Image Source='{Binding Icon}' Width='28' Height='28'/></Grid><TextBlock Grid.Column='1' Text='{Binding Name}' VerticalAlignment='Center' TextTrimming='CharacterEllipsis'/></Grid></DataTemplate>");
            appList.ContainerContentChanging+=(sender,e)=>{if(!e.InRecycleQueue&&e.Item is LauncherItem item)_=item.LoadIconAsync();};
            var appItems=new List<LauncherItem>();
            void FilterApps(){appList.ItemsSource=appItems.Where(x=>string.IsNullOrWhiteSpace(appSearch.Text)||x.Name.Contains(appSearch.Text,StringComparison.CurrentCultureIgnoreCase)||x.Target.Contains(appSearch.Text,StringComparison.OrdinalIgnoreCase)).ToList();}
            appSearch.TextChanged+=(_,_)=>FilterApps();
            appList.SelectionChanged+=(_,_)=>{if(appList.SelectedItem is LauncherItem item){target.Text=item.Target;if(string.IsNullOrWhiteSpace(name.Text))name.Text=item.Name;}};
            _=LoadInstalledApps();
            async System.Threading.Tasks.Task LoadInstalledApps(){using var loading=Ui.EnterHostWork();if(loading==null)return;try{var apps=await InstalledApps.LoadAsync();if(Ui.HostExitStarted)return;appItems.AddRange(apps.Select(x=>new LauncherItem(x)));FilterApps();}catch{if(Ui.HostExitStarted)return;appSearch.PlaceholderText=Localization.T("应用列表不可用，请直接填写路径");}}
            var appPanel=new StackPanel{Spacing=10};appPanel.Children.Add(appSearch);appPanel.Children.Add(appList);appPanel.Children.Add(target);appPanel.Children.Add(Ui.Button(Localization.T("浏览 EXE…"),async()=>{var file=await TouchFilePicker.Pick(this,Localization.T("选择应用程序"),".exe");if(string.IsNullOrWhiteSpace(file)||Ui.HostExitStarted)return;target.Text=file;if(string.IsNullOrWhiteSpace(name.Text))name.Text=System.IO.Path.GetFileNameWithoutExtension(file);}));
            var keyActions=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
            keyActions.Children.Add(Ui.Button(Localization.T("清空快捷键"),()=>{keys.Clear();keyBox.Text="";}));
            var simulatedKeyboard=SettingsWindow.SimulatedKeyboard(AddKey);simulatedKeyboard.Measure(new Windows.Foundation.Size(double.PositiveInfinity,double.PositiveInfinity));double keyboardWidth=simulatedKeyboard.DesiredSize.Width;
            var extras=new WrapPanel{HorizontalSpacing=4,VerticalSpacing=4,HorizontalAlignment=HorizontalAlignment.Left,Width=Math.Max(720,keyboardWidth)};
            foreach(var special in KeyCatalog.Special){var button=new Button{Content=new TextBlock{Text=Localization.T(special.Name),FontSize=10,TextTrimming=TextTrimming.CharacterEllipsis},Width=74,Height=32,MinHeight=32,Padding=new Thickness(4,0,4,0),CornerRadius=new CornerRadius(6)};button.Click+=(_,_)=>AddKey(special.Code);extras.Children.Add(button);}
            var keyboardBody=new StackPanel{Spacing=6,HorizontalAlignment=HorizontalAlignment.Left,MinWidth=extras.Width};keyboardBody.Children.Add(new TextBlock{Text=Localization.T("额外功能键"),FontSize=12});keyboardBody.Children.Add(extras);keyboardBody.Children.Add(simulatedKeyboard);
            // Keep the entire keyboard in the scroll extent, and enable touch panning
            // explicitly: showing a horizontal scrollbar does not enable ScrollMode.
            var keyPanel=new StackPanel{Spacing=10};keyPanel.Children.Add(keyBox);keyPanel.Children.Add(keyActions);keyPanel.Children.Add(new ScrollViewer{Content=keyboardBody,MaxHeight=420,HorizontalScrollMode=ScrollMode.Enabled,VerticalScrollMode=ScrollMode.Enabled,HorizontalScrollBarVisibility=ScrollBarVisibility.Visible,VerticalScrollBarVisibility=ScrollBarVisibility.Auto});
            type.SelectionChanged+=(_,_)=>{appPanel.Visibility=type.SelectedIndex==0?Visibility.Visible:Visibility.Collapsed;keyPanel.Visibility=type.SelectedIndex==1?Visibility.Visible:Visibility.Collapsed;};
            appPanel.Visibility=Visibility.Visible;keyPanel.Visibility=Visibility.Collapsed;
            var panel=new StackPanel{Spacing=12};
            panel.Children.Add(name);panel.Children.Add(iconPair);panel.Children.Add(iconBrowser);panel.Children.Add(type);panel.Children.Add(appPanel);panel.Children.Add(keyPanel);
            panel.Children.Add(Ui.Description(Localization.T("选择应用或自定义键；快捷键按组合键顺序触发。名称和图标会显示在快捷启动中。"),12));
            var dialog=new ContentDialog{XamlRoot=root.XamlRoot,Title=Localization.T("添加快捷按钮"),PrimaryButtonText=Localization.T("添加"),CloseButtonText=Localization.T("取消"),DefaultButton=ContentDialogButton.Primary,MaxWidth=920,Content=new ScrollViewer{Content=panel,Margin=new Thickness(0,0,3,0),MaxHeight=700,HorizontalScrollMode=ScrollMode.Disabled,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Auto}};
            if(await Ui.ShowContentDialogAsync(dialog)!=ContentDialogResult.Primary||Ui.HostExitStarted)return;
            var isShortcut=type.SelectedIndex==1;
            var entry=new LauncherEntry{Name=string.IsNullOrWhiteSpace(name.Text)?(isShortcut?KeyCatalog.Format(keys):System.IO.Path.GetFileNameWithoutExtension(target.Text)):name.Text.Trim(),Target=isShortcut?"":target.Text.Trim(),IconGlyph=icon.Text.Trim(),Keys=isShortcut?new(keys):new()};
            if(isShortcut?entry.Keys.Count==0:string.IsNullOrWhiteSpace(entry.Target)){backend.Report(Localization.T(isShortcut?"请按下快捷键。":"请选择应用。"));return;}
            var item=new LauncherItem(entry);item.SetEditing(editing);launchers.Add(item);_=item.LoadIconAsync();
        }
        finally { modal = false; if (outsideMonitor != null) outsideMonitor.Suspended = false; }
    }
    private void PlaybackUpdated() => dispatcher.TryEnqueue(() => { if (!disposed&&shown&&!mediaBusy) ((FontIcon)play.Content).Glyph = (backend.ActionsAvailable?system.IsPlaying:(backend.MediaCapabilities&8)!=0) ? "\uE769" : "\uE768"; });
    private async Task Media(string operation)
    {
        if(mediaBusy||disposed||!shown||closing)return;
        if(!backend.ActionsAvailable){
            int capability=operation=="Previous"?1:operation=="Toggle"?2:4;
            if((backend.MediaCapabilities&capability)==0)return;
            mediaBusy=true;UpdateNativeMediaButtons();
            try{await backend.ExecuteMediaAsync(operation);}
            catch(OperationCanceledException){}
            finally{mediaBusy=false;if(!disposed&&shown&&!closing)ApplyCachedStates(CenterState.Media);}
            return;
        }
        mediaBusy = true; lastMediaInput = DateTime.UtcNow; string previous = ((FontIcon)play.Content).Glyph;
        if (operation == "Toggle") ((FontIcon)play.Content).Glyph = previous == "\uE768" ? "\uE769" : "\uE768";
        try { if (!await system.MediaAsync(operation)) ((FontIcon)play.Content).Glyph = previous; }
        finally { mediaBusy = false; }
        // PlaybackInfoChanged reconciles the optimistic icon; no WMI/device refresh on this path.
    }
    private void UpdateNativeMediaButtons(){
        if(backend.ActionsAvailable||disposed)return;
        var caps=backend.MediaCapabilities;
        previousMedia.IsEnabled=!mediaBusy&&(caps&1)!=0;
        play.IsEnabled=!mediaBusy&&(caps&2)!=0;
        nextMedia.IsEnabled=!mediaBusy&&(caps&4)!=0;
    }
    private bool EdgeOn(params int[] indices)=>store.Value.IsEdgeGroupEnabled(indices);
    private Button EdgeToggle(string glyph,string name,params int[] indices)=>Toggle(indices[0] switch {0=>CenterState.Stage,3=>CenterState.Top,1=>CenterState.Upper,2=>CenterState.Bottom,_=>CenterState.None},glyph,name,()=>{
        bool enable=!EdgeOn(indices);store.Value.SetEdgeGroupEnabled(enable,indices);
        store.Save();backend.FunctionState(name,enable,glyph);return Task.CompletedTask;
    });
    private void OpenAppSettings(string? feature=null){
        if(backend.ActionsAvailable)RunShortcut(()=>backend.OpenSettings(feature));
        else if(shown&&!closing&&!disposed)backend.OpenSettings(feature);
    }
    private void OpenFeatureSettings(string feature)=>OpenAppSettings(feature);
    private bool runtimeCommandBusy;
    private Button RuntimeOverlayToggle(int component,string glyph,string name,Func<Task> legacyAction){
        var area=component switch {0=>CenterState.Ball,1=>CenterState.Ark,2=>CenterState.Touchpad,3=>CenterState.Gamepad,_=>CenterState.None};
        if(backend.ActionsAvailable)return Toggle(area,glyph,name,legacyAction);
        var button=Ui.IconButton(glyph,name,async()=>{
            if(disposed||runtimeCommandBusy||!backend.OverlayEnabled(component).HasValue)return;
            runtimeCommandBusy=true;UpdateRuntimeAvailability();
            try{await backend.ToggleOverlayAsync(component);if(!disposed)ApplyCachedStates(area);}
            catch(Exception error){systemNotice(error.Message);}
            finally{runtimeCommandBusy=false;if(!disposed)UpdateRuntimeAvailability();}
        },50);
        button.IsEnabled=false;return button;
    }
    private void UpdateRuntimeAvailability(){
        if(backend.ActionsAvailable||disposed)return;
        dialToggle.IsEnabled=!runtimeCommandBusy&&backend.DialAvailable;
        var buttons=new[]{ballToggle,arkToggle,touchpadToggle!,gamepadToggle!};
        for(int i=0;i<buttons.Length;i++){
            var available=backend.OverlayEnabled(i).HasValue;
            buttons[i].IsEnabled=!runtimeCommandBusy&&available;
            ToolTipService.SetToolTip(buttons[i],available?
                "Native component enabled state; changes use acknowledged settings commits.":
                "Configured state only; native component unavailable.");
        }
    }
    private Button RuntimeDialToggle(string glyph,string name,Func<Task> action){
        if(backend.ActionsAvailable)return Toggle(CenterState.Dial,glyph,name,action);
        Button? button=null;
        button=Ui.IconButton(glyph,name,async()=>{
            Diagnostics.Event("NativeUiCenter.DialHandoff",$"Click shown={shown} closing={closing} available={backend.DialAvailable} disposed={disposed} busy={runtimeCommandBusy}");
            if(!shown||closing||!backend.DialAvailable||disposed||runtimeCommandBusy)return;
            runtimeCommandBusy=true;
            try{var pending=action();if(shown&&!closing&&!disposed)UpdateRuntimeAvailability();await pending;}
            catch(Exception error){systemNotice(error.Message);}
            finally{runtimeCommandBusy=false;if(!disposed)UpdateRuntimeAvailability();}
        },50);
        button.IsEnabled=false;
        return button;
    }
    private void QueueSlider(bool audio,double value)
    {
        if(audio)lastVolumeInput=DateTime.UtcNow;
        else{lastBrightnessInput=DateTime.UtcNow;brightnessConfirmPending=backend.ActionsAvailable;if(backend.ActionsAvailable)system.SetInteractiveBrightnessWrite(true);}
        ref var writes=ref (audio?ref volumeWrites:ref brightnessWrites);
        writes.Queue((int)Math.Round(value));
        ScheduleSlider(audio);
    }
    private void ScheduleSlider(bool audio)
    {
        ref var writes=ref (audio?ref volumeWrites:ref brightnessWrites);
        var timer=audio?volumeDelay:brightnessDelay;
        if(disposed||(!backend.ActionsAvailable&&(!shown||closing))){writes.CancelPending();timer.Stop();return;}
        int interval=backend.ActionsAvailable?(audio?30:33):100;
        if(writes.TryBegin(Environment.TickCount64,interval,out int value,out long delay)){
            if(timer.IsRunning)timer.Stop();_=ApplySliderAsync(audio,value);
        }else if(delay>0&&!timer.IsRunning){
            timer.Interval=TimeSpan.FromMilliseconds(delay);timer.Start();
        }else if(!writes.Pending&&timer.IsRunning)timer.Stop();
    }
    private async Task ApplySliderAsync(bool audio,int value)
    {
        try{
            if(disposed||DesktopVisibility.Locked||!InputDesktopState.CanInteract())return;
            if(backend.ActionsAvailable){
                if(audio)await system.SetVolumeAsync(value);else await system.SetBrightnessAsync(value,reuseWmiTarget:true);
            }else if(audio)await SetNativeAudioAsync(value,null);else await SetNativeBrightnessAsync(value);
        }catch(OperationCanceledException){}
        catch(Exception error){Diagnostics.Error(error,"ControlCenter.Slider");}
        finally{
            if(audio)volumeWrites.Complete();else brightnessWrites.Complete();
            ScheduleSlider(audio);
            if(!audio&&!brightnessWrites.Busy&&!brightnessWrites.Pending&&!brightnessDragging)system.SetInteractiveBrightnessWrite(false);
            if(!disposed&&shown&&!closing)FinishSliderFeedback(audio);
        }
    }
    private void FlushSlider(bool audio)
    {
        ref var writes=ref (audio?ref volumeWrites:ref brightnessWrites);
        writes.Flush();var timer=audio?volumeDelay:brightnessDelay;if(timer.IsRunning)timer.Stop();ScheduleSlider(audio);
        if(!disposed&&shown&&!closing)FinishSliderFeedback(audio);
    }
    private void FinishSliderFeedback(bool audio)
    {
        if(audio){
            if(volumeWrites.Busy||volumeWrites.Pending||volumeDragging)return;
            lastVolumeInput=default;ApplyCachedStates(CenterState.Audio);
        }else{
            if(brightnessWrites.Busy||brightnessWrites.Pending||brightnessDragging)return;
            system.SetInteractiveBrightnessWrite(false);
            if(brightnessConfirmPending&&!brightnessConfirmBusy){
                brightnessConfirmPending=false;brightnessConfirmBusy=true;_=ConfirmBrightnessAsync(panelEpoch,lastBrightnessInput);
            }else if(!backend.ActionsAvailable){lastBrightnessInput=default;ApplyCachedStates(CenterState.Brightness);}
        }
    }
    private async Task ConfirmBrightnessAsync(long epoch,DateTime input)
    {
        try{await system.RefreshBrightnessAsync();}
        catch(Exception error){Diagnostics.Error(error,"ControlCenter.BrightnessReadback");}
        finally{brightnessConfirmBusy=false;}
        if(disposed||!shown||closing)return;
        if(epoch==panelEpoch&&input==lastBrightnessInput&&!brightnessDragging&&!brightnessWrites.Busy&&!brightnessWrites.Pending&&!brightnessConfirmPending){lastBrightnessInput=default;ApplyCachedStates(CenterState.Brightness);}
        else if(brightnessConfirmPending)FinishSliderFeedback(false);
    }
    private void ResetSliderGestures(){volumeDragging=brightnessDragging=brightnessConfirmPending=false;system.SetInteractiveBrightnessWrite(false);resetVolumeGesture?.Invoke();resetBrightnessGesture?.Invoke();}
    private void CancelSliderPending()
    {
        volumeDelay.Stop();brightnessDelay.Stop();volumeWrites.CancelPending();brightnessWrites.CancelPending();
        ResetSliderGestures();
    }
    private bool nativeBrightnessBusy;
    private int? queuedNativeBrightness;
    private async Task SetNativeBrightnessAsync(int level){
        if(disposed||!shown||closing||!backend.Brightness.HasValue)return;
        if(nativeBrightnessBusy){queuedNativeBrightness=level;return;}
        nativeBrightnessBusy=true;
        try{
            await backend.SetBrightnessAsync(level);
            while(!disposed&&shown&&!closing&&backend.Brightness.HasValue&&queuedNativeBrightness.HasValue){
                int next=queuedNativeBrightness.Value;queuedNativeBrightness=null;await backend.SetBrightnessAsync(next);
            }
        }finally{
            nativeBrightnessBusy=false;queuedNativeBrightness=null;
            if(!disposed&&shown&&!closing)ApplyCachedStates(CenterState.Brightness);
        }
    }
    private bool nativeAudioBusy;
    private int? queuedNativeVolume;
    private async Task SetNativeAudioAsync(int? level,bool? muted){
        if(disposed||!shown||closing||backend.AudioState==null)return;
        if(nativeAudioBusy){if(level.HasValue)queuedNativeVolume=level;return;}
        nativeAudioBusy=true;mute.IsEnabled=false;
        try{
            await backend.SetAudioAsync(level,muted);
            while(!disposed&&shown&&!closing&&backend.AudioState!=null&&queuedNativeVolume.HasValue){
                var next=queuedNativeVolume;queuedNativeVolume=null;await backend.SetAudioAsync(next,null);
            }
        }catch(OperationCanceledException){}finally{
            nativeAudioBusy=false;queuedNativeVolume=null;
            if(!disposed&&shown&&!closing)ApplyCachedStates(CenterState.Audio);
        }
    }
    private async Task RefreshNativeRuntime(){
        await backend.StartEventsAsync(areas=>{if(!disposed&&shown&&!closing)ApplyCachedStates(areas);});
        if(disposed||!shown||closing)return;
        await backend.RefreshRuntime();
        if(disposed||!shown||closing)return;
        try{await backend.RefreshSystemAsync();}catch(OperationCanceledException){return;}
        if(disposed||!shown||closing)return;
        ApplyCachedStates();
        UpdateRuntimeAvailability();
    }
    private Button Toggle(CenterState area,string glyph, string name, Func<Task> action)
    {
        string? settings = name switch { "Wi-Fi" => "ms-settings:network-wifi", "蓝牙" => "ms-settings:bluetooth", "移动热点" => "ms-settings:network-mobilehotspot", "飞行模式" => "ms-settings:network-airplanemode", "始终使用节能模式" => "ms-settings:powersleep", "旋转锁定" => "ms-settings:display", "单击打开项目" => "control.exe folders", _ => null };
        Button? button = null;
        button = Ui.IconButton(glyph, name, async () => { button!.IsEnabled = false; try { await backend.Run(action); if(backend.ActionsAvailable)await system.RefreshFeatureAsync(area); if(!disposed&&shown&&!closing)ApplyCachedStates(area); } catch (Exception e) { systemNotice(e.Message); } finally { button.IsEnabled = true; } }, 50, settings == null ? () => OpenFeatureSettings(name) : () => _ = OpenSettings(settings)); return button;
    }
    private void systemNotice(string message) => backend.Report(message);
    public void ShowNotice(string message) => backend.Report(message);
    private Task OpenSettings(string uri) { RunShortcut(() => { if (uri == "control.exe folders") System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("control.exe", "folders") { UseShellExecute = true }); else SystemControl.Launch(uri); }); return Task.CompletedTask; }
    private Border SliderTile(Slider slider, FontIcon icon, string name)
    {
        var grid = new Grid { Tag = "RevealSlider", Height = 108, Width = 50, Background = Ui.Brush(76, 88, 106, 105), CornerRadius = new CornerRadius(12) };
        var fill = new Border { Background = Ui.Brush(255, 255, 255), CornerRadius = new CornerRadius(12), Height = slider.Value / 100 * 108, VerticalAlignment = VerticalAlignment.Bottom, IsHitTestVisible = false };
        grid.Children.Add(fill);
        slider.IsThumbToolTipEnabled = false;
#if DEBUG
        if(DebugMinimalSliderTemplate)slider.Template=MinimalSliderTemplate;
#endif
        slider.Opacity = 0; slider.Height = 108; slider.Width = 50; grid.Children.Add(slider);
        bool audio=ReferenceEquals(slider,volume);uint? pointer=null;
        var percent=Ui.Text("",12);percent.HorizontalAlignment=HorizontalAlignment.Center;percent.VerticalAlignment=VerticalAlignment.Top;percent.Margin=new Thickness(0,7,0,0);percent.IsHitTestVisible=false;percent.Visibility=Visibility.Collapsed;
        var hintDark=Ui.Brush(30,36,44);var hintLight=Ui.Brush(240,240,240);
        grid.Children.Add(percent);
        void ResetGesture(){pointer=null;percent.Visibility=Visibility.Collapsed;grid.ReleasePointerCaptures();}
        if(audio)resetVolumeGesture=ResetGesture;else resetBrightnessGesture=ResetGesture;
        void UpdatePercent(){if(pointer.HasValue){percent.Text=((int)Math.Round(slider.Value)).ToString(CultureInfo.CurrentCulture)+"%";percent.Foreground=slider.Value>=80||root.RequestedTheme!=ElementTheme.Dark?hintDark:hintLight;}}
        void SetValue(PointerRoutedEventArgs args){if(slider.IsEnabled&&shown&&!closing&&!disposed)slider.Value=Math.Round(Math.Clamp(1-args.GetCurrentPoint(grid).Position.Y/108,0,1)*100);}
        void End(PointerRoutedEventArgs e,bool final){
            if(pointer!=e.Pointer.PointerId)return;
            if(final)SetValue(e);
            pointer=null;if(audio)volumeDragging=false;else brightnessDragging=false;
            percent.Visibility=Visibility.Collapsed;
            if(shown&&!closing&&!disposed)FlushSlider(audio);
        }
        grid.AddHandler(UIElement.PointerPressedEvent,new PointerEventHandler((_,e)=>{
            if(!slider.IsEnabled||!shown||closing||disposed||pointer.HasValue)return;
            pointer=e.Pointer.PointerId;if(audio)volumeDragging=true;else brightnessDragging=true;
            bool captured=grid.CapturePointer(e.Pointer);percent.Visibility=Visibility.Visible;SetValue(e);UpdatePercent();
            if(!captured)End(e,true);e.Handled=true;
        }),true);
        grid.AddHandler(UIElement.PointerMovedEvent,new PointerEventHandler((_,e)=>{if(pointer==e.Pointer.PointerId){SetValue(e);e.Handled=true;}}),true);
        grid.AddHandler(UIElement.PointerReleasedEvent,new PointerEventHandler((_,e)=>{if(pointer==e.Pointer.PointerId){End(e,true);grid.ReleasePointerCapture(e.Pointer);e.Handled=true;}}),true);
        grid.PointerCanceled+=(_,e)=>End(e,false);grid.PointerCaptureLost+=(_,e)=>End(e,false);
        void UpdateContrast(){var brush=slider.Value>30||root.RequestedTheme!=ElementTheme.Dark?hintDark:hintLight;if(!ReferenceEquals(icon.Foreground,brush))icon.Foreground=brush;}
        root.ActualThemeChanged+=(_,_)=>UpdateContrast();
        slider.ValueChanged+=(_,e)=>{fill.Height=e.NewValue/100*108;UpdateContrast();UpdatePercent();};
        slider.IsEnabledChanged += (_, _) => grid.Opacity = slider.IsEnabled ? 1 : .45;
        UpdateContrast();
        icon.VerticalAlignment = VerticalAlignment.Bottom; icon.Margin = new Thickness(0, 0, 0, 14); icon.IsHitTestVisible = false; grid.Children.Add(icon);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, name);
        return new Border { Child = grid, CornerRadius = new CornerRadius(12) };
    }
    internal async Task CheckCompactLaunchersAsync()
    {
        var old=launchers.Select(x=>x.Entry).ToArray();
        try{
            while(launchers.Count<5)launchers.Add(new LauncherItem(new LauncherEntry{Name="验证应用 "+launchers.Count,Target="notepad.exe"}));
            apps.UpdateLayout();await Task.Delay(200);apps.ScrollIntoView(launchers[4]);await Task.Delay(100);apps.UpdateLayout();
            double? row=null;double previous=-1;
            for(int i=0;i<5;i++){if(apps.ContainerFromIndex(i) is not FrameworkElement item)throw new InvalidOperationException("应用图标未生成");var point=item.TransformToVisual(apps).TransformPoint(new(0,0));if(row.HasValue&&Math.Abs(point.Y-row.Value)>1)throw new InvalidOperationException("快捷启动一排未显示五个应用");if(i>0&&point.X<=previous)throw new InvalidOperationException("快捷启动顺序错误");row=point.Y;previous=point.X;}
            if(((FontIcon)single.Content).Glyph!="\uE1E3"||((FontIcon)dialToggle.Content).Glyph!="\uE958"||((FontIcon)arkToggle.Content).Glyph!="\uECA5"||((FontIcon)guardToggle.Content).Glyph!="\uF439")throw new InvalidOperationException("系统功能图标未更新");
        }finally{launchers.Clear();foreach(var entry in old)launchers.Add(new LauncherItem(entry));}
    }
    internal void SyncDialState()=>State(dialToggle,backend.DialVisible);
    [DllImport("user32")] private static extern bool GetClientRect(nint hwnd,out Win32.RECT rect);
    internal void CheckImmediateState()
    {
        if(stage.Background is not SolidColorBrush brush||brush.Color!=AccentTheme.Brush.Color)throw new InvalidOperationException("首次呈现没有同步已知按钮状态。");
    }
    internal async Task CheckV0810Async(Action capture)
    {
        poll.Stop();for(int i=0;i<200&&refreshBusy;i++)await Task.Delay(20);
        if(!GetClientRect(Ui.Handle(this),out var client)||client.Width!=AppWindow.Size.Width||client.Height!=AppWindow.Size.Height)throw new InvalidOperationException("面板仍然保留非客户区白边。");
        await Task.Delay(100);Ui.DwmFlush();capture();
        var imported=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(store.Value))!;imported.Launchers=new(){new(){Name="导入列表验证",Target="fixture:imported"}};
        store.Import(imported);
        if(launchers.Count!=1||launchers[0].Entry.Target!="fixture:imported"||store.Value.Launchers.Count!=1)throw new InvalidOperationException("导入后快捷启动没有同步，或被旧列表覆盖。");
    }
    private void State(Button b, bool on)
    {
        bool dark = root.RequestedTheme == ElementTheme.Dark;
        var background=on?PanelPalette.Accent(store.Value,"ControlCenter"):dark?Windows.UI.Color.FromArgb(230,65,65,65):Windows.UI.Color.FromArgb(230,255,255,255);
        var foreground=on||dark?Microsoft.UI.Colors.White:Windows.UI.Color.FromArgb(255,30,36,44);
        // Polling an unchanged state must not replace brushes or restart WinUI's
        // button brush transitions. Still update real state/theme/accent changes.
        if(b.Background is not SolidColorBrush bg||bg.Color!=background)b.Background=new SolidColorBrush(background);
        if(b.Foreground is not SolidColorBrush fg||fg.Color!=foreground)b.Foreground=new SolidColorBrush(foreground);
        if(!b.Resources.TryGetValue("ButtonBackgroundPointerOver",out var over)||!ReferenceEquals(over,b.Background))b.Resources["ButtonBackgroundPointerOver"]=b.Background;
        if(!b.Resources.TryGetValue("ButtonBackgroundPressed",out var pressed)||!ReferenceEquals(pressed,b.Background))b.Resources["ButtonBackgroundPressed"]=b.Background;
    }
    private async Task LoadArtwork(Windows.Storage.Streams.IRandomAccessStreamReference reference,string key)
    {
        long epoch=panelEpoch;using var stream=await reference.OpenReadAsync();
        Diagnostics.State("Media.ArtworkStream",$"Bytes={stream.Size}; ContentType={stream.ContentType}");
        if(stream.Size==0)throw new System.IO.InvalidDataException("Media artwork stream is empty.");
        Microsoft.UI.Xaml.Media.ImageSource image;
        try{
            var bitmap=new Microsoft.UI.Xaml.Media.Imaging.BitmapImage{DecodePixelWidth=332,DecodePixelHeight=332};
            await bitmap.SetSourceAsync(stream);image=bitmap;
        }catch(Exception original){
            stream.Seek(0);
            try{
                var decoder=await Windows.Graphics.Imaging.BitmapDecoder.CreateAsync(stream);
                using var decoded=await decoder.GetSoftwareBitmapAsync(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8,Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied);
                var source=new Microsoft.UI.Xaml.Media.Imaging.SoftwareBitmapSource();await source.SetBitmapAsync(decoded);image=source;
            }catch{Diagnostics.Error(original,"Media.Artwork.PrimaryDecode");throw;}
        }
        if(!disposed&&shown&&!closing&&epoch==panelEpoch&&(key=="fixture"||system.IsCurrentArtwork(key))){mediaArtwork.Source=image;mediaTitle.Foreground=Ui.Brush(255,255,255);mediaScrim.Visibility=Visibility.Visible;artworkKey=key;}
    }    internal async Task CheckArtworkAsync(Action capture)
    {
        poll.Stop();for(int i=0;i<100&&refreshBusy;i++)await Task.Delay(20);
        using var png=new System.IO.MemoryStream();using(var bitmap=new System.Drawing.Bitmap(64,64)){using(var g=System.Drawing.Graphics.FromImage(bitmap)){g.Clear(System.Drawing.Color.SlateBlue);g.FillEllipse(System.Drawing.Brushes.CornflowerBlue,6,6,52,52);g.FillEllipse(System.Drawing.Brushes.Gold,26,26,12,12);}bitmap.Save(png,System.Drawing.Imaging.ImageFormat.Png);}
        using var stream=new Windows.Storage.Streams.InMemoryRandomAccessStream();using(var writer=new Windows.Storage.Streams.DataWriter(stream.GetOutputStreamAt(0))){writer.WriteBytes(png.ToArray());await writer.StoreAsync();}
        await LoadArtwork(Windows.Storage.Streams.RandomAccessStreamReference.CreateFromStream(stream),"fixture");mediaTitle.Text=TouchAssistant.Services.Localization.T("媒体封面测试");root.UpdateLayout();await Task.Delay(120);
        if(mediaArtwork.Source is not Microsoft.UI.Xaml.Media.Imaging.BitmapImage loaded||loaded.PixelWidth==0||mediaArtwork.ActualWidth<1)throw new InvalidOperationException("媒体封面未显示。");
        capture();mediaArtwork.Source=null;mediaScrim.Visibility=Visibility.Collapsed;artworkKey="";mediaTitle.Text=system.MediaTitle;if(shown)ArmClock();
    }
        private int stateUpdateQueued;
    private readonly Core.CoalescedRefresh panelRefreshGate=new();
    private int pendingCenterState;
    private void StateUpdated(CenterState areas)
    {
        System.Threading.Interlocked.Or(ref pendingCenterState,(int)areas);
        if(System.Threading.Interlocked.Exchange(ref stateUpdateQueued,1)!=0)return;
        if(!dispatcher.TryEnqueue(()=>{
            System.Threading.Interlocked.Exchange(ref stateUpdateQueued,0);
            var pending=(CenterState)System.Threading.Interlocked.Exchange(ref pendingCenterState,0);
            if(disposed||!shown||closing||pending==CenterState.None)return;
            ApplyCachedStates(pending&~CenterState.Media);
            if((pending&CenterState.Media)!=0)_=Refresh(false);
        }))System.Threading.Interlocked.Exchange(ref stateUpdateQueued,0);
    }
    private Button? gamepadToggle,touchpadToggle;
    private void SyncTouchpadState(){if(touchpadToggle!=null)State(touchpadToggle,backend.OverlayEnabled(2)??store.Value.VirtualTouchpad.Enabled);}
    private (int Width,int Height,double Dpi,double Radius)? appliedPanelCorners;
    private void ApplyPanelCorners(){
        if(width<=0||height<=0||panelDpi<=0)return;
        double radius=Math.Clamp(store.Value.ControlCenterCornerRadius,0,Math.Min(width,height)/panelDpi/2);
        panelOutline.CornerRadius=new CornerRadius(radius);panelOutline.BorderThickness=new Thickness(1/panelDpi);
        panelOutline.BorderBrush=PanelAccentStroke.Brush(root.ActualTheme==ElementTheme.Dark);
        var key=(width,height,panelDpi,radius);if(appliedPanelCorners==key)return;appliedPanelCorners=key;
        SystemPanelFrame.SetCornerRadius(Ui.Handle(this),width,height,radius*panelDpi);
        
        // The system backdrop is a separate composition surface: HWND regions
        // alone do not clip its pixels. Mask it as well as the XAML content.
        (SystemBackdrop as PanelBackdrop)?.SetRoundedBounds(width/panelDpi,height/panelDpi,width/panelDpi,height/panelDpi,panelDpi,radius);
        var visual=Microsoft.UI.Xaml.Hosting.ElementCompositionPreview.GetElementVisual(viewport);var geometry=visual.Compositor.CreateRoundedRectangleGeometry();geometry.Size=new((float)(width/panelDpi),(float)(height/panelDpi));geometry.CornerRadius=new((float)radius);visual.Clip=visual.Compositor.CreateGeometricClip(geometry);

    }
    private CenterState lastSettingStates;
    private CenterAppearance lastAppearance;
    private CenterState ReadSettingStates()
    {
        var s=store.Value;
        bool Edge(int i)=>s.EdgeGestures[i].Enabled&&s.EdgeGestures[i].Kind!=ActionKind.None&&(i is 0 or 3||s.MultiTouch.EdgeEnabled);
        return (Edge(0)?CenterState.Stage:0)|(Edge(3)?CenterState.Top:0)|
            (Edge(1)||Edge(4)?CenterState.Upper:0)|(Edge(2)?CenterState.Bottom:0)|
            (s.CloseGuardEnabled?CenterState.Guard:0)|(ApplicationBindings.ArkOptions(s).ArkEnabled?CenterState.Ark:0)|
            (s.BallEnabled?CenterState.Ball:0)|(s.VirtualTouchpad.Enabled?CenterState.Touchpad:0)|
            (s.Gamepad.Enabled?CenterState.Gamepad:0)|(s.MultiTouch.Enabled?CenterState.Global:0);
    }
    private void GestureSettingChanged()
    {
        if(disposed)return;
        if(dispatcher.HasThreadAccess)ApplySettingChanges();
        else dispatcher.TryEnqueue(ApplySettingChanges);
    }
    private void ApplySettingChanges()
    {
        if(disposed)return;
        var states=ReadSettingStates();
        var changed=CenterRefreshRouting.SettingsDelta(lastSettingStates,states);
        lastSettingStates=states;
        var appearance=CenterAppearance.Read(store.Value);
        if(appearance!=lastAppearance){
            lastAppearance=appearance;
            ApplyPanelCorners();ApplyTheme();ApplyCachedStates();
        }else ApplyCachedStates(changed);
    }
    internal async Task CheckV0812Async(Action capture)
    {
        poll.Stop();for(int i=0;i<200&&refreshBusy;i++)await Task.Delay(20);
        viewport.RequestedTheme=root.RequestedTheme=ElementTheme.Dark;ThemeChildren(root,true);(SystemBackdrop as PanelBackdrop)?.Refresh();
        await Task.Delay(300);capture();
    }
    private void SyncGlobalGestureState()
    {
        if(disposed)return;
        bool enabled=store.Value.MultiTouch.Enabled;
        State(globalGestureToggle,enabled);
        string label=TouchAssistant.Services.Localization.T(enabled?"全局手势 · 已开启":"全局手势 · 已关闭");
        ToolTipService.SetToolTip(globalGestureToggle,label);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(globalGestureToggle,label);
    }
    private void ApplyCachedStates(CenterState areas=CenterState.All)
    {
        if(disposed||areas==CenterState.None)return;
        bool Has(CenterState area)=>(areas&area)!=0;
        try{
            if(Has(CenterState.Media)){
                mediaTitle.Text = backend.ActionsAvailable?system.MediaTitle:(!string.IsNullOrEmpty(backend.MediaTitle)?backend.MediaTitle:Localization.T((backend.MediaCapabilities&16)!=0?"Media source window unavailable":"No native media session")); if (!mediaBusy && (!backend.ActionsAvailable||(DateTime.UtcNow - lastMediaInput).TotalSeconds > 1)) ((FontIcon)play.Content).Glyph = (backend.ActionsAvailable?system.IsPlaying:(backend.MediaCapabilities&8)!=0) ? "\uE769" : "\uE768";
                UpdateNativeMediaButtons();
            }
            if(Has(CenterState.Wifi))State(wifi,system.HasWifi&&system.Wifi);
            if(Has(CenterState.Bluetooth))State(bluetooth,system.HasBluetooth&&system.Bluetooth);
            if(Has(CenterState.Energy))State(energy,backend.ActionsAvailable?system.EnergySaver:backend.EnergySaver==true);
            if(Has(CenterState.Hotspot))State(hotspot,system.Hotspot);
            if(Has(CenterState.Single))State(single,ShellPreferences.SingleClick);
            if(Has(CenterState.Rotation)){
                var rotationState = ShellPreferences.Rotation; State(rotation, backend.ActionsAvailable?rotationState.Supported&&rotationState.Locked:backend.RotationLocked==true); ToolTipService.SetToolTip(rotation, TouchAssistant.Services.Localization.T(rotationState.Supported ? "旋转锁定 · 长按显示设置" : "旋转锁定不可用 · 点击显示设置"));
            }
            if(Has(CenterState.Flight)){
                State(flight,system.FlightMode==true);
                ToolTipService.SetToolTip(flight, TouchAssistant.Services.Localization.T(system.FlightMode.HasValue ? "飞行模式 · 长按打开设置" : "飞行模式 · 此设备可能需要系统设置"));
            }
            if(Has(CenterState.Stage))State(stage,EdgeOn(0));
            if(Has(CenterState.Top))State(topEdge,EdgeOn(3));
            if(Has(CenterState.Upper))State(upperEdge,EdgeOn(1,4));
            if(Has(CenterState.Bottom))State(bottomEdge,EdgeOn(2));
            if(Has(CenterState.Dial))SyncDialState();
            if(Has(CenterState.Touchpad))SyncTouchpadState();
            if(Has(CenterState.Global))SyncGlobalGestureState();
            if(Has(CenterState.Guard))State(guardToggle,store.Value.CloseGuardEnabled);
            if(Has(CenterState.Ark))State(arkToggle,backend.OverlayEnabled(1)??ApplicationBindings.ArkOptions(store.Value).ArkEnabled);
            if(Has(CenterState.Ball))State(ballToggle,backend.OverlayEnabled(0)??store.Value.BallEnabled);
            if(Has(CenterState.Gamepad)&&gamepadToggle!=null)State(gamepadToggle,backend.OverlayEnabled(3)??store.Value.Gamepad.Enabled);
            if(Has(CenterState.Audio)){
                syncing=true;
                State(mute,backend.ActionsAvailable?system.Muted==true:backend.AudioState?.Muted==true);
                if ((DateTime.UtcNow - lastVolumeInput).TotalMilliseconds > 750&&!volumeDragging&&!volumeWrites.Busy&&!volumeWrites.Pending&&!nativeAudioBusy) volume.Value = backend.ActionsAvailable?system.Volume:backend.AudioState?.Level??0;
                volume.IsEnabled=backend.ActionsAvailable||backend.AudioState!=null;
                mute.IsEnabled=backend.ActionsAvailable||backend.AudioState!=null;
            }
            if(Has(CenterState.Brightness)){
                syncing=true;
                var brightnessLevel=backend.ActionsAvailable?system.Brightness:backend.Brightness;
                brightness.IsEnabled=brightnessLevel.HasValue;
                if ((DateTime.UtcNow - lastBrightnessInput).TotalMilliseconds > 1000&&!brightnessDragging&&!brightnessWrites.Busy&&!brightnessWrites.Pending&&!nativeBrightnessBusy&&brightnessLevel.HasValue)brightness.Value=brightnessLevel.Value;
            }
        }catch(Exception e){Diagnostics.Error(e,"ControlCenter.CachedState");}finally{syncing=false;}
    }
    private void ApplyClock()
    {
        time.Text = DateTime.Now.ToString("HH:mm"); date.Text = DateTime.Now.ToString(Localization.Language.StartsWith("zh",StringComparison.Ordinal)?"yyyy年 M月 d日 dddd":"D", CultureInfo.GetCultureInfo(Localization.Language));
    }
    private void ArmClock()
    {
        if(!shown||closing||disposed)return;
        var now=DateTime.Now;
        poll.Interval=TimeSpan.FromMilliseconds(Math.Max(1,60000-now.Second*1000-now.Millisecond));
        poll.Start();
    }
    private Task Refresh(bool readSystem=true)=>disposed||!shown||closing?Task.CompletedTask:panelRefreshGate.Request(readSystem?2:1,RefreshPass);
    private async Task RefreshPass(int flags)
    {
        if (disposed || !shown || closing) return; long epoch=panelEpoch;refreshBusy = true;bool readSystem=(flags&2)!=0;
        try
        {
            if(readSystem){ApplyClock();ApplyCachedStates();}else ApplyCachedStates(CenterState.Media);
            if(!backend.ActionsAvailable)return;bool applyAgain=false;
            if(readSystem){
                TraceMemory("center system refresh begins");
                var initial=firstOpeningSnapshot;firstOpeningSnapshot=null;
                if(initial!=null&&Environment.TickCount64-firstOpeningSnapshotAt<=1000){
                    try{await initial;}
                    catch{if(disposed||!shown||closing||epoch!=panelEpoch)return;await system.RefreshAsync();}
                }else await system.RefreshAsync();
                TraceMemory("center system refresh complete");
                if(disposed||!shown||closing||epoch!=panelEpoch)return;ApplyCachedStates(CenterState.System);
            }
            var artwork=system.ReadArtwork();
            if(artwork.Reference==null){if(mediaArtwork.Source!=null||artworkKey!=""){mediaTitle.Foreground=root.RequestedTheme==ElementTheme.Dark?Ui.Brush(255,255,255):Ui.Brush(30,36,44);mediaArtwork.Source=null;mediaScrim.Visibility=Visibility.Collapsed;artworkKey="";}}
            else if(artworkKey!=artwork.Key||mediaArtwork.Source==null){applyAgain=true;try{await LoadArtwork(artwork.Reference,artwork.Key);}catch(Exception error){if(!disposed&&shown&&!closing&&epoch==panelEpoch&&system.IsCurrentArtwork(artwork.Key)){mediaArtwork.Source=null;mediaScrim.Visibility=Visibility.Collapsed;}Diagnostics.Error(error,"Media.Artwork");}}
            if(applyAgain&&!disposed&&shown&&!closing&&epoch==panelEpoch)ApplyCachedStates(CenterState.Media);
        }
        catch (Exception e) { Diagnostics.Error(e,"ControlCenter.Refresh");if(!disposed&&shown&&!closing&&epoch==panelEpoch)status.Text=TouchAssistant.Services.Localization.T("部分设备状态暂不可用：") + e.Message; }
        finally { syncing = false; refreshBusy = false; }
    }
    public void ShowPanel(Win32.POINT ball, bool interactive = false, bool fromTop = false, EdgeKind? entry = null, bool gentleGesture=false)
    {
        if (disposed || shown && !closing) return;panelEpoch++;status.Text="";if(backend.ActionsAvailable&&store.Value.ControlCenterOpenCount<3){store.Value.ControlCenterOpenCount++;if(store.Value.ControlCenterOpenCount==3){store.Value.LauncherHintDismissed=true;editHint.Text="";}store.Save();} slide.Stop(); RemoveHook();
        previousForeground = Win32.GetForegroundWindow();(SystemBackdrop as PanelBackdrop)?.PanelHidden();ApplyWindowAlpha(0);AppWindow.Hide();
        interactiveOpening = interactive; needsPresent = true; slidePresentation=store.Value.TransitionFor("ControlCenter")=="Slide"; gentleGestureMotion=gentleGesture;
        var monitor = Win32.Monitor(ball); double dpi = panelDpi = Win32.Scale(ball);
        var side = entry switch
        {
            EdgeKind.Left => Core.PanelSide.Left,
            EdgeKind.Right => Core.PanelSide.Right,
            EdgeKind.Bottom => Core.PanelSide.Bottom,
            EdgeKind.TopLeft or EdgeKind.TopRight => Core.PanelSide.Top,
            _ => fromTop ? Core.PanelSide.Top : Core.PanelSide.Auto
        };
        layout = Core.ControlCenterGeometry.Compute(ball.X, ball.Y, monitor.rcWork.Left, monitor.rcWork.Top, monitor.rcWork.Right, monitor.rcWork.Bottom,
            monitor.rcMonitor.Left, monitor.rcMonitor.Top, monitor.rcMonitor.Right, monitor.rcMonitor.Bottom, dpi, side, store.Value.ControlCenterScale);
        width = layout.Width; height = layout.Height;
        // Present at the final position; reveal changes opacity only.
        AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(layout.X(1), layout.Y(1), width, height));
        TraceMemory("center before layout");ApplyLauncherSpacing();root.Width=Core.ControlCenterGeometry.WidthDip;root.Height=Core.ControlCenterGeometry.HeightDip;root.UpdateLayout();
        TraceMemory("center layout");ApplyPanelCorners();
        Diagnostics.State("ControlCenter.Layout",$"DPI={dpi:F2}; RequestedScale={store.Value.ControlCenterScale:F2}; Pixels={width}x{height}; Work={monitor.rcWork.Width}x{monitor.rcWork.Height}");
        ApplyTheme(); CollectRevealItems(); gamepadTarget=null;navigationOutline.Visibility=Visibility.Collapsed;shown = true; closing = false; startProgress = progress = 0; animationStart = DateTime.UtcNow; 
        TraceMemory("center before backdrop preparation");(SystemBackdrop as PanelBackdrop)?.PrepareForShow();
        TraceMemory("center before shadow HWND");shadow??=new PanelShadow(compactRaster:true);TraceMemory("center shadow HWND");shadow.Show(layout.X(1),layout.Y(1),width,height,dpi,store.Value.ControlCenterCornerRadius);TraceMemory("center shadow bitmap");
        ApplyRevealOpacity(0,layout.X(1),layout.Y(1));TraceMemory("center reveal opacity");
        ApplyClock();ApplyCachedStates();if(gamepadToggle!=null)State(gamepadToggle,backend.OverlayEnabled(3)??store.Value.Gamepad.Enabled);TraceMemory("center cached system states applied");PrepareFirstFrame();TraceMemory("center prepare first frame returned");Shown?.Invoke();if(!backend.ActionsAvailable)_=RefreshNativeRuntime();
        TraceMemory("center first frame requested");play.Focus(FocusState.Programmatic);
        WireVisibleLaunchers();
        if (!interactive&&backend.ActionsAvailable) outsideMonitor = new OutsideInteractionMonitor(Ui.Handle(this), focusChange => dispatcher.TryEnqueue(() =>
        {
            if (IgnoreExternalDismissal) return;
            if (focusChange) { foregroundDelay.Stop(); foregroundDelay.Start(); } else {Diagnostics.Event("ControlCenter.Dismiss","Outside pointer");HidePanel();}
        }));
        if (!interactive) slide.Start(); ArmClock(); _ = Refresh();
    }
    internal void HideForSwitch(){if(!shown)return;panelEpoch++;ResetSliderGestures();if(!backend.ActionsAvailable){backend.CancelPending();CancelSliderPending();queuedNativeVolume=null;queuedNativeBrightness=null;}CancelWarmup();slide.Stop();poll.Stop();RemoveHook();shown=false;closing=false;shadow?.Hide();(SystemBackdrop as PanelBackdrop)?.PanelHidden();AppWindow.Hide();Dismissed?.Invoke();}
    public void HidePanel()
    {
        if (disposed || !shown || closing || (modal&&!powerMenuVisible)) return;powerOptions?.Hide();
        panelEpoch++;closing = true;(SystemBackdrop as PanelBackdrop)?.PanelHidden();ResetSliderGestures();if(!backend.ActionsAvailable){backend.CancelPending();CancelSliderPending();queuedNativeVolume=null;queuedNativeBrightness=null;} launcherPointer = null; startProgress = progress; SetEditMode(false); poll.Stop(); RemoveHook(); animationStart = DateTime.UtcNow; slide.Start();
    }
    private void Animate(OverlayTimer sender, object args)
    {
        if(disposed||!shown||needsPresent)return;long generation=slide.Generation;long epoch=panelEpoch;
        bool sliding=slidePresentation;
        double target=closing?0:1;
        double duration=gentleGestureMotion?Core.TopPanelPull.SettleDuration(closing,Math.Abs(target-startProgress)):
            sliding?Core.PanelSlideMotion.Duration(closing):(closing?280:360);
        double t=Math.Clamp((DateTime.UtcNow-animationStart).TotalMilliseconds/duration,0,1);
        double eased=gentleGestureMotion?Core.TopPanelPull.SettleEase(t):sliding?Core.PanelSlideMotion.Ease(t,closing):t*t*(3-2*t);
        progress=startProgress+(target-startProgress)*eased;
        PositionPanel();
        if(disposed||generation!=slide.Generation||epoch!=panelEpoch)return;
        if (t >= 1)
        {
            slide.Stop();
            if (closing) { CancelWarmup(); shown = false; shadow?.Hide(); (SystemBackdrop as PanelBackdrop)?.PanelHidden(); AppWindow.Hide(); Dismissed?.Invoke(); }
            else { PositionPanel(); RaiseTopmost(); Presented?.Invoke(); if(disposed||closing||!shown||epoch!=panelEpoch)return;WireVisibleLaunchers(); (SystemBackdrop as PanelBackdrop)?.PanelShown(Ui.Handle(this)); }
        }
    }
    [System.Runtime.InteropServices.DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint hwnd,uint color,byte alpha,uint flags);
    private void ApplyWindowAlpha(double opacity)
    {
        var handle=Ui.Handle(this);long style=WindowLong.Get(handle,-20).ToInt64();bool add=(style&0x80000)==0;if(add)WindowLong.Set(handle,-20,(nint)(style|0x80000));
        revealOpacity=Math.Clamp(opacity,0,1);SetLayeredWindowAttributes(handle,0,(byte)Math.Round(revealOpacity*255),2);
        if(add)Win32.SetWindowPos(handle,0,0,0,0,0,0x27);
    }
    private void ApplyRevealOpacity(double amount,int x,int y)
    {
        // Fade the entire panel and shadow together at their final position.
        double opacity=Math.Clamp(amount,0,1);
        viewport.Opacity=1;root.Opacity=1;ApplyWindowAlpha(opacity);
        shadow?.SetFrame(x,y,opacity);
        AnimateRevealItems(opacity);
    }
    private void PositionPanel()
    {
        if(needsPresent)return;
        bool sliding=slidePresentation;
        int x=layout.X(sliding?progress:1),y=layout.Y(sliding?progress:1);
        AppWindow.Move(new(x,y));
        (SystemBackdrop as PanelBackdrop)?.PanelGeometryChanged();
        ApplyRevealOpacity(sliding?1:progress,x,y);
    }
    private void RaiseTopmost()=>Win32.SetWindowPos(Ui.Handle(this),-1,0,0,0,0,0x13);
    internal void UpdateGesture(double distance) { if (!shown) return; slide.Stop(); progress = Core.TopPanelPull.Progress(distance,panelDpi,layout.Vertical?height:width); PositionPanel(); }
    internal void EndGesture(double velocity, bool cancelled = false, bool shortSwipeCompleted = false)
    {
        if (!shown) return;
        bool commit = !cancelled && (shortSwipeCompleted || progress >= .25);
        if (!commit) { HidePanel(); return; }
        closing = false; startProgress = progress; animationStart = DateTime.UtcNow; slide.Start();
        if (interactiveOpening&&backend.ActionsAvailable) { interactiveOpening = false; outsideMonitor = new OutsideInteractionMonitor(Ui.Handle(this), _ => dispatcher.TryEnqueue(() => { if (!IgnoreExternalDismissal) HidePanel(); })); }
    }
    internal async Task CheckV0829VisualAsync(Action<string> capture)
    {
        foreach(var edge in new[]{EdgeKind.Left,EdgeKind.Right}){
            HidePanel();await Task.Delay(300);ShowPanel(new Win32.POINT(500,400),true,false,edge);Activate();UpdateGesture(width/panelDpi*.5);await Task.Delay(200);capture("center-half-"+edge);EndGesture(0);await Task.Delay(320);
        }
        foreach(bool dark in new[]{false,true}){
            viewport.RequestedTheme=root.RequestedTheme=dark?ElementTheme.Dark:ElementTheme.Light;ThemeChildren(root,dark);
            await CheckArtworkAsync(()=>{if(mediaTitle.Foreground is not SolidColorBrush ink||ink.Color.R!=255||mediaScrim.Background is not SolidColorBrush mask||mask.Color.R>20)throw new InvalidOperationException("Media contrast mismatch");capture("media-"+(dark?"dark":"light"));});
        }
        HidePanel();await Task.Delay(300);
    }
    internal async Task CheckRevealAsync(Win32.POINT origin, bool horizontalOnly = false)
    {
        foreach(var edge in horizontalOnly ? new[]{EdgeKind.Left,EdgeKind.Right} : new[]{EdgeKind.TopRight,EdgeKind.Left,EdgeKind.Right,EdgeKind.Bottom}){
            HidePanel();await Task.Delay(280);ShowPanel(origin,true,edge==EdgeKind.TopRight,edge);
            double span=(layout.Vertical?height:width)/panelDpi;
            UpdateGesture(span*.24);await Task.Delay(40);root.UpdateLayout();
            var actual=root.TransformToVisual(null).TransformPoint(new(0,0));
            if(Math.Abs(actual.X)>1||Math.Abs(actual.Y)>1)throw new InvalidOperationException("部分展开时内容偏离背景："+edge+$" actual={actual.X},{actual.Y}");
            if(AppWindow.Size.Width!=width||AppWindow.Size.Height!=height||Math.Abs(root.Width-Core.ControlCenterGeometry.WidthDip)>.01||Math.Abs(root.Height-Core.ControlCenterGeometry.HeightDip)>.01)throw new InvalidOperationException("动画过程中窗口或内容尺寸发生变化。");
            EndGesture(5);await Task.Delay(300);
            if(IsOpen)throw new InvalidOperationException("不足四分之一的快速滑动未收起："+edge);
            ShowPanel(origin,true,edge==EdgeKind.TopRight,edge);UpdateGesture(span*.3);UpdateGesture(span*.1);EndGesture(0);await Task.Delay(300);
            if(IsOpen)throw new InvalidOperationException("反向拖回后没有收起："+edge);
            ShowPanel(origin,true,edge==EdgeKind.TopRight,edge);UpdateGesture(span*.26);EndGesture(0);await Task.Delay(320);
            if(!IsOpen||AppWindow.Position.X!=layout.TargetX||AppWindow.Position.Y!=layout.TargetY)throw new InvalidOperationException("面板方向或终点错误："+edge);
            root.UpdateLayout();
            var fitted=root.TransformToVisual(viewport).TransformBounds(new Windows.Foundation.Rect(0,0,root.ActualWidth,root.ActualHeight));
            if(Math.Abs(fitted.Width*panelDpi-width)>2||Math.Abs(fitted.Height*panelDpi-height)>2)throw new InvalidOperationException("面板内容与背景尺寸错位。");
        }
        HidePanel();await Task.Delay(300);
    }
    private void RunShortcut(Action action)
    {
        if(!backend.ActionsAvailable){backend.Run(action);return;}
        HidePanel();
        if (previousForeground != 0) Win32.SetForegroundWindow(previousForeground);
        DispatcherQueue.TryEnqueue(async () => { await Task.Delay(250); try { backend.Run(action); } catch (Exception e) { backend.Report(e.Message); } });
    }
    private void RemoveHook() { foregroundDelay.Stop(); outsideMonitor?.Dispose(); outsideMonitor = null; }
}



