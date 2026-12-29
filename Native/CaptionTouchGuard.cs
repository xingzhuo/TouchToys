using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Models;
namespace TouchAssistant.Native;

// Reserve one close-button-sized area at the maximized monitor's top right.
// Use monitor DPI, not the target app's DPI (legacy apps may report 96).
// Mouse clicks use the target's normal close command.
internal sealed class CaptionTouchGuard : IDisposable
{
    private static nint inputWindow;
    internal static bool IsInputWindow(nint window)=>window!=0&&window==System.Threading.Volatile.Read(ref inputWindow);
    public event Action<uint,nuint,nint>? PointerInput;
    [StructLayout(LayoutKind.Sequential)] private struct InputSource {public int Device,Origin;}
    [DllImport("user32")] private static extern bool GetCurrentInputMessageSource(out InputSource source);
    [DllImport("user32")] private static extern nint GetMessageExtraInfo();
    [DllImport("user32")] private static extern bool IsZoomed(nint h);
    [DllImport("user32")] private static extern bool IsWindow(nint h);
    [DllImport("user32")] private static extern bool SetLayeredWindowAttributes(nint h,uint key,byte alpha,uint flags);
    [DllImport("gdi32")] private static extern nint GetStockObject(int index);
    [DllImport("user32")] private static extern nint MonitorFromWindow(nint window,uint flags);
    [DllImport("user32",CharSet=CharSet.Unicode)] private static extern bool PostMessage(nint h,uint message,nuint w,nint l);
    [DllImport("user32")] private static extern nint GetCapture();

