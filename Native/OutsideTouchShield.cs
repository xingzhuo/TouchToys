using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

// Four native rectangles surround the panel. A full-desktop layered window with
// a region hole can still interfere with DWM's acrylic background sampling.
internal sealed class OutsideTouchShield : IDisposable
{
    [DllImport("user32")] private static extern int GetSystemMetrics(int index);
    [DllImport("user32")] private static extern bool SetLayeredWindowAttributes(nint h, uint color, byte alpha, uint flags);
    [DllImport("gdi32")] private static extern nint GetStockObject(int index);
    [StructLayout(LayoutKind.Sequential)] private struct InputSource { public int Device, Origin; }
    [DllImport("user32")] private static extern bool GetCurrentInputMessageSource(out InputSource source);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern bool UnregisterClass(string name, nint module);
    private readonly Win32.WndProc procedure;
    private readonly Action dismiss;
    private readonly nint panel;
    private readonly nint[] handles = new nint[4];
    private readonly string className;
    [DllImport("user32")] private static extern nuint SetTimer(nint h,nuint id,uint interval,nint callback);
    [DllImport("user32")] private static extern bool KillTimer(nint h,nuint id);
    private void HideAll(){foreach(var h in handles)if(h!=0)Win32.ShowWindow(h,0);}
    private volatile bool suspended, disposed;
    [DllImport("user32")]private static extern bool IsWindow(nint h);
    [DllImport("user32")]private static extern bool IsHungAppWindow(nint h);
    [DllImport("user32")]private static extern bool IsIconic(nint h);
    [DllImport("user32")]private static extern bool GetLayeredWindowAttributes(nint h,out uint color,out byte alpha,out uint flags);
    public OutsideTouchShield(nint panel, Action dismiss)
    {
        this.panel = panel; this.dismiss = dismiss; procedure = Procedure;
        className = "TouchAssistant.Dismiss." + Guid.NewGuid().ToString("N");
        var cls = new Win32.WNDCLASS { lpfnWndProc = procedure, hCursor = Win32.ArrowCursor, hInstance = Win32.GetModuleHandle(null), lpszClassName = className, hbrBackground = GetStockObject(4) }; Win32.RegisterClass(ref cls);
        for (int i = 0; i < handles.Length; i++)
        {
            handles[i] = Win32.CreateWindowEx(0x08080088, className, "TouchToys Dismiss", 0x80000000, 0, 0, 1, 1, 0, 0, cls.hInstance, 0);
            SetLayeredWindowAttributes(handles[i], 0, 1, 2); Win32.SuppressFeedback(handles[i]);
        }
        SetTimer(handles[0],1,250,0);Refresh(); OverlayOrder.Raise(panel);
    }
    public void SetSuspended(bool value) { suspended = value; Refresh(); }
    public void Refresh()
    {
        if(disposed)return;
        Win32.GetWindowThreadProcessId(panel,out var ownerProcess);
        if(!IsWindow(panel)||IsHungAppWindow(panel)||!InputDesktopState.CanInteract()||ownerProcess!=Environment.ProcessId||IsIconic(panel)||(GetLayeredWindowAttributes(panel,out _,out var alpha,out var flags)&&(flags&2)!=0&&alpha==0)){HideAll();return;}
        if(suspended||SystemStatusBadge.PowerMenuOpen||DesktopVisibility.Locked||!Win32.IsWindowVisible(panel)||!Win32.GetWindowRect(panel,out var rect)||rect.Width<=0||rect.Height<=0){HideAll();return;}
        int left = GetSystemMetrics(76), top = GetSystemMetrics(77), right = left + GetSystemMetrics(78), bottom = top + GetSystemMetrics(79);
        int l = Math.Clamp(rect.Left, left, right), r = Math.Clamp(rect.Right, left, right), t = Math.Clamp(rect.Top, top, bottom), b = Math.Clamp(rect.Bottom, top, bottom);
        if(l>=r||t>=b){HideAll();return;}
        Place(0, left, top, right - left, t - top);
        Place(1, left, b, right - left, bottom - b);
        Place(2, left, t, l - left, b - t);
        Place(3, r, t, right - r, b - t);
    }
    private void Place(int index, int x, int y, int width, int height)
    {
        nint handle = handles[index]; if (handle == 0) return;
        if (suspended || width <= 0 || height <= 0) Win32.ShowWindow(handle, 0);
        else Win32.SetWindowPos(handle, 0, x, y, width, height, 0x54);
    }
    private nint Procedure(nint h, uint msg, nuint wp, nint lp)
    {
        if(msg==0x113&&wp==1){try{Refresh();}catch(Exception error){suspended=true;HideAll();TouchAssistant.Services.Diagnostics.Error(error,"OutsideShield.Refresh");}return 0;}
        if (msg == 0x21) return 3;
        if (msg == 0x20) { Win32.SetCursor(Win32.ArrowCursor); return 1; }
        if (msg == 0x84 && GetCurrentInputMessageSource(out var source) && source.Device == 2) return -1;
        if (msg == 0x246 && Win32.GetPointerInfo((uint)wp & 0xffff, out var pointer) && pointer.pointerType is 2 or 3) { suspended=true;HideAll();dismiss(); return 0; }
        if (msg is 0x201 or 0x204) { suspended=true;HideAll();dismiss(); return 0; }
        return Win32.DefWindowProc(h, msg, wp, lp);
    }
    private bool releaseFault;
    internal bool StopForHostExit(){
        if(disposed)return !releaseFault;
        disposed=true;HideAll();
        if(handles[0]!=0)KillTimer(handles[0],1);
        for(int i=0;i<handles.Length;i++){if(handles[i]==0)continue;if(Win32.DestroyWindow(handles[i]))handles[i]=0;else releaseFault=true;}
        if(!UnregisterClass(className,Win32.GetModuleHandle(null)))releaseFault=true;
        return !releaseFault;
    }
    public void Dispose()=>StopForHostExit();
}
