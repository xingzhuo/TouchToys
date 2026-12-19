using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
using TouchAssistant.Services;
using TouchAssistant.UI;

namespace TouchAssistant.Native;

// Bottom-right Wi-Fi/battery pill. WinUI owns DPI, font metrics and hit testing,
// which keeps the icon/text layout stable across scales; the window itself is a
// small click-through overlay with a rounded region.
internal sealed class SystemStatusBadge : Window, IDisposable
{
    private const int BaseWidth=66,BaseHeight=26,Margin=12;
    private readonly SystemControl system;
    private readonly SettingsStore? settings;

    private readonly OverlayTimer animation;
    private double progress,from,target;private long animationStarted;private bool sliding;private int x,y,generation;
    private static nint activeHandle;internal static bool PowerMenuOpen=>false;
    internal static bool ContainsInteraction(Win32.POINT point)=>PowerMenuOpen||(activeHandle!=0&&Win32.IsWindowVisible(activeHandle)&&Win32.GetWindowRect(activeHandle,out var r)&&point.X>=r.Left&&point.X<r.Right&&point.Y>=r.Top&&point.Y<r.Bottom);
    [DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint h,uint key,byte alpha,uint flags);
    private readonly OverlayTimer timer;
    private readonly nint badgeHandle;
    private EventHandler<object>? warmupRendering;
    private Action? warmupReady;
    private readonly Border pill;
    private readonly FontIcon wifiBase;
    private readonly FontIcon wifiIcon;
    private readonly FontIcon batteryIcon;
    private readonly TextBlock percentText;
    private PanelShadow? shadow;
    private bool shown,disposed;
    private int width,height;private double scale=1;private string stamp="";
    [DllImport("dwmapi")]private static extern int DwmSetWindowAttribute(nint hwnd,uint attribute,ref uint value,uint size);
    [DllImport("dwmapi")]private static extern int DwmExtendFrameIntoClientArea(nint hwnd,ref FrameMargins margins);
    [StructLayout(LayoutKind.Sequential)]private struct FrameMargins{public int Left,Right,Top,Bottom;}

