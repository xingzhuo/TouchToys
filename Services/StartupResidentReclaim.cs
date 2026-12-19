using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace TouchAssistant.Services;

internal static class StartupResidentReclaim
{
    private const string InstanceGuard=@"Local\TouchAssistant.3B00E537";
    private const string CoreGuard=@"Local\TouchToys.Core.Supervisor.v1";
    private const string TransferGuard=@"Local\TouchToys.DetachedResidentAdmission.v1";
    private const string ProductionFamily="8CA9F71E.TouchToys_pjecw6hemym0y";
    private const uint Query=0x1000, Synchronize=0x00100000, Terminate=0x0001, TokenQuery=0x0008;
    private const uint WaitObject=0, WaitTimeout=258;

    [StructLayout(LayoutKind.Sequential)]
    internal readonly record struct Owner(nint Process,nint Thread);
    private delegate bool EnumWindow(nint hwnd,nint data);
    [DllImport("ntdll.dll")] private static extern int NtQueryMutant(SafeWaitHandle mutant,int informationClass,out Owner owner,int size,out int returned);
    [DllImport("kernel32.dll",SetLastError=true,CharSet=CharSet.Unicode)] private static extern SafeWaitHandle OpenMutexW(uint access,bool inherit,string name);
    [DllImport("kernel32.dll",SetLastError=true)] private static extern SafeProcessHandle OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32.dll")] private static extern uint GetProcessId(SafeProcessHandle process);
    [DllImport("kernel32.dll")] private static extern bool GetProcessTimes(SafeProcessHandle process,out long created,out long exited,out long kernel,out long user);
    [DllImport("kernel32.dll")] private static extern nint GetCurrentProcess();
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern int GetPackageFamilyName(nint process,ref uint size,StringBuilder value);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern int GetPackageFullName(nint process,ref uint size,StringBuilder value);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)] private static extern bool QueryFullProcessImageNameW(SafeProcessHandle process,uint flags,StringBuilder value,ref uint size);
    [DllImport("advapi32.dll")] private static extern bool OpenProcessToken(SafeProcessHandle process,uint access,out SafeAccessTokenHandle token);
    [DllImport("advapi32.dll")] private static extern bool GetTokenInformation(SafeAccessTokenHandle token,int infoClass,out uint value,uint bytes,out uint returned);
    [DllImport("kernel32.dll")] private static extern uint WaitForSingleObject(SafeProcessHandle process,uint ms);
    [DllImport("kernel32.dll",SetLastError=true)] private static extern bool TerminateProcess(SafeProcessHandle process,uint exitCode);
    [DllImport("user32.dll")] private static extern bool EnumThreadWindows(uint thread,EnumWindow callback,nint data);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window,out uint pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern int GetClassNameW(nint window,StringBuilder value,int size);
    [DllImport("user32.dll")] private static extern bool IsHungAppWindow(nint window);
    [DllImport("user32.dll")] private static extern nint SendMessageTimeoutW(nint window,uint msg,nuint wparam,nint lparam,uint flags,uint timeout,out nuint result);

    internal static bool CanAttempt(string[] args,string? uri,string? winUiArgs,bool interactive,bool corePath)
        =>interactive&&!corePath&&uri==null&&string.IsNullOrWhiteSpace(winUiArgs)&&
          (args.Length==0||args.Length==1&&args[0]=="--settings");

    internal static bool TryReadOwner(SafeWaitHandle mutex,out Owner owner)
        =>NtQueryMutant(mutex,1,out owner,2*IntPtr.Size,out var length)==0&&length==2*IntPtr.Size;

    private static bool GuardAbsent(string name)
    {
        using var mutex=OpenMutexW(Synchronize,false,name);
        int error=Marshal.GetLastWin32Error();
        return mutex.IsInvalid&&error==2; // access denied is NOT absence
    }

    private static string? Package(nint process,bool full)
    {
        uint size=256;var name=new StringBuilder((int)size);
        int rc=full?GetPackageFullName(process,ref size,name):GetPackageFamilyName(process,ref size,name);
        return rc==0?name.ToString():null;
    }

    private static bool MatchInstalledImage(SafeProcessHandle process,string package)
    {
        var current=Environment.ProcessPath;
        if(current==null||!string.Equals(Path.GetFileName(current),"TouchToys.exe",StringComparison.OrdinalIgnoreCase))return false;
        var currentFolder=Path.GetDirectoryName(current);
        if(currentFolder==null||!string.Equals(Path.GetFileName(currentFolder),Package(GetCurrentProcess(),true),StringComparison.OrdinalIgnoreCase))return false;
        var parent=Path.GetDirectoryName(currentFolder);
        if(parent==null||Path.GetFileName(package)!=package)return false;
        uint size=32768;var actual=new StringBuilder((int)size);
        return QueryFullProcessImageNameW(process,0,actual,ref size)&&
            string.Equals(actual.ToString(),Path.Combine(parent,package,"TouchToys.exe"),StringComparison.OrdinalIgnoreCase);
    }

    private static bool SameCallerToken(SafeProcessHandle process)
    {
        if(!OpenProcessToken(process,TokenQuery,out var token)){token?.Dispose();return false;}
        using(token)
        using(var current=WindowsIdentity.GetCurrent())
        using(var target=new WindowsIdentity(token.DangerousGetHandle()))
        {
            // TokenSessionId is checked on the pinned process, not a process-number lookup.
            return current.User is SecurityIdentifier caller&&target.User is SecurityIdentifier owner&&caller.Equals(owner)&&
                GetTokenInformation(current.AccessToken,12,out var callingSession,4,out var a)&&a==4&&
                GetTokenInformation(token,12,out var targetSession,4,out var b)&&b==4&&
                targetSession==callingSession;
        }
    }

    private static nint HungTray(Owner owner)
    {
        nint tray=0; bool ambiguous=false;
        EnumThreadWindows((uint)owner.Thread,(window,_)=>{
            if(!IsOwnedTray(window,owner))return true;
            if(tray!=0){ambiguous=true;return false;}
            tray=window;return true;
        },0);
        return !ambiguous&&tray!=0&&IsHungAppWindow(tray)?tray:0;
    }
    private static bool IsOwnedTray(nint window,Owner owner)
    {
        if(GetWindowThreadProcessId(window,out var pid)!=(uint)owner.Thread||pid!=(uint)owner.Process)return false;
        var cls=new StringBuilder(64);
        return GetClassNameW(window,cls,cls.Capacity)>0&&cls.ToString()=="TouchAssistant.Tray";
    }

    internal static bool TryReclaim(Func<bool> finalForward)
    {
        try{
            if(Package(GetCurrentProcess(),false)!=ProductionFamily||!GuardAbsent(CoreGuard)||!GuardAbsent(TransferGuard))return false;
            using var mutex=OpenMutexW(1,false,InstanceGuard); // MUTANT_QUERY_STATE
            if(mutex.IsInvalid||!TryReadOwner(mutex,out var owner)||owner.Process<=0||owner.Thread<=0||
               owner.Process>uint.MaxValue||owner.Thread>uint.MaxValue||owner.Process==Environment.ProcessId)return false;
            using var process=OpenProcess(Query|Synchronize|Terminate,false,(uint)owner.Process);
            if(process.IsInvalid||GetProcessId(process)!=(uint)owner.Process||WaitForSingleObject(process,0)!=WaitTimeout||
               !GetProcessTimes(process,out var creation,out _,out _,out _)||creation<=0||
               Package(process.DangerousGetHandle(),false)!=ProductionFamily||
               Package(process.DangerousGetHandle(),true) is not string package||
               !MatchInstalledImage(process,package)||!SameCallerToken(process))return false;
            var tray=HungTray(owner);
            // No tray or a responsive window means there is no reliable hang evidence.
            if(tray==0||SendMessageTimeoutW(tray,0,0,0,0x3,250,out _)!=0||
               finalForward()||!GuardAbsent(CoreGuard)||!GuardAbsent(TransferGuard)||
               !TryReadOwner(mutex,out var now)||now!=owner||!IsOwnedTray(tray,owner)||!IsHungAppWindow(tray)||
               !GetProcessTimes(process,out var finalCreation,out _,out _,out _)||creation!=finalCreation||
               WaitForSingleObject(process,0)!=WaitTimeout)return false;
            if(!TerminateProcess(process,1))return false;
            return WaitForSingleObject(process,2000)==WaitObject;
        }catch(Exception error){Diagnostics.Error(error,"Startup.ResidentReclaim");return false;}
    }
}
