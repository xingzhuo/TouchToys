using System.Runtime.InteropServices;
using TouchAssistant.Native;

namespace TouchAssistant.Native;

// Immutable identity guard for a window whose preview is captured once into a
// XAML Image. This deliberately contains no DWM thumbnail or presentation HWND.
internal readonly record struct WindowPreviewIdentity(nint Handle,uint Thread,uint Process)
{
    [DllImport("user32")] private static extern bool GetWindowDisplayAffinity(nint window,out uint affinity);
    [DllImport("dwmapi")] private static extern int DwmGetWindowAttribute(nint window,uint attribute,out int value,int bytes);

    internal static WindowPreviewIdentity Capture(nint handle)
    {
        uint thread=Win32.GetWindowThreadProcessId(handle,out uint pid);
        return new(handle,thread,pid);
    }

    internal bool Current=>Handle!=0&&Thread!=0&&Process!=0&&
        Win32.GetWindowThreadProcessId(Handle,out uint pid)==Thread&&pid==Process;

    internal bool Protected=>GetWindowDisplayAffinity(Handle,out uint affinity)&&affinity!=0;

    internal bool Available=>Current&&Win32.IsWindowVisible(Handle)&&!Protected&&
        (DwmGetWindowAttribute(Handle,14,out int cloaked,4)!=0||cloaked==0);
}