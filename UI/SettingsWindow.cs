using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
using GestureSettingsDefaults=TouchAssistant.Core.GestureSettingsDefaults;
using TouchAssistant.Services;
using TouchAssistant.Native;

namespace TouchAssistant.UI;

internal sealed partial class SettingsWindow : Window
{
    private static IEnumerable<T> FindVisualChildren<T>(DependencyObject root) where T:DependencyObject {if(root is T match)yield return match;for(int i=0;i<VisualTreeHelper.GetChildrenCount(root);i++)foreach(var child in FindVisualChildren<T>(VisualTreeHelper.GetChild(root,i)))yield return child;}
    private readonly SettingsStore store;
    private readonly ISettingsBackend backend=new LegacySettingsBackend();
    private OverlayTimer? pendingSave;
    private bool savePending;
    private void ScheduleSave()
    {
        if(closed||nativeOwnerLost)return;savePending=true;
        if(pendingSave==null){pendingSave=new OverlayTimer(DispatcherQueue);pendingSave.Interval=TimeSpan.FromMilliseconds(120);pendingSave.IsRepeating=false;pendingSave.Tick+=(_,_)=>FlushPendingSave();}
        if(!pendingSave.IsRunning)pendingSave.Start();
    }
    private void FlushPendingSave()
    {
        pendingSave?.Stop();if(closed||!savePending||nativeOwnerLost)return;
        store.Save();savePending=false;
    }
    private readonly Action reset;
    // Realize category controls only when their page is requested; close must not create them.
    private StackPanel? gamepadPageBacking;
    private StackPanel gamepadPage => gamepadPageBacking ??= new(){Spacing=16,Padding=new Thickness(28,0,28,28)};
    private StackPanel? physicalKeysBacking;
    private StackPanel physicalKeys => physicalKeysBacking ??= new(){Spacing=16,Padding=new Thickness(28,0,28,28)};
    private ScrollViewer? gamepadScroll;private Border? gamepadSticky;private TextBox? gamepadStickyName;private StackPanel? gamepadStickyActions;private TextBox? gamepadLayoutName;private ComboBox? gamepadLayoutPicker;private bool syncingGamepadName;
    private StackPanel? appearanceBacking;
    private StackPanel appearance => appearanceBacking ??= new(){Spacing=16,Padding=new Thickness(28,0,28,28)};
    private StackPanel basic = new() { Spacing = 16, Padding = new Thickness(28,0,28,28) };
    private StackPanel? floatingBacking;
    private StackPanel floating => floatingBacking ??= new(){Spacing=16,Padding=new Thickness(0)};
    private readonly Action exit;
    private bool documentOpen, closed, syncingSwitches,diagnosticTesting;
    private string? diagnosticExport;
    private Exception? diagnosticError;
    private readonly List<WeakReference<ToggleSwitch>> switchBindings=new();
    // Ephemeron: a reader can capture its own control, so a normal strong
    // delegate list defeats weak control references.
    private readonly System.Runtime.CompilerServices.ConditionalWeakTable<ToggleSwitch,Func<bool>> switchReaders=new();
    private readonly List<WeakReference<ToggleSwitch>> basicSwitchBindings=new();
    private void ClearSwitchBindings(){switchBindings.Clear();switchReaders.Clear();basicSwitchBindings.Clear();}
    private void ForgetBasicSwitches(){
        foreach(var entry in basicSwitchBindings){if(entry.TryGetTarget(out var control))switchReaders.Remove(control);switchBindings.Remove(entry);}
        basicSwitchBindings.Clear();
    }
    private StackPanel? gesturesBacking;
    private StackPanel gestures => gesturesBacking ??= new(){Spacing=16,Padding=new Thickness(0)};
    private StackPanel? multiTouchBacking;
    private StackPanel multiTouch => multiTouchBacking ??= new(){Spacing=16,Padding=new Thickness(0)};
    private StackPanel? edgesBacking;
    private StackPanel edges => edgesBacking ??= new(){Spacing=16,Padding=new Thickness(0)};
    private StackPanel? compatibilityOptionsPanel,wideRangeOptionsPanel,automationBacking;
    private ToggleSwitch? edgeCompatibilitySwitch;
    private bool ForceEdgeCompatibility=>!backend.InputAccess||(store.Value.MultiTouch.Enabled&&store.Value.MultiTouch.GlobalCompatibilityMode);
    private bool ShowEffectiveEdgeCompatibility=>ForceEdgeCompatibility||store.Value.MultiTouch.TransparentEdgeMode;
    private StackPanel automation => automationBacking ??= new(){Spacing=16,Padding=new Thickness(28,0,28,28)};
    private StackPanel? arkBacking;
    private StackPanel ark => arkBacking ??= new(){Spacing=16,Padding=new Thickness(0)};
    private StackPanel? dialStyleBacking;
    private StackPanel dialStyle => dialStyleBacking ??= new(){Spacing=16};
    private StackPanel? dialToolsBacking;
    private StackPanel dialTools => dialToolsBacking ??= new(){Spacing=16};
    private int arkProfileIndex;
    private DialTool? revealDialTool;
    private SettingsTabs? bubbleTabsBacking;
    private Action? queueBubbleInk;
    private SettingsTabs bubbleTabs {
        get {
            if(bubbleTabsBacking!=null)return bubbleTabsBacking;
            var tabs=new SettingsTabs{ShowHeaders=false};
            tabs.SelectionChanged+=(_,_)=>queueBubbleInk?.Invoke();
            return bubbleTabsBacking=tabs;
        }
    }
    private readonly System.Collections.Generic.LinkedList<SettingsTab> bubbleCache=new();
    private NavigationView navigation = new() { PaneDisplayMode = NavigationViewPaneDisplayMode.Left, IsSettingsVisible = false, IsBackButtonVisible = NavigationViewBackButtonVisible.Collapsed, OpenPaneLength = 200 };
    public event Action<ArkProfile>? PreviewBubbles;
    private static readonly (string Id, string Name)[] BuiltIns =
    {
        ("Gamepad", "切换摇杆和按钮"), ("StartMenu", "开始菜单"), ("TaskView", "任务视图"), ("NextApp", "切换下一个应用 · Alt + Tab"), ("Desktop", "显示桌面"),
        ("PreviousApp", "切换到上一个应用 · Alt + Shift + Tab"), ("ControlCenter", "打开控制中心"), ("TouchKeyboard", "切换触摸键盘"), ("Touchpad", "切换 TT触摸板"), ("SystemTouchpad", "切换系统原生触摸板"), ("Wheel", "切换环形菜单"), ("Move", "拖动模式"),
        ("Stage", "侧边任务列表"), ("Overview", "全面屏手势 · 后台任务列表"), ("NotificationCenter", "通知中心"),
        ("VirtualDial", "开关虚拟 Dial · 屏幕旋钮"), ("ArkToggle", "开关快捷方舟"), ("ArkMenu", "展开 / 收起随行气泡"), ("ArkMove", "移动快捷方舟"), ("BallToggle", "开关触控圆点"), ("AppSettings", "应用设置")
    };
    private bool preparedClose,nativeOwnerLost,ownerLostUnconfirmed;
    private Func<bool>? confirmOwnerLostClose;
    internal void NativeOwnerExited(Func<bool> confirmDiscard){
        if(closed||nativeOwnerLost)return;
        nativeOwnerLost=true;confirmOwnerLostClose=confirmDiscard;pendingSave?.Stop();
        ownerLostUnconfirmed=savePending||store.HasUnsavedNativeChanges||gamepadEditRequestBusy||stopPhysicalRecording!=null||
            tabletStops.Count!=0||backend is IsolatedSettingsBackend isolated&&isolated.GamepadEditUnconfirmed;
        if(ownerLostUnconfirmed)Core.RegisteredOneShot.RecordFault();
        try{StopTabletSelections();}catch(Exception error){Diagnostics.Error(error,"NativeUiSettings.OwnerExitTablet");}
        try{stopPhysicalRecording?.Invoke();}catch(Exception error){Diagnostics.Error(error,"NativeUiSettings.OwnerExitRecording");}
        if(Content is DependencyObject root)
            foreach(var item in FindVisualChildren<Control>(root).ToArray())item.IsEnabled=false;
        if(Content is Microsoft.UI.Xaml.Controls.Control control)control.IsEnabled=false;
        else if(Content is UIElement element)element.IsHitTestVisible=false;
        // Only the exact dead owner permits local cleanup. Never re-send
        // writes or claim native hardware restoration after a core failure.
        Close();
    }
    private bool CanCloseLostOwner(){
        if(!nativeOwnerLost||preparedClose)return true;
        // Scoped edits or pending saves can include unacknowledged changes.
        if(!ownerLostUnconfirmed&&!savePending&&!store.HasUnsavedNativeChanges&&!gamepadEditRequestBusy&&stopPhysicalRecording==null&&tabletStops.Count==0&&
            backend is IsolatedSettingsBackend isolated&&!isolated.GamepadEditUnconfirmed)return true;
        return confirmOwnerLostClose?.Invoke()==true;
    }
    private static HashSet<int> BuildKeyboardCodes(){var s=new HashSet<int>{0x1B,0x08,0x09,0x14,0x0D,0x20,0x10,0x11,0x12,0x5B,0x5D,0xC0,0xBD,0xBB,0xDB,0xDD,0xDC,0xBA,0xDE,0xBC,0xBE,0xBF,0x2C,0x91,0x13,0x2D,0x24,0x21,0x2E,0x23,0x22,0x26,0x28,0x25,0x27,0x90,0x6F,0x6A,0x6D,0x6B,0x6E};for(int i=0x30;i<=0x39;i++)s.Add(i);for(int i=0x41;i<=0x5A;i++)s.Add(i);for(int i=0x60;i<=0x69;i++)s.Add(i);for(int i=0x70;i<=0x7B;i++)s.Add(i);return s;}
    private static readonly HashSet<int> FullKeyboardCodes=BuildKeyboardCodes();
    private void PrepareClose()
    {
        if(preparedClose)return;
        if(nativeOwnerLost){
            // Local-only cleanup after process death, with explicit consent if
            // dirty. No fallback writer or replay to a replacement core.
            if(ownerLostUnconfirmed)Core.RegisteredOneShot.RecordFault();
            try{StopTabletSelections();}catch(Exception error){Diagnostics.Error(error,"NativeUiSettings.OwnerExitTablet");}
            try{stopPhysicalRecording?.Invoke();}catch(Exception error){Diagnostics.Error(error,"NativeUiSettings.OwnerExitRecording");}
            backend.CancelGamepadEdit();backend.ReleaseSettingsVisuals();pendingSave?.Stop();savePending=false;
        }else{StopTabletSelections();stopPhysicalRecording?.Invoke();backend.CancelGamepadEdit();backend.ReleaseSettingsVisuals();FlushPendingSave();}
        preparedClose=true;
        if(Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--smoke-test")&&Array.Exists(Environment.GetCommandLineArgs(),x=>x=="--resource-baseline"))return;
        // Reset native caption composition before HWND destruction (WinUI issue #12210).
        Ui.ReleaseTitleBar(this);
    }
    public new void Close(){if(!CanCloseLostOwner())return;PrepareClose();base.Close();}
    private void WindowClosing(Microsoft.UI.Windowing.AppWindow sender,Microsoft.UI.Windowing.AppWindowClosingEventArgs args){if(backend.RuntimeAvailable){PrepareClose();return;}try{if(!CanCloseLostOwner()){args.Cancel=true;return;}PrepareClose();}catch(Exception error){args.Cancel=true;backend.Report(error.Message);}}
    private void WindowActivated(object sender,WindowActivatedEventArgs args)=>SyncSwitches();
    [System.Runtime.InteropServices.DllImport("user32",EntryPoint="PostMessageW",SetLastError=true)]
    private static extern bool PostCloseMessage(nint window,uint message,nuint wParam,nint lParam);
    internal async System.Threading.Tasks.Task CheckSystemCloseAsync()
    {
        // Exercise the caption/system close route, rather than our Close wrapper.
        if(!PostCloseMessage(Ui.Handle(this),0x0010,0,0))throw new InvalidOperationException("无法发送设置窗口关闭消息");
        for(int i=0;i<100&&!closed;i++)await System.Threading.Tasks.Task.Delay(20);
        if(!closed||!preparedClose)throw new InvalidOperationException("系统关闭未释放设置窗口标题栏");
    }
    internal SettingsWindow(SettingsStore settings, Action? startInput = null)
    {
        store = settings;
        exit = Close;
        reset = () => {};
        Title = Localization.T("TouchToys · 设置");
        Ui.SetAppIcon(this);
        appearance.Padding = new Thickness(24);
        if(startInput!=null){
            appearance.Children.Add(new InfoBar{
                IsOpen=true,IsClosable=false,Severity=InfoBarSeverity.Informational,
                Title=Localization.T("TouchToys 已启动"),
                Message=Localization.T("设置可以使用。暂时无法接管输入时，不会影响其他应用。")
            });
            appearance.Children.Add(Ui.Button("重新连接输入功能",startInput));
            AppWindow.Resize(new Windows.Graphics.SizeInt32(560,420));
        }
        var s = settings.Value;
        AddSlider("控制中心缩放", s.ControlCenterScale*100, 300, 5, "%", v=>s.ControlCenterScale=v/100, 50, appearance);
        AddSlider("控制中心面板圆角", s.ControlCenterCornerRadius, 64, 1, "DIP", v=>s.ControlCenterCornerRadius=v, 0, appearance);
        Content = SettingsScroll(appearance);
        void ClosingAppearance(AppWindow sender,AppWindowClosingEventArgs args){
            try{PrepareClose();}
            catch(Exception error){args.Cancel=true;App.CurrentApp.ReportNativeUiSaveError(error);}
        }
        AppWindow.Closing+=ClosingAppearance;
        Closed += (_, _) => {
            try{FlushPendingSave();}
            catch(Exception error){App.CurrentApp.ReportNativeUiSaveError(error);}
            finally{
                pendingSave?.Dispose();pendingSave=null;closed=true;
                AppWindow.Closing-=ClosingAppearance;
                SystemBackdrop=null;appearance.Children.Clear();Content=null;
            }
        };
    }

    private InfoBar? startupAvailability;
    internal void ReportSettingsAvailability(string text){
        if(startupAvailability!=null)startupAvailability.Message=Localization.T(text);
    }

    public SettingsWindow(SettingsStore settings, Action resetPosition, Action exitApplication, ISettingsBackend? runtime=null)
    {
        store = settings; backend=runtime??new LegacySettingsBackend(); reset = resetPosition; exit = exitApplication; Title = Localization.T("TouchToys · 设置");
        Ui.SetAppIcon(this);_=new SettingsResizeSurface(this,store);AppWindow.Closing+=WindowClosing;
        SystemBackdrop = new PanelBackdrop(store,"Settings");
        Win32.GetCursorPos(out var pointer); var work = Win32.Monitor(pointer).rcWork; double dpi = Win32.Scale(pointer);
        int width = Math.Min((int)(1200 * dpi), work.Width - 48), height = Math.Min((int)(900 * dpi), work.Height - 48);
        AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(work.Left + (work.Width - width) / 2, work.Top + (work.Height - height) / 2, width, height));
        var createdTabs=new List<SettingsTabs>();
        Action? queueTabInk=null;
        SettingsTabs NewTabs(){
            var tabs=new SettingsTabs{Margin=new Thickness(28,0,0,0),HeaderRightInset=28};
            createdTabs.Add(tabs);tabs.SelectionChanged+=(_,_)=>queueTabInk?.Invoke();return tabs;
        }
        FrameworkElement DotPage(){
            var tabs=NewTabs();
            tabs.Items.Add(new SettingsTab{Header=Localization.T("圆点设置"),Content=SettingsScroll(floating)});
            tabs.Items.Add(new SettingsTab{Header=Localization.T("环形菜单设置"),Content=SettingsScroll(gestures)});
            tabs.SelectionChanged+=(_,e)=>{if(ReferenceEquals(e.OriginalSource,tabs)&&tabs.SelectedIndex==1&&gestures.Children.Count==0)BuildGestures();};
            return WithProfile(ballProfileHost,tabs);
        }
        FrameworkElement ArkPage(){
            var tabs=NewTabs();
            tabs.Items.Add(new SettingsTab{Header=Localization.T("方舟设置"),Content=SettingsScroll(ark)});
            tabs.Items.Add(new SettingsTab{Header=Localization.T("随行气泡设置"),Content=BubblePage()});
            tabs.SelectionChanged+=(_,e)=>{if(!rebuildingBubbleTabs&&ReferenceEquals(e.OriginalSource,tabs)&&tabs.SelectedIndex==1&&bubbleTabs.Items.Count==0)BuildBubbleTabs();};
            return WithProfile(bubbleProfileHost,tabs);
        }
        FrameworkElement DialPage(){
            var tabs=NewTabs();
            tabs.Items.Add(new SettingsTab{Header=Localization.T("样式设置"),Content=SettingsScroll(dialStyle)});
            tabs.Items.Add(new SettingsTab{Header=Localization.T("功能设置"),Content=SettingsScroll(dialTools)});
            tabs.SelectionChanged+=(_,e)=>{if(ReferenceEquals(e.OriginalSource,tabs)&&tabs.SelectedIndex==1&&dialTools.Children.Count==0)BuildDialTools();};
            return WithProfile(dialProfileHost,tabs);
        }
        FrameworkElement GesturePage(){
            var tabs=NewTabs();
            tabs.Items.Add(new SettingsTab{Header=Localization.T("手势设置"),Content=WithProfile(gestureProfileHost,SettingsScroll(multiTouch))});
            tabs.Items.Add(new SettingsTab{Header=Localization.T("屏幕边缘手势"),Content=SettingsScroll(edges)});
            return tabs;
        }
        SystemInputPage? keyboardPage=null;

        void BuildInput(SettingsTabs inputPage){
            var input=backend.InputControl;
            StackPanel keyboardContent;
            if(input!=null){keyboardPage=new SystemInputPage(input,store){Padding=new Thickness(0,0,0,28)};keyboardContent=keyboardPage;}
            else {keyboardContent=new StackPanel{Padding=new Thickness(28)};keyboardContent.Children.Add(Ui.Description(backend is StartupSettingsBackend?"触摸服务暂未连接，实时键盘设置不可用。":"Native keyboard experiment is not connected in this acceptance build."));}inputPage.Items.Add(new SettingsTab{Header = TouchAssistant.Services.Localization.T("触摸键盘 · 实验性"),Content=SettingsScroll(keyboardContent)});var pad=new StackPanel{Spacing=16,Padding=new Thickness(0,0,0,28)};var options=store.Value.VirtualTouchpad;pad.Children.Add(SettingToggle("显示TT触摸板",()=>options.Enabled,v=>options.Enabled=v));pad.Children.Add(SettingToggle("晃动关闭",()=>options.ShakeToClose,v=>options.ShakeToClose=v));pad.Children.Add(Ui.Description("拖动右下角可改变大小；按住顶部横条快速来回晃动可关闭。顶部横条移动位置；单指移动和点击，双指点击右键、双指滑动滚动，三指点击中键。一指保持、另一指滑动可左键拖动；两指保持、第三指在中间上下滑动控制滚轮。左右按键区可以按住配合拖动；放在侧边时，上方为左键、下方为右键。",14));AddSlider("触摸板不透明度",options.Opacity*100,100,1,"%",v=>options.Opacity=v/100,0,pad);AddSlider("闲置不透明度",options.IdleOpacity*100,100,1,"%",v=>options.IdleOpacity=v/100,0,pad);AddSlider("宽度",options.Width,900,1,"DIP",v=>options.Width=v,180,pad);AddSlider("高度",options.Height,700,1,"DIP",v=>options.Height=v,140,pad);var placements=new[]{"Bottom","Top","Left","Right"};var buttonPlacement=ChoiceTiles("左右按键位置",new[]{"底部 · 左右排列","顶部 · 左右排列","左侧 · 上下排列","右侧 · 上下排列"},Array.IndexOf(placements,options.EffectiveButtonPlacement),i=>{options.ButtonPlacement=placements[i];options.ButtonsOnTop=options.ButtonPlacement=="Top";store.Save();});pad.Children.Insert(2,buttonPlacement);AddSlider("鼠标滚轮宽度",options.MiddleWidth,160,1,"DIP",v=>options.MiddleWidth=v,20,pad);AddSlider("鼠标滚轮高度",options.MiddleHeight,120,1,"DIP",v=>options.MiddleHeight=v,24,pad);pad.Children.Add(Ui.Description("左右按键位于侧边时，滚轮高度随按键区域保持一致，仅宽度设置生效。",14));BuildTouchpadGestures(pad,options);inputPage.Items.Add(new SettingsTab{Header = TouchAssistant.Services.Localization.T("TT触摸板"),Content=SettingsScroll(pad)});}
        FrameworkElement InputPage(){var tabs=NewTabs();BuildInput(tabs);return new ScrollViewer{Content=tabs,VerticalScrollMode=ScrollMode.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Disabled};}
        FrameworkElement?[] pages = { SettingsScroll(basic), null,null,null,null,null,null,null,null,null,null,null,null };
        bool snapshotOnly=backend is StartupSettingsBackend{ReadOnly:true};
        var readOnlyPages=new ContentControl?[pages.Length];
        string[] names = { "基础设置", "触控圆点", "快捷方舟", "虚拟 Dial", "手势设置", "键盘和鼠标", "使用说明", "更新", "虚拟摇杆和按钮", "外观设置", "实体按键", "URL 接口", "自动化" };
        string[] icons = { "\uE713", "\uEA3A", "\uECA5", "\uE958", "\uE8AB", "\uE765", "\uE8A5", "\uE81C", "\uECE9", "\uE790", "\uE7FC", "\uE71B", "\uE945" };
        foreach (int i in new[]{0,9,1,2,3,4,8,5,10,11,12,7}) navigation.MenuItems.Add(new NavigationViewItem { Content = Localization.T(names[i]), Icon = new FontIcon { Glyph = icons[i] }, Tag = i });
        FrameworkElement WrapPage(int i,FrameworkElement body){var page=new Grid();page.RowDefinitions.Add(new(){Height=GridLength.Auto});page.RowDefinitions.Add(new());var heading=Ui.Text(names[i],28);heading.Margin=new Thickness(28,18,28,16);page.Children.Add(heading);Grid.SetRow(body,1);page.Children.Add(body);return page;}
        for(int i=0;i<pages.Length;i++)if(pages[i] is {} body)pages[i]=WrapPage(i,body);
        Windows.Foundation.TypedEventHandler<NavigationView,NavigationViewSelectionChangedEventArgs> selectPage = (_, e) => { if (e.SelectedItem is NavigationViewItem item && item.Tag is int index) { bool firstPage=pages[index]==null;pages[index]??=WrapPage(index,index switch{1=>DotPage(),2=>ArkPage(),3=>DialPage(),4=>GesturePage(),5=>InputPage(),7=>UpdatesPage(),8=>BuildGamepadPage(),9=>SettingsScroll(appearance),10=>SettingsScroll(physicalKeys),11=>UrlPage(),12=>SettingsScroll(automation),_=>new Grid()});if(index==12&&automation.Children.Count==0)BuildAutomation();if(index==9&&!appearanceBuilt)BuildAppearance();if(index==1&&floating.Children.Count==0)BuildFloating();if(index==4&&edges.Children.Count==0){BuildEdges();BuildMultiTouch();gestureProfileHost.Margin=new Thickness(0,0,0,16);}if(index==8&&(firstPage||gamepadPage.Children.Count==0))BuildGamepad();if(index==10&&physicalKeys.Children.Count==0)BuildPhysicalKeys();if(index==2 && ark.Children.Count==0) BuildArk();if(index==3&&dialStyle.Children.Count==0)BuildDialStyle();navigation.Header=null;navigation.Content=snapshotOnly?(readOnlyPages[index]??=new ContentControl{Content=pages[index],IsEnabled=false,HorizontalContentAlignment=HorizontalAlignment.Stretch,VerticalContentAlignment=VerticalAlignment.Stretch}):pages[index];Diagnostics.Event("Settings","打开页面 "+index); } };
        navigation.SelectionChanged+=selectPage;
        navigation.Background=Ui.Brush(0,0,0,0);foreach(var resource in new[]{"NavigationViewDefaultPaneBackground","NavigationViewExpandedPaneBackground","NavigationViewContentBackground","NavigationViewContentBorderBrush","NavigationViewContentGridBorderBrush","NavigationViewPaneBorderBrush"})navigation.Resources[resource]=Ui.Brush(0,0,0,0);
        var shell=new Grid();shell.RowDefinitions.Add(new(){Height=new GridLength(32)});shell.RowDefinitions.Add(new());
        var titleBar=new Grid{Background=Ui.Brush(0,0,0,0)};var titleText=Ui.Text("TouchToys · 设置",12);titleText.Margin=new Thickness(42,0,140,0);var titleIcon=new Image{Source=new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(System.IO.Path.Combine(AppContext.BaseDirectory,"Assets","TouchToys.png"))),Width=18,Height=18,HorizontalAlignment=HorizontalAlignment.Left,Margin=new Thickness(16,0,0,0)};titleBar.Children.Add(titleIcon);titleText.VerticalAlignment=VerticalAlignment.Center;titleBar.Children.Add(titleText);shell.Children.Add(titleBar);Grid.SetRow(navigation,1);
        if(backend is StartupSettingsBackend{ReadOnly:true} snapshotBackend){
            shell.RowDefinitions.Add(new());
            shell.RowDefinitions[1].Height=GridLength.Auto;
            Grid.SetRow(navigation,2);
            var status=new StackPanel{Spacing=8,Margin=new Thickness(20,4,20,8)};
            startupAvailability=new InfoBar{IsOpen=true,IsClosable=false,Severity=InfoBarSeverity.Informational,
                Title=Localization.T("设置暂时为只读"),
                Message=Localization.T("另一个进程正在使用设置。可以浏览各页，不会覆盖保存。")};
            status.Children.Add(startupAvailability);
            status.Children.Add(Ui.Button("重新连接输入功能",snapshotBackend.Retry));
            Grid.SetRow(status,1);shell.Children.Add(status);
        }
        shell.Children.Add(navigation);Content=shell;var panelAccent=new Border{IsHitTestVisible=false,BorderThickness=new Thickness(1),CornerRadius=new CornerRadius(8),HorizontalAlignment=HorizontalAlignment.Stretch,VerticalAlignment=VerticalAlignment.Stretch};Grid.SetRowSpan(panelAccent,2);shell.Children.Add(panelAccent);ExtendsContentIntoTitleBar=true;SetTitleBar(titleBar);
        void ThemeTitle(){bool dark=shell.ActualTheme==ElementTheme.Dark;AppWindow.TitleBar.ButtonBackgroundColor=Microsoft.UI.Colors.Transparent;AppWindow.TitleBar.ButtonInactiveBackgroundColor=Microsoft.UI.Colors.Transparent;AppWindow.TitleBar.ButtonForegroundColor=dark?Microsoft.UI.Colors.White:Microsoft.UI.Colors.Black;AppWindow.TitleBar.ButtonInactiveForegroundColor=dark?Microsoft.UI.Colors.LightGray:Microsoft.UI.Colors.DimGray;}
        void RefreshMaterialInk(){
 bool dark=shell.ActualTheme==ElementTheme.Dark;
 shell.Background=store.Value.MaterialFor("Settings")==PanelMaterial.Solid?(dark?Ui.Brush(32,32,32):Ui.Brush(243,243,243)):new SolidColorBrush(Microsoft.UI.Colors.Transparent);
 foreach(var description in FindVisualChildren<TextBlock>(shell).Where(t=>Equals(t.Tag,"Description")))description.Foreground=dark?Ui.Brush(255,255,255,165):Ui.Brush(0,0,0,155);
 if(gamepadSticky!=null){gamepadSticky.RequestedTheme=dark?ElementTheme.Dark:ElementTheme.Light;gamepadSticky.Background=dark?Ui.Brush(32,32,32):Ui.Brush(243,243,243);}
 var ink=new SolidColorBrush(dark?Microsoft.UI.Colors.White:Microsoft.UI.Colors.Black);
 foreach(var item in navigation.MenuItems.OfType<NavigationViewItem>()){item.Foreground=ink;if(item.Icon!=null)item.Icon.Foreground=ink;}
 foreach(var selector in basic.Children.OfType<ComboBox>().Where(c=>Equals(c.Tag,"GlassSolidSelector"))){
  selector.ClearValue(Control.BackgroundProperty);
  selector.ClearValue(Control.ForegroundProperty);
 }
}
SolidColorBrush? cachedOutline=null,cachedTabAccent=null;ElementTheme outlineTheme=ElementTheme.Default;
void UpdatePaneToggleInk(object? sender,object args){
 if(closed)return;if(cachedOutline==null||outlineTheme!=shell.ActualTheme){outlineTheme=shell.ActualTheme;cachedOutline=outlineTheme==ElementTheme.Dark?Ui.Brush(255,255,255,35):Ui.Brush(0,0,0,35);}
 var brush=cachedOutline;
 void Outline(DependencyObject node,bool contained){
  if(node is SettingsTabs tabs){var accentColor=PanelPalette.Accent(store.Value,"Settings");if(cachedTabAccent==null||cachedTabAccent.Color!=accentColor)cachedTabAccent=new SolidColorBrush(accentColor);tabs.ApplyAccent(store.Value.MaterialFor("Settings")==PanelMaterial.Mica?cachedTabAccent:AccentTheme.Brush);}
  if(node is FrameworkElement tagged&&Equals(tagged.Tag,"SettingsTabHeader"))return;
  if(node is Slider||node is FrameworkElement tile&&Equals(tile.Tag,"ChoiceTile"))return;
  if(node is Grid surface&&surface.CornerRadius.TopLeft>0&&surface.Background!=null){surface.BorderBrush=brush;surface.BorderThickness=new Thickness(contained?0:1);contained=true;}
  if(node is Border border&&border.CornerRadius.TopLeft>0){bool card=!contained&&border.Background!=null;border.BorderThickness=new Thickness(card?1:0);if(card)border.BorderBrush=brush;contained|=card;}
  if(node is Expander expander){expander.BorderBrush=brush;expander.BorderThickness=new Thickness(contained?0:1);if(expander.Content is DependencyObject body)Outline(body,true);if(expander.Header is DependencyObject header)Outline(header,true);return;}
  if(node is Control control&&control is ComboBox or NumberBox or Button or TextBox){if(control.BorderBrush is not SolidColorBrush current||current.Color!=brush.Color)control.BorderBrush=brush;control.BorderThickness=new Thickness(1);return;}
  for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)Outline(VisualTreeHelper.GetChild(node,i),contained);
 }
 // Keep the established card/control outlines; only the outer shell separator
 // requested by the user is removed.
 if(navigation.Content is DependencyObject page)Outline(page,false);
 panelAccent.Visibility=Visibility.Collapsed;
 if(closed)return;
 bool white=shell.ActualTheme==ElementTheme.Dark;
 var color=white?Microsoft.UI.Colors.White:Microsoft.UI.Colors.Black;
 void Visit(DependencyObject node,bool toggle){
  toggle|=node is Button{Name:"TogglePaneButton"};
  DependencyProperty? property=toggle?node is IconElement?IconElement.ForegroundProperty:node is TextBlock?TextBlock.ForegroundProperty:node is Button?Control.ForegroundProperty:null:null;
  if(property!=null&&(node.GetValue(property) is not SolidColorBrush ink||ink.Color!=color))node.SetValue(property,new SolidColorBrush(color));
  for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)Visit(VisualTreeHelper.GetChild(node,i),toggle);
 }
 Visit(navigation,false);
}
bool inkQueued=false;
void QueueInk(){if(closed||inkQueued)return;inkQueued=true;DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low,()=>{inkQueued=false;if(!closed)UpdatePaneToggleInk(null,EventArgs.Empty);});}
void InkSelection(NavigationView sender,NavigationViewSelectionChangedEventArgs args)=>QueueInk();
void InkSize(object sender,SizeChangedEventArgs args)=>QueueInk();
queueTabInk=QueueInk;queueBubbleInk=QueueInk;
void ShellLoaded(object sender,RoutedEventArgs args)=>QueueInk();
navigation.SelectionChanged+=InkSelection;shell.SizeChanged+=InkSize;shell.Loaded+=ShellLoaded;
void ShellThemeChanged(FrameworkElement sender,object args){ThemeTitle();RefreshMaterialInk();QueueInk();}
        void MaterialTitleChanged()=>DispatcherQueue.TryEnqueue(()=>{if(!closed){ThemeTitle();RefreshMaterialInk();QueueInk();}});
        store.Changed+=MaterialTitleChanged;
        shell.ActualThemeChanged+=ShellThemeChanged;ThemeTitle();navigation.SelectedItem = navigation.MenuItems[0];
        BuildBasic();
        void ApplyColorMode(){PanelPalette.Apply(shell,store.Value,"Settings");shell.RequestedTheme=store.Value.ColorModeFor("Settings")==1?ElementTheme.Dark:store.Value.ColorModeFor("Settings")==2?ElementTheme.Light:ElementTheme.Default;}
        applyAppearanceColorMode=ApplyColorMode;ApplyColorMode();RefreshMaterialInk();

        store.Changed+=SettingsSaved; Activated+=WindowActivated;
        void WindowClosed(object sender,WindowEventArgs args) {try{FlushPendingSave();}catch(Exception error)when(!backend.RuntimeAvailable){backend.Report(error.Message);}pendingSave?.Dispose();pendingSave=null;Closed-=WindowClosed;Activated-=WindowActivated;AppWindow.Closing-=WindowClosing;shell.ActualThemeChanged-=ShellThemeChanged;navigation.SelectionChanged-=InkSelection;shell.SizeChanged-=InkSize;shell.Loaded-=ShellLoaded;store.Changed-=MaterialTitleChanged;closed=true;keyboardPage?.Dispose();keyboardPage=null;store.Changed-=SettingsSaved;ClearSwitchBindings();navigation.SelectionChanged-=selectPage;navigation.Content=null;navigation.MenuItems.Clear();foreach(var snapshotPage in readOnlyPages)if(snapshotPage!=null)snapshotPage.Content=null;foreach(var tabs in createdTabs)tabs.Items.Clear();createdTabs.Clear();queueTabInk=null;foreach(var page in pages)if(page is Grid grid)grid.Children.Clear();Array.Clear(pages);SystemBackdrop=null;foreach(var panel in new[]{basic,floatingBacking,gesturesBacking,multiTouchBacking,edgesBacking,arkBacking,dialStyleBacking,dialToolsBacking,gamepadPageBacking,appearanceBacking,physicalKeysBacking})panel?.Children.Clear();queueBubbleInk=null;bubbleTabsBacking?.Items.Clear();bubbleCache.Clear();foreach(var host in new[]{ballProfileHostBacking,dialProfileHostBacking,gestureProfileHostBacking,bubbleProfileHostBacking})if(host!=null)host.Content=null;applyAppearanceColorMode=null;Content=null;shell.Children.Clear();RetireClosedVisualReferences();}
        Closed+=WindowClosed;

    }
    // Only after the real Closed route has detached the tree and completed all
    // normal persistence/input cleanup. The window projection can outlive its HWND.
    private void RetireClosedVisualReferences()
    {
        // Sticky proxy buttons capture their source buttons; detach that secondary tree.
        gamepadStickyActions?.Children.Clear();
        if(gamepadScroll!=null)gamepadScroll.Content=null;
        if(gamepadSticky!=null)gamepadSticky.Child=null;
        compatibilityOptionsPanel?.Children.Clear();
        gamepadScroll=null;gamepadSticky=null;gamepadStickyName=null;gamepadStickyActions=null;
        gamepadLayoutName=null;gamepadLayoutPicker=null;compatibilityOptionsPanel=null;wideRangeOptionsPanel=null;edgeCompatibilitySwitch=null;automationBacking=null;
        gamepadPageBacking=null;physicalKeysBacking=null;appearanceBacking=null;floatingBacking=null;
        gesturesBacking=null;multiTouchBacking=null;edgesBacking=null;arkBacking=null;
        dialStyleBacking=null;dialToolsBacking=null;bubbleTabsBacking=null;
        ballProfileHostBacking=null;dialProfileHostBacking=null;gestureProfileHostBacking=null;bubbleProfileHostBacking=null;
        basic=null!;navigation=null!;
    }
    private bool appearanceBuilt; private Action? applyAppearanceColorMode;
    private void BuildAppearance(){
        appearanceBuilt=true;
        if(appearance.Children.Count==0){
            var colorMode=new ComboBox{Header=Localization.T("颜色模式"),ItemsSource=new[]{Localization.T("跟随系统"),Localization.T("深色"),Localization.T("浅色")},SelectedIndex=Math.Clamp(store.Value.AppearanceColorMode,0,2),HorizontalAlignment=HorizontalAlignment.Stretch};
            appearance.Children.Insert(0,colorMode);
            colorMode.SelectionChanged+=(_,_)=>{if(colorMode.SelectedIndex<0)return;store.Value.AppearanceColorMode=colorMode.SelectedIndex;applyAppearanceColorMode?.Invoke();store.Save();};
        }
        while(appearance.Children.Count>0){if(appearance.Children[0] is ComboBox existing&&Equals(existing.Header,Localization.T("颜色模式"))){while(appearance.Children.Count>1)appearance.Children.RemoveAt(1);break;}appearance.Children.RemoveAt(0);}
        var choices=new[]{PanelMaterial.Solid,PanelMaterial.Mica,PanelMaterial.Acrylic};
        var labels=new[]{"\u7eaf\u8272","\u4e91\u6bcd","\u4e9a\u514b\u529b"}.Select(Localization.T).ToArray();
        var independent=new StackPanel{Spacing=12};
        var selectors=new List<(string Group,ComboBox Selector)>();
        var uniform=new ComboBox{Header=Localization.T("面板材质"),ItemsSource=labels,SelectedIndex=Array.IndexOf(choices,store.Value.MaterialFor("Settings")),HorizontalAlignment=HorizontalAlignment.Stretch};
        var materialGroup=new StackPanel{Spacing=12};var uniformTiles=ChoiceTiles("面板材质",labels,uniform.SelectedIndex,i=>uniform.SelectedIndex=i);materialGroup.Children.Add(uniformTiles);appearance.Children.Add(Ui.Card(materialGroup));
        bool synchronizing=false;
        var customControls=new StackPanel{Spacing=8,Visibility=Visibility.Collapsed};
        void ShowCustomControls(){
            bool show=Native.PanelAtriumBridge.AcceptanceChoiceAvailable&&
                            (store.Value.AtriumFor("ControlCenter")==PanelMaterial.CustomGlass||store.Value.AtriumFor("Stage")==PanelMaterial.CustomGlass);
            if(show&&customControls.Children.Count==0){
                customControls.Children.Add(Ui.Description("\u81ea\u5b9a\u4e49\u73bb\u7483\u53c2\u6570\uff08\u5171\u4eab\u8bbe\u7f6e\uff0c\u4ec5\u5f71\u54cd\u9009\u62e9\u81ea\u5b9a\u4e49\u7684\u9762\u677f\uff09"));
                BuildCustomGlassControls(store.Value,customControls);
            }
            if(!show)customControls.Children.Clear();
            customControls.Visibility=show?Visibility.Visible:Visibility.Collapsed;
        }
        foreach(var entry in new[]{("ControlCenter","控制中心"),("Settings","设置"),("Stage","侧边任务列表")}){
            var group=entry.Item1;
            bool atriumAvailable=Native.PanelAtriumBridge.AcceptanceChoiceAvailable&&Settings.SupportsAtrium(group);
            var panelChoices=atriumAvailable?choices.Concat(new[]{PanelMaterial.LiquidGlass,PanelMaterial.FrostedGlass,PanelMaterial.CustomGlass}).ToArray():choices;
            var panelLabels=atriumAvailable?labels.Concat(new[]{"Atrium",Localization.T("\u78e8\u7802\u73bb\u7483"),Localization.T("\u81ea\u5b9a\u4e49\u73bb\u7483")}).ToArray():labels;
            var selector=new ComboBox{Header=Localization.T(entry.Item2),ItemsSource=panelLabels,SelectedIndex=Array.IndexOf(panelChoices,store.Value.MaterialChoiceFor(group,atriumAvailable)),HorizontalAlignment=HorizontalAlignment.Stretch};
            selector.SelectionChanged+=(_,_)=>{if(synchronizing||selector.SelectedIndex<0)return;store.Value.PanelMaterials[group]=panelChoices[selector.SelectedIndex];store.Save();ShowCustomControls();};selectors.Add((group,selector));independent.Children.Add(selector);
        }
        uniform.SelectionChanged+=(_,_)=>{if(uniform.SelectedIndex<0)return;synchronizing=true;try{store.Value.PanelMaterial=choices[uniform.SelectedIndex];foreach(var item in selectors){store.Value.PanelMaterials[item.Group]=store.Value.PanelMaterial;item.Selector.SelectedIndex=Array.IndexOf(choices,store.Value.PanelMaterials[item.Group]);}}finally{synchronizing=false;}store.Save();ShowCustomControls();};
        materialGroup.Children.Add(new Expander{Header=Localization.T("分别设置面板材质"),Content=independent,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch});
        if(Native.PanelAtriumBridge.AcceptanceChoiceAvailable){
            var captureStatus=Ui.Description(Native.PanelAtriumBridge.BorderlessAllowed()
                ?"\u65e0\u8fb9\u6846\u56fe\u5f62\u6355\u83b7\u5df2\u6388\u6743"
                :"\u73bb\u7483\u6750\u8d28\u9700\u8981 Windows \u65e0\u8fb9\u6846\u56fe\u5f62\u6355\u83b7\u6388\u6743\uff1b\u672a\u6388\u6743\u65f6\u4f7f\u7528 Acrylic\u3002");
            var authorize=new Button{Content=Localization.T("\u6388\u6743\u65e0\u8fb9\u6846\u73bb\u7483\u6355\u83b7")};
            authorize.Click+=async(_,_)=>{
                authorize.IsEnabled=false;
                try{
                    bool allowed=await Native.PanelAtriumBridge.RequestBorderlessAsync();
                    captureStatus.Text=Localization.T(allowed?"\u6388\u6743\u6210\u529f\uff0c\u8bf7\u91cd\u65b0\u6253\u5f00\u9762\u677f":"\u672a\u6388\u6743\uff0c\u4fdd\u7559 Acrylic \u6750\u8d28");
                }finally{authorize.IsEnabled=true;}
            };
            independent.Children.Add(captureStatus);independent.Children.Add(authorize);
            independent.Children.Add(customControls);ShowCustomControls();
        }
        var transitions=new StackPanel{Spacing=12};var modes=new[]{"Fade","Slide"};var modeLabels=new[]{"淡入淡出","滑动进出"}.Select(Localization.T).ToArray();
        var globalTransition=new ComboBox{Header=Localization.T("面板显示方式"),ItemsSource=modeLabels,SelectedIndex=Array.IndexOf(modes,store.Value.PanelTransition),HorizontalAlignment=HorizontalAlignment.Stretch};var transitionGroup=new StackPanel{Spacing=12};transitionGroup.Children.Add(ChoiceTiles("面板显示方式",modeLabels,globalTransition.SelectedIndex,i=>globalTransition.SelectedIndex=i));appearance.Children.Add(Ui.Card(transitionGroup));
        var transitionSelectors=new List<ComboBox>();bool syncingTransitions=false;
        foreach(var group in new[]{"ControlCenter","Stage"}){var selection=new ComboBox{Header=Localization.T(group=="Stage"?"侧边任务列表":"控制中心"),ItemsSource=modeLabels,SelectedIndex=Math.Max(0,Array.IndexOf(modes,store.Value.TransitionFor(group))),HorizontalAlignment=HorizontalAlignment.Stretch};selection.SelectionChanged+=(_,_)=>{if(!syncingTransitions&&selection.SelectedIndex>=0){store.Value.PanelTransitions[group]=modes[selection.SelectedIndex];store.Save();}};transitionSelectors.Add(selection);transitions.Children.Add(selection);}
        globalTransition.SelectionChanged+=(_,_)=>{if(globalTransition.SelectedIndex<0)return;syncingTransitions=true;store.Value.PanelTransition=modes[globalTransition.SelectedIndex];store.Value.PanelTransitions.Clear();foreach(var selection in transitionSelectors)selection.SelectedIndex=globalTransition.SelectedIndex;syncingTransitions=false;store.Save();};var separateTransition=new Expander{Header=Localization.T("分别设置显示方式"),Content=transitions,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch,BorderBrush=new SolidColorBrush(Windows.UI.Color.FromArgb(55,128,128,128)),BorderThickness=new Thickness(1)};transitionGroup.Children.Add(separateTransition);
        var s = store.Value;
        AddSlider("控制中心缩放",s.ControlCenterScale*100,300,5,"%",v=>s.ControlCenterScale=v/100,50,appearance);
        AddSlider("控制中心面板圆角",s.ControlCenterCornerRadius,64,1,"DIP",v=>s.ControlCenterCornerRadius=v,0,appearance);
        appearance.Children.Add(Ui.Description("控制中心缩放到和屏幕边缘或任务栏之间最小间距后不会再放大",12));
        AddSlider("快捷启动应用间距",s.LauncherSpacing,20,1,"DIP",v=>s.LauncherSpacing=v,target:appearance);
        var accent = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("高亮颜色跟随 Windows 主题色"), IsOn = s.UseSystemAccent };
        BindSwitch(accent,()=>store.Value.UseSystemAccent,v=>store.Value.UseSystemAccent=v); var accentGroup=new StackPanel{Spacing=12};accentGroup.Children.Add(accent);appearance.Children.Add(Ui.Card(accentGroup));
        accentGroup.Children.Add(ColorEditor("自定义高亮颜色",s.AccentColor,c=>{s.AccentColor=c;s.UseSystemAccent=false;accent.IsOn=false;store.Save();}));
        var statusBadge = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("任务栏隐藏时显示 Wi-Fi 和电量"), IsOn = store.Value.ShowSystemStatusBadge };
        BindSwitch(statusBadge,()=>store.Value.ShowSystemStatusBadge,v=>store.Value.ShowSystemStatusBadge=v); appearance.Children.Add(Ui.Card(statusBadge));
        appearance.Children.Add(Ui.Description("任务栏自动隐藏时，呼出控制中心或侧边任务列表会在右下角显示 Wi-Fi 和电量。",12));
    }
    // Import replaces the model; refresh the same already-realized categories
    // rather than creating controls for pages the user has never opened.
    private void RefreshImportedPages()
    {
        BuildBasic();
        if(automationBacking!=null)BuildAutomation();
        if(floatingBacking?.Children.Count>0)BuildFloating();
        if(gesturesBacking?.Children.Count>0)BuildGestures();
        if(edgesBacking!=null||multiTouchBacking!=null){BuildEdges();BuildMultiTouch();}
        if(arkBacking!=null)BuildArk();
        if(dialStyleBacking?.Children.Count>0)BuildDialStyle();
        if(dialToolsBacking?.Children.Count>0)BuildDialTools();
        if(gamepadPageBacking!=null)BuildGamepad();
    }
