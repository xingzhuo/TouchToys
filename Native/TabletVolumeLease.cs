using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
namespace TouchAssistant.Native;
internal sealed class TabletVolumeLease : IDisposable
{
    readonly EventWaitHandle stop,pause,pulse;
    readonly string token=Guid.NewGuid().ToString("N");
    internal string StatusPath {get;}
    Process? process;bool disposed,stopRequested,blockEverRequested;
    internal TabletVolumeLease(){
        stop=new(false,EventResetMode.ManualReset,$"Local\\TTTablet-{token}-stop");pause=new(false,EventResetMode.ManualReset,$"Local\\TTTablet-{token}-pause");pulse=new(false,EventResetMode.AutoReset,$"Local\\TTTablet-{token}-pulse");
        string local;try{local=Windows.Storage.ApplicationData.Current.LocalCacheFolder.Path;}catch{local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);}
        string folder=Path.Combine(local,"TouchToys","TabletButtons");Directory.CreateDirectory(folder);StatusPath=Path.Combine(folder,token+".status");
    }
    internal static string Quote(string value)=>"'"+value.Replace("'","''")+"'";
    internal async Task Start(string id)
    {
        if(stopRequested||disposed)throw new OperationCanceledException();
        using var owner=Process.GetCurrentProcess();string script=Path.Combine(AppContext.BaseDirectory,"Assets","TabletButtons","VolumeHelper.ps1");
        string command=$"& {Quote(script)} -InstanceId {Quote(id)} -OwnerPid {owner.Id} -OwnerStart {owner.StartTime.ToUniversalTime().Ticks} -Token {Quote(token)} -StatusFile {Quote(StatusPath)}";
        var info=new ProcessStartInfo(Path.Combine(Environment.SystemDirectory,"WindowsPowerShell","v1.0","powershell.exe")){UseShellExecute=true,Verb="runas",WindowStyle=ProcessWindowStyle.Hidden,Arguments="-NoProfile -ExecutionPolicy Bypass -EncodedCommand "+Convert.ToBase64String(Encoding.Unicode.GetBytes(command))};
        process=Process.Start(info)??throw new InvalidOperationException("Unable to start volume helper");
        for(int i=0;i<900;i++){if(disposed||stopRequested)throw new OperationCanceledException();pulse.Set();if(process.HasExited)throw new InvalidOperationException(ReadStatus());string state=ReadStatus();if(state=="Ready")return;if(state.StartsWith("Error:")||state=="Rejected"||state=="RestoreFailed")throw new InvalidOperationException(state);await Task.Delay(100);}
        throw new TimeoutException("Volume helper did not become ready");
    }
    internal string ReadStatus(){try{return File.Exists(StatusPath)?File.ReadAllText(StatusPath).Trim():"Starting";}catch(IOException){return "Starting";}}
    internal bool Alive=>process is {} p&&!p.HasExited;
    internal void Update(bool block){if(disposed||stopRequested)return;pulse.Set();if(block){blockEverRequested=true;pause.Set();}else pause.Reset();}
    internal void RequestStop(){if(disposed||stopRequested)return;stopRequested=true;try{pause.Reset();}finally{stop.Set();}}
    // A rejected startup that never requested device mutation may be retried
    // only after the actual process has exited; it is still not clean evidence.
    internal bool TryRetireUnmutatedExited(){if(blockEverRequested||process is {} p&&!p.HasExited)return false;Dispose();return true;}
    internal async Task Stop(){if(disposed)return;if(!await StopForHostExitAsync())throw new IOException("Volume device restoration unconfirmed");}
    internal async Task<bool> StopForHostExitAsync(){
        if(disposed)return false;
        RequestStop();
        if(process is not {} p){Dispose();return true;}
        await Task.WhenAny(p.WaitForExitAsync(),Task.Delay(15000));
        if(!p.HasExited||p.ExitCode!=0||ReadStatus()!="Restored")return false;
        Dispose();return true;
    }
    public void Dispose(){if(disposed)return;RequestStop();disposed=true;stop.Dispose();pause.Dispose();pulse.Dispose();process?.Dispose();}
}
