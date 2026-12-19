using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Services;
namespace TouchAssistant.UI;

// A real DesktopAcrylic target; no sampled screenshot or fake translucent bitmap.
internal sealed class RectangleHintWindow : Window,IDisposable
{
    internal event Action? Hidden;
    internal bool IsShown=>shown;
    internal bool IsDisposed=>disposed;
    private readonly nint hintHandle;
    private bool disposed;
    private readonly Grid root=new(){HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center};private StackPanel current=new(),previous=new();
    private readonly OverlayTimer animation,expiry;
    private long started;private bool shown;private double widthFrom,widthTo,hostWidth,dpi=1;private int anchorX,anchorY;
    internal (double PreviousY,double CurrentY,double PreviousOpacity,double CurrentOpacity) AnimationState=>(((TranslateTransform)previous.RenderTransform).Y,((TranslateTransform)current.RenderTransform).Y,previous.Opacity,current.Opacity);
    private GestureAction? queuedAction;private Win32.POINT queuedOrigin;private double queuedSeconds;
    public RectangleHintWindow()
    {
        root.Children.Add(previous);root.Children.Add(current);root.ActualThemeChanged+=ThemeChanged;Content=root;var backdrop=new HintBackdrop();backdrop.SetOpacity(.74);SystemBackdrop=backdrop;Ui.ConfigureOverlay(this,clipFrame:false);
        uint disabled=1;DwmSetWindowAttribute(Ui.Handle(this),2,ref disabled,4);DwmSetWindowAttribute(Ui.Handle(this),33,ref disabled,4);DwmSetWindowAttribute(Ui.Handle(this),20,ref disabled,4);

        hintHandle=Ui.Handle(this);Passive(hintHandle);OverlayOrder.Register(hintHandle);
        animation=new OverlayTimer(DispatcherQueue);animation.Interval=TimeSpan.FromMilliseconds(16);animation.Tick+=(_,_)=>Tick();
        expiry=new OverlayTimer(DispatcherQueue);expiry.IsRepeating=false;expiry.Tick+=(_,_)=>Hide();
        DesktopVisibility.Changed+=DesktopChanged;Closed+=(_,_)=>Retire();
    }
    [System.Runtime.InteropServices.DllImport("dwmapi")]private static extern int DwmSetWindowAttribute(nint h,uint attribute,ref uint value,uint size);
    private static nint GetStyle(nint h,int index) => TouchAssistant.Native.WindowLong.Get(h, index);
    private static nint SetStyle(nint h,int index,nint style) => TouchAssistant.Native.WindowLong.Set(h, index, style);
    [System.Runtime.InteropServices.DllImport("user32")]private static extern int SetWindowRgn(nint h,nint region,bool redraw);
    private void SetWidth(double width){root.Width=width;root.Height=44;root.Clip=new RectangleGeometry{Rect=new Windows.Foundation.Rect(0,0,width,44)};int left=(int)Math.Round((hostWidth-width)*dpi/2),top=(int)Math.Round(2*dpi),right=(int)Math.Round((hostWidth+width)*dpi/2),bottom=(int)Math.Round(46*dpi);var region=CreateRoundRectRgn(left,top,right,bottom,(int)(20*dpi),(int)(20*dpi));if(SetWindowRgn(Ui.Handle(this),region,true)==0)Win32.DeleteObject(region);}
    [System.Runtime.InteropServices.DllImport("gdi32")]private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int width,int height);
    private static void Passive(nint h)=>SetStyle(h,-20,(nint)(GetStyle(h,-20).ToInt64()|0x08000020L));
    public void Show(GestureAction action,Win32.POINT origin,double seconds)
    {
        if(disposed)return;
        if(!DesktopVisibility.CanShow(Ui.Handle(this))){Hide();return;}
        string text=action.Label.Length>0?action.Label:ActionNames.Describe(action);
        expiry.Stop();if(seconds>0){expiry.Interval=TimeSpan.FromSeconds(seconds);expiry.Start();}
        // Keep a complete, visible roll even when the same tool fires again. Coalesce
        // fast input into the next roll rather than restarting at the first frame.
        if(shown&&animation.IsRunning){queuedAction=action;queuedOrigin=origin;queuedSeconds=seconds;return;}
        root.Children.Clear();previous=shown?current:new StackPanel();current=new StackPanel{Orientation=Orientation.Horizontal,Spacing=8,HorizontalAlignment=HorizontalAlignment.Center,VerticalAlignment=VerticalAlignment.Center,RenderTransform=new TranslateTransform()};
        var ink=(Brush)Application.Current.Resources["TextFillColorPrimaryBrush"];
        if(action.IconPath.Length>0){try{current.Children.Add(new Image{Source=new BitmapImage(new Uri(action.IconPath)),Width=20,Height=20});}catch{}}
        else if(action.Icon is string glyph&&glyph.Length>0)current.Children.Add(new FontIcon{Glyph=glyph,FontFamily=new FontFamily(SystemIconFont.Resolve(action.IconFont)),FontSize=18,Foreground=ink});
        var label=Ui.Text(text,13);label.Foreground=ink;label.TextWrapping=TextWrapping.NoWrap;label.TextTrimming=TextTrimming.CharacterEllipsis;label.VerticalAlignment=VerticalAlignment.Center;current.Children.Add(label);
        previous.RenderTransform=new TranslateTransform();previous.Opacity=shown?1:0;root.Children.Add(previous);root.Children.Add(current);
        label.Measure(new Windows.Foundation.Size(double.PositiveInfinity,44));var area=Win32.Monitor(origin).rcMonitor;dpi=Win32.Scale(origin);double padding=32+(current.Children.Count>1?28:0);double width=Math.Min(Math.Max(64,label.DesiredSize.Width+padding),Math.Min(680,(area.Width-64)/dpi));label.MaxWidth=Math.Max(20,width-padding);widthFrom=shown?root.Width:width;widthTo=width;hostWidth=Math.Min(720,(area.Width-32)/dpi);
        anchorX=area.Left+area.Width/2;anchorY=area.Top+area.Height/3-(int)(24*dpi);if(!shown||AppWindow.Size.Width!=(int)Math.Ceiling(hostWidth*dpi)||AppWindow.Position.X!=anchorX-(int)(hostWidth*dpi/2)||AppWindow.Position.Y!=anchorY)AppWindow.MoveAndResize(new(anchorX-(int)(hostWidth*dpi/2),anchorY,(int)Math.Ceiling(hostWidth*dpi),(int)Math.Ceiling(48*dpi)));SetWidth(widthFrom);
        UpdateInk();started=Environment.TickCount64;bool presenting=!shown;shown=true;Tick();if(presenting){(SystemBackdrop as HintBackdrop)?.PrepareForShow();Ui.Present(this);OverlayOrder.Raise(Ui.Handle(this));}animation.Start();
    }
    private void UpdateInk()
    {
        if(disposed)return;
        var color=root.ActualTheme==ElementTheme.Dark?Microsoft.UI.Colors.White:Microsoft.UI.Colors.Black;
        var brush=new SolidColorBrush(color);
        foreach(var panel in new[]{current,previous})foreach(var item in panel.Children){if(item is TextBlock text)text.Foreground=brush;else if(item is FontIcon icon)icon.Foreground=brush;}
    }
    private void Tick(){if(disposed||!shown){animation.Stop();return;}double t=Math.Clamp((Environment.TickCount64-started)/280d,0,1),ease=t*t*(3-2*t);SetWidth(widthFrom+(widthTo-widthFrom)*ease);previous.Opacity=1-ease;current.Opacity=ease;((TranslateTransform)previous.RenderTransform).Y=-30*ease;((TranslateTransform)current.RenderTransform).Y=30*(1-ease);if(t>=1){animation.Stop();previous.Children.Clear();if(queuedAction is {} action){queuedAction=null;Show(action,queuedOrigin,queuedSeconds);}}}
    internal async System.Threading.Tasks.Task CheckThemeAsync()
    {
        foreach(var theme in new[]{ElementTheme.Light,ElementTheme.Dark}){root.RequestedTheme=theme;await System.Threading.Tasks.Task.Delay(100);UpdateInk();
            var expected=theme==ElementTheme.Dark?Microsoft.UI.Colors.White:Microsoft.UI.Colors.Black;
            foreach(var child in current.Children)if(child is TextBlock text&&((SolidColorBrush)text.Foreground).Color!=expected)throw new InvalidOperationException("提示文字没有随主题变化。");
        }root.RequestedTheme=ElementTheme.Default;
    }
    internal async System.Threading.Tasks.Task CheckWidthAnimation(){Show(new(){Label="短"},new Win32.POINT(400,400),0);await System.Threading.Tasks.Task.Delay(320);double before=root.Width;int nativeWidth=AppWindow.Size.Width;Show(new(){Label="这是一个较长的菜单功能提示"},new Win32.POINT(400,400),0);if(Math.Abs(root.Width-before)>3)throw new InvalidOperationException("宽度直接跳变");await System.Threading.Tasks.Task.Delay(110);if(root.Width<=before||root.Width>=widthTo)throw new InvalidOperationException("缺少宽度缓动");await System.Threading.Tasks.Task.Delay(250);if(Math.Abs(root.Width-widthTo)>1||AppWindow.Size.Width!=nativeWidth)throw new InvalidOperationException("提示窗口和可见背景尺寸不符");}
    internal async System.Threading.Tasks.Task CheckV0822(){
        var fixture=new Window{Content=new Grid{Background=new SolidColorBrush(Windows.UI.Color.FromArgb(255,32,110,170))}};Ui.ConfigureOverlay(fixture);var monitor=Win32.Monitor(new(400,400)).rcMonitor;fixture.AppWindow.MoveAndResize(new(monitor.Left+monitor.Width/2-600,monitor.Top+monitor.Height/3-100,1200,220));Ui.Present(fixture);await System.Threading.Tasks.Task.Delay(150);
        try{await CheckWidthAnimation();await CheckTransitionPixels();Hide();Show(GestureAction.BuiltIn("AppSettings"),new(400,400),0);await System.Threading.Tasks.Task.Delay(320);if(System.Linq.Enumerable.Any(System.Linq.Enumerable.OfType<FontIcon>(current.Children)))throw new InvalidOperationException("非控制中心提示自动加了图标");Show(new(){Label="应用设置",Icon="\uE713"},new(400,400),0);await System.Threading.Tasks.Task.Delay(320);if(!System.Linq.Enumerable.Any(System.Linq.Enumerable.OfType<FontIcon>(current.Children)))throw new InvalidOperationException("显式图标丢失");if(Win32.GetWindowRect(Ui.Handle(this),out var bounds)){using var capture=new System.Drawing.Bitmap(bounds.Width,bounds.Height);using(var graphics=System.Drawing.Graphics.FromImage(capture))graphics.CopyFromScreen(bounds.Left,bounds.Top,0,0,new System.Drawing.Size(bounds.Width,bounds.Height));capture.Save(System.IO.Path.Combine(AppContext.BaseDirectory,"hint-v0822.png"));}}finally{fixture.Close();}}
    private async System.Threading.Tasks.Task CheckTransitionPixels(){
        foreach(string text in new[]{"短", "这是用于检查提示宽度变化的长文字", "短"}){
            Show(new(){Label=text},new(400,400),0);
            for(int i=0;i<8;i++){await System.Threading.Tasks.Task.Delay(40);if(!Win32.GetWindowRect(Ui.Handle(this),out var box))throw new InvalidOperationException("提示窗口不可用");using var capture=new System.Drawing.Bitmap(box.Width,box.Height);using(var g=System.Drawing.Graphics.FromImage(capture))g.CopyFromScreen(box.Left,box.Top,0,0,new System.Drawing.Size(box.Width,box.Height));var pixel=capture.GetPixel(8,box.Height/2);if(pixel.R>60||pixel.B<120)throw new InvalidOperationException("提示外部残留不透明背景");if(i==3)capture.Save(System.IO.Path.Combine(AppContext.BaseDirectory,$"hint-transition-{text.Length}.png"));}
        }
    }
    internal void CheckAdaptiveWidth(){double shortWidth=root.Width;if(!System.Linq.Enumerable.Any(System.Linq.Enumerable.OfType<FontIcon>(current.Children)))throw new InvalidOperationException("缺少默认功能图标");Hide();Show(new(){Label=new string('长',45)},new Win32.POINT(),0);if(root.Width<=shortWidth||root.Width<=320)throw new InvalidOperationException("提示未自适应宽度");}
    private void ThemeChanged(FrameworkElement sender,object args)=>UpdateInk();
    private void DesktopChanged(){if(DesktopVisibility.Locked)Hide();}
    public void Hide(){if(disposed)return;HideCore();}
    private void HideCore(){animation.Stop();expiry.Stop();bool wasShown=shown;shown=false;queuedAction=null;var handle=Ui.Handle(this);DesktopVisibility.ForgetWindow(handle);AppWindow.Hide();Win32.ShowWindow(handle,0);root.Children.Clear();current=new();previous=new();if(wasShown&&!disposed)Hidden?.Invoke();}
    private bool Retire(){if(disposed)return false;disposed=true;shown=false;queuedAction=null;Hidden=null;DesktopVisibility.Changed-=DesktopChanged;root.ActualThemeChanged-=ThemeChanged;animation.Dispose();expiry.Dispose();DesktopVisibility.ForgetWindow(hintHandle);OverlayOrder.Remove(hintHandle);return true;}
    public void Dispose(){if(!Retire())return;HideCore();Ui.ReleaseTitleBar(this);SystemBackdrop=null;Content=null;Close();}
}