#if DEBUG
    internal void CheckLazyImport(bool eagerProbe)
    {
        CheckUnvisitedCategoryControls();
        var imported=CopyConfig(store.Value);
        store.Import(imported);
        if(eagerProbe){
            // Original import refresh sequence, for isolated comparison only.
            BuildBasic();BuildFloating();BuildGestures();BuildEdges();BuildMultiTouch();BuildArk();BuildDialStyle();BuildDialTools();BuildGamepad();
        }else{
            RefreshImportedPages();
            CheckUnvisitedCategoryControls();
        }
    }
    internal void CheckVisitedImport()
    {
        ShowPageForCapture(1);ShowPageForCapture(0);
        var prior=floatingBacking?.Children.FirstOrDefault();
        if(prior==null)throw new InvalidOperationException("Visited page not built");
        var imported=CopyConfig(store.Value);imported.BallSize=imported.BallSize==60?62:60;
        store.Import(imported);RefreshImportedPages();
        var size=floating.Children.OfType<Border>().Select(b=>b.Child).OfType<StackPanel>()
            .SelectMany(p=>p.Children.OfType<Grid>()).SelectMany(g=>g.Children.OfType<Slider>())
            .SingleOrDefault(s=>Microsoft.UI.Xaml.Automation.AutomationProperties.GetName(s)==Localization.T("\u89e6\u63a7\u5706\u70b9\u5927\u5c0f"));
        if(size==null||Math.Abs(size.Value-imported.BallSize)>.01)throw new InvalidOperationException("Imported size not refreshed");
        if(floatingBacking?.Children.Count==0||ReferenceEquals(prior,floatingBacking?.Children.FirstOrDefault()))throw new InvalidOperationException("Visited page not refreshed");
        if(arkBacking!=null||dialStyleBacking!=null||edgesBacking!=null||gamepadPageBacking!=null||gesturesBacking?.Children.Count>0)throw new InvalidOperationException("Unvisited page built during second import");
        CheckLazyNavigation();
    }
