using System;
using System.Threading;
using System.Threading.Tasks;
using System.Collections.Generic;
using System.IO;
namespace TouchAssistant.Core;

// One existing thread-pool one-shot registration. Track the managed callback
// explicitly: Unregister(false) alone does not prove it has returned.
internal sealed class RegisteredOneShot
{
    private readonly RegisteredWaitHandle registration;
    private static readonly List<object> uncertain=new();
    private static int retirementFault;
    internal static bool RetirementFault=>Volatile.Read(ref retirementFault)!=0;
    internal static void RecordFault()=>Interlocked.Exchange(ref retirementFault,1);
    // A failed retirement must keep the callback, its source and any dependent
    // resources rooted. Only process exit can prove release in this case.
    internal static void Quarantine(object resources){RecordFault();lock(uncertain)uncertain.Add(resources);}
    internal sealed class RetirementException():IOException("Registered wait retirement not confirmed.");
    internal bool ConfirmRetirement(long deadline,Task drained)=>Retire(deadline,drained)&&drained.Wait(Remaining(deadline));
    internal static async Task WaitAsync(WaitHandle source,CancellationToken cancellation){
        cancellation.ThrowIfCancellationRequested();
        var ready=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var activity=new AsyncWorkLifetime();
        // Explicitly pin the original kernel handle for the registration lifetime.
        // The caller may still dispose its managed wrapper on failure.
        var safe=source.SafeWaitHandle;bool release=false;safe.DangerousAddRef(ref release);
        try{
            var wait=new RegisteredOneShot(source,activity,()=>ready.TrySetResult(true));
            try{using var cancel=cancellation.Register(()=>ready.TrySetCanceled(cancellation));await ready.Task.ConfigureAwait(false);}
            finally{
                if(!wait.ConfirmRetirement(Environment.TickCount64+250,activity.Close())){
                    Quarantine((source,safe,wait));release=false;throw new RetirementException();
                }
            }
        }finally{if(release)safe.DangerousRelease();}
    }
    private int completed;
    private ManualResetEvent? uncertainCompletion;
    internal bool Completed=>Volatile.Read(ref completed)!=0;
    internal RegisteredOneShot(WaitHandle source,AsyncWorkLifetime activity,Action callback){
        registration=ThreadPool.RegisterWaitForSingleObject(source,(_,_)=>{
            using var admission=activity.Enter();
            try{if(admission!=null)callback();}
            finally{Volatile.Write(ref completed,1);}
        },null,Timeout.Infinite,true);
    }
    internal static int Remaining(long deadline)=>(int)Math.Clamp(deadline-Environment.TickCount64,0,int.MaxValue);
    internal bool Retire(long deadline,Task drained){
        if(Completed)return true;
        var done=new ManualResetEvent(false);
        try{
            if(registration.Unregister(done)){
                if(done.WaitOne(Remaining(deadline))){done.Dispose();return true;}
                // The notification may still be delivered. Retain it too.
                uncertainCompletion=done;return false;
            }
            done.Dispose();
            return drained.Wait(Remaining(deadline))&&Completed;
        }catch{uncertainCompletion=done;return false;}
    }
}
