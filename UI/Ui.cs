using System;
using System.Linq;
using System.Collections.Generic;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Windowing;
using TouchAssistant.Native;
using Microsoft.UI.Xaml.Input;

namespace TouchAssistant.UI;

internal static class Ui
{
    private static FontFamily? iconFontFamily;
    private static FontFamily IconFontFamily
    {
        get
        {
            if(iconFontFamily!=null)return iconFontFamily;
            var resources=Application.Current?.Resources;
            if(resources!=null&&resources.ContainsKey("TouchToysIconFontFamily")&&resources["TouchToysIconFontFamily"] is FontFamily existing)
                return iconFontFamily=existing;
            return iconFontFamily=new FontFamily(TouchAssistant.Models.SystemIconFont.Default);
        }
    }
    internal static void EnsureIconFontResource(){
        var resources=Application.Current.Resources;
        if(resources.ContainsKey("TouchToysIconFontFamily")){
            if(resources["TouchToysIconFontFamily"] is FontFamily existing)iconFontFamily=existing;
            return;
        }
        var icons=IconFontFamily;
        resources["TouchToysIconFontFamily"]=icons;
        if(TouchAssistant.Models.SystemIconFont.Default==TouchAssistant.Models.SystemIconFont.Mdl2)resources["SymbolThemeFontFamily"]=icons;
    }
    private static readonly Core.UiExitLifetime hostWork=new();
    private static Window? hostKeeper;
    private static bool creatingHostKeeper;
    // WinUI keeps the process dispatcher alive while a hidden XAML window exists.
    // Defer that window until the first real XAML surface is requested.
    internal static Window EnsureHostKeeper(){
        if(hostKeeper is {} existing)return existing;
        if(HostExitStarted)throw new InvalidOperationException("Cannot create the XAML host window during shutdown.");
        if(creatingHostKeeper)throw new InvalidOperationException("Reentrant XAML host window creation.");
        creatingHostKeeper=true;
        Window? window=null;
        try{
            window=new Window{Title="TouchToys Host",Content=new Grid()};
            hostKeeper=window;
            window.AppWindow.IsShownInSwitchers=false;
            TrackHostWindow(window);
            return window;
        }catch{
            hostKeeper=null;
            try{window?.Close();}catch{}
            throw;
        }finally{creatingHostKeeper=false;}
    }
    internal static void CloseHostKeeper(){
        var window=hostKeeper;hostKeeper=null;
        window?.Close();
    }
    private static readonly Core.AsyncWorkLifetime backdropWork=new();
    internal static IDisposable? EnterBackdrop()=>backdropWork.Enter();
    internal static void BeginBackdropExit()=>backdropWork.Close();
    internal static async System.Threading.Tasks.Task<bool> ConfirmBackdropExitAsync(){
        try{await backdropWork.Close().WaitAsync(TimeSpan.FromSeconds(3));return true;}catch(TimeoutException){return false;}
    }
    internal static bool HostExitStarted=>hostWork.Closed;
    internal static IDisposable? EnterHostWork(Action? cancel=null)=>hostWork.Enter(cancel);
    internal static void BeginHostExit(){hostWork.Close();foreach(var timer in temporaryRaises.Values)timer.Dispose();temporaryRaises.Clear();}
    internal static void RecordHostWorkFailure()=>hostWork.RecordFailure();
    internal static async System.Threading.Tasks.Task<bool> ConfirmHostExitAsync(){
        try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));return !hostWork.Faulted;}
        catch(TimeoutException){return false;}
    }
    internal static async System.Threading.Tasks.Task<ContentDialogResult> ShowContentDialogAsync(ContentDialog dialog){
        using var activity=EnterHostWork(dialog.Hide);
        if(activity==null)return ContentDialogResult.None;
        try{var result=await dialog.ShowAsync();return HostExitStarted?ContentDialogResult.None:result;}
        catch{if(HostExitStarted)RecordHostWorkFailure();throw;}
    }
    private static readonly Dictionary<Window,OverlayTimer> temporaryRaises=new();
    public static void PresentTemporarilyTopmost(Window window)
    {
        if(HostExitStarted||!InputDesktopState.CanInteract()||!DesktopVisibility.CanShow(Handle(window)))return;Present(window);if(HostExitStarted||!InputDesktopState.CanInteract())return;window.Activate();var handle=Handle(window);uint thread=Win32.GetWindowThreadProcessId(handle,out uint pid);if(thread==0||pid!=Environment.ProcessId)return;
        Win32.SetWindowPos(handle,-1,0,0,0,0,0x43);Win32.SetForegroundWindow(handle);
        if(!temporaryRaises.TryGetValue(window,out var timer)){
            timer=new OverlayTimer(window.DispatcherQueue);timer.IsRepeating=false;timer.Interval=TimeSpan.FromMilliseconds(800);
            timer.Tick+=(_,_)=>{if(!HostExitStarted&&Win32.GetWindowThreadProcessId(handle,out uint current)==thread&&current==pid)Win32.SetWindowPos(handle,-2,0,0,0,0,0x13);};
            temporaryRaises.Add(window,timer);
            window.Closed+=(_,_)=>{timer.Dispose();temporaryRaises.Remove(window);};
        }
        timer.Stop();timer.Start();
    }
    internal static readonly Dictionary<UIElement, nint> OverlayHandles = new();
    public static SolidColorBrush Brush(byte r, byte g, byte b, byte a = 255) => new(Windows.UI.Color.FromArgb(a, r, g, b));
    public static TextBlock Text(string value, double size = 14) => new() { Text = Services.Localization.T(value), FontSize = size, TextWrapping = TextWrapping.Wrap };
    public static TextBlock Description(string value,double size=13){var text=Text(value,size);text.Tag="Description";void Theme(){text.Foreground=text.ActualTheme==ElementTheme.Dark?Brush(255,255,255,165):Brush(0,0,0,155);}text.Loaded+=(_,_)=>Theme();text.ActualThemeChanged+=(_,_)=>Theme();return text;}
    public static FontIcon Icon(string glyph, double size = 20) => new() { Glyph = glyph, FontFamily = IconFontFamily, FontSize = size };
    public static Button Button(string text, Action action)
    {
        var button = new Button { Content = Services.Localization.T(text), MinHeight = 48, Padding = new Thickness(18, 10, 18, 10), CornerRadius = new CornerRadius(12) };
        button.Click += (_, _) => {if(!HostExitStarted)action();}; return button;
    }
    public static Button IconButton(string glyph, string name, Action action, double size = 48, Action? longPress = null)
    {
        var b = new Button { Content = Icon(glyph), Width = size, Height = size, CornerRadius = new CornerRadius(12), Padding = new Thickness(0), BorderThickness = new Thickness(0), Background = Brush(255, 255, 255, 230), Foreground = Brush(30, 36, 44) };
        ToolTipService.SetToolTip(b, TouchAssistant.Services.Localization.T(name)); AutomationProperties.SetName(b, TouchAssistant.Services.Localization.T(name));
        bool held = false;
        b.AddHandler(UIElement.PointerPressedEvent, new PointerEventHandler((_, _) => held = false), true);
        b.Click += (_, _) => { if (!held&&!HostExitStarted) action(); held = false; };
        if (longPress != null)
        {
            b.IsHoldingEnabled = true;
            b.AddHandler(UIElement.HoldingEvent, new HoldingEventHandler((_, e) =>
            {
                if (e.HoldingState == Microsoft.UI.Input.HoldingState.Started&&!HostExitStarted) { held = true; longPress(); }
                e.Handled = true;
            }), true);
            b.RightTapped += (_, e) => { if(!HostExitStarted){held = true; longPress();} e.Handled = true; };
        }
        return b;
    }
    public static Border Card(UIElement child) => new() { Child = child, Style = (Style)Application.Current.Resources["SettingsCardStyle"], CornerRadius = new CornerRadius(18), Padding = new Thickness(20), BorderThickness = new Thickness(1) };
    public static nint Handle(Window window) => WinRT.Interop.WindowNative.GetWindowHandle(window);
    // Closed is a notification, not proof the HWND has already disappeared.
    // Check once on the owner queue; any still-live handle is retained until
    // the actual exit readback, with no recurring timer or window reference.
    internal static void TrackHostWindow(Window window){
        if(HostExitStarted)return;
        if(hostKeeper==null&&!creatingHostKeeper)EnsureHostKeeper();
        var handle=Handle(window);if(!Win32.TrackOwnedWindow(handle))return;
        var dispatcher=window.DispatcherQueue;
        window.Closed+=(_,_)=>{
            if(ReferenceEquals(hostKeeper,window))hostKeeper=null;
            Win32.RetireWindowIfGone(handle);
            dispatcher.TryEnqueue(()=>Win32.RetireWindowIfGone(handle));
        };
    }
    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool RedrawWindow(nint hwnd, nint rect, nint region, uint flags);
    public static void Present(Window window)
    {
        if(HostExitStarted||!DesktopVisibility.CanShow(Handle(window)))return;TrackHostWindow(window);window.AppWindow.Show(false);
        if (window.Content is FrameworkElement content) { content.InvalidateMeasure(); content.InvalidateArrange(); content.UpdateLayout(); }
        RedrawWindow(Handle(window), 0, 0, 0x181); // invalidate children and paint, without an erase frame
    }
    public static void ConfigureOverlay(Window window, bool systemFrame = false, bool clipFrame = true)
    {
        if (window.Content is UIElement content) { OverlayHandles[content] = Handle(window); void Closed(object sender,WindowEventArgs args){window.Closed-=Closed;OverlayHandles.Remove(content);} window.Closed+=Closed; }
        SetAppIcon(window);
        window.ExtendsContentIntoTitleBar = true;
        if (window.AppWindow.Presenter is OverlappedPresenter p) { p.SetBorderAndTitleBar(false, false); p.IsResizable = false; p.IsMaximizable = false; p.IsMinimizable = false; p.IsAlwaysOnTop = true; }
        window.AppWindow.IsShownInSwitchers = false; Win32.SuppressFeedback(Handle(window));
        if(systemFrame){
            SystemPanelFrame.Attach(window);
            uint enabled=2,rounded=2,noBorder=0xfffffffe;
            DwmSetWindowAttribute(Handle(window),2,ref enabled,4);DwmSetWindowAttribute(Handle(window),33,ref rounded,4);DwmSetWindowAttribute(Handle(window),34,ref noBorder,4);
            var margins=new FrameMargins{Left=-1,Right=-1,Top=-1,Bottom=-1};DwmExtendFrameIntoClientArea(Handle(window),ref margins);return;
        }
        if(clipFrame)OverlayFrame.Attach(window);
        RemoveOverlayBorder(window);
        // Frame policy is stable for this window's lifetime. Reapplying glass on
        // every activation/deactivation can invalidate the visible backdrop.
    }
    private static void RemoveOverlayBorder(Window window)
    {
        nint handle = Handle(window);
        long style = GetWindowLongPtr(handle, -16).ToInt64();
        // Remove both caption and sizing frame. Keeping WS_THICKFRAME leaves a
        // one-pixel DWM line at the top on Windows 11 rounded overlays.
        long borderlessStyle = style & ~0x00c40000L;
        if (style != borderlessStyle)
        {
            SetWindowLongPtr(handle, -16, (nint)borderlessStyle);
            Win32.SetWindowPos(handle, 0, 0, 0, 0, 0, 0x37);
        }
        long extended = GetWindowLongPtr(handle, -20).ToInt64();
        if ((extended & 0x200L) != 0) SetWindowLongPtr(handle, -20, (nint)(extended & ~0x200L));
        uint noBorder = 0xfffffffe; DwmSetWindowAttribute(handle, 34, ref noBorder, 4);
        uint disabledNonClient = 1; DwmSetWindowAttribute(handle, 2, ref disabledNonClient, 4);
        uint hostBackdrop = 1; DwmSetWindowAttribute(handle, 17, ref hostBackdrop, 4);
        // Removing the non-client frame must not leave an opaque host surface
        // behind XAML's acrylic brush. Extend glass across the full client area.
        var glass = new FrameMargins { Left = -1, Right = -1, Top = -1, Bottom = -1 };
        DwmExtendFrameIntoClientArea(handle, ref glass);
    }
    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)] private struct FrameMargins { public int Left, Right, Top, Bottom; }
    [System.Runtime.InteropServices.DllImport("dwmapi")] private static extern int DwmExtendFrameIntoClientArea(nint hwnd, ref FrameMargins margins);
    private static nint GetWindowLongPtr(nint hwnd, int index) => TouchAssistant.Native.WindowLong.Get(hwnd, index);
    private static nint SetWindowLongPtr(nint hwnd, int index, nint value) => TouchAssistant.Native.WindowLong.Set(hwnd, index, value);
    [System.Runtime.InteropServices.DllImport("dwmapi")] private static extern int DwmSetWindowAttribute(nint hwnd, uint attribute, ref uint value, uint size);
    [System.Runtime.InteropServices.DllImport("dwmapi")] internal static extern int DwmFlush();
    private static System.Drawing.Icon? appIcon;
    public static void SetAppIcon(Window window)
    {
        // A single owned HICON avoids per-window native images retained by SetIcon(path).
        // Keep the full-size asset alive until every application window has closed.
        TrackHostWindow(window);
        appIcon??=new System.Drawing.Icon(System.IO.Path.Combine(AppContext.BaseDirectory,"Assets","TouchToys.ico"),256,256);
        window.AppWindow.SetIcon(Win32Interop.GetIconIdFromIcon(appIcon.Handle));
    }
    internal static void ReleaseAppIcon(){appIcon?.Dispose();appIcon=null;}
    internal static void ReleaseTitleBar(Window window)
    {
        window.AppWindow.Hide();
        if(!window.ExtendsContentIntoTitleBar)return;
        window.SetTitleBar(null);window.ExtendsContentIntoTitleBar=false;window.AppWindow.TitleBar.ResetToDefault();
    }
    private sealed class DialogOwner(nint handle) : System.Windows.Forms.IWin32Window { public nint Handle => handle; }
    public static string? SettingsFile(Window owner,bool save)
    {
        using var activity=EnterHostWork();if(activity==null)return null;
        using System.Windows.Forms.FileDialog dialog=save?new System.Windows.Forms.SaveFileDialog{AutoUpgradeEnabled=false,FileName="TouchToys-settings-"+DateTime.Now.ToString("yyyyMMdd")+".zip",OverwritePrompt=true}:new System.Windows.Forms.OpenFileDialog{AutoUpgradeEnabled=false};
        dialog.Filter="TouchToys 设置包 (*.zip)|*.zip";dialog.RestoreDirectory=true;dialog.DefaultExt="zip";
        return dialog.ShowDialog(new DialogOwner(Handle(owner)))==System.Windows.Forms.DialogResult.OK&&!HostExitStarted?dialog.FileName:null;
    }
    public static string? BrowseImage(Window owner,string? title=null,string? filter=null)
    {
        using var activity=EnterHostWork();if(activity==null)return null;
        using var picker = new System.Windows.Forms.OpenFileDialog { Title=TouchAssistant.Services.Localization.T(title??"选择图标"), Filter=filter??(TouchAssistant.Services.Localization.T("图片")+"|*.png;*.jpg;*.jpeg;*.bmp;*.ico"), CheckFileExists=true, AutoUpgradeEnabled=false, RestoreDirectory=true };
        return picker.ShowDialog(new DialogOwner(Handle(owner)))==System.Windows.Forms.DialogResult.OK&&!HostExitStarted ? picker.FileName : null;
    }
    public static string? LayoutFile(Window owner,bool save)
    {
        using var activity=EnterHostWork();if(activity==null)return null;
        using System.Windows.Forms.FileDialog dialog=save?new System.Windows.Forms.SaveFileDialog{AutoUpgradeEnabled=false,FileName="TouchToys-layouts-"+DateTime.Now.ToString("yyyyMMdd")+".json",OverwritePrompt=true}:new System.Windows.Forms.OpenFileDialog{AutoUpgradeEnabled=false,CheckFileExists=true};
        dialog.Filter=TouchAssistant.Services.Localization.T("TouchToys 布局 (*.json)|*.json");dialog.DefaultExt="json";dialog.RestoreDirectory=true;
        return dialog.ShowDialog(new DialogOwner(Handle(owner)))==System.Windows.Forms.DialogResult.OK&&!HostExitStarted?dialog.FileName:null;
    }
    public static string? BrowseExe(Window owner)
    {
        using var activity=EnterHostWork();if(activity==null)return null;
        try {
            using var picker = new System.Windows.Forms.OpenFileDialog { Title=TouchAssistant.Services.Localization.T("选择应用"), Filter = "应用程序 (*.exe)|*.exe", CheckFileExists = true, Multiselect = false, AutoUpgradeEnabled = false };
            return picker.ShowDialog(new DialogOwner(Handle(owner))) == System.Windows.Forms.DialogResult.OK&&!HostExitStarted ? picker.FileName : null;
        } catch (Exception error) {
            Services.Diagnostics.Error(error, "ApplicationPicker.BrowseExe");
            App.CurrentApp.Report(TouchAssistant.Services.Localization.T("无法浏览 EXE：") + error.Message);
            return null;
        }
    }
    private delegate bool TestEnumWindow(nint handle, nint data);
    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool EnumWindows(TestEnumWindow callback, nint data);
    [System.Runtime.InteropServices.DllImport("user32")] private static extern nint GetDlgItem(nint handle, int id);
    [System.Runtime.InteropServices.DllImport("user32")] private static extern nint GetWindow(nint handle, uint command);
    [System.Runtime.InteropServices.DllImport("user32", CharSet=System.Runtime.InteropServices.CharSet.Unicode)] private static extern nint SendMessage(nint handle,uint message,nint wp,string text);
    [System.Runtime.InteropServices.DllImport("user32")] private static extern bool PostMessage(nint handle,uint message,nint wp,nint lp);
    internal static async System.Threading.Tasks.Task CheckExePickerAsync(Window owner)
    {
        string expected = System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "System32", "notepad.exe");
        await CheckFilePickerAsync(owner,expected,()=>BrowseExe(owner));
    }
    internal static async System.Threading.Tasks.Task CheckFilePickerAsync(Window owner,string expected,Func<string?> pick)
    {
        nint ownerHandle=Handle(owner);
        var automation = System.Threading.Tasks.Task.Run(async () => {
            for (int attempt = 0; attempt < 60; attempt++) {
                await System.Threading.Tasks.Task.Delay(100);
                nint dialog=0;
                EnumWindows((handle,_)=>{Win32.GetWindowThreadProcessId(handle,out uint pid);
                    if(pid==Environment.ProcessId && GetWindow(handle,4)==ownerHandle && GetDlgItem(handle,1148)!=0 && GetDlgItem(handle,1)!=0){dialog=handle;return false;}return true;},0);
                if(dialog==0)continue;
                await System.Threading.Tasks.Task.Delay(300);
                SendMessage(GetDlgItem(dialog,1148),12,0,expected);
                PostMessage(dialog,273,1,0);return;
            }
            throw new InvalidOperationException("EXE 文件选择器未出现或无法选择文件。");
        });
        string? selected = pick();
        await automation;
        if (!string.Equals(expected, selected, StringComparison.OrdinalIgnoreCase)) throw new InvalidOperationException("EXE 文件选择器没有返回所选路径：" + selected);
    }
    public static async System.Threading.Tasks.Task<Models.LauncherEntry?> PickLauncherAsync(XamlRoot root, Window owner)
        => (await PickLaunchersAsync(root, owner, false)).FirstOrDefault();
    public static async System.Threading.Tasks.Task<List<Models.LauncherEntry>> PickLaunchersAsync(XamlRoot root, Window owner, bool multiple = true)
    {
        using var activity=EnterHostWork();if(activity==null)return new();
        var name = new TextBox { Header = TouchAssistant.Services.Localization.T("显示名称"), PlaceholderText = TouchAssistant.Services.Localization.T("例如：记事本"), MinWidth = 320 };
        var target = new TextBox { Header = TouchAssistant.Services.Localization.T("EXE 路径、应用 AUMID 或 URI"), PlaceholderText = @"C:\Apps\app.exe 或 Package!App", TextWrapping = TextWrapping.Wrap };
        var stack = new StackPanel { Spacing = 16 };
        var search = new TextBox { PlaceholderText = TouchAssistant.Services.Localization.T("搜索已安装应用"), MinHeight = 40 };
        var list = new ListView { Height = 200, SelectionMode = multiple ? ListViewSelectionMode.Multiple : ListViewSelectionMode.Single };
        var selected = new HashSet<LauncherItem>(); bool filtering = false, finished=false;
        ContentDialog? dialog = null;
        void UpdateAdd(){if(dialog!=null){int count=selected.Count+(string.IsNullOrWhiteSpace(target.Text)?0:1);dialog.IsPrimaryButtonEnabled=count>0;dialog.PrimaryButtonText=multiple&&count>0?TouchAssistant.Services.Localization.T("添加（{0}）",count):TouchAssistant.Services.Localization.T("添加");}}
        EnsureIconFontResource();
        list.ItemTemplate = (DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><Grid Height='44' ColumnSpacing='12'><Grid.ColumnDefinitions><ColumnDefinition Width='36'/><ColumnDefinition Width='*'/></Grid.ColumnDefinitions><Grid><FontIcon Visibility='{Binding FallbackVisibility}' Glyph='{Binding FallbackGlyph}' FontFamily='{StaticResource TouchToysIconFontFamily}' FontSize='22'/><Image Source='{Binding Icon}' Width='30' Height='30'/></Grid><TextBlock Grid.Column='1' Text='{Binding Name}' VerticalAlignment='Center' TextTrimming='CharacterEllipsis'/></Grid></DataTemplate>");
        var loadStatus = Text("正在读取已安装应用…", 12);
        stack.Children.Add(search); stack.Children.Add(list); stack.Children.Add(loadStatus);
        List<LauncherItem> installed = new();
        void Filter(){if(finished||HostExitStarted)return;var matches=installed.Where(x=>x.Name.Contains(search.Text,StringComparison.CurrentCultureIgnoreCase)||x.Target.Contains(search.Text,StringComparison.OrdinalIgnoreCase)).ToList();filtering=true;try{list.ItemsSource=matches;if(multiple)foreach(var item in matches.Where(selected.Contains))list.SelectedItems.Add(item);}finally{filtering=false;}loadStatus.Text=TouchAssistant.Services.Localization.T("{0} 个应用 · 已选 {1} 个",matches.Count,selected.Count);UpdateAdd();}
        search.TextChanged += (_, _) => Filter();
        list.ContainerContentChanging += (sender, e) => { if (!finished&&!HostExitStarted&&!e.InRecycleQueue && e.Item is LauncherItem item) _ = item.LoadIconAsync(); };
        list.SelectionChanged += (_, e) => { if(filtering)return;if(multiple){foreach(LauncherItem item in e.RemovedItems)selected.Remove(item);foreach(LauncherItem item in e.AddedItems)selected.Add(item);loadStatus.Text=TouchAssistant.Services.Localization.T("已选 {0} 个应用 · 可继续搜索选择",selected.Count);UpdateAdd();}else if (list.SelectedItem is LauncherItem item) { name.Text = item.Name; target.Text = item.Target; } };
        stack.Children.Add(name); stack.Children.Add(target);
        var browseRow=new Grid{ColumnSpacing=8};browseRow.ColumnDefinitions.Add(new());browseRow.ColumnDefinitions.Add(new());stack.Children.Add(browseRow);
        browseRow.Children.Add(Button("浏览 EXE…", async () =>
        {
            var file = await TouchFilePicker.Pick(owner,"选择应用程序",".exe"); if (file != null&&!finished&&!HostExitStarted) { target.Text = file; if (string.IsNullOrWhiteSpace(name.Text)) name.Text = System.IO.Path.GetFileNameWithoutExtension(file); }
        }));
        var windows=new ComboBox{Header=TouchAssistant.Services.Localization.T("选择目标窗口"),DisplayMemberPath="Title",HorizontalAlignment=HorizontalAlignment.Stretch,Visibility=Visibility.Collapsed};
        var pickWindow=Button("选择目标窗口…",()=>{windows.ItemsSource=Services.WindowCatalog.Read().Where(w=>!string.IsNullOrWhiteSpace(w.Target)).ToList();windows.Visibility=Visibility.Visible;windows.IsDropDownOpen=true;});Grid.SetColumn(pickWindow,1);browseRow.Children.Add(pickWindow);
        windows.SelectionChanged+=(_,_)=>{if(windows.SelectedItem is Services.RunningWindow selectedWindow){target.Text=selectedWindow.Target;name.Text=selectedWindow.Title;}};stack.Children.Add(windows);
        stack.Children.Add(Text("UWP 应用可填 shell:AppsFolder\\PackageFamilyName!App，或直接填写 AUMID。", 12));
        dialog = new ContentDialog { XamlRoot = root, Title = TouchAssistant.Services.Localization.T(multiple ? "选择应用（可多选）" : "添加快捷启动"), Content = stack, PrimaryButtonText = TouchAssistant.Services.Localization.T("添加"), CloseButtonText = TouchAssistant.Services.Localization.T("取消"), DefaultButton = ContentDialogButton.Primary, IsPrimaryButtonEnabled = false };
        target.TextChanged += (_, _) => UpdateAdd();
        async System.Threading.Tasks.Task LoadInstalled()
        {
            using var loading=EnterHostWork();if(loading==null)return;
            try { var apps=await Services.InstalledApps.LoadAsync();if(finished||HostExitStarted)return;installed=apps.Select(x => new LauncherItem(x)).ToList(); Filter(); }
            catch { if(finished||HostExitStarted)return;loadStatus.Text=TouchAssistant.Services.Localization.T("应用列表暂不可用，请使用下方路径添加。"); }
        }
        _ = LoadInstalled();
        ContentDialogResult choice;try{choice=await ShowContentDialogAsync(dialog);}finally{finished=true;}if(choice!=ContentDialogResult.Primary||HostExitStarted)return new();
        var entries=installed.Where(selected.Contains).Select(x=>x.Entry).ToList();
        if(!string.IsNullOrWhiteSpace(target.Text))entries.Add(new Models.LauncherEntry { Name = string.IsNullOrWhiteSpace(name.Text) ? System.IO.Path.GetFileNameWithoutExtension(target.Text.Trim()) : name.Text.Trim(), Target = target.Text.Trim() });
        return entries.GroupBy(x=>x.Target,StringComparer.OrdinalIgnoreCase).Select(g=>g.First()).ToList();
    }
}