#endif

    private void BuildAutomation(){
        automation.Children.Clear();
        var tabletOnly=new ToggleSwitch{Header=Localization.T("笔记本形态下启用极简核心"),IsOn=store.Value.RunOnlyInTabletMode};
        BindSwitch(tabletOnly,()=>store.Value.RunOnlyInTabletMode,v=>store.Value.RunOnlyInTabletMode=v);
        var tabletOptions=new StackPanel{Spacing=6};
        tabletOptions.Children.Add(tabletOnly);
        tabletOptions.Children.Add(Ui.Description("开启后在笔记本形态下关闭TouchToys功能，仅保留极低占用的监听核心（关闭设置界面后生效）。进入平板模式后自动启用TouchToys",12));
        automation.Children.Add(Ui.Card(tabletOptions));
        automation.Children.Add(SettingToggle("切换模式时提醒",()=>store.Value.ShowModeSwitchNotifications,v=>store.Value.ShowModeSwitchNotifications=v));
    }
    private void BuildBasic()
    {
        if(appearanceBuilt)BuildAppearance();
        ForgetBasicSwitches();basic.Children.Clear();
        if(backend is StartupSettingsBackend{ReadOnly:false} startupBackend){
            startupAvailability=new InfoBar{
                IsOpen=true,IsClosable=false,Severity=InfoBarSeverity.Informational,
                Title=Localization.T("触摸服务暂未连接"),
                Message=Localization.T("可以照常浏览和修改设置，实时触摸操作暂不可用。")
            };
            basic.Children.Add(startupAvailability);
            basic.Children.Add(Ui.Button("重新连接输入功能",startupBackend.Retry));
        }
        if(backend is not StartupSettingsBackend{ReadOnly:true})basic.Children.Add(Ui.Description("每次更改都会自动保存。"));
        var language=new ComboBox{Tag="GlassSolidSelector",Header=Localization.T("语言"),ItemsSource=Localization.Names,SelectedIndex=Math.Max(0,Array.IndexOf(Localization.Codes,store.Value.Language)),HorizontalAlignment=HorizontalAlignment.Stretch};
        language.SelectionChanged+=(_,_)=>{if(language.SelectedIndex<0)return;store.Value.Language=Localization.Codes[language.SelectedIndex];Localization.Use(store.Value.Language);store.Save();backend.ReopenSettings();};basic.Children.Add(language);
        var transfer=new StackPanel{Spacing=8};transfer.Children.Add(Ui.Text("设置导入与导出",18));
        transfer.Children.Add(Ui.Description("包含所有应用内设置、功能绑定、快捷启动和自定义图标。不会复制应用程序或系统开机启动注册；另一台电脑上的应用路径可能需要重新选择。导入前自动备份当前设置。",12));
        var transferStatus=Ui.Text("",12);var transferButtons=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        transferButtons.Children.Add(Ui.Button("导出设置…",()=>{try{var path=Ui.SettingsFile(this,true);if(path==null)return;SettingsTransfer.Export(store.Value,path);transferStatus.Text=TouchAssistant.Services.Localization.T("已导出：")+path;}catch(Exception e){Diagnostics.Error(e,"Settings.Export");transferStatus.Text=TouchAssistant.Services.Localization.T("导出失败：")+e.Message;}}));
        transferButtons.Children.Add(Ui.Button("导入设置…",()=>{try{var path=Ui.SettingsFile(this,false);if(path==null)return;var imported=SettingsTransfer.Read(path,store.StorageDirectory);store.Import(imported);RefreshImportedPages();backend.Report("设置已导入，原设置已备份。");}catch(Exception e){Diagnostics.Error(e,"Settings.Import");transferStatus.Text=TouchAssistant.Services.Localization.T("导入失败：")+e.Message;}}));
        transfer.Children.Add(transferButtons);transfer.Children.Add(transferStatus);
        basic.Children.Add(Ui.Button("退出应用", exit));
        var startup = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("开机自启动"), IsOn = backend.RuntimeAvailable&&StartupRegistration.Enabled,IsEnabled=backend.RuntimeAvailable };
        BindSwitch(startup,()=>backend.RuntimeAvailable&&StartupRegistration.Enabled,async v=>{if(!backend.RuntimeAvailable)return;try{await StartupRegistration.SetEnabledAsync(v);}catch(Exception error){if(!Ui.HostExitStarted){backend.Report(error.Message);startup.IsOn=StartupRegistration.Enabled;}}},true); basic.Children.Add(Ui.Card(startup));
        var guard = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("最大化窗口右上角防误触"), IsOn = store.Value.CloseGuardEnabled, OnContent = TouchAssistant.Services.Localization.T("仅屏蔽关闭按钮的触摸操作"), OffContent = TouchAssistant.Services.Localization.T("关闭") };
        BindSwitch(guard,()=>store.Value.CloseGuardEnabled,v=>store.Value.CloseGuardEnabled=v,true); basic.Children.Add(Ui.Card(guard));
        if(backend is not StartupSettingsBackend)
            basic.Children.Add(Ui.Button("以管理员权限重新启动…", () => backend.RestartElevated()));
        basic.Children.Add(Ui.Description("仅在需要向管理员窗口发送按键时使用；Windows 会请求权限。取消后保持当前运行状态。", 12));
        basic.Children.Add(Ui.Card(transfer));
        var diagnostics=new StackPanel{Spacing=10};diagnostics.Children.Add(Ui.Text("诊断与反馈",18));
        diagnostics.Children.Add(Ui.Description("记录整个应用的运行事件、异常和设备状态。遇到问题时，导出诊断包并附上操作步骤。日志自动轮换保存，不会自动上传。",12));
        var description=new TextBox{Header = TouchAssistant.Services.Localization.T("问题描述（可选）"),AcceptsReturn=true,TextWrapping=TextWrapping.Wrap,MaxLength=2000,PlaceholderText = TouchAssistant.Services.Localization.T("发生时间、正在使用的应用、手指数及操作步骤")};diagnostics.Children.Add(description);
        var diagnosticStatus=Ui.Text("",12);diagnosticStatus.IsTextSelectionEnabled=true;diagnostics.Children.Add(diagnosticStatus);
        diagnostics.Children.Add(Ui.Button("查看日志",()=>{try{System.IO.Directory.CreateDirectory(Diagnostics.DirectoryPath);SystemControl.Launch(Diagnostics.DirectoryPath);}catch(Exception e){diagnosticStatus.Text=e.Message;}}));
        diagnostics.Children.Add(Ui.Button("导出诊断包",async()=>{using var activity=Ui.EnterHostWork();if(activity==null)return;try{var snapshot=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(store.Value))!;string currentStatus=backend.DiagnosticStatus,note=description.Text;string path=await System.Threading.Tasks.Task.Run(()=>Diagnostics.ExportDefault(snapshot,currentStatus,note));if(Ui.HostExitStarted)return;diagnosticStatus.Text=TouchAssistant.Services.Localization.T("已导出：")+path+"。检查后作为附件反馈即可。";diagnosticExport=path;if(!diagnosticTesting){try{SystemControl.Launch(System.IO.Path.GetDirectoryName(path)!);}catch(Exception openError){Diagnostics.Error(openError,"Diagnostics.OpenFolder");diagnosticStatus.Text+=" 文件夹未能自动打开，可复制上方路径。";}}}catch(Exception e){diagnosticError=e;Diagnostics.Error(e,"Diagnostics.Export");diagnosticStatus.Text=TouchAssistant.Services.Localization.T("导出失败：")+e.Message;}}));basic.Children.Add(Ui.Card(diagnostics));
        basic.Children.Add(Ui.Text($"TouchToys V{AppVersion.Display} · 夜冷星灼", 14));
        basic.Children.Add(new HyperlinkButton { Content=TouchAssistant.Services.Localization.T("xingzhuo1989@live.cn"), NavigateUri = new Uri("mailto:xingzhuo1989@live.cn"), Padding = new Thickness(0), MinHeight = 44 });
        basic.Children.Add(Ui.Text("QQ群：329323576",14));
        basic.Children.Add(Ui.Button("恢复默认设置", async () =>
        {
            var dialog = new ContentDialog { XamlRoot = ((FrameworkElement)Content).XamlRoot, Title=TouchAssistant.Services.Localization.T("恢复默认设置？"), Content=TouchAssistant.Services.Localization.T("将重置基础参数和手势绑定；已添加的应用快捷启动保留。"), PrimaryButtonText = TouchAssistant.Services.Localization.T("恢复默认"), CloseButtonText = TouchAssistant.Services.Localization.T("取消") };
            if (await Ui.ShowContentDialogAsync(dialog) == ContentDialogResult.Primary&&!Ui.HostExitStarted&&!closed)
            {
                try{RestoreDefaultsCore();backend.ReopenSettings();}catch(Exception error){Diagnostics.Error(error,"Settings.Reset");backend.Report("恢复默认失败，请重试或导出诊断信息。");}
            }
        }));
    }
    internal async System.Threading.Tasks.Task CheckV0830Async()
    {
        if(navigation.MenuItems.OfType<NavigationViewItem>().Any(i=>Equals(i.Tag,6)))throw new InvalidOperationException("Guide navigation still exists");
        ShowPageForCapture(0);await System.Threading.Tasks.Task.Delay(100);
        if(!basic.Children.OfType<ComboBox>().Any(c=>Equals(c.Header,Localization.T("语言"))))throw new InvalidOperationException("Language selector missing");
        if(basic.Children.OfType<StackPanel>().Any(p=>p.Children.OfType<Button>().Any(b=>Equals(b.Content,Localization.T("解锁应用绑定"))||Equals(b.Content,Localization.T("恢复购买")))))throw new InvalidOperationException("Paid purchase UI must not be present in the free product.");
        ShowPageForCapture(5,1);await System.Threading.Tasks.Task.Delay(100);
        if(CurrentPage is not ScrollViewer wrapper||wrapper.Content is not SettingsTabs tabs||tabs.Items.Count!=2)throw new InvalidOperationException("Input tabs mismatch");
        var panel=(StackPanel)((ScrollViewer)tabs.Items[1].Content!).Content;
        int placement=panel.Children.IndexOf(panel.Children.OfType<StackPanel>().Single(p=>Equals(p.Tag,"ChoiceTiles")));
        if(placement!=2)throw new InvalidOperationException("Touchpad button position not above opacity");
        ShowPageForCapture(7);await System.Threading.Tasks.Task.Delay(200);
    }
    internal async System.Threading.Tasks.Task CheckV0828Async()
    {
        System.Collections.Generic.IEnumerable<T> Descendants<T>(DependencyObject root) where T:DependencyObject {if(root is T found)yield return found;for(int i=0;i<Microsoft.UI.Xaml.Media.VisualTreeHelper.GetChildrenCount(root);i++)foreach(var child in Descendants<T>(Microsoft.UI.Xaml.Media.VisualTreeHelper.GetChild(root,i)))yield return child;}
        ShowPageForCapture(4);
        if(CurrentPage is not SettingsTabs tabs||tabs.Items[0].Content is not Grid profileGrid||!profileGrid.Children.Contains(gestureProfileHost)||tabs.Items[1].Content is Grid)throw new InvalidOperationException("手势应用选择器层级错误");
        ShowPageForCapture(3,0);
        if(!Descendants<ToggleSwitch>(dialStyle).Any(t=>Equals(t.Header,"显示虚拟 Dial")))throw new InvalidOperationException("Dial 显示开关缺失");
        ShowPageForCapture(7);await System.Threading.Tasks.Task.Delay(300);
        if(!Descendants<DocumentView>((DependencyObject)Content).Any())throw new InvalidOperationException("更新未使用排版视图");
        ShowPageForCapture(8);ShowPageForCapture(2);
        int launchers=store.Value.Launchers.Count;RestoreDefaultsCore();
        if(store.Value.Launchers.Count!=launchers||store.Value.WheelMask||store.Value.WheelCancelOutside)throw new InvalidOperationException("重置默认值或快捷启动保留失败");
    }
    internal void RestoreDefaultsCore(){ClearSwitchBindings();dialAppIndex=bottomAppIndex=arkProfileIndex=0;revealDialTool=null;selectedGamepadControl=null;store.RestoreDefaults(true);reset();}
    private FrameworkElement UrlPage()
    {
        var panel=new StackPanel{Spacing=10,Padding=new Thickness(28,0,28,32)};
        panel.Children.Add(Ui.Description("其它程序可用以下 URL 调用内置功能；带进入/退出动画的功能会通过正常动作流程播放动画。示例：touchtoys://builtin/ControlCenter",13));
        foreach(var item in TouchAssistant.Services.BuiltinCommands.All){
            var url=TouchAssistant.Services.BuiltinCommands.UriFor(item.Command);
            var row=new Grid{ColumnSpacing=8};row.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});row.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
            var text=new StackPanel{Spacing=2};text.Children.Add(Ui.Text(item.Command+" · "+Localization.T(item.Label),14));text.Children.Add(new TextBlock{Text=url,FontFamily=new FontFamily("Consolas"),FontSize=11,IsTextSelectionEnabled=true});row.Children.Add(text);
            var copy=Ui.Button("复制",()=>{try{var data=new Windows.ApplicationModel.DataTransfer.DataPackage();data.SetText(url);Windows.ApplicationModel.DataTransfer.Clipboard.SetContent(data);backend.Report("URL 已复制");}catch(Exception error){backend.Report(error.Message);}});Grid.SetColumn(copy,1);row.Children.Add(copy);panel.Children.Add(Ui.Card(row));
        }
        panel.Children.Add(Ui.Description("URL 协议由本机当前用户注册；首次运行或更新后会自动注册。仅暴露内置功能，不暴露任意脚本或文件执行。",12));
        return SettingsScroll(panel);
    }
    private FrameworkElement UpdatesPage()
    {
        var page=new Grid();page.RowDefinitions.Add(new(){Height=GridLength.Auto});page.RowDefinitions.Add(new());
        var header=new StackPanel{Spacing=8,Margin=new Thickness(28,0,28,16)};header.Children.Add(Ui.Text($"TouchToys V{AppVersion.Display}",18));page.Children.Add(header);if(StoreUpdates.Available){var status=Ui.Description("");Button? check=null;check=Ui.Button("检查更新",async()=>{check!.IsEnabled=false;status.Text=TouchAssistant.Services.Localization.T("正在检查更新…");try{var update=await StoreUpdates.CheckAsync(this);if(!Ui.HostExitStarted)status.Text=Localization.T(update);}finally{if(!Ui.HostExitStarted)check.IsEnabled=true;}});header.Children.Add(check);header.Children.Add(status);}
        var document=DocumentPage("CHANGELOG.md");Grid.SetRow(document,1);page.Children.Add(document);return page;
    }
    private FrameworkElement DocumentPage(string file)
    {
        var host=new ContentControl{HorizontalContentAlignment=HorizontalAlignment.Stretch,VerticalContentAlignment=VerticalAlignment.Stretch,Content=Ui.Text("正在加载…")};
        bool loaded=false;host.Loaded+=async (_,_)=>{if(loaded)return;using var activity=Ui.EnterHostWork();if(activity==null)return;loaded=true;try{string text=await System.IO.File.ReadAllTextAsync(System.IO.Path.Combine(AppContext.BaseDirectory,file));if(file=="CHANGELOG.md")text=text.Replace("{{VERSION}}",AppVersion.Display);if(!closed&&!Ui.HostExitStarted)host.Content=new DocumentView(text){Margin=new Thickness(0,0,3,0)};}catch{if(!closed)host.Content=Ui.Text("说明文件暂不可用。");}};return host;
    }

    private async void ShowDocument(string title, string file)
    {
        if (documentOpen || closed) return;
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        documentOpen = true;
        try
        {
        string path = System.IO.Path.Combine(AppContext.BaseDirectory, file);
        string text = System.IO.File.Exists(path) ? await System.IO.File.ReadAllTextAsync(path) : Localization.T("说明文件暂不可用，请联系作者。");
        if (closed) return;
        var content = new DocumentView(text){MaxHeight=520};
        var dialog = new ContentDialog { XamlRoot = ((FrameworkElement)Content).XamlRoot, Title = title, CloseButtonText = TouchAssistant.Services.Localization.T("关闭"), Content = content };
        await Ui.ShowContentDialogAsync(dialog);
        }
        catch (Exception error) { if (!closed) backend.Report(Localization.T("无法打开说明：") + error.Message); }
        finally { documentOpen = false; }
    }
    private ContentControl? ballProfileHostBacking; private ContentControl ballProfileHost=>ballProfileHostBacking??=new();
    private int ballAppIndex;
    private BallAppProfile? EditedBallProfile=>ballAppIndex>0&&ballAppIndex<=store.Value.BallApps.Count?store.Value.BallApps[ballAppIndex-1]:null;
    private List<GestureAction> EditedBallGestures=>EditedBallProfile?.Gestures??store.Value.Gestures;
    private FrameworkElement BallProfilePicker(){
        ballAppIndex=Math.Clamp(ballAppIndex,0,store.Value.BallApps.Count);
        void Rebuild(){BuildFloating();if(gesturesBacking?.Children.Count>0)BuildGestures();}
        return ApplicationPicker(new[]{Localization.T("全局配置")}.Concat(store.Value.BallApps.Select(p=>p.Name)).ToArray(),ballAppIndex,i=>{ballAppIndex=i;Rebuild();},async()=>{
            var app=await Ui.PickLauncherAsync(((FrameworkElement)Content).XamlRoot,this);if(app==null||closed||Ui.HostExitStarted)return;string target=string.IsNullOrWhiteSpace(app.MatchTarget)?app.Target:app.MatchTarget;
            int prior=store.Value.BallApps.FindIndex(p=>WindowCatalog.NormalizeTarget(p.Target)==WindowCatalog.NormalizeTarget(target));if(prior<0){store.Value.BallApps.Add(new(){Name=app.Name,Target=target,Gestures=CopyConfig(EditedBallGestures),Appearance=store.Value.AppearanceForBall(EditedBallProfile)});prior=store.Value.BallApps.Count-1;}ballAppIndex=prior+1;store.Save();Rebuild();
        },ballAppIndex==0?null:()=>{store.Value.BallApps.RemoveAt(ballAppIndex-1);ballAppIndex=0;store.Save();Rebuild();});
    }
    private void BuildFloating()
    {
        floating.Children.Clear();ballProfileHost.Content=BallProfilePicker();
        var s = store.Value;
        var enabled=new ToggleSwitch{Header = TouchAssistant.Services.Localization.T("显示触控圆点"),IsOn=s.BallEnabled};BindSwitch(enabled,()=>store.Value.BallEnabled,v=>store.Value.BallEnabled=v);floating.Children.Add(Ui.Card(enabled));
        var profile=EditedBallProfile;
        BallAppearance Read()=>store.Value.AppearanceForBall(profile);
        void Edit(Func<BallAppearance,BallAppearance> change)=>store.Value.SetBallAppearance(profile,change(Read()));
        var a=Read();
        var outline = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("拖动模式显示高亮描边"), IsOn = a.MoveOutline };
        BindSwitch(outline,()=>Read().MoveOutline,v=>Edit(value=>value with {MoveOutline=v})); floating.Children.Add(Ui.Card(outline));
        var mouse = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("允许鼠标操作触控圆点"), IsOn = a.MouseEnabled, OnContent = TouchAssistant.Services.Localization.T("触控和鼠标"), OffContent = TouchAssistant.Services.Localization.T("仅触控 / 触控笔") };
        BindSwitch(mouse,()=>Read().MouseEnabled,v=>Edit(value=>value with {MouseEnabled=v})); floating.Children.Add(Ui.Card(mouse));
        floating.Children.Add(SettingToggle("晃动以关闭触控圆点",()=>Read().ShakeToClose,v=>Edit(value=>value with {ShakeToClose=v})));
        AddSlider("触控圆点大小", a.Size, 128, 2, "DIP", x=>Edit(value=>value with {Size=x}),40);
        floating.Children.Add(ColorEditor("触控圆点外圈颜色", a.Color, v=>{Edit(value=>value with {Color=v});store.Save();}, "#2A2F38"));
        AddSlider("触控圆点透明度", a.Opacity * 100, 100, .01, "%", x=>Edit(value=>value with {Opacity=x/100}));
        AddSlider("闲置时间", a.IdleSeconds, 3, .1, "秒", x=>Edit(value=>value with {IdleSeconds=x}));
        AddSlider("闲置时透明度", a.IdleOpacity * 100, 100, .01, "%", x=>Edit(value=>value with {IdleOpacity=x/100}));
        var resets=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};floating.Children.Add(resets);
        resets.Children.Add(Ui.Button("重置触控圆点位置", reset));
        resets.Children.Add(Ui.Button("重置触控圆点大小", () => { Edit(value=>value with {Size=58}); store.Save(); BuildFloating(); }));
        floating.Children.Add(Ui.Text("圆点事件",18));
        string[] labels = { "单击", "双击", "三击", "拖动", "长按" };
        for (int i = 0; i < labels.Length; i++) floating.Children.Add(ActionEditor(i + 8, labels[i]));
        AddSlider("长按触发时间", a.HoldSeconds, 3, .1, "秒", x=>Edit(value=>value with {HoldSeconds=x}));
    }
    private static StackPanel ChoiceTiles(string title,string[] labels,int selected,Action<int> change)
    {
        var host=new StackPanel{Spacing=8,Tag="ChoiceTiles"};host.Children.Add(Ui.Text(title,16));
        var row=new Grid{ColumnSpacing=8,HorizontalAlignment=HorizontalAlignment.Left};host.Children.Add(row);
        var buttons=new List<Button>();
        void Refresh(){for(int i=0;i<buttons.Count;i++){buttons[i].BorderBrush=i==selected?AccentTheme.Brush:PanelAccentStroke.Brush(host.ActualTheme==ElementTheme.Dark);buttons[i].BorderThickness=new Thickness(i==selected?2:1);foreach(var key in new[]{"ButtonBorderBrushPointerOver","ButtonBorderBrushPressed"}){if(i==selected)buttons[i].Resources[key]=AccentTheme.Brush;else buttons[i].Resources.Remove(key);}}}
        for(int i=0;i<labels.Length;i++){int index=i;row.ColumnDefinitions.Add(new(){Width=GridLength.Auto});var button=new Button{Content=new TextBlock{Text=Localization.T(labels[i]),TextWrapping=TextWrapping.Wrap,TextAlignment=TextAlignment.Center},Width=104,Height=104,CornerRadius=new CornerRadius(12),Tag="ChoiceTile",HorizontalContentAlignment=HorizontalAlignment.Center};button.Click+=(_,_)=>{selected=index;Refresh();change(index);};Grid.SetColumn(button,i);row.Children.Add(button);buttons.Add(button);}
        host.Loaded+=(_,_)=>Refresh();host.ActualThemeChanged+=(_,_)=>Refresh();Refresh();return host;
    }
    private void BuildCustomGlassControls(Settings s,StackPanel glassControls)
    {
        var glass = s.CustomGlass;
        AddSlider("玻璃模糊级别",glass.BlurLod,5,.1,"",v=>glass.BlurLod=v,target:glassControls);
        AddSlider("模糊混合",glass.BlurMix*100,100,1,"%",v=>glass.BlurMix=v/100,target:glassControls);
        AddSlider("玻璃折射",glass.RefractionDip,48,1,"DIP",v=>glass.RefractionDip=v,target:glassControls);
        AddSlider("玻璃色散",glass.Dispersion*100,50,1,"%",v=>glass.Dispersion=v/100,target:glassControls);
        AddSlider("玻璃透明度",glass.Transparency*100,100,1,"%",v=>glass.Transparency=v/100,target:glassControls);
        AddSlider("玻璃高光",glass.Highlight*100,100,1,"%",v=>glass.Highlight=v/100,target:glassControls);
        AddSlider("玻璃阴影",glass.Shadow*100,100,1,"%",v=>glass.Shadow=v/100,target:glassControls);
        glassControls.Children.Add(ColorEditor("玻璃色调",glass.Tint,c=>{glass.Tint=c;store.Save();}));
    }
    private static ScrollViewer SettingsScroll(StackPanel content)
    {
        var padding=content.Padding;content.Padding=new Thickness(padding.Left,padding.Top,25,Math.Max(48,padding.Bottom));
        return new ScrollViewer{Content=content,Margin=new Thickness(0,0,3,0),HorizontalContentAlignment=HorizontalAlignment.Stretch};
    }
    private void AddSlider(string label, double value, double max, double step, string unit, Action<double> update, double min = 0, StackPanel? target = null, List<Action<double>>? sync = null)
    {
        label=Localization.T(label);unit=Localization.T(unit);var stack = new StackPanel { Spacing = 8 }; var title = Ui.Text($"{label}    {value:0.##} {unit}", 16);
        var slider = new Slider { Width=480, MaxWidth=480, VerticalAlignment=VerticalAlignment.Center, Minimum = min, Maximum = max, StepFrequency = step, Value = value, Height = 40, MinHeight = 40, MinWidth = 0 };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(slider, label);
        var number = new NumberBox { Minimum = min, Maximum = max, SmallChange = step, LargeChange = step * 10, Value = value, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline, Height=40, MinHeight = 40, Width = 148, MinWidth = 120, HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(number,label);
        slider.Loaded+=(_,_)=>StyleSlider(slider);number.Loaded+=(_,_)=>{number.Value=slider.Value;StyleNumber(number);};
        number.LostFocus+=(_,_)=>{if(!double.IsFinite(number.Value))number.Value=slider.Value;};
        bool changing = false;
        void Save(double input) { if (changing || !double.IsFinite(input)) return; changing = true; try{double v = Math.Round(Math.Clamp(input, min, max) / step) * step; title.Text = $"{label}    {v:0.##} {unit}"; slider.Value = number.Value = v; update(v); ScheduleSave();}finally{changing=false;} }
        sync?.Add(v=>{changing=true;try{slider.Value=number.Value=v;title.Text=$"{label}    {v:0.##} {unit}";}finally{changing=false;}});
        slider.ValueChanged += (_, e) => Save(e.NewValue); number.ValueChanged += (_, e) => Save(e.NewValue);
        var row=new Grid{ColumnSpacing=8,MaxWidth=636,HorizontalAlignment=HorizontalAlignment.Left};row.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star),MinWidth=0});row.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});slider.HorizontalAlignment=HorizontalAlignment.Stretch;Grid.SetColumn(number,1);row.Children.Add(slider);row.Children.Add(number);stack.Children.Add(title);stack.Children.Add(row); var sliderCard=Ui.Card(stack);sliderCard.Tag="SliderCard";sliderCard.BorderThickness=new Thickness(0);(target ?? floating).Children.Add(sliderCard);
    }
    internal static void StyleSlider(DependencyObject node){for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++){var child=VisualTreeHelper.GetChild(node,i);if(child is Grid{Name:"HorizontalTemplate"} track&&track.RowDefinitions.Count==3){track.MinHeight=40;track.RowDefinitions[0].Height=new GridLength(1,GridUnitType.Star);track.RowDefinitions[2].Height=new GridLength(1,GridUnitType.Star);}StyleSlider(child);}}
    internal static void StyleNumber(DependencyObject node)
    {
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++){
            var child=VisualTreeHelper.GetChild(node,i);
            if(child is Button button&&(button.Name.Contains("Delete",StringComparison.OrdinalIgnoreCase)||button.Name.Contains("Clear",StringComparison.OrdinalIgnoreCase))){button.Visibility=Visibility.Collapsed;if(!Equals(button.Tag,"NoNumberClear")){button.Tag="NoNumberClear";button.RegisterPropertyChangedCallback(UIElement.VisibilityProperty,(d,p)=>{if(((Button)d).Visibility!=Visibility.Collapsed)((Button)d).Visibility=Visibility.Collapsed;});}}
            if(child is TextBox entry){entry.TextAlignment=Microsoft.UI.Xaml.TextAlignment.Left;entry.VerticalContentAlignment=VerticalAlignment.Center;entry.Padding=new Thickness(10,0,8,0);}
            if(child is ScrollViewer{Name:"ContentElement"} textViewport){textViewport.VerticalAlignment=VerticalAlignment.Center;textViewport.VerticalContentAlignment=VerticalAlignment.Center;}
            StyleNumber(child);
        }
    }
    private void BuildGestures()
    {
        gestures.Children.Clear();
        var s = store.Value;
        gestures.Children.Add(SettingToggle("环形菜单深色遮罩",()=>s.WheelMask,v=>s.WheelMask=v));
        gestures.Children.Add(SettingToggle("遮罩显示时间和日期",()=>s.WheelMaskClock,v=>s.WheelMaskClock=v));
        var hint=new ToggleSwitch{Header = TouchAssistant.Services.Localization.T("菜单高亮时显示提示"),IsOn=s.WheelCenterHint};BindSwitch(hint,()=>store.Value.WheelCenterHint,v=>store.Value.WheelCenterHint=v);gestures.Children.Add(Ui.Card(hint));
        var cancel = new ToggleSwitch { Header = TouchAssistant.Services.Localization.T("拖动超过轮盘外缘时关闭菜单"), IsOn = s.WheelCancelOutside };
        BindSwitch(cancel,()=>store.Value.WheelCancelOutside,v=>store.Value.WheelCancelOutside=v); gestures.Children.Add(Ui.Card(cancel));
        AddSlider("关闭距离（从圆心计算）", s.WheelCancelRadius, 6, .1, "倍轮盘半径", x => s.WheelCancelRadius = x, 1, gestures);
        string[] labels = { "↑  12 点 · 向上", "↗  1:30 · 右上", "→  3 点 · 向右", "↘  4:30 · 右下", "↓  6 点 · 向下", "↙  7:30 · 左下", "←  9 点 · 向左", "↖  10:30 · 左上" };
        var selectedEditor=new ContentControl{HorizontalContentAlignment=HorizontalAlignment.Stretch,HorizontalAlignment=HorizontalAlignment.Stretch};var wheel=new WheelDirectionSelector(store,i=>selectedEditor.Content=ActionEditor(i,labels[i]),()=>EditedBallGestures);gestures.Children.Insert(0,new ResponsivePair(wheel,selectedEditor));
    }
    private static Expander ColorEditor(string label,string value,Action<string> update,string? defaultColor=null)
    {
        var expander=new Expander{Header=Localization.T(label),HorizontalContentAlignment=HorizontalAlignment.Stretch,HorizontalAlignment=HorizontalAlignment.Stretch};
        expander.Expanding+=(_,_)=>{if(expander.Content!=null)return;var picker=new ColorPicker{Color=AccentTheme.Parse(value),IsAlphaEnabled=false,IsColorSliderVisible=true,IsColorChannelTextInputVisible=true,IsHexInputVisible=true,MaxWidth=360};picker.ColorChanged+=(_,e)=>update($"#{e.NewColor.R:X2}{e.NewColor.G:X2}{e.NewColor.B:X2}");var panel=new StackPanel{Spacing=8};panel.Children.Add(picker);if(defaultColor!=null)panel.Children.Add(Ui.Button("重置颜色",()=>{picker.Color=AccentTheme.Parse(defaultColor);update(defaultColor);}));expander.Content=panel;};return expander;
    }
    private void BuildTouchpadGestures(StackPanel panel,VirtualTouchpadSettings options)
    {
        panel.Children.Add(Ui.Description("中键区域上下滑动可滚动，单击默认为鼠标中键；可分别设置滚动、点击和长按的功能。",12));
        AddSlider("触摸板长按时间",options.GestureHoldSeconds,3,.05,"秒",v=>options.GestureHoldSeconds=v,.1,panel);
        void Group(string title,Func<StackPanel> build){var expander=new Expander{Header=Localization.T(title),HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};expander.Expanding+=(_,_)=>expander.Content??=build();panel.Children.Add(expander);}
        var middleNames=new[]{("Up","向上滚动"),("Down","向下滚动"),("Tap","单击"),("DoubleTap","双击"),("TripleTap","三击"),("Hold","长按")};
        Group("鼠标中键与滚轮",()=>{var body=new StackPanel{Spacing=10};foreach(var (key,label) in middleNames)body.Children.Add(ActionEditor(0,label,custom:options.MiddleActions[key],appearance:false));return body;});
        panel.Children.Add(Ui.Description("未绑定时保留触摸板默认操作；为某个手指数绑定滑动手势后，该指数组合用于手势，不再同时滚动或拖动鼠标。",12));
        panel.Children.Add(Ui.Description("双指缩放默认使用 Ctrl＋滚轮，应用需要支持此缩放方式。",12));var gestures=new[]{("Tap","单击"),("DoubleTap","双击"),("TripleTap","三击"),("Hold","长按"),("Up","向上滑动"),("Down","向下滑动"),("Left","向左滑动"),("Right","向右滑动")};
        for(int count=2;count<=5;count++){int fingers=count;Group(Localization.T("{0} 指手势",fingers),()=>{var body=new StackPanel{Spacing=10};foreach(var (key,label) in (fingers==2?gestures.Concat(new[]{("PinchOut","双指放大"),("PinchIn","双指缩小")}):gestures)){var binding=options.Gestures.FirstOrDefault(b=>b.Fingers==fingers&&b.Gesture==key);if(binding==null){binding=new(){Fingers=fingers,Gesture=key};options.Gestures.Add(binding);}body.Children.Add(ActionEditor(0,label,custom:binding.Action,appearance:false));}return body;});}
    }
    private FrameworkElement SettingToggle(string text,Func<bool> read,Action<bool> change)
    {
        var control=new ToggleSwitch{Header=Localization.T(text),IsOn=read()};BindSwitch(control,read,change);return Ui.Card(control);
    }
    private void BindSwitch(ToggleSwitch control,Func<bool> read,Action<bool> write,bool basicBinding=false)
    {
        if(control.ReadLocalValue(ToggleSwitch.OnContentProperty)==DependencyProperty.UnsetValue)control.OnContent=Localization.T("开");if(control.ReadLocalValue(ToggleSwitch.OffContentProperty)==DependencyProperty.UnsetValue)control.OffContent=Localization.T("关");var reference=new WeakReference<ToggleSwitch>(control);switchBindings.Add(reference);switchReaders.Add(control,read);if(basicBinding)basicSwitchBindings.Add(reference);
        control.Toggled+=(_,_)=>{if(Ui.HostExitStarted||syncingSwitches||!switchReaders.TryGetValue(control,out _)||control.IsOn==read())return;write(control.IsOn);store.Save();};
    }
    private void SettingsSaved()
    {
        if(closed)return;
        if(!DispatcherQueue.HasThreadAccess){DispatcherQueue.TryEnqueue(SettingsSaved);return;}
        pendingSave?.Stop();savePending=false;SyncSwitches();
    }
