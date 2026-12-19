using System;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
namespace TouchAssistant.Services;
internal static class ClockLauncher
{
    const string ClockId="Microsoft.WindowsAlarms_8wekyb3d8bbwe!App";
    [ComImport,Guid("2E941141-7F97-4756-BA1D-9DECDE894A3D"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]interface IActivationManager{
        [PreserveSig]int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)]string id,[MarshalAs(UnmanagedType.LPWStr)]string arguments,uint options,out uint processId);
    }
    internal static async Task<bool> OpenAsync()
    {
        object? activation=null;
        try{
            activation=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C"))!);
            int result=((IActivationManager)activation!).ActivateApplication(ClockId,"",0,out uint pid);
            Diagnostics.Event("Clock",$"Activation AUMID={ClockId}; HRESULT=0x{result:X8}; PID={pid}");
            if(result>=0)return true;
        }catch(Exception error){Diagnostics.Error(error,"Clock.ActivationManager");}
        finally{if(activation!=null&&Marshal.IsComObject(activation))Marshal.ReleaseComObject(activation);}        try{
            var manager=new Windows.Management.Deployment.PackageManager();
            foreach(var package in manager.FindPackagesForUser("")){
                if(!string.Equals(package.Id.Name,"Microsoft.WindowsAlarms",StringComparison.OrdinalIgnoreCase))continue;
                var entries=await package.GetAppListEntriesAsync();
                foreach(var entry in entries){if(!string.Equals(entry.AppUserModelId,ClockId,StringComparison.OrdinalIgnoreCase))continue;try{if(await entry.LaunchAsync()){Diagnostics.Event("Clock","AppListEntry activated "+entry.AppUserModelId);return true;}}catch(Exception error){Diagnostics.Error(error,"Clock.AppListEntry");}}
            }
        }catch(Exception error){Diagnostics.Error(error,"Clock.PackageEnumeration");}
        try{
            using var registration=Microsoft.Win32.Registry.ClassesRoot.OpenSubKey("ms-clock");
            if(registration!=null){System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("ms-clock:"){UseShellExecute=true});Diagnostics.Event("Clock","Registered ms-clock protocol handed to Windows Shell");return true;}
        }catch(Exception error){Diagnostics.Error(error,"Clock.Protocol");}
        try{
            // Use the verified built-in AUMID, never a localized display name or an empty shell target.
            System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows),"explorer.exe")){Arguments="shell:AppsFolder\\"+ClockId,UseShellExecute=false});
            Diagnostics.Event("Clock","Verified Clock AUMID handed to Explorer activation broker");return true;
        }catch(Exception error){Diagnostics.Error(error,"Clock.ExplorerActivation");}
        App.CurrentApp.Report("未能打开 Windows 时钟，请确认已安装并可从开始菜单打开。");return false;
    }
}
