using System;
using System.Runtime.InteropServices;
namespace TouchAssistant.Native;

// Opt native overlay HWNDs into the raw touch path as well as WM_POINTER.
internal static class TouchMessages
{
    [StructLayout(LayoutKind.Sequential)] private struct Contact { public int X,Y; public nint Source; public uint Id,Flags,Mask,Time; public nuint Extra; public uint Width,Height; }
    [DllImport("user32",SetLastError=true)] private static extern bool RegisterTouchWindow(nint h,uint flags);
    [DllImport("user32")] private static extern bool GetTouchInputInfo(nint handle,uint count,[Out]Contact[] contacts,int size);
    [DllImport("user32")] private static extern bool CloseTouchInputHandle(nint handle);
    // TWF_WANTPALM avoids the palm-rejection delay for compatibility top-corner swipes. The recipient filters flagged palm contacts.
    public static bool Register(nint h,bool immediate=false)=>RegisterTouchWindow(h,immediate?3u:1u);
    public static void Read(nuint w,nint l,Action<uint,uint,Win32.POINT> receive)
    {
        try{uint count=(uint)w&0xffff;if(count==0||count>256)return;var contacts=new Contact[count];if(!GetTouchInputInfo(l,count,contacts,Marshal.SizeOf<Contact>()))return;foreach(var contact in contacts)receive(contact.Id,contact.Flags,new(contact.X/100,contact.Y/100));}
        finally{CloseTouchInputHandle(l);}
    }
}