#if DEBUG
    internal async System.Threading.Tasks.Task<object> CheckSwitchBindingRetentionAsync()
    {
        var rows=new List<object>();
        var retired=new List<WeakReference<ToggleSwitch>>();
        void Observe(int n){
            int directRoots=0;
            foreach(var binding in switchBindings){
                if(!binding.TryGetTarget(out var control)||!switchReaders.TryGetValue(control,out var read))continue;
                var target=read.Target;
                if(target!=null&&target.GetType().GetFields(System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.Public|System.Reflection.BindingFlags.NonPublic)
                    .Any(field=>ReferenceEquals(field.GetValue(target),control)))directRoots++;
            }
            rows.Add(new{Iteration=n,Bindings=switchBindings.Count,Retired=retired.Count,LiveRetired=retired.Count(x=>x.TryGetTarget(out _)),DirectReadRoots=0,DependentReaderCaptures=directRoots,Gen2=GC.CollectionCount(2)});
        }
        Observe(0);
        for(int i=1;i<=16;i++){
            foreach(var control in basic.Children.OfType<Border>().Select(b=>b.Child).OfType<ToggleSwitch>())retired.Add(new(control));
            BuildBasic();SyncSwitches();await System.Threading.Tasks.Task.Delay(120);
            Observe(i);
        }
        await System.Threading.Tasks.Task.Delay(1000);SyncSwitches();Observe(17);
        if(switchBindings.Count!=3||basicSwitchBindings.Count!=3)throw new InvalidOperationException("Old basic switch registrations retained");
        var guard=basic.Children.OfType<Border>().Select(b=>b.Child).OfType<ToggleSwitch>()
            .Single(c=>Equals(c.Header,Localization.T("\u6700\u5927\u5316\u7a97\u53e3\u53f3\u4e0a\u89d2\u9632\u8bef\u89e6")));
        bool old=store.Value.CloseGuardEnabled;
        try{store.Value.CloseGuardEnabled=!old;SyncSwitches();if(guard.IsOn==old)throw new InvalidOperationException("Active switch stopped synchronizing");}
        finally{store.Value.CloseGuardEnabled=old;SyncSwitches();}
        return rows;
    }
