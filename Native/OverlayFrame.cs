using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;

namespace TouchAssistant.Native;

// Preserve DWM's composition frame while making the complete rectangle client area.
internal static class OverlayFrame
{
    private delegate nint Subclass(nint hwnd, uint message, nuint wp, nint lp, nuint id, nuint data);
    private static readonly Subclass callback = Procedure;
    [DllImport("comctl32")] private static extern bool SetWindowSubclass(nint hwnd, Subclass callback, nuint id, nuint data);
    [DllImport("comctl32")] private static extern bool RemoveWindowSubclass(nint hwnd, Subclass callback, nuint id);
    [DllImport("comctl32")] private static extern nint DefSubclassProc(nint hwnd, uint message, nuint wp, nint lp);
    [DllImport("dwmapi")] private static extern int DwmSetWindowAttribute(nint h,uint attribute,ref uint value,uint size);
    [DllImport("gdi32")] private static extern nint CreateRoundRectRgn(int left,int top,int right,int bottom,int ellipseWidth,int ellipseHeight);
    [DllImport("user32")] private static extern int SetWindowRgn(nint h,nint region,bool redraw);
    public static void Attach(Window window)
    {
        nint handle = WinRT.Interop.WindowNative.GetWindowHandle(window);
        SetWindowSubclass(handle, callback, 403, 0);
        window.Closed += (_, _) => RemoveWindowSubclass(handle, callback, 403);
    }
    private static nint Procedure(nint hwnd, uint message, nuint wp, nint lp, nuint id, nuint data)
    {
        if (message == 0x83 || message == 0x85) return 0; // WM_NCCALCSIZE / WM_NCPAINT
        nint result = DefSubclassProc(hwnd, message, wp, lp);
        if(message==5 && Win32.GetWindowRect(hwnd,out var box) && box.Width>0&&box.Height>0)
        {
            // Windows App SDK may leave a one-physical-pixel host-frame highlight
            // even with DWMWA_COLOR_NONE. Clip that host row, not XAML content.
            int radius=(int)(16*Win32.GetDpiForWindow(hwnd)/96d);
            nint region=CreateRoundRectRgn(0,1,box.Width+1,box.Height+1,radius,radius);
            if(SetWindowRgn(hwnd,region,true)==0)Win32.DeleteObject(region);
        }
        if(message is 0x86 or 0x31a) { uint none=0xfffffffe;DwmSetWindowAttribute(hwnd,34,ref none,4); }
        if (message == 0x84 && result.ToInt64() is >= 10 and <= 17) return 1;
        return result;
    }
}
