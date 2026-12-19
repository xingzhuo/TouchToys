using System;
using System.Runtime.InteropServices;
namespace TouchAssistant.Native;

// Temporary, non-interactive host for sampling DWM's retained minimized frame.
// Scrolling cards use cached XAML Images; no native host follows moving cards.
internal sealed class DwmThumbnail : IDisposable
{
    [StructLayout(LayoutKind.Sequential)] private struct Properties {public uint Flags;public Win32.RECT Destination,Source;public byte Opacity;[MarshalAs(UnmanagedType.Bool)]public bool Visible;[MarshalAs(UnmanagedType.Bool)]public bool ClientOnly;}
    [DllImport("dwmapi")]private static extern int DwmRegisterThumbnail(nint destination,nint source,out nint thumbnail);
    [DllImport("dwmapi")]private static extern int DwmUpdateThumbnailProperties(nint thumbnail,ref Properties properties);
    [DllImport("dwmapi")]private static extern int DwmUnregisterThumbnail(nint thumbnail);
    [DllImport("user32")]private static extern bool SetLayeredWindowAttributes(nint window,uint key,byte alpha,uint flags);
    [DllImport("user32")]private static extern int SetWindowRgn(nint window,nint region,bool redraw);
    [DllImport("gdi32")]private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int width,int height);
    [DllImport("gdi32")]private static extern nint CreateRectRgn(int left,int top,int right,int bottom);
    [DllImport("gdi32")]private static extern int CombineRgn(nint result,nint first,nint second,int mode);
    [DllImport("gdi32")]private static extern nint GetStockObject(int index);
    private static readonly Win32.WndProc callback=(h,m,w,l)=>m==0x84?-1:Win32.DefWindowProc(h,m,w,l);
    private static bool registered;
    private nint window,thumbnail;
    private string? last;
    private DwmThumbnail(){}
    internal string Geometry{get{Win32.GetWindowRect(window,out var r);return $"{r.Left},{r.Top},{r.Width},{r.Height}; DPI={Win32.GetDpiForWindow(window)}; Key={last}";}}
    internal Win32.RECT Bounds{get{Win32.GetWindowRect(window,out var r);return r;}}
    internal nint Handle=>window;
    internal bool Retarget(nint source)
    {
        if(window==0||source==0||!Win32.IsWindow(source))return false;
        if(thumbnail!=0){
            nint previous=thumbnail;thumbnail=0;
            if(DwmUnregisterThumbnail(previous)<0){Win32.RecordGraphicsReleaseFailure();return false;}
        }
        int result=DwmRegisterThumbnail(window,source,out nint next);
        if(result!=0||next==0){
            if(next!=0&&DwmUnregisterThumbnail(next)<0)Win32.RecordGraphicsReleaseFailure();
            return false;
        }
        thumbnail=next;last=null;return true;
    }
    internal void PrepareOffscreen(int width,int height)
    {
        OverlayOrder.Remove(window);
        var properties=new Properties{Flags=1|4|8|16,Destination=new Win32.RECT{Right=width,Bottom=height},Opacity=255,Visible=true,ClientOnly=false};
        Marshal.ThrowExceptionForHR(DwmUpdateThumbnailProperties(thumbnail,ref properties));
        Win32.SetWindowPos(window,1,-30000,-30000,width,height,0x50);
    }
    [DllImport("dwmapi")]private static extern int DwmFlush();
    internal byte[] Snapshot()
    {
        DwmFlush();var r=Bounds;
        if(window==0||r.Width<=0||r.Height<=0||r.Width>2048||r.Height>2048)throw new InvalidOperationException("预览尺寸不可用。");
        using var frame=new System.Drawing.Bitmap(r.Width,r.Height);
        using(var graphics=System.Drawing.Graphics.FromImage(frame))graphics.CopyFromScreen(r.Left,r.Top,0,0,new System.Drawing.Size(r.Width,r.Height));
        double scale=Math.Min(1,480d/Math.Max(r.Width,r.Height));
        using var small=new System.Drawing.Bitmap(frame,new System.Drawing.Size(Math.Max(1,(int)(r.Width*scale)),Math.Max(1,(int)(r.Height*scale))));
        using var stream=new System.IO.MemoryStream();small.Save(stream,System.Drawing.Imaging.ImageFormat.Png);return stream.ToArray();
    }
    public static DwmThumbnail? Create(nint source,nint owner=default)
    {
        if(!registered){var cls=new Win32.WNDCLASS{lpfnWndProc=callback,hInstance=Win32.GetModuleHandle(null),hbrBackground=GetStockObject(4),lpszClassName="TouchAssistant.DwmPreview"};Win32.RegisterClass(ref cls);registered=true;}
        var result=new DwmThumbnail();result.window=Win32.CreateWindowEx(0x080800A8,"TouchAssistant.DwmPreview","",0x88000000,0,0,1,1,owner,0,Win32.GetModuleHandle(null),0);
        if(result.window==0||!result.Retarget(source)){result.Dispose();return null;}SetLayeredWindowAttributes(result.window,0,255,2);OverlayOrder.Register(result.window);return result;
    }
    public void Update(int x,int y,int width,int fullHeight,int captionHeight,Win32.RECT viewport,double opacity,int radius)
    {
        if(window==0)return;int height=fullHeight-captionHeight;
        if(width<=0||height<=0||x>=viewport.Right||y>=viewport.Bottom||x+width<=viewport.Left||y+height<=viewport.Top||opacity<=.001){Hide();return;}
        byte alpha=(byte)(255*Math.Clamp(opacity,0,1));string key=$"{x}:{y}:{width}:{height}:{viewport.Left}:{viewport.Top}:{viewport.Right}:{viewport.Bottom}:{alpha}:{radius}";if(last==key)return;last=key;
        var properties=new Properties{Flags=1|4|8|16,Destination=new Win32.RECT{Right=width,Bottom=fullHeight},Opacity=255,Visible=true,ClientOnly=false};DwmUpdateThumbnailProperties(thumbnail,ref properties);
        var rounded=CreateRoundRectRgn(0,0,width+1,fullHeight+1,radius*2,radius*2);var clip=CreateRectRgn(Math.Max(0,viewport.Left-x),Math.Max(0,viewport.Top-y),Math.Min(width,viewport.Right-x),Math.Min(height,viewport.Bottom-y));
        CombineRgn(rounded,rounded,clip,1);Win32.DeleteObject(clip);if(SetWindowRgn(window,rounded,false)==0)Win32.DeleteObject(rounded);
        SetLayeredWindowAttributes(window,0,alpha,2);Win32.SetWindowPos(window,-1,x,y,width,height,0x50);
    }
    public void Hide(){last=null;if(window!=0)Win32.ShowWindow(window,0);}
    public void Dispose(){if(thumbnail!=0){if(DwmUnregisterThumbnail(thumbnail)<0)Win32.RecordGraphicsReleaseFailure();thumbnail=0;}if(window!=0){OverlayOrder.Remove(window);Win32.DestroyWindow(window);window=0;}}
}