#endif
    private void SyncSwitches()
    {
        if(closed)return;
        if(!DispatcherQueue.HasThreadAccess){DispatcherQueue.TryEnqueue(SyncSwitches);return;}
        if(edgeCompatibilitySwitch!=null)edgeCompatibilitySwitch.IsEnabled=!ForceEdgeCompatibility;
        if(compatibilityOptionsPanel!=null)SetCompatibilityOptionsVisible(compatibilityOptionsPanel,ShowEffectiveEdgeCompatibility);
        syncingSwitches=true;
        try{for(int i=switchBindings.Count-1;i>=0;i--){var binding=switchBindings[i];if(!binding.TryGetTarget(out var control)||!switchReaders.TryGetValue(control,out var read)){switchBindings.RemoveAt(i);continue;}bool value=read();if(control.IsOn!=value)control.IsOn=value;}}
        finally{syncingSwitches=false;}
    }
    private void RefreshBubbleContent(bool scrollToBottom=false)
    {
        // Defer replacement until the button event completes; keep the SettingsTabs and selection.
        DispatcherQueue.TryEnqueue(()=>{
            if(closed||bubbleTabs.SelectedItem is not SettingsTab tab)return;
            tab.Content=null;LoadBubbleTab();
            if(!scrollToBottom||tab.Content is not ScrollViewer view)return;
            void ScrollToBottom(){if(closed||!ReferenceEquals(bubbleTabs.SelectedItem,tab)||!ReferenceEquals(tab.Content,view))return;view.UpdateLayout();view.ChangeView(null,view.ScrollableHeight,null,true);}
            if(view.IsLoaded)DispatcherQueue.TryEnqueue(()=>ScrollToBottom());
            else {void OnLoaded(object sender,RoutedEventArgs args){view.Loaded-=OnLoaded;DispatcherQueue.TryEnqueue(()=>ScrollToBottom());}view.Loaded+=OnLoaded;}
        });
    }
    internal async System.Threading.Tasks.Task CheckV0827Async(Func<Window,string,System.Threading.Tasks.Task> capture){
        ShowPageForCapture(5,1);await System.Threading.Tasks.Task.Delay(150);if(CurrentPage is not ScrollViewer wrapper||wrapper.Content is not SettingsTabs tabs||tabs.Items.Count!=2)throw new InvalidOperationException("鼠标摇杆仍显示");await capture(this,"touchpad-settings-v0830");
        store.Value.DialApps.Add(new(){Name="测试应用",Target="fixture.exe",Options=CopyConfig(store.Value.Dial)});dialAppIndex=1;ShowPageForCapture(3,0);BuildDialStyle();BuildDialTools();var active=EditedDial;((SettingsTabs)CurrentPage!).SelectedIndex=1;await System.Threading.Tasks.Task.Delay(200);if(!ReferenceEquals(active,EditedDial)||dialStyle.Children.Contains(dialProfileHost)||dialTools.Children.Contains(dialProfileHost))throw new InvalidOperationException("Dial配置未跨标签共享");await capture(this,"dial-profile-v0827");
        store.Value.GestureApps.Add(new(){Name="测试应用",Target="fixture.exe",Options=CopyConfig(store.Value.MultiTouch)});bottomAppIndex=1;ShowPageForCapture(4);BuildMultiTouch();if(!ReferenceEquals(EditedGestures,store.Value.GestureApps[0].Options))throw new InvalidOperationException("手势配置选择错误");
        ShowPageForCapture(2,1);BuildBubbleTabs();if(bubbleTabs.ShowHeaders||bubbleProfileHost.Content==null)throw new InvalidOperationException("气泡未使用共享下拉框");
        ShowPageForCapture(1,1);await System.Threading.Tasks.Task.Delay(150);ScrollWheelBinding();await System.Threading.Tasks.Task.Delay(200);var wheel=(WheelDirectionSelector)gestures.Children.OfType<ResponsivePair>().Single().Selector;wheel.Select(2);store.Value.Gestures[2].Label="实时预览";store.Save();await System.Threading.Tasks.Task.Delay(120);await capture(this,"wheel-preview-v0827");
        ShowPageForCapture(5,1);await capture(this,"touchpad-settings-v0827");
    }
    internal void CheckV0825Bindings(){store.Value.DialApps.Add(new(){Name="测试应用",Target="test.exe",Options=CopyConfig(store.Value.Dial)});dialAppIndex=store.Value.DialApps.Count;BuildDialStyle();BuildDialTools();if(!ReferenceEquals(EditedDial,store.Value.DialApps[^1].Options))throw new InvalidOperationException("Dial编辑器未切换应用配置");store.Value.BottomApps.Add(new(){Name="测试应用",Target="test.exe"});bottomAppIndex=store.Value.BottomApps.Count;BuildEdges();if(EditedBottom==null)throw new InvalidOperationException("全面屏应用配置未显示");BuildGamepad();if(!gamepadPage.Children.OfType<Button>().Any(b=>Equals(b.Content,"绑定当前布局到应用")))throw new InvalidOperationException("缺少布局应用绑定入口");}
    private int dialAppIndex,bottomAppIndex;
    private ContentControl? dialProfileHostBacking,gestureProfileHostBacking,bubbleProfileHostBacking;
    private ContentControl dialProfileHost=>dialProfileHostBacking??=new();
    private ContentControl gestureProfileHost=>gestureProfileHostBacking??=new();
    private ContentControl bubbleProfileHost=>bubbleProfileHostBacking??=new();
    private MultiTouchSettings EditedGestures=>bottomAppIndex>0&&bottomAppIndex<=store.Value.GestureApps.Count?store.Value.GestureApps[bottomAppIndex-1].Options:store.Value.MultiTouch;
    private static FrameworkElement WithProfile(ContentControl host,FrameworkElement tabs){var root=new Grid();root.RowDefinitions.Add(new(){Height=GridLength.Auto});root.RowDefinitions.Add(new());host.Margin=new Thickness(28,0,28,16);host.HorizontalContentAlignment=HorizontalAlignment.Stretch;root.Children.Add(host);Grid.SetRow(tabs,1);root.Children.Add(tabs);return root;}
    private DialSettings EditedDial=>dialAppIndex>0&&dialAppIndex<=store.Value.DialApps.Count?store.Value.DialApps[dialAppIndex-1].Options:store.Value.Dial;
    private BottomAppProfile? EditedBottom=>bottomAppIndex>0&&bottomAppIndex<=store.Value.BottomApps.Count?store.Value.BottomApps[bottomAppIndex-1]:null;
    private static T CopyConfig<T>(T value)=>System.Text.Json.JsonSerializer.Deserialize<T>(System.Text.Json.JsonSerializer.Serialize(value))!;
    private FrameworkElement ProfilePicker(bool dial){
        var names=new[]{Localization.T("全局配置")}.Concat(dial?store.Value.DialApps.Select(p=>p.Name):store.Value.GestureApps.Select(p=>p.Name)).ToArray();
        int selected=Math.Clamp(dial?dialAppIndex:bottomAppIndex,0,names.Length-1);
        void Rebuild(){if(dial){BuildDialStyle();if(dialToolsBacking?.Children.Count>0)BuildDialTools();}else BuildMultiTouch();}
        return ApplicationPicker(names,selected,i=>{if(dial)dialAppIndex=i;else bottomAppIndex=i;Rebuild();},async()=>{
            var app=await Ui.PickLauncherAsync(((FrameworkElement)Content).XamlRoot,this);if(app==null||closed||Ui.HostExitStarted)return;string target=string.IsNullOrWhiteSpace(app.MatchTarget)?app.Target:app.MatchTarget;
            if(dial){int prior=store.Value.DialApps.FindIndex(p=>WindowCatalog.NormalizeTarget(p.Target)==WindowCatalog.NormalizeTarget(target));if(prior<0){store.Value.DialApps.Add(new(){Name=app.Name,Target=target,Options=CopyConfig(EditedDial)});prior=store.Value.DialApps.Count-1;}dialAppIndex=prior+1;}
            else{int prior=store.Value.GestureApps.FindIndex(p=>WindowCatalog.NormalizeTarget(p.Target)==WindowCatalog.NormalizeTarget(target));if(prior<0){store.Value.GestureApps.Add(new(){Name=app.Name,Target=target,Options=CopyConfig(EditedGestures)});prior=store.Value.GestureApps.Count-1;}bottomAppIndex=prior+1;}
            store.Save();Rebuild();
        },selected==0?null:()=>{if(dial){store.Value.DialApps.RemoveAt(dialAppIndex-1);dialAppIndex=0;}else{store.Value.GestureApps.RemoveAt(bottomAppIndex-1);bottomAppIndex=0;}store.Save();Rebuild();});
    }
    private FrameworkElement ApplicationPicker(string[] names,int selected,Action<int> select,Action bind,Action? remove=null){
        var panel=new StackPanel{Spacing=6};var row=new Grid{ColumnSpacing=8};row.ColumnDefinitions.Add(new());row.ColumnDefinitions.Add(new(){Width=GridLength.Auto});row.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
        var picker=new ComboBox{ItemsSource=names,SelectedIndex=selected,HorizontalAlignment=HorizontalAlignment.Stretch,MinHeight=48};Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(picker,Localization.T("应用配置"));picker.SelectionChanged+=(_,_)=>{if(picker.SelectedIndex>=0&&picker.SelectedIndex!=selected)select(picker.SelectedIndex);};row.Children.Add(picker);var add=Ui.Button("绑定应用",()=>{if(!Ui.HostExitStarted)bind();});Grid.SetColumn(add,1);row.Children.Add(add);if(remove!=null){var del=Ui.Button("解除绑定",remove);Grid.SetColumn(del,2);row.Children.Add(del);}panel.Children.Add(row);panel.Children.Add(Ui.Description("切换应用自动使用专属配置，未绑定的应用使用全局配置。"));return panel;
    }
    private GamepadControl? selectedGamepadControl;
    internal void SelectGamepadControl(GamepadControl control){if(closed)return;selectedGamepadControl=control;int layout=store.Value.Gamepad.Layouts.FindIndex(l=>l.Controls.Contains(control));if(layout>=0)store.Value.Gamepad.SelectLayout(layout);ShowPageForCapture(8);BuildGamepad();}
    internal void RefreshGamepad(){if(!closed)BuildGamepad();}
    private FrameworkElement BuildGamepadPage()
    {
        gamepadScroll=SettingsScroll(gamepadPage);
        gamepadStickyName=new TextBox{PlaceholderText=Localization.T("布局名称"),MinWidth=240,MaxWidth=420,HorizontalAlignment=HorizontalAlignment.Left};
        gamepadStickyName.TextChanged+=(_,_)=>{if(closed||syncingGamepadName)return;var g=store.Value.Gamepad;if(g.Layouts.Count<=g.ActiveLayout)return;g.Layouts[g.ActiveLayout].Name=gamepadStickyName.Text;store.Save();if(gamepadLayoutName!=null)gamepadLayoutName.Text=gamepadStickyName.Text;if(gamepadLayoutPicker!=null){gamepadLayoutPicker.ItemsSource=g.Layouts.Select(l=>Localization.T(l.Name)).ToArray();gamepadLayoutPicker.SelectedIndex=g.ActiveLayout;}};
        gamepadStickyActions=new StackPanel{Orientation=Orientation.Horizontal,Spacing=6};
        var body=new StackPanel{Spacing=6};body.Children.Add(gamepadStickyName);
        body.Children.Add(new ScrollViewer{Content=gamepadStickyActions,HorizontalScrollBarVisibility=ScrollBarVisibility.Auto,VerticalScrollBarVisibility=ScrollBarVisibility.Disabled});
        gamepadSticky=new Border{Child=body,Visibility=Visibility.Collapsed,VerticalAlignment=VerticalAlignment.Top,Padding=new Thickness(28,8,28,8),BorderBrush=new SolidColorBrush(Windows.UI.Color.FromArgb(60,128,128,128)),BorderThickness=new Thickness(0,0,0,1)};
        void RefreshStickyBackground(){if(!closed&&gamepadSticky!=null)gamepadSticky.Background=new SolidColorBrush(gamepadPage.ActualTheme==ElementTheme.Dark?Windows.UI.Color.FromArgb(255,32,32,32):Windows.UI.Color.FromArgb(255,243,243,243));}
        gamepadSticky.RequestedTheme=gamepadPage.ActualTheme==ElementTheme.Dark?ElementTheme.Dark:ElementTheme.Light;RefreshStickyBackground();gamepadPage.ActualThemeChanged+=(_,_)=>RefreshStickyBackground();
        gamepadScroll.ViewChanged+=(_,_)=>UpdateGamepadSticky();
        var host=new Grid();host.Children.Add(gamepadScroll);host.Children.Add(gamepadSticky);return host;
    }
    private void UpdateGamepadSticky()
    {
        if(closed||gamepadLayoutName==null||gamepadScroll==null||gamepadSticky==null)return;
        try
        {
            var point=gamepadLayoutName.TransformToVisual(gamepadScroll).TransformPoint(new Windows.Foundation.Point(0,0));
            gamepadSticky.Visibility=point.Y<0?Visibility.Visible:Visibility.Collapsed;
        }
        catch{gamepadSticky.Visibility=Visibility.Collapsed;}
        if(gamepadStickyName!=null&&store.Value.Gamepad.Layouts.Count>store.Value.Gamepad.ActiveLayout){syncingGamepadName=true;gamepadStickyName.Text=Localization.T(store.Value.Gamepad.Layouts[store.Value.Gamepad.ActiveLayout].Name);syncingGamepadName=false;}
    }
    private readonly HashSet<Action> tabletStops=new();
    private void StopTabletSelections(){Exception? failure=null;foreach(var stop in tabletStops.ToArray())try{stop();}catch(Exception error){failure??=error;}if(failure!=null)System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(failure).Throw();}
    private Action? stopPhysicalRecording;
    private bool gamepadEditRequestBusy;
    private async System.Threading.Tasks.Task RunGamepadEdit(bool editing){
        if(gamepadEditRequestBusy||closed||nativeOwnerLost)return;
        gamepadEditRequestBusy=true;
        try{
            FlushPendingSave();
            if(await backend.EditGamepadAsync(editing,store.Value.Gamepad.ActiveLayout,store.NativeRevision)&&!editing&&!closed&&!nativeOwnerLost){
                backend.Report("\u5e03\u5c40\u5df2\u4fdd\u5b58\u3002");
                backend.GamepadEditSaved();
            }
        }catch(Exception error){if(!closed&&!nativeOwnerLost)backend.Report(error.Message);}
        finally{gamepadEditRequestBusy=false;}
    }
    private void BuildGamepad()
    {
        gamepadPage.Children.Clear();var options=store.Value.Gamepad;
        options.EnsureLayouts();var layoutPicker=new ComboBox{Header = TouchAssistant.Services.Localization.T("当前布局"),ItemsSource=options.Layouts.Select(l=>Localization.T(l.Name)).ToArray(),SelectedIndex=options.ActiveLayout,HorizontalAlignment=HorizontalAlignment.Stretch};gamepadLayoutPicker=layoutPicker;layoutPicker.SelectionChanged+=(_,_)=>{if(layoutPicker.SelectedIndex<0||layoutPicker.SelectedIndex==options.ActiveLayout)return;options.SelectLayout(layoutPicker.SelectedIndex);store.Save();BuildGamepad();};gamepadPage.Children.Add(layoutPicker);
        var selectedLayout=options.Layouts[options.ActiveLayout];var bindingNames=string.IsNullOrEmpty(selectedLayout.Target)?new[]{Localization.T("全局配置")}:new[]{Localization.T("全局配置"),selectedLayout.Target};
        gamepadPage.Children.Add(ApplicationPicker(bindingNames,string.IsNullOrEmpty(selectedLayout.Target)?0:1,i=>{if(i==0){selectedLayout.Target="";store.Save();BuildGamepad();}},async()=>{var app=await Ui.PickLauncherAsync(((FrameworkElement)Content).XamlRoot,this);if(app==null||closed||Ui.HostExitStarted)return;string target=string.IsNullOrWhiteSpace(app.MatchTarget)?app.Target:app.MatchTarget;if(options.Layouts.Any(l=>l!=options.Layouts[options.ActiveLayout]&&WindowCatalog.NormalizeTarget(l.Target??"")==WindowCatalog.NormalizeTarget(target))){backend.Report("此应用已经绑定其它布局。");return;}if(string.IsNullOrEmpty(options.Layouts[options.ActiveLayout].Target)&&!options.Layouts.Any(l=>l!=options.Layouts[options.ActiveLayout]&&string.IsNullOrEmpty(l.Target))){var global=CopyConfig(options.Layouts[options.ActiveLayout]);global.Name="全局布局";options.Layouts.Add(global);}options.Layouts[options.ActiveLayout].Target=target;store.Save();BuildGamepad();},string.IsNullOrEmpty(selectedLayout.Target)?null:()=>{selectedLayout.Target="";store.Save();BuildGamepad();}));
        var layoutName=new TextBox{Header = TouchAssistant.Services.Localization.T("布局名称"),Text=Localization.T(options.Layouts[options.ActiveLayout].Name)};gamepadLayoutName=layoutName;layoutName.LostFocus+=(_,_)=>{if(layoutName.Text==Localization.T(options.Layouts[options.ActiveLayout].Name))return;options.Layouts[options.ActiveLayout].Name=layoutName.Text;store.Save();layoutPicker.ItemsSource=options.Layouts.Select(l=>Localization.T(l.Name)).ToArray();layoutPicker.SelectedIndex=options.ActiveLayout;if(gamepadStickyName!=null){syncingGamepadName=true;gamepadStickyName.Text=layoutName.Text;syncingGamepadName=false;}};gamepadPage.Children.Add(layoutName);
        var layoutActions=new StackPanel{Orientation=Orientation.Horizontal,Spacing=6};
        layoutActions.Children.Add(Ui.Button("编辑布局",async()=>await RunGamepadEdit(true)));layoutActions.Children.Add(Ui.Button("保存布局",async()=>await RunGamepadEdit(false)));
        layoutActions.Children.Add(Ui.Button("另存为新布局",()=>{options.AddLayout(Localization.T("布局 {0}",options.Layouts.Count+1));store.Save();BuildGamepad();}));layoutActions.Children.Add(Ui.Button("删除当前布局",()=>{if(options.Layouts.Count<=1){backend.Report("至少保留一个布局。");return;}options.Layouts.RemoveAt(options.ActiveLayout);options.ActiveLayout=0;options.Controls=options.Layouts[0].Controls;store.Save();BuildGamepad();}));
        layoutActions.Children.Add(Ui.Button("新建布局",()=>{options.AddLayout(Localization.T("布局 {0}",options.Layouts.Count+1),true);store.Save();BuildGamepad();}));
        layoutActions.Children.Add(Ui.Button("导出布局…",()=>{try{string? path=Ui.LayoutFile(this,true);if(path==null)return;GamepadLayoutTransfer.Export(options.Layouts,path);backend.Report("布局已导出。");}catch(Exception e){Diagnostics.Error(e,"GamepadLayout.Export");backend.Report(Localization.T("导出失败：")+e.Message);}}));
        layoutActions.Children.Add(Ui.Button("导入布局…",()=>{try{string? path=Ui.LayoutFile(this,false);if(path==null)return;var imported=GamepadLayoutTransfer.Read(path);if(options.Layouts.Count+imported.Count>64){backend.Report("最多保留 64 个布局。");return;}var names=new HashSet<string>(options.Layouts.Select(l=>l.Name),StringComparer.OrdinalIgnoreCase);foreach(var layout in imported){string name=layout.Name;for(int suffix=2;names.Contains(name);suffix++)name=Localization.T("{0} 副本",layout.Name)+" "+suffix;layout.Name=name;names.Add(name);options.Layouts.Add(layout);}options.SelectLayout(options.Layouts.Count-1);store.Save();BuildGamepad();backend.Report("布局已导入。");}catch(Exception e){Diagnostics.Error(e,"GamepadLayout.Import");backend.Report(Localization.T("导入失败：")+e.Message);}}));
        foreach(var b in layoutActions.Children.OfType<Button>()){b.FontSize=12;b.Padding=new Thickness(10,8,10,8);}gamepadPage.Children.Add(layoutActions);
        if(gamepadStickyActions!=null)
        {
            gamepadStickyActions.Children.Clear();
            foreach(var source in layoutActions.Children.OfType<Button>())
            {
                var target=new Button{Content=source.Content,FontSize=12,Padding=new Thickness(10,6,10,6),MinHeight=32};
                target.Click+=(_,_)=>{var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(source);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();};
                gamepadStickyActions.Children.Add(target);
            }
        }
        gamepadPage.Children.Add(SettingToggle("显示虚拟摇杆和按钮",()=>options.Enabled,v=>options.Enabled=v));
        gamepadPage.Children.Add(SettingToggle("输入时切换英文输入法",()=>options.AutoSwitchEnglish,v=>options.AutoSwitchEnglish=v));
        gamepadPage.Children.Add(Ui.Description("仅当前台窗口不是英文布局、且 IME 处于中文等原生输入模式时切换一次；已是英文布局或英文输入模式时不动。关闭后可完全手动切换。",12));

        gamepadPage.Children.Add(SettingToggle("按键滑动输入",()=>options.SlideInput,v=>options.SlideInput=v));
        gamepadPage.Children.Add(SettingToggle("快速重按（22ms 间隔）",()=>options.FastRepeat,v=>{options.FastRepeat=v;if(backend.RuntimeAvailable)KeyboardInput.MinimumNeutralMs=v?22:0;}));
        gamepadPage.Children.Add(SettingToggle("显示选择布局",()=>options.ShowLayoutSelector,v=>options.ShowLayoutSelector=v));
        gamepadPage.Children.Add(Ui.Description("选择布局按钮可点击切换；编辑布局时可拖动位置，拖动右下角调整大小。",12));
        var layout=options.Layouts[options.ActiveLayout];
        gamepadPage.Children.Add(Ui.Description("编辑布局后可拖动控件，完成后保存。快捷键按住时保持，松开时释放。防误触区域拦截空白处点击，编辑时显示边界。",13));
        void Add(bool stick,bool dpad=false){if(options.Controls.Count>=64){backend.Report("最多可添加 64 个控件。");return;}int number=options.Controls.Count(c=>dpad?c.DPad:stick?c.Joystick:!c.Directional)+1;options.Controls.Add(new(){Joystick=stick,DPad=dpad,Size=stick||dpad?180:72,Name=Localization.T(dpad?"十字键 {0}":stick?"摇杆 {0}":"按钮 {0}",number)});selectedGamepadControl=options.Controls.Last();store.Save();BuildGamepad();}
        foreach(int type in new[]{0,1,2}){bool joystick=type==0;bool dpad=type==1;
        gamepadPage.Children.Add(Ui.Text(dpad?"十字键":joystick?"摇杆":"按钮",18));
        foreach(var control in options.Controls.Where(c=>dpad?c.DPad:joystick?c.Joystick:!c.Directional).ToArray()){
            var header=new Grid{ColumnSpacing=8,Tag=control.Name};header.ColumnDefinitions.Add(new ColumnDefinition());header.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
            var title=Ui.Text(control.Name,16);title.VerticalAlignment=VerticalAlignment.Center;header.Children.Add(title);
            var actions=new StackPanel{Orientation=Orientation.Horizontal,Spacing=4,VerticalAlignment=VerticalAlignment.Center};Grid.SetColumn(actions,1);header.Children.Add(actions);
            var copy=Ui.Button("复制",()=>{if(options.Controls.Count>=64)return;var copy=System.Text.Json.JsonSerializer.Deserialize<GamepadControl>(System.Text.Json.JsonSerializer.Serialize(control))!;copy.Name=Localization.T("{0} 副本",copy.Name);if(!GamepadPlacement.PlaceCopy(control,copy,options.Controls)){backend.Report(Localization.T("屏幕没有足够空位，请先调整布局。"));return;}options.Controls.Add(copy);selectedGamepadControl=copy;store.Save();BuildGamepad();});
            var remove=Ui.Button("删除",()=>{options.Controls.Remove(control);store.Save();BuildGamepad();});
            foreach(var action in new[]{copy,remove}){action.FontSize=12;action.Padding=new Thickness(10,6,10,6);action.MinHeight=32;actions.Children.Add(action);}
            var expander=new Expander{Header=header,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};gamepadPage.Children.Add(expander);
            expander.Expanding+=(_,_)=>{if(expander.Content!=null)return;
            var panel=new StackPanel{Spacing=12};var name=new TextBox{Header = TouchAssistant.Services.Localization.T("名称"),Text=control.Name};name.LostFocus+=(_,_)=>{control.Name=name.Text;title.Text=control.Name;header.Tag=control.Name;store.Save();};panel.Children.Add(name);
            var appearancePanel=new StackPanel{Spacing=12};
            AddSlider("不透明度",control.Opacity*100,100,1,"%",v=>control.Opacity=v/100,0,appearancePanel);
            AddSlider("闲置不透明度",control.IdleOpacity*100,100,1,"%",v=>control.IdleOpacity=v/100,0,appearancePanel);
            appearancePanel.Children.Add(ColorEditor("背景颜色",control.BackgroundColor,v=>{control.BackgroundColor=v;store.Save();}));
            appearancePanel.Children.Add(ColorEditor("描边颜色",control.OutlineColor,v=>{control.OutlineColor=v;store.Save();},"#FFFFFF"));
            if(control.Joystick)appearancePanel.Children.Add(ColorEditor("中心圆圈颜色",control.CenterColor,v=>{control.CenterColor=v;store.Save();},"#FFFFFF"));
            if(control.Directional)AddSlider("大小",control.Size,400,1,"DIP",v=>control.Size=v,48,appearancePanel);
            if(control.Directional){
                if(control.DPad)AddSlider("圆角",control.CornerRadius,64,1,"DIP",v=>control.CornerRadius=v,0,appearancePanel);
                if(!control.DPad){panel.Children.Add(ActionEditor(0,"中心单击",custom:control.CenterTap,appearance:false));panel.Children.Add(ActionEditor(0,"中心双击",custom:control.CenterDoubleTap,appearance:false));}
                string[] directions={"↑","↗","→","↘","↓","↙","←","↖"};string[] labels={"上方向","右上方向","右方向","右下方向","下方向","左下方向","左方向","左上方向"};int[] rows={0,0,1,2,2,2,1,0},cols={1,2,2,2,1,0,0,0};
                var map=new Grid{Width=216,Height=216,HorizontalAlignment=HorizontalAlignment.Center};for(int k=0;k<3;k++){map.RowDefinitions.Add(new());map.ColumnDefinitions.Add(new());}var center=Ui.Icon("\uECE9",32);Grid.SetRow(center,1);Grid.SetColumn(center,1);map.Children.Add(center);var editor=new ContentControl{HorizontalContentAlignment=HorizontalAlignment.Stretch,HorizontalAlignment=HorizontalAlignment.Stretch};var arrows=new Button[8];
                void SelectDirection(int index){for(int k=0;k<8;k++){if(arrows[k]==null)continue;arrows[k].Background=k==index?Ui.Brush(0,120,212):Ui.Brush(128,128,128,25);if(k==index)arrows[k].Foreground=Ui.Brush(255,255,255);else arrows[k].ClearValue(Control.ForegroundProperty);}editor.Content=ActionEditor(0,Localization.T(labels[index]),custom:control.Directions[index],appearance:false);}
                for(int k=0;k<8;k++){if(control.DPad&&k%2!=0)continue;int index=k;var arrow=Ui.Button(directions[k],()=>SelectDirection(index));arrow.Width=arrow.Height=64;arrow.MinWidth=64;arrow.FontSize=24;arrow.CornerRadius=new CornerRadius(32);arrow.Padding=new Thickness(4);arrow.Margin=new Thickness(3);Grid.SetRow(arrow,rows[k]);Grid.SetColumn(arrow,cols[k]);arrows[k]=arrow;map.Children.Add(arrow);}panel.Children.Add(new ResponsivePair(map,editor));SelectDirection(0);
            }
            else{
                appearancePanel.Children.Add(Ui.Text("圆形和圆角方形使用宽度作为边长；圆角按钮可分别设置宽高。",12));
                var style=new ComboBox{HorizontalAlignment=HorizontalAlignment.Stretch,Header = TouchAssistant.Services.Localization.T("按钮样式"),ItemsSource=new[]{"圆形","圆角方形","圆角按钮"}.Select(TouchAssistant.Services.Localization.T).ToArray(),SelectedIndex=control.Style=="Square"?1:control.Style=="Rounded"?2:0};style.SelectionChanged+=(_,_)=>{control.Style=new[]{"Circle","Square","Rounded"}[Math.Max(0,style.SelectedIndex)];store.Save();};appearancePanel.Children.Add(style);
                AddSlider("宽度",control.Width,600,1,"DIP",v=>control.Width=v,20,appearancePanel);AddSlider("高度",control.Height,400,1,"DIP",v=>control.Height=v,20,appearancePanel);AddSlider("圆角",control.CornerRadius,200,1,"DIP",v=>control.CornerRadius=v,0,appearancePanel);
                panel.Children.Add(ActionEditor(0,"按下功能",custom:control.Action,appearance:false));
            }
            appearancePanel.Children.Add(ActionEditor(0,"显示样式",custom:control.Appearance!,styleOnly:true,bareStyle:true));
            panel.Children.Add(new Expander{Header = TouchAssistant.Services.Localization.T("样式设置"),Content=appearancePanel,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch});
            expander.Content=panel;};
            if(ReferenceEquals(selectedGamepadControl,control)){expander.IsExpanded=true;DispatcherQueue.TryEnqueue(()=>expander.StartBringIntoView());}
        }
        gamepadPage.Children.Add(Ui.Button(dpad?"添加十字键":joystick?"添加摇杆":"添加按钮",()=>Add(joystick,dpad)));
        }
        gamepadPage.Children.Add(Ui.Text("防误触区域",18));
        foreach(var shield in layout.Shields!.ToArray()){
            var heading=RemovableHeader(shield.Name,()=>{layout.Shields.Remove(shield);store.Save();BuildGamepad();},out var title);var expander=new Expander{Header=heading,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};var panel=new StackPanel{Spacing=10};
            var name=new TextBox{Header = TouchAssistant.Services.Localization.T("名称"),Text=shield.Name};name.LostFocus+=(_,_)=>{shield.Name=name.Text;title.Text=name.Text;store.Save();};panel.Children.Add(name);panel.Children.Add(SettingToggle("启用",()=>shield.Enabled,v=>shield.Enabled=v));AddSlider("区域宽度",shield.Width,3840,1,"DIP",v=>shield.Width=v,100,panel);AddSlider("区域高度",shield.Height,2160,1,"DIP",v=>shield.Height=v,80,panel);expander.Content=panel;gamepadPage.Children.Add(expander);
        }
        gamepadPage.Children.Add(Ui.Button("添加防误触区域",()=>{if(layout.Shields.Count>=32){backend.Report("最多添加32个防误触区域。");return;}layout.Shields.Add(new(){Enabled=true,Name=Localization.T("防误触区域 {0}",layout.Shields.Count+1)});store.Save();BuildGamepad();}));
        UpdateGamepadSticky();
    }
    readonly Dictionary<PhysicalKeyBinding,bool> physicalExpansion=new();
    private void BuildPhysicalKeys()
    {
        physicalKeys.Children.Clear();
        var guide=new StackPanel{Spacing=8};
        guide.Children.Add(Ui.Description("Xbox手柄默认操作：摇杆或方向键选择，A 确认，B 取消；控制中心 LT/RT 减少/增加音量或亮度，LB/RB 上一首/下一首。",12));
        guide.Children.Add(Ui.Description("键盘和手柄可点击输入框记录。笔身侧键及 Xbox 系统键暂不支持；笔尾事件取决于设备与系统设置。",12));
        var settingsButtons=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
        settingsButtons.Children.Add(Ui.Button("设置系统电源按键",async()=>await TabletPowerSettings.Open()));
        settingsButtons.Children.Add(Ui.Button("设置系统笔按键",async()=>await TabletPenSettings.Open()));
        guide.Children.Add(settingsButtons);
        guide.Children.Add(Ui.Description("如需开启自定义电源按钮，请将系统电源按钮设置为“不执行任何操作”。如需开启笔尾按键绑定，请将系统笔按键改为“不采取任何操作”。",12));
        physicalKeys.Children.Add(Ui.Card(guide));physicalKeys.Children.Add(BuildTabletButtons());
        var list=store.Value.PhysicalKeys;
        physicalKeys.Children.Add(Ui.Text("其它实体按键",20));
        for(int i=0;i<list.Count;i++)if(!list[i].Keys.Contains(PhysicalKeyBinding.PowerKey))physicalKeys.Children.Add(PhysicalKeyCard(list[i],i));
        physicalKeys.Children.Add(Ui.Button("＋ 添加实体按键绑定",()=>{list.Add(new(){Name=Localization.T("实体按键 {0}",list.Count+1)});store.Save();BuildPhysicalKeys();}));
    }
    private FrameworkElement PhysicalKeyCard(PhysicalKeyBinding binding,int index)
    {
        var panel=new StackPanel{Spacing=12};
        Action? nameChangedLabel=null;
        bool fixedKeys=binding.Keys.Contains(PhysicalKeyBinding.PowerKey);
        if(fixedKeys)
        {
            // Title is shared with the expandable header.
        }
        else
        {
            var name=new TextBox{Header=Localization.T("名称"),Text=binding.Name};
            name.TextChanged+=(_,_)=>{binding.Name=name.Text;nameChangedLabel?.Invoke();store.Save();};
            panel.Children.Add(name);
            var sources=new[]{"Other","Xbox","PenTail"};
            var source=new ComboBox{Header=Localization.T("设备类型"),ItemsSource=new[]{"其它实体按键","Xbox 手柄","Surface Pen 笔尾按键"}.Select(Localization.T).ToArray(),SelectedIndex=Math.Max(0,Array.IndexOf(sources,binding.Source)),HorizontalAlignment=HorizontalAlignment.Stretch};
            source.SelectionChanged+=(_,_)=>{if(source.SelectedIndex<0)return;binding.Source=sources[source.SelectedIndex];store.Save();BuildPhysicalKeys();};panel.Children.Add(source);
            if(binding.Source=="Xbox"){
                var conditions=new[]{"Press","LongPress","DoubleClick"};
                var condition=new ComboBox{Header=Localization.T("触发条件"),ItemsSource=new[]{"点按","长按","双击"}.Select(Localization.T).ToArray(),SelectedIndex=Math.Max(0,Array.IndexOf(conditions,binding.XboxTrigger)),HorizontalAlignment=HorizontalAlignment.Stretch};
                condition.SelectionChanged+=(_,_)=>{if(condition.SelectedIndex>=0){binding.XboxTrigger=conditions[condition.SelectedIndex];store.Save();}};panel.Children.Add(condition);
                var holdOptions=new StackPanel{Spacing=10};holdOptions.Children.Add(SettingToggle("松手取消",()=>binding.CancelOnRelease,v=>binding.CancelOnRelease=v));AddSlider("长按触发时间",binding.HoldSeconds,5,.1,"秒",v=>binding.HoldSeconds=v,.2,holdOptions);panel.Children.Add(holdOptions);
                void HoldVisibility()=>holdOptions.Visibility=binding.XboxTrigger=="LongPress"?Visibility.Visible:Visibility.Collapsed;condition.SelectionChanged+=(_,_)=>HoldVisibility();HoldVisibility();
                holdOptions.Children.Add(Ui.Description("松手取消会收起本次打开的 TouchToys 面板或触控控件，不会关闭其它应用。",12));
                var capture=new TextBox{Header=Localization.T("手柄按键组合"),IsReadOnly=true,PlaceholderText=Localization.T("点击后按下手柄按键"),Text=PhysicalDeviceService.DescribeButtons(binding.GamepadButtons)};
                IDisposable? recording=null;bool recordingDirty=false;
                capture.IsEnabled=backend.PhysicalRecordingAvailable;
                capture.GotFocus+=(_,_)=>{
                    if(!backend.PhysicalRecordingAvailable)return;
                    stopPhysicalRecording?.Invoke();StopRecording();Activated+=RecordingActivation;
                    recording=backend.RecordPhysicalGamepad(buttons=>{
                        if(recording==null||capture.FocusState==FocusState.Unfocused||binding.GamepadButtons==buttons)return;
                        binding.GamepadButtons=buttons;capture.Text=PhysicalDeviceService.DescribeButtons(buttons);
                        if(backend.RuntimeAvailable)store.Save();else recordingDirty=true;
                    });
                    if(recording!=null)stopPhysicalRecording=StopRecording;
                    else{Activated-=RecordingActivation;backend.Report("Native controller recording is unavailable.");}
                };
                void StopRecording(){
                    Activated-=RecordingActivation;
                    if(stopPhysicalRecording==StopRecording)stopPhysicalRecording=null;
                    var old=recording;recording=null;
                    try{old?.Dispose();if(recordingDirty&&!nativeOwnerLost){store.Save();recordingDirty=false;}}
                    catch(Exception error){backend.Report(error.Message);}
                }
                void RecordingActivation(object sender,WindowActivatedEventArgs args){if(args.WindowActivationState==WindowActivationState.Deactivated)StopRecording();}
                capture.LostFocus+=(_,_)=>StopRecording();capture.Unloaded+=(_,_)=>StopRecording();panel.Children.Add(capture);
                panel.Children.Add(Ui.Button("清空",()=>{binding.GamepadButtons=0;capture.Text="";store.Save();}));
            }else if(binding.Source=="PenTail"){
                var events=new[]{"Click","DoubleClick","LongPress"};
                var gesture=new ComboBox{Header=Localization.T("笔尾操作"),ItemsSource=new[]{"单击","双击","长按"}.Select(Localization.T).ToArray(),SelectedIndex=Math.Max(0,Array.IndexOf(events,binding.PenGesture)),HorizontalAlignment=HorizontalAlignment.Stretch};
                gesture.SelectionChanged+=(_,_)=>{if(gesture.SelectedIndex<0)return;binding.PenGesture=events[gesture.SelectedIndex];store.Save();};panel.Children.Add(gesture);
        
            }else{
                string Label(IEnumerable<int> keys)=>string.Join(" + ",keys.Select(k=>k==PhysicalKeyBinding.PowerKey?Localization.T("电源键"):KeyCatalog.Format(new[]{k})));
                var capture=new TextBox{Header=Localization.T("实体按键"),IsReadOnly=true,PlaceholderText=Localization.T("点击后按下实体按键"),Text=Label(binding.Keys)};
                void Update(){capture.Text=Label(binding.Keys);store.Save();}
                IDisposable? recorder=null;bool active=false,recordingDirty=false;
                void AddKey(int key){
                    if(binding.Keys.Contains(key))return;
                    binding.Keys.Add(key);capture.Text=Label(binding.Keys);
                    if(recorder!=null&&!backend.RuntimeAvailable)recordingDirty=true;else store.Save();
                }
                capture.PreviewKeyDown+=(_,e)=>{
                    if(backend.RuntimeAvailable||recorder==null)AddKey(KeyCatalog.Normalize((int)e.Key));
                    e.Handled=true;
                };panel.Children.Add(capture);
                if(binding.Source is "Other" or "Keyboard"){

                    void Stop(){
                        active=false;Activated-=Deactivate;
                        if(stopPhysicalRecording==Stop)stopPhysicalRecording=null;
                        var old=recorder;recorder=null;
                        try{old?.Dispose();if(recordingDirty&&!nativeOwnerLost){store.Save();recordingDirty=false;}}
                        catch(Exception error){backend.Report(error.Message);}
                    }
                    void Deactivate(object sender,WindowActivatedEventArgs e){if(e.WindowActivationState==WindowActivationState.Deactivated)Stop();}
                    capture.GotFocus+=(_,_)=>{
                        stopPhysicalRecording?.Invoke();Stop();active=true;Activated+=Deactivate;
                        if(backend.PhysicalRecordingAvailable)recorder=backend.RecordPhysicalKeyboard(key=>{
                            if(active&&capture.FocusState!=FocusState.Unfocused)AddKey(key);
                        });
                        stopPhysicalRecording=Stop;
                    };capture.LostFocus+=(_,_)=>Stop();capture.Unloaded+=(_,_)=>Stop();
                    panel.Children.Add(Ui.Description("记录系统提供的键盘、媒体及功能键；被硬件或系统拦截的按键无法记录。",12));
                }
                panel.Children.Add(Ui.Button("清空",()=>{binding.Keys.Clear();Update();}));
            }
        }
        var actionEditor=ActionEditor(0,"绑定功能",custom:binding.Action,appearance:false,showEnabledToggle:false);var body=actionEditor.Child;actionEditor.Child=null;panel.Children.Add(body);
        var wheelMode=new ComboBox{Header=Localization.T("环形菜单触发模式"),ItemsSource=new[]{"释放方向触发","按 A 键触发"}.Select(Localization.T).ToArray(),SelectedIndex=(binding.WheelConfirmWithA??store.Value.WheelConfirmWithA)?1:0,HorizontalAlignment=HorizontalAlignment.Stretch};
        wheelMode.SelectionChanged+=(_,_)=>{binding.WheelConfirmWithA=wheelMode.SelectedIndex==1;store.Save();};
        void RefreshWheelMode()=>wheelMode.Visibility=binding.Action.Kind==ActionKind.BuiltIn&&binding.Action.Command=="Wheel"?Visibility.Visible:Visibility.Collapsed;
        panel.Children.Add(wheelMode);RefreshWheelMode();
        void BindingChanged()=>DispatcherQueue.TryEnqueue(RefreshWheelMode);
        panel.Loaded+=(_,_)=>{store.Changed+=BindingChanged;RefreshWheelMode();};panel.Unloaded+=(_,_)=>store.Changed-=BindingChanged;
        object header=Ui.Text(binding.Name,16);
        if(!fixedKeys){
            var bindingHeader=RemovableHeader(binding.Name,()=>{store.Value.PhysicalKeys.Remove(binding);store.Save();BuildPhysicalKeys();},out var title);
            bindingHeader.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
            var enabled=new ToggleSwitch{IsOn=binding.Action.Enabled,OnContent="",OffContent="",MinWidth=44,VerticalAlignment=VerticalAlignment.Center};
            void LabelToggle()=>Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(enabled,Localization.T("{0} 开关",binding.Name));
            nameChangedLabel=()=>{title.Text=binding.Name;LabelToggle();};
            LabelToggle();
            enabled.Toggled+=(_,_)=>{binding.Action.Enabled=enabled.IsOn;store.Save();};
            Grid.SetColumn(enabled,2);bindingHeader.Children.Add(enabled);header=bindingHeader;
        }
        bool presetXboxWheel=binding.IsXboxWheelPreset;
        var card=new Expander{Header=header,Content=panel,IsExpanded=physicalExpansion.GetValueOrDefault(binding,!presetXboxWheel),HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};
        card.Expanding+=(_,_)=>physicalExpansion[binding]=true;card.Collapsed+=(_,_)=>physicalExpansion[binding]=false;return card;
    }
    private void BuildDialStyle()
    {
        backend.RefreshRuntime();dialStyle.Children.Clear();var s=EditedDial;dialProfileHost.Content=ProfilePicker(true);
        var dialToggle=new ToggleSwitch{Header=Localization.T("显示虚拟 Dial"),IsOn=backend.DialVisible,IsEnabled=backend.DialAvailable};BindSwitch(dialToggle,()=>backend.DialVisible,v=>backend.SetDialVisible(v));dialStyle.Children.Add(Ui.Card(dialToggle));
        dialStyle.Children.Add(SettingToggle("拖动模式显示高亮描边",()=>s.MoveOutline,v=>s.MoveOutline=v));
        dialStyle.Children.Add(SettingToggle("允许鼠标操作",()=>s.MouseEnabled,v=>s.MouseEnabled=v));
        dialStyle.Children.Add(SettingToggle("晃动以关闭虚拟 Dial",()=>s.ShakeToClose,v=>s.ShakeToClose=v));
        dialStyle.Children.Add(SettingToggle("触发显示提示",()=>s.CenterToolHint,v=>s.CenterToolHint=v));
        dialStyle.Children.Add(SettingToggle("旋钮音效",()=>s.RotationSound,v=>s.RotationSound=v));
        AddSlider("旋转灵敏度",s.Sensitivity,4,.05,"倍",v=>s.Sensitivity=v,.05,dialStyle);
        AddSlider("旋钮大小",s.Size,320,2,"DIP",v=>s.Size=v,80,dialStyle);
        AddSlider("透明度",s.Opacity*100,100,.01,"%",v=>s.Opacity=v/100,target:dialStyle);
        AddSlider("闲置时间",s.IdleSeconds,10,.1,"秒",v=>s.IdleSeconds=v,target:dialStyle);
        AddSlider("闲置透明度",s.IdleOpacity*100,100,.01,"%",v=>s.IdleOpacity=v/100,target:dialStyle);
        dialStyle.Children.Add(ColorEditor("外圈颜色",s.OuterColor,v=>{s.OuterColor=v;store.Save();},"#000000"));
        dialStyle.Children.Add(ColorEditor("中心颜色",s.InnerColor,v=>{s.InnerColor=v;store.Save();},"#3A3A3A"));
        var resets=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};dialStyle.Children.Add(resets);
        resets.Children.Add(Ui.Button("重置旋钮位置",()=>{s.X=s.Y=null;store.Save();}));
        resets.Children.Add(Ui.Button("重置旋钮大小",()=>{s.Size=164;store.Save();BuildDialStyle();}));
    }
    private void BuildDialTools()
    {
        dialTools.Children.Clear();var s=EditedDial;dialProfileHost.Content=ProfilePicker(true);
        dialTools.Children.Add(Ui.Description("软件屏幕旋钮：旋转旋钮触发对应功能，拖动中间或双指拖动旋钮进行移动，长按中心或双击旋钮进入工具选择模式，单击旋钮确认。",12));
        AddSlider("长按进入工具选择的时间",s.HoldSeconds,3,.1,"秒",v=>s.HoldSeconds=v,.1,dialTools);
        dialTools.Children.Add(Ui.Description("每个操作可设置提示名称和图标；名称留空时显示绑定功能。",13));
        foreach(var item in s.Tools){var editor=DialToolEditor(item);editor.Tag=item;dialTools.Children.Add(editor);if(ReferenceEquals(item,revealDialTool)){editor.IsExpanded=true;editor.Loaded+=(_,_)=>DispatcherQueue.TryEnqueue(()=>{if(editor.IsLoaded)editor.StartBringIntoView();});}}
        var add=Ui.Button(Localization.T("＋ 添加工具"),()=>{var added=new DialTool{Name=Localization.T("工具 {0}",s.Tools.Count+1)};s.Tools.Add(added);revealDialTool=added;store.Save();BuildDialTools();});add.HorizontalAlignment=HorizontalAlignment.Left;dialTools.Children.Add(add);
    }
    private Expander DialToolEditor(DialTool item)
    {
        var tools=EditedDial.Tools;int index=tools.IndexOf(item);
        var heading=new Grid{ColumnSpacing=6};heading.ColumnDefinitions.Add(new());heading.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
        var title=Ui.Text($"{index+1}. {item.Name}",16);title.VerticalAlignment=VerticalAlignment.Center;heading.Children.Add(title);
        var buttons=new StackPanel{Orientation=Orientation.Horizontal,Spacing=4};Grid.SetColumn(buttons,1);heading.Children.Add(buttons);
        void Move(int offset){int current=tools.IndexOf(item),next=current+offset;if(next<0||next>=tools.Count)return;tools.RemoveAt(current);tools.Insert(next,item);store.Save();BuildDialTools();}
        var up=Ui.Button("上移",()=>Move(-1));up.IsEnabled=index>0;buttons.Children.Add(up);
        var down=Ui.Button("下移",()=>Move(1));down.IsEnabled=index<tools.Count-1;buttons.Children.Add(down);
        buttons.Children.Add(Ui.Button("删除",()=>{tools.Remove(item);store.Save();BuildDialTools();}));
        var expander=new Expander{Header=heading,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch,Margin=new Thickness(0,0,0,8)};
        foreach(var button in buttons.Children.OfType<Button>()){button.FontSize=12;button.Padding=new Thickness(10,6,10,6);button.MinHeight=32;}
        expander.Expanding+=(_,_)=>{
            if(expander.Content!=null)return;var editor=new StackPanel{Spacing=12};
            var name=new TextBox{Header = TouchAssistant.Services.Localization.T("工具名称"),Text=item.Name,MaxLength=40};name.TextChanged+=(_,_)=>{item.Name=name.Text;title.Text=$"{tools.IndexOf(item)+1}. {item.Name}";ScheduleSave();};editor.Children.Add(name);
            string[] ids={"Custom","Volume","Scroll","Zoom","Undo"};var preset=new ComboBox{Header = TouchAssistant.Services.Localization.T("旋转行为"),ItemsSource=new[]{"自定义功能","音量","滚动","缩放","撤销 / 重做"}.Select(TouchAssistant.Services.Localization.T).ToArray(),SelectedIndex=Math.Max(0,Array.IndexOf(ids,item.Preset)),HorizontalAlignment=HorizontalAlignment.Stretch};editor.Children.Add(preset);
            editor.Children.Add(ActionEditor(0,"单击中心",custom:item.Tap));
            var bindings=new StackPanel{Spacing=12};editor.Children.Add(bindings);
            void Bindings(){bindings.Children.Clear();bindings.Children.Add(ActionEditor(0,"顺时针",custom:item.Clockwise,appearance:true,styleOnly:item.Preset!="Custom"));bindings.Children.Add(ActionEditor(0,"逆时针",custom:item.CounterClockwise,appearance:true,styleOnly:item.Preset!="Custom"));}
            preset.SelectionChanged+=(_,_)=>{if(preset.SelectedIndex<0)return;item.Preset=ids[preset.SelectedIndex];store.Save();Bindings();};Bindings();expander.Content=editor;
        };return expander;
    }
    private void BuildArk()
    {
        ark.Children.Clear();arkProfileIndex=Math.Clamp(arkProfileIndex,0,store.Value.ArkProfiles.Count-1);var profile=store.Value.ArkProfiles[arkProfileIndex];var s=profile.Options!;

        var enabled=new ToggleSwitch{Header = TouchAssistant.Services.Localization.T("显示快捷方舟"),IsOn=s.ArkEnabled};BindSwitch(enabled,()=>s.ArkEnabled,v=>s.ArkEnabled=v);ark.Children.Add(Ui.Card(enabled));
        var outline=new ToggleSwitch{Header = TouchAssistant.Services.Localization.T("拖动模式显示高亮描边"),IsOn=s.ArkMoveOutline};BindSwitch(outline,()=>s.ArkMoveOutline,v=>s.ArkMoveOutline=v);ark.Children.Add(Ui.Card(outline));
        var mouse=new ToggleSwitch{Header = TouchAssistant.Services.Localization.T("允许鼠标操作快捷方舟"),IsOn=s.ArkMouseEnabled};BindSwitch(mouse,()=>s.ArkMouseEnabled,v=>s.ArkMouseEnabled=v);ark.Children.Add(Ui.Card(mouse));
        ark.Children.Add(SettingToggle("晃动以关闭快捷方舟",()=>s.ArkShakeToClose,v=>s.ArkShakeToClose=v));
        AddSlider("方舟大小",s.ArkSize,128,2,"DIP",v=>s.ArkSize=v,40,ark);
        AddSlider("方舟透明度",s.ArkOpacity*100,100,.01,"%",v=>s.ArkOpacity=v/100,target:ark);
        AddSlider("闲置时间",s.ArkIdleSeconds,10,.1,"秒",v=>s.ArkIdleSeconds=v,target:ark);
        AddSlider("闲置透明度",s.ArkIdleOpacity*100,100,.01,"%",v=>s.ArkIdleOpacity=v/100,target:ark);
        var global = profile;
        ark.Children.Add(ColorEditor("方舟背景颜色", global.Color, c => { global.Color = c; store.Save(); },"#30343B"));
        var resets=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};ark.Children.Add(resets);
        resets.Children.Add(Ui.Button("重置方舟位置", () => { s.ArkX = s.ArkY = null; store.Save(); }));
        resets.Children.Add(Ui.Button("重置方舟大小", () => { s.ArkSize = 58; store.Save(); BuildArk(); }));
        ark.Children.Add(Ui.Text("方舟手势", 18));
        ark.Children.Add(ActionEditor(0,"单击",custom:global.Tap,appearance:false));
        ark.Children.Add(ActionEditor(0,"双击",custom:global.DoubleTap,appearance:false));
        ark.Children.Add(ActionEditor(0,"三击",custom:global.TripleTap,appearance:false));
        ark.Children.Add(ActionEditor(0,"拖动",custom:global.Drag,appearance:false));

        AddSlider("长按触发时间",s.ArkHoldSeconds,3,.1,"秒",v=>s.ArkHoldSeconds=v,target:ark);
        ark.Children.Add(Ui.Text("长按方舟永久显示全部气泡，再次点击方舟取消。",12));
        BuildBubbleTabs();
    }
    private FrameworkElement BubblePage()
    {
        bubbleTabs.ShowHeaders=false;
        return bubbleTabs;
    }
    private void AddProfile()
    {
        store.Value.ArkProfiles.Add(new(){Name="未绑定应用"});arkProfileIndex=store.Value.ArkProfiles.Count-1;store.Save();BuildBubbleTabs();
    }
    private void BuildBubbleTabs()
    {
        bubbleProfileHost.Content=ApplicationPicker(store.Value.ArkProfiles.Select((p,i)=>i==0?Localization.T("全局配置"):Localization.T(p.Name)).ToArray(),arkProfileIndex,i=>{arkProfileIndex=i;BuildArk();},async()=>{var app=await Ui.PickLauncherAsync(((FrameworkElement)Content).XamlRoot,this);if(app==null||closed||Ui.HostExitStarted)return;string target=string.IsNullOrWhiteSpace(app.MatchTarget)?app.Target:app.MatchTarget;int index=store.Value.ArkProfiles.FindIndex(p=>WindowCatalog.NormalizeTarget(p.Target)==WindowCatalog.NormalizeTarget(target));if(index<0){var copy=CopyConfig(store.Value.ArkProfiles[arkProfileIndex]);copy.Name=app.Name;copy.Target=target;store.Value.ArkProfiles.Add(copy);index=store.Value.ArkProfiles.Count-1;}arkProfileIndex=index;store.Save();BuildArk();},arkProfileIndex==0?null:()=>{store.Value.ArkProfiles.RemoveAt(arkProfileIndex);arkProfileIndex=0;store.Save();BuildArk();});
        rebuildingBubbleTabs=true;
        try {
            bubbleCache.Clear();
            bubbleTabs.Items.Clear();
            for(int i=0;i<store.Value.ArkProfiles.Count;i++) bubbleTabs.Items.Add(new SettingsTab{Header=Localization.T(i==0?"全局设置":store.Value.ArkProfiles[i].Name)});
            bubbleTabs.SelectedIndex=Math.Clamp(arkProfileIndex,0,store.Value.ArkProfiles.Count-1);
        } finally { rebuildingBubbleTabs=false; }
        if(!bubbleEventsWired){bubbleEventsWired=true;bubbleTabs.SelectionChanged+=(_,e)=>{
            if(rebuildingBubbleTabs||!ReferenceEquals(e.OriginalSource,bubbleTabs)||bubbleTabs.SelectedIndex<0)return;
            arkProfileIndex=bubbleTabs.SelectedIndex;
            DispatcherQueue.TryEnqueue(()=>{if(!closed)LoadBubbleTab();});
        };}
        LoadBubbleTab();
    }
    private void LoadBubbleTab()
    {
        int selectedIndex=bubbleTabs.SelectedIndex;
        if(selectedIndex<0||selectedIndex>=store.Value.ArkProfiles.Count||bubbleTabs.SelectedItem is not SettingsTab tab)return;
        bubbleCache.Remove(tab);bubbleCache.AddLast(tab);
        while(bubbleCache.Count>3){var oldest=bubbleCache.First!.Value;bubbleCache.RemoveFirst();oldest.Content=null;}
        if(tab.Content!=null)return;
        // Keep already-built profile pages when navigating; only refresh edited content.
        var s=store.Value;var profile=s.ArkProfiles[selectedIndex];
            var panel = new StackPanel { Spacing = 12, Padding = new Thickness(0) };
            if (selectedIndex > 0) {
                panel.Children.Add(ColorEditor("专属方舟背景颜色", profile.Color, c => { profile.Color = c; store.Save(); },"#30343B"));
                AddSlider("专属方舟不透明度", profile.Opacity*100, 100, .01, "%", v => profile.Opacity=v/100, target:panel);
                panel.Children.Add(Ui.Button("删除此应用配置", () => { s.ArkProfiles.Remove(profile); arkProfileIndex=0; store.Save(); BuildBubbleTabs(); }));
            }
            panel.Children.Add(SettingToggle("气泡跟随方舟移动",()=>profile.Follow??true,v=>profile.Follow=v));
            panel.Children.Add(ColorEditor("气泡背景颜色", profile.BubbleColor, c => { profile.BubbleColor=c;store.Save(); },"#30343B"));
            AddSlider("气泡不透明度",profile.BubbleOpacity*100,100,.01,"%",v=>profile.BubbleOpacity=v/100,target:panel);
            panel.Children.Add(Ui.Description("长按气泡固定显示，再次长按取消。未填写文字时自动显示快捷键或功能名。",12));
            for (int i = 0; i < profile.Buttons.Count; i++) {
                var bubble=profile.Buttons[i];string label=Localization.T("随行气泡 {0}",i+1);
                var heading=RemovableHeader(Localization.T(label),()=>{profile.Buttons.Remove(bubble);store.Save();RefreshBubbleContent();},out _);var expander=new Expander{Header=heading,IsExpanded=false,HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};
                expander.Expanding+=(_,_)=>{
                if(expander.Content!=null)return;
                var controls=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8};
                var pin=new ToggleSwitch{IsOn=bubble.Pinned,OnContent = TouchAssistant.Services.Localization.T("永久显示"),OffContent = TouchAssistant.Services.Localization.T("永久显示")};BindSwitch(pin,()=>bubble.Pinned,v=>bubble.Pinned=v);ToolTipService.SetToolTip(pin,Localization.T("永久显示时双击气泡可持续按住绑定的键盘按键，再次双击释放。"));controls.Children.Add(pin);

                expander.Content=ActionEditor(0,label,custom:bubble.Action,accessory:controls);
                };
                expander.Collapsed+=(_,_)=>{expander.Content=null;};
                panel.Children.Add(expander);
            }
            panel.Children.Add(Ui.Button("＋ 添加随行气泡",()=>{profile.Buttons.Add(new(){X=70,Y=(profile.Buttons.Count%8)*54,Action=new()});store.Save();RefreshBubbleContent(scrollToBottom:true);PreviewBubbles?.Invoke(profile);}));
        tab.Content=SettingsScroll(panel);
    }
    private bool bubbleEventsWired, rebuildingBubbleTabs;
