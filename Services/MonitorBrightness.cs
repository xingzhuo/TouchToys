using System;
using System.Runtime.InteropServices;
namespace TouchAssistant.Services;
internal static class MonitorBrightness
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Point { public int X,Y; }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    private struct PhysicalMonitor {
        public nint Handle;
        [MarshalAs(UnmanagedType.ByValTStr,SizeConst=128)] public string Description;
    }
    [DllImport("user32.dll")] private static extern nint MonitorFromPoint(Point point,uint flags);
    [DllImport("dxva2.dll")] private static extern bool GetNumberOfPhysicalMonitorsFromHMONITOR(nint monitor,out uint count);
    [DllImport("dxva2.dll")] private static extern bool GetPhysicalMonitorsFromHMONITOR(nint monitor,uint count,[Out] PhysicalMonitor[] monitors);
    [DllImport("dxva2.dll")] private static extern bool DestroyPhysicalMonitors(uint count,[In] PhysicalMonitor[] monitors);
    [DllImport("dxva2.dll")] private static extern bool GetMonitorBrightness(nint monitor,out uint min,out uint current,out uint max);
    [DllImport("dxva2.dll")] private static extern bool SetMonitorBrightness(nint monitor,uint level);
    [DllImport("dxva2.dll",SetLastError=true)] private static extern bool GetVCPFeatureAndVCPFeatureReply(nint monitor,byte code,out int type,out uint current,out uint max);
    [DllImport("dxva2.dll",SetLastError=true)] private static extern bool SetVCPFeature(nint monitor,byte code,uint value);
    internal static double? Read()=>Access(null,()=>true);
    internal static bool Write(byte level,Func<bool> guard)=>Access(level,guard).HasValue;
    private static double? Access(byte? level,Func<bool> guard)
    {
        try {
            if(!guard())return null;
            var monitor=MonitorFromPoint(default,1);
            if(!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor,out uint count)||count==0||count>32)return null;
            var physical=new PhysicalMonitor[checked((int)count)];
            if(!GetPhysicalMonitorsFromHMONITOR(monitor,count,physical))return null;
            try {
                foreach(var item in physical){
                    if(!guard())return null;
                    bool high=GetMonitorBrightness(item.Handle,out uint min,out uint current,out uint max)&&max>min&&current>=min&&current<=max;
                    if(high){
                        if(!level.HasValue)return Math.Round(100.0*(current-min)/(max-min));
                        uint target=min+(uint)(((ulong)(max-min)*level.Value+50)/100);
                        if(!guard())return null;
                        if(SetMonitorBrightness(item.Handle,target))return level.Value;
                    }
                    if(!guard())return null;
                    if(GetVCPFeatureAndVCPFeatureReply(item.Handle,0x10,out _,out current,out max)&&max>0&&current<=max){
                        if(!level.HasValue)return Math.Round(100.0*current/max);
                        if(guard()&&SetVCPFeature(item.Handle,0x10,(uint)(((ulong)max*level.Value+50)/100)))return level.Value;
                    }
                }
                return null;
            } finally { DestroyPhysicalMonitors(count,physical); }
        } catch { return null; }
    }
}
