using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

// A click-through clone of the system arrow. Windows suppresses the real cursor
// during touch promotion; the touchpad keeps this overlay alive for the duration
// of a click/gesture (and briefly afterwards) so the user still gets pointer
// feedback even though the real cursor is hidden.
internal sealed class TouchpadCursor : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct CursorInfo { public int Size; public uint Flags; public nint Cursor; public Win32.POINT Position; }
    [DllImport("user32")] private static extern bool GetCursorInfo(ref CursorInfo info);
    [DllImport("user32",CharSet=CharSet.Unicode)] private static extern bool UnregisterClass(string name,nint module);
    private readonly nint handle;
    private readonly string cls="TouchToys.PadCursor."+Guid.NewGuid().ToString("N");
    private readonly Win32.WndProc callback;
    private readonly DispatcherQueueTimer timer;
    private bool visible,disposed,active;private Win32.POINT last;
    private long lingerUntil;
    public TouchpadCursor()
    {
        callback=(h,m,w,l)=>m==0x84?-1:Win32.DefWindowProc(h,m,w,l);
        var wc=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName=cls};Win32.RegisterClass(ref wc);
        handle=Win32.CreateWindowEx(0x080800A8,cls,"TT cursor",0x80000000,0,0,32,40,0,0,wc.hInstance,0);
        timer=DispatcherQueue.GetForCurrentThread().CreateTimer();timer.Interval=TimeSpan.FromMilliseconds(16);timer.Tick+=Tick;
        DesktopVisibility.Changed+=DesktopChanged;
    }
    public void SetActive(bool active)
    {
        if(disposed)return;
        this.active=active;lingerUntil=0;
        if(active){
            if(DesktopVisibility.Locked){timer.Stop();if(visible)Win32.ShowWindow(handle,0);visible=false;return;}
            Refresh();timer.Start();
        }else{timer.Stop();Win32.ShowWindow(handle,0);visible=false;}
    }
    public void Linger(int milliseconds)
    {
        if(disposed)return;SetActive(true);lingerUntil=Environment.TickCount64+Math.Max(0,milliseconds);
    }
    private void DesktopChanged()
    {
        if(disposed)return;
        if(DesktopVisibility.Locked){
            timer.Stop();if(visible)Win32.ShowWindow(handle,0);visible=false;return;
        }
        // DesktopVisibility may hide this HWND without updating our local cache.
        // Force a present even when the pointer position did not change.
        visible=false;
        if(!active){Win32.ShowWindow(handle,0);return;}
        Refresh();if(active)timer.Start();
    }
    private void Tick(DispatcherQueueTimer sender,object args)
    {
        if(disposed||!active)return;
        if(DesktopVisibility.Locked){DesktopChanged();return;}
        if(lingerUntil!=0&&Environment.TickCount64>=lingerUntil){SetActive(false);return;}
        Refresh();
    }
    private void Refresh(){if(disposed||!active)return;try{RefreshCore();}catch{Win32.ShowWindow(handle,0);visible=false;}}
    private void RefreshCore()
    {
        if(DesktopVisibility.Locked){if(visible)Win32.ShowWindow(handle,0);visible=false;return;}
        var info=new CursorInfo{Size=Marshal.SizeOf<CursorInfo>()};
        if(!GetCursorInfo(ref info)||(info.Flags&1)!=0){if(visible)Win32.ShowWindow(handle,0);visible=false;return;}
        if(visible&&info.Position.X==last.X&&info.Position.Y==last.Y)return;
        last=info.Position;Draw(last);Win32.ShowWindow(handle,4);visible=true;
    }
    private void Draw(Win32.POINT p)
    {
        using var icon=Icon.FromHandle(Win32.ArrowCursor);using var source=icon.ToBitmap();
        using var bitmap=new Bitmap(source.Width,source.Height,PixelFormat.Format32bppPArgb);
        using(var g=Graphics.FromImage(bitmap))g.DrawImageUnscaled(source,0,0);
        LayeredFrame.Present(handle,bitmap,p);
    }
    public void Dispose()
    {
        if(disposed)return;disposed=true;active=false;lingerUntil=0;
        DesktopVisibility.Changed-=DesktopChanged;
        timer.Stop();timer.Tick-=Tick;Win32.DestroyWindow(handle);UnregisterClass(cls,Win32.GetModuleHandle(null));
    }
}