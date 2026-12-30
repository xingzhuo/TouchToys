using System;
using System.Diagnostics;
using System.Threading;

namespace TouchAssistant.Services;

// A local, per-process installer request. No HTTP/protocol action, no change to
// window-message filtering, and no termination: the normal host shutdown owns cleanup.
internal sealed class InstallerExitSignal : IDisposable
{
    internal const string Prefix=@"Local\TouchToys.InstallerExit.v1.";
    private readonly EventWaitHandle signal;
    private readonly RegisteredWaitHandle registration;
    private int disposed;
    private InstallerExitSignal(EventWaitHandle signal,Action request)
    {
        this.signal=signal;
        registration=ThreadPool.RegisterWaitForSingleObject(signal,(_,timedOut)=>{
            if(!timedOut&&Volatile.Read(ref disposed)==0)request();
        },null,Timeout.Infinite,true);
    }
    internal static InstallerExitSignal? ForPackagedHost(Action request)
    {
        EventWaitHandle? e=null;
        try{
            #if FORMAL_DESKTOP
            string? exe=Environment.ProcessPath;
            if(exe==null||!string.Equals(exe,System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"TouchToys","TouchToys.exe"),StringComparison.OrdinalIgnoreCase))return null;
#else
            if(!FormalPackageIdentity.Matches(Windows.ApplicationModel.Package.Current.Id.FamilyName))return null;
#endif
            using var self=Process.GetCurrentProcess();
            string name=Prefix+Environment.ProcessId+"."+self.StartTime.ToFileTimeUtc();
            e=new EventWaitHandle(false,EventResetMode.AutoReset,name,out bool created);
            if(!created){e.Dispose();return null;} // Never inherit a signal made by another process.
            return new(e,request);
        }catch(Exception error){
            e?.Dispose();
            Diagnostics.Error(error,"InstallerExitSignal");
            return null; // normal startup remains available
        }
    }
    public void Dispose()
    {
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        registration.Unregister(null);
        signal.Dispose();
    }
}