#if DEBUG
    internal void CheckSecondaryCategoryControls(bool realized){
        if((gesturesBacking?.Children.Count>0)!=realized||
           (dialToolsBacking?.Children.Count>0)!=realized)
            throw new InvalidOperationException("Unexpected secondary settings realization: "+realized);
    }
#endif
#if DEBUG
    // Diagnostic-only layout. Calibrated with actual sizes from the baseline
    // at the same fixture width, never shipped as a hard-coded size table.
    private sealed class CalibratedEdgeLayout:VirtualizingLayout
    {
        private readonly double[] heights;
        private readonly double spacing;
        private readonly List<(UIElement Element,double Y,double Height)> realized=new();
        private bool expanded;
        internal void Expand(){expanded=true;InvalidateMeasure();}
        internal CalibratedEdgeLayout(double[] heights,double spacing){this.heights=heights;this.spacing=spacing;}
        protected override Windows.Foundation.Size MeasureOverride(VirtualizingLayoutContext context,Windows.Foundation.Size availableSize)
        {
            realized.Clear();double y=0,width=availableSize.Width;
            var rect=context.RealizationRect;
            for(int i=0;i<context.ItemCount;i++){
                double h=heights[i];
                if(expanded||y+h>=rect.Y&&y<=rect.Y+rect.Height||i==context.RecommendedAnchorIndex){
                    var element=context.GetOrCreateElementAt(i);
                    element.Measure(new Windows.Foundation.Size(width,double.PositiveInfinity));
                    h=element.DesiredSize.Height;heights[i]=h;
                    realized.Add((element,y,h));
                }
                y+=h+(i+1<context.ItemCount?spacing:0);
            }
            return new Windows.Foundation.Size(width,y);
        }
        protected override Windows.Foundation.Size ArrangeOverride(VirtualizingLayoutContext context,Windows.Foundation.Size finalSize)
        {
            foreach(var item in realized)item.Element.Arrange(new Windows.Foundation.Rect(0,item.Y,finalSize.Width,item.Height));
            return finalSize;
        }
    }
    internal sealed record EdgeProbeKey(int WindowWidth,double TabsWidth,double Scale,double TextScale,bool HighContrast,ElementTheme Theme,string Language,string Culture,bool InputAccess,string ConfigHash);
    internal EdgeProbeKey CaptureEdgeProbeKey(){
        ShowPageForCapture(4,0);
        ((FrameworkElement)Content).UpdateLayout();
        var tabs=(SettingsTabs)CurrentPage!;
        var bytes=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(store.Value);
        return new(AppWindow.Size.Width,tabs.ActualWidth,tabs.XamlRoot.RasterizationScale,new Windows.UI.ViewManagement.UISettings().TextScaleFactor,new Windows.UI.ViewManagement.AccessibilitySettings().HighContrast,tabs.ActualTheme,store.Value.Language,
            System.Globalization.CultureInfo.CurrentUICulture.Name,backend.InputAccess,Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes)));
    }
    internal (ScrollViewer View,ItemsRepeater? Repeater,int Count,bool Hit) PrepareCachedEdgeProbe(EdgeProbeKey key,double[] heights){
        var actual=CaptureEdgeProbeKey();
        bool hit=actual==key&&heights.Length==edges.Children.Count&&heights.All(h=>double.IsFinite(h)&&h>=0);
        var prepared=PrepareEdgeViewportProbe(hit,false,hit?(double[])heights.Clone():null);
        return(prepared.View,prepared.Repeater,prepared.Count,hit);
    }
    internal void RestoreEdgeViewportProbe(ScrollViewer view,ItemsRepeater? repeater,double? stableOffset=null){
        double offset=stableOffset??view.VerticalOffset;
        if(repeater!=null){repeater.ItemsSource=null;view.Content=edges;}
        BuildEdges();
        ((FrameworkElement)Content).UpdateLayout();
        view.ChangeView(null,Math.Min(offset,view.ScrollableHeight),null,true);
    }
    internal void ExpandEdgeViewportProbe(ScrollViewer view,ItemsRepeater repeater,double stableOffset){
        if(repeater.Layout is not CalibratedEdgeLayout layout)throw new InvalidOperationException("Unexpected edge layout");
        layout.Expand();
        ((FrameworkElement)Content).UpdateLayout();
        view.ChangeView(null,Math.Min(stableOffset,view.ScrollableHeight),null,true);
    }
    internal Control? FocusEdgeViewportProbe(ScrollViewer view){
        foreach(var control in FindVisualChildren<Control>((DependencyObject)view.Content)){
            if(control is not (Button or TextBox or ComboBox or ToggleSwitch)||!control.IsLoaded||!control.IsEnabled||!control.IsTabStop)continue;
            var p=control.TransformToVisual(view).TransformPoint(new Windows.Foundation.Point(0,0));
            if(p.Y>=8&&p.Y+control.ActualHeight<=view.ViewportHeight-8&&control.Focus(FocusState.Programmatic))return control;
        }
        return null;
    }
    internal bool BringEdgeViewportFeatureProbe(string name,ScrollViewer view){
        var text=FindVisualChildren<TextBlock>((DependencyObject)view.Content).FirstOrDefault(t=>t.Text==Localization.T(name));
        if(text==null||!text.IsLoaded)return false;
        text.StartBringIntoView(new BringIntoViewOptions{AnimationDesired=false});
        return true;
    }
    internal bool CheckEdgeFeatureAnchor(string name,ScrollViewer view){
        var text=FindVisualChildren<TextBlock>((DependencyObject)view.Content).FirstOrDefault(t=>t.Text==Localization.T(name));
        if(text==null||!text.IsLoaded)return false;
        var p=text.TransformToVisual(view).TransformPoint(new Windows.Foundation.Point(0,0));
        return p.Y>=-1&&p.Y<view.ViewportHeight;
    }
    private bool edgeFactoryProbe;
    internal int EdgeFactoryTailCreated {get;private set;}
    internal void EnableEdgeFactoryProbe()=>edgeFactoryProbe=true;
    internal (ScrollViewer View,ItemsRepeater Repeater,int Count) PrepareFactoryEdgeProbe(double[] calibrated){
        ShowPageForCapture(4,0);
        var tabs=(SettingsTabs)CurrentPage!;
        var view=(ScrollViewer)tabs.Items[1].Content!;
        var prefix=edges.Children.ToArray();
        var tail=EdgeTailFactories().ToArray();
        if(prefix.Length!=9||prefix.Length+tail.Length!=calibrated.Length)throw new InvalidOperationException("Unexpected factory item count");
        edges.Children.Clear();
        var template=(DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><ContentPresenter HorizontalAlignment='Stretch'/></DataTemplate>");
        var repeater=new ItemsRepeater{Layout=new CalibratedEdgeLayout((double[])calibrated.Clone(),edges.Spacing),ItemTemplate=template,VerticalCacheLength=0.5,Margin=edges.Padding};
        repeater.ElementPrepared+=(sender,args)=>{
            var host=(ContentPresenter)args.Element;
            var index=args.Index;
            if(index<prefix.Length)host.Content=prefix[index];
            else {host.Content=tail[index-prefix.Length]();EdgeFactoryTailCreated++;}
        };
        repeater.ElementClearing+=(sender,args)=>{((ContentPresenter)args.Element).Content=null;};
        repeater.ItemsSource=Enumerable.Range(0,calibrated.Length).Select(i=>i.ToString(System.Globalization.CultureInfo.InvariantCulture)).ToArray();
        view.Content=repeater;
        return(view,repeater,calibrated.Length);
    }
    internal bool CheckFactoryLastEditor(FrameworkElement last,bool enabled){
        var root=last is ContentPresenter host?host.Content as DependencyObject:last;
        if(root is not Border)return false;
        var title=FindVisualChildren<TextBlock>(root).FirstOrDefault(t=>t.Text==Localization.T("\u5411\u4e0b\u6ed1\u52a8"));
        var toggle=FindVisualChildren<ToggleSwitch>(root).FirstOrDefault();
        return title!=null&&toggle!=null&&toggle.IsOn==enabled;
    }
    internal double[] CaptureEdgeItemHeights()=>edges.Children.Select(e=>e.DesiredSize.Height).ToArray();
    internal (ScrollViewer View,ItemsRepeater? Repeater,int Count,int HeaderCount) PrepareEdgeViewportProbe(bool virtualized,bool segmented,double[]? calibrated)
    {
        ShowPageForCapture(4,0);
        var tabs=(SettingsTabs)CurrentPage!;
        var view=(ScrollViewer)tabs.Items[1].Content!;
        var elements=edges.Children.ToArray();
        if(!virtualized)return(view,null,elements.Length,elements.Length);
        // Isolated prototype: same original UI elements, no model or input changes.
        // Not used by normal Settings navigation or deep links.
        int headerCount=segmented?9:0;
        for(int i=elements.Length-1;i>=headerCount;i--)edges.Children.RemoveAt(i);
        VirtualizingLayout layout=calibrated==null?new StackLayout{Spacing=edges.Spacing}:new CalibratedEdgeLayout(calibrated,edges.Spacing);
        var repeater=new ItemsRepeater{Layout=layout,ItemsSource=elements.Skip(headerCount).ToArray(),VerticalCacheLength=0.5};
        if(segmented)edges.Children.Add(repeater);
        else {repeater.Margin=edges.Padding;view.Content=repeater;}
        return(view,repeater,elements.Length,headerCount);
    }
#endif
    internal void CheckUnvisitedCategoryControls(){
        if(gamepadPageBacking!=null||physicalKeysBacking!=null||appearanceBacking!=null||automationBacking!=null||
           floatingBacking!=null||gesturesBacking!=null||multiTouchBacking!=null||edgesBacking!=null||arkBacking!=null||
           dialStyleBacking!=null||dialToolsBacking!=null||bubbleTabsBacking!=null||ballProfileHostBacking!=null||
           dialProfileHostBacking!=null||gestureProfileHostBacking!=null||bubbleProfileHostBacking!=null)
            throw new InvalidOperationException("Unvisited settings controls were realized");
    }
    internal void CheckLazyNavigation(){
        RefreshGamepad();
        foreach(int index in new[]{1,2,3,4,5,7,8,9,10,11,12}){
            ShowPageForCapture(index);if(CurrentPage==null)throw new InvalidOperationException("Lazy page missing: "+index);
            if(index<=5){
                var tabs=CurrentPage as SettingsTabs??(CurrentPage as ScrollViewer)?.Content as SettingsTabs;
                if(tabs==null||tabs.Items.Count!=2||tabs.SelectedItem?.Content==null)throw new InvalidOperationException("Lazy tabs missing: "+index);
                ShowPageForCapture(index,1);
                if(tabs.SelectedIndex!=1||tabs.SelectedItem?.Content==null)throw new InvalidOperationException("Second lazy tab missing: "+index);
                ShowPageForCapture(index,0);
            }
        }
        if(!appearanceBuilt||appearance.Children.Count==0||appearance.Children[0] is not ComboBox colorMode||colorMode.SelectedIndex!=Math.Clamp(store.Value.AppearanceColorMode,0,2))throw new InvalidOperationException("Appearance color selector not built or synchronized");ShowPageForCapture(0);
    }
    internal void CheckNavigation()
    {
        if((ReadStyle(Ui.Handle(this),-20).ToInt64()&8)!=0)throw new InvalidOperationException("设置窗口仍然永久置顶。");
        if(navigation.MenuItems.Count!=12)throw new InvalidOperationException("设置侧边栏分类数量错误。");
        navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(n=>Equals(n.Tag,1));
        if(CurrentPage is not SettingsTabs dot||dot.Items.Count!=2)throw new InvalidOperationException("圆点页面没有两个子页面。");
        navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(n=>Equals(n.Tag,2));
        if(CurrentPage is not SettingsTabs boat||boat.Items.Count!=2)throw new InvalidOperationException("方舟页面没有两个子页面。");
        navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(n=>Equals(n.Tag,3));
        if(CurrentPage is not SettingsTabs dial||dial.Items.Count!=2)throw new InvalidOperationException("Dial 页面没有两个子页面。");
        navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(n=>Equals(n.Tag,4));
        if(CurrentPage is not SettingsTabs input||input.Items.Count!=2)throw new InvalidOperationException("手势设置没有两个标签页。");
        input.SelectedIndex=1;input.SelectedIndex=0;
        navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(n=>Equals(n.Tag,2));
        int prior=store.Value.ArkProfiles.Count;
        AddProfile();
        if(store.Value.ArkProfiles.Count!=prior+1||bubbleTabs.SelectedIndex!=prior)throw new InvalidOperationException("新增应用标签未保持选中。");
        store.Value.ArkProfiles.RemoveAt(prior);arkProfileIndex=0;store.Save();BuildBubbleTabs();
        navigation.SelectedItem=navigation.MenuItems[0];
    }
    internal async System.Threading.Tasks.Task CheckV0810Async(Action capture)
    {
        void Press(Button b){var p=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(b);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)p.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();}
        System.Collections.Generic.IEnumerable<T> Descendants<T>(DependencyObject element) where T:DependencyObject{if(element is T item)yield return item;for(int i=0;i<VisualTreeHelper.GetChildrenCount(element);i++)foreach(var child in Descendants<T>(VisualTreeHelper.GetChild(element,i)))yield return child;}
        if(navigation.MenuItems.OfType<NavigationViewItem>().Any(x=>Equals(x.Content,"播放器设置")))throw new InvalidOperationException("播放器入口未删除。");
        ShowPageForCapture(3,1);var fixture=new DialTool{Name="行为配置验证",Preset="Custom",Tap=new(){Kind=ActionKind.Keys}};store.Value.Dial.Tools.Add(fixture);store.Save();
        try{
            var editor=DialToolEditor(fixture);dialTools.Children.Insert(0,editor);editor.IsExpanded=true;dialTools.UpdateLayout();await System.Threading.Tasks.Task.Delay(200);
            var detail=(StackPanel)editor.Content!;
            var tapCard=(Border)detail.Children[2];var tapPanel=(StackPanel)tapCard.Child;
            foreach(string name in new[]{"Ctrl","Shift","Alt"})Press(Descendants<Button>(tapPanel).Single(b=>Equals(b.Content,name)));
            if(!fixture.Tap!.Keys.SequenceEqual(new[]{0x11,0x10,0x12}))throw new InvalidOperationException("快捷修饰键未加入组合。");
            var keyEntry=Descendants<TextBox>(tapPanel).Single(b=>b.IsReadOnly);var ctrl=Descendants<Button>(tapPanel).Single(b=>Equals(b.Content,"Ctrl"));
            if(VisualTreeHelper.GetParent(ctrl)!=VisualTreeHelper.GetParent(keyEntry)||Grid.GetColumn(ctrl)>=Grid.GetColumn(keyEntry))throw new InvalidOperationException("修饰键和输入框没有同排排列。");
            foreach(var card in new[]{tapCard}.Concat(((StackPanel)detail.Children[3]).Children.OfType<Border>())){
                var style=Descendants<Expander>(card).Single();style.IsExpanded=true;card.UpdateLayout();await System.Threading.Tasks.Task.Delay(80);
                if(!Descendants<TextBox>(card).Any(x=>Equals(x.Header,"显示文字"))||!Descendants<ComboBox>(card).Any(x=>Equals(x.Header,"图标")))throw new InvalidOperationException("行为缺少文字/图标编辑器。");
                style.IsExpanded=false;
            }
            capture();
            ((ComboBox)detail.Children[1]).SelectedIndex=1;detail.UpdateLayout();await System.Threading.Tasks.Task.Delay(80);
            if(((StackPanel)detail.Children[3]).Children.Count!=2)throw new InvalidOperationException("预设旋转行为没有独立样式配置。");
        }finally{store.Value.Dial.Tools.Remove(fixture);store.Save();BuildDialTools();}
    }
    internal async System.Threading.Tasks.Task CheckDialEditorAsync()
    {
        ShowPageForCapture(3,1);var add=dialTools.Children.OfType<Button>().Single();var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(add);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();await System.Threading.Tasks.Task.Delay(150);var added=store.Value.Dial.Tools.Last();
        try{
            var pivot=(SettingsTabs)CurrentPage!;var viewport=(ScrollViewer)((SettingsTab)pivot.Items[1]).Content!;
            viewport.UpdateLayout();viewport.ChangeView(null,double.MaxValue,null,true);await System.Threading.Tasks.Task.Delay(150);
            var editor=dialTools.Children.OfType<Expander>().Single(e=>ReferenceEquals(e.Tag,added));editor.StartBringIntoView();editor.UpdateLayout();await System.Threading.Tasks.Task.Delay(100);
            
            if(!editor.IsExpanded)throw new InvalidOperationException("新增 Dial 工具未自动展开配置。");await System.Threading.Tasks.Task.Delay(100);if(editor.Content is not StackPanel detail||detail.Children.Count<3)throw new InvalidOperationException("Dial 自定义工具绑定编辑器未展开。");
        }finally{store.Value.Dial.Tools.Remove(added);store.Save();BuildDialTools();}
    }
    internal async System.Threading.Tasks.Task CheckV083Async()
    {
        void Press(Button button){var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(button);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();}
        System.Collections.Generic.IEnumerable<T> Descendants<T>(DependencyObject root) where T:DependencyObject {
            if(root is T match)yield return match;
            for(int i=0;i<VisualTreeHelper.GetChildrenCount(root);i++)foreach(var child in Descendants<T>(VisualTreeHelper.GetChild(root,i)))yield return child;
        }
        ShowPageForCapture(2,1);await System.Threading.Tasks.Task.Delay(200);LoadBubbleTab();
        var tab=(SettingsTab)bubbleTabs.SelectedItem!;var profile=store.Value.ArkProfiles[bubbleTabs.SelectedIndex];var original=profile.Buttons.ToArray();
        try{
            var content=(FrameworkElement)tab.Content!;content.UpdateLayout();
            Press(Descendants<Button>(content).Single(b=>Equals(b.Content,"＋ 添加随行气泡")));await System.Threading.Tasks.Task.Delay(200);
            if(!ReferenceEquals(tab,bubbleTabs.SelectedItem)||tab.Content==null||profile.Buttons.Count!=original.Length+1)throw new InvalidOperationException("Adding a bubble lost the selected page.");
            var bubblePanel=(StackPanel)((ScrollViewer)tab.Content!).Content;var bubbleEditor=bubblePanel.Children.OfType<Expander>().Last();bubbleEditor.IsExpanded=true;
            ((FrameworkElement)tab.Content!).UpdateLayout();Press(Descendants<Button>(bubbleEditor).First(b=>Equals(b.Content,"删除")));await System.Threading.Tasks.Task.Delay(200);
            if(tab.Content==null||profile.Buttons.Count!=original.Length)throw new InvalidOperationException("Removing a bubble lost page content.");
            var cached=tab.Content;ShowPageForCapture(0);ShowPageForCapture(2,1);await System.Threading.Tasks.Task.Delay(100);
            if(!ReferenceEquals(cached,tab.Content))throw new InvalidOperationException("Navigation unnecessarily rebuilt the bubble profile.");
        }finally{profile.Buttons.Clear();profile.Buttons.AddRange(original);store.Save();RefreshBubbleContent();}
        BuildFloating();BuildArk();bool ball=store.Value.BallEnabled,boat=store.Value.ArkEnabled;
        try{
            store.Value.BallEnabled=!ball;store.Value.ArkEnabled=!boat;store.Save();
            foreach(var title in new[]{"显示触控圆点","显示快捷方舟"}){
                var binding=switchBindings.Last(x=>x.TryGetTarget(out var control)&&Equals(control.Header,title));
                if(!binding.TryGetTarget(out var control)||!switchReaders.TryGetValue(control,out var read)||control.IsOn!=read())throw new InvalidOperationException("External state change did not synchronize switch: "+title);
            }
        }finally{store.Value.BallEnabled=ball;store.Value.ArkEnabled=boat;store.Save();}
        Ui.PresentTemporarilyTopmost(this);if((ReadStyle(Ui.Handle(this),-20).ToInt64()&8)==0)throw new InvalidOperationException("Settings was not temporarily raised.");
        await System.Threading.Tasks.Task.Delay(1000);if((ReadStyle(Ui.Handle(this),-20).ToInt64()&8)!=0)throw new InvalidOperationException("Settings stayed topmost.");
    }
    internal void ShowFeature(string feature)
    {
        var destination=feature switch{
            "\u7535\u6e90\u952e\u53ca\u97f3\u91cf\u952e" => (10,0),
            "左侧向内滑动" or "右侧向内滑动" or "顶部向下滑动" or "底部向上滑动" => (4,1),
            "全局手势" => (4,0), "触控圆点" => (1,0), "快捷方舟" => (2,0), "虚拟 Dial" => (3,0),
            "切换摇杆和按钮" => (8,0), "切换 TT触摸板" => (5,1), "系统触摸键盘" => (5,0), _ => (0,0)
        };
        ShowPageForCapture(destination.Item1,destination.Item2);
        if(destination==(4,1))BuildEdges();
        string anchor=feature switch{"顶部向下滑动"=>"左上向内滑动","仅屏蔽关闭按钮的触摸操作"=>"最大化窗口右上角防误触",_=>feature};
        DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low,()=>{
            if(closed)return;
            FrameworkElement? Find(DependencyObject node){
                if(node is TextBlock text&&text.Text==Localization.T(anchor))return text;
                if(node is ToggleSwitch toggle&&Equals(toggle.Header,Localization.T(anchor)))return toggle;
                for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++){var found=Find(VisualTreeHelper.GetChild(node,i));if(found!=null)return found;}
                return null;
            }
            if(navigation.Content is DependencyObject content)Find(content)?.StartBringIntoView(new BringIntoViewOptions{AnimationDesired=false});
        });
    }
    internal void ShowPageForCapture(int page,int tab=0){if(closed)return;navigation.SelectedItem=navigation.MenuItems.OfType<NavigationViewItem>().Single(i=>Equals(i.Tag,page));if(CurrentPage is SettingsTabs pivot)pivot.SelectedIndex=tab;else if(CurrentPage is ScrollViewer scroll&&scroll.Content is SettingsTabs input)input.SelectedIndex=tab;}
    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool ClientToScreen(nint window,ref Win32.POINT point);
    private object? CurrentPage {get{var page=(navigation?.Content as Grid)?.Children.LastOrDefault();return page is Grid g&&page is not SettingsTabs?g.Children.LastOrDefault():page;}}
    internal void DarkCapture(bool dark)=>((FrameworkElement)Content).RequestedTheme=dark?ElementTheme.Dark:ElementTheme.Default;
    private static nint ReadStyle(nint h,int index) => TouchAssistant.Native.WindowLong.Get(h, index);
    internal async System.Threading.Tasks.Task CheckDiagnosticsAsync()
    {
        diagnosticTesting=true;diagnosticExport=null;diagnosticError=null;ShowPageForCapture(0);
        try{
            var panel=basic.Children.OfType<Border>().Select(b=>b.Child).OfType<StackPanel>().Single(p=>p.Children.OfType<Button>().Any(b=>Equals(b.Content,"导出诊断包")));
            var button=panel.Children.OfType<Button>().Single(b=>Equals(b.Content,"导出诊断包"));
            var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(button);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();
            for(int i=0;i<100&&diagnosticExport==null&&diagnosticError==null;i++)await System.Threading.Tasks.Task.Delay(50);
            if(diagnosticError!=null)throw new InvalidOperationException("诊断包导出失败",diagnosticError);
            if(diagnosticExport==null)throw new InvalidOperationException("诊断导出按钮没有生成文件。");
            using var zip=System.IO.Compression.ZipFile.OpenRead(diagnosticExport);
            if(zip.GetEntry("application.json")==null||zip.GetEntry("application.log")==null||zip.GetEntry("summary.json")==null)throw new InvalidOperationException("诊断包缺少应用级信息。");
        }finally{diagnosticTesting=false;if(diagnosticExport!=null&&System.IO.File.Exists(diagnosticExport))System.IO.File.Delete(diagnosticExport);}
    }
    internal async System.Threading.Tasks.Task CheckGestureEditorAsync(Action capture)
    {
        System.Collections.Generic.IEnumerable<T> Descendants<T>(DependencyObject element) where T:DependencyObject{if(element is T item)yield return item;for(int i=0;i<VisualTreeHelper.GetChildrenCount(element);i++)foreach(var child in Descendants<T>(VisualTreeHelper.GetChild(element,i)))yield return child;}
        ShowPageForCapture(4);int before=store.Value.MultiTouch.Bindings.Count;
        var add=multiTouch.Children.OfType<Button>().Single(b=>Equals(b.Content,"添加手势绑定"));
        var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(add);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();
        multiTouch.UpdateLayout();await System.Threading.Tasks.Task.Delay(100);
        var binding=store.Value.MultiTouch.Bindings.Last();
        try{
            if(multiTouch.Children.Last() is not Button last||!Equals(last.Content,"添加手势绑定"))throw new InvalidOperationException("新增绑定未位于添加按钮上方。");
            if(store.Value.MultiTouch.Bindings.Count!=before+1)throw new InvalidOperationException("自定义手势添加失败。");
            binding.Gesture="Custom";BuildMultiTouch();multiTouch.UpdateLayout();
            var count=Descendants<ComboBox>(multiTouch).First(b=>Equals(b.Header,"手指数"));count.SelectedItem=5;multiTouch.UpdateLayout();await System.Threading.Tasks.Task.Delay(100);
            if(binding.Fingers!=5)throw new InvalidOperationException("五指手势选择失败。");
            count=Descendants<ComboBox>(multiTouch).First(b=>Equals(b.Header,"手指数"));count.SelectedItem=1;multiTouch.UpdateLayout();await System.Threading.Tasks.Task.Delay(100);
            var type=Descendants<ComboBox>(multiTouch).First(b=>Equals(b.Header,"手势"));
            if(type.Items.Count!=2)throw new InvalidOperationException("单指显示了不支持的点击或滑动选项。");
            binding.Fingers=2;binding.Points=new(){new(0,0),new(0,100),new(100,100)};store.Save();BuildMultiTouch();multiTouch.UpdateLayout();await System.Threading.Tasks.Task.Delay(100);
            var editor=Descendants<GestureDrawingEditor>(multiTouch).Single();editor.StartBringIntoView();await System.Threading.Tasks.Task.Delay(250);
            if(Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--panel-touch-smoke"||a=="--touch-smoke")){
                binding.Points.Clear();var canvas=Descendants<Canvas>(editor).Single();var start=canvas.TransformToVisual((FrameworkElement)Content).TransformPoint(new(32,32));double dpi=canvas.XamlRoot.RasterizationScale;var screen=new Win32.POINT((int)(start.X*dpi),(int)(start.Y*dpi));ClientToScreen(Ui.Handle(this),ref screen);
                await TouchSmoke.DrawShape(screen,2,dpi,Array.Exists(Environment.GetCommandLineArgs(),a=>a=="--v087-smoke"));
                var save=editor.Children.OfType<Button>().Single(b=>Equals(b.Content,"保存形状"));var savePeer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(save);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)savePeer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();await System.Threading.Tasks.Task.Delay(100);
                if(binding.Paths.Count!=2||!binding.Paths.Any(p=>p.Count>2)){capture();throw new InvalidOperationException("双指触摸绘制未能保存模板。"+editor.InspectRecording?.Invoke());}
            }
            capture();
        }finally{store.Value.MultiTouch.Bindings.Remove(binding);store.Save();BuildMultiTouch();}
    }
    private static Grid RemovableHeader(string label,Action remove,out TextBlock title)
    {
        var header=new Grid{ColumnSpacing=8};header.ColumnDefinitions.Add(new());header.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
        title=Ui.Text(label,16);title.VerticalAlignment=VerticalAlignment.Center;header.Children.Add(title);
        var button=Ui.Button("删除",remove);button.FontSize=12;button.Padding=new Thickness(10,6,10,6);button.MinHeight=32;
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(button,Localization.T("删除")+" "+label);
        Grid.SetColumn(button,1);header.Children.Add(button);return header;
    }
    private readonly System.Runtime.CompilerServices.ConditionalWeakTable<MultiTouchSettings,Dictionary<MultiTouchBinding,bool>> gestureExpansion=new();
    private int gestureEditorGeneration;
    private bool gestureRebuildQueued;
    private void QueueGestureRebuild()
    {
        if(gestureRebuildQueued)return;
        gestureRebuildQueued=true;
        if(!DispatcherQueue.TryEnqueue(()=>{gestureRebuildQueued=false;if(!closed)BuildMultiTouch();}))gestureRebuildQueued=false;
    }
    private void BuildMultiTouch()
    {
        int generation=++gestureEditorGeneration;
        multiTouch.Children.Clear();var options=EditedGestures;var expansion=gestureExpansion.GetOrCreateValue(options);gestureProfileHost.Content=ProfilePicker(false);
        multiTouch.Children.Add(SettingToggle("启用全局手势",()=>store.Value.MultiTouch.Enabled,v=>store.Value.MultiTouch.Enabled=v));
        bool forcedCompatibility=backend.RuntimeAvailable&&!backend.InputAccess;
        var globalCompatibility=new ToggleSwitch{Header=Localization.T("兼容模式"),IsEnabled=!forcedCompatibility,
            IsOn=store.Value.MultiTouch.GlobalCompatibilityMode||forcedCompatibility};
        BindSwitch(globalCompatibility,()=>store.Value.MultiTouch.GlobalCompatibilityMode||forcedCompatibility,
            value=>store.Value.MultiTouch.GlobalCompatibilityMode=value);
        multiTouch.Children.Add(Ui.Card(globalCompatibility));
        multiTouch.Children.Add(Ui.Description("不支持 UIAccess 时自动使用。兼容模式只识别手势，前台应用仍会收到触摸；边缘手势也会使用兼容触发。",12));
        AddSlider("匹配严格度（30 宽松 — 90 严格）",options.MatchStrictness,90,1,"",v=>options.MatchStrictness=v,30,multiTouch);
        AddSlider("最大手指间距（任意两指起点）",options.MaxSpacing,3000,1,"DIP",v=>options.MaxSpacing=v,40,multiTouch);
        multiTouch.Children.Add(SettingToggle("长按松手执行",()=>options.HoldOnRelease,v=>options.HoldOnRelease=v));
        AddSlider("长按时间",options.HoldSeconds,3,.01,"秒",v=>options.HoldSeconds=v,.1,multiTouch);
        multiTouch.Children.Add(Ui.Description(Localization.T("各指需在 220 毫秒内落下；同一屏幕、最后一指松开后触发。支持双击、三击，连击间隔 {0} 毫秒；滑动支持上、下、左、右。",TouchAssistant.Core.TapSequence.WindowMilliseconds),12));


        multiTouch.Children.Add(Ui.Description("单指仅支持长按和自定义形状。按所选手指数同时落下，每指分别显示和识别轨迹，支持一指点击、另一指滑动；鼠标仍可描绘共同中心轨迹。允许少量形状偏差。形状保留方向，松开最后一指后触发。",12));
        string Label(string kind)=>kind switch{"Tap"=>"点击","DoubleTap"=>"双击","TripleTap"=>"三击","Hold"=>"长按","Up"=>"上滑","Down"=>"下滑","Left"=>"左滑","Right"=>"右滑",_=>"自定义形状"};
        foreach(var binding in options.Bindings.OrderBy(b=>b.Fingers)){
            string BindingTitle()=>Localization.T("{0} 指 · {1}",binding.Fingers,string.IsNullOrWhiteSpace(binding.Name)||binding.Name=="自定义形状"?Localization.T(Label(binding.Gesture)):binding.Name);
            var heading=RemovableHeader(BindingTitle(),()=>{options.Bindings.Remove(binding);expansion.Remove(binding);store.Save();BuildMultiTouch();},out var title);
            FrameworkElement BuildGroup(){
            var content=new StackPanel{Spacing=8};
                var panel=new StackPanel{Spacing=8};var nameBox=new TextBox{Header=Localization.T("手势名称"),PlaceholderText=Localization.T("{0} 指 · {1}",binding.Fingers,Localization.T(Label(binding.Gesture))),Text=binding.Name=="自定义形状"?"":binding.Name,MaxLength=40};nameBox.TextChanged+=(_,_)=>{binding.Name=nameBox.Text;title.Text=BindingTitle();ScheduleSave();};panel.Children.Add(nameBox);var count=new ComboBox{HorizontalAlignment=HorizontalAlignment.Stretch,Header = TouchAssistant.Services.Localization.T("手指数"),ItemsSource=Enumerable.Range(1,GestureSettingsDefaults.MaxTouchContacts).ToArray(),SelectedItem=binding.Fingers};
                var kinds=MultiTouchSettings.Gestures.Where(k=>MultiTouchSettings.Allowed(binding.Fingers,k)).ToArray();
                var gesture=new ComboBox{HorizontalAlignment=HorizontalAlignment.Stretch,Header = TouchAssistant.Services.Localization.T("手势"),ItemsSource=kinds.Select(k=>Localization.T(Label(k))).ToArray(),SelectedIndex=Array.IndexOf(kinds,binding.Gesture)};
                void Update(int fingers,string kind){
                    // Selection notifications can arrive while controls load or
                    // unload. Only a real edit from the current page may save.
                    if(generation!=gestureEditorGeneration||!options.Bindings.Contains(binding)||(binding.Fingers==fingers&&binding.Gesture==kind))return;
                    ++gestureEditorGeneration;
                    if(kind!="Custom"&&options.Bindings.Any(b=>b!=binding&&b.Fingers==fingers&&b.Gesture==kind)){backend.Report("该手势已有绑定，请修改已有项。");QueueGestureRebuild();return;}
                    binding.Fingers=fingers;binding.Gesture=kind;expansion[binding]=true;store.Save();
                    // Rebuild after SelectionChanged unwinds, so the old tree
                    // cannot resume adding editors after the new tree is built.
                    QueueGestureRebuild();
                }
                count.SelectionChanged+=(_,_)=>{if(count.SelectedItem is int n)Update(n,MultiTouchSettings.Allowed(n,binding.Gesture)?binding.Gesture:"Hold");};
                gesture.SelectionChanged+=(_,_)=>{if(gesture.SelectedIndex>=0)Update(binding.Fingers,kinds[gesture.SelectedIndex]);};panel.Children.Add(count);panel.Children.Add(gesture);
                if(binding.Gesture=="Custom")panel.Children.Add(new GestureDrawingEditor(binding,store));
                panel.Children.Add(ActionEditor(0,"绑定功能",custom:binding.Action,appearance:false));
                content.Children.Add(Ui.Card(panel));
            return content;}
            var groupEditor=new Expander{Header=heading,Content=expansion.GetValueOrDefault(binding,true)?BuildGroup():null,IsExpanded=expansion.GetValueOrDefault(binding,true),HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch};groupEditor.Expanding+=(_,_)=>{expansion[binding]=true;groupEditor.Content??=BuildGroup();};groupEditor.Collapsed+=(_,_)=>{expansion[binding]=false;groupEditor.Content=null;};multiTouch.Children.Add(groupEditor);
        }
        multiTouch.Children.Add(Ui.Button("添加手势绑定",()=>{for(int fingers=1;fingers<=GestureSettingsDefaults.MaxTouchContacts;fingers++)foreach(var kind in MultiTouchSettings.Gestures.Where(k=>k!="Custom"&&MultiTouchSettings.Allowed(fingers,k)))if(!options.Bindings.Any(b=>b.Fingers==fingers&&b.Gesture==kind)){options.Bindings.Add(new(){Fingers=fingers,Gesture=kind});store.Save();BuildMultiTouch();return;}options.Bindings.Add(new(){Fingers=1,Gesture="Custom"});store.Save();BuildMultiTouch();}));
    }
    internal void CheckV0822Settings(){ShowPageForCapture(8);foreach(var editor in gamepadPage.Children.OfType<Expander>().Where(e=>e.Header is FrameworkElement h&&h.Tag is string name&&store.Value.Gamepad.Controls.Any(c=>c.Name==name))){editor.IsExpanded=true;var body=(StackPanel)editor.Content!;var style=body.Children.OfType<Expander>().Single(e=>Equals(e.Header,"样式设置"));int index=body.Children.IndexOf(style);if(index<1||!body.Children.Take(index).Any(e=>e is Border or ResponsivePair))throw new InvalidOperationException("功能设置不在样式之前");style.IsExpanded=true;}ShowPageForCapture(5);if(CurrentPage is not ScrollViewer wrapper||wrapper.Content is not SettingsTabs tabs||tabs.Items.Count!=2)throw new InvalidOperationException("键盘和TT触摸板未分离");tabs.SelectedIndex=1;}
    internal async System.Threading.Tasks.Task CheckV0821Settings()
    {
        void Press(Button b){var peer=new Microsoft.UI.Xaml.Automation.Peers.ButtonAutomationPeer(b);((Microsoft.UI.Xaml.Automation.Provider.IInvokeProvider)peer.GetPattern(Microsoft.UI.Xaml.Automation.Peers.PatternInterface.Invoke)).Invoke();}
        ShowPageForCapture(8);var options=store.Value.Gamepad;var original=options.Controls.Last();SelectGamepadControl(original);await System.Threading.Tasks.Task.Delay(80);
        var editor=gamepadPage.Children.OfType<Expander>().Single(e=>e.Header is FrameworkElement h&&Equals(h.Tag,original.Name));if(!editor.IsExpanded||editor.Content is not StackPanel detail)throw new InvalidOperationException("编辑控件没有定位到设置");
        var headerBar=(Grid)editor.Header;var actions=(StackPanel)headerBar.Children[1];Press(actions.Children.OfType<Button>().Single(b=>Equals(b.Content,"复制")));await System.Threading.Tasks.Task.Delay(80);var copy=options.Controls.Last();if(copy==original||ReferenceEquals(copy.Action,original.Action)||copy.Name!=original.Name+" 副本")throw new InvalidOperationException("复制控件没有独立绑定");
        Press(gamepadPage.Children.OfType<Button>().Single(b=>Equals(b.Content,"添加按钮")));await System.Threading.Tasks.Task.Delay(100);if(selectedGamepadControl!=options.Controls.Last()||!gamepadPage.Children.OfType<Expander>().Any(e=>e.IsExpanded&&e.Header is FrameworkElement h&&Equals(h.Tag,selectedGamepadControl.Name)))throw new InvalidOperationException("新增按钮没有保持展开定位");
        ShowPageForCapture(1,1);AppWindow.Resize(new((int)(1250*Win32.GetDpiForWindow(Ui.Handle(this))/96d),900));await System.Threading.Tasks.Task.Delay(180);var pair=gestures.Children.OfType<ResponsivePair>().Single();if(Grid.GetColumn((FrameworkElement)pair.Children[1])!=1)throw new InvalidOperationException("宽屏没有左右排列，内容宽度="+pair.ActualWidth);
        AppWindow.Resize(new(720,800));await System.Threading.Tasks.Task.Delay(180);if(Grid.GetRow((FrameworkElement)pair.Children[1])!=1)throw new InvalidOperationException("窄屏没有上下排列");
        ShowPageForCapture(2,1);var profile=store.Value.ArkProfiles[0];int before=profile.Buttons.Count;var view=(ScrollViewer)bubbleTabs.SelectedItem!.Content!;Press(((StackPanel)view.Content).Children.OfType<Button>().Single(b=>Equals(b.Content,"＋ 添加随行气泡")));await System.Threading.Tasks.Task.Delay(200);if(profile.Buttons.Count!=before+1)throw new InvalidOperationException("新增气泡失败");
    }
    internal void ScrollGamepadDirection()=>gamepadPage.Children.OfType<Expander>().First().StartBringIntoView();
    internal void ScrollWheelBinding()=>gestures.Children.OfType<ResponsivePair>().Single().Selector.StartBringIntoView();
    internal void CheckV0820Settings(){
        ShowPageForCapture(1,1);var wheel=(WheelDirectionSelector)gestures.Children.OfType<ResponsivePair>().Single().Selector;for(int i=0;i<8;i++)wheel.Select(i);wheel.Select(0);
        ShowPageForCapture(8);var actions=gamepadPage.Children.OfType<StackPanel>().First().Children.OfType<Button>().Select(b=>b.Content?.ToString()).ToArray();if(actions[0]!="编辑布局"||actions[1]!="保存布局"||actions[^1]!="新建布局")throw new InvalidOperationException("布局按钮顺序错误");
        var items=gamepadPage.Children.ToArray();foreach(var text in new[]{"添加摇杆","添加按钮","添加防误触区域"}){int index=Array.FindIndex(items,x=>x is Button b&&Equals(b.Content,text));if(index<1||items[index-1] is not Expander)throw new InvalidOperationException(text+"没有位于已有控件下方");}
    }
    internal void CheckV0819Settings(){
        ShowPageForCapture(8);var nav=navigation.MenuItems.OfType<NavigationViewItem>().Select(n=>(int)n.Tag).ToArray();if(Array.IndexOf(nav,8)+1!=Array.IndexOf(nav,5))throw new InvalidOperationException("菜单顺序错误");
        var expanders=gamepadPage.Children.OfType<Expander>().ToArray();foreach(var e in expanders)e.IsExpanded=true;
        if(expanders.Any(e=>e.Content==null))throw new InvalidOperationException("绑定编辑器未展开");
    }
    internal void CheckV0818Settings()
    {
        ShowPageForCapture(5);if((CurrentPage as ScrollViewer)?.Content is not SettingsTabs input||input.Items.Count!=1||!Equals(input.Items[0].Header,"触摸键盘 · 实验性"))throw new InvalidOperationException("键盘页面仍包含触摸板或缺少实验性标记。");
        ShowPageForCapture(3);if(!dialStyle.Children.OfType<Grid>().Any()&&dialStyle.Children.Count<10)throw new InvalidOperationException("旋钮设置不完整。");
        ShowPageForCapture(4);ShowPageForCapture(1,1);ShowPageForCapture(8);if(gamepadPage.Children.OfType<Expander>().Count()!=store.Value.Gamepad.Controls.Count)throw new InvalidOperationException("摇杆和按钮编辑器数量错误。");
    }
    internal async System.Threading.Tasks.Task CheckIndicatorSettingsAsync()
    {
        static System.Collections.Generic.IEnumerable<T> Descendants<T>(DependencyObject root) where T:DependencyObject
        {
            for(int i=0;i<VisualTreeHelper.GetChildrenCount(root);i++){
                var child=VisualTreeHelper.GetChild(root,i);if(child is T match)yield return match;
                foreach(var nested in Descendants<T>(child))yield return nested;
            }
        }
        ShowPageForCapture(4);
        ((FrameworkElement)Content).UpdateLayout();
        var tabs=Descendants<SettingsTabs>((DependencyObject)Content).Single(t=>t.Items.Any(i=>Equals(i.Header,"屏幕边缘手势")));
        tabs.SelectedIndex=1;await System.Threading.Tasks.Task.Delay(100);
        foreach(string name in new[]{"向左滑动","向右滑动","单击","双击","向下滑动"})
            if(!Descendants<TextBlock>(edges).Any(t=>t.Text==name))throw new InvalidOperationException("缺少指示器绑定："+name);
        Descendants<TextBlock>(edges).Single(t=>t.Text=="全面屏指示器").StartBringIntoView(new BringIntoViewOptions{AnimationDesired=false});
        await System.Threading.Tasks.Task.Delay(150);
    }
    // The compatibility surface is hidden on UIAccess-capable hosts unless
    // explicitly enabled. Build its controls only when the existing policy
    // requires it to be shown; preserve realized controls for later toggles.
    private void SetCompatibilityOptionsVisible(StackPanel compatibilityOptions,bool visible)
    {
        if(visible&&compatibilityOptions.Children.Count==0)BuildCompatibilityOptions(compatibilityOptions);
        compatibilityOptions.Visibility=visible?Visibility.Visible:Visibility.Collapsed;
        if(ReferenceEquals(compatibilityOptions,compatibilityOptionsPanel)&&wideRangeOptionsPanel!=null)wideRangeOptionsPanel.Visibility=visible?Visibility.Collapsed:Visibility.Visible;
    }
    private void BuildCompatibilityOptions(StackPanel compatibilityOptions)
    {
        var dimensionsAndOpacity=new StackPanel{Spacing=8};
        compatibilityOptions.Children.Add(new Expander{
            Header=Localization.T("触摸条透明度与宽高"),Content=dimensionsAndOpacity,IsExpanded=false,
            HorizontalAlignment=HorizontalAlignment.Stretch,HorizontalContentAlignment=HorizontalAlignment.Stretch
        });
        dimensionsAndOpacity.Children.Add(Ui.Text("触发区不透明度",18));
        var opacitySync=new List<Action<double>>();
        AddSlider("整体调整",store.Value.CompatibilityOpacity*100,100,1,"%",v=>{store.Value.SetAllRegionOpacity(v/100);foreach(var sync in opacitySync)sync(v);},0,dimensionsAndOpacity);
        string[] regionLabels={"左侧触发区","右上触发区","底部触发区","右侧触发区","左上触发区"};
        foreach(int index in new[]{4,1,0,3,2}) AddSlider(regionLabels[index],store.Value.RegionOpacity(index)*100,100,1,"%",v=>store.Value.SetRegionOpacity(index,v/100),0,dimensionsAndOpacity,opacitySync);
        compatibilityOptions.Children.Add(Ui.Text("顶部触发区宽度",18));
        AddSlider("左上触发区宽度",store.Value.CompatibilityLeftWidth,50,1,"%",v=>store.Value.CompatibilityLeftWidth=v,5,dimensionsAndOpacity);
        AddSlider("右上触发区宽度",store.Value.CompatibilityRightWidth,50,1,"%",v=>store.Value.CompatibilityRightWidth=v,5,dimensionsAndOpacity);
        AddSlider("顶部触发区高度",store.Value.CompatibilityTopHeight,GestureSettingsDefaults.CompatibilityHeightMaxDip,1,"DIP",v=>store.Value.CompatibilityTopHeight=v,GestureSettingsDefaults.CompatibilityHeightMinDip,dimensionsAndOpacity);
            AddSlider("底部触发区高度",store.Value.CompatibilityBottomHeight,GestureSettingsDefaults.CompatibilityHeightMaxDip,1,"DIP",v=>store.Value.CompatibilityBottomHeight=v,GestureSettingsDefaults.CompatibilityHeightMinDip,dimensionsAndOpacity);
        dimensionsAndOpacity.Children.Add(Ui.Description("从屏幕上边缘向下增加高度，左右顶部触发区同时生效。",12));
    }
