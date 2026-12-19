using System.Runtime.InteropServices;
namespace TouchAssistant.Native {
    internal static class Win32 {
        internal static bool Fault;
        internal static void RecordGraphicsReleaseFailure()=>Fault=true;
        [StructLayout(LayoutKind.Sequential)] public struct SIZE {public int X,Y;}
        [StructLayout(LayoutKind.Sequential)] public struct RECT {public int Left,Top,Right,Bottom;public int Width=>Right-Left;public int Height=>Bottom-Top;}
        [DllImport("user32")] public static extern uint GetWindowThreadProcessId(nint hwnd,out uint process);
        [DllImport("user32")] public static extern nint GetAncestor(nint hwnd,uint flags);
        [DllImport("user32")] public static extern bool IsWindowVisible(nint hwnd);
    }
}
namespace TouchAssistant.Services { internal static class Diagnostics { internal static void Error(System.Exception e,string source)=>System.Console.Error.WriteLine(source+" "+e); } }
