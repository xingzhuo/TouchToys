using System;
using System.Drawing;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
namespace TouchAssistant.Native;
internal sealed class WheelBackdrop:IDisposable
{
    [StructLayout(LayoutKind.Sequential)]private struct Paint {public nint Dc;public int Erase;public Win32.RECT Rect;public int Restore,Update;[MarshalAs(UnmanagedType.ByValArray,SizeConst=32)]public byte[] Reserved;}
    [DllImport("user32")]private static extern nint BeginPaint(nint h,out Paint p);
    [DllImport("user32")]private static extern bool EndPaint(nint h,ref Paint p);
    [DllImport("user32")]private static extern bool InvalidateRect(nint h,nint rect,bool erase);
    [DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint h,uint color,byte alpha,uint flags);
    [DllImport("gdi32")]private static extern nint GetStockObject(int index);
    [DllImport("user32",CharSet=CharSet.Unicode)]private static extern bool UnregisterClass(string name,nint module);
    private readonly string windowClass="TouchToys.WheelBackdrop."+Guid.NewGuid().ToString("N");private bool disposed;
    private readonly nint handle;private readonly Win32.WndProc callback;private readonly OverlayTimer clock;
    internal bool IsPresented=>!disposed&&visible&&Win32.IsWindowVisible(handle);
    private Win32.RECT bounds;private double scale;private bool showClock,visible;private string time="";
    public WheelBackdrop(){callback=Procedure;var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),lpszClassName=windowClass,hbrBackground=GetStockObject(4)};Win32.RegisterClass(ref cls);handle=Win32.CreateWindowEx(0x080800A8,cls.lpszClassName,"",0x80000000,0,0,1,1,0,0,cls.hInstance,0);clock=new OverlayTimer(DispatcherQueue.GetForCurrentThread());clock.IsRepeating=false;clock.Tick+=(_,_)=>RefreshClock();}
    private void RefreshClock(){if(disposed||!visible||!showClock)return;var now=DateTime.Now;var next=now.ToString("HH:mm");if(next!=time){time=next;InvalidateRect(handle,0,false);}clock.Stop();clock.Interval=TimeSpan.FromTicks(TimeSpan.TicksPerMinute-now.Ticks%TimeSpan.TicksPerMinute);clock.Start();}
    public void Update(nint panel,Win32.POINT origin,double progress,bool clockEnabled)
    {
        if(disposed)return;
        if(progress<=0){if(visible)Win32.ShowWindow(handle,0);visible=false;clock.Stop();return;}
        var next=Win32.Monitor(origin).rcMonitor;bool repaint=!visible||showClock!=clockEnabled||next.Left!=bounds.Left||next.Top!=bounds.Top||next.Width!=bounds.Width||next.Height!=bounds.Height;
        bounds=next;scale=Win32.Scale(origin);showClock=clockEnabled;visible=true;
        SetLayeredWindowAttributes(handle,0,(byte)(Math.Clamp(progress,0,1)*192),2);
        if(repaint)Win32.SetWindowPos(handle,panel,bounds.Left,bounds.Top,bounds.Width,bounds.Height,0x50);
        if(repaint)InvalidateRect(handle,0,true);if(showClock){if(!clock.IsRunning)RefreshClock();}else clock.Stop();
    }
    private nint Procedure(nint h,uint msg,nuint w,nint l)
    {
        if(disposed)return Win32.DefWindowProc(h,msg,w,l);
        if(msg==0x84)return -1;if(msg==0x21)return 3;if(msg==0x1E){time="";RefreshClock();return 0;}
        if(msg==0xF){var dc=BeginPaint(h,out var paint);try{using var g=Graphics.FromHdc(dc);g.Clear(Color.Black);if(showClock){g.ScaleTransform((float)scale,(float)scale);float width=(float)(bounds.Width/scale),top=(float)(bounds.Height/scale*.10);using var font=new Font("Segoe UI",54,GraphicsUnit.Pixel);using var date=new Font("Microsoft YaHei UI",18,GraphicsUnit.Pixel);using var format=new StringFormat{Alignment=StringAlignment.Center};g.DrawString(DateTime.Now.ToString("HH:mm"),font,Brushes.White,new RectangleF(0,top,width,78),format);g.DrawString(DateTime.Now.ToString("yyyy年 M月 d日 dddd"),date,Brushes.White,new RectangleF(0,top+82,width,36),format);}}finally{EndPaint(h,ref paint);}return 0;}
        return Win32.DefWindowProc(h,msg,w,l);
    }
    public void Dispose(){if(disposed)return;disposed=true;visible=false;clock.Dispose();Win32.ShowWindow(handle,0);Win32.DestroyWindow(handle);UnregisterClass(windowClass,Win32.GetModuleHandle(null));}
}