    private static string BatteryGlyph(int percent,bool charging,bool saver)
    {
        int level=Math.Clamp(percent/10,0,10);
        int glyph=charging?(level==10?0xEA93:level==9?0xE83E:0xE85A+level)
            :saver?(level==10?0xEA95:level==9?0xEA94:0xE863+level)
            :level==10?0xE83F:0xE850+level;
        return char.ConvertFromUtf32(glyph);
    }
    public SystemStatusBadge(SystemControl source,SettingsStore? settings=null)
    {
        this.settings=settings;system=source;Title="TouchToys status";ExtendsContentIntoTitleBar=false;SystemBackdrop=new PanelBackdrop();
        wifiBase=Ui.Icon("\uE701",13);wifiIcon=Ui.Icon("\uE701",13);batteryIcon=Ui.Icon("\uE83F",13);percentText=Ui.Text("--",8);percentText.MinWidth=12;percentText.FontWeight=Microsoft.UI.Text.FontWeights.SemiBold;percentText.VerticalAlignment=VerticalAlignment.Center;wifiBase.HorizontalAlignment=wifiIcon.HorizontalAlignment=HorizontalAlignment.Center;wifiBase.VerticalAlignment=wifiIcon.VerticalAlignment=VerticalAlignment.Center;batteryIcon.VerticalAlignment=VerticalAlignment.Center;
        var wifiHost=new Grid{Width=18,Height=18,VerticalAlignment=VerticalAlignment.Center};wifiHost.Children.Add(wifiBase);wifiHost.Children.Add(wifiIcon);
        var row=new StackPanel{Orientation=Orientation.Horizontal,Spacing=2,HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center};
        row.Children.Add(wifiHost);row.Children.Add(batteryIcon);row.Children.Add(percentText);
        pill=new Border{Child=row,CornerRadius=new CornerRadius(8),Padding=new Thickness(5,0,5,0),BorderThickness=new Thickness(0),BorderBrush=null,HorizontalAlignment=HorizontalAlignment.Stretch,VerticalAlignment=VerticalAlignment.Stretch};
        var root=new Grid{Background=new SolidColorBrush(Windows.UI.Color.FromArgb(0,0,0,0))};root.Children.Add(pill);Content=root;
        Ui.TrackHostWindow(this);ConfigureWindow();badgeHandle=Ui.Handle(this);
        timer=new OverlayTimer(DispatcherQueue);timer.IsRepeating=false;timer.Tick+=(_,_)=>{if(disposed)return;if(warmupReady is {} ready)ready();};
        animation=new OverlayTimer(DispatcherQueue);animation.Interval=TimeSpan.FromMilliseconds(16);animation.Tick+=(_,_)=>{
            if(disposed)return;long tick=animation.Generation;
            double t=Math.Clamp((Environment.TickCount64-animationStarted)/(sliding?Core.PanelSlideMotion.Duration(target<from):200d),0,1);
            double eased=sliding?Core.PanelSlideMotion.Ease(t,target<from):t*t*(3-2*t);progress=from+(target-from)*eased;ApplyProgress();
            if(disposed||tick!=animation.Generation)return;
            if(t>=1){animation.Stop();if(target==0){shadow?.Hide();AppWindow.Hide();if(activeHandle==Ui.Handle(this))activeHandle=0;}}
        };
        Closed+=(_,_)=>Retire();
    }
    public bool IsVisible=>shown;
    internal bool CanReleaseResources=>!shown&&!animation.IsRunning;
    internal string RenderText=>percentText.Text;
    private void ConfigureWindow()
    {
        var handle=Ui.Handle(this);
        long style=WindowLong.Get(handle,-16).ToInt64()&~0x00c40000L;WindowLong.Set(handle,-16,(nint)style);
        long extended=(WindowLong.Get(handle,-20).ToInt64()|0x080800A0L); // no-activate, layered, click-through status-only window
        WindowLong.Set(handle,-20,(nint)extended);
        if(AppWindow.Presenter is OverlappedPresenter presenter){presenter.SetBorderAndTitleBar(false,false);presenter.IsResizable=false;presenter.IsMaximizable=false;presenter.IsMinimizable=false;presenter.IsAlwaysOnTop=true;}
        AppWindow.IsShownInSwitchers=false;AppWindow.TitleBar.BackgroundColor=Microsoft.UI.Colors.Transparent;AppWindow.TitleBar.InactiveBackgroundColor=Microsoft.UI.Colors.Transparent;Win32.SuppressFeedback(handle);Win32.SetWindowPos(handle,0,0,0,0,0,0x37);RemoveBorder(handle);var margins=new FrameMargins{Left=-1,Right=-1,Top=-1,Bottom=-1};DwmExtendFrameIntoClientArea(handle,ref margins);
    }
    private static void RemoveBorder(nint handle){uint none=0xfffffffe;DwmSetWindowAttribute(handle,34,ref none,4);uint round=2;DwmSetWindowAttribute(handle,33,ref round,4);}
    private static void ClearBorderColor(nint handle){uint none=0xfffffffe;DwmSetWindowAttribute(handle,34,ref none,4);}
    private void ApplyProgress(){if(disposed)return;int top=sliding?y+(int)Math.Round((BaseHeight+Margin)*scale*(1-progress)):y;double alpha=sliding?1:progress;AppWindow.Move(new(x,top));SetLayeredWindowAttributes(Ui.Handle(this),0,(byte)Math.Round(alpha*255),2);shadow?.SetFrame(x,top,.28*alpha);}
    private void AnimateTo(double value){if(disposed)return;animation.Stop();from=progress;target=value;animationStarted=Environment.TickCount64;animation.Start();}
    public void Show(Win32.POINT origin,string group="ControlCenter")
    {
        if(disposed)return;int run=++generation;CancelWarmup();animation.Stop();sliding=settings?.Value.TransitionFor(group)=="Slide";
        var monitor=Win32.Monitor(origin);scale=Win32.Scale(origin);width=(int)Math.Round(BaseWidth*scale);height=(int)Math.Round(BaseHeight*scale);
        x=monitor.rcMonitor.Right-width-(int)Math.Round(Margin*scale);y=monitor.rcMonitor.Bottom-height-(int)Math.Round(Margin*scale);
        SetLayeredWindowAttributes(Ui.Handle(this),0,0,2);progress=0;AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(x,y,width,height));shown=true;SubscribeState();Refresh();
        AppWindow.Show(false);(SystemBackdrop as PanelBackdrop)?.PrepareForShow();
        // Prepare the XAML/material while the complete native surface is invisible.
        int frames=0;
        void PresentReady(){
            if(disposed||!shown||run!=generation||warmupReady==null)return;
            CancelWarmup();
            shadow??=new PanelShadow();shadow.Show(x,y,width,height,scale,8);activeHandle=badgeHandle;ApplyProgress();Raise();
            AnimateTo(1);
        }
        warmupReady=PresentReady;
        warmupRendering=(_,_)=>{if(run==generation&&++frames>=2)PresentReady();};
        CompositionTarget.Rendering+=warmupRendering;
        timer.IsRepeating=false;timer.Interval=TimeSpan.FromMilliseconds(150);timer.Start();
    }
    private void CancelWarmup(){timer.Stop();if(warmupRendering!=null){CompositionTarget.Rendering-=warmupRendering;warmupRendering=null;}warmupReady=null;}
    public void Hide(){if(disposed||!shown)return;generation++;shown=false;UnsubscribeState();CancelWarmup();AnimateTo(0);}
    public void Raise(){if(shown&&!disposed)Win32.SetWindowPos(Ui.Handle(this),-1,0,0,0,0,0x13);}
    private bool stateSubscribed;
    private int refreshQueued;
    private void SubscribeState(){if(stateSubscribed)return;stateSubscribed=true;system.StateChanged+=SystemStateUpdated;Microsoft.Win32.SystemEvents.UserPreferenceChanged+=PreferenceChanged;}
    private void UnsubscribeState(){if(!stateSubscribed)return;stateSubscribed=false;system.StateChanged-=SystemStateUpdated;Microsoft.Win32.SystemEvents.UserPreferenceChanged-=PreferenceChanged;}
    private void PreferenceChanged(object sender,Microsoft.Win32.UserPreferenceChangedEventArgs args)=>QueueRefresh();
    private void SystemStateUpdated(Core.CenterState state){if((state&(Core.CenterState.Wifi|Core.CenterState.Power|Core.CenterState.Energy))!=0)QueueRefresh();}
    private void QueueRefresh(){if(System.Threading.Interlocked.Exchange(ref refreshQueued,1)!=0)return;if(!DispatcherQueue.TryEnqueue(()=>{System.Threading.Interlocked.Exchange(ref refreshQueued,0);Refresh();}))System.Threading.Interlocked.Exchange(ref refreshQueued,0);}
    private void Refresh()
    {
        if(!shown||disposed)return;
        bool present=false;int percent=0;bool charging=false;
        try{var status=Windows.System.Power.PowerManager.BatteryStatus;present=status!=Windows.System.Power.BatteryStatus.NotPresent;percent=Windows.System.Power.PowerManager.RemainingChargePercent;charging=status==Windows.System.Power.BatteryStatus.Charging||Windows.System.Power.PowerManager.PowerSupplyStatus==Windows.System.Power.PowerSupplyStatus.Adequate;}catch{}
        var previewArgs=Environment.GetCommandLineArgs();int previewIndex=Array.IndexOf(previewArgs,"--battery-preview");
        if(int.TryParse(Environment.GetEnvironmentVariable("TOUCHTOYS_BATTERY_PERCENT"),out int previewPercent)||previewIndex>=0&&previewIndex+1<previewArgs.Length&&int.TryParse(previewArgs[previewIndex+1],out previewPercent)){present=true;percent=Math.Clamp(previewPercent,0,100);}
        if(Environment.GetEnvironmentVariable("TOUCHTOYS_BATTERY_CHARGING")=="1"||Array.IndexOf(previewArgs,"--battery-charging")>=0)charging=true;
        bool wifi=system.HasWifi&&system.Wifi;bool dark=Dark;bool saver=system.EnergySaver;int strength=0;
        if(wifi){try{var profile=Windows.Networking.Connectivity.NetworkInformation.GetInternetConnectionProfile();if(profile!=null){var method=profile.GetType().GetMethod("GetSignalStrength");if(method!=null)strength=Convert.ToInt32(method.Invoke(profile,null));}}catch{strength=0;}}
        int level=wifi?Math.Clamp((int)Math.Ceiling(strength*3/5.0),1,3):0;
        string next=$"{wifi}:{level}:{present}:{percent}:{charging}:{dark}:{saver}:{scale}";if(next==stamp)return;stamp=next;
        var ink=dark?Windows.UI.Color.FromArgb(255,246,248,251):Windows.UI.Color.FromArgb(255,26,30,35);
        var content=Content as FrameworkElement;if(content!=null)content.RequestedTheme=dark?ElementTheme.Dark:ElementTheme.Light;ClearBorderColor(Ui.Handle(this));
        pill.Background=new SolidColorBrush(dark?Windows.UI.Color.FromArgb(220,28,28,32):Windows.UI.Color.FromArgb(225,224,224,228));
        (SystemBackdrop as PanelBackdrop)?.Refresh();
        wifiBase.Foreground=new SolidColorBrush(ink);wifiBase.Opacity=wifi?.5:0;
        wifiIcon.Glyph=!wifi?"\uE701":level==1?"\uE873":level==2?"\uE874":"\uE701";wifiIcon.Foreground=new SolidColorBrush(ink);wifiIcon.Opacity=1;
        batteryIcon.Foreground=new SolidColorBrush(ink);
        percentText.Foreground=new SolidColorBrush(ink);
        batteryIcon.Glyph=present?BatteryGlyph(percent,charging,saver):"\uE83F";
        percentText.Text=present?percent+"%":"--";
    }
    private static bool Dark
    {
        get{try{using var key=Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");return Convert.ToInt32(key?.GetValue("SystemUsesLightTheme",1))==0;}catch{return false;}}
    }
    private bool Retire(){if(disposed)return false;disposed=true;shown=false;generation++;UnsubscribeState();CancelWarmup();timer.Dispose();animation.Dispose();if(activeHandle==badgeHandle)activeHandle=0;shadow?.Hide();shadow?.Dispose();shadow=null;return true;}
    public void Dispose(){if(!Retire())return;AppWindow.Hide();Close();}
}
