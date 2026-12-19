using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal static class NativeStageGesture
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Packet {
        internal int Token, Phase, Edge, X, Y;
        internal double Distance, Velocity;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct CopyData { internal nuint Id; internal int Size; internal nint Payload; }

    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    private static extern nint FindWindowW(string name,string? title);
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW")]
    private static extern nint Send(nint hwnd,uint msg,nuint wp,ref CopyData data,uint flags,uint timeout,out nuint accepted);

    internal static nint FindResident() => FindWindowW("TouchToys.Native.ControlCenter",null);

    internal static unsafe bool Forward(nint hwnd,int token,EdgeSwipe swipe,bool cancel=false,bool overview=false)
    {
        var packet = new Packet { Token=token, Phase=cancel ? 3 : (int)swipe.Phase,
            Edge=(int)swipe.Kind, X=swipe.Origin.X, Y=swipe.Origin.Y,
            Distance=swipe.Distance, Velocity=swipe.Velocity };
        var data = new CopyData { Id=overview ? 0x54544f31u : 0x54545331u, Size=sizeof(Packet), Payload=(nint)(&packet) };
        return Send(hwnd,0x4a,0,ref data,0x22,200,out var accepted)!=0 && accepted==1;
    }
}