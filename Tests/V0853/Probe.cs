using System.Runtime.InteropServices;
using System.Diagnostics;
using TouchAssistant.Native;
internal static class Probe {
 delegate bool EnumProc(nint h,nint p);
 [DllImport("user32")] static extern bool EnumWindows(EnumProc cb,nint p);
 [DllImport("user32")] static extern bool IsWindowVisible(nint h);
 [DllImport("user32")] static extern bool IsZoomed(nint h);
 [StructLayout(LayoutKind.Sequential)] struct Info {public uint Size;public Win32.RECT Title;[MarshalAs(UnmanagedType.ByValArray,SizeConst=6)]public uint[] States;[MarshalAs(UnmanagedType.ByValArray,SizeConst=6)]public Win32.RECT[] Rects;}
 [DllImport("user32",CharSet=CharSet.Unicode,SetLastError=true)] static extern nint SendMessageTimeout(nint h,uint m,nuint w,ref Info info,uint flags,uint timeout,out nuint result);
 [DllImport("user32",CharSet=CharSet.Unicode,SetLastError=true)] static extern nint SendMessageTimeout(nint h,uint m,nuint w,nint l,uint flags,uint timeout,out nuint result);
 [DllImport("dwmapi")] static extern int DwmGetWindowAttribute(nint h,int attr,out Win32.RECT rect,int size);
 static string R(Win32.RECT r)=>$"{r.Left},{r.Top},{r.Right},{r.Bottom}";
 public static int Run(){EnumWindows((h,unused)=>{if(!IsWindowVisible(h)||!IsZoomed(h))return true;Win32.GetWindowThreadProcessId(h,out var pid);var info=new Info{Size=(uint)Marshal.SizeOf<Info>(),States=new uint[6],Rects=new Win32.RECT[6]};var ok=SendMessageTimeout(h,0x33f,0,ref info,0x22,50,out _);var titleError=Marshal.GetLastWin32Error();var rect=info.Rects[5];var p=new Win32.POINT((rect.Left+rect.Right)/2,(rect.Top+rect.Bottom)/2);var hitOk=SendMessageTimeout(h,0x84,0,(nint)((uint)(ushort)p.X|((uint)(ushort)p.Y<<16)),0x22,50,out var hit);Win32.GetWindowRect(h,out var bounds);int dwm=DwmGetWindowAttribute(h,5,out var caption,16);Console.WriteLine($"{Process.GetProcessById((int)pid).ProcessName} hwnd={h:X} win={R(bounds)} titleOk={ok} error={titleError} state={info.States[5]:X} close={R(rect)} hitOk={hitOk} hit={hit} dwm={dwm:X} caption={R(caption)} accepted={CaptionTouchGuard.TryCloseBounds(h,out var accepted)} rect={R(accepted)}");return true;},0);return 0;}
}


