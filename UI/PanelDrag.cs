using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.Foundation;
using TouchAssistant.Native;
using TouchAssistant.Services;
namespace TouchAssistant.UI;

internal static class PanelDrag
{

    // Use the event's own client point when WinUI remaps native pointer IDs.
    // GetMessagePos can belong to a different message and remain stationary for touch.
    public static Point ScreenPoint(FrameworkElement surface, PointerRoutedEventArgs e)
    {
        if(e.Pointer.PointerDeviceType==Microsoft.UI.Input.PointerDeviceType.Mouse&&Win32.GetCursorPos(out var mouse))return new(mouse.X,mouse.Y);
        if(Win32.GetPointerInfo(e.Pointer.PointerId,out var pointer)&&pointer.pointerType is 2 or 3)return new(pointer.ptPixelLocation.X,pointer.ptPixelLocation.Y);
        return ClientScreenPoint(surface,e);
    }
    private static Point ClientScreenPoint(FrameworkElement surface,PointerRoutedEventArgs e)
    {
        var point=e.GetCurrentPoint(null).Position;
        if(surface.XamlRoot is {} root){var handle=Microsoft.UI.Win32Interop.GetWindowFromWindowId(root.ContentIslandEnvironment.AppWindowId);if(Win32.GetWindowRect(handle,out var rect))return new(rect.Left+point.X*root.RasterizationScale,rect.Top+point.Y*root.RasterizationScale);}
        return point;
    }
    // GridViewItem and ListViewItem both derive from SelectorItem. Treat a launcher as an
    // interactive target, not blank panel chrome: otherwise the root captures its initial
    // press and cancels the GridView's native ItemClick/tap recognizer before release.
    private static bool Blank(DependencyObject? node,FrameworkElement surface)
    {
        while(node!=null&&!ReferenceEquals(node,surface)){if(node is ButtonBase or Slider or TextBox or NumberBox or ComboBox or ScrollBar or SelectorItem)return false;if(node is FrameworkElement f&&f.Tag is RunningWindow)return false;node=VisualTreeHelper.GetParent(node);}return true;
    }
#if DEBUG
    // Actual WinUI class hierarchy, no input injection, no launcher execution.
    internal static void CheckLauncherCapturePolicy()
    {
        var surface = new Grid();
        var tile = new GridViewItem();
        var list = new ListViewItem();
        // Reproduce the released predicate: GridViewItem is a sibling, not a ListViewItem.
        DependencyObject releasedTarget = tile;
        if(releasedTarget is ListViewItem || releasedTarget is not SelectorItem)
            throw new InvalidOperationException("Unexpected WinUI selector hierarchy.");
        if(Blank(tile,surface)||Blank(list,surface)||Blank(new Button(),surface)||Blank(new Slider(),surface)||
           Blank(new TextBox(),surface)||Blank(new ComboBox(),surface)||Blank(new ScrollBar(),surface))
            throw new InvalidOperationException("Interactive control would lose initial press to panel capture.");
        var blank = new Grid();
        surface.Children.Add(blank);
        if(!Blank(blank,surface)||!Blank(surface,surface))
            throw new InvalidOperationException("Blank panel can no longer initiate drag.");
    }
#endif
    public static void Track(FrameworkElement surface, Func<DependencyObject?, bool> enabled, Action<DependencyObject?> begin, Action<double,double> update, Action<double,double,bool> finish, Action? tap = null, Func<DependencyObject?,double,double,bool>? recognize = null)
    {
        bool tracking=false, dragging=false, acquiring=false; uint pointer=0; Point origin=default; double scale=1, dx=0,dy=0; DependencyObject? target=null;bool earlyCapture=false;ulong lastTimestamp=0;
        OverlayTimer? frame=null;bool pending=false;
        void Flush(){frame?.Stop();if(!pending)return;pending=false;if(tracking&&dragging)update(dx,dy);}
        surface.Unloaded+=(_,_)=>{frame?.Dispose();frame=null;pending=false;tracking=dragging=false;target=null;surface.ReleasePointerCaptures();};
        surface.ManipulationMode = ManipulationModes.None;
        surface.AddHandler(UIElement.PointerPressedEvent,new PointerEventHandler((_,e)=>{
            if(!surface.IsLoaded||tracking || !enabled(e.OriginalSource as DependencyObject))return;
            if(e.Pointer.PointerDeviceType==Microsoft.UI.Input.PointerDeviceType.Mouse && !e.GetCurrentPoint(surface).Properties.IsLeftButtonPressed)return;
            tracking=true; pointer=e.Pointer.PointerId; origin=ScreenPoint(surface,e);scale=surface.XamlRoot?.RasterizationScale??1; dx=dy=0; target=e.OriginalSource as DependencyObject;lastTimestamp=e.GetCurrentPoint(null).Timestamp;earlyCapture=Blank(target,surface);if(earlyCapture){acquiring=true;try{surface.CancelDirectManipulations();surface.CapturePointer(e.Pointer);}finally{acquiring=false;}}
        }),true);
        surface.AddHandler(UIElement.PointerMovedEvent,new PointerEventHandler((_,e)=>{
            if(!tracking||pointer!=e.Pointer.PointerId)return;
            var timestamp=e.GetCurrentPoint(null).Timestamp;if(timestamp==lastTimestamp)return;lastTimestamp=timestamp;
            Point point=ScreenPoint(surface,e); dx=(point.X-origin.X)/scale; dy=(point.Y-origin.Y)/scale;
            if(!dragging){if(!enabled(target)){tracking=false;return;}if(Math.Max(Math.Abs(dx),Math.Abs(dy))<8)return;if(recognize!=null&&!recognize(target,dx,dy))return; acquiring=true; try{surface.CancelDirectManipulations();surface.CapturePointer(e.Pointer);}finally{acquiring=false;} /* A transient native shield can make touch capture fail; keep tracking so the release/update path still completes the swipe. */ dragging=true;begin(target);}
            if(!tracking||!surface.IsLoaded)return;if(frame==null){frame=new OverlayTimer(surface.DispatcherQueue){Interval=TimeSpan.FromMilliseconds(16),IsRepeating=false};frame.Tick+=(_,_)=>Flush();}pending=true;if(!frame.IsRunning)frame.Start();e.Handled=true;
        }),true);
        surface.AddHandler(UIElement.PointerReleasedEvent,new PointerEventHandler((_,e)=>{
            if(!tracking||pointer!=e.Pointer.PointerId)return; Flush();if(!tracking)return;tracking=false; var moved=dragging;dragging=false;
            if(moved){finish(dx,dy,false);e.Handled=true;}else tap?.Invoke();if(moved||earlyCapture)surface.ReleasePointerCapture(e.Pointer);
        }),true);
        void Cancel(object sender,PointerRoutedEventArgs e){if(acquiring||!tracking||pointer!=e.Pointer.PointerId)return;frame?.Stop();pending=false;tracking=false;bool moved=dragging;dragging=false;if(moved)finish(dx,dy,true);}
        surface.PointerCanceled+=Cancel; surface.PointerCaptureLost+=Cancel;
    }
    private static bool Interactive(DependencyObject? node, FrameworkElement root, bool allowLauncher=false){while(node!=null&&!ReferenceEquals(node,root)){if(node is Slider or ScrollBar or TextBox||(!allowLauncher&&node is GridViewItem))return true;node=VisualTreeHelper.GetParent(node);}return false;}
    public static void AttachAny(FrameworkElement surface,Func<bool> enabled,Action begin,Action<double> update,Action<double,bool> finish)
        =>Track(surface,n=>enabled()&&!Interactive(n,surface,true),_=>begin(),(x,y)=>update(Math.Max(Math.Abs(x),Math.Abs(y))),(x,y,c)=>finish(0,c),recognize:(node,x,y)=>{
            while(node!=null&&!ReferenceEquals(node,surface)){
                if(node is ScrollViewer scroll){if(Math.Abs(x)>Math.Abs(y))return true;return y>0?scroll.VerticalOffset<=.5:scroll.VerticalOffset>=scroll.ScrollableHeight-.5;}
                node=VisualTreeHelper.GetParent(node);
            }
            return true;
        });
    public static void Attach(FrameworkElement surface,Func<bool> vertical,Func<int> sign,Func<bool> enabled,Action begin,Action<double> update,Action<double,bool> finish)
        =>Track(surface,n=>enabled()&&!Interactive(n,surface,true),_=>begin(),(x,y)=>update((vertical()?y:x)*sign()),(x,y,c)=>finish(0,c));
}
