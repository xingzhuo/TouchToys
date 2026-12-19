using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
namespace TouchAssistant.Native;

// Used only by the explicitly requested --touch-smoke isolated UI test.
internal static class TouchSmoke
{
    [StructLayout(LayoutKind.Sequential)] private struct Touch { public Win32.POINTER_INFO Pointer; public uint Flags,Mask; public Win32.RECT Contact,RawContact; public uint Orientation,Pressure; }
    [DllImport("user32",SetLastError=true)] private static extern bool InitializeTouchInjection(uint count,uint mode);
    [DllImport("user32",SetLastError=true)] private static extern bool InjectTouchInput(uint count,[In] Touch[] contacts);
    [DllImport("user32")] private static extern int GetSystemMetrics(int index);
    private static bool initialized;
    internal static async Task DrawShape(Win32.POINT start,int fingers,double dpi,bool mixed=false)
    {
        if(!initialized){if(!InitializeTouchInjection(10,3))throw new Win32Exception(Marshal.GetLastWin32Error());initialized=true;}
        int dx=0,dy=0;
        void Send(uint flags){var contacts=new Touch[fingers];for(int i=0;i<fingers;i++){var p=new Win32.POINT(start.X+(int)((i*26+(mixed&&i==0?0:dx))*dpi),start.Y+(int)((mixed&&i==0?0:dy)*dpi));contacts[i]=new(){Pointer=new(){pointerType=2,pointerId=(uint)(i+1),pointerFlags=flags,ptPixelLocation=p},Mask=1,Contact=new(){Left=p.X-2,Right=p.X+2,Top=p.Y-2,Bottom=p.Y+2}};}for(int attempt=0;attempt<4;attempt++){if(InjectTouchInput((uint)fingers,contacts))return;int error=Marshal.GetLastWin32Error();if(error!=21||attempt==3)throw new Win32Exception(error);System.Threading.Thread.Sleep(1);}}
        Send(0x10006);
        try{await Task.Delay(40);for(int step=1;step<=20;step++){dy=Math.Min(step*8,80);dx=Math.Max(0,(step-10)*8);Send(0x20006);await Task.Delay(16);}Send(0x40000);}
        catch{try{Send(0x48000);}catch{}throw;}
        await Task.Delay(200);
    }
    internal static async Task MultiFingerFixture(int x,int y)
    {
        if(!InitializeTouchInjection(10,3))throw new Win32Exception(Marshal.GetLastWin32Error());
        for(int fingers=2;fingers<=4;fingers++){
            Touch[] contacts=new Touch[fingers];
            void SendFrame(int dx,uint flags){for(int i=0;i<fingers;i++){var point=new Win32.POINT(x+i*35+dx,y);contacts[i]=new(){Pointer=new(){pointerType=2,pointerId=(uint)(i+1),pointerFlags=flags,ptPixelLocation=point},Mask=1,Contact=new(){Left=point.X-2,Top=point.Y-2,Right=point.X+2,Bottom=point.Y+2}};}for(int tries=0;tries<4;tries++){if(InjectTouchInput((uint)fingers,contacts))return;int error=Marshal.GetLastWin32Error();if(error!=21||tries==3)throw new Win32Exception(error);System.Threading.Thread.Sleep(1);}}
            SendFrame(0,0x10006);
            try{await Task.Delay(60);for(int step=1;step<=20;step++){SendFrame(step*4,0x20006);await Task.Delay(12);}for(int step=0;step<12;step++){SendFrame(80,0x20006);await Task.Delay(50);}SendFrame(80,0x40000);}
            catch{try{SendFrame(80,0x48000);}catch{}throw;}
            await Task.Delay(150);
        }
    }
    public static async Task Swipe(Win32.POINT start,Win32.POINT end,int holdMilliseconds=0)
    {
        if(!initialized){if(!InitializeTouchInjection(10,3))throw new Win32Exception(Marshal.GetLastWin32Error());initialized=true;}
        int desktopLeft=GetSystemMetrics(76),desktopTop=GetSystemMetrics(77),desktopRight=desktopLeft+GetSystemMetrics(78),desktopBottom=desktopTop+GetSystemMetrics(79);
        void Send(Win32.POINT point,uint flags){var touch=new Touch{Pointer=new Win32.POINTER_INFO{pointerType=2,pointerId=0,pointerFlags=flags,ptPixelLocation=point},Mask=7,Orientation=90,Pressure=32000,Contact=new Win32.RECT{Left=Math.Max(desktopLeft,point.X-2),Top=Math.Max(desktopTop,point.Y-2),Right=Math.Min(desktopRight,point.X+2),Bottom=Math.Min(desktopBottom,point.Y+2)}};if(!InjectTouchInput(1,new[]{touch}))throw new Win32Exception(Marshal.GetLastWin32Error(),$"Touch ({point.X},{point.Y}), flags={flags:X}, virtual desktop=({GetSystemMetrics(76)},{GetSystemMetrics(77)},{GetSystemMetrics(78)},{GetSystemMetrics(79)}), size={Marshal.SizeOf<Touch>()}");}
        var current=start;Send(start,0x10000|2|4);
        try{await Task.Delay(40);for(int t=0;t<holdMilliseconds;t+=40){Send(current,0x20006);await Task.Delay(40);}for(int i=1;i<=18;i++){current=new(start.X+(end.X-start.X)*i/18,start.Y+(end.Y-start.Y)*i/18);Send(current,0x20000|2|4);await Task.Delay(16);}Send(current,0x40000);}
        catch{try{Send(current,0x40000|0x8000);}catch{}throw;}
        await Task.Delay(300);
    }
}

