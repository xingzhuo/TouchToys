using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal static class NativeBottomGesture
{
    [StructLayout(LayoutKind.Sequential)]
    private struct CopyData { internal nuint Id; internal int Size; internal nint Payload; }

    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    private static extern nint FindWindowW(string name, string? title);
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW")]
    private static extern nint BeginMessage(nint window, uint message, nuint sender, ref CopyData data, uint flags, uint timeout, out nuint result);
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW")]
    private static extern nint UpdateMessage(nint window, uint message, nuint phase, nint distance, uint flags, uint timeout, out nuint result);

    internal static nint Begin(Win32.POINT origin)
    {
        nint hwnd = FindWindowW("TouchToys.Native.ControlCenter", null);
        if(hwnd==0)return 0;
        int size=Marshal.SizeOf<Win32.POINT>();
        nint point=Marshal.AllocHGlobal(size);
        try {
            Marshal.StructureToPtr(origin,point,false);
            var data=new CopyData{Id=0x54544231,Size=size,Payload=point};
            return BeginMessage(hwnd,0x4a,0,ref data,0x22,150,out var accepted)!=0 && accepted==1 ? hwnd : 0;
        } finally { Marshal.FreeHGlobal(point); }
    }

    internal static bool Update(nint hwnd, EdgeSwipe swipe, bool cancel)
    {
        nuint phase=cancel||swipe.Phase==EdgePhase.Cancel ? 2u : swipe.Phase==EdgePhase.End ? 1u : 0u;
        int distance=(int)Math.Clamp(Math.Round(swipe.Distance*100),0,int.MaxValue);
        return UpdateMessage(hwnd,0x8003,phase,distance,0x22,150,out var accepted)!=0 && accepted==1;
    }
}