using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.UI.Dispatching;
using TouchAssistant.Native;
using TouchAssistant.Services;
namespace TouchAssistant.UI;

// Wait only for a kernel event while recording. No timer, no legacy input
// services, and never deliver an event to a disposed/unfocused UI scope.
internal sealed class NativePhysicalRecording : IDisposable {
    private readonly NativeSettingsClient client;
    private readonly Guid token;
    private readonly byte kind;
    private readonly DispatcherQueue queue;
    private readonly Action<uint> receive;
    private readonly CancellationTokenSource lifetime;
    private readonly Task watcher;
    private int disposed,stopped,releaseFault;
    private NativePhysicalRecording(NativeSettingsClient client,Guid token,byte kind,
        DispatcherQueue queue,Action<uint> receive,EventWaitHandle signal){
        this.client=client;this.token=token;this.kind=kind;this.queue=queue;this.receive=receive;lifetime=CancellationTokenSource.CreateLinkedTokenSource(client.OwnerToken);
        watcher=WatchAsync(signal);
    }
    internal static NativePhysicalRecording Start(NativeSettingsClient client,byte kind,Action<uint> receive){
        if(Core.RegisteredOneShot.RetirementFault)throw new IOException("Previous native scope retirement not confirmed.");
        var queue=DispatcherQueue.GetForCurrentThread()??throw new InvalidOperationException("Recording requires the Settings UI thread.");
        Guid token=Guid.Empty;
        try{
            token=client.BeginPhysicalRecordingAsync(kind).GetAwaiter().GetResult();
            var signal=EventWaitHandle.OpenExisting(NativeSettingsClient.RecordingEventName(token));
            return new(client,token,kind,queue,receive,signal);
        }catch{
            try{if(!client.OwnerExited)client.EndPhysicalRecordingAsync(token).GetAwaiter().GetResult();}
            catch(Exception error){Core.RegisteredOneShot.RecordFault();Diagnostics.Error(error,"NativePhysicalRecording.BeginRelease");}
            throw;
        }
    }
    private async Task WatchAsync(EventWaitHandle signal){
        using(signal){
            try{
                while(!lifetime.IsCancellationRequested){
                    await Core.RegisteredOneShot.WaitAsync(signal,lifetime.Token).ConfigureAwait(false);
                    if(lifetime.IsCancellationRequested)break;
                    var values=await client.TakePhysicalRecordingAsync(token,kind).ConfigureAwait(false);
                    if(lifetime.IsCancellationRequested)break;
                    if(values.Length!=0&&!queue.TryEnqueue(()=>{
                        if(Volatile.Read(ref disposed)!=0||Volatile.Read(ref stopped)!=0||lifetime.IsCancellationRequested)return;
                        foreach(var value in values){if(Volatile.Read(ref disposed)!=0||Volatile.Read(ref stopped)!=0||lifetime.IsCancellationRequested)break;receive(value);}
                    }))break;
                }
            }catch(Exception error)when(error is IOException or OperationCanceledException or UnauthorizedAccessException){
                if(error is Core.RegisteredOneShot.RetirementException)Interlocked.Exchange(ref releaseFault,1);
                if(!lifetime.IsCancellationRequested||error is Core.RegisteredOneShot.RetirementException)Diagnostics.Error(error,"NativePhysicalRecording.Events");
            }finally{
                Volatile.Write(ref stopped,1);
                if(!client.OwnerExited){
                    try{await client.EndPhysicalRecordingAsync(token).ConfigureAwait(false);}
                    catch(Exception error){Interlocked.Exchange(ref releaseFault,1);Core.RegisteredOneShot.RecordFault();Diagnostics.Error(error,"NativePhysicalRecording.WatchRelease");}
                }
            }
        }
    }
    public void Dispose(){
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        try{
            lifetime.Cancel();
            // Watcher owns the sole native end request, after take/wait completes.
            // Its continuations never need the UI dispatcher.
            watcher.WaitAsync(TimeSpan.FromSeconds(3)).GetAwaiter().GetResult();
            if(Volatile.Read(ref releaseFault)!=0)throw new IOException("Native physical recording release not confirmed.");
        }catch{Core.RegisteredOneShot.RecordFault();throw;}
        finally{
            _=watcher.ContinueWith(_=>lifetime.Dispose(),CancellationToken.None,TaskContinuationOptions.ExecuteSynchronously,TaskScheduler.Default);
        }
    }
}