    private readonly SettingsStore store;private readonly Win32.WndProc callback;private IDisposable? geometrySubscription;
    private readonly IDisposable foregroundSubscription;
    private readonly nint handle;private nint target,pressedTarget;private uint pressedPid,pressedThread;private Win32.RECT closeBounds;private bool disposed;
    public CaptionTouchGuard(SettingsStore settings){
        store=settings;callback=Procedure;
        var cls=new Win32.WNDCLASS{hInstance=Win32.GetModuleHandle(null),lpfnWndProc=callback,hCursor=Win32.ArrowCursor,lpszClassName="TouchAssistant.CaptionGuard",hbrBackground=GetStockObject(0)};Win32.RegisterClass(ref cls);
        handle=Win32.CreateWindowEx(0x08080088,cls.lpszClassName,"TouchToys Close Button Touch Guard",0x80000000,0,0,1,1,0,0,cls.hInstance,0);
        System.Threading.Volatile.Write(ref inputWindow,handle);
        SetLayeredWindowAttributes(handle,0,1,2);Win32.SuppressFeedback(handle);

        foregroundSubscription=ForegroundEvents.Subscribe(h=>{
            if(disposed||h==handle||!store.Value.CloseGuardEnabled)return;
            Update();
        });

        // Subscribe to coalesced external top-level geometry only while enabled.
        store.Changed+=Update;DesktopVisibility.Changed+=Update;TabletRuntime.Changed+=Update;Update();
    }
    private static nint Position(Win32.POINT point)=>(nint)((uint)(ushort)point.X|((uint)(ushort)point.Y<<16));
    private static bool Contains(Win32.RECT r,Win32.POINT p)=>p.X>=r.Left&&p.X<r.Right&&p.Y>=r.Top&&p.Y<r.Bottom;
    internal static bool TryCloseBounds(nint window,out Win32.RECT rect){
        rect=default;if(window==0||!IsWindow(window)||!IsZoomed(window))return false;
        var monitor=MonitorFromWindow(window,2);var info=new Win32.MONITORINFO{cbSize=Marshal.SizeOf<Win32.MONITORINFO>()};
        if(monitor==0||!Win32.GetMonitorInfo(monitor,ref info))return false;
        Win32.GetDpiForMonitor(monitor,0,out uint dpi,out _);
        rect=FixedBounds(info.rcWork,dpi);
        return rect.Width>0&&rect.Height>0;
    }
    internal static Win32.RECT FixedBounds(Win32.RECT work,uint dpi){
        if(work.Width<=0||work.Height<=0)return default;
        double scale=(dpi==0?96:dpi)/96d;
        int width=(int)Math.Round(46*scale,MidpointRounding.AwayFromZero);
        int height=(int)Math.Round(32*scale,MidpointRounding.AwayFromZero);
        return new(){Left=Math.Max(work.Left,work.Right-width),Top=work.Top,Right=work.Right,Bottom=Math.Min(work.Bottom,work.Top+height)};
    }
    private void CancelMouse(){pressedTarget=0;pressedPid=pressedThread=0;Win32.ReleaseOwnedCapture(handle);}
    private void Hide(){CancelMouse();DesktopVisibility.ForgetWindow(handle);target=0;if(Win32.IsWindowVisible(handle))Win32.ShowWindow(handle,0);}
    private void Update(){
        if(disposed||handle==0)return;
        if(!store.Value.CloseGuardEnabled||DesktopVisibility.Locked||TabletRuntime.InputPaused){geometrySubscription?.Dispose();geometrySubscription=null;Hide();return;}
        geometrySubscription??=WindowChangeEvents.Subscribe(WindowChangeEvents.Change.Geometry,Update);var foreground=Win32.GetForegroundWindow();
        if(!TryCloseBounds(foreground,out var rect)){Hide();return;}
        bool moved=target!=foreground||rect.Left!=closeBounds.Left||rect.Top!=closeBounds.Top||rect.Right!=closeBounds.Right||rect.Bottom!=closeBounds.Bottom;
        if(!moved&&Win32.IsWindowVisible(handle))return;
        if(moved)CancelMouse();
        target=foreground;closeBounds=rect;Win32.SetWindowPos(handle,-1,rect.Left,rect.Top,rect.Width,rect.Height,0x50);
    }
    private static bool RealMouse(){
        if(((ulong)GetMessageExtraInfo().ToInt64()&0xffffff00UL)==0xff515700UL)return false;
        return !GetCurrentInputMessageSource(out var source)||source.Device is 0 or 2;
    }
    private nint Procedure(nint h,uint message,nuint w,nint l){
        if(disposed)return Win32.DefWindowProc(h,message,w,l);
        if(message is 0x7e or 0x1a or 0x2e0)Update();
        if(message==0x240){TouchMessages.Read(w,l,(_,_,_)=>{});return 0;}
        if(DesktopVisibility.Locked||TabletRuntime.InputPaused||!store.Value.CloseGuardEnabled){CancelMouse();return Win32.DefWindowProc(h,message,w,l);}
        if(message==0x21)return 3;
        if(message==0x20){Win32.SetCursor(Win32.ArrowCursor);return 1;}
        if(message is 0x245 or 0x246 or 0x247 or 0x24c){
            if(message==0x24c){PointerInput?.Invoke(message,w,l);return 0;}
            if(Win32.GetPointerInfo((uint)w&0xffff,out var pointer)&&pointer.pointerType is 2 or 3){CancelMouse();PointerInput?.Invoke(message,w,l);return 0;}
        }
        if(message==0x201||message==0x203){
            if(RealMouse()&&target!=0&&InputDesktopState.CanInteract()&&Win32.GetForegroundWindow()==target&&Win32.GetCursorPos(out var point)&&Contains(closeBounds,point)){uint thread=Win32.GetWindowThreadProcessId(target,out uint pid);if(thread!=0&&pid!=0&&Win32.TryCapture(handle)){pressedTarget=target;pressedPid=pid;pressedThread=thread;}}return 0;
        }
        if(message==0x202){
            var pressed=pressedTarget;Win32.POINT point=default;bool close=GetCapture()==handle&&RealMouse()&&pressed!=0&&pressed==target&&Win32.GetForegroundWindow()==pressed&&Win32.GetCursorPos(out point)&&Contains(closeBounds,point);
            uint thread=Win32.GetWindowThreadProcessId(pressed,out uint pid);close=close&&thread!=0&&thread==pressedThread&&pid==pressedPid;CancelMouse();if(close&&InputDesktopState.CanInteract()&&Win32.GetForegroundWindow()==pressed&&TryCloseBounds(pressed,out var current)&&Contains(current,point))PostMessage(pressed,0x112,0xF060,0);return 0;
        }
        if(message==0x205){if(RealMouse()&&target!=0&&InputDesktopState.CanInteract()&&Win32.GetForegroundWindow()==target&&Win32.GetCursorPos(out var point)&&TryCloseBounds(target,out var current)&&Contains(current,point))PostMessage(target,0x112,0xF090,Position(point));return 0;}
        if(message is 0x215 or 0x1F)CancelMouse();
        return Win32.DefWindowProc(h,message,w,l);
    }
    public void Dispose(){if(disposed)return;disposed=true;if(IsInputWindow(handle))System.Threading.Volatile.Write(ref inputWindow,0);store.Changed-=Update;DesktopVisibility.Changed-=Update;TabletRuntime.Changed-=Update;geometrySubscription?.Dispose();geometrySubscription=null;CancelMouse();DesktopVisibility.ForgetWindow(handle);PointerInput=null;foregroundSubscription.Dispose();Win32.DestroyWindow(handle);}
}