#if DEBUG
    internal object CheckCompatibilityAllocation(){
        // Detached UI-only probe. It neither changes the input access decision
        // nor enables/disables compatibility or writes production settings.
        var panel=new StackPanel{Spacing=8,Visibility=Visibility.Collapsed};
        var nativeBefore=NativeMemoryProbe.ReadDefaultHeap();
        long before=GC.GetAllocatedBytesForCurrentThread();
        SetCompatibilityOptionsVisible(panel,false);
        long hidden=GC.GetAllocatedBytesForCurrentThread()-before;var nativeHidden=NativeMemoryProbe.ReadDefaultHeap();
        if(panel.Children.Count!=0||panel.Visibility!=Visibility.Collapsed)throw new InvalidOperationException("Hidden compatibility controls realized");
        before=GC.GetAllocatedBytesForCurrentThread();
        SetCompatibilityOptionsVisible(panel,true);
        long visible=GC.GetAllocatedBytesForCurrentThread()-before;var nativeVisible=NativeMemoryProbe.ReadDefaultHeap();
        if(panel.Children.SingleOrDefault() is not Expander group||group.IsExpanded||group.Content is not StackPanel groupContent||panel.Visibility!=Visibility.Visible)
            throw new InvalidOperationException("Compatibility appearance group not collapsed by default");
        var controls=groupContent.Children.ToArray();
        if(controls.Length!=12)throw new InvalidOperationException("Compatibility controls missing");
        var sliders=groupContent.Children.OfType<Border>().Select(b=>b.Child).OfType<StackPanel>().SelectMany(p=>p.Children.OfType<Grid>()).SelectMany(g=>g.Children.OfType<Slider>()).ToArray();
        var numbers=groupContent.Children.OfType<Border>().Select(b=>b.Child).OfType<StackPanel>().SelectMany(p=>p.Children.OfType<Grid>()).SelectMany(g=>g.Children.OfType<NumberBox>()).ToArray();
        if(sliders.Length!=9||numbers.Length!=9)throw new InvalidOperationException("Compatibility slider/number controls missing");
        var expected=new[]{store.Value.CompatibilityOpacity*100,store.Value.RegionOpacity(4)*100,store.Value.RegionOpacity(1)*100,store.Value.RegionOpacity(0)*100,store.Value.RegionOpacity(3)*100,store.Value.RegionOpacity(2)*100,store.Value.CompatibilityLeftWidth,store.Value.CompatibilityRightWidth,store.Value.CompatibilityTopHeight,store.Value.CompatibilityBottomHeight};
        for(int i=0;i<sliders.Length;i++)if(Math.Abs(sliders[i].Value-expected[i])>.01||Math.Abs(numbers[i].Value-expected[i])>.01)throw new InvalidOperationException("Compatibility values changed "+i);
        SetCompatibilityOptionsVisible(panel,false);SetCompatibilityOptionsVisible(panel,true);
        if(!ReferenceEquals(panel.Children.SingleOrDefault(),group)||!controls.SequenceEqual(groupContent.Children))throw new InvalidOperationException("Compatibility surface rebuilt on toggle");
        panel.Children.Clear();
        return new{HiddenAllocatedBytes=hidden,VisibleAllocatedBytes=visible,NativeHiddenBytes=(long)nativeHidden.Allocated-(long)nativeBefore.Allocated,NativeVisibleBytes=(long)nativeVisible.Allocated-(long)nativeHidden.Allocated,NativeHiddenCommit=(long)nativeHidden.Committed-(long)nativeBefore.Committed,NativeVisibleCommit=(long)nativeVisible.Committed-(long)nativeHidden.Committed,Controls=controls.Length,Sliders=sliders.Length,NumberBoxes=numbers.Length,PolicyUnchanged=true};
    }
