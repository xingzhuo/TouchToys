using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;
namespace TouchAssistant.Native;
// Shared read-only HID access, based on windows-tablet-button-customizer (MIT).
internal static class TabletHid
{
    [StructLayout(LayoutKind.Sequential)]struct Device{public nint Handle;public uint Type;}
    [StructLayout(LayoutKind.Sequential)]struct UsagePage{public ushort Usage,Page;}
    [DllImport("user32")]static extern uint GetRawInputDeviceList([Out]Device[]? devices,ref uint count,uint size);
    [DllImport("user32",CharSet=CharSet.Unicode)]static extern uint GetRawInputDeviceInfo(nint device,uint command,nint data,ref uint size);
    [DllImport("kernel32",CharSet=CharSet.Unicode,SetLastError=true)]static extern SafeFileHandle CreateFile(string path,uint access,uint share,nint security,uint creation,uint flags,nint template);
    [DllImport("hid")][return:MarshalAs(UnmanagedType.U1)]static extern bool HidD_GetPreparsedData(SafeFileHandle file,out nint data);
    [DllImport("hid")][return:MarshalAs(UnmanagedType.U1)]static extern bool HidD_FreePreparsedData(nint data);
    [DllImport("hid")]static extern int HidP_GetCaps(nint data,[Out]byte[] caps);
    [DllImport("hid")]static extern uint HidP_MaxUsageListLength(int type,ushort page,nint data);
    [DllImport("hid")]static extern int HidP_GetUsagesEx(int type,ushort collection,[Out]UsagePage[] usages,ref uint length,nint data,byte[] report,uint reportLength);
    const int Success=0x110000;
    private static int releaseFault;
    internal static bool ReleaseConfirmed=>System.Threading.Volatile.Read(ref releaseFault)==0;
    internal static string[] Scan()=>Scan(out _);
    internal static string[] Scan(out bool complete)
    {
        complete=false;
        uint count=0;uint size=(uint)Marshal.SizeOf<Device>();if(GetRawInputDeviceList(null,ref count,size)==uint.MaxValue||count>4096)return Array.Empty<string>();
        // A nonempty buffer also detects a device arriving after an empty count.
        var devices=new Device[Math.Max(1,count)];count=(uint)devices.Length;
        uint found=GetRawInputDeviceList(devices,ref count,size);if(found==uint.MaxValue||found>devices.Length)return Array.Empty<string>();
        complete=true;if(found==0)return Array.Empty<string>();
        var paths=new List<string>();nint info=Marshal.AllocHGlobal(32);
        try{for(int i=0;i<found;i++){
            if(devices[i].Type!=2)continue;Marshal.WriteInt32(info,32);uint bytes=32;
            if(GetRawInputDeviceInfo(devices[i].Handle,0x2000000b,info,ref bytes)==uint.MaxValue||bytes<24){complete=false;continue;}
            if(Marshal.ReadInt16(info,20)!=1||Marshal.ReadInt16(info,22)!=13)continue;
            uint chars=0;if(GetRawInputDeviceInfo(devices[i].Handle,0x20000007,0,ref chars)==uint.MaxValue||chars==0||chars>32768){complete=false;continue;}
            int capacity=(int)chars;
            nint name=Marshal.AllocHGlobal((capacity+1)*2);try{
                Marshal.WriteInt16(name,capacity*2,0);
                if(GetRawInputDeviceInfo(devices[i].Handle,0x20000007,name,ref chars)!=uint.MaxValue&&chars<=capacity&&Marshal.PtrToStringUni(name) is {Length:>0} path)paths.Add(path);
                else complete=false;
            }finally{Marshal.FreeHGlobal(name);}
        }}finally{Marshal.FreeHGlobal(info);}return paths.ToArray();
    }
    internal static async Task Read(string path,Action connected,Action<int> report,CancellationToken cancel)
    {
        using var handle=CreateFile(path,0x80000000,3,0,3,0x40000000,0);
        if(handle.IsInvalid)throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        if(!HidD_GetPreparsedData(handle,out var parsed))throw new IOException("HID descriptor unavailable");
        try{
            byte[] caps=new byte[64];if(HidP_GetCaps(parsed,caps)!=Success)throw new IOException("Invalid HID descriptor");
            int length=BitConverter.ToUInt16(caps,4);uint max=HidP_MaxUsageListLength(0,0,parsed);
            if(length<1||length>4096||max<1||max>1024)throw new IOException("Unsupported HID report");
            using var stream=new FileStream(handle,FileAccess.Read,length,true);byte[] bytes=new byte[length];var usages=new UsagePage[max];var states=new Dictionary<byte,int>();connected();
            while(!cancel.IsCancellationRequested){int read=await stream.ReadAsync(bytes.AsMemory(),cancel).ConfigureAwait(false);if(read==0)throw new IOException("HID disconnected");if(read!=length)continue;
                uint count=max;if(HidP_GetUsagesEx(0,0,usages,ref count,parsed,bytes,(uint)read)!=Success)continue;
                int mask=0;for(int i=0;i<count;i++){var u=usages[i];if(u.Page==1&&u.Usage==0x81)mask|=1;if(u.Page==12&&u.Usage==0xe9)mask|=2;if(u.Page==12&&u.Usage==0xea)mask|=4;}
                states[bytes[0]]=mask;mask=0;foreach(int value in states.Values)mask|=value;report(mask);
            }
        }finally{if(!HidD_FreePreparsedData(parsed))System.Threading.Interlocked.Exchange(ref releaseFault,1);}
    }
}
