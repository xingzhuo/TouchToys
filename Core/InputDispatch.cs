using System;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
namespace TouchAssistant.Core;
// Ordered delivery off the UI thread. At most one repeat can wait behind a slow sender.
internal sealed class InputDispatch
{
    private readonly Channel<(Action Work,bool Repeat)> queue=Channel.CreateUnbounded<(Action,bool)>(new(){SingleReader=true});
    private readonly Action<Exception> failed;
    private readonly object admission=new();
    private readonly Task<bool> worker;
    private int repeatPending;
    private bool closed,hadFailure;
    public InputDispatch(Action<Exception> failed){this.failed=failed;worker=Task.Run(Run);}
    public bool Post(Action work,bool repeat=false){
        lock(admission){
            if(closed)return false;
            if(repeat&&Interlocked.CompareExchange(ref repeatPending,1,0)!=0)return false;
            if(queue.Writer.TryWrite((work,repeat)))return true;
            if(repeat)Volatile.Write(ref repeatPending,0);
            return false;
        }
    }
    private async Task<bool> Run(){
        await foreach(var item in queue.Reader.ReadAllAsync()){
            try{item.Work();}
            catch(Exception e){hadFailure=true;try{failed(e);}catch{/* error reporting cannot abandon queued releases */}}
            finally{if(item.Repeat)Volatile.Write(ref repeatPending,0);}
        }
        return !hadFailure;
    }
    public Task Drain(){
        var done=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        return Post(()=>done.SetResult())?done.Task:worker;
    }
    // Exactly one final cleanup, ordered after all admitted work. Repeated
    // callers share completion; no producer can write after the terminal item.
    public Task<bool> Complete(Action final){
        lock(admission){
            if(!closed){
                closed=true;
                if(!queue.Writer.TryWrite((final,false)))throw new InvalidOperationException("Terminal input cleanup could not be queued.");
                queue.Writer.Complete();
            }
            return worker;
        }
    }
}