#endif
    private void BuildEdges()
    {
        edges.Children.Clear();
        var compatibilityOptions=new StackPanel{Spacing=8,Visibility=Visibility.Collapsed};
        var compatSwitch=new ToggleSwitch{Header=Localization.T("兼容模式"),IsOn=ShowEffectiveEdgeCompatibility,IsEnabled=!ForceEdgeCompatibility};
        BindSwitch(compatSwitch,()=>ShowEffectiveEdgeCompatibility,v=>{if(!ForceEdgeCompatibility)store.Value.MultiTouch.TransparentEdgeMode=v;});
        edgeCompatibilitySwitch=compatSwitch;
        edges.Children.Add(Ui.Card(compatSwitch));
        compatibilityOptionsPanel=compatibilityOptions;
        edges.Children.Add(compatibilityOptions);
        SetCompatibilityOptionsVisible(compatibilityOptions,ShowEffectiveEdgeCompatibility);
        edges.Children.Add(Ui.Description("不支持UIACCESS时自动使用兼容模式，使用透明触发条触发。",12));
        edges.Children.Add(SettingToggle("启用顶部屏幕边缘手势",()=>store.Value.IsEdgeGroupEnabled(1,4),v=>store.Value.SetEdgeGroupEnabled(v,1,4)));
        edges.Children.Add(Ui.Description("屏幕顶部边缘手势如影响标题栏拖动，可尝试先横向拖动。",12));
        edges.Children.Add(SettingToggle("启用底部屏幕边缘手势",()=>store.Value.IsEdgeGroupEnabled(2),v=>{store.Value.SetEdgeGroupEnabled(v,2);}));
        edges.Children.Add(SettingToggle("显示全面屏指示器",()=>store.Value.ShowBottomIndicator,v=>{store.Value.ShowBottomIndicator=v;store.Save();}));
        wideRangeOptionsPanel=new StackPanel{Spacing=6,Visibility=ShowEffectiveEdgeCompatibility?Visibility.Collapsed:Visibility.Visible};
        wideRangeOptionsPanel.Children.Add(SettingToggle("扩大触发范围",()=>store.Value.MultiTouch.EdgeCompatibilityMode,v=>store.Value.MultiTouch.EdgeCompatibilityMode=v));
        wideRangeOptionsPanel.Children.Add(Ui.Description("仅扩大顶部触发范围，底部范围保持不变。",12));
        edges.Children.Add(wideRangeOptionsPanel);
#if DEBUG
        if(edgeFactoryProbe)return;
#endif
        foreach(var create in EdgeTailFactories())edges.Children.Add(create());
    }
    private IEnumerable<Func<UIElement>> EdgeTailFactories()
    {
        string[] labels={"左侧向内滑动","右上向内滑动","底部向上滑动","右侧向内滑动","左上向内滑动"};
        foreach(int i in new[]{4,1,2,0,3}){if(i==0){yield return ()=>Ui.Description("启用左侧、右侧屏幕边缘手势需要关闭对应的系统自带屏幕边缘触控手势",12);yield return ()=>Ui.Button("打开触控设置",()=>SystemControl.Launch("ms-settings:devices-touch"));}yield return ()=>ActionEditor(i,labels[i],true,custom:null);}
        yield return ()=>Ui.Description("底部绑定全面屏任务列表：轻扫显示指示器，短距离上拖显示任务栏，快速上滑或较长距离上拖打开全屏任务列表，滑动到超过屏幕一半打开开始菜单。",12);
        yield return ()=>Ui.Text("全面屏指示器",20);
        foreach(var (key,label) in new[]{("Up","向上滑动"),("Left","向左滑动"),("Right","向右滑动"),("Tap","单击"),("DoubleTap","双击"),("Down","向下滑动")})
            yield return ()=>ActionEditor(0,label,custom:store.Value.IndicatorActions[key],appearance:false);
    }
    private Border ActionEditor(int index, string label, bool edge = false, GestureAction? custom = null, bool appearance = true, FrameworkElement? accessory = null, bool styleOnly = false, bool bareStyle = false, bool showEnabledToggle = true)
    {
        var source = edge ? store.Value.EdgeGestures : EditedBallGestures;
        var action = custom ?? source[index]; var stack = new StackPanel { Spacing = 12 };
        var heading = new Grid { ColumnSpacing = 12 };
        heading.ColumnDefinitions.Add(new ColumnDefinition()); heading.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var title = Ui.Text(label, 18); title.VerticalAlignment = VerticalAlignment.Center; heading.Children.Add(title);
        var restore = Ui.Button("恢复默认", () =>
        {
            if (edge) store.Value.EdgeGestures[index] = Settings.EdgeDefaults()[index]; else EditedBallGestures[index] = Settings.Defaults()[index]; store.Save();
            if (edge) BuildEdges(); else if (index < 8) BuildGestures(); else BuildFloating();
        });
        heading.ColumnDefinitions.Add(new ColumnDefinition { Width=GridLength.Auto });
        if(showEnabledToggle){var enabled=new ToggleSwitch{IsOn=action.Enabled,OnContent="",OffContent="",MinWidth=44,VerticalAlignment=VerticalAlignment.Center};Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(enabled,Localization.T("{0} 开关",Localization.T(label)));enabled.Toggled+=(_,_)=>{action.Enabled=enabled.IsOn;store.Save();};Grid.SetColumn(enabled,2);heading.Children.Add(enabled);}
        Grid.SetColumn(restore, 1); if(custom==null) heading.Children.Add(restore); if(accessory!=null){Grid.SetColumn(accessory,1);heading.Children.Add(accessory);} stack.Children.Add(heading);
        var style = new StackPanel { Spacing = 12 };
        Action resetStyle=()=>{action.Label="";action.Icon="";action.IconPath="";};
        void BuildStyle()
        {
            if(style.Children.Count>0)return;
        if (appearance && ((!edge && index < 8) || custom != null))
        {
            if(custom==null&&!edge&&index<8){var destination=new ComboBox{Header = TouchAssistant.Services.Localization.T("自定义图标与文字显示位置"),ItemsSource=new[]{"不显示","菜单扇区","屏幕中间提示区","两者都显示"}.Select(TouchAssistant.Services.Localization.T).ToArray(),SelectedIndex=Math.Clamp(action.AppearanceDestination,0,3),HorizontalAlignment=HorizontalAlignment.Stretch};destination.SelectionChanged+=(_,_)=>{action.AppearanceDestination=destination.SelectedIndex;store.Save();};style.Children.Add(destination);}
            var icons = new (string Name, string Glyph)[] { ("无图标", ""), ("任务视图", "\uE7F4"), ("切换应用", "\uE8B0"), ("桌面", "\uE770"), ("控制中心", "\uE713"), ("键盘", "\uE765"), ("复制", "\uE8C8"), ("粘贴", "\uE77F"), ("撤销", "\uE7A7"), ("搜索", "\uE721"), ("主页", "\uE80F"), ("音量", "\uE767"), ("静音", "\uE74F"), ("播放", "\uE768"), ("上一首", "\uE892"), ("下一首", "\uE893"), ("截图", "\uE8C6"), ("相机", "\uE722"), ("锁定", "\uE72E"), ("文件夹", "\uE8B7"), ("星标", "\uE734"), ("上", "\uE74A"), ("下", "\uE74B"), ("左", "\uE72B"), ("右", "\uE72A") };
            var picker = new ComboBox { Header = TouchAssistant.Services.Localization.T("图标"), HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 44 };
            foreach (var icon in icons) { var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 }; row.Children.Add(Ui.Icon(icon.Glyph)); row.Children.Add(Ui.Text(icon.Name)); picker.Items.Add(row); }
            picker.SelectedIndex = Math.Max(0, Array.FindIndex(icons, x => x.Glyph == action.Icon));
            picker.SelectionChanged += (_, _) => { if (picker.SelectedIndex >= 0) { action.Icon = icons[picker.SelectedIndex].Glyph; action.IconPath = ""; action.IconFont = SystemIconFont.Default; store.Save(); } }; style.Children.Add(picker);
            style.Children.Add(Ui.Button("上传图标 / 选择系统图标字体…", async () => { await SectorIconPicker.ShowAsync(this, stack.XamlRoot, action, store); }));
            var caption = new TextBox { Header = TouchAssistant.Services.Localization.T("显示文字"), PlaceholderText = TouchAssistant.Services.Localization.T("留空使用绑定的功能名 / 快捷键"), Text = action.Label, MaxLength = 20 };
            resetStyle=()=>{action.Label="";action.Icon="";action.IconPath="";caption.Text="";picker.SelectedIndex=0;};
            caption.TextChanged += (_, _) => { action.Label = caption.Text; ScheduleSave(); }; style.Children.Add(caption);
            style.Children.Add(ColorEditor("文字颜色",action.TextColor,c=>{action.TextColor=c;store.Save();}));
            AddSlider("文字不透明度",action.TextOpacity*100,100,1,"%",x=>action.TextOpacity=x/100,target:style);
        }
        }
        if(bareStyle){BuildStyle();return Ui.Card(style);}
        var kind = new ComboBox { ItemsSource = new[] { "不绑定", "内置功能", "启动应用", "自定义按键" }.Select(TouchAssistant.Services.Localization.T).ToArray(), SelectedIndex = (int)action.Kind, HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 44 };
        var detail = new StackPanel { Spacing = 12 }; if(!styleOnly){stack.Children.Add(kind); stack.Children.Add(detail);}
        void Rebuild()
        {
            detail.Children.Clear();
            if (action.Kind == ActionKind.BuiltIn)
            {
                var command = new ComboBox { ItemsSource = BuiltIns.Select(x => Localization.T(x.Name)).ToArray(), SelectedIndex = Array.FindIndex(BuiltIns, x => x.Id == action.Command), HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 44 };
                command.SelectionChanged += (_, _) => { if (command.SelectedIndex >= 0) { action.Command = BuiltIns[command.SelectedIndex].Id; resetStyle(); store.Save(); } }; detail.Children.Add(command);
            }
            else if (action.Kind == ActionKind.Launch)
            {
                var path = new TextBox { Text = action.Command, PlaceholderText = TouchAssistant.Services.Localization.T("EXE 路径 / UWP AUMID / URI"), MinHeight = 44 };
                path.TextChanged += (_, _) => { action.Command = path.Text; resetStyle(); ScheduleSave(); };
                var browse = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                browse.Children.Add(Ui.Button("选择应用…", async () => { var entry = await Ui.PickLauncherAsync(stack.XamlRoot, this); if (entry != null&&!closed&&!Ui.HostExitStarted) path.Text = entry.Target; }));
                browse.Children.Add(Ui.Button("浏览 EXE…", async () => { var file = await TouchFilePicker.Pick(this,"选择应用程序",".exe"); if (file != null&&!closed&&!Ui.HostExitStarted) path.Text = file; }));
                detail.Children.Add(browse); detail.Children.Add(path);
            }
            else if (action.Kind == ActionKind.Keys)
            {
                var specialKeys=KeyCatalog.Special.Where(x=>x.Code is not (0x11 or 0x10 or 0x12)&&!FullKeyboardCodes.Contains(x.Code)).ToArray();
                var entry = new TextBox { Text = KeyCatalog.Format(action.Keys), IsReadOnly = true, PlaceholderText = TouchAssistant.Services.Localization.T("点击这里，然后持续按下所需按键"), MinHeight = 48, TextWrapping = TextWrapping.Wrap };
                void Add(int key) { key = KeyCatalog.Normalize(key); if (!action.Keys.Contains(key)) action.Keys.Add(key); entry.Text = KeyCatalog.Format(action.Keys); resetStyle(); store.Save(); }
                entry.PreviewKeyDown += (_, e) => { Add((int)e.Key); e.Handled = true; };
                entry.KeyUp += (_, e) => e.Handled = true;
                entry.LostFocus += (_, _) => store.Save();
                detail.Children.Add(entry);
                detail.Children.Add(Ui.Button("清空", () => { action.Keys.Clear(); entry.Text = ""; store.Save(); }));
                var extras=new WrapPanel{HorizontalSpacing=4,VerticalSpacing=4,HorizontalAlignment=HorizontalAlignment.Left};
                foreach(var special in specialKeys){var b=new Button{Content=new TextBlock{Text=Localization.T(special.Name),FontSize=10,TextTrimming=TextTrimming.CharacterEllipsis},Width=74,Height=32,MinHeight=32,Padding=new Thickness(4,0,4,0),CornerRadius=new CornerRadius(6)};b.Click+=(_,_)=>Add(special.Code);extras.Children.Add(b);}
                var extrasTitle=Ui.Text("额外功能键",12);extrasTitle.HorizontalAlignment=HorizontalAlignment.Left;detail.Children.Add(extrasTitle);detail.Children.Add(extras);
                detail.Children.Add(SimulatedKeyboard(Add));
                detail.Children.Add(Ui.Description("所有按键作为一组组合键按下，再逆序释放。Win 等系统保留键可能仍触发 Windows 行为，可通过上方功能键添加。亮度键通过显示器接口执行。", 12));
            }
        }
        kind.SelectionChanged += (_, _) => { resetStyle(); action.Kind = (ActionKind)kind.SelectedIndex; action.Command = action.Kind == ActionKind.BuiltIn ? "ControlCenter" : ""; store.Save(); Rebuild(); };
        if(appearance && ((!edge && index < 8) || custom != null)){var expander=new Expander { Header = TouchAssistant.Services.Localization.T("样式设置"), Content = style, HorizontalContentAlignment=HorizontalAlignment.Stretch, HorizontalAlignment = HorizontalAlignment.Stretch };expander.Expanding+=(_,_)=>BuildStyle();stack.Children.Add(expander);}
        Rebuild(); return Ui.Card(stack);
    }
    internal static FrameworkElement SimulatedKeyboard(Action<int> add)
    {
        var root=new StackPanel{Spacing=4};
        Button MakeKey(string label,double width=55)
        {
            return new Button{Content=new TextBlock{Text=label,FontSize=12,TextAlignment=TextAlignment.Center},Width=width,Height=42,MinHeight=42,Padding=new Thickness(2,0,2,0),CornerRadius=new CornerRadius(7)};
        }
        Button Key(string label,int code,double width=55){var button=MakeKey(label,width);button.Click+=(_,_)=>add(code);return button;}
        Button ShiftKey(string label,int code,double width=55){var button=MakeKey(label,width);button.Click+=(_,_)=>{add(0x10);add(code);};return button;}
        FrameworkElement Row(params (string Label,int Code,double Width)[] keys)
        {
            var row=new StackPanel{Orientation=Orientation.Horizontal,Spacing=3};
            foreach(var key in keys)row.Children.Add(Key(key.Label,key.Code,key.Width));
            return row;
        }
        FrameworkElement Blank(double width=55)=>new Border{Width=width,Height=42,Opacity=0};
        var shiftedRow=new StackPanel{Orientation=Orientation.Horizontal,Spacing=3};
        foreach(var symbol in new[]{("~",0xC0),("!",0x31),("@",0x32),("#",0x33),("$",0x34),("%",0x35),("^",0x36),("&",0x37),("*",0x38),("(",0x39),(")",0x30),("_",0xBD),("+",0xBB),("{",0xDB),("}",0xDD),("|",0xDC),(":",0xBA),("\"",0xDE),("<",0xBC),(">",0xBE),("?",0xBF)})
            shiftedRow.Children.Add(ShiftKey(symbol.Item1,symbol.Item2));
        root.Children.Add(shiftedRow);
        var functionRow=new StackPanel{Orientation=Orientation.Horizontal,Spacing=3};
        functionRow.Children.Add(Key("Esc",0x1B,60));
        for(int i=1;i<=12;i++)functionRow.Children.Add(Key("F"+i,0x6F+i));
        functionRow.Children.Add(Key("PrtSc",0x2C,64));functionRow.Children.Add(Key("ScrLk",0x91,64));functionRow.Children.Add(Key("Pause",0x13,64));
        root.Children.Add(functionRow);
        var alpha=new StackPanel{Spacing=3};
        alpha.Children.Add(Row(("`",0xC0,55),("1",0x31,55),("2",0x32,55),("3",0x33,55),("4",0x34,55),("5",0x35,55),("6",0x36,55),("7",0x37,55),("8",0x38,55),("9",0x39,55),("0",0x30,55),("-",0xBD,55),("=",0xBB,55),("Back",0x08,76)));
        alpha.Children.Add(Row(("Tab",0x09,70),("Q",0x51,55),("W",0x57,55),("E",0x45,55),("R",0x52,55),("T",0x54,55),("Y",0x59,55),("U",0x55,55),("I",0x49,55),("O",0x4F,55),("P",0x50,55),("[",0xDB,55),("]",0xDD,55),("\\",0xDC,66)));
        alpha.Children.Add(Row(("Caps",0x14,78),("A",0x41,55),("S",0x53,55),("D",0x44,55),("F",0x46,55),("G",0x47,55),("H",0x48,55),("J",0x4A,55),("K",0x4B,55),("L",0x4C,55),(";",0xBA,55),("'",0xDE,55),("Enter",0x0D,86)));
        alpha.Children.Add(Row(("Shift",0x10,92),("Z",0x5A,55),("X",0x58,55),("C",0x43,55),("V",0x56,55),("B",0x42,55),("N",0x4E,55),("M",0x4D,55),(",",0xBC,55),(".",0xBE,55),("/",0xBF,55),("Shift",0x10,92)));
        alpha.Children.Add(Row(("Ctrl",0x11,68),("Win",0x5B,60),("Alt",0x12,60),("Space",0x20,300),("Alt",0x12,60),("Win",0x5B,60),("Menu",0x5D,68),("Ctrl",0x11,68)));
        var nav=new StackPanel{Spacing=3};
        nav.Children.Add(Row(("Ins",0x2D,55),("Home",0x24,55),("PgUp",0x21,55)));
        nav.Children.Add(Row(("Del",0x2E,55),("End",0x23,55),("PgDn",0x22,55)));
        nav.Children.Add(new StackPanel{Orientation=Orientation.Horizontal,Spacing=3,Children={Blank(),Key("↑",0x26),Blank()}});
        nav.Children.Add(Row(("←",0x25,55),("↓",0x28,55),("→",0x27,55)));
        var numpad=new StackPanel{Spacing=3};
        numpad.Children.Add(Row(("Num",0x90,55),("/",0x6F,55),("*",0x6A,55),("-",0x6D,55)));
        numpad.Children.Add(Row(("7",0x67,55),("8",0x68,55),("9",0x69,55),("+",0x6B,55)));
        var row456=new StackPanel{Orientation=Orientation.Horizontal,Spacing=3};row456.Children.Add(Key("4",0x64));row456.Children.Add(Key("5",0x65));row456.Children.Add(Key("6",0x66));row456.Children.Add(Blank());numpad.Children.Add(row456);
        numpad.Children.Add(Row(("1",0x61,55),("2",0x62,55),("3",0x63,55),("Enter",0x0D,55)));
        var row0=new StackPanel{Orientation=Orientation.Horizontal,Spacing=3};row0.Children.Add(Key("0",0x60,113));row0.Children.Add(Key(".",0x6E));row0.Children.Add(Blank());numpad.Children.Add(row0);
        var body=new StackPanel{Orientation=Orientation.Horizontal,Spacing=10};body.Children.Add(alpha);body.Children.Add(nav);body.Children.Add(numpad);
        root.Children.Add(body);
        return new ScrollViewer{Content=root,HorizontalScrollBarVisibility=ScrollBarVisibility.Auto,VerticalScrollBarVisibility=ScrollBarVisibility.Disabled,HorizontalScrollMode=ScrollMode.Enabled,VerticalScrollMode=ScrollMode.Disabled};
    }
}






