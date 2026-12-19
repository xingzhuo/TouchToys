using System;
using System.Threading;
using System.Threading.Tasks;
namespace TouchAssistant.Core;

// Demand-scoped work counter. No worker, polling, or per-operation timers.
// Closing and admission are serialized; a timed-out waiter never cancels the
// underlying completion or falsely reports that an operation has stopped.
internal sealed class AsyncWorkLifetime
{
    private readonly object gate=new();
    private int active;
    private bool closed;
    private TaskCompletionSource? idle;
    internal bool Closed {get{lock(gate)return closed;}}
    internal IDisposable? Enter(){
        lock(gate){if(closed)return null;active++;return new Lease(this);}
    }
    internal Task Close(){
        lock(gate){closed=true;if(active==0)return Task.CompletedTask;return (idle??=new(TaskCreationOptions.RunContinuationsAsynchronously)).Task;}
    }
    private void Leave(){
        lock(gate){if(--active==0&&closed)idle?.TrySetResult();}
    }
    private sealed class Lease(AsyncWorkLifetime owner):IDisposable{
        private AsyncWorkLifetime? lifetime=owner;
        public void Dispose()=>Interlocked.Exchange(ref lifetime,null)?.Leave();
    }
}
