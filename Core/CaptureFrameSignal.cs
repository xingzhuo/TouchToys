using System;
using System.Threading.Tasks;

namespace TouchAssistant.Core;

// A capture-local, coalescing notification. The free-threaded callback only
// publishes a signal: it never looks at the capture pool or any GPU resource.
// A close synchronizes with publication and late notifications are inert.
internal sealed class CaptureFrameSignal
{
    private readonly object gate=new();
    private bool pending,closed;
    private TaskCompletionSource<bool>? waiter;
    internal void Notify(){
        lock(gate){
            if(closed)return;
            if(waiter==null)pending=true;
            else{waiter.TrySetResult(true);waiter=null;}
        }
    }
    internal Task<bool> WaitAsync(){
        lock(gate){
            if(closed)return Task.FromResult(false);
            if(pending){pending=false;return Task.FromResult(true);}
            return (waiter??=new(TaskCreationOptions.RunContinuationsAsynchronously)).Task;
        }
    }
    internal void Close(){
        lock(gate){closed=true;pending=false;waiter?.TrySetResult(false);waiter=null;}
    }
}