using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using TouchAssistant.Native;
namespace TouchAssistant.Services;
internal static class SystemPowerActions
{
    [DllImport("powrprof",SetLastError=true)][return:MarshalAs(UnmanagedType.U1)]static extern bool SetSuspendState([MarshalAs(UnmanagedType.U1)]bool hibernate,[MarshalAs(UnmanagedType.U1)]bool force,[MarshalAs(UnmanagedType.U1)]bool disableWake);
    [DllImport("powrprof")][return:MarshalAs(UnmanagedType.U1)]internal static extern bool IsPwrSuspendAllowed();
    [DllImport("powrprof")][return:MarshalAs(UnmanagedType.U1)]internal static extern bool IsPwrHibernateAllowed();
    [StructLayout(LayoutKind.Sequential)]struct Privilege { public uint Count,Low;public int High;public uint Attributes; }
    [DllImport("advapi32",SetLastError=true)]static extern bool OpenProcessToken(nint process,uint access,out nint token);
    [DllImport("advapi32",CharSet=CharSet.Unicode,SetLastError=true)]static extern bool LookupPrivilegeValue(string? system,string name,out long luid);
    [DllImport("advapi32",SetLastError=true)]static extern bool AdjustTokenPrivileges(nint token,bool disable,ref Privilege next,int size,out Privilege previous,out int required);
    [DllImport("kernel32")]static extern bool CloseHandle(nint handle);
    private static void Suspend(bool hibernate){
        using var process=Process.GetCurrentProcess();if(!OpenProcessToken(process.Handle,0x28,out var token))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        Privilege previous=default;bool changed=false;
        try{if(!LookupPrivilegeValue(null,"SeShutdownPrivilege",out long luid))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());var requested=new Privilege{Count=1,Low=(uint)luid,High=(int)(luid>>32),Attributes=2};
            bool success=AdjustTokenPrivileges(token,false,ref requested,Marshal.SizeOf<Privilege>(),out previous,out _);int error=Marshal.GetLastWin32Error();if(!success||error!=0)throw new System.ComponentModel.Win32Exception(error);changed=true;
            if(!SetSuspendState(hibernate,false,false))throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        }finally{if(changed)AdjustTokenPrivileges(token,false,ref previous,0,out _,out _);CloseHandle(token);}
    }
    internal static void Execute(string action)
    {
        try{
            if(action=="锁定"){if(!Win32.LockWorkStation())throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());return;}
            if(action is "睡眠" or "休眠"){Suspend(action=="休眠");return;}
            if(action is not ("关机" or "重启"))return;
            // Do not force-close applications or discard unsaved work.
            var info=new ProcessStartInfo(System.IO.Path.Combine(Environment.SystemDirectory,"shutdown.exe")){UseShellExecute=false,CreateNoWindow=true};info.ArgumentList.Add(action=="关机"?"/s":"/r");info.ArgumentList.Add("/t");info.ArgumentList.Add("0");Process.Start(info)?.Dispose();
        }catch(Exception error){Diagnostics.Error(error,"StatusBadge.Power");App.CurrentApp.Report(Localization.T("无法执行电源操作：{0}",error.Message));}
    }
